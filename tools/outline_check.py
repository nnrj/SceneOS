"""Host reference for the committed Scene Cell curves and QEMU scanouts."""

from __future__ import annotations

from functools import lru_cache
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1] / "third_party/text"


@lru_cache(maxsize=1)
def font():
    data = (ROOT / "outline.bin").read_bytes()
    magic, count = struct.unpack_from("<4sI", data)
    index = struct.unpack_from("<65537I", data, 8)
    start = 8 + len(index) * 4
    if magic != b"SOF1" or index[0] or index[-1] != count or start + 2 * count != len(data):
        raise ValueError("invalid outline header")
    return data, index, start


def paths(scalar, width, height):
    data, index, start = font()
    begin, end = index[scalar:scalar + 2]
    path = []
    for p, in struct.iter_unpack("<H", data[start + 2 * begin:start + 2 * end]):
        path.append(((p & 127) * width * 2, (p >> 7 & 127) * height * 2, bool(p & 0x4000)))
        if p & 0x8000:
            if path[0][2]:
                raise ValueError("invalid start of outline")
            yield path
            path = []
    if path:
        raise ValueError("unterminated outline")


def polygon(path):
    # Make implicit points explicit, then evaluate quadratics via de Casteljau.
    expanded = []
    for a, b in zip(path, path[1:] + path[:1]):
        expanded.append(a)
        if a[2] and b[2]:
            expanded.append(((a[0] + b[0]) // 2, (a[1] + b[1]) // 2, False))
    expanded.append(path[0])
    for i, (x, y, off) in enumerate(expanded):
        if not off:
            yield x, y
            continue
        for j in range(1, 8):
            t = j / 8
            point = []
            for a, b, c in zip(expanded[i - 1], (x, y), expanded[i + 1]):
                u = a + (b - a) * t
                v = b + (c - b) * t
                point.append(int(u + (v - u) * t + 0.5))
            yield tuple(point)


@lru_cache(maxsize=1024)
def mask(char, w, h):
    result = [0] * (w * h)
    if char == " ":
        return bytes(result)
    edges = []
    for path in paths(ord(char), w, h):
        poly = list(polygon(path))
        edges.extend((a, b) for a, b in zip(poly, poly[1:]) if a[1] != b[1])
    if not edges:
        return None
    for row in range(h):
        for y in range(256 * row + 16, 256 * row + 256, 32):
            events = sorted((x0 + (x1 - x0) * (y - y0) // (y1 - y0), 1 if y1 > y0 else -1)
                            for (x0, y0), (x1, y1) in edges if min(y0, y1) <= y < max(y0, y1))
            winding = left = 0
            for right, sign in events:
                if winding:
                    for x in range(left // 256, (right + 255) // 256):
                        result[row * w + x] += min(right, (x + 1) * 256) - max(left, x * 256)
                winding += sign
                left = right
            if winding:
                raise ValueError("non-closed outline")
    return bytes((255 * v + 1024) // 2048 for v in result)


@lru_cache(maxsize=2048)
def scanlines(char, width, height, ink, paper):
    coverage = mask(char, width, height)
    if coverage is None:
        raise ValueError(f"missing reference glyph U+{ord(char):04X}")
    channels = list(zip(ink.to_bytes(3, "big"), paper.to_bytes(3, "big")))
    shades = {a: bytes(f if a == 255 else b + (f - b) * a // 256 for f, b in channels)
              for a in set(coverage)}
    return tuple(b"".join(shades[a] for a in coverage[i:i + width])
                 for i in range(0, len(coverage), width))


if __name__ == "__main__":
    _, indices, _ = font()
    total = 0
    for i, (a, b) in enumerate(zip(indices, indices[1:])):
        if not 0 <= b - a <= 512:
            raise ValueError(f"invalid glyph length at U+{i:04X}")
        if b > a:
            list(paths(i, 12, 16))
            total += 1
    for char in "SceneOS $/1lI0Oéü€中文你好世界设置窗口":
        for scale in (1, 2, 3, 6, 8):
            levels = mask(char, (12 if ord(char) >= 0x4e00 else 6) * scale, 8 * scale)
            # Straight strokes can land on only a few subpixel phases.
            if levels is None or (char != " " and not any(0 < a < 255 for a in levels)):
                raise ValueError(f"missing greyscale coverage for {char}")
    for char in "$Sg0é你好窗":
        if len(set(mask(char, 24 if ord(char) >= 0x4e00 else 12, 16))) < 20:
            raise ValueError(f"insufficient coverage levels for {char}")
    if total != 22348:
        raise ValueError("unexpected outline coverage")
    print(f"Verified {total} outlines and mixed text at five sizes")
