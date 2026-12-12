#!/usr/bin/env python3
"""Generate Classic Mac OS 8.1 Rez icon resources (src/icon.r) for ScimitarHarness.

Emits:
  - 'SCIM' (0)   : Creator signature / owner resource
  - 'FREF' (128) : APPL -> local icon 0
  - 'BNDL' (128) : Finder bundle tying 'SCIM' -> FREF 128 & ICN# 128
  - 'ICN#' (128) : 32x32 1-bit B&W icon + mask (256 bytes)
  - 'icl4' (128) : 32x32 4-bit color icon (512 bytes, Apple clut 4)
  - 'icl8' (128) : 32x32 8-bit color icon (1024 bytes, Apple clut 8)
  - 'ics#' (128) : 16x16 1-bit B&W small icon + mask (64 bytes)
  - 'ics4' (128) : 16x16 4-bit color small icon (128 bytes, Apple clut 4)
  - 'ics8' (128) : 16x16 8-bit color small icon (256 bytes, Apple clut 8)
  - 'ICON' (128) : 32x32 1-bit icon for B&W About alert fallback (128 bytes)
  - 'cicn' (128) : 32x32 Color QuickDraw icon for About ScimitarHarness... alert
"""

import math
import os
import struct
from PIL import Image


def build_mac_clut_256():
    """Authentic Apple Mac OS System 7/8 standard 8-bit 256-color palette (clut 8)."""
    palette = []
    vals = [0xFF, 0xCC, 0x99, 0x66, 0x33, 0x00]
    for r in vals:
        for g in vals:
            for b in vals:
                if (r, g, b) == (0, 0, 0):
                    continue
                palette.append((r, g, b))
    ramp = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
    for v in ramp:
        palette.append((v, 0, 0))
    for v in ramp:
        palette.append((0, v, 0))
    for v in ramp:
        palette.append((0, 0, v))
    for v in ramp:
        palette.append((v, v, v))
    palette.append((0, 0, 0))
    assert len(palette) == 256
    return palette


# Authentic Apple Mac OS System 7/8 standard 4-bit 16-color palette (clut 4)
MAC_CLUT_16 = [
    (0xFF, 0xFF, 0xFF),  # 0: White
    (0xFC, 0xF3, 0x05),  # 1: Yellow
    (0xFF, 0x64, 0x02),  # 2: Orange
    (0xDD, 0x08, 0x06),  # 3: Red
    (0xF2, 0x08, 0x84),  # 4: Magenta
    (0x46, 0x00, 0xA5),  # 5: Purple
    (0x00, 0x00, 0xD4),  # 6: Blue
    (0x02, 0xAB, 0xEA),  # 7: Cyan
    (0x1F, 0xB7, 0x14),  # 8: Green
    (0x00, 0x64, 0x11),  # 9: Dark Green
    (0x56, 0x2C, 0x05),  # 10: Brown
    (0x90, 0x71, 0x3A),  # 11: Tan
    (0xC0, 0xC0, 0xC0),  # 12: Light Gray
    (0x80, 0x80, 0x80),  # 13: Medium Gray
    (0x40, 0x40, 0x40),  # 14: Dark Gray
    (0x00, 0x00, 0x00),  # 15: Black
]

MAC_CLUT_256 = build_mac_clut_256()


def nearest_idx(rgb, palette):
    r, g, b = rgb
    best_i = 0
    best_d = 10**9
    for i, (pr, pg, pb) in enumerate(palette):
        d = (r - pr) ** 2 + (g - pg) ** 2 + (b - pb) ** 2
        if d < best_d:
            best_d = d
            best_i = i
            if d == 0:
                break
    return best_i


def snap_256(rgb):
    return MAC_CLUT_256[nearest_idx(rgb, MAC_CLUT_256)]


def new_canvas(size=32):
    return Image.new("RGBA", (size, size), (0, 0, 0, 0))


def put(img, x, y, rgb, a=255):
    w, h = img.size
    if 0 <= x < w and 0 <= y < h:
        c = snap_256(rgb)
        img.putpixel((x, y), (c[0], c[1], c[2], a))


def get_a(img, x, y):
    w, h = img.size
    if 0 <= x < w and 0 <= y < h:
        return img.getpixel((x, y))[3]
    return 0


def add_outline(img, color=(0, 0, 0)):
    w, h = img.size
    out = img.copy()
    c = snap_256(color)
    for y in range(h):
        for x in range(w):
            if get_a(img, x, y) == 0:
                for dx, dy in [(-1, 0), (1, 0), (0, -1), (0, 1)]:
                    if get_a(img, x + dx, y + dy) > 0:
                        out.putpixel((x, y), (c[0], c[1], c[2], 255))
                        break
    return out


def quantize_to_palette(img, palette):
    w, h = img.size
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    for y in range(h):
        for x in range(w):
            r, g, b, a = img.getpixel((x, y))
            if a >= 128:
                pr, pg, pb = palette[nearest_idx((r, g, b), palette)]
                out.putpixel((x, y), (pr, pg, pb, 255))
    return out


def build_color_32():
    """32x32 8-bit color icon (icl8) — Blade & Chat Bubble."""
    img = new_canvas(32)

    # 1. Beveled white/ice-blue speech bubble (top-left)
    bubble = new_canvas(32)
    for y in range(3, 18):
        for x in range(2, 23):
            if x in (2, 22) and y in (3, 17):
                continue
            if y <= 6:
                col = (0xFF, 0xFF, 0xFF)
            elif y <= 12:
                col = (0xEE, 0xEE, 0xFF)
            elif y <= 15:
                col = (0xCC, 0xDD, 0xFF)
            else:
                col = (0x99, 0xCC, 0xFF)
            put(bubble, x, y, col)
    for x in range(4, 21):
        put(bubble, x, 3, (0xFF, 0xFF, 0xFF))
        put(bubble, x, 17, (0x66, 0x99, 0xCC))
    for y in range(5, 16):
        put(bubble, 2, y, (0xFF, 0xFF, 0xFF))
        put(bubble, 22, y, (0x66, 0x99, 0xCC))
    tail = [(4, 18), (5, 18), (6, 18), (7, 18), (4, 19), (5, 19), (6, 19), (3, 20), (4, 20), (3, 21)]
    for tx, ty in tail:
        put(bubble, tx, ty, (0x99, 0xCC, 0xFF) if tx >= 5 else (0xCC, 0xDD, 0xFF))
    # Chat text lines inside bubble
    for x in range(5, 16):
        put(bubble, x, 7, (0x33, 0x66, 0x99))
    for x in range(5, 14):
        put(bubble, x, 10, (0x66, 0x99, 0xCC))
    for x in range(5, 11):
        put(bubble, x, 13, (0x66, 0x99, 0xCC))

    bubble = add_outline(bubble, (0x00, 0x33, 0x66))
    shadow = new_canvas(32)
    for y in range(32):
        for x in range(32):
            if get_a(bubble, x, y) > 0 and get_a(bubble, x + 1, y + 1) == 0:
                put(shadow, x + 1, y + 1, (0x55, 0x55, 0x66))
    img.alpha_composite(shadow)
    img.alpha_composite(bubble)

    # 2. Curved silver scimitar blade
    blade_fill = new_canvas(32)
    blade_pts = []
    ox, oy = 0.5, 0.5
    for i in range(120):
        t = i / 119.0
        p0, p1, p2 = (9.5, 22.5), (23.5, 19.5), (29.2, 2.8)
        x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t ** 2 * p2[0]
        y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t ** 2 * p2[1]
        tx = 2 * (1 - t) * (p1[0] - p0[0]) + 2 * t * (p2[0] - p1[0])
        ty = 2 * (1 - t) * (p1[1] - p0[1]) + 2 * t * (p2[1] - p1[1])
        ln = math.hypot(tx, ty) or 1.0
        nx, ny = -ty / ln, tx / ln
        if t < 0.72:
            width = 2.0 + 1.8 * math.sin(t / 0.72 * math.pi * 0.85)
        else:
            width = max(0.3, 3.5 * ((1.0 - t) / 0.28) ** 0.85)
        blade_pts.append((x, y, nx, ny, width, t))

    for y in range(32):
        for x in range(32):
            best_d = 999.0
            best_u = 0.0
            best_t = 0.0
            for bx, by, nx, ny, bw, bt in blade_pts:
                dx = x - (bx + ox)
                dy = y - (by + oy)
                dist = math.hypot(dx, dy)
                if dist < bw + 1.2:
                    side = dx * nx + dy * ny
                    if -0.55 * bw <= side <= 0.65 * bw:
                        along = abs(dx * (-ny) + dy * nx)
                        if along <= 1.25:
                            u = (side / bw + 0.55) / 1.20
                            if dist < best_d:
                                best_d = dist
                                best_u = u
                                best_t = bt
            if best_d < 999.0:
                if best_u > 0.72 or best_t > 0.82:
                    col = (0xFF, 0xFF, 0xFF)
                elif best_u > 0.45:
                    col = (0xDD, 0xDD, 0xDD)
                elif best_u > 0.22:
                    col = (0xAA, 0xAA, 0xBB)
                else:
                    col = (0x66, 0x66, 0x88)
                put(blade_fill, x, y, col)

    blade_outlined = add_outline(blade_fill, (0x11, 0x11, 0x22))

    # 3. Gold curved crossguard + cobalt wrapped hilt
    hilt_fill = new_canvas(32)
    guard_pixels = [
        (7, 19, (0xFF, 0xEE, 0x66)), (8, 20, (0xFF, 0xCC, 0x33)), (9, 21, (0xFF, 0xCC, 0x33)),
        (10, 22, (0xFF, 0xCC, 0x00)), (11, 23, (0xCC, 0x99, 0x00)), (12, 24, (0xCC, 0x99, 0x00)),
        (13, 25, (0x99, 0x66, 0x00)), (8, 21, (0xFF, 0xFF, 0x99)), (9, 22, (0xFF, 0xCC, 0x33)),
        (10, 23, (0xCC, 0x99, 0x00)), (11, 24, (0x99, 0x66, 0x00)),
    ]
    grip_pixels = [
        (8, 23, (0x33, 0x66, 0xCC)), (7, 23, (0x66, 0x99, 0xFF)), (7, 24, (0x33, 0x66, 0xCC)),
        (6, 24, (0x33, 0x66, 0x99)), (6, 25, (0x33, 0x66, 0xCC)), (5, 25, (0x66, 0x99, 0xFF)),
        (5, 26, (0x00, 0x33, 0x99)), (4, 26, (0x33, 0x66, 0x99)),
        (3, 27, (0xFF, 0xCC, 0x33)), (4, 27, (0xCC, 0x99, 0x00)), (3, 28, (0xCC, 0x99, 0x00)),
        (4, 28, (0x99, 0x66, 0x00)), (5, 28, (0xFF, 0xCC, 0x33)),
    ]
    for gx, gy, gc in grip_pixels + guard_pixels:
        put(hilt_fill, int(round(gx + ox)), int(round(gy + oy)), gc)
    hilt_outlined = add_outline(hilt_fill, (0x00, 0x00, 0x00))

    img.alpha_composite(blade_outlined)
    img.alpha_composite(hilt_outlined)

    # 4. Crisp 4-point golden spark near the blade tip
    for dx, dy, col in [
        (25, 3, (0xFF, 0xFF, 0xFF)),
        (25, 2, (0xFF, 0xCC, 0x33)), (25, 4, (0xFF, 0xCC, 0x33)),
        (24, 3, (0xFF, 0xCC, 0x33)), (26, 3, (0xFF, 0xCC, 0x33)),
    ]:
        put(img, dx, dy, col)

    return quantize_to_palette(img, MAC_CLUT_256), bubble, blade_fill, blade_outlined, hilt_fill, hilt_outlined


def build_1bit_32(color32, bubble, blade_fill, blade_outlined, hilt_fill, hilt_outlined):
    """Hand-crafted 1-bit B&W ICN# (32x32) matching the color icon mask."""
    W = (0xFF, 0xFF, 0xFF, 255)
    B = (0x00, 0x00, 0x00, 255)
    bw = new_canvas(32)

    for y in range(32):
        for x in range(32):
            if get_a(bubble, x, y) > 0:
                is_border = any(get_a(bubble, x + dx, y + dy) == 0 for dx, dy in [(-1, 0), (1, 0), (0, -1), (0, 1)])
                bw.putpixel((x, y), B if is_border else W)
    for y in range(32):
        for x in range(32):
            if get_a(bubble, x, y) > 0 and get_a(bubble, x + 1, y + 1) == 0:
                if x + 1 < 32 and y + 1 < 32:
                    bw.putpixel((x + 1, y + 1), B)
    for x in range(5, 16):
        bw.putpixel((x, 7), B)
    for x in range(5, 14):
        bw.putpixel((x, 10), B)
    for x in range(5, 11):
        bw.putpixel((x, 13), B)

    for y in range(32):
        for x in range(32):
            if get_a(blade_outlined, x, y) > 0:
                bw.putpixel((x, y), B if get_a(blade_fill, x, y) == 0 else W)
    for sx, sy in [(13, 21), (15, 20), (17, 19), (19, 18), (21, 16), (23, 14), (25, 11), (27, 8)]:
        if get_a(blade_fill, sx, sy) > 0:
            bw.putpixel((sx, sy), B)

    for y in range(32):
        for x in range(32):
            if get_a(hilt_outlined, x, y) > 0:
                bw.putpixel((x, y), B)
    for gx, gy in [
        (8, 20), (9, 21), (10, 22), (11, 23), (12, 24), (13, 25),
        (9, 22), (10, 23), (11, 24),
        (7, 24), (6, 25), (5, 26),
        (4, 28),
    ]:
        bw.putpixel((gx, gy), W)

    for sx, sy, c in [(25, 2, B), (25, 4, B), (24, 3, B), (26, 3, B), (25, 3, W)]:
        bw.putpixel((sx, sy), c)

    mask = new_canvas(32)
    for y in range(32):
        for x in range(32):
            if get_a(color32, x, y) > 0 or get_a(bw, x, y) > 0:
                mask.putpixel((x, y), B)
                if get_a(bw, x, y) == 0:
                    bw.putpixel((x, y), B)

    return bw, mask


def build_16():
    """16x16 color (ics8), 1-bit B&W (ics#), and mask."""
    s = new_canvas(16)
    bubble = new_canvas(16)
    for y in range(2, 11):
        for x in range(2, 12):
            if x in (2, 11) and y in (2, 10):
                continue
            put(bubble, x, y, (0xFF, 0xFF, 0xFF) if y < 7 else (0xCC, 0xDD, 0xFF))
    put(bubble, 3, 11, (0x99, 0xCC, 0xFF))
    put(bubble, 4, 11, (0x99, 0xCC, 0xFF))
    for x in range(4, 9):
        put(bubble, x, 5, (0x33, 0x66, 0x99))
    for x in range(4, 8):
        put(bubble, x, 7, (0x66, 0x99, 0xCC))
    bubble_o = add_outline(bubble, (0x00, 0x33, 0x66))
    s.alpha_composite(bubble_o)

    blade_pts = [
        (14, 1, (0xFF, 0xFF, 0xFF)), (14, 2, (0xFF, 0xFF, 0xFF)),
        (13, 3, (0xFF, 0xFF, 0xFF)), (14, 3, (0xDD, 0xDD, 0xDD)),
        (12, 4, (0xFF, 0xFF, 0xFF)), (13, 4, (0xDD, 0xDD, 0xDD)),
        (12, 5, (0xDD, 0xDD, 0xDD)), (13, 5, (0xAA, 0xAA, 0xAA)),
        (11, 6, (0xFF, 0xFF, 0xFF)), (12, 6, (0xCC, 0xCC, 0xCC)),
        (10, 7, (0xFF, 0xFF, 0xFF)), (11, 7, (0xCC, 0xCC, 0xCC)),
        (9, 8, (0xFF, 0xFF, 0xFF)), (10, 8, (0xAA, 0xAA, 0xAA)),
        (8, 9, (0xDD, 0xDD, 0xDD)), (9, 9, (0xAA, 0xAA, 0xAA)),
        (7, 10, (0xDD, 0xDD, 0xDD)), (8, 10, (0x88, 0x88, 0x88)),
    ]
    b16_fill = new_canvas(16)
    for x, y, c in blade_pts:
        put(b16_fill, x, y, c)
    b16_o = add_outline(b16_fill, (0x00, 0x00, 0x00))
    s.alpha_composite(b16_o)

    hilt_pts = [
        (5, 10, (0xFF, 0xCC, 0x33)), (6, 11, (0xFF, 0xCC, 0x00)), (7, 12, (0xCC, 0x99, 0x00)),
        (5, 12, (0x33, 0x66, 0xCC)), (4, 13, (0x33, 0x66, 0xCC)), (3, 14, (0xFF, 0xCC, 0x33)),
    ]
    h16_fill = new_canvas(16)
    for x, y, c in hilt_pts:
        put(h16_fill, x, y, c)
    h16_o = add_outline(h16_fill, (0x00, 0x00, 0x00))
    s.alpha_composite(h16_o)
    color16 = quantize_to_palette(s, MAC_CLUT_256)

    W = (0xFF, 0xFF, 0xFF, 255)
    B = (0x00, 0x00, 0x00, 255)
    bw16 = new_canvas(16)
    for y in range(16):
        for x in range(16):
            if get_a(bubble_o, x, y) > 0:
                bw16.putpixel((x, y), B if get_a(bubble, x, y) == 0 else W)
    for x in range(4, 9):
        bw16.putpixel((x, 5), B)
    for x in range(4, 8):
        bw16.putpixel((x, 7), B)
    for y in range(16):
        for x in range(16):
            if get_a(b16_o, x, y) > 0:
                bw16.putpixel((x, y), B if get_a(b16_fill, x, y) == 0 else W)
    for y in range(16):
        for x in range(16):
            if get_a(h16_o, x, y) > 0:
                bw16.putpixel((x, y), B)
    for gx, gy in [(5, 10), (6, 11), (7, 12), (3, 14)]:
        bw16.putpixel((gx, gy), W)

    mask16 = new_canvas(16)
    for y in range(16):
        for x in range(16):
            if get_a(color16, x, y) > 0 or get_a(bw16, x, y) > 0:
                mask16.putpixel((x, y), B)
                if get_a(bw16, x, y) == 0:
                    bw16.putpixel((x, y), B)

    return color16, bw16, mask16


def map_4bit_index(r, g, b):
    """Map an 8-bit icon color to Apple 4-bit CLUT index (0..15)."""
    if (r, g, b) == (0x00, 0x00, 0x00) or (r <= 0x22 and g <= 0x22 and b <= 0x33):
        return 15  # Black
    if r == 0xFF and g == 0xFF and b == 0xFF:
        return 0   # White
    if r == 0xFF and g >= 0xCC and b <= 0x99:
        return 1   # Yellow (gold highlight)
    if r >= 0xCC and g >= 0x99 and b == 0x00:
        return 11  # Tan/Gold midtone
    if r == 0x99 and g == 0x66 and b == 0x00:
        return 10  # Brown/Bronze shadow
    if (r, g, b) in ((0x66, 0x66, 0x99), (0x55, 0x55, 0x66), (0x66, 0x66, 0x88)):
        return 13  # Medium Gray (blade spine & drop shadow)
    if (r, g, b) in ((0xAA, 0xAA, 0xAA), (0x99, 0x99, 0xCC), (0xAA, 0xAA, 0xBB)):
        return 12  # Light Gray (blade steel)
    if b >= 0xCC and r <= 0x66 and g <= 0x99:
        return 6   # Cobalt Blue (hilt / chat lines)
    if b >= 0xCC and r >= 0x99 and g >= 0xCC:
        return 0 if (r >= 0xEE and g >= 0xEE) else 12
    if r <= 0x66 and g >= 0x66 and b >= 0x99:
        return 6 if g <= 0x66 else 7
    if r == 0x00 and g == 0x33 and b == 0x66:
        return 15
    if r >= 0xCC and g >= 0xCC and b >= 0xCC:
        return 12
    if r >= 0x88 and g >= 0x88 and b >= 0x88:
        return 13
    return 14


def encode_1bit(img):
    """Pack a 1-bit B&W or mask image (black pixel = 1, white/transparent = 0)."""
    w, h = img.size
    assert w % 8 == 0
    out = bytearray()
    for y in range(h):
        for bx in range(0, w, 8):
            byte = 0
            for bit in range(8):
                r, g, b, a = img.getpixel((bx + bit, y))
                if a >= 128 and r < 128:
                    byte |= 1 << (7 - bit)
            out.append(byte)
    return bytes(out)


def encode_4bit(color_img):
    """Pack a 4-bit color icon (2 pixels per byte, high nibble first, 0 for transparent)."""
    w, h = color_img.size
    assert w % 2 == 0
    out = bytearray()
    for y in range(h):
        for x in range(0, w, 2):
            r0, g0, b0, a0 = color_img.getpixel((x, y))
            r1, g1, b1, a1 = color_img.getpixel((x + 1, y))
            i0 = map_4bit_index(r0, g0, b0) if a0 >= 128 else 0
            i1 = map_4bit_index(r1, g1, b1) if a1 >= 128 else 0
            out.append((i0 << 4) | i1)
    return bytes(out)


def encode_8bit(color_img):
    """Pack an 8-bit color icon using Apple standard 256-color CLUT (0 for transparent)."""
    w, h = color_img.size
    out = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b, a = color_img.getpixel((x, y))
            idx = nearest_idx((r, g, b), MAC_CLUT_256) if a >= 128 else 0
            out.append(idx)
    return bytes(out)


def encode_cicn(color32, bw32, mask32):
    """Encode a Classic Mac Color QuickDraw 'cicn' resource (32x32, 8-bit compact CLUT)."""
    # Build compact color table (index 0 = white for transparent/outside mask)
    colors = [(0xFF, 0xFF, 0xFF)]
    color_to_idx = {(0xFF, 0xFF, 0xFF): 0}
    pix = bytearray()
    for y in range(32):
        for x in range(32):
            r, g, b, a = color32.getpixel((x, y))
            if a < 128:
                pix.append(0)
            else:
                rgb = (r, g, b)
                if rgb not in color_to_idx:
                    color_to_idx[rgb] = len(colors)
                    colors.append(rgb)
                pix.append(color_to_idx[rgb])

    # 1. PixMap (50 bytes)
    pixmap = struct.pack(
        ">IHhhhhHHIIIHHHHIII",
        0,           # baseAddr
        0x8020,      # rowBytes = 32 | 0x8000 (PixMap flag)
        0, 0, 32, 32,# bounds (top, left, bottom, right)
        0,           # pmVersion
        0,           # packType
        0,           # packSize
        0x00480000,  # hRes (72 dpi Fixed)
        0x00480000,  # vRes (72 dpi Fixed)
        0,           # pixelType (indexed)
        8,           # pixelSize (8-bit)
        1,           # cmpCount
        8,           # cmpSize
        0,           # planeBytes
        0,           # pmTable
        0,           # pmReserved
    )
    assert len(pixmap) == 50

    # 2. Mask BitMap (14 bytes) + 3. B&W BitMap (14 bytes)
    bitmap_hdr = struct.pack(">IHhhhh", 0, 4, 0, 0, 32, 32)
    assert len(bitmap_hdr) == 14

    # 4. iconData handle placeholder (4 bytes)
    icon_data_ptr = struct.pack(">I", 0)

    # 5. Mask data (128 bytes) + 6. B&W data (128 bytes)
    mask_bytes = encode_1bit(mask32)
    bw_bytes = encode_1bit(bw32)
    assert len(mask_bytes) == 128 and len(bw_bytes) == 128

    # 7. ColorTable
    ct_hdr = struct.pack(">IHH", 0, 0, len(colors) - 1)
    ct_entries = bytearray()
    for i, (r, g, b) in enumerate(colors):
        ct_entries += struct.pack(">HHHH", i, r * 257, g * 257, b * 257)

    return pixmap + bitmap_hdr + bitmap_hdr + icon_data_ptr + mask_bytes + bw_bytes + ct_hdr + bytes(ct_entries) + bytes(pix)


def format_rez_hex(data, indent="    ", bytes_per_line=16):
    lines = []
    for i in range(0, len(data), bytes_per_line):
        chunk = data[i:i + bytes_per_line]
        groups = [chunk[j:j + 2].hex().upper() for j in range(0, len(chunk), 2)]
        lines.append(f'{indent}$"{" ".join(groups)}"')
    return "\n".join(lines)


def main():
    c32, bubble, bf, bo, hf, ho = build_color_32()
    bw32, mask32 = build_1bit_32(c32, bubble, bf, bo, hf, ho)
    c16, bw16, mask16 = build_16()

    icn_hash = encode_1bit(bw32) + encode_1bit(mask32)
    icl4 = encode_4bit(c32)
    icl8 = encode_8bit(c32)
    ics_hash = encode_1bit(bw16) + encode_1bit(mask16)
    ics4 = encode_4bit(c16)
    ics8 = encode_8bit(c16)
    icon_1bit = encode_1bit(bw32)
    cicn = encode_cicn(c32, bw32, mask32)

    assert len(icn_hash) == 256
    assert len(icl4) == 512
    assert len(icl8) == 1024
    assert len(ics_hash) == 64
    assert len(ics4) == 128
    assert len(ics8) == 256
    assert len(icon_1bit) == 128

    root_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    out_path = os.path.join(root_dir, "src", "icon.r")

    rez = f'''/* Auto-generated by scripts/generate_icon.py -- do not edit hex by hand.
 * ScimitarHarness Classic Mac OS 8.1 icon suite ("Blade & Chat Bubble")
 * Creator: 'SCIM' | Finder bundle (BNDL/FREF) + full 32x32 & 16x16 icon family + About cicn
 */

#include "Types.r"

/* Creator signature / owner resource (displayed in Finder Get Info) */
data 'SCIM' (0, "Owner resource") {{
    $"13" "ScimitarHarness 1.1"
}};

resource 'FREF' (128) {{
    'APPL',
    0,
    ""
}};

resource 'BNDL' (128) {{
    'SCIM',
    0,
    {{
        'ICN#', {{ 0, 128 }};
        'FREF', {{ 0, 128 }}
    }}
}};

/* 32x32 1-bit B&W icon + mask (256 bytes) */
data 'ICN#' (128, purgeable) {{
{format_rez_hex(icn_hash)}
}};

/* 32x32 4-bit color icon (512 bytes, Apple 16-color clut 4) */
data 'icl4' (128, purgeable) {{
{format_rez_hex(icl4)}
}};

/* 32x32 8-bit color icon (1024 bytes, Apple 256-color clut 8) */
data 'icl8' (128, purgeable) {{
{format_rez_hex(icl8)}
}};

/* 16x16 1-bit B&W small icon + mask (64 bytes) */
data 'ics#' (128, purgeable) {{
{format_rez_hex(ics_hash)}
}};

/* 16x16 4-bit color small icon (128 bytes, Apple 16-color clut 4) */
data 'ics4' (128, purgeable) {{
{format_rez_hex(ics4)}
}};

/* 16x16 8-bit color small icon (256 bytes, Apple 256-color clut 8) */
data 'ics8' (128, purgeable) {{
{format_rez_hex(ics8)}
}};

/* 32x32 1-bit icon (128 bytes, About alert B&W fallback) */
data 'ICON' (128, purgeable) {{
{format_rez_hex(icon_1bit)}
}};

/* 32x32 Color QuickDraw icon (About ScimitarHarness... alert) */
data 'cicn' (128, purgeable) {{
{format_rez_hex(cicn)}
}};
'''
    with open(out_path, "w", encoding="ascii") as f:
        f.write(rez)
    print(f"Wrote {out_path} ({len(rez)} bytes, cicn={len(cicn)} bytes)")


if __name__ == "__main__":
    main()
