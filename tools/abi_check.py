"""Verify frozen compatibility artifacts and native x86-64 ABI contracts."""

from __future__ import annotations

from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "compat/x86_64"


def fixtures() -> dict[str, bytes]:
    manifest = json.loads((BASE / "fixtures.json").read_bytes())
    names = {"legacy-sh.elf", "legacy-upper.elf", "legacy-wc.elf", "legacy-calc.elf", "units1.spk"}
    if set(manifest) != names:
        raise ValueError("missing or unexpected compatibility fixture")
    result = {}
    for name, record in manifest.items():
        data = (BASE / name).read_bytes()
        if sha256(data).hexdigest() != record["sha256"] or not re.fullmatch("[a-f0-9]{40}", record["source"]):
            raise ValueError(f"invalid historical fixture: {name}")
        result["bin/" + name[:-4] if name.endswith(".elf") else "share/legacy.spk"] = data
    return result


def declarations(contract: dict) -> str:
    lines = [
        "#include <scene.h>", "#include <errno.h>", "#include <arithmetic.h>",
        "#include <net.h>", "#include <automation.h>", "#include <preferences.h>",
        '#include "package.h"', "#include <stddef.h>",
    ]
    for key, value in contract["constants"].items():
        if isinstance(value, str):
            condition = f"__builtin_strcmp({key}, {json.dumps(value)}) == 0"
        else:
            condition = f"{key} == {value}"
        lines.append(f'_Static_assert({condition}, "{key}");')
    for name, layout in contract["layouts"].items():
        target = "struct " + name
        lines.extend((
            f'_Static_assert(sizeof({target}) == {layout["size"]}, "{name} size");',
            f'_Static_assert(_Alignof({target}) == {layout["align"]}, "{name} alignment");',
        ))
        for field, extent in layout["fields"].items():
            offset, width = map(int, extent.split("/"))
            lines.append(f'_Static_assert(offsetof({target}, {field}) == {offset} && '
                         f'sizeof((({target} *)0)->{field}) == {width}, "{name}.{field}");')
    for functions in contract["exports"].values():
        for name, proto in functions.items():
            lines.append(f'_Static_assert(sizeof(&{name}) == 8, "missing {name}");')
            lines.append(proto + ";")
    for proto in contract["auxiliary"]:
        name = proto.split("(", 1)[0].split()[-1].lstrip("*")
        lines.append(f'_Static_assert(sizeof(&{name}) == 8, "missing {name}");')
        lines.append(proto + ";")
    calls = re.findall(r"^#define (SCENE_SYS_\w+)\s+", (ROOT / "include/scene/abi.h").read_text(), re.M)
    lines.append(f'_Static_assert(SCENE_ABI_LAST_CALL == {len(calls)}, "discovery width");')
    # Compiler detects duplicate numbers. A contiguous set admits only new
    # call numbers above the frozen values.
    lines.append("void unique_calls(unsigned n) { switch(n) {")
    for name in calls:
        lines.append(f'_Static_assert({name} > 0 && {name} <= SCENE_ABI_LAST_CALL, "{name}");')
        lines.append(f"case {name}: break;")
    lines.append("} }")
    return "\n".join(lines) + "\n"


def exported(path: Path) -> tuple[str, set[str]]:
    """Inspect actual linkage, independent of host binutils and target libc."""
    data = path.read_bytes()
    if data[:7] != b"\x7fELF\x02\x01\x01" or data[16:20] != b"\x03\0>\0":
        raise ValueError(f"{path} is not an x86-64 ELF shared object")
    start, = struct.unpack_from("<Q", data, 40)
    stride, count = struct.unpack_from("<HH", data, 58)
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, start + stride*i) for i in range(count)]

    def string(section: tuple, offset: int) -> str:
        table = sections[section[6]]
        pos = table[4] + offset
        return data[pos:data.index(b"\0", pos, table[4] + table[5])].decode("ascii")

    symbols, names = set(), []
    for header in sections:
        if header[1] == 6:  # SHT_DYNAMIC
            for i in range(header[4], header[4] + header[5], 16):
                tag, value = struct.unpack_from("<QQ", data, i)
                if tag == 14:
                    names.append(string(header, value))
        if header[1] == 11:  # SHT_DYNSYM
            for i in range(header[4], header[4] + header[5], 24):
                offset, info, other, index = struct.unpack_from("<IBBH", data, i)
                if index and not other and info >> 4 == 1 and info & 15 in (0, 2):
                    symbols.add(string(header, offset))
    if len(names) != 1:
        raise ValueError(f"{path} missing unique SONAME")
    return names[0], symbols


def check_headers(contract: dict, clang: str) -> None:
    check = subprocess.run([clang, "--target=x86_64-unknown-none-elf", "-std=c17", "-ffreestanding",
                            "-fsyntax-only", "-Werror", "-Iinclude", "-Iuser/include",
                            "-Iuser/loader", "-x", "c", "-"], cwd=ROOT, stderr=subprocess.PIPE,
                           input=declarations(contract).encode("ascii"))
    if check.returncode:
        raise ValueError("ABI contract mismatch\n" + check.stderr.decode("utf-8", errors="replace"))


def check_exports(directory: Path, contract: dict) -> None:
    for library, functions in contract["exports"].items():
        identity, found = exported(directory / (library + ".elf"))
        missing = set(functions) - found
        if library != identity or missing:
            raise ValueError(f"{library} ABI mismatch: got {identity}, missing {sorted(missing)}")


def verify(directory: Path, clang: str) -> None:
    contract = json.loads((BASE / "abi-v1.json").read_bytes())
    check_headers(contract, clang)
    check_exports(directory, contract)
    print(f'ABI v1 verified {len(contract["constants"])} values, {len(contract["layouts"])} layouts, '
          f'{sum(map(len, contract["exports"].values()))} exports and {len(fixtures())} historical files')
