"""Pack SceneOS PIEs and versioned runtime images into deterministic .spk files."""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import struct
import zlib

HEADER = struct.Struct("<8s32s6I")
ENTRY = struct.Struct("<64s4I")
SOURCES = {"lib": 1, "store": 2, "user": 3, "system": 4}
LIMIT = 8 * 1024 * 1024


def examples(directory: Path) -> dict[str, bytes]:
    result = {}
    for major in (1, 2):
        name = f"scene-units@{major}"
        app = (directory / f"units{major}.elf").read_bytes()
        library = (directory / f"{name}.elf").read_bytes()
        libs = {name: library}
        result[f"share/units{major}.spk"] = pack(
            "units", major, app, private=libs if major == 1 else None,
            store=libs if major == 2 else None, bindings={"scene-c@1": "system"})
    return result


def identity(name: str) -> bool:
    return bool(re.fullmatch(r"[a-z0-9_-]+@[1-9][0-9]*", name)) and len(name) < 64


def pack(name: str, release: int, image: bytes, *, library: bool = False,
         private: dict[str, bytes] | None = None, store: dict[str, bytes] | None = None,
         bindings: dict[str, str] | None = None) -> bytes:
    if library:
        valid = identity(name) and not (private or store or bindings)
    else:
        valid = re.fullmatch(r"[a-z][a-z0-9_-]*", name)
    if not valid or len(name) >= 32 or not 0 < release < 2**32:
        raise ValueError("invalid package identity or release")
    entries = [(name, 3 if library else 0, image, 0)]
    for role, group in ((1, private), (2, store)):
        for soname, elf in sorted((group or {}).items()):
            entries.append((soname, role, elf, 0))
    for soname, source in sorted((bindings or {}).items()):
        entries.append((soname, 4, b"", SOURCES[source]))
    if len(entries) > 32:
        raise ValueError("too many entries")
    count = len(entries)
    size = HEADER.size + count * ENTRY.size
    index, payload = bytearray(), bytearray()
    for key, role, data, source in entries:
        if role and not identity(key):
            raise ValueError(f"invalid SONAME {key}")
        if role != 4 and (data[:7] != b"\x7fELF\x02\x01\x01" or data[16:20] != b"\x03\0>\0"):
            raise ValueError(f"{key} must be a little-endian x86-64 ET_DYN image")
        index += ENTRY.pack(key.encode("ascii"), role, size + len(payload), len(data), source)
        payload += data
    size += len(payload)
    if size > LIMIT:
        raise ValueError("package exceeds 8 MiB")
    result = bytearray(HEADER.pack(b"SCNPKG01", name.encode("ascii"), release, count, size,
                                   0, int(library), 0)) + index + payload
    struct.pack_into("<I", result, 52, zlib.crc32(result))
    return bytes(result)


def pairs(entries: list[str]) -> dict[str, str]:
    result = {}
    for item in entries:
        name, sep, value = item.partition("=")
        if not sep or name in result or not value:
            raise ValueError(f"expected a unique NAME=VALUE in {item}")
        result[name] = value
    return result


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name")
    parser.add_argument("release", type=int)
    parser.add_argument("image", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--library", action="store_true")
    for field in ("lib", "store", "bind"):
        parser.add_argument("--" + field, action="append", default=[], metavar="NAME=VALUE")
    args = parser.parse_args()
    try:
        data = pack(args.name, args.release, args.image.read_bytes(), library=args.library,
                    private={k: Path(v).read_bytes() for k, v in pairs(args.lib).items()},
                    store={k: Path(v).read_bytes() for k, v in pairs(args.store).items()},
                    bindings=pairs(args.bind))
        with args.output.open("xb") as out:
            out.write(data)
    except (ValueError, KeyError, OSError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
