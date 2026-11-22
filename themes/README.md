# PotatoDC themes

A theme is a folder in this directory. By default, `make` builds with `themes/default`;
`make THEME=themes/mytheme` selects another theme, and `THEME=` builds without a theme (plain look).
Inside PotatoDC, this folder is mounted as `/rd/THEME`.

A theme folder holds `theme.ini`, `about.txt` and the images; their sources (PSD
files and so on) can go in a `src/` folder inside it, which the build does not read
(as in `themes/default`).

**Without rebuilding**: In normal mode, a `THEME` folder at the root of the
SD card, optical disc, or PC host (dcload) containing matching files overrides the
built-in theme on a file-by-file basis: each detected file replaces the built-in asset,
while omitted files retain their default values. Theme locations are searched in the order:
PC, disc, and SD card (so files on the SD card take highest priority).
Images can be provided as `.PNG` or `.PVR` (if both exist, `.PVR` is preferred);
PNGs are decoded at startup following the size constraints below, and any image with an
unsupported size is skipped with an explanation printed to the serial console. An external
`THEME.INI` overrides the built-in layout and color settings. Single-program autoboot discs
(standalone mode) always use their embedded theme.

## Files

All files are optional. Each image can be a `.png` (converted at build time, or decoded
at startup from an external `THEME` folder) or a `.PVR` (copied directly; PVR files created
for Manifest with DOSPVR are fully compatible; Manifest's `BKGND` is taken as `MAIN`).
Filenames are case-insensitive (`main.png` works).

| File | Size | What |
|---|---|---|
| `THEME.INI` | | layout and colours (below) |
| `MAIN` | 640x480 (1:1) or a 256/512/1024 square (stretched) | Main background; if `MENU` is provided, this is used only for the gameplay screen |
| `MENU` | Same as `MAIN` | Background for the file browser, START menu, and copy screen (as well as About if `ABOUT` is omitted); if missing, `MAIN` is used for all screens |
| `ABOUT` | Same as `MAIN` | Background for the About screen; if missing, falls back to `MENU` (or `MAIN`) |
| `FONT` | 512x512 | Bitmap font atlas (see below) |
| `SPLASH` | Same as `MAIN` | Splash screen (normal mode only): fades in and out on startup (pressing any button skips it). If omitted, the title is rendered using the theme font |
| `BTN_A`, `BTN_B`, `BTN_X`, `BTN_Y`, `BTN_STR`, `BTN_DPUD`, `BTN_DPLR` | 32x32 | Help bar button icons (START, D-pad up/down, D-pad left/right) |
| `BTN_L`, `BTN_R` | 32x32 | Trigger icons (currently unused as analog triggers are unassigned) |
| `CURSOR` | 32x32 | Rendered to the left of the selected item when `[list] cursor_x` is configured |
| `ARROW_UP`, `ARROW_DN` | 32x32 | Rendered when the file list or credits text can be scrolled |
| `VMUICON.bmp` | 48x32 | Picture shown on the real VMUs (A1-D1) while no program runs (splash, file list, menu, About); dark pixels are on. Converted at build time by `tools/bmp2vmu.py` to `VMUICON.BIN` (an external `THEME` folder needs the `.BIN`: `python tools/bmp2vmu.py VMUICON.bmp VMUICON.BIN`). Uncompressed BMP, 1, 4, 8, 24 or 32 bits. If omitted, the VMUs stay blank |
| `ABOUT.TXT` | | Additional text appended below PotatoDC's credits (START menu -> About): plain text, one line per entry, wrapped to fit `[about]` width, preserving empty lines (e.g. theme name and author details; see `default/about.txt`) |

When both a background (`MAIN` or `MENU`) **and** `FONT` are present, PotatoDC enables
the custom theme layout; otherwise, it falls back to its built-in plain layout. Any missing
button icon is substituted with text labels (e.g. "A:"). PNG requirements:
RGB or RGBA format (with transparency for fonts and icons, preserved as
ARGB4444); when built into the binary, PNGs should be 8-bit non-interlaced (external runtime
PNGs support any standard decoding).
`tools/make_trigger_icons.py FONT.PVR dir` generates `BTN_L` and `BTN_R` matching
the style of Manifest's buttons using glyphs from the specified font.

## THEME.INI

Configuration uses standard `[section]` headers followed by `key = value` pairs; `;` indicates a comment.
Coordinates are in pixels on a 640x480 canvas; colors are defined as `#RRGGBB` or `#AARRGGBB`.
Omitted keys fall back to defaults based on the Manifest layout (`dreamagain/THEME.INI` defines most keys,
while `default/THEME.INI` specifies `MENU`, `ABOUT`, and distinct screen sections).

| Section | Keys |
|---|---|
| `[theme]` | `font_size` (pixels per character; atlas glyphs are 16 px). `font_edge`: the dark edge PotatoDC draws around the letters, which keeps them readable on a light background (and on a TV): `outline` (the default), `shadow` (down and right), `none`, or `font` (the `FONT` image as drawn, for a font with its own edge). `font_edge_size`: 1 to 3 px (default 2). `font_edge_color`: `#RRGGBB` or `#AARRGGBB` (default black). The edge is multiplied by the text colour like the rest of the letter, so keep it dark. The edge is drawn around the font's white pixels; the graphics characters 0xB0-0xDF get none |
| `[colors]` | `text`, `dim`, `light`, `highlight`, `error`, `ok`, `bar` (list highlight bar; alpha transparency recommended), `lcd_off` (VMU LCD background), `lcd_on` (VMU active pixels; grayscale shades blend between on and off), `bezel`, `name` (program and file titles highlighted within text: menu hints, copy dialogs, "File:" lines), `entry` ("File:", "Device", "Folder", "Parent folder" in the description panel; default: `dim`), `popup` and `popup_border` (confirmation box: inside, 2 px frame; also the short notices such as "Settings saved to VMU A1", drawn opaque), `popup_text` (its question; default: `text`), `version` ("v1.000 (YYYYMMDD)" on the splash screen; default: `text`) |
| `[title]` | Header display (directory path or program title): `x`, `y`, `cols`, `size` |
| `[list]` | File list browser: `x`, `y`, `cols`, `rows`, `row_height`, `size`, `bar_x`, `bar_width`, `cursor_x` (-1 disables cursor), `arrows_x` (-1 disables arrows), `arrow_up_y`, `arrow_down_y` |
| `[lcd]` | In-game VMU screen: `x` (or `center`), `y`, `scale`, `bezel`. `scale` 1.0 = native 48x32 pixels, decimal values supported (e.g. 5.5 = 264x176); maintains 3:2 aspect ratio, automatically fitting within the 640x480 boundary. Integer scales produce crisp uniform pixels |
| `[icons]` | VMU LCD status indicators (file, game, clock, flash) arranged horizontally below the display using `lcd_off` background and `lcd_on` active colors: `show` (0 hides), `size`, `gap` |
| `[progress]` | Copy progress bar: `x`, `y`, `width`, `height`, `color` (completed progress fill), `background` (unfilled track; alpha transparency supported) |
| `[copy]` | Copy confirmation dialog text: `x`, `y`, `cols`, `lines`, `size`, `row_height` (header line defaults to `font_size`) |
| `[description]` | Lower-left text panel (program description, filename, menu tips): `x`, `y`, `cols`, `lines` (0 hides), `size`, `row_height` |
| `[info]` | Lower-right text panel (sound setting, exit destination): `x`, `y`, `cols`, `lines` (0 hides; values >= 5 display exit destination), `size`, `row_height` |
| `[play_description]`, `[play_info]` | Matching description and info panels during gameplay (save state, BIOS version, filename, audio): identical options, inheriting missing values from `[description]` and `[info]`. Set `lines = 0` to hide when `MAIN` lacks dedicated panels |
| `[about]` | About screen (credits): `x`, `y`, `cols`, `rows`, `size`, `row_height`, `arrows_x`, `arrow_up_y`, `arrow_down_y` (inherits missing values from `[list]`), `title` and `help` (0 hides title or help bar; B or START still exits), `version_x`, `version_y`, `version_size` ("PotatoDC v1.000 (YYYYMMDD)" at a fixed place, in `highlight`; without `version_x` it is the first line of the scrolling text) |
| `[version]` | "v1.000 (YYYYMMDD)" on the splash screen, in the `text` colour: `x`, `y`, `size`, `lines` (0 hides it). Default: bottom left (16, 456), size 12 |
| `[about_status]` | About screen: what the build embeds, "File: <file>" (program, standalone mode), "BIOS: <version>" (`make BIOS=`) and "Exit: <file>" (GinBoot); nothing for a plain build, placed apart from the scrolling credits: `x`, `y`, `cols` (longer names end with "..."), `lines` (0 = shown in the credits text instead, the default), `size`, `row_height` |
| `[popup]` | confirmation box (Reset, Stop, Exit, Run BIOS over a program; START confirms, B cancels): `x`, `y`, `width`, `height`; its question: `text_x`, `text_y`, `cols`, `lines`, `size`, `row_height`. Default: 96, 168, 448x112, text at 112, 184, 26 columns |
| `[help]` | Dynamic help bar: `x`, `y` (icon top position), `icon` (icon dimension), `size` (text label size), `gap` (spacing between button hints) |

## Layout template

`TEMPLATE.png` (640x480) illustrates default layout zones: solid boxes indicate panels,
light bands indicate text rows, dashed outlines represent the VMU display and progress bar,
and the outer dashed border marks the standard TV title-safe boundary. Regenerate this template with `python tools/make_template.py`.
Keep all critical visual elements within x: 32-608, y: 24-456, as CRT displays crop overscan areas.

## Font atlas

512x512 atlas arranged into 24x24 pixel cells (21 cells per row), covering ASCII codes 32 through 255
in sequential order (cell index = ASCII code - 32, starting top-left). Each glyph occupies 16x16 pixels
at the top-left of its cell, in white on a transparent background; PotatoDC tints the white pixels
with the theme's text colour. Draw no edge around the letters: PotatoDC adds it (a 2 px black
outline by default, see `font_edge` above). A font with its own edge drawn in (such as an older
font with a black shadow at +2, +2) needs `font_edge = font`, else that edge is replaced.
`tools/make_font.py` makes the default font (`--shadow` adds the old shadow).
Characters 127-255 follow IBM Code Page 437.
Run `python tools/png2pvr.py topng FONT.PVR FONT.png` to convert an existing PVR font back to editable PNG format.
