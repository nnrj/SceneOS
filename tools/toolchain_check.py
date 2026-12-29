"""Ship bootstrap inputs and check guest-generated packages without executing them."""

from pathlib import Path
import re
import struct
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
    for name in COMMANDS:
        result[f"share/sdk/src/{name}.c"] = (ROOT / f"programs/{name}.c").read_bytes()
    return result


def rejected() -> dict[str, bytes]:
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
    ]
    bad = {f"share/bad{i:02d}.c": text for i, text in enumerate(cases)}
    return {**bad, "share/layout.c": (ROOT / "compiler/tests/layout.c").read_bytes()}


def verify(path: Path) -> None:
    files = data_disk.read_volume(path)
    expected = {"OUT": b"guest\n", "NEW.C": b'int main(void){puts("guest");return 7;}\n',
                "PACKAGES": b"", "STATS": b"1 3 16\n", "COUNT": b"2 3 10\n",
                "CHECK.SH": b"cd /data\npwd\necho test | upper\nexit\necho unreachable\n"}
    products = [("self", 1, ["ONE", "TWO"]), ("primes", 1, ["SEED", "PRIME"]),
                ("hello", 2, ["NEW"]), ("layout", 1, ["LAYOUT"])]
    products.extend((name, 1, [name.upper()]) for name in COMMANDS)
    for name, release, outputs in products:
        saved = f"PACKAGES/{name.upper()}"
        image = files.get(outputs[0] + ".SPK", b"")[224:]
        data = package.pack(name, release, image, bindings={"scene-c@1": "system"})
        entry, phoff = struct.unpack_from("<QQ", image, 24)
        ph = [struct.unpack_from("<IIQQQQQQ", image, phoff + i * 56) for i in range(7)]
        if (tuple(h[0] for h in ph) != (3, 1, 1, 1, 2, 0x6474e552, 0x6474e551)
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
