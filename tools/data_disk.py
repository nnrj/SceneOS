"""Project-local FAT32 data media, distinct from the Limine boot tree."""

from pathlib import Path
import struct
import zlib


def interrupt_package_switch(path: Path) -> None:
    """Simulate losing power while publishing a staged v2 switch over active v1."""
    if (path.name != "packages-test.raw" or path.is_symlink() or not path.is_file() or
            path.stat().st_nlink != 1 or path.stat().st_size != SECTOR * SECTORS):
        raise ValueError("Package interruption requires an isolated packages-test.raw")
    with path.open("r+b") as disk:
        def sector(lba: int) -> bytes:
            disk.seek(lba * SECTOR)
            return disk.read(SECTOR)

        def locate(block: bytes, name: bytes) -> int:
            return next(i for i in range(0, SECTOR, 32) if block[i:i + 11] == name)

        def child(block: bytes, key: bytes) -> int:
            i = locate(block, key)
            cluster = (struct.unpack_from("<H", block, i + 20)[0] << 16 |
                       struct.unpack_from("<H", block, i + 26)[0])
            if not 2 < cluster < SECTORS - DATA + 2 or block[i + 11] != 16:
                raise ValueError("Bad package directory")
            return DATA + cluster - 2

        root = bytearray(sector(DATA))
        store = sector(child(root, b"PACKAGES   "))
        directory = child(store, b"UNITS      ")
        contents = bytearray(sector(directory))
        at = locate(root, b"PENDING PKG")
        previous = locate(contents, b"00000009SPK")
        if (sector(HEADER) != journal({}) or previous + 64 > SECTOR or
                contents[previous + 32] not in (0, 0xe5) or
                struct.unpack_from("<I", root, at + 28)[0] != 24):
            raise ValueError("Package interruption preconditions failed")
        before = {DATA: bytes(root), directory: bytes(contents)}
        disk.seek(HEADER * SECTOR)
        disk.write(journal(before))
        for image in before.values():
            disk.write(image)
        # PUBLISH renames the staged file. Model an interruption after the
        # destination reached disk, before the source removal or journal clear.
        destination = previous + 32
        contents[destination:destination + 32] = b"0000000ASPK" + root[at + 11:at + 32]
        disk.seek(directory * SECTOR)
        disk.write(contents)
        print("Interrupted package activation with a two-sector undo record")


SECTOR = 512
SECTORS = 131072
RESERVED = 32
FAT_SECTORS = 1024
DATA = RESERVED + FAT_SECTORS * 2
SERIAL = "SCENEOS-DATA-0001"
HEADER = 8
SLOTS = RESERVED - HEADER - 1


def journal(images: dict[int, bytes], pending: int = 0, remaining: int = 0) -> bytes:
    if len(images) > SLOTS:
        raise ValueError("Undo batch exceeds reserved area")
    record = bytearray(SECTOR)
    struct.pack_into("<8sIII", record, 0, b"SCNJNL01", len(images), pending, remaining)
    for i, (lba, image) in enumerate(images.items()):
        struct.pack_into("<I", record, 24 + 4 * i, lba)
        struct.pack_into("<I", record, 24 + 4 * (SLOTS + i), zlib.crc32(image))
    struct.pack_into("<I", record, 20, zlib.crc32(record))
    return bytes(record)


def create(path: Path, *, legacy: bool = False) -> None:
    """Create exclusively. Never format an existing file or physical device."""
    boot = bytearray(SECTOR)
    boot[:11] = b"\xeb\x58\x90SCENEOS "
    struct.pack_into("<HBHBHHBHHHII", boot, 11, SECTOR, 1, RESERVED, 2, 0,
                     0, 0xf8, 0, 63, 255, 0, SECTORS)
    struct.pack_into("<IHHIHH", boot, 36, FAT_SECTORS, 0, 0, 2, 1, 6)
    struct.pack_into("<BBBI", boot, 64, 0x80, 0, 0x29, 0x53434e45)
    boot[71:90] = b"SCENE DATA FAT32   "
    boot[90:94] = b"\xfa\xf4\xeb\xfd"
    boot[510:] = b"\x55\xaa"

    info = bytearray(SECTOR)
    struct.pack_into("<I", info, 0, 0x41615252)
    struct.pack_into("<III", info, 484, 0x61417272, 0xffffffff, 0xffffffff)
    info[510:] = b"\x55\xaa"
    with path.open("xb") as disk:
        disk.truncate(SECTORS * SECTOR)
        for offset in (0, 6):
            disk.seek(offset * SECTOR)
            disk.write(boot)
            disk.write(info)
        if not legacy:
            disk.seek(HEADER * SECTOR)
            disk.write(journal({}))
        for offset in (RESERVED, RESERVED + FAT_SECTORS):
            disk.seek(offset * SECTOR)
            disk.write(struct.pack("<III", 0x0ffffff8, 0xffffffff, 0x0fffffff))
        disk.seek(DATA * SECTOR)
        disk.write(b"SCENE DATA \x08")


def persistent(directory: Path) -> Path:
    path = directory / "data.raw"
    if not path.exists():
        create(path)
    if (path.is_symlink() or not path.is_file() or path.stat().st_nlink != 1 or
            path.stat().st_size != SECTORS * SECTOR):
        raise ValueError(f"Unexpected data disk, left unchanged: {path}")
    with path.open("rb") as disk:
        if disk.read(11) != b"\xeb\x58\x90SCENEOS ":
            raise ValueError(f"Unrecognized disk signature, left unchanged: {path}")
    return path


def interrupt_test_file(path: Path) -> None:
    """Model a cut after a partial home write during a multi-batch release."""
    if (path.name != "files-test.raw" or path.is_symlink() or not path.is_file() or
            path.stat().st_nlink != 1 or path.stat().st_size != SECTOR * SECTORS):
        raise ValueError("Fault injection requires an isolated files-test.raw")
    with path.open("r+b") as disk:
        disk.seek(HEADER * SECTOR)
        if disk.read(SECTOR) != journal({}):
            raise ValueError("Test journal is not clean")
        # A previously detached chain spanning 14 pairs of FAT sectors
        # requires more than one committed release batch.
        chain = [i * 128 for i in range(1, 15)]
        for first in (RESERVED, RESERVED + FAT_SECTORS):
            for cluster, link in zip(chain, chain[1:] + [0x0fffffff]):
                offset = first * SECTOR + cluster * 4
                disk.seek(offset)
                if disk.read(4) != bytes(4):
                    raise ValueError("Would overwrite an allocated test cluster")
                disk.seek(offset)
                disk.write(struct.pack("<I", link))
        images = {}
        for lba in (RESERVED + 1, RESERVED + FAT_SECTORS + 1, RESERVED + 2,
                    RESERVED + FAT_SECTORS + 2):
            disk.seek(lba * SECTOR)
            images[lba] = disk.read(SECTOR)
        disk.seek(HEADER * SECTOR)
        disk.write(journal(images, chain[0], len(chain)))
        for image in images.values():
            disk.write(image)
        for lba in list(images)[:3]:
            disk.seek(lba * SECTOR)
            disk.write(bytes(4))
        print("Injected interrupted 4-sector update and 14 detached clusters")


def long_name(parts: list[bytes], short: bytes) -> str:
    if not 1 <= len(parts) <= 20:
        raise ValueError("Invalid VFAT entry count")
    checksum = 0
    for value in short:
        checksum = (((checksum & 1) << 7) + (checksum >> 1) + value) & 255
    units = []
    for position, part in enumerate(reversed(parts), 1):
        order = position | (0x40 if position == len(parts) else 0)
        if (part[0] != order or part[11:14] != bytes((15, 0, checksum)) or
                any(part[26:28])):
            raise ValueError("Invalid VFAT sequence or alias checksum")
        units.extend(struct.unpack("<13H", part[1:11] + part[14:26] + part[28:32]))
    if 0 in units:
        end = units.index(0)
        if end <= len(units) - 13 or any(x != 0xffff for x in units[end + 1:]):
            raise ValueError("Invalid VFAT terminator or padding")
        units = units[:end]
    if not 1 <= len(units) <= 255 or 0xffff in units:
        raise ValueError("Invalid VFAT length")
    return struct.pack(f"<{len(units)}H", *units).decode("utf-16le")


def read_volume(path: Path) -> dict[str, bytes]:
    """Read the isolated test volume independently after each VM exits."""
    with path.open("rb") as disk:
        disk.seek(HEADER * SECTOR)
        if disk.read(SECTOR) != journal({}):
            raise ValueError("Journal, checksum or reclamation cursor not clean")
        disk.seek(RESERVED * SECTOR)
        fat = disk.read(FAT_SECTORS * SECTOR)
        if fat != disk.read(FAT_SECTORS * SECTOR):
            raise ValueError("FAT mirrors disagree")
        limit = SECTORS - DATA + 2
        reached = set()

        def link(cluster: int) -> int:
            return struct.unpack_from("<I", fat, cluster * 4)[0] & 0x0fffffff

        def chain(cluster: int) -> bytes:
            payload = bytearray()
            while cluster < 0x0ffffff8:
                if cluster in reached or not 2 <= cluster < limit:
                    raise ValueError(f"Loop, cross-link or invalid cluster {cluster}")
                reached.add(cluster)
                disk.seek((DATA + cluster - 2) * SECTOR)
                payload.extend(disk.read(SECTOR))
                cluster = link(cluster)
            return bytes(payload)

        def first(entry: bytes) -> int:
            high = struct.unpack_from("<H", entry, 20)[0]
            return high << 16 | struct.unpack_from("<H", entry, 26)[0]

        def directory(start: int, parent: int, prefix: str) -> dict[str, bytes]:
            data = chain(start)
            files = {}
            parts = []
            namespace = set()
            if start != 2:
                for offset, name, expected in ((0, b".          ", start),
                                               (32, b"..         ", 0 if parent == 2 else parent)):
                    entry = data[offset:offset + 32]
                    if (entry[:11] != name or entry[11] != 16 or first(entry) != expected
                            or any(entry[28:])):
                        raise ValueError(f"Bad dot entry in {prefix}")
            for i in range(0 if start == 2 else 64, len(data), 32):
                entry = data[i:i + 32]
                if entry[0] == 0:
                    break
                if entry[0] == 0xe5 or entry[11] == 8:
                    if parts:
                        raise ValueError("Orphaned VFAT entries")
                    continue
                if entry[11] == 15:
                    parts.append(entry)
                    continue
                name = entry[:8].rstrip().decode("ascii")
                ext = entry[8:11].rstrip().decode("ascii")
                alias = name + ("." + ext if ext else "")
                primary = long_name(parts, entry[:11]) if parts else alias
                parts.clear()
                names = {primary.casefold(), alias.casefold()}
                if names & namespace:
                    raise ValueError("Colliding VFAT names")
                namespace.update(names)
                key = prefix + primary
                size = struct.unpack_from("<I", entry, 28)[0]
                child = first(entry)
                if key in files or not name or entry[11] not in (16, 32):
                    raise ValueError(f"Bad or duplicate directory entry {key}")
                if entry[11] == 16:
                    if size or prefix.count("/") >= 8:
                        raise ValueError(f"Bad directory {key}")
                    files[key] = b""
                    files.update(directory(child, start, key + "/"))
                else:
                    raw = chain(child) if child else b""
                    if len(raw) != (size + SECTOR - 1) // SECTOR * SECTOR:
                        raise ValueError(f"Wrong chain length for {key}")
                    files[key] = raw[:size]
            if parts:
                raise ValueError("Orphaned VFAT sequence at end of directory")
            return files

        contents = directory(2, 0, "")
        allocated = {i for i in range(2, limit) if link(i)}
        if allocated != reached:
            raise ValueError("FAT32 clusters leaked or freed while still reachable")
        print(f"Verified {len(contents)} entries, {len(reached)} clusters and both FAT copies")
        return contents


def verify_volume(path: Path, expected: dict[str, bytes]) -> None:
    if read_volume(path) != expected:
        raise ValueError("Unexpected FAT32 tree or payload after guest file operations")


def verify_test_file(path: Path) -> None:
    pattern = bytes((i * 37 + 9) & 255 for i in range(1301))
    expected = {"ROUND.TXT": pattern, "TEST.DAT": b"child", "NOTES": b"",
                "NOTES/SUB": b"", "NOTES/SUB/KEEP.TXT": pattern}
    expected.update({"FILE" + chr(65 + i): b"" for i in range(17)})
    expected["资料 2026"] = b""
    expected.update({"资料 2026/" + name: payload for name, payload in {
        "ABCDEF~1.TXT": b"", "abcdefghijkl🚀.txt": pattern, "abcdef друг.txt": b"",
        "1234567890ABC": b"", "ABCDEFGHIJKLMNOPQRSTUVWXYZ": b"", "文" * 255: b"UTF8",
    }.items()})
    verify_volume(path, expected)
