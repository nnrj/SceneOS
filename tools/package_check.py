"""Independently build inputs and check the exact history left after two guest boots."""

from pathlib import Path
from struct import pack, unpack_from
from zlib import crc32

if __package__:
    from . import package
else:
    import package


def fixtures(directory: Path) -> dict[str, bytes]:
    app = (directory / "units2.elf").read_bytes()
    first = (directory / "scene-units@1.elf").read_bytes()
    second = (directory / "scene-units@2.elf").read_bytes()
    runtime = "scene-units@2"
    libs = {runtime: second}
    check = package.pack("units", 8, app, private=libs)
    damaged = check[:-1] + bytes([check[-1] ^ 1])
    return {
        "share/runtime1.spk": package.pack("scene-units@1", 1, first, library=True),
        "share/runtime2.spk": package.pack(runtime, 1, second, library=True),
        "share/shared.spk": package.pack("units", 3, app),
        "share/bound.spk": package.pack("units", 4, app, private=libs, store=libs,
                                         bindings={runtime: "store"}),
        "share/prefer.spk": package.pack("units", 5, app, private=libs, store=libs),
        "share/user.spk": package.pack("units", 6, app, private=libs,
                                        bindings={runtime: "user"}),
        "share/nofall.spk": package.pack("units", 7, app, private=libs,
                                          bindings={runtime: "system"}),
        "share/damaged.spk": damaged,
        "share/wrong.spk": package.pack("units", 9, app, private={runtime: first}),
    }


def selection(index: int, package_bytes: bytes) -> bytes:
    version, = unpack_from("<I", package_bytes, 40)
    checksum, = unpack_from("<I", package_bytes, 52)
    data = pack("<8sIIII", b"SCNSEL01", index, version, checksum, 0)
    return data[:-4] + pack("<I", crc32(data))


def expected(directory: Path, reboot: bool) -> dict[str, bytes]:
    samples = {**fixtures(directory), **package.examples(directory)}
    result = {"PACKAGES": b"", "PACKAGES/UNITS": b""}
    for n in (1, 2):
        path = f"PACKAGES/scene-units@{n}"
        result[path] = b""
        result[path + "/00000001.SPK"] = samples[f"share/runtime{n}.spk"]
    first = samples["share/units1.spk"]
    second = samples["share/units2.spk"]
    entries = [first, second, selection(1, first), selection(2, second),
               samples["share/shared.spk"], samples["share/bound.spk"],
               samples["share/prefer.spk"], samples["share/user.spk"], selection(1, first)]
    if reboot:
        entries.append(selection(8, entries[7]))
    else:
        result["PENDING.PKG"] = entries[3]
    for i, data in enumerate(entries, start=1):
        result[f"PACKAGES/UNITS/{i:08X}.SPK"] = data
    return result
