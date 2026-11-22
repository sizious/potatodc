#!/usr/bin/env python3
"""
make_trigger_icons.py FONT.(png|PVR) OUTDIR - draw BTN_L.png and BTN_R.png.

32x32 icons in the style of Manifest's buttons: a grey trigger shape with a
white letter taken from the theme's own font atlas (its edge, if it has one baked in).
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from png2pvr import read_png, read_pvr, write_png

src, out = sys.argv[1], sys.argv[2]
fw, fh, font = read_pvr(src) if src.lower().endswith('.pvr') else read_png(src)

BODY, EDGE, LIGHT = (150, 146, 160), (90, 86, 100), (205, 200, 214)

def inside(x, y):
    """trigger shape: rounded top, flat bottom, 26x20 at (3, 7)"""
    if not (3 <= x < 29 and 7 <= y < 27):
        return False
    r = 7
    for cx in (3 + r, 28 - r):
        if y < 7 + r and (x < 3 + r and cx == 3 + r or x > 28 - r and cx == 28 - r):
            return (x - cx) ** 2 + (y - (7 + r)) ** 2 <= r * r
    return True

for letter in 'LR':
    px = [(0, 0, 0, 0)] * (32 * 32)
    for y in range(32):
        for x in range(32):
            if inside(x, y):
                edge = not all(inside(x + dx, y + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
                px[y * 32 + x] = (EDGE if edge else LIGHT if y < 12 else BODY) + (255,)
    idx = ord(letter) - 32
    gx, gy = (idx % 21) * 24, (idx // 21) * 24
    for y in range(18):
        for x in range(18):
            r, g, b, a = font[(gy + y) * fw + gx + x]
            if a > 96:
                px[(9 + y) * 32 + 8 + x] = (r, g, b, 255)
    path = os.path.join(out, 'BTN_%s.png' % letter)
    write_png(path, 32, 32, px)
    print(path)
