# PotatoDC themes

A theme is a folder here. `make` builds `themes/default` in by default;
`make THEME=themes/mytheme` picks another, `THEME=` builds none (plain look).
Inside PotatoDC the folder becomes `/rd/THEME`.

**Without rebuilding**: in normal mode, a `POTATODC` folder at the root of the
SD card, the disc or the PC (dcload) with the same kind of files overrides the
built-in theme, file by file: each file found replaces the built-in one, the
others stay. They are read in the order PC, disc, SD card, so the SD card wins.
Images can be `.PNG` or `.PVR` there too (a `.PVR` is used when both exist);
PNGs are decoded at start-up with the same size rules as below, and a file of
another size is skipped (the serial console says why). A `THEME.INI` there
replaces the built-in layout. One-program discs (standalone mode) only use
their built-in theme.

## Files

All optional. Each image can be a `.png` (converted when building, or decoded
at start-up in a `POTATODC` folder) or a `.PVR` (copied; Manifest's files made
with DOSPVR work). File names are not case-sensitive (`bkgnd.png` is fine).

| File | Size | What |
|---|---|---|
| `THEME.INI` | | layout and colours (below) |
| `BKGND` | 640x480 (1:1) or a 256/512/1024 square (stretched) | background; with `MENU`, only the play screen's |
| `MENU` | like `BKGND` | background of the file list, the menu and the copy screen (and the credits, without `CREDITS`); without it, `BKGND` is used everywhere |
| `CREDITS` | like `BKGND` | background of the credits screen; without it, `MENU` (or `BKGND`) |
| `FONT` | 512x512 | bitmap font atlas (below) |
| `SPLASH` | like `BKGND` | splash screen, normal mode only: fades in and out at start-up (a button skips it). Without it: the name in the theme font |
| `BTN_A`, `BTN_B`, `BTN_X`, `BTN_Y`, `BTN_STR`, `BTN_DPUD`, `BTN_DPLR` | 32x32 | help bar icons (START, D-pad up/down, D-pad left/right) |
| `BTN_L`, `BTN_R` | 32x32 | trigger icons; not shown at the moment (L and R are not used) |
| `CURSOR` | 32x32 | drawn left of the selected row if `[list] cursor_x` is set |
| `ARROW_UP`, `ARROW_DN` | 32x32 | shown when the list or the credits scroll |
| `CREDITS.TXT` | | text added after PotatoDC's own lines on the credits screen (START menu, Credits): plain text, one line per line, long lines are wrapped to the `[credits]` width, empty lines are kept. For example the theme's name and its author |

With `BKGND` (or `MENU`) **and** `FONT` PotatoDC uses the theme layout; without them, its
plain layout. A missing icon is replaced by its name as text ("A:"). PNGs:
RGB or RGBA (with transparency for the font and the icons, kept as
ARGB4444); for the build, 8-bit and not interlaced (any PNG works when
decoded at start-up).
`tools/make_trigger_icons.py FONT.PVR dir` draws `BTN_L` / `BTN_R` in the
style of Manifest's buttons, with the letters of the given font.

## THEME.INI

`[section]` then `key = value`; `;` starts a comment. Pixels on the 640x480
screen, colours `#RRGGBB` or `#AARRGGBB`. Missing keys keep the default,
which is the Manifest layout (`dreamagain/THEME.INI` lists most keys,
`default/THEME.INI` uses `MENU`, `CREDITS` and the per-screen sections).

| Section | Keys |
|---|---|
| `[theme]` | `font_size` (px per character; the atlas glyphs are 16) |
| `[colors]` | `text`, `dim`, `light`, `highlight`, `error`, `ok`, `bar` (list highlight, use alpha), `lcd_off` (VMU screen), `lcd_on` (VMU pixels; grey shades are blended between the two), `bezel`, `name` (program and file names inside texts: menu hints, copy screen, "File:" lines) |
| `[title]` | path / program name: `x`, `y`, `cols`, `size` |
| `[list]` | `x`, `y`, `cols`, `rows`, `row_height`, `size`, `bar_x`, `bar_width`, `cursor_x` (-1 = no cursor), `arrows_x` (-1 = none), `arrow_up_y`, `arrow_down_y` |
| `[lcd]` | VMU screen while playing: `x` (or `center`), `y`, `scale`, `bezel`. `scale` 1 = native 48x32, decimals allowed (5.5 = 264x176); the 3:2 ratio is always kept, and a screen that would not fit 640x480 is shrunk and moved back on screen. Whole numbers give even pixels |
| `[icons]` | VMU status icons (file, game, clock, flash) in a strip under the screen, on `lcd_off`, lit in `lcd_on`, unlit faint: `show` (0 = none), `size`, `gap`. The fail-safe above counts the strip |
| `[progress]` | copy progress bar: `x`, `y`, `width`, `height`, `color` (the part done), `background` (the rest, use alpha) |
| `[copy]` | copy to VMU text: `x`, `y`, `cols`, `lines`, `size`, `row_height` (the first line uses `font_size`) |
| `[description]` | bottom-left text (description, file, menu hints): `x`, `y`, `cols`, `lines` (0 = hidden), `size`, `row_height` |
| `[info]` | sound / exit target: `x`, `y`, `cols`, `lines` (0 = hidden, 5 or more shows the exit target), `size`, `row_height` |
| `[play_description]`, `[play_info]` | the same two panels on the play screen (save status, BIOS, file; sound): same keys, each key not given is taken from `[description]` / `[info]`. `lines = 0` hides them, e.g. when `BKGND` has no panels for them |
| `[credits]` | credits screen: `x`, `y`, `cols`, `rows`, `size`, `row_height`, `arrows_x`, `arrow_up_y`, `arrow_down_y` (each key not given is taken from `[list]`), `title` and `help` (0 = no title / help bar on this screen; B or START still goes back) |
| `[help]` | help bar: `x`, `y` (top of the icons), `icon` (icon size), `size` (label size), `gap` |

## Layout template

`TEMPLATE.png` (640x480) shows the default zones: boxes = panels, light
bands = text, dashed = VMU screen and copy progress bar, outer dashed frame =
TV title-safe area. Regenerate it with `python tools/make_template.py`.
Keep important things inside x 32-608, y 24-456: TVs crop the edges.

## Font atlas

512x512, 24x24 cells, 21 per row, characters 32-255 in order (cell = code -
32, from the top left). Each glyph: 16x16 at the top-left of its cell, white
on transparent, with its 2 px shadow (opaque black, offset +2,+2) drawn in;
PotatoDC tints the white with the text colour. 127-255 follow CP437.
`python tools/png2pvr.py topng FONT.PVR FONT.png` gives an editable PNG.
