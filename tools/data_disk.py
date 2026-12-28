"""Project-local FAT32 data media, distinct from the Limine boot tree."""

from pathlib import Path
import struct


SECTOR = 512
SECTORS = 131072
RESERVED = 32
FAT_SECTORS = 1024
DATA = RESERVED + FAT_SECTORS * 2
SERIAL = "SCENEOS-DATA-0001"


def create(path: Path) -> None:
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


def verify_test_file(path: Path) -> None:
    """Independent host-side check of the guest directory entry and FAT chain."""
    with path.open("rb") as disk:
        disk.seek(RESERVED * SECTOR)
        fat = disk.read(FAT_SECTORS * SECTOR)
        if fat != disk.read(FAT_SECTORS * SECTOR):
            raise ValueError("FAT mirrors disagree")
        root = disk.read(SECTOR)
        entry = next((root[i:i + 32] for i in range(0, SECTOR, 32)
                      if root[i:i + 11] == b"ROUND   TXT"), None)
        if entry is None or struct.unpack_from("<I", entry, 28)[0] != 1301:
            raise ValueError("Missing or truncated ROUND.TXT")
        cluster = struct.unpack_from("<H", entry, 26)[0]
        cluster |= struct.unpack_from("<H", entry, 20)[0] << 16
        payload = bytearray()
        visited = set()
        for _ in range(3):
            if cluster in visited or not 3 <= cluster < SECTORS - DATA + 2:
                raise ValueError("Invalid FAT chain")
            visited.add(cluster)
            disk.seek((DATA + cluster - 2) * SECTOR)
            payload.extend(disk.read(SECTOR))
            cluster = struct.unpack_from("<I", fat, cluster * 4)[0] & 0x0fffffff
        if cluster < 0x0ffffff8 or payload[:1301] != bytes((i * 37 + 9) & 255 for i in range(1301)):
            raise ValueError("Unexpected stored content or chain length")
