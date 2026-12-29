"""Ship bootstrap inputs and check guest-generated packages without executing them."""

from pathlib import Path
import re
import struct
import subprocess
import tempfile
from hashlib import sha256

if __package__:
    from . import data_disk, package
else:
    import data_disk
    import package

ROOT = Path(__file__).resolve().parents[1] / "user"
COMMANDS = ("cat", "echo", "ls", "pwd", "sh", "upper", "wc")


def sources() -> dict[str, bytes]:
    seed = (ROOT / "programs/cc.c").read_text(encoding="utf-8")
    pieces = re.findall(r'^#include "\.\./compiler/([a-z0-9]+\.c)"$', seed, re.M)
    if not pieces or set(pieces) != {p.name for p in (ROOT / "compiler").glob("*.c")}:
        raise ValueError("inconsistent native compiler sources")
    code = b"\n".join((ROOT / "compiler" / fn).read_bytes() for fn in pieces)
    result = {"share/cc.c": code, "share/primes.c": (ROOT / "examples/primes.c").read_bytes()}
    for name in ("scene.h", "errno.h", "string.h"):
        result["share/sdk/include/" + name] = (ROOT / "include" / name).read_bytes()
    for name in ("scene/abi.h", "scene/memory.h"):
        result["share/sdk/include/" + name] = (ROOT.parent / "include" / name).read_bytes()
    result["share/sdk/src/string.c"] = (ROOT / "libc/string.c").read_bytes()
    result["share/sdk/src/runtime.c"] = (ROOT / "libc/runtime.c").read_bytes()
    result["share/sdk/src/memory.c"] = (ROOT.parent / "common/memory.c").read_bytes()
    result["share/sdk/src/memory.asm"] = (ROOT.parent / "common/arch/x86_64/memory.asm").read_bytes()
    result["share/sdk/src/runtime.asm"] = (ROOT / "arch/x86_64/runtime.asm").read_bytes()
    for name in ("halt", "descriptors", "user"):
        result[f"share/sdk/src/kernel/{name}.asm"] = (ROOT.parent / f"kernel/src/arch/x86_64/{name}.asm").read_bytes()
    for name in COMMANDS:
        result[f"share/sdk/src/{name}.c"] = (ROOT / f"programs/{name}.c").read_bytes()
    return result


def rejected(binary_dir: Path) -> dict[str, bytes]:
    cases = [
        b"int main(void) { return 0 }", b"int main(void) { return x; }",
        b"int main(void) { return 9223372036854775808; }",
        b"int main(void) { break; }", b"int main(void) { return puts(); }",
        b"long f(void); int main(void){return f();}", b"/* unfinished",
        b"int main(void){return " + b"(" * 500 + b"1" + b")" * 500 + b";}",
        b"int main(void){}\0trailing", b" " * 131073,
        b"#include <../cc.c>\nint main(void){}",
        b"#define LOOP LOOP\nint main(void){return LOOP;}",
        b'_Static_assert(sizeof(struct scene_stat) == 24, "wrong"); int main(void){}',
        b"struct wrong { int x; int x; }; int main(void){}",
        b"#ifndef UNUSED\nint main(void){}",
        b"int main(void){struct scene_stat x; return x.missing;}",
        b"int read(int fd); int main(void){}",
        b"int main(void){return (0 ? 1 : );}",
        b"int main(void){int a[1] = {1, 2};}",
        b"int main(void){long a[2/0];}",
        b"int main(void){long a[10-11];}",
        b"int main(void){long a[3]; return a - (char *)a;}",
        b"int main(void){return sizeof(unknown);}",
        b"int a[2147483647 * 2147483647]; int main(void){}",
        b"_Thread_local int main(void){}",
        b"extern _Thread_local int x; int x; int main(void){}",
        b"_Thread_local char x[65537]; int main(void){}",
        b"_Thread_local char x[65536]; int main(void){}",
        b"#if defined(BAD\nint main(void){}\n#endif",
    ]
    bad = {f"share/bad{i:02d}.c": text for i, text in enumerate(cases)}
    invalid = (b"mov ax, eax", b"jmp nowhere", b"int 0x100", b"main: ret\nmain: ret",
               b"global missing\nret", b"mov rax, [rsi + 2147483648]", b"%ifdef OTHER\nret")
    for i, code in enumerate(invalid):
        bad[f"share/invalid{i}.asm"] = b"bits 64\nsection .text\n" + code
    bad["share/first.c"] = (
        b"#include <errno.h>\n"
        b"extern long scene_raw_call(long number, long a, long b, long c, long d); "
        b"extern long n; long update(long value); static long local; "
        b"extern _Thread_local long cell; static _Thread_local int tag; "
        b"static long step(void){return ++local;}"
        b"int main(void){if(scene_raw_call(SCENE_SYS_GETPID,0,0,0,0)!=getpid()) return 2; "
        b"if(cell || tag || errno) return 3; cell=9; tag=5; n=37; "
        b"if(step()!=1 || update(4)!=42 || n!=42 || step()!=2) return 1;"
        b"if(open(\"/missing\",0)!=-SCENE_ENOENT || errno!=SCENE_ENOENT || cell!=14 || tag!=5) return 4;"
        b'return puts("two files");}')
    bad["share/second.c"] = (
        b"long n; static long local; static long step(void){return ++local;}"
        b"_Thread_local long cell; static _Thread_local int tag; "
        b"long update(long value){cell+=++tag+value; n+=step()+value; return n;}")
    bad["share/arch.o"] = (binary_dir / "memory.o").read_bytes()
    return {**bad, "share/layout.c": (ROOT / "compiler/tests/layout.c").read_bytes()}


def object_parts(raw: bytes) -> tuple[bytes, bytes, int, list, list]:
    """Independently decode the compiler's ET_REL layout from the data disk."""
    h = struct.unpack_from("<16sHHIQQQIHHHHHH", raw)
    if (h[0][:7] != b"\x7fELF\x02\x01\x01" or
            h[1:] != (1, 62, 1, 0, 0, 64, 0, 64, 0, 0, 64, 10, 7)):
        raise ValueError("bad compiler object header")
    sh = [struct.unpack_from("<II4QIIQQ", raw, 64 + i * 64) for i in range(10)]

    def data(section: int) -> bytes:
        start, size = sh[section][4:6]
        chunk = raw[start:start + size]
        if len(chunk) != size:
            raise ValueError("short compiler object section")
        return chunk

    names = data(7)
    if ([names[s[0]:].split(b"\0", 1)[0] for s in sh] != [
            b"", b".text", b".rodata", b".bss", b".rela.text", b".symtab",
            b".strtab", b".shstrtab", b".note.GNU-stack", b".tbss"] or
            [s[1] for s in sh] != [0, 1, 1, 8, 4, 2, 3, 3, 1, 8] or
            [s[2] for s in sh] != [0, 6, 2, 3, 0, 0, 0, 0, 0, 0x403] or
            sh[9][8] != 8 or sh[9][5] > 65536 or sh[9][5] % 8 or
            sh[4][6:] != (5, 1, 8, 24) or sh[5][6] != 6 or sh[5][8:] != (8, 24)):
        raise ValueError("bad compiler object sections")
    strings = data(6)
    symbols = []
    for i, (off, info, other, sec, val, size) in enumerate(struct.iter_unpack("<IBBHQQ", data(5))):
        if (off >= len(strings) or other or sec not in (0, 1, 2, 3, 9) or info >> 4 != int(i >= sh[5][7])
                or val + size > sh[sec][5] or (sec and (sec == 9) != (info & 15 == 6))):
            raise ValueError("invalid symbol in guest object")
        symbols.append((strings[off:].split(b"\0", 1)[0], info, sec, val))
    rels = list(struct.iter_unpack("<QIIq", data(4)))
    for off, kind, index, add in rels:
        if (kind not in (2, 4, 23) or not 0 < index < len(symbols) or off + 4 > sh[1][5]
                or (kind == 23) != (symbols[index][1] & 15 == 6)
                or (index != 1 and add != (0 if kind == 23 else -4))):
            raise ValueError("invalid fixup in guest object")
    return data(1), data(2), sh[3][5], symbols, rels


def asm_signature(raw: bytes) -> tuple[bytes, dict, list]:
    """Compare NASM and guest code, named addresses and external calls by name."""
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", raw)
    sections = [struct.unpack_from("<II4QIIQQ", raw, header[6] + 64 * i) for i in range(header[12])]

    def content(i: int) -> bytes:
        start, length = sections[i][4:6]
        return raw[start:start + length]

    strings = content(header[13])
    ids = {strings[s[0]:].split(b"\0", 1)[0]: i for i, s in enumerate(sections)}
    text = ids[b".text"]
    symtab = ids[b".symtab"]
    names = content(sections[symtab][6])
    symbols = []
    offsets = {}
    for off, info, _, sec, value, _ in struct.iter_unpack("<IBBHQQ", content(symtab)):
        name = names[off:].split(b"\0", 1)[0]
        symbols.append(name)
        if sec == text and name and info & 15 != 3:
            offsets[name] = (value, info >> 4)
    calls = []
    if b".rela.text" in ids:
        for off, kind, index, add in struct.iter_unpack("<QIIq", content(ids[b".rela.text"])):
            if kind not in (2, 4) or add != -4 or not symbols[index]:
                raise ValueError("unexpected assembly relocation")
            calls.append((off, symbols[index]))
    return content(text), offsets, calls


def verify_assembly(files: dict[str, bytes], expected: dict[str, bytes], binary_dir: Path) -> None:
    for name in ("memory", "runtime", "shared", "halt", "descriptors", "user"):
        key = "DESC.O" if name == "descriptors" else name.upper() + ".O"
        raw = files[key]
        text, _, _, _, _ = object_parts(raw)
        if asm_signature(raw) != asm_signature((binary_dir / (name + ".o")).read_bytes()):
            raise ValueError(f"assembly differs from NASM: {name}")
        expected[key] = raw
        print(f"Guest assembly {name} {len(text)} code bytes SHA-256 {sha256(raw).hexdigest()}")
    print("NASM parity for code, label offsets, symbol visibility and calls")


def verify_objects(files: dict[str, bytes], expected: dict[str, bytes]) -> None:
    for name in ("CC", "SH", "STR", "MEM", "FIRST", "SECOND", "LIBC"):
        key = name + ".O"
        blob = files[key]
        text, literals, bss, symbols, rels = object_parts(blob)
        if name == "CC" and (not bss or not literals or {r[1] for r in rels} != {2, 4}):
            raise ValueError("compiler missing relocation coverage")
        if name == "LIBC":
            if (b"last_error", 6, 9, 0) not in symbols or not any(r[1] == 23 for r in rels):
                raise ValueError("libc missing local-exec errno")
        if name in ("FIRST", "SECOND"):
            if ((b"local", 1, 3, 0 if name == "FIRST" else 8) not in symbols or
                    (b"tag", 6, 9, 0 if name == "FIRST" else 8) not in symbols or
                    (b"cell", 22, 0 if name == "FIRST" else 9, 0) not in symbols or
                    {symbols[r[2]][0] for r in rels if r[1] == 23} != {b"tag", b"cell"} or
                    not any(s[:3] == (b"step", 2, 1) for s in symbols) or
                    not any(s[:3] == (b"n", 17, 0 if name == "FIRST" else 3) for s in symbols)):
                raise ValueError("incorrect C object linkage")
        if name == "SH":
            if not any(s[:3] == (b"strlen", 18, 0) for s in symbols):
                raise ValueError("shell should need an external strlen")
            image = files["SH.SPK"][224:]
            # A bound local function must not be looked up in the dynamic SDK.
            imports = set(image[4096:8192].rstrip(b"\0").split(b"\0"))
            if b"spawn_io" not in imports or {b"strlen", b"strcmp", b"memcpy", b"memset"} & imports:
                raise ValueError("guest-linked shell has wrong imports")
        expected[key] = blob
        print(f"Guest object {name} {len(text)} code bytes {len(rels)} relocations SHA-256 {sha256(blob).hexdigest()}")
    expected["SEED.O"] = expected["SH.O"]


STATIC_INPUTS = {
    "cc": ["CC.O"],
    "sh": ["SH.O"],
    "multi": ["FIRST.O", "SECOND.O"],
}
LIBC = ["LIBC.O", "STR.O", "MEM.O", "MEMORY.O"]


def verify_static(files: dict[str, bytes], expected: dict[str, bytes]) -> dict[str, bytes]:
    """Check the executable layout and each TPOFF32 result against the input symbols."""
    programs = {}
    for name, units in STATIC_INPUTS.items():
        key = name.upper() + ".ELF"
        image = files[key]
        h = struct.unpack_from("<16sHHIQQQIHHHHHH", image)
        if (h[0][:7] != b"\x7fELF\x02\x01\x01" or h[1:4] != (2, 62, 1) or
                h[5:] != (64, 0, 0, 64, 56, 5, 0, 0, 0)):
            raise ValueError(f"invalid static ELF header: {name}")
        ph = [struct.unpack_from("<II6Q", image, 64 + i * 56) for i in range(5)]
        ro, rx, rw, stack, tls = ph
        code_len = bss = tls_len = 0
        literals = bytearray()
        defs = {}
        references = []
        for unit in ["RUNTIME.O", *units, *LIBC]:
            raw = files[unit]
            code, pool, zeros, symbols, fixes = object_parts(raw)
            code_len = (code_len + 15) & -16
            for sym, info, section, value in symbols:
                if info == 22 and section == 9:
                    defs[sym] = tls_len + value
            for place, kind, index, _ in fixes:
                if kind == 23:
                    sym, info, _, value = symbols[index]
                    references.append((code_len + place, sym if info == 22 else tls_len + value))
            code_len += len(code)
            bss += zeros
            tls_len += struct.unpack_from("<Q", raw, 640 + 32)[0]
            literals.extend(pool)
        start = (4096 + len(literals) + 4095) & -4096
        end = (start + code_len + 4095) & -4096
        base = 0x400000
        if (h[4] != base + start or len(image) != end or
                ro != (1, 4, 0, base, base, start, start, 4096) or
                rx != (1, 5, start, h[4], h[4], code_len, code_len, 4096) or
                rw != (1, 6, end, base + end, base + end, 0, bss, 4096) or
                stack[:2] != (0x6474e551, 6) or tls_len != (32 if name == "multi" else 8) or
                tls != (7, 4, end, base + end, base + end, 0, tls_len, 8) or
                image[4096:4096 + len(literals)] != literals or not references):
            raise ValueError(f"invalid static layout: {name}")
        for pos, symbol in references:
            offset = defs[symbol] if isinstance(symbol, bytes) else symbol
            if struct.unpack_from("<i", image, start + pos)[0] != offset - tls_len:
                raise ValueError(f"incorrect TLS offset: {name}")
        expected[key] = image
        programs[f"bin/{name}"] = image
        print(f"Guest static {name} {len(image)} bytes SHA-256 {sha256(image).hexdigest()}")
    return programs


def verify_lld(files: dict[str, bytes], binary_dir: Path, linker: str) -> None:
    """Check the public object format using the project's independent ELF linker."""
    with tempfile.TemporaryDirectory(dir=binary_dir.parent) as temp:
        work = Path(temp)
        for key, data in files.items():
            if key in ("CC.O", "SH.O", "FIRST.O", "SECOND.O", "SHARED.O", "RUNTIME.O", *LIBC):
                (work / key).write_bytes(data)
        for name, inputs in (("compiler", ["CC.O"]), ("multi", ["FIRST.O", "SECOND.O", "SHARED.O"]),
                             ("shell", ["SH.O", "STR.O", "MEM.O", "MEMORY.O"])):
            output = work / (name + ".elf")
            subprocess.run([linker, "-pie", "-e", "main", "--no-undefined", "--fatal-warnings",
                            "--dynamic-linker=/bin/ld-scene", "-o", str(output),
                            *inputs, str(binary_dir / "scene-c@1.elf")],
                           cwd=work, check=True, timeout=30)
            image = output.read_bytes()
            if image[:7] != b"\x7fELF\x02\x01\x01" or struct.unpack_from("<HH", image, 16) != (3, 62):
                raise ValueError(f"independent link failed: {name}")
        for name, units in STATIC_INPUTS.items():
            subprocess.run([linker, "-static", "--no-undefined", "--fatal-warnings",
                            "-T", str(ROOT / "x86_64.ld"), "-o", name + ".elf",
                            "RUNTIME.O", *units, *LIBC], cwd=work, check=True, timeout=30)
        print("LLD linked guest compiler, shell and cross-file objects as PIE and static ELF")


def verify(path: Path, linker: str) -> dict[str, bytes]:
    files = data_disk.read_volume(path)
    expected = {"OUT": b"guest\n", "NEW.C": b'int main(void){puts("guest");return 7;}\n',
                "PACKAGES": b"", "STATS": b"1 3 16\n", "COUNT": b"2 3 10\n",
                "CHECK.SH": b"cd /data\npwd\necho test | upper\nexit\necho unreachable\n"}
    verify_objects(files, expected)
    verify_assembly(files, expected, path.parent / "bin")
    programs = verify_static(files, expected)
    expected["ALT.SPK"] = files["SH.SPK"]
    products = [("multi", 1, ["MULTI"]), ("self", 1, ["ONE", "TWO", "LINKED"]), ("primes", 1, ["SEED", "PRIME"]),
                ("hello", 2, ["NEW"]), ("layout", 1, ["LAYOUT"])]
    products.extend((name, 1, [name.upper()]) for name in COMMANDS)
    for name, release, outputs in products:
        saved = f"PACKAGES/{name.upper()}"
        image = files.get(outputs[0] + ".SPK", b"")[224:]
        data = package.pack(name, release, image, bindings={"scene-c@1": "system"})
        entry, phoff = struct.unpack_from("<QQ", image, 24)
        ph = [struct.unpack_from("<IIQQQQQQ", image, phoff + i * 56) for i in range(7)]
        tls = {"multi": 24, "layout": 8}.get(name, 0)
        if (struct.unpack_from("<H", image, 56)[0] != (8 if tls else 7)
                or (tls and struct.unpack_from("<II6Q", image, phoff + 7 * 56) !=
                    (7, 4, len(image), len(image), len(image), 0, tls, 8))
                or tuple(h[0] for h in ph) != (3, 1, 1, 1, 2, 0x6474e552, 0x6474e551)
                or [h[1] for h in ph[1:4]] != [4, 5, 6] or ph[6][1] != 6
                or not ph[2][3] <= entry < ph[2][3] + ph[2][5]
                or ph[3][3] != ph[5][3] or ph[5][6] != 4096
                or image[512:526] != b"/bin/ld-scene\0"):
            raise ValueError(f"invalid native PIE layout for {name}")
        for key in outputs:
            expected[key + ".SPK"] = data
        expected[saved] = b""
        expected[saved + "/00000001.SPK"] = data
        print(f"Guest package {name} {len(data)} bytes SHA-256 {sha256(data).hexdigest()}")
    if files != expected:
        raise ValueError("native build contents or package copies differ")
    verify_lld(files, path.resolve().parent / "bin", linker)
    return programs
