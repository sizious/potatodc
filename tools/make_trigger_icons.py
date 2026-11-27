#!/usr/bin/env python3
"""
make_trigger_icons.py font.(png|pvr) OUTDIR - draw btn_l.png and btn_r.png.

32x32 icons in the style of Manifest's buttons: a grey trigger shape with a
white letter taken from the theme's own font atlas (its edge, if it has one baked in).
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from png2pvr import read_png, read_pvr, write_png

src, out = sys.argv[1], sys.argv[2]
fw, fh, font = read_pvr(src) if src.lower().endswith('.pvr') else read_png(src)

# The font atlas (as in make_font.py and src/dc/theme.c FONT_*)
FONT_TEX, PITCH, FIRST = 512, 24, 32        # 24x24 cells from code 32
COLS = FONT_TEX // PITCH                    # 21 per row
CELL = 18                                   # a glyph (16) and its edge

ICON = 32                                   # btn_*.png: ICON x ICON
LETTER_X, LETTER_Y = 8, 9                   # where the letter goes in the icon
OPAQUE = 96                                 # atlas pixels above this alpha are copied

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
    px = [(0, 0, 0, 0)] * (ICON * ICON)
    for y in range(ICON):
        for x in range(ICON):
            if inside(x, y):
                edge = not all(inside(x + dx, y + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
                px[y * ICON + x] = (EDGE if edge else LIGHT if y < 12 else BODY) + (255,)
    idx = ord(letter) - FIRST
    gx, gy = (idx % COLS) * PITCH, (idx // COLS) * PITCH
    for y in range(CELL):
        for x in range(CELL):
            r, g, b, a = font[(gy + y) * fw + gx + x]
            if a > OPAQUE:
                px[(LETTER_Y + y) * ICON + LETTER_X + x] = (r, g, b, 255)
    path = os.path.join(out, 'btn_%s.png' % letter)
    write_png(path, ICON, ICON, px)
    print(path)
