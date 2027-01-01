"""Rebuild the committed, offline desktop text assets from pinned local inputs."""

from __future__ import annotations

import argparse
from collections import defaultdict
from decimal import Decimal
import gzip
import hashlib
from pathlib import Path
import re
import struct
import tarfile
import unicodedata
import zipfile

if __package__:
    from .unicode_tables import generate
else:
    from unicode_tables import generate

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".scene-sdk" / "downloads"
DEST = ROOT / "third_party" / "text"
CASE_SOURCE = "6f1f9c588eb4a5c718d9e8f93b782685e5c7fec872cf05e8e6878053599e09bb"
CASE_OUTPUT = "8c6189776fcf01344bdfbe813d31f98b2e006fd27214cdd2336b557560ee91ba"
SOURCES = {
    "PinyinIME-NOTICE": "b5830d96fb5a7e7e7ebcc295f352846b4b998e78fdc8f9aa68e134d2e4b39986",
    "PinyinIME-rawdict_utf16_65105_freq.txt": "408700f28a56091fa07f3b849a0f134fbfc71e6b2ae9b3f52973a5b076f599ff",
    "UCD-16.0.0.zip": "c86dd81f2b14a43b0cc064aa5f89aa7241386801e35c59c7984e579832634eb2",
    "unifont-16.0.04.hex.gz": "f9c8c7802453f47be02677176aeac2342ee96d354fad7a26cedcce48e68e1d9f",
    "unifont-16.0.04.tar.gz": "2bd4e4679757126f48e1bf2c1be40b09aa92162bfedda4683ce5fbc70a2a5972",
    "Unihan-16.0.0.zip": "b8f000df69de7828d21326a2ffea462b04bc7560022989f7cc704f10521ef3e0",
    "Unicode-License.txt": "e7a93b009565cfce55919a381437ac4db883e9da2126fa28b91d12732bc53d96",
}
COMPILED = {
    "joining.h": "a85fd1272a9fa117f03b00cfb65a804ac5259ccfd6e0119cb609607d9ecd251e",
    "direction.h": "35e9ff1b96f7d0e6a7fb2643b4423b8989a4a977c8b82825bd8402f3d0df103d",
    "direction.bin": "a783ddbd5d02562069bfdd3ed4c2ecd025a939c8e191b7678acb65bf7ea593db",
    "unicode.h": "8415660b999e11276adee51fba606b3b04d7baf1ee9b2cd64444ee8651a3d5aa",
    "conform.bin": "4bf82b33f1b0810a6990b3c54eb8d08896f20eadffaec10e9933172604ff7b2f",
}
OUTLINES = {
    "outline.bin": "74e7ccd98ab8725be0083742a5f147e21a73c3b1abd2954c81d7a37076b8a79f",
    "outline.txt": "eeb3078a81e27c214a64a886d7fcd4cd63d5e6f5d3b1b3d1fe0c80fe6ea9a2a6",
}
ASSETS = {
    "words.bin": "26185b76a76380ce9b119c83c608bc169c1cbdbe2093f0c6ad52e8f9458d3f63",
    "words.txt": "176bee70e17cf847b16523ca4dc51ac78d3d546bab32a3f79aca2f4dd8e755df",
    "upper.bin": "cf966f4b20685cf734525c119ac6fe85d7a00657f655dec098fc7559b5ca35ed",
    "plane.bin": "cffbb89ce8f854b3aed66a9461cdbc8aa546214efe9d2564046d6f29439274b5",
    "width.bin": "bbffc7d94ffcb1ccb891754691b7874af64c3b9e921dda4f1f6fb80b9950f085",
    "pinyin.bin": "f99be64c6f5018db19f63865a209bd5a2dc0692c4ae677251b0a9b20d255285c",
    "font.txt": "91e3225aca524095bfd5d3a87ea57140952fc5d441ad9ebdc4ed18f9662b84ee",
    "unicode.txt": "e7a93b009565cfce55919a381437ac4db883e9da2126fa28b91d12732bc53d96",
}


def checked(path: Path, digest: str) -> bytes:
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"text resource digest mismatch: {path}")
    return data


def resources(test: bool = False) -> dict[str, bytes]:
    checked(DEST / "casefold.h", CASE_OUTPUT)
    result = {f"share/{name}": checked(DEST / name, digest) for name, digest in ASSETS.items()}
    result.update({f"share/fonts/{name}": checked(DEST / name, digest)
                   for name, digest in OUTLINES.items()})
    for name, digest in COMPILED.items():
        if name.endswith(".h"):
            checked(DEST / name, digest)
        elif test:
            result[f"share/{name}"] = checked(DEST / name, digest)
    return result


def case_table() -> bytes:
    data = checked(CACHE / "CaseFolding-16.0.0.txt", CASE_SOURCE)
    pairs = {}
    for line in data.decode("utf-8").splitlines():
        if line and not line.startswith("#"):
            src, status, dst, _ = line.split(";")
            if status.strip() in ("C", "S"):
                pairs[int(src, 16)] = int(dst, 16)
    # Compress consecutive and alternating ranges with the same displacement.
    groups = []
    for start, dest in sorted(pairs.items()):
        delta = dest - start
        if groups:
            first, last, stride, change = groups[-1]
            if delta == change and (start == last + stride or first == last and start == last + 2):
                groups[-1] = (first, start, start - last, change)
                continue
        groups.append((start, start, 1, delta))
    expanded = {k: k + delta for first, last, step, delta in groups
                for k in range(first, last + 1, step)}
    if expanded != pairs or any(dst in pairs for dst in pairs.values()):
        raise ValueError("Case folding range mismatch")
    print(f"{len(pairs)} simple case mappings in {len(groups)} ranges")
    rows = ["/* Unicode 16.0.0 simple case folding. See unicode.txt and tools/text_assets.py. */"]
    for first, last, step, delta in groups:
        rows.append(f"    {{0x{first:x}U, 0x{last:x}U, {step}U, {delta}}},")
    return ("\n".join(rows) + "\n").encode("ascii")


def font() -> tuple[bytes, bytes, set[int]]:
    rows = bytearray(65536 * 32)
    wide = bytearray(65536 // 8)
    available = set()
    with gzip.open(CACHE / "unifont-16.0.04.hex.gz", "rt", encoding="ascii") as src:
        for line in src:
            code, pattern = line.strip().split(":")
            scalar = int(code, 16)
            data = bytes.fromhex(pattern)
            if scalar > 65535 or scalar in available or len(data) not in (16, 32):
                raise ValueError(f"invalid font record {code}")
            available.add(scalar)
            if len(data) == 32:
                wide[scalar // 8] |= 1 << (scalar % 8)
            rows[scalar * 32:scalar * 32 + len(data)] = data
    print(f"{len(available)} BMP glyphs")
    return bytes(rows), bytes(wide), available


def upper_font(tar: tarfile.TarFile, prefix: str) -> bytes:
    # Take the actual printing glyphs, excluding generated unassigned-code
    # placeholders and alternate regional variants of the same character.
    glyphs = {}
    for plane, name in enumerate(("plane01.hex", "zh-plane02.hex", "zh-plane03.hex"), 1):
        path = f"{prefix}font/plane{plane:02d}/{name}"
        for line in tar.extractfile(path):
            code, pattern = line.decode("ascii").strip().split(":")
            scalar = int(code, 16)
            data = bytes.fromhex(pattern)
            if scalar >> 16 != plane or scalar in glyphs or len(data) not in (16, 32):
                raise ValueError(f"invalid supplementary record {code}")
            glyphs[scalar] = data
    if len(glyphs) > 24576:
        raise ValueError("supplementary table exceeds reader capacity")
    index = bytearray(struct.pack("<4sI", b"SG01", len(glyphs)))
    rows = bytearray()
    for scalar, data in sorted(glyphs.items()):
        index.extend(struct.pack("<I", (scalar << 1) | (len(data) == 32)))
        rows.extend(data.ljust(32, b"\0"))
    print(f"{len(glyphs)} supplementary glyphs")
    return bytes(index + rows)


def spelling(text: str) -> str:
    # Drop tone marks but preserve the distinction between u and umlaut-u.
    raw = unicodedata.normalize("NFD", text).replace("u\u0308", "v")
    word = "".join(c for c in raw if not unicodedata.combining(c))
    if not re.fullmatch("[a-z]{1,7}", word):
        raise ValueError(f"unexpected pinyin {text!r}")
    return word


def pinyin(available: set[int]) -> bytes:
    entries = defaultdict(dict)
    with zipfile.ZipFile(CACHE / "Unihan-16.0.0.zip") as archive:
        readings = archive.read("Unihan_Readings.txt").decode("utf-8").splitlines()
    for line in readings:
        if not line.startswith("U+"):
            continue
        code, category, text = line.split("\t")
        scalar = int(code[2:], 16)
        if not 0x3400 <= scalar <= 0x9fff or scalar not in available:
            continue
        if category == "kHanyuPinlu":
            values = [(s, int(n) + 2) for s, n in re.findall(r"([^ ()]+)\((\d+)\)", text)]
        elif category == "kMandarin":
            values = [(s, 2) for s in text.split()]
        elif category == "kHanyuPinyin":
            values = [(s, 1) for item in text.split() for s in item.split(":")[1].split(",")]
        else:
            continue
        for value, rank in values:
            scores = entries[spelling(value)]
            scores[scalar] = max(scores.get(scalar, 0), rank)
    candidates = []
    index = bytearray()
    for key, scores in sorted(entries.items()):
        order = sorted(scores, key=lambda cp: (-scores[cp], cp < 0x4e00, cp))
        index.extend(struct.pack("<8sII", key.encode("ascii"), len(candidates), len(order)))
        candidates.extend(order)
    if len(entries) > 512 or len(candidates) > 65536:
        raise ValueError("pinyin table exceeds the reader's bounds")
    print(f"{len(entries)} spellings, {len(set(candidates))} characters, {len(candidates)} pairs")
    header = struct.pack("<4sIII", b"PY01", len(entries), len(candidates), 0)
    return header + index + struct.pack(f"<{len(candidates)}H", *candidates)


def phrases(available: set[int]) -> dict[str, bytes]:
    # AOSP rawdict contains per-syllable readings and decimal frequencies.
    # Keep Unihan single-character behavior and derive a separate phrase index.
    source = (CACHE / "PinyinIME-rawdict_utf16_65105_freq.txt").read_text("utf-16")
    rows = []
    counts = defaultdict(int)
    for line in source.splitlines():
        text, score, _, *parts = line.split()
        if len(text) == 1:
            continue
        parts = [{"lue": "lve", "nue": "nve"}.get(part, part) for part in parts]
        name = "".join(parts)
        if not 2 <= len(text) == len(parts) <= 4 or not re.fullmatch("[a-z]{2,20}", name) or \
                any(not p or len(p) > 7 for p in parts) or \
                any(not 0x4e00 <= ord(c) <= 0x9fff or ord(c) not in available for c in text):
            raise ValueError(f"unexpected phrase: {text}")
        splits = [len("".join(parts[:i])) for i in range(1, len(parts))]
        counts[name] += 1
        rows.append((name, -Decimal(score), text, splits))
    longest = max(sum(counts.get(k[:i], 0) for i in range(1, len(k) + 1)) for k in counts)
    if len(rows) > 50000 or longest > 32:
        raise ValueError("phrase index exceeds reader bounds")
    print(f"{len(rows)} phrases, {len(counts)} spellings, at most {longest} prefix matches")
    data = bytearray(struct.pack("<4sI", b"PW01", len(rows)))
    for name, _, text, splits in sorted(rows):
        data.extend(struct.pack("<21s3s8s", name.encode("ascii"), bytes(splits), text.encode("utf-16le")))
    changes = ("SceneOS word index, derived from Android PinyinIME rawdict_utf16_65105_freq.txt.\n"
               "Converted to a binary phrase index with normalized readings and frequency order.\n")
    notice = (CACHE / "PinyinIME-NOTICE").read_text("ascii")
    notice = "\n".join(line.rstrip() for line in notice.splitlines()).rstrip() + "\n"
    return {"words.bin": bytes(data), "words.txt": (changes + notice).encode("ascii")}


def rebuild() -> dict[str, bytes]:
    for name, digest in SOURCES.items():
        checked(CACHE / name, digest)
    with tarfile.open(CACHE / "unifont-16.0.04.tar.gz") as tar:
        prefix = "unifont-16.0.04/"
        upper = upper_font(tar, prefix)
        makefile = tar.extractfile(prefix + "font/otfsrc/Makefile").read().decode()
        notice = makefile.split('COPYRIGHT = "', 1)[1].split('"', 1)[0].replace("\\\n", "")
        license_text = tar.extractfile(prefix + "OFL-1.1.txt").read().decode()
    license_text = "\n".join(line.rstrip() for line in license_text.splitlines()).strip()
    font_notice = ("Scene Bitmap, converted from GNU Unifont 16.0.04.\n"
                   f"{notice}\n\n{license_text}\n")
    plane, width, available = font()
    return {
        "plane.bin": plane, "width.bin": width, "upper.bin": upper,
        "pinyin.bin": pinyin(available),
        **phrases(available),
        "font.txt": font_notice.encode("utf-8"),
        **generate(CACHE / "UCD-16.0.0.zip"),
        "unicode.txt": (CACHE / "Unicode-License.txt").read_bytes(),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rebuild", action="store_true", help="rebuild from verified cache")
    args = parser.parse_args()
    if args.rebuild:
        case = case_table()
        if hashlib.sha256(case).hexdigest() != CASE_OUTPUT:
            raise ValueError("unexpected case table")
        data = rebuild()
        expected = {**ASSETS, **COMPILED}
        if data.keys() != expected.keys():
            raise ValueError("missing or unexpected text files")
        for name, value in data.items():
            if hashlib.sha256(value).hexdigest() != expected[name]:
                raise ValueError(f"unexpected generated output for {name}")
        DEST.mkdir(parents=True, exist_ok=True)
        (DEST / "casefold.h").write_bytes(case)
        for name, value in data.items():
            (DEST / name).write_bytes(value)
    resources(test=True)
    print("Desktop text assets verified")


if __name__ == "__main__":
    main()
