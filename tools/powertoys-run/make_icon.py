# Draws Images\termi-nous.png, the plugin's picture in PowerToys Run: a rounded teal square with a white prompt (">_"),
# 64 x 64, smoothed by drawing at 4 x 4 samples a pixel. Only the standard library is used.
#
#   python tools\powertoys-run\make_icon.py
import os
import struct
import zlib

SIZE, SS = 64, 4
BG, FG = (0x16, 0x8A, 0x8A), (0xFF, 0xFF, 0xFF)


def inside_rounded(x, y, r=12.0):
    cx = min(max(x, r), SIZE - r)
    cy = min(max(y, r), SIZE - r)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def near_segment(x, y, a, b, width):
    (ax, ay), (bx, by) = a, b
    dx, dy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
    px, py = ax + t * dx, ay + t * dy
    return (x - px) ** 2 + (y - py) ** 2 <= (width / 2) ** 2


SEGMENTS = [((17, 20), (31, 32)), ((31, 32), (17, 44)), ((35, 45), (48, 45))]


def pixel(px, py):
    bg = fg = 0
    for sy in range(SS):
        for sx in range(SS):
            x, y = px + (sx + 0.5) / SS, py + (sy + 0.5) / SS
            if not inside_rounded(x, y):
                continue
            if any(near_segment(x, y, a, b, 6.0) for a, b in SEGMENTS):
                fg += 1
            else:
                bg += 1
    n = SS * SS
    alpha = (bg + fg) / n
    if alpha == 0:
        return (0, 0, 0, 0)
    mix = fg / (bg + fg)
    rgb = tuple(round(BG[i] * (1 - mix) + FG[i] * mix) for i in range(3))
    return rgb + (round(alpha * 255),)


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)


raw = bytearray()
for y in range(SIZE):
    raw.append(0)
    for x in range(SIZE):
        raw += bytes(pixel(x, y))
png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', SIZE, SIZE, 8, 6, 0, 0, 0)) +
       chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'Images', 'termi-nous.png')
os.makedirs(os.path.dirname(out), exist_ok=True)
with open(out, 'wb') as f:
    f.write(png)
print(out)
