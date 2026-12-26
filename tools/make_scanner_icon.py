# Draws the Network Scanner plugin icon: a radar screen (two rings, a sweep and a dot it has found) in teal.
#
# Generates src/icons/scanner.ico at 16, 24, 32 and 48 px, the sizes the other plugin icons carry.
#
# Standard library only; reuses the encoders in make_icon.py.
#
#   python tools/make_scanner_icon.py

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_icon import encode_dib, make_ico  # noqa: E402

COLOR = (0x14, 0xB8, 0xA6)


def coverage(px, py, size):
    """How much of the drawing covers the point (0..1), in a 1x1 box scaled to `size` pixels."""
    half = max(1.6 / size, 0.075) / 2
    d = math.hypot(px - 0.5, py - 0.5)
    best = min(abs(d - 0.42), abs(d - 0.2))
    # The sweep, from the middle up to the right: how far along it, and how far from it.
    along = (px - 0.5) * math.sin(0.8) - (py - 0.5) * math.cos(0.8)
    if 0 <= along <= 0.42:
        best = min(best, abs((px - 0.5) * math.cos(0.8) + (py - 0.5) * math.sin(0.8)))
    best = min(best, math.hypot(px - 0.29, py - 0.66) - 0.05)  # the dot
    return max(0.0, min(1.0, (half - best) * size + 0.5))


def render(size, ss=4):
    pixels = []
    for y in range(size):
        for x in range(size):
            total = sum(coverage((x + (u + 0.5) / ss) / size, (y + (v + 0.5) / ss) / size, size)
                        for v in range(ss) for u in range(ss))
            a = round(255 * total / (ss * ss))
            pixels.append((*COLOR, a) if a else (0, 0, 0, 0))
    return pixels


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    path = os.path.join(root, 'src', 'icons', 'scanner.ico')
    with open(path, 'wb') as f:
        f.write(make_ico([(s, s, encode_dib(s, s, render(s))) for s in (16, 24, 32, 48)]))
    print(f"Wrote {path}")


if __name__ == '__main__':
    main()
