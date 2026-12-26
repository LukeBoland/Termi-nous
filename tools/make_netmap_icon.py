# Draws the Network Map plugin icon: a device at the top joined by lines to three others under it, in cyan.
#
# Generates src/icons/netmap.ico at 16, 24, 32 and 48 px, the sizes the other plugin icons carry.
#
# Standard library only; reuses the encoders in make_icon.py.
#
#   python tools/make_netmap_icon.py

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_icon import encode_dib, make_ico  # noqa: E402

COLOR = (0x06, 0xB6, 0xD4)


TOP = (0.5, 0.2)
BELOW = [(0.17, 0.78), (0.5, 0.78), (0.83, 0.78)]


def coverage(px, py, size):
    """How much of the drawing covers the point (0..1), in a 1x1 box scaled to `size` pixels."""
    half = max(1.4 / size, 0.06) / 2
    best = max(abs(px - TOP[0]) - 0.17, abs(py - TOP[1]) - 0.12)
    for x, y in BELOW:
        best = min(best, math.hypot(px - x, py - y) - 0.13)
        # The line from the top to it.
        dx, dy = x - TOP[0], y - TOP[1]
        t = max(0.0, min(1.0, ((px - TOP[0]) * dx + (py - TOP[1]) * dy) / (dx * dx + dy * dy)))
        best = min(best, math.hypot(px - TOP[0] - t * dx, py - TOP[1] - t * dy) - half)
    return max(0.0, min(1.0, 0.5 - best * size))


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
    path = os.path.join(root, 'src', 'icons', 'netmap.ico')
    with open(path, 'wb') as f:
        f.write(make_ico([(s, s, encode_dib(s, s, render(s))) for s in (16, 24, 32, 48)]))
    print(f"Wrote {path}")


if __name__ == '__main__':
    main()
