# Draws the Termi-nous application icon: the top-left of a terminal screen showing
# a dark window frame, top-left window controls, and a prompt starting with "~"
# in electric cyan followed by ">" and a glowing teal block cursor.
#
# Generates:
#   src/Termi-nous.ico                  - multi-resolution Windows icon (16 to 256 px)
#   src/Termi-nous.png                  - 256 x 256 master icon
#   tools/powertoys-run/Images/termi-nous.png - 64 x 64 PowerToys Run plugin icon
#
# Standard library only (struct, zlib, math, os).
#
#   python tools/make_icon.py

import math
import os
import struct
import zlib


def clamp(v, lo=0.0, hi=1.0):
    return max(lo, min(hi, v))


def sd_round_box(px, py, bx, by, r):
    dx = abs(px) - bx + r
    dy = abs(py) - by + r
    return math.hypot(max(dx, 0.0), max(dy, 0.0)) + min(max(dx, dy), 0.0) - r


def sd_segment(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    if l2 == 0.0:
        return math.hypot(px - ax, py - ay)
    t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / l2))
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy))


def sd_circle(px, py, cx, cy, r):
    return math.hypot(px - cx, py - cy) - r


def sd_sine_tilde(px, py, x0, y0, w, h, stroke, N=64):
    pts = []
    for i in range(N + 1):
        t = i / N
        x = x0 + t * w
        y = y0 - math.sin(t * 2.0 * math.pi) * (h / 2.0)
        pts.append((x, y))
    d_min = 1e9
    for i in range(N):
        d = sd_segment(px, py, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1])
        if d < d_min:
            d_min = d
    return d_min - stroke / 2.0


def sd_chevron(px, py, x0, y0, size, stroke):
    d1 = sd_segment(px, py, x0, y0 - size, x0 + size * 0.75, y0)
    d2 = sd_segment(px, py, x0 + size * 0.75, y0, x0, y0 + size)
    return min(d1, d2) - stroke / 2.0


def sample_scene(sx, sy):
    d_shadow = sd_round_box(sx - 128, sy - 132, 114, 114, 42)
    alpha_shadow = clamp(1.0 - d_shadow / 14.0) * 0.42
    d_win = sd_round_box(sx - 128, sy - 128, 114, 114, 42)
    if d_win > 2.0:
        a = int(alpha_shadow * 255)
        return (0, 0, 0, a) if a > 0 else (0, 0, 0, 0)

    t_y = sy / 256.0
    bg_r = int(14 * (1.0 - t_y * 0.35))
    bg_g = int(19 * (1.0 - t_y * 0.35))
    bg_b = int(28 * (1.0 - t_y * 0.3))

    # Phosphor glow around the prompt
    dist_glow = math.hypot(sx - 80, sy - 130)
    glow_alpha = clamp(1.0 - dist_glow / 100.0) * 0.08
    if sy >= 60 and glow_alpha > 0:
        bg_r = int(bg_r * (1 - glow_alpha) + 34 * glow_alpha * 2)
        bg_g = int(bg_g * (1 - glow_alpha) + 211 * glow_alpha * 2)
        bg_b = int(bg_b * (1 - glow_alpha) + 238 * glow_alpha * 2)

    # Header
    if sy < 60:
        header_t = sy / 60.0
        bg_r = int(25 - 4 * header_t)
        bg_g = int(31 - 4 * header_t)
        bg_b = int(43 - 5 * header_t)
    elif abs(sy - 60) < 1.0:
        bg_r, bg_g, bg_b = 38, 48, 66

    # Inner highlight / border
    d_border = abs(d_win + 1.0)
    if d_border < 1.5:
        rim_t = clamp(1.0 - d_border / 1.5)
        light = 1.0 if sy < 128 else 0.45
        bg_r = int(bg_r * (1 - rim_t * 0.5) + (70 * light) * rim_t * 0.5)
        bg_g = int(bg_g * (1 - rim_t * 0.5) + (100 * light) * rim_t * 0.5)
        bg_b = int(bg_b * (1 - rim_t * 0.5) + (130 * light) * rim_t * 0.5)

    # Buttons in top-left
    buttons = [
        (42, 36, 7.0, (255, 95, 86), (224, 68, 62)),
        (64, 36, 7.0, (255, 189, 46), (222, 161, 35)),
        (86, 36, 7.0, (39, 201, 63), (26, 171, 41)),
    ]
    for cx, cy, r, col, bcol in buttons:
        d_btn = sd_circle(sx, sy, cx, cy, r)
        if d_btn < 1.0:
            cov = clamp(0.5 - d_btn)
            c = bcol if d_btn > -1.2 else col
            bg_r = int(bg_r * (1 - cov) + c[0] * cov)
            bg_g = int(bg_g * (1 - cov) + c[1] * cov)
            bg_b = int(bg_b * (1 - cov) + c[2] * cov)

    # Prompt: ~
    d_tilde = sd_sine_tilde(sx, sy, 38, 128, 72, 24, 13.0)
    if d_tilde < 1.0:
        cov = clamp(0.5 - d_tilde)
        bg_r = int(bg_r * (1 - cov) + 34 * cov)
        bg_g = int(bg_g * (1 - cov) + 211 * cov)
        bg_b = int(bg_b * (1 - cov) + 238 * cov)

    # Prompt: >
    d_chev = sd_chevron(sx, sy, 128, 128, 18, 11.5)
    if d_chev < 1.0:
        cov = clamp(0.5 - d_chev)
        bg_r = int(bg_r * (1 - cov) + 248 * cov)
        bg_g = int(bg_g * (1 - cov) + 250 * cov)
        bg_b = int(bg_b * (1 - cov) + 252 * cov)

    # Cursor: block
    d_cursor = sd_round_box(sx - 172, sy - 128, 12, 20, 3.0)
    if d_cursor < 1.0:
        cov = clamp(0.5 - d_cursor)
        bg_r = int(bg_r * (1 - cov) + 20 * cov)
        bg_g = int(bg_g * (1 - cov) + 184 * cov)
        bg_b = int(bg_b * (1 - cov) + 166 * cov)

    # Line 2: faint hint
    d_l2_tilde = sd_sine_tilde(sx, sy, 38, 184, 42, 14, 7.0)
    if d_l2_tilde < 1.0:
        cov = clamp(0.5 - d_l2_tilde) * 0.22
        bg_r = int(bg_r * (1 - cov) + 34 * cov)
        bg_g = int(bg_g * (1 - cov) + 211 * cov)
        bg_b = int(bg_b * (1 - cov) + 238 * cov)

    d_l2_bar = sd_round_box(sx - 108, sy - 184, 22, 3.0, 2.0)
    if d_l2_bar < 1.0:
        cov = clamp(0.5 - d_l2_bar) * 0.15
        bg_r = int(bg_r * (1 - cov) + 140 * cov)
        bg_g = int(bg_g * (1 - cov) + 160 * cov)
        bg_b = int(bg_b * (1 - cov) + 180 * cov)

    alpha = clamp(0.5 - d_win)
    if d_win > 0.0:
        alpha = max(alpha, alpha_shadow)
    return (bg_r, bg_g, bg_b, int(alpha * 255))


def render_image(width, height, ss=1):
    pixels = []
    scale = 256.0 / width
    for y in range(height):
        for x in range(width):
            if ss <= 1:
                sx = (x + 0.5) * scale
                sy = (y + 0.5) * scale
                pixels.append(sample_scene(sx, sy))
            else:
                sr = sg = sb = sa = 0
                for v in range(ss):
                    for u in range(ss):
                        sub_x = (x + (u + 0.5) / ss) * scale
                        sub_y = (y + (v + 0.5) / ss) * scale
                        r, g, b, a = sample_scene(sub_x, sub_y)
                        sr += r * a
                        sg += g * a
                        sb += b * a
                        sa += a
                total_samples = ss * ss
                avg_a = sa / total_samples
                if avg_a > 0:
                    pixels.append((round(sr / sa), round(sg / sa), round(sb / sa), round(avg_a)))
                else:
                    pixels.append((0, 0, 0, 0))
    return pixels


def encode_png(width, height, pixels):
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        row_start = y * width
        for x in range(width):
            r, g, b, a = pixels[row_start + x]
            raw.extend((r, g, b, a))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes(raw), 9)) +
            chunk(b'IEND', b''))


def encode_dib(width, height, pixels):
    header = struct.pack('<IIIHHIIIIII', 40, width, height * 2, 1, 32, 0, width * height * 4, 0, 0, 0, 0)
    pixel_data = bytearray()
    for y in reversed(range(height)):
        row_start = y * width
        for x in range(width):
            r, g, b, a = pixels[row_start + x]
            pixel_data.extend((b, g, r, a))

    row_bytes = (width + 31) // 32 * 4
    and_mask = bytearray(row_bytes * height)
    for y in reversed(range(height)):
        row_start = y * width
        out_row = (height - 1 - y) * row_bytes
        for x in range(width):
            _, _, _, a = pixels[row_start + x]
            if a == 0:
                and_mask[out_row + (x // 8)] |= (1 << (7 - (x % 8)))

    return bytes(header + pixel_data + and_mask)


def make_ico(image_entries):
    header = struct.pack('<HHH', 0, 1, len(image_entries))
    offset = 6 + len(image_entries) * 16
    entries = bytearray()
    blobs = bytearray()
    for w, h, data in image_entries:
        bw = 0 if w >= 256 else w
        bh = 0 if h >= 256 else h
        entry = struct.pack('<BBBBHHII', bw, bh, 0, 0, 1, 32, len(data), offset + len(blobs))
        entries.extend(entry)
        blobs.extend(data)
    return bytes(header + entries + blobs)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    sizes = [16, 24, 32, 48, 64, 128, 256]
    ico_entries = []

    print("Rendering Termi-nous icon assets...")
    for s in sizes:
        ss = 2 if s <= 48 else 1
        pixels = render_image(s, s, ss=ss)
        if s <= 48:
            data = encode_dib(s, s, pixels)
        else:
            data = encode_png(s, s, pixels)
        ico_entries.append((s, s, data))

        if s == 256:
            png_path = os.path.join(root, 'src', 'Termi-nous.png')
            with open(png_path, 'wb') as f:
                f.write(encode_png(256, 256, pixels))
            print(f"  Wrote {png_path}")
        elif s == 64:
            pt_path = os.path.join(root, 'tools', 'powertoys-run', 'Images', 'termi-nous.png')
            os.makedirs(os.path.dirname(pt_path), exist_ok=True)
            with open(pt_path, 'wb') as f:
                f.write(encode_png(64, 64, pixels))
            print(f"  Wrote {pt_path}")

    ico_path = os.path.join(root, 'src', 'Termi-nous.ico')
    with open(ico_path, 'wb') as f:
        f.write(make_ico(ico_entries))
    print(f"  Wrote {ico_path} (7 resolutions)")


if __name__ == '__main__':
    main()
