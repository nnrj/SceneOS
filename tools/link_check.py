"""Build negative inputs from the actual shell-only PIE, outside the ordinary image."""

from pathlib import Path
from struct import pack_into, unpack_from


def fixtures(directory: Path) -> dict[str, bytes]:
    app = (directory / "link_probe.elf").read_bytes()
    library = (directory / "test-library@1.elf").read_bytes()
    dependency = (directory / "test-dependency@1.elf").read_bytes()
    start, = unpack_from("<Q", app, 32)
    size, count = unpack_from("<HH", app, 54)
    ph = [(i, *unpack_from("<IIQQQQQQ", app, i))
          for i in range(start, start + size * count, size)]

    def header(kind: int) -> int:
        return next(at for at, tag, *_ in ph if tag == kind)

    def offset(address: int) -> int:
        return next(begin + address - va for _, kind, _, begin, va, _, length, *_ in ph
                    if kind == 1 and va <= address < va + length)

    dynamic, = unpack_from("<Q", app, header(2) + 8)
    length, = unpack_from("<Q", app, header(2) + 32)
    tags = dict(unpack_from("<QQ", app, i) for i in range(dynamic, dynamic + length, 16))

    def change(at: int, fmt: str, value: int) -> bytes:
        data = bytearray(app)
        pack_into("<" + fmt, data, at, value)
        return bytes(data)

    def rename(old: bytes, new: bytes) -> bytes:
        strings = offset(tags[5])
        if len(old) != len(new):
            raise ValueError("link fixture must preserve string offsets")
        at = app.index(old + b"\0", strings, strings + tags[10])
        return app[:at] + new + app[at + len(old):]

    return {
        "bin/link_probe": app,
        "share/test-library@1": library,
        "share/test-dependency@1": dependency,
        "share/test-library@3": library,  # Path exists but SONAME is @1.
        "bin/ld_missing": rename(b"test-library@1", b"test-library@2"),
        "bin/bad_symbol": rename(b"library", b"absent_"),
        "bin/bad_name": rename(b"test-library@1", b"test/library@1"),
        "bin/bad_soname": rename(b"test-library@1", b"test-library@3"),
        "bin/bad_rela": change(offset(tags[7]) + 8, "I", 0xffff),
        "bin/bad_target": change(offset(tags[7]), "Q", unpack_from("<Q", app, 24)[0]),
        "bin/bad_stack": change(header(0x6474e551) + 4, "I", 7),
        "bin/bad_tls": change(header(7) + 40, "Q", 65537),
        "bin/bad_hash": change(offset(tags[4]) + 4, "I", 0xffffffff),
    }


ERRORS = (
    "ELF header  /bin/ld-scene", "unavailable  test-library@2",
    "undefined symbol  absent_", "unsupported relocation  /bin/bad_rela",
    "relocation target  /bin/bad_target", "library identity  test/library@1",
    "stack permissions  /bin/bad_stack", "SONAME mismatch  test-library@3",
    "TLS budget  /bin/bad_tls", "symbol table  /bin/bad_hash",
)
