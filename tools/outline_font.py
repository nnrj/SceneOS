"""Build SceneOS fixed-cell quadratic outlines from two pinned local fonts."""

from __future__ import annotations

import argparse
from array import array
import hashlib
from pathlib import Path
import struct
import sys

if __package__:
    from .text_assets import OUTLINES
else:
    from text_assets import OUTLINES

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "third_party/text"
CACHE = ROOT / ".scene-sdk/downloads"
MONO = "602ec86b8948cfcd956482fe64f94c36c867770149ef2f791d4613f443bcecb3"
SANS = "763146584cf0710223441356b4395e279021b0806c196614377a7a0174ae074a"
CONTROL = 0x4000
END = 0x8000


def source(path: Path, digest: str):
    from fontTools.ttLib import TTFont

    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f"wrong input font: {path}")
    return TTFont(path)


def contours(glyphs, name):
    from fontTools.pens.recordingPen import DecomposingRecordingPointPen

    pen = DecomposingRecordingPointPen(glyphs)
    glyphs[name].drawPoints(pen)
    parts = []
    for op, values, _ in pen.value:
        if op == "beginPath":
            points = []
        elif op == "addPoint":
            (x, y), kind = values[:2]
            if kind not in (None, "line", "qcurve"):
                raise ValueError(f"non-quadratic curve in {name}")
            points.append((x, y, kind is None))
        elif op == "endPath":
            # Start on the curve. A contour of only control points starts
            # at an implied midpoint between the last and first points.
            start = next((i for i, p in enumerate(points) if not p[2]), None)
            if start is None:
                a, b = points[-1], points[0]
                points.insert(0, ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, False))
                start = 0
            parts.append(points[start:] + points[:start])
        else:
            raise ValueError(f"unexpected operation {op}")
    return parts


def encode(glyphs, name, em, wide):
    parts = contours(glyphs, name)
    if not parts:
        return []
    # Normalize once into the established 12x16 or 24x16 cell. Preserve
    # shared baselines where possible. Fit marks and descenders inside the
    # line instead of drawing into adjacent rows or clipping their tips.
    width = 24 if wide else 12
    sx = (17.75 if wide else 18.25) / em
    sy = (16.25 if wide else 16.0) / em
    xs, ys, _ = zip(*(p for part in parts for p in part))
    sx = min(sx, (width - 0.5) / max(1, max(xs) - min(xs)))
    sy = min(sy, 15.75 / max(1, max(ys) - min(ys)))
    ox = max(0.125 - min(xs) * sx, min((width - glyphs[name].width * sx) / 2,
                                      width - 0.25 - max(xs) * sx))
    oy = max(max(ys) * sy + 0.125, min(14.0 if wide else 12.375, 15.875 + min(ys) * sy))
    result = []
    for part in parts:
        for x, y, off in part:
            u = round((ox + sx * x) * 128 / width)
            v = round((oy - sy * y) * 8)
            if not 0 <= u <= 127 or not 0 <= v <= 127:
                raise ValueError(f"out of range point in {name}: {u}, {v}")
            result.append((CONTROL if off else 0) | v << 7 | u)
        result[-1] |= END
    return result


def rebuild(mono: Path, sans: Path):
    latin = source(mono, MONO)
    cjk = source(sans, SANS)
    glyphs = latin.getGlyphSet(), cjk.getGlyphSet(location={"wght": 440})
    maps = latin.getBestCmap(), cjk.getBestCmap()
    em = latin["head"].unitsPerEm, cjk["head"].unitsPerEm
    widths = (ASSETS / "width.bin").read_bytes()
    index, points = array("I"), array("H")
    for c in range(65536):
        index.append(len(points))
        wide = (widths[c // 8] >> (c % 8)) & 1
        if wide:
            eligible = 0x3001 <= c <= 0x30ff or 0x4e00 <= c <= 0x9fff or 0xff01 <= c <= 0xffef
        else:
            eligible = (33 <= c < 127 or 0xa1 <= c <= 0x24f or 0x370 <= c <= 0x52f or
                        0x1e00 <= c <= 0x1eff or 0x2010 <= c <= 0x2027 or 0x20a0 <= c <= 0x20cf)
        if eligible and c in maps[wide]:
            points.extend(encode(glyphs[wide], maps[wide][c], em[wide], wide))
    index.append(len(points))
    print(f"{sum(a < b for a, b in zip(index, index[1:]))} glyphs, {len(points)} points, "
          f"largest glyph {max(b - a for a, b in zip(index, index[1:]))} points")
    if sys.byteorder != "little":
        index.byteswap()
        points.byteswap()
    data = struct.pack("<4sI", b"SOF1", len(points)) + index.tobytes() + points.tobytes()
    license_text = (ASSETS / "font.txt").read_text(encoding="utf-8").split("\n\n", 1)[1]
    notice = ("Scene Cell Latin, converted from DejaVu Sans Mono 2.35.\n" +
              latin["name"].getDebugName(13) + "\n\n" +
              "Scene Cell CJK, converted from Noto Sans SC 2.004 (weight 440).\n" +
              cjk["name"].getDebugName(0) + "\n\n" + license_text)
    notice = "\n".join(line.rstrip() for line in notice.splitlines()).strip() + "\n"
    return {"outline.bin": data, "outline.txt": notice.encode("utf-8")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mono", type=Path, default=CACHE / "DejaVuSansMono.ttf")
    parser.add_argument("--sans", type=Path, default=CACHE / "NotoSansSC-VF.ttf")
    args = parser.parse_args()
    files = rebuild(args.mono, args.sans)
    if {name: hashlib.sha256(data).hexdigest() for name, data in files.items()} != OUTLINES:
        raise ValueError("unexpected outline font output")
    for name, data in files.items():
        print(name, len(data), hashlib.sha256(data).hexdigest())
        (ASSETS / name).write_bytes(data)


if __name__ == "__main__":
    main()
