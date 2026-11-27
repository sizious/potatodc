# PotatoDC Themes

A theme is stored in a subfolder within this directory. By default, `make` builds with `themes/default`;
`make THEME=themes/mytheme` selects an alternate theme, and `THEME=` compiles without a theme (using the built-in plain interface).
At runtime, this directory is mounted as `/rd/theme`.

A theme folder contains `theme.ini`, `about.txt`, and image assets. Design source files (such as PSDs)
can be placed in an internal `src/` subfolder, which is ignored during the build process
(as seen in `themes/default`).

**Using themes without rebuilding**: In normal mode, a `theme` directory located at the root of an
SD card, optical disc, or host PC (via dcload) overrides the
built-in theme on a file-by-file basis: each detected file replaces its built-in counterpart,
while missing files retain their default assets. Theme directories are searched in this order:
PC, optical disc, then SD card, so files on the SD card win.
File names are lowercase (`main.png`, `theme.ini`...), as in the romdisk; an external folder may also use uppercase names (`THEME/MAIN.PNG`), tried second. Images may be supplied as `.png` or `.pvr` (if both exist, `.pvr` takes priority);
PNG files are decoded at startup according to the dimensions listed below, and any image with an
unsupported resolution is skipped and logged to the serial console. An external
`theme.ini` overrides built-in layout and color parameters. Single-program autoboot discs
(standalone mode) always use their embedded theme.

## Files

All files are optional. Each image can be provided as a `.png` (converted during build or decoded
at startup from an external `theme` folder) or as a `.pvr` (copied directly; PVR files generated
for Manifest with DOSPVR are fully compatible; Manifest's `bkgnd` is recognized as `main`).
Filenames are case-insensitive (`main.png` is accepted).

| File | Resolution | Description |
|---|---|---|
| `theme.ini` | | Layout and color configuration (detailed below) |
| `main` | 640x480 (1:1) or 256/512/1024 square (stretched) | Main background; if `menu` is provided, `main` is used exclusively for gameplay |
| `menu` | Same as `main` | Background for the file browser, START menu, and copy screen (and About screen if `about` is omitted); if absent, `main` is used for all screens |
| `about` | Same as `main` | Background for the About screen; falls back to `menu` (or `main`) if omitted |
| `font` | 512x512 | Bitmap font atlas (see below) |
| `splash` | Same as `main` | Splash screen: fades in and out at startup (normal mode, and single-program discs; not when exiting to GinBoot, as the Ginsu disc's menu has its own) (can be skipped by pressing any button). If omitted, the title is rendered using the theme font |
| `btn_a`, `btn_b`, `btn_x`, `btn_y`, `btn_str`, `btn_dpud`, `btn_dplr` | 32x32 | Help bar button icons (START, D-pad up/down, D-pad left/right) |
| `btn_l`, `btn_r` | 32x32 | Analog trigger icons (currently unassigned during gameplay) |
| `cursor` | 32x32 | Rendered to the left of the selected item when `[list] cursor_x` is set |
| `arrow_up`, `arrow_dn` | 32x32 | Rendered when the file list or credits text can be scrolled |
| `vmuicon.bmp` | 48x32 | Image displayed on physical VMUs (A1-D1) when no game is running (splash, file list, menu, About); dark pixels represent active pixels. Converted at build time by `tools/bmp2vmu.py` to `vmuicon.bin` (external `theme` folders require the pre-converted `.BIN`: `python tools/bmp2vmu.py vmuicon.bmp vmuicon.bin`). Must be uncompressed 1, 4, 8, 24, or 32-bit BMP. If omitted, VMU screens remain blank |
| `about.txt` | | Additional credits appended below PotatoDC's attribution (START menu -> About): plain text, one line per entry, wrapped to fit `[about]` width, preserving empty lines (e.g. theme title and author notes; see `default/about.txt`) |

When both a background (`main` or `menu`) **and** `font` are present, PotatoDC activates
the custom theme layout; otherwise, it falls back to the built-in plain interface. Missing
button icons are replaced by text labels (e.g. "A:"). PNG requirements:
RGB or RGBA format (transparency in fonts and icons is converted to
ARGB4444); when embedded into the binary, PNG files should be 8-bit non-interlaced (runtime
external PNGs support standard PNG formats).
The script `tools/make_trigger_icons.py font.pvr dir` generates `btn_l` and `btn_r` icons
matching Manifest's visual style using glyphs from the specified font atlas.

## theme.ini

Configuration files use standard `[section]` headers followed by `key = value` pairs; `;` denotes a comment.
Screen coordinates are specified in pixels on a 640x480 canvas; colors are defined as `#RRGGBB` or `#AARRGGBB`.
Omitted keys fall back to defaults derived from the Manifest layout (`src/dc/theme.c`);
`default/theme.ini` sets most keys, with its own `[about]` and play screen sections.

| Section | Keys |
|---|---|
| `[theme]` | `font_size` (pixels per character; font atlas glyphs are 16 px). `font_edge`: the dark border PotatoDC renders around characters to maintain legibility on light backgrounds and TV displays: `outline` (default), `shadow` (offset bottom-right), `none`, or `font` (preserves the `font` image as drawn, for fonts with pre-rendered borders). `font_edge_size`: border thickness from 1 to 3 px (default 2). `font_edge_color`: `#RRGGBB` or `#AARRGGBB` (default black). The border color is modulated by the text color, so dark values should be used. Borders are generated around white font pixels; the graphics characters 0xB0-0xDF (shades, box drawing, blocks) are left unbordered |
| `[colors]` | `text`, `dim`, `light`, `highlight`, `error`, `ok`, `bar` (selection bar highlight; alpha transparency recommended), `lcd_off` (VMU LCD inactive background), `lcd_on` (VMU active pixels; grayscale shades interpolate between on and off), `bezel`, `name` (game and file titles highlighted within text: menu hints, copy prompts, "File:" labels), `entry` ("File:", "Device", "Folder", "Parent folder" in the description panel; default: `dim`), `popup` and `popup_border` (confirmation box background and 2 px border; also used for short notifications like "Settings saved to VMU A1", rendered opaque), `popup_text` (confirmation prompt text; default: `text`), `version` ("v1.000 (YYYYMMDD)" splash screen text; default: `text`) |
| `[title]` | Header display (directory path or game title): `x`, `y`, `cols`, `size` |
| `[list]` | File browser list: `x`, `y`, `cols`, `rows`, `row_height`, `size`, `bar_x`, `bar_width`, `cursor_x` (-1 disables cursor), `arrows_x` (-1 disables arrows), `arrow_up_y`, `arrow_down_y` |
| `[lcd]` | In-game VMU screen: `x` (or `center`), `y`, `scale`, `bezel`. `scale` 1.0 = native 48x32 resolution, decimal values supported (e.g. 5.5 = 264x176); preserves 3:2 aspect ratio, fitting within the 640x480 screen. Integer scaling ensures crisp, uniform pixel rendering |
| `[icons]` | VMU LCD status indicators (file, game, clock, flash) aligned horizontally below the display using `lcd_off` background and `lcd_on` active colors: `show` (0 hides), `size`, `gap` |
| `[progress]` | Copy operation progress bar: `x`, `y`, `width`, `height`, `color` (fill color), `background` (unfilled track color; alpha transparency supported) |
| `[copy]` | Copy confirmation prompt text: `x`, `y`, `cols`, `lines`, `size`, `row_height` (header line defaults to `font_size`) |
| `[description]` | Lower-left text panel (game description, filename, menu descriptions): `x`, `y`, `cols`, `lines` (0 hides), `size`, `row_height` |
| `[info]` | Lower-right text panel (audio setting, exit target): `x`, `y`, `cols`, `lines` (0 hides; values >= 5 show exit target), `size`, `row_height` |
| `[play_description]`, `[play_info]` | Corresponding description and info panels during gameplay (save state, BIOS version, filename, sound): identical options, inheriting unspecified values from `[description]` and `[info]`. Set `lines = 0` to hide when `main` lacks dedicated text panels |
| `[about]` | About screen (credits): `x`, `y`, `cols`, `rows`, `size`, `row_height`, `arrows_x`, `arrow_up_y`, `arrow_down_y` (inherits missing values from `[list]`), `title` and `help` (0 hides title or help bar; pressing B or START still exits), `version_x`, `version_y`, `version_size` ("PotatoDC v1.000 (YYYYMMDD)" at fixed coordinates in `highlight` color; if `version_x` is omitted, it appears as the first line of scrolling text) |
| `[version]` | "v1.000 (YYYYMMDD)" splash screen text in `text` color: `x`, `y`, `size`, `lines` (0 hides). Default: bottom-left (16, 456), size 12 |
| `[about_status]` | About screen build details: "File: <file>" (program name in standalone mode), "BIOS: <version>" (`make BIOS=`), and "Exit: <file>" (GinBoot target); omitted in plain builds, positioned separately from scrolling credits: `x`, `y`, `cols` (overflow text appends "..."), `lines` (0 displays details inside scrolling credits, default), `size`, `row_height` |
| `[popup]` | Confirmation dialog (Reset, Stop, Exit, or Run BIOS during gameplay; START confirms, B cancels): `x`, `y`, `width`, `height`; prompt text: `text_x`, `text_y`, `cols`, `lines`, `size`, `row_height`. Default: 96, 168, 448x112, text at 112, 184, 26 columns |
| `[help]` | Dynamic help bar: `x`, `y` (icon top offset), `icon` (icon size), `size` (text label size), `gap` (spacing between button hints) |

## Layout Template

`python tools/make_template.py` draws `themes/TEMPLATE.png` (640x480), which illustrates default layout zones: solid boxes indicate UI panels,
light bands show text row spacing, dashed outlines represent the VMU display and progress bar,
and the outer dashed border marks the television title-safe boundary.
Ensure all critical graphical elements remain within x: 32-608, y: 24-456 to prevent CRT overscan clipping.

## Font Atlas

The font atlas is a 512x512 image divided into 24x24 pixel cells (21 cells per row), covering ASCII codes 32 through 255
in sequential order (cell index = ASCII code - 32, starting top-left). Each glyph occupies 16x16 pixels
at the top-left of its cell, rendered in white on a transparent background; PotatoDC modulates the white pixels
with the theme's configured text color. Do not draw outlines around glyphs in the image: PotatoDC procedurally adds borders
(a 2 px black outline by default; see `font_edge` above). For fonts that already feature custom borders
(such as older fonts with a pre-rendered drop shadow at +2, +2), set `font_edge = font` to avoid replacing the built-in border.
The default font can be generated with `tools/make_font.py` (pass `--shadow` to include the pre-rendered shadow).
Characters 127-255 conform to IBM Code Page 437.
Run `python tools/png2pvr.py topng font.pvr font.png` to convert an existing PVR font back to editable PNG format.
