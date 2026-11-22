# PotatoDC - technical notes

Internal architecture of PotatoDC, instructions for building and testing, and compatibility test results. For end-user documentation, see the [README](../README.md).

## Repository

| Path | What |
|---|---|
| `src/core/` | Emulator core: written in C89 with zero external dependencies (`vmu.h` provides the public API) |
| `src/dc/` | Dreamcast frontend (KallistiOS): operating modes, file browser, theme loader, save management, VMU copier, and exit handlers |
| `test/` | Host PC test suite and validation tools for the emulation core (`make test`) |
| `tools/` | Build automation and asset conversion scripts (Python, shell) |
| `themes/` | Visual themes; `default/` is built in by default (see [themes/README.md](../themes/README.md)) |
| `cd_root/` | Excluded from the repository (.gitignore): what goes at the root of the test disc (`/cd`), e.g. `roms/` (VMS/DCI files) and `bios/` (BIOS dumps), packaged by `make cdi` when present |
| `Makefile` | Project makefile; outputs all build artifacts to `build/` |

### Source files

| Path | What |
|---|---|
| `src/core/vmu.h` | Public API and machine state structure (`vmue_state`, ~140 KB, zero dynamic allocation) |
| `src/core/vmu.c` | CPU core (Sanyo LC86K87), memory mapping, SFRs, timers (T0, T1, base timer), interrupt dispatch, LCD controller, and audio generation |
| `src/core/vmu_hle.c` | High-level emulation (HLE) C routines replacing BIOS service calls ($100 write, $110 verify, $120 read, $130 clock tick, $140 sleep, $1F0 exit) |
| `src/core/vmu_dci.c` | DCI format decoder (Nexus card dumps): directory entry parsing and 4-byte endian correction converted to VMS |
| `src/core/vmu_image.c` | `.VMU` dump extractor (full 128 KB flash): locates game executable by traversing the root block, directory records, and FAT chains |
| `src/dc/main.c` | Dreamcast frontend: operating mode management, file browser, UI screens, splash animation, VMU copying, and real-time VMU LCD mirroring |
| `src/dc/theme.c` | Theme engine: `THEME.INI` parsing, PVR texture loading, font atlas rendering, and icon management |
| `src/dc/save.c` | Save game management and physical VMU persistence |
| `src/dc/version.c` | "v1.000 (YYYYMMDD)": the Makefile's `VERSION` and the build date (also the disc's IP.BIN product version and release date), shown on the splash and About screens; compiled on every build |
| `src/dc/platform.c`, `src/dc/exitgo.s` | Filesystem mount management and exit loaders (GinBoot hand-off mechanism) |
| `test/vmurun.c` | Headless execution runner: produces PNG frame contact sheets, WAV audio captures, and raw LCD frame logs |
| `test/vmubatch.c` | Automated batch test runner: executes test suites headless with single-line status summaries (execution state, freeze detection, blank frames, sound, flash writes) |
| `test/vmutrace.c` | Diagnostic profiler (compiled with `-DVMUE_TRACE`): logs instruction, SFR, stack, and BIOS usage, execution traces (`vmutrace f.vms 60 list`), and linear disassemblies (`... list 0480 0600`) |
| `test/hletest.c` | Unit test suite validating BIOS HLE routines against official disassembly behavior |
| `tools/png2pvr.py` | Bidirectional converter between PNG and Sega PVR texture formats (backgrounds, fonts, icons) |
| `tools/stage_theme.sh` | Prepares and converts theme assets for embedding into the romdisk |
| `tools/vms2dci.py` | Bidirectional converter between VMS (+VMI) and DCI format (`-d`) |
| `tools/make_template.py`, `tools/make_trigger_icons.py` | Generates visual layout templates and L/R analog trigger icon textures |
| `tools/make_font.py` | Draws the font atlas (`FONT.png`) from the Topaz a500 TTF (Pillow, fontTools): white glyphs, PotatoDC adds the outline; `--shadow` bakes a black +2,+2 shadow instead |
| `tools/ginboot_inv.py` | Inverts GinBoot binary bits to prevent false signature matches during build packaging |
| `tools/make_test_disc.sh` | Builds a standalone Ginsu test disc image (see below) |

## Building

From a KallistiOS shell (on Windows, DreamSDK's), at the repository root.
The build needs KallistiOS' ports libpng and zlib (theme PNGs at runtime):

```
make                                        # normal mode: build/potatodc.elf
make cdi                                    # + build/potatodc.cdi, cd_root/ (if present) on the disc (/cd)
make cdi CD_DIR=path/to/vms                 # same, with another folder of VMS/DCI files on the disc
make VMS=cd_root/roms/PNA.VMS cdi           # standalone mode
make VMS=... GINBOOT=.../1ST_READ.BIN bin   # build/POTATODC.BIN for a Ginsu disc
make test                                   # PC test tools (build/test/), runs the BIOS checks
make clean
```

`cd_root/` (not in the repository, see `.gitignore`) is the disc's root as
`make cdi` builds it (`CD_DIR ?= $(wildcard cd_root)`, passed to mkdcdisc as
`-D`): `roms/` (programs; `enter_roms_folder()` opens it when `/cd` is
chosen), `bios/` (dumps, read by `load_bios()`), an optional `THEME/`
(`theme_load_external()`), anything else as plain files. `CD_DIR=` (empty)
for none.

Other options: `THEME=dir` (or `THEME=` for none), `MAIN=` / `FONT=`,
`BIOS=dump.bin`, `IDE=1`; see the top of the `Makefile`. Run `make clean`
after changing `VMS`, `GINBOOT`, `BIOS` or the test defines. Test options:
`AUTOOPEN=1` (normal mode: opens `/cd` and starts the first file),
`AUTOPLAY=1` (presses A and the D-pad like `test/vmubatch.c`),
`AUTOMENU=1` (opens the START menu, goes down to VMU and presses A),
`AUTOCOPY=1` (standalone: R then A after 3 s), `AUTOCOPY=2` (R only, nothing
written), `AUTOEXIT=<seconds>` (leave by itself), `EXTRA_CFLAGS=...`.

`tools/make_test_disc.sh [file.VMS]` (`EXTERNAL=1`: program next to the
binary, see below) builds `build/testdisc/potatodc-ginsu.cdi`,
a minimal Ginsu disc (GinBoot from the menu disc + a GINSU.INI whose first app
is PotatoDC in standalone mode, GinBoot embedded as the exit). Leaving
PotatoDC shows GinBoot's splash, then PotatoDC again. Extra make options:
`MAKEOPTS="AUTOEXIT=20" tools/make_test_disc.sh cd_root/roms/PNA.VMS`.

## Modes and storage

The mode is chosen at start-up from the romdisk: a program there (`make
VMS=...`) means standalone mode, none means normal mode with the file browser.
The browser lists `/cd`, `/pc` (dcload) and `/sd` (SD card adapter), plus
`/ide` (G1 ATA) in builds made with `IDE=1`; first FAT partition, read-only.
The IDE probe is off by default: KOS sends IDENTIFY to the IDE slave on the
GD-ROM's bus and waits for BSY with no timeout, which hung PotatoDC on a black
screen in Demul.

**CD lid.** In normal mode, `cd_lid_poll()` reads `cdrom_get_status()` 4 times
a second (skipped when the drive is busy), playing or not: `CD_STATUS_OPEN` or
`CD_STATUS_NO_DISC` means the lid is open, and a counter counts the openings.
`cd_lid_follow()` acts while the file list is on screen: lid open, the list
leaves `/cd` for the device list (notice "Disc removed"); lid closed again, or
opened and closed while a program played, the list goes back into `/cd` (and
its `ROMS` folder) and is read anew. A list elsewhere (`/sd`, `/pc`) stays. KOS's
`fs_iso9660` resets its own cache on the same status change (its vblank
handler), so the next `opendir("/cd")` reads the new disc. A GDEMU or other
drive emulator never reports an open lid.

Programs are `.VMS` files (with an optional `.VMI` for the description and VMU
file name), `.DCI` files (Nexus card dumps: the 32-byte directory entry
gives the name, type and copy protection, the VMS header the description; the
data has every group of 4 bytes reversed) or `.VMU` files (a whole VMU's
flash, 128 KB: `src/core/vmu_image.c` finds the game's directory entry
through the root block, follows its FAT chain and plays it like a VMS; a VMU
holding only data files is refused).

**Standalone from the disc.** Standalone mode also starts when the romdisk
holds no program but a Ginsu menu started PotatoDC and a program with its
name sits next to it. GINXFER.BIN copies the launch context into the first
`GINSU_COMMAND_XFER` block it finds in the binary it starts (Katana's
`ginsu.h`: 0x2000 bytes, `'GINS'`, version 1, verify `$3AC59E76`, size
`$2000`); PotatoDC carries an empty one (`g_ginsu_context`,
`src/dc/platform.c`), the only `SNIG` in the binary (GinBoot is stored
inverted, and the code compares the version, verify and size fields, not the
header, so that no copy of the header sits in the literal pool). Its
`gcx_CmdLine` is `Ginsu.Command`, e.g. `\VMU\PNA.BIN`: PotatoDC then tries
`/cd/VMU/PNA.VMS` (+ `PNA.VMI`), `PNA.DCI`, `PNA.VMU`. Build such a binary
with `make GINBOOT=.../1ST_READ.BIN bin` (no `VMS=`) and copy it once per
program. `EXTERNAL=1 tools/make_test_disc.sh cd_root/roms/PNA.VMS` builds a test
disc that way (checked in Flycast: found, played, exit to GinBoot and back).

## Controls and menu

Buttons of every controller are combined, and the analogue stick works as the
D-pad. Playing: A, B as on the VMU, X = SLEEP, Y = MODE; L and R are not used.
START opens the menu (the program pauses: it is not run while the menu, the
credits or the copy screen are shown). `menu_items()` lists first what acts
on the program or the list (Resume while playing, Return in the file list,
both as B; Reset; Stop; Copy to VMU), then the settings. Resume / Return,
Sound on/off, TV filter (interlaced
non-VGA output only: KOS turns on the PowerVR's vertical smoothing there,
`PVR_SCALER_CFG` 0x401 with `PVR_Y_COEFF` 0x8040, i.e. 1/4 1/2 1/4 of three
lines; only the weights change, Medium 0xC020 = 1/8 3/4 1/8, Sharp 0xFF00 =
the line alone. `tv_filter_poll()` writes them from `render_frame()` after
`pvr_wait_ready()` and `pvr_wait_render_done()`, never while a frame is
drawn: the first version wrote `PVR_SCALER_CFG` straight from the menu and
froze a real console), VMU (Auto / A1 ... D2,
`save_set_card()`, for saves and Copy to VMU), BIOS (normal mode only; built-in/HLE or one of
the dumps found: `g_bios_sel`, applied to `g_vmu.rom` by `start_program()`,
so from the next start or Reset), Copy to VMU (the program
playing, or the file selected in the browser), Reset (while playing:
`save_stop()` then `start_program()`, so the save is written and loaded
again), Stop (while playing in normal mode: back to the list), About (the
credits), Exit
(leave PotatoDC). The credits are
PotatoDC's own lines followed by the theme's `ABOUT.TXT` (plain text, one
line per line, wrapped to the list width), scrolled with the D-pad.

**Long texts** (theme layout). `txt_box()` cuts a line to its box's `cols`
and ends it with "..." when there is more, as the Intro Collection's menu
does. The selected file in the list scrolls instead (`scroll_step()`, called
every frame from the main loop, with the same timing as Manifest's
`GetScrolledText()`): still for 60 frames, then one character every 8 frames
to the end, still for 90 frames, then from the start again; a new selection
starts it over. Names inside texts (program, file) are put between two
`NAME_MARK` (`\001`) characters and drawn in the `[colors] name` colour;
`wrap()` and `txt_box()` do not count the marks. A file without a VMI is
described by its whole file name (`vms_file.desc`, up to 63 characters),
wrapped in the description panel.

## Theme files at runtime

`src/dc/theme.c` loads `/rd/THEME` (built in), then, in normal mode, a
`THEME` folder on `/pc`, `/cd` and `/sd`, in that order: each file found
replaces the one loaded before (so SD wins), and a `THEME.INI` replaces the
layout (over the defaults). For each image it takes `NAME.PVR`, else `NAME.PNG` (else
`name.png`), and frees the picture it replaces before loading it (video
memory has no room for a second set of 640x480 backgrounds). PNGs are decoded with libpng's simplified API
(`png_image_*`, RGBA) and converted like `tools/png2pvr.py` does: `MAIN` (or Manifest's `BKGND`) /
`MENU` / `ABOUT` / `SPLASH` 640x480 into a 1024x512 RGB565 texture drawn 1:1, or any power-of-two
size stretched; `FONT` 512x512 and icons (power-of-two sizes) as ARGB4444. All
are uploaded non-twiddled. Other sizes are skipped with a message on the serial
console.

**Font outline.** `FONT` holds white glyphs only (`themes/default/font.png`, made by
`tools/make_font.py`); PotatoDC draws the dark edge itself, as on a TV
(composite, S-Video, RGB) a light letter on a light panel is only readable with a dark
border wide enough to survive the picture's blur. While `FONT` loads (PNG or
PVR, twiddled or not), its white pixels are kept as a 512x512 bit mask; once the theme's files and
`THEME.INI` are all loaded (`font_apply_edge`, after `/rd/THEME`, and again only if a
`THEME` folder is found), the atlas is redrawn from that mask: each glyph moved 3 px
(`FONT_PAD`) into its 24x24 cell, then an outline (rounded, `font_edge_size` px, the
default 2 px black), a +n,+n shadow, or nothing around it in `font_edge_color`, and
uploaded as ARGB4444. `theme_text` then draws a 22x22 cell 3 px up and left of each character.
The graphics characters 0xB0-0xDF get no edge, so they still tile. The edge is
tinted by the text colour like the letter (vertex colour, `MODULATE`), so a dark edge stays
dark under any colour. `font_edge = font` keeps `FONT` as drawn (18x18 cells, for a font
with its own edge, such as Manifest's with its baked shadow).

## Leaving PotatoDC

In this order (`src/dc/platform.c`):

1. **GinBoot**, when the build embeds it (`make GINBOOT=path/1ST_READ.BIN`): for
   the Intro Collection / Manifest disc. Uses the hand-over of the Manifest exit
   loader (`Manifest\disc\hacking\EXIT_LOADER`), unchanged: hardware quiesced,
   operand cache purged, GinBoot copied to `0x8C010000` through P2, GINXFER.BIN's
   register state, `rte`. Since PotatoDC itself runs at `0x8C010000`, that code
   (`src/dc/exitgo.s`) is copied to a buffer and run from there. GinBoot is
   stored with every bit inverted (`tools/ginboot_inv.py`), so GINXFER.BIN does
   not find and overwrite its `SNIG` block when Manifest starts PotatoDC.
   **Embed the disc's own `1ST_READ.BIN`** (binhacked with that disc's MSINFO),
   and rebuild PotatoDC when it changes, as for `build_exits.py`.
2. **dcload**, when PotatoDC was started from dcload-ip / dcload-serial.
3. **The BIOS menu** otherwise.

The VMU screens (A1-D1) are blanked and unsaved game progress is written first.

**MODE confirmation.** When Y (MODE) is pressed outside Run BIOS mode, the
frontend copies the whole `vmue_state` (`g_mode_snap`, before the program sees
the button). If the program then ends with EXIT_EX within 2 s
(`MODE_GRACE_US`), the START menu opens on a popup (`CONFIRM_MODE`): START
stops it as before, B puts the copy back (keeping `flash_writes`, so the save
logic still sees any write made since) and the program goes on. A later exit
(e.g. a game's own "quit?" screen confirmed with A) is not asked again.

## BIOS

Without a BIOS image (the default) the program's BIOS calls are C stand-ins
(`src/core/vmu_hle.c`). They were checked (2026-11-17) against the annotated US
v1.05 disassembly, [gyrovorbis/vmu-bios-disassembly](https://github.com/gyrovorbis/vmu-bios-disassembly):

| Call | BIOS routine | Stand-in |
|---|---|---|
| `$0100` / `$0108` FM_WRT_EX / FM_WRTA_EX | FmWrtExGuard + FlashWritePage | same guard: FmBank 0 and FmAddrHi <= 2 x GameLastBlock + 1 (a 1-block game cannot write, as on the BIOS), page rounding, registers left as FlashProgramPage leaves them, flash icon off with XBNK = 2; returns to `$0105` / `$010B` |
| `$0110` FM_VRF_EX | FlashVerifyPage | identical (ACC = XOR of the first difference, 0 if equal) |
| `$0120` FM_PRD_EX | FlashReadPage | identical: always 128 bytes to `$80-$FF` (the loop's `bz` tests ACC = the buffer pointer, not TRL; the disassembly's comment says otherwise), TRL = start + `$80`, ACC = 0, FPR = FmBank |
| `$0130` TIMER_EX | BaseTimerIsr + ClockTick | clock with month lengths and leap years, YearDiv4, button bookkeeping, IdleTicks / HalfSecTicks / FastTicks; PSW kept; returns to `$0139` |
| `$0140` SLEEP_EX | SleepUntilWake | LCD off, wait for release, P3 interrupt on, wake on SLEEP, LCD on, IdleTicks = 1 |
| `$01F0` EXIT_EX | ExitToBios | stops the program (the player goes back to its list / exits; within 2 s of MODE it asks first, see below) |

The game starts with the state GameModeLaunch leaves (`OCR=$A3`, `SP=$7F`, RAM
bank 1, game icon, `GameLastBlock`, `BatteryCheck = 0`). Not emulated: the
low-battery screen (P7 always reports a good battery) and the "plugged into a
controller" path. `test/hletest.c` checks the stand-ins (24 checks).

Checked on 127 VMS files (`test/vmubatch.c`, 40 s each with scripted input)
with the stand-ins, the US v1.05 BIOS (MD5 `322054c6...`, the one the
disassembly is made from), the Japanese BIOS and a 1999 prototype (v1.005):
they give the same result for every file. The comparison found one bug, now
fixed: FM_PRD_EX from a 256-byte boundary copied 256 bytes and overwrote RAM
`$00-$7F` (PocketGTAmerica stayed on a blank screen).

**Official BIOS.** `make BIOS=path/to/dump.bin` stores it in the romdisk as
`VMU_BIOS.BIN`. Normal mode also looks on `/cd`, `/sd`, `/ide` and `/pc`, in
that order, for `VMU_BIOS.BIN` at the root, then every `*.bin` of a `BIOS`
folder (`add_bios()`: not a dump, or the same bytes as one kept, is skipped);
standalone mode only uses the romdisk, so a Ginsu disc is never read. A file
is accepted if it is 64 KB and its firmware table (`$0100`, `$01F0`) is not
empty. Every one accepted is kept (up to 10, 64 KB each). The default
(`g_bios_auto`) is the built-in stand-ins, the most compatible, unless a dump
is embedded (`/rd`, `make BIOS=`): then that one. The menu picks any other. A dump is shown as "Sega" and its version ("BIOS: Sega v1.005
(1999/10/26)"), so it reads as the official firmware, not PotatoDC's own. With a BIOS the program's calls run the real
code; the game still starts directly (no BIOS menu) and EXIT_EX still ends it.

**Run BIOS** (START menu or Y in the file list, normal mode, a Sega BIOS
chosen; the BIOS hint shows each dump's version, read from its own
"Version 1.005,1999/10/26,..." string by `bios_version()`). `start_bios()`
formats the flash as an empty VMU (`vmue_format_flash()`: the layout
DreamPotato's `FileSystem.InitializeFileSystem()` writes: root block 255, FAT
254, directory 253..241 (13 blocks), 200 user blocks, hidden area 200..240,
game area 0..127, dated from the Dreamcast clock) and starts the BIOS from
reset (`vmue_boot_bios()`: PC 0 in ROM, the date setting first). It sets
`bios_menu`, so EXIT_EX at `$01F0` runs the BIOS code (back to its menu)
instead of stopping. With a `.VMU` file selected in the list (or playing),
its 128 KB are the flash instead (`g_bios_image`; a file that is not a
formatted image falls back to the empty VMU). Reset boots again on the same
contents (formatted again, or the image reloaded); Copy to VMU is hidden;
nothing is saved. On the PC: `VMU_BIOS=dump.bin build/test/vmurun.exe BIOS
20 out 60` (empty VMU), or `VMU_BIOS=dump.bin BIOS_BOOT=1 build/test/vmurun.exe
image.vmu ...`, with presses as for a program. Checked that way with the US
BIOS: date setting, Game mode starts the image's Tetris, MODE in Tetris
(EXIT_EX) returns to the BIOS, the file screen reads the image (Free 193).

## Game saves

`src/dc/save.c`. The core counts the bytes written to flash
(`vmue_state.flash_writes`, by the stand-in FM_WRT and by STF, so with an
official BIOS too).

- **File**: a VMU data file built with KOS' `vmu_pkg_build()`: short
  description "PotatoDC save", long description = the program's, app ID
  `POTATODC`, one 32x32 icon (a potato, drawn in code). Name: `PDC` + the
  CRC-32 of the original program file in 8 hex digits.
- **Payload**: `PDCS`, version 1, page count (u16), CRC-32 and size of the
  original file (u32 each), then for each changed 128-byte page: its index
  (u16) and the 128 bytes. Pages are compared over the file rounded up to whole
  blocks (what the game may write). More than 40 blocks is refused.
- **Written** 2 s after `flash_writes` last moved, and when the program stops
  or PotatoDC exits; skipped when the payload's CRC equals the one on the VMU.
  Target: the card that already has the file, else the first card (A1 ... D2)
  where `vmufs_write()` succeeds; with a VMU chosen in the menu, only that one
  (for loading too: `card()` hides the others).
- **Loaded** in `start_program()`, after `vmue_load_game()`: the first card with
  a valid package whose CRC and size match is applied to the flash.
- Copy to VMU of the playing program copies the flash (with its saves) instead
  of the file.

## Settings file

`POTATODC.SYS`: a 2-block VMU data file (`settings_read()` /
`settings_write()` in `save.c`; short description "PotatoDC", long
"PotatoDC settings", the same potato icon). Its payload is built and applied
in `main.c` (`settings_build()` / `settings_apply()`), 49 bytes: `PDCC`,
version 1, sound, TV filter, VMU (0 Auto, 1..8 A1 ... D2), BIOS (0 = the most
recent found, `g_bios_auto`; 1 = built-in/HLE; 2 = the dump whose version
string follows, 40 bytes).

- **Loaded** by `settings_load()` at start-up, after `load_bios()` (normal
  mode: after the splash): the first card A1 ... D2 that has it. Standalone
  mode applies everything but the BIOS, and keeps the stored BIOS bytes as
  they are when it writes the file.
- **Written** by `settings_store()` when the START menu closes (main loop:
  `g_menu` 1 -> 0) and in `leave()`, only if the payload differs from the
  last one loaded or written (`g_set_saved`). Target: the card it came from
  (`g_set_port`/`g_set_unit`), else `card()`'s order (the VMU chosen in the
  menu, or the first one it fits on).
- Both show a notice for 3 s (`notice()`, drawn by `panel_notice()` in the
  popup colours, row 14 in the plain layout) and make that VMU beep once
  (`vmu_beep_start()`, sound on). `leave()` lets that beep finish (500 ms at
  most) before exiting.

## Frontend details

Text stays inside the TV title-safe area. The VMU screen keeps a little
persistence (demos flicker pixels for grey shades); its size, place and
colours come from the theme (plain layout: 8x). The four VMU status icons
(file, game, clock, flash: XRAM bank 2, bytes `$181`-`$184`, the bits the BIOS
writes) are shown under it. Sound goes through `snd_stream` at 22050 Hz, and
the screen is mirrored to the VMU in the first slot of every controller (A1,
B1, C1, D1; rotated 180 degrees, since a VMU sits upside down in the
controller). While no program runs (splash, file list, menu, About) those
VMUs show the theme's icon (`VMUICON.bmp`, 48x32, made into the 192-byte
`VMUICON.BIN` by `tools/bmp2vmu.py`; `theme_vmu_icon()`; a VMU plugged in
later gets it too). Every controller plays (buttons combined). Public names use the
`vmue_` prefix because KOS already has `vmu_state`/`vmu_init`. The KOS 2.3
sound driver is patched at start-up (`msr CPSR_c` -> `CPSR_fc`) so the stream
also plays in Flycast/Demul.

**Copy to VMU.** Reads the first memory card found and only writes after A on
the confirm screen. Checks: card formatted, file name and type from the VMI
(`$58`, `$64`) or the DCI's directory entry, a game must fit 128 blocks and
needs blocks 0..n-1 free, only one game per card (a game with the same name is
replaced), data files need enough free blocks and a directory slot. The file
is read back and compared. While it is written and verified the screen shows a
percentage and a progress bar: KOS' `vmu_block_write()` and `vmu_block_read()`
are wrapped at link time (`-Wl,--wrap`, see the `Makefile`), so every 512-byte
block moves the progress and draws a frame. At the end, with the sound on
only, the target VMU beeps (`copy_beep()`: `vmu_beep_raw()` with the KOS
example's tone `0x000065F0`, once = verified, three times = failed; switched
on and off by `vmu_beep_poll()` every frame, stopped by `leave()`). A memory
card without `MAPLE_FUNC_CLOCK` gets the TV beep instead (two rising notes =
verified, one low note = failed). Game sound stays on the TV: a plugged-in VMU
runs on its 6 MHz clock, so its beep command cannot go below about 3.9 kHz. If the VMI says "data" but the VMS is laid out as a
game (interrupt vectors at 0, header at `$200`), it is installed as a game:
that is why PNA (Paranoia) never ran from the VMU, its VMI marks it as a data
file.

## Using the core

```c
static vmue_state vmu;

vmue_init(&vmu, NULL);                    /* NULL = no BIOS, use the stand-ins */
vmue_audio_config(&vmu, 22050, 8000);     /* optional */
vmue_load_game(&vmu, vms_data, vms_size); /* loads at flash block 0, boots like the BIOS */
vmue_set_date(&vmu, 2026, 11, 15, 12, 0, 0);

/* every frame (60 Hz): */
vmue_set_buttons(&vmu, VMUE_BTN_A | ...);
vmue_run(&vmu, ticks);                    /* 32768/60: alternate 546 and 547, see test/vmurun.c */
vmue_get_lcd(&vmu, lcd);                  /* 48x32, 6 bytes per row, MSB = left pixel */
icons = vmue_get_icons(&vmu);             /* VMUE_ICON_FILE / GAME / CLOCK / FLASH */
n = vmue_audio_read(&vmu, pcm, max);      /* signed 16-bit mono */
if (vmu.status == VMUE_EXITED) ...        /* program pressed MODE / called EXIT_EX */
```

A DCI file goes through `vmue_dci_decode()` first (`src/core/vmu.h`).

## Testing on the PC

`make test` builds the tools with the shell's own gcc into `build/test/` and
runs `hletest`. Then, for example:

```
build/test/vmurun.exe cd_root/roms/PNA.VMS 60 out/pna 30      # PNG, WAV, LCD frames
build/test/vmubatch.exe -s 40 cd_root/roms/*.vms              # one line per file
build/test/vmutrace.exe cd_root/roms/PNA.VMS 60                # what the program uses
VMU_BIOS=dump.bin build/test/vmurun.exe ...               # with an official BIOS
build/test/vmubatch.exe -b dump.bin ...
```

Checked (2026-11-15): **Very Much Useless / Noice (2008)**: the whole demo runs
(checkerboards, logo, twister, VMU logo, 3D object with credits scroller,
rotozoomer, faces, "LCP 2008", tunnel); silent (it never starts timer 1);
switches between quartz and RC clock. **PNA / Paranoia**: all 16 scenes; uses
timer 1 as a 16-bit frame counter, silent here because only the 8-bit timer 1
modes drive the speaker.

## Differences from DreamPotato

- Time is counted in 32768 Hz quartz ticks with integer accumulators (no 64-bit
  maths or doubles on the SH-4).
- Audio is a fixed-point box filter over the timer 1 pulse, followed by a DC blocker.
- T0H/T1H in 16-bit mode only overflow when they were actually incremented.
- Timer 1 only reaches the speaker in its 8-bit modes (DreamPotato also outputs
  the T1L pulse in 16-bit mode, which made PNA buzz).
- No serial port, Maple bus, file system in flash bank 1, save states or debugger.

## Status and not done yet

Checked (2026-11-18) in Flycast, and partly in Demul:

- normal mode (theme, splash, browser on `/cd`, VMS and DCI files, play,
  status icons) and standalone mode;
- the GinBoot exit on a Ginsu test disc (PotatoDC -> GinBoot -> PotatoDC, in a
  loop), in both modes;
- copy to VMU on Flycast's VMU A1 image (progress, verify), game saves
  (TrickStyleJr saved, then loaded again on the next start), and the official
  BIOS loading path;
- on the PC: 127 VMS files behave the same with the built-in BIOS and the US,
  JP and 1999 prototype BIOSes, 24 BIOS checks pass.

Only on a real console (not tried yet): sound, pad input, the theme on a TV,
the screen mirror and blanking on real VMUs (A1-D1), copy to a real VMU (progress,
beep, then the game starting from the VMU, PNA included), standalone PotatoDC
from the Manifest disc back through GinBoot, the BIOS and dcload exits, an
official BIOS on the Dreamcast, the SD card (browser, `THEME` folder),
game saves on a real VMU (and how the Dreamcast's memory card screen shows them).
Demul: the screen cannot be captured there, only its frame counter and VMU
window were checked.

Not done:

- Building with the Hitachi SHC compiler (the core is written for it but untested there).
- A file system in flash bank 1 (directory and FAT): no program tested needs it.
- IDE (G1 ATA) support is off by default (`IDE=1`): its probe hangs Demul.
