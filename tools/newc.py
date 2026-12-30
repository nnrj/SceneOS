"""Boot archive limits shared with the kernel and the guest writer."""

from pathlib import Path
import re


def _limit(name: str) -> int:
    header = Path(__file__).resolve().parents[1] / "include/scene/newc.h"
    values = re.findall(rf"^#define {name} ([0-9]+)U$", header.read_text(encoding="ascii"), re.M)
    if len(values) != 1 or int(values[0]) <= 0:
        raise ValueError(f"missing or ambiguous newc limit {name}")
    return int(values[0])


FILES = _limit("SCENE_INITRAMFS_FILES")
DIRECTORIES = _limit("SCENE_INITRAMFS_DIRS")
NAME_LIMIT = _limit("SCENE_NEWC_NAME_LIMIT")
LIST_LIMIT = _limit("SCENE_NEWC_LIST_LIMIT")


def manifest(paths: list[str]) -> bytes:
    result = ("\n".join(paths) + "\n").encode("ascii")
    if len(result) > LIST_LIMIT:
        raise ValueError("boot manifest exceeds guest input limit")
    return result


def directories(paths: dict[str, bytes]) -> set[str]:
    result = set()
    for path in paths:
        parts = path.split("/")
        for n in range(1, len(parts)):
            result.add("/".join(parts[:n]))
    return result
