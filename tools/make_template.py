#!/usr/bin/env python3
"""
make_template.py [OUT.png] - draw the PotatoDC theme template (640x480).

Boxes = suggested panels; light bands = where text is drawn (16 px rows of
the panel layout, glyphs 16x16 + their edge); dashed = the VMU screen while
a program plays, and the copy progress bar. Draw your MAIN (and MENU, ABOUT) over it.
The coordinates are the default theme's (themes/default: menu.png's panels,
theme.ini's text, VMU screen and progress bar).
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

# The default theme (themes/default): its MENU panels (black-framed bars in
# menu.png) and where its theme.ini puts the text. The MAIN (play) screen
# has the top and help bars only; ABOUT has its own layout ([about]).
PANEL = (220, 230, 255)
PANELS = [
    (12, 15, 628, 66),     # top bar: [title]
    (12, 76, 628, 318),    # big panel: [list], [copy], [progress]
    (12, 327, 628, 408),   # middle panel: [description]
    (12, 415, 628, 466),   # bottom bar: [help]
]
for x0, y0, x1, y1 in PANELS:
    fill(x0, y0, x1, y1, PANEL, 0.10)
    box(x0, y0, x1, y1, PANEL, a=0.9)

TEXT = [
    # (x0, y0, x1, rows, row height, colour)
    (32, 32, 32 + 36 * 16, 1, 16, (255, 220, 120)),    # [title]: path / program name, 36 cols
    (32, 88, 32 + 34 * 16, 13, 16, (140, 220, 140)),   # [list]: 13 rows, 34 cols
    (32, 336, 32 + 36 * 16, 4, 16, (140, 200, 255)),   # [description]: 4 lines, 36 cols
]
for x0, y0, x1, rows, rh, col in TEXT:
    for r in range(rows):
        fill(x0, y0 + r * rh, x1, y0 + r * rh + 16, col, 0.22)

# highlight bar of the selected list row (bar_x 14, bar_width 608; translucent white)
fill(14, 88, 622, 104, (255, 255, 255), 0.18)
# list scroll arrows (arrows_x 584, arrow_up_y 84, arrow_down_y 276; 32x32)
box(584, 84, 616, 116, (255, 255, 255), dashed=True)
box(584, 276, 616, 308, (255, 255, 255), dashed=True)
# VMU screen while playing ([lcd]: x = center, y = 88, scale 9, bezel 0),
# then its status icons ([icons]: gap 2, size 16)
box(104, 88, 536, 376, (255, 255, 255), dashed=True)   # 9x = 432x288, centred
box(104, 378, 536, 394, (255, 255, 255), dashed=True)  # icon strip
# copy progress bar ([progress])
box(32, 280, 608, 292, (120, 255, 120), dashed=True)

# help bar: button icons (32 px) and labels ([help] x 24, y 424)
fill(24, 424, 616, 456, (255, 255, 255), 0.22)

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "themes", "TEMPLATE.png")
write_png(out, W, H, px)
print(out)
