# Draws the Python plugin icon: Python's interactive prompt, ">>>", in yellow on a rounded tile in Python blue (the
# plugin's section colour). An original drawing, not Python's logo.
#
# Generates src/icons/python.ico at 16, 24, 32 and 48 px, the sizes the other plugin icons carry.
#
# Standard library only; reuses the encoders in make_icon.py.
#
#   python tools/make_python_icon.py

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_icon import encode_dib, make_ico  # noqa: E402

BLUE = (0x37, 0x76, 0xAB)    # 0x3776AB, the section colour
YELLOW = (0xFF, 0xD4, 0x3B)


def in_tile(px, py):
    """Inside a square with rounded corners, filling most of the 1x1 box."""
    lo, hi, r = 0.04, 0.96, 0.2
    if not (lo <= px <= hi and lo <= py <= hi):
        return False
    cx = min(max(px, lo + r), hi - r)
    cy = min(max(py, lo + r), hi - r)
    return (px - cx) ** 2 + (py - cy) ** 2 <= r * r


def segment_distance(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)))
    return ((px - ax - t * dx) ** 2 + (py - ay - t * dy) ** 2) ** 0.5


def in_prompt(px, py, size):
    """Three chevrons side by side, as ">>>"."""
    stroke = max(0.09, 1.6 / size)
    for k in range(3):
        x0 = 0.2 + k * 0.22
        tip = (x0 + 0.16, 0.5)
        for end in ((x0, 0.3), (x0, 0.7)):
            if segment_distance(px, py, end[0], end[1], tip[0], tip[1]) <= stroke / 2:
                return True
    return False


def render(size, ss=4):
    pixels = []
    for y in range(size):
        for x in range(size):
            tile = prompt = 0
            for v in range(ss):
                for u in range(ss):
                    px, py = (x + (u + 0.5) / ss) / size, (y + (v + 0.5) / ss) / size
                    if in_tile(px, py):
                        tile += 1
                        if in_prompt(px, py, size):
                            prompt += 1
            n = ss * ss
            if not tile:
                pixels.append((0, 0, 0, 0))
                continue
            # The prompt's share of the covered part in yellow, the rest blue; alpha by how much the tile covers.
            f = prompt / tile
            colour = tuple(round(BLUE[c] * (1 - f) + YELLOW[c] * f) for c in range(3))
            pixels.append((*colour, round(255 * tile / n)))
    return pixels


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    entries = [(s, s, encode_dib(s, s, render(s))) for s in (16, 24, 32, 48)]
    path = os.path.join(root, 'src', 'icons', 'python.ico')
    with open(path, 'wb') as f:
        f.write(make_ico(entries))
    print(f"Wrote {path}")


if __name__ == '__main__':
    main()
