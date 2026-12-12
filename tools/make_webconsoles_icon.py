# Draws the Web Consoles plugin icon: a globe (outline, equator, two latitudes and a meridian ellipse) in sky
# blue, matching the plugin's section colour.
#
# Generates src/icons/webconsoles.ico at 16, 24, 32 and 48 px, the sizes the other plugin icons carry.
#
# Standard library only; reuses the encoders in make_icon.py.
#
#   python tools/make_webconsoles_icon.py

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_icon import encode_dib, make_ico  # noqa: E402

COLOR = (0x18, 0xBC, 0xF2)  # 0x18BCF2, the section colour


def coverage(px, py, size):
    """How much of the stroke covers the point (0..1), in a 1x1 box scaled to `size` pixels."""
    stroke = max(1.0 / size * 1.6, 0.075)
    half = stroke / 2
    cx = cy = 0.5
    r = 0.42
    dx, dy = px - cx, py - cy
    d = math.hypot(dx, dy)
    best = abs(d - r)  # outline
    if d <= r + half:
        best = min(best, abs(dy))  # equator
        # The two latitudes, at a third of the radius above and below.
        for lat in (-r * 0.55, r * 0.55):
            if abs(dx) <= math.sqrt(max(r * r - lat * lat, 0.0)):
                best = min(best, abs(dy - lat))
        best = min(best, abs(dx))  # central meridian
        # A meridian ellipse, half as wide as the globe.
        a, b = r * 0.48, r
        if b > 0:
            e = math.hypot(dx / a, dy / b)
            if e > 0:
                best = min(best, abs(e - 1.0) * min(a, b))
    pixel = 1.0 / size
    return max(0.0, min(1.0, (half - best) / pixel + 0.5))


def render(size, ss=4):
    pixels = []
    for y in range(size):
        for x in range(size):
            total = 0.0
            for v in range(ss):
                for u in range(ss):
                    total += coverage((x + (u + 0.5) / ss) / size, (y + (v + 0.5) / ss) / size, size)
            a = round(255 * total / (ss * ss))
            pixels.append((*COLOR, a) if a else (0, 0, 0, 0))
    return pixels


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    entries = [(s, s, encode_dib(s, s, render(s))) for s in (16, 24, 32, 48)]
    path = os.path.join(root, 'src', 'icons', 'webconsoles.ico')
    with open(path, 'wb') as f:
        f.write(make_ico(entries))
    print(f"Wrote {path}")


if __name__ == '__main__':
    main()
