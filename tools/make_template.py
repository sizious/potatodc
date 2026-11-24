#!/usr/bin/env python3
"""
make_template.py [OUT.png] - draw the PotatoDC theme template (640x480).

Boxes = suggested panels; light bands = where text is drawn (16 px rows of
the panel layout, glyphs 16x16 + their edge); dashed = the VMU screen while
a program plays, and the copy progress bar. Draw your MAIN (and MENU, ABOUT) over it.
The panels are the Manifest layout defaults (src/dc/theme.c); the VMU screen
is where themes/default/THEME.INI puts it.
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from png2pvr import write_png

W, H = 640, 480
px = [(0, 0, 0, 255)] * (W * H)

def put(x, y, c, a=1.0):
    if 0 <= x < W and 0 <= y < H:
        o = px[y * W + x]
        px[y * W + x] = tuple(int(o[i] * (1 - a) + c[i] * a) for i in range(3)) + (255,)

def fill(x0, y0, x1, y1, c, a=1.0):
    for y in range(y0, y1):
        for x in range(x0, x1):
            put(x, y, c, a)

def box(x0, y0, x1, y1, c, dashed=False, a=1.0):
    for x in range(x0, x1):
        if not dashed or (x // 4) % 2 == 0:
            put(x, y0, c, a); put(x, y1 - 1, c, a)
    for y in range(y0, y1):
        if not dashed or (y // 4) % 2 == 0:
            put(x0, y, c, a); put(x1 - 1, y, c, a)

# background gradient
for y in range(H):
    c = (16 + y // 12, 24 + y // 10, 60 + y // 5)
    fill(0, y, W, y + 1, c)

# title-safe area (10%): keep important things inside
box(32, 24, 608, 456, (90, 90, 90), dashed=True)

# logo area
fill(8, 4, 632, 52, (255, 255, 255), 0.08)
box(8, 4, 632, 52, (200, 200, 200), a=0.6)

PANEL = (220, 230, 255)
ZONES = [
    # (box, text rows, text x0, x1, colour)
    ((8, 56, 632, 84),   range(4, 5),   32, 608, (255, 220, 120)),   # A: path / program name
    ((8, 88, 632, 272),  range(6, 16),  32, 608, (140, 220, 140)),   # B: list (10 rows)
    ((8, 280, 484, 428), range(19, 25), 32, 480, (140, 200, 255)),   # C: description (28 cols)
    ((492, 280, 632, 428), range(19, 25), 496, 624, (255, 160, 200)),# D: sound / exit (8 cols)
]
for (x0, y0, x1, y1), rows, tx0, tx1, col in ZONES:
    fill(x0, y0, x1, y1, PANEL, 0.10)
    box(x0, y0, x1, y1, PANEL, a=0.9)
    for r in rows:
        fill(tx0, r * 16, tx1, r * 16 + 16, col, 0.22)

# highlight bar of the selected list row (drawn by PotatoDC, translucent white)
fill(8, 6 * 16 - 1, 632, 6 * 16 + 17, (255, 255, 255), 0.18)
# VMU screen while playing (themes/default/THEME.INI [lcd]: x = center, y = 88,
# scale 9, bezel 0), then its status icons ([icons]: gap 2, size 16)
box(104, 88, 536, 376, (255, 255, 255), dashed=True)   # 9x = 432x288, centred
box(104, 378, 536, 394, (255, 255, 255), dashed=True)  # icon strip
# copy progress bar
box(32, 232, 608, 244, (120, 255, 120), dashed=True)

# help bar: button icons and labels, in the bottom strip
fill(0, 436, W, H, (255, 255, 255), 0.06)
fill(24, 440, 616, 472, (255, 255, 255), 0.22)            # icons 32 px + labels

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "themes", "TEMPLATE.png")
write_png(out, W, H, px)
print(out)
