#!/usr/bin/env python3
"""
make_font.py - Build font.png, the Manifest bitmap font atlas.

Atlas: 512x512 RGBA, cell pitch 24, 21 columns, glyphs for codes 32..255.
 - 32..126   : ASCII from Topaz_a500 TTF (original pipeline: render at
               size 16 on an 8x16 canvas -> binarize -> NEAREST x2 wide)
 - 127..255  : CP437. Box drawing / shades / blocks (0xB0-0xDF) and a few
               symbols are drawn procedurally on the logical 8x8 grid;
               letters and symbols present in the TTF use the same
               pipeline as ASCII. Unsupported codes stay transparent.
Glyphs are white on transparent, with no edge: PotatoDC adds it when it loads
the font ([theme] font_edge in theme.ini: a 2 px black outline by default).
--shadow bakes the old drop shadow instead (opaque black, offset +2,+2), for
a theme with font_edge = font. Graphics glyphs (0xB0-0xDF) never get one, so
runs of blocks/lines tile seamlessly and shades keep their transparency holes.

Usage: make_font.py [--shadow]   (writes font.png)
"""
import sys
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

TEX     = 512
PITCH   = 24
GLYPH   = 16            # glyph advance basis (8x8 Topaz doubled)
SHADOW  = 2             # drop shadow offset (1 Topaz pixel doubled)
CELL    = GLYPH + SHADOW
BAKE_SHADOW = '--shadow' in sys.argv[1:]
COLS    = TEX // PITCH  # 21
FIRST, LAST = 32, 255

TTF = "Topaz_a500.ttf"
font = ImageFont.truetype(TTF, 16)          # native: 8 wide x 16 tall
cmap = TTFont(TTF).getBestCmap()

GFX_FIRST, GFX_LAST = 0xB0, 0xDF

# --- Procedural CP437 graphics on the logical 8x8 grid -----------------------
# Box drawing tracks: single line = index 3; double lines = indexes 2 and 4.
# Each entry is a list of strokes: ('h', y, x0, x1) or ('v', x, y0, y1),
# logical coordinates 0..7 inclusive.
BOX = {
    0xB3: [('v',3,0,7)],                                            # |
    0xB4: [('v',3,0,7), ('h',3,0,3)],
    0xB5: [('v',3,0,7), ('h',2,0,3), ('h',4,0,3)],
    0xB6: [('v',2,0,7), ('v',4,0,7), ('h',3,0,2)],
    0xB7: [('h',3,0,4), ('v',2,3,7), ('v',4,3,7)],
    0xB8: [('v',3,2,7), ('h',2,0,3), ('h',4,0,3)],
    0xB9: [('v',4,0,7), ('v',2,0,2), ('v',2,4,7), ('h',2,0,2), ('h',4,0,2)],
    0xBA: [('v',2,0,7), ('v',4,0,7)],
    0xBB: [('h',2,0,4), ('v',4,2,7), ('h',4,0,2), ('v',2,4,7)],
    0xBC: [('h',4,0,4), ('v',4,0,4), ('h',2,0,2), ('v',2,0,2)],
    0xBD: [('v',2,0,3), ('v',4,0,3), ('h',3,0,4)],
    0xBE: [('h',2,0,3), ('h',4,0,3), ('v',3,0,4)],
    0xBF: [('h',3,0,3), ('v',3,3,7)],                               # corner
    0xC0: [('v',3,0,3), ('h',3,3,7)],
    0xC1: [('v',3,0,3), ('h',3,0,7)],
    0xC2: [('v',3,3,7), ('h',3,0,7)],
    0xC3: [('v',3,0,7), ('h',3,3,7)],
    0xC4: [('h',3,0,7)],                                            # -
    0xC5: [('v',3,0,7), ('h',3,0,7)],
    0xC6: [('v',3,0,7), ('h',2,3,7), ('h',4,3,7)],
    0xC7: [('v',2,0,7), ('v',4,0,7), ('h',3,4,7)],
    0xC8: [('v',2,0,4), ('h',4,2,7), ('v',4,0,2), ('h',2,4,7)],
    0xC9: [('v',2,2,7), ('h',2,2,7), ('v',4,4,7), ('h',4,4,7)],
    0xCA: [('h',4,0,7), ('h',2,0,2), ('h',2,4,7), ('v',2,0,2), ('v',4,0,2)],
    0xCB: [('h',2,0,7), ('h',4,0,2), ('h',4,4,7), ('v',2,4,7), ('v',4,4,7)],
    0xCC: [('v',2,0,7), ('v',4,0,2), ('v',4,4,7), ('h',2,4,7), ('h',4,4,7)],
    0xCD: [('h',2,0,7), ('h',4,0,7)],                               # =
    0xCE: [('v',2,0,2), ('v',2,4,7), ('v',4,0,2), ('v',4,4,7),
           ('h',2,0,2), ('h',2,4,7), ('h',4,0,2), ('h',4,4,7)],
    0xCF: [('h',2,0,7), ('h',4,0,7), ('v',3,0,2)],
    0xD0: [('v',2,0,3), ('v',4,0,3), ('h',3,0,7)],
    0xD1: [('h',2,0,7), ('h',4,0,7), ('v',3,4,7)],
    0xD2: [('v',2,3,7), ('v',4,3,7), ('h',3,0,7)],
    0xD3: [('v',2,0,3), ('v',4,0,3), ('h',3,2,7)],
    0xD4: [('v',3,0,4), ('h',2,3,7), ('h',4,3,7)],
    0xD5: [('v',3,2,7), ('h',2,3,7), ('h',4,3,7)],
    0xD6: [('v',2,3,7), ('v',4,3,7), ('h',3,2,7)],
    0xD7: [('v',2,0,7), ('v',4,0,7), ('h',3,0,7)],
    0xD8: [('v',3,0,7), ('h',2,0,7), ('h',4,0,7)],
    0xD9: [('v',3,0,3), ('h',3,0,3)],
    0xDA: [('v',3,3,7), ('h',3,3,7)],
}

def logical_pattern(code):
    """Return an 8x8 boolean grid for a procedural CP437 glyph, or None."""
    g = [[False]*8 for _ in range(8)]
    if code == 0xB0:                                    # light shade 25%
        for y in range(8):
            for x in range(8):
                g[y][x] = (y % 2 == 0 and x % 4 == 0) or \
                          (y % 2 == 1 and x % 4 == 2)
    elif code == 0xB1:                                  # medium shade 50%
        for y in range(8):
            for x in range(8):
                g[y][x] = (x + y) % 2 == 0
    elif code == 0xB2:                                  # dark shade 75%
        for y in range(8):
            for x in range(8):
                g[y][x] = not ((y % 2 == 0 and x % 4 == 2) or
                               (y % 2 == 1 and x % 4 == 0))
    elif code == 0xDB:                                  # full block
        for y in range(8):
            for x in range(8): g[y][x] = True
    elif code == 0xDC:                                  # lower half
        for y in range(4, 8):
            for x in range(8): g[y][x] = True
    elif code == 0xDD:                                  # left half
        for y in range(8):
            for x in range(4): g[y][x] = True
    elif code == 0xDE:                                  # right half
        for y in range(8):
            for x in range(4, 8): g[y][x] = True
    elif code == 0xDF:                                  # upper half
        for y in range(4):
            for x in range(8): g[y][x] = True
    elif code in BOX:
        for stroke in BOX[code]:
            kind, a, b0, b1 = stroke
            for t in range(b0, b1 + 1):
                if kind == 'h': g[a][t] = True
                else:           g[t][a] = True
    elif code == 0xFE:                                  # black square
        for y in range(2, 6):
            for x in range(2, 6): g[y][x] = True
    elif code == 0xF9:                                  # bullet operator
        for y in range(3, 5):
            for x in range(3, 5): g[y][x] = True
    elif code == 0x7F:                                  # house
        for x in range(1, 7): g[3][x] = True            # roof base
        g[2][2] = g[2][3] = g[2][4] = g[2][5] = True
        g[1][3] = g[1][4] = True
        for y in range(3, 8):
            g[y][1] = g[y][6] = True                    # walls
        for x in range(1, 7): g[7][x] = True            # floor
    else:
        return None
    return g

def mask_from_logical(g):
    """Logical 8x8 -> 16x16 'L' mask (each logical pixel = 2x2)."""
    m = Image.new('L', (16, 16), 0)
    px = m.load()
    for y in range(8):
        for x in range(8):
            if g[y][x]:
                for dy in range(2):
                    for dx in range(2):
                        px[x*2+dx, y*2+dy] = 255
    return m

def mask_from_ttf(code):
    """CP437 code -> 16x16 'L' mask via the original TTF pipeline, or None."""
    u = ord(bytes([code]).decode('cp437'))
    if u not in cmap:
        return None
    t = Image.new('L', (8, 16), 0)
    ImageDraw.Draw(t).text((0, 0), chr(u), font=font, fill=255)
    t = t.point(lambda v: 255 if v > 127 else 0)
    return t.resize((16, 16), Image.NEAREST)            # 1x2 px -> 2x2 px

# --- Build the atlas ----------------------------------------------------------
atlas = Image.new('RGBA', (TEX, TEX), (0, 0, 0, 0))
covered, blank = [], []

for code in range(FIRST, LAST + 1):
    idx = code - FIRST
    cx = (idx % COLS) * PITCH
    cy = (idx // COLS) * PITCH

    is_gfx = GFX_FIRST <= code <= GFX_LAST
    if is_gfx or code in (0x7F, 0xF9, 0xFE):
        g = logical_pattern(code)
        mask = mask_from_logical(g) if g else None
    else:
        mask = mask_from_ttf(code)

    if mask is None or mask.getbbox() is None:
        if code != 32:
            blank.append(code)
        continue
    covered.append(code)

    cell = Image.new('RGBA', (CELL, CELL), (0, 0, 0, 0))
    if BAKE_SHADOW and not is_gfx:
        # shadow first (opaque black, offset +2,+2)...
        cell.paste((0, 0, 0, 255), (SHADOW, SHADOW), mask)
    # ...then the white glyph on top
    cell.paste((255, 255, 255, 255), (0, 0), mask)
    atlas.paste(cell, (cx, cy))

atlas.save('font.png')
print('glyphs: %d  blank: %s' % (len(covered),
      ' '.join('%02X' % b for b in blank)))
