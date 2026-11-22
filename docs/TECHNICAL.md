# PotatoDC - Technical Notes

Internal architecture of PotatoDC, instructions for building and testing, and compatibility test results. For end-user documentation, see [README.md](../README.md).

## Repository Structure

| Path | Description |
|---|---|
| `src/core/` | Emulator core: written in C89 with zero external dependencies (`vmu.h` provides the public API) |
| `src/dc/` | Dreamcast frontend (KallistiOS): operating modes, file browser, theme loader, save management, VMU copier, and exit handlers |
| `test/` | Host PC test suite and validation tools for the emulation core (`make test`) |
| `tools/` | Build automation and asset conversion scripts (Python, shell) |
| `themes/` | Visual themes; `default/` is built in by default (see [themes/README.md](../themes/README.md)) |
| `cd_root/` | Excluded from the repository (.gitignore): files placed at the root of the test disc (`/cd`), e.g. `roms/` (VMS/DCI files) and `bios/` (BIOS dumps), packaged by `make cdi` when present |
| `Makefile` | Project makefile; outputs all build artifacts to `build/` |

### Source Files

| Path | Description |
|---|---|
| `src/core/vmu.h` | Public API and machine state structure (`vmue_state`, ~140 KB, zero dynamic allocation) |
| `src/core/vmu.c` | CPU core (Sanyo LC86K87), memory mapping, SFRs, timers (T0, T1, base timer), interrupt dispatch, LCD controller, and audio generation |
| `src/core/vmu_hle.c` | High-level emulation (HLE) C routines replacing BIOS service calls ($100 write, $110 verify, $120 read, $130 clock tick, $140 sleep, $1F0 exit) |
| `src/core/vmu_dci.c` | DCI format decoder (Nexus card dumps): directory entry parsing and 4-byte endian correction converted to VMS |
| `src/core/vmu_image.c` | `.VMU` dump extractor (full 128 KB flash): locates game executable by traversing the root block, directory records, and FAT chains |
| `src/dc/main.c` | Dreamcast frontend: operating mode management, file browser, UI screens, splash animation, VMU copying, and real-time VMU LCD mirroring |
| `src/dc/theme.c` | Theme engine: `THEME.INI` parsing, PVR texture loading, font atlas rendering, and icon management |
| `src/dc/save.c` | Save game management and physical VMU persistence |
| `src/dc/version.c` | "v1.000 (YYYYMMDD)": Makefile's `VERSION` and build date (also the disc's IP.BIN product version and release date), displayed on splash and About screens; compiled on every build |
| `src/dc/platform.c`, `src/dc/exitgo.s` | Filesystem mount management and exit loaders (GinBoot hand-off mechanism) |
| `test/vmurun.c` | Headless execution runner: produces PNG frame contact sheets, WAV audio captures, and raw LCD frame logs |
| `test/vmubatch.c` | Automated batch test runner: executes test suites headless with single-line status summaries (execution state, freeze detection, blank frames, sound, flash writes) |
| `test/vmutrace.c` | Diagnostic profiler (compiled with `-DVMUE_TRACE`): logs instruction, SFR, stack, and BIOS usage, execution traces (`vmutrace f.vms 60 list`), and linear disassemblies (`... list 0480 0600`) |
| `test/hletest.c` | Unit test suite validating BIOS HLE routines against official disassembly behavior |
| `tools/png2pvr.py` | Bidirectional converter between PNG and Sega PVR texture formats (backgrounds, fonts, icons) |
| `tools/stage_theme.sh` | Prepares and converts theme assets for embedding into the romdisk |
| `tools/vms2dci.py` | Bidirectional converter between VMS (+VMI) and DCI formats (`-d`) |
| `tools/make_template.py`, `tools/make_trigger_icons.py` | Generates visual layout templates and L/R analog trigger icon textures |
| `tools/make_font.py` | Generates the font atlas (`FONT.png`) from Topaz a500 TTF (Pillow, fontTools): white glyphs, with PotatoDC adding outlines; `--shadow` bakes a black +2,+2 drop shadow instead |
| `tools/ginboot_inv.py` | Inverts GinBoot binary bits to prevent false signature matches during build packaging |
| `tools/make_test_disc.sh` | Builds a standalone Ginsu test disc image (see below) |

## Building

Run from a KallistiOS shell (on Windows, DreamSDK) at the repository root.
The build requires KallistiOS ports for libpng and zlib (used for runtime PNG decoding):

```
make                                        # Normal mode: build/potatodc.elf
make cdi                                    # + build/potatodc.cdi, bundling cd_root/ (if present) onto the disc (/cd)
make cdi CD_DIR=path/to/vms                 # Same, bundling a custom directory of VMS/DCI files onto the disc
make VMS=cd_root/roms/PNA.VMS cdi           # Standalone autoboot mode
make VMS=... GINBOOT=.../1ST_READ.BIN bin   # build/POTATODC.BIN for a Ginsu compilation disc
make test                                   # Host PC test tools (build/test/), runs BIOS verification tests
make clean
```

The directory `cd_root/` (excluded via `.gitignore`) serves as the disc's root when built
by `make cdi` (`CD_DIR ?= $(wildcard cd_root)`, passed to mkdcdisc via
`-D`): `roms/` (VMU programs; `enter_roms_folder()` navigates here automatically when `/cd` is
opened), `bios/` (BIOS dumps, loaded by `load_bios()`), an optional `THEME/`
directory (`theme_load_external()`), and any other standalone files. Pass `CD_DIR=` (empty)
to build an empty disc root.

Additional build flags: `THEME=dir` (or `THEME=` for a plain UI), `MAIN=` / `FONT=`,
`BIOS=dump.bin`, `IDE=1`; refer to the top of `Makefile`. Run `make clean`
after modifying `VMS`, `GINBOOT`, `BIOS`, or test defines. Automated testing flags:
`AUTOOPEN=1` (normal mode: opens `/cd` and launches the first file),
`AUTOPLAY=1` (simulates A and D-pad inputs like `test/vmubatch.c`),
`AUTOMENU=1` (opens the START menu, navigates to VMU, and presses A),
`AUTOCOPY=1` (standalone mode: presses R then A after 3 s), `AUTOCOPY=2` (presses R only, nothing
written), `AUTOEXIT=<seconds>` (exits automatically after timeout), and `EXTRA_CFLAGS=...`.

`tools/make_test_disc.sh [file.VMS]` (`EXTERNAL=1`: program placed adjacent to
the binary, detailed below) builds `build/testdisc/potatodc-ginsu.cdi`:
a minimal Ginsu disc (combining GinBoot from the menu disc with a GINSU.INI whose primary target
is PotatoDC in standalone mode, with GinBoot embedded as the exit target). Exiting
PotatoDC displays GinBoot's splash screen, followed by PotatoDC again. Extra build options can be passed via
`MAKEOPTS="AUTOEXIT=20" tools/make_test_disc.sh cd_root/roms/PNA.VMS`.

## Operating Modes and Storage

The operating mode is determined at startup from the romdisk: embedding a program (`make
VMS=...`) activates standalone mode, whereas an empty romdisk boots into normal mode with the file browser.
The browser discovers `/cd` (optical disc), `/pc` (dcload), `/sd` (SD card adapter), and
`/ide` (G1 ATA) when compiled with `IDE=1`; the first FAT partition is mounted read-only.
The IDE probe is disabled by default: KOS sends an IDENTIFY command to the IDE slave on the
GD-ROM bus and waits indefinitely for BSY without a timeout, which causes Demul to hang
on a black screen.

**CD lid detection.** In normal mode, `cd_lid_poll()` polls `cdrom_get_status()` 4 times
per second (skipping checks while the drive is busy), whether a game is active or not: `CD_STATUS_OPEN` or
`CD_STATUS_NO_DISC` indicates that the lid is open, incrementing an open counter.
`cd_lid_follow()` handles UI adjustments while viewing the file browser: if the lid opens, the browser
backs out of `/cd` to the device selection list (displaying "Disc removed"); when the lid is closed again (or
if it was opened and closed while a game was running), the browser navigates back into `/cd` (and
its `ROMS` folder) and refreshes directory contents. Browsers viewing other storage devices (`/sd`, `/pc`) remain unaffected. KOS's
`fs_iso9660` driver invalidates its internal cache upon the same status transition (in its vblank
handler), ensuring subsequent `opendir("/cd")` calls read the newly inserted disc. Drive emulators such as
GDEMU never report an open lid status.

Supported program formats include `.VMS` files (with optional `.VMI` files providing titles and VMU
filenames), `.DCI` files (Nexus card dumps: a 32-byte header
provides the name, file type, and copy protection flags, while the VMS header provides the description; data
bytes are arranged in 4-byte reversed endianness), and `.VMU` files (complete 128 KB VMU
flash images: `src/core/vmu_image.c` parses the root block,
traverses directory records and FAT chains, and executes the game as a VMS; dumps
containing only data files are rejected).

**Standalone execution from disc.** Standalone mode also triggers when the romdisk
contains no embedded game, provided PotatoDC was invoked by a Ginsu menu with an adjacent game of the
same base filename. GINXFER.BIN writes the execution context into the first
`GINSU_COMMAND_XFER` structure located in the target binary (matching Katana's
`ginsu.h`: 0x2000 bytes, `'GINS'`, version 1, verify `$3AC59E76`, size
`$2000`). PotatoDC includes an empty context buffer (`g_ginsu_context`,
`src/dc/platform.c`), which is the only occurrence of the `'SNIG'` signature in the binary (the embedded GinBoot
is stored bitwise-inverted, and validation logic checks version, verify, and size fields rather than
the signature itself to avoid literal pool duplication). Its
`gcx_CmdLine` specifies `Ginsu.Command`, e.g. `\VMU\PNA.BIN`: PotatoDC searches for
`/cd/VMU/PNA.VMS` (+ `PNA.VMI`), `PNA.DCI`, and `PNA.VMU`. To build this executable,
use `make GINBOOT=.../1ST_READ.BIN bin` (omitting `VMS=`), and duplicate the binary for each
target game. The script `EXTERNAL=1 tools/make_test_disc.sh cd_root/roms/PNA.VMS` constructs a test
image using this setup (verified in Flycast: loads game, plays, and cleanly exits back to GinBoot).

## Controls and In-Game Menu

Input from all connected controllers is merged, and the analog stick mirrors the
D-pad. In-game mapping: A and B correspond to VMU buttons A and B; X triggers SLEEP; Y triggers MODE; triggers L and R are unused.
START opens the in-game menu (pausing emulator execution while menus,
credits, or copy dialogs are active). The function `menu_items()` places direct program actions
first (Resume while playing, Return in the file list,
both mapped to B; Reset; Stop; Copy to VMU), followed by global settings: Resume / Return,
Sound toggle, TV filter (applicable to interlaced
non-VGA displays: KOS enables PowerVR vertical filtering,
setting `PVR_SCALER_CFG` to 0x401 with `PVR_Y_COEFF` 0x8040, providing a 1/4 1/2 1/4 blend across three
lines; options adjust coefficients: Medium 0xC020 = 1/8 3/4 1/8, Sharp 0xFF00 =
unfiltered line display. To prevent real hardware crashes, `tv_filter_poll()` applies these values from `render_frame()` after
`pvr_wait_ready()` and `pvr_wait_render_done()`, never while rendering is in
flight), VMU target selection (Auto / A1 ... D2,
via `save_set_card()`, for save files and copying), BIOS selection (normal mode only; Built-in/HLE or discovered
dumps: `g_bios_sel`, applied to `g_vmu.rom` by `start_program()` on
the subsequent boot or Reset), Copy to VMU (copies currently running
program or highlighted browser item), Reset (restarts the game after executing
`save_stop()` then `start_program()`, committing and reloading save state), Stop (normal mode: returns
to file browser), About (credits display), and Exit
(terminates PotatoDC). Credits show internal
PotatoDC attribution followed by the active theme's `ABOUT.TXT` (plain text, wrapped
to the list column width), scrollable via the D-pad.

**Text formatting and layout.** The helper `txt_box()` truncates strings to the configured `cols` width
and appends "..." when text overflows, matching the DreamAgain Intro Collection menu. The currently selected
file name scrolls continuously (`scroll_step()`, called
each frame with timing matched to Manifest's
`GetScrolledText()`): pauses for 60 frames, advances one character every 8 frames
until reaching the end, pauses for 90 frames, and resets to the beginning; moving the cursor
resets scroll timing. Embedded names (such as game or file titles) are enclosed between
`NAME_MARK` (`\001`) control characters and rendered using the `[colors] name` palette entry;
`wrap()` and `txt_box()` exclude these control bytes when calculating string length. If a file lacks a `.VMI` descriptor,
its full filename is used as the fallback description (`vms_file.desc`, up to 63 characters),
word-wrapped in the lower description panel.

## Runtime Theme Loading

At startup, `src/dc/theme.c` loads the embedded theme from `/rd/THEME`. In normal mode, it subsequently
probes for a `THEME` directory across `/pc`, `/cd`, and `/sd` in that order: any discovered file
replaces the previously loaded asset (giving highest priority to SD cards), and an external `THEME.INI` overrides
the default layout values. Image lookup checks for `NAME.PVR`, falling back to `NAME.PNG` (or
`name.png`); any existing texture is freed from video memory before allocating the replacement
(as VRAM cannot concurrently accommodate multiple 640x480 framebuffers). PNG assets are decoded using libpng's simplified API
(`png_image_*`, RGBA) and converted following `tools/png2pvr.py`: `MAIN` (or Manifest's `BKGND`),
`MENU`, `ABOUT`, and `SPLASH` (640x480) are packed into 1024x512 RGB565 textures rendered 1:1, or stretched if using
power-of-two resolutions; `FONT` (512x512) and icons are formatted as ARGB4444. All
textures are uploaded in non-twiddled format. Images with invalid dimensions are skipped and logged
to the serial console.

**Font outline generation.** The `FONT` texture contains white glyphs on a transparent background (`themes/default/font.png`, generated by
`tools/make_font.py`). PotatoDC procedurally generates a dark perimeter around each character:
on standard television displays (composite, S-Video, RGB), light text on light backgrounds requires a dark
border to remain legible through analog video blur. During `FONT` loading (PNG or
PVR, twiddled or non-twiddled), white pixels are extracted into a 512x512 bitmask. Once theme assets and
`THEME.INI` are finalized (`font_apply_edge()`, run after loading `/rd/THEME` and repeated whenever an external
`THEME` folder is detected), the font atlas is rebuilt from this mask: each glyph is offset by 3 px
(`FONT_PAD`) within its 24x24 cell, surrounded by a rounded outline (`font_edge_size` px, default
2 px black), a +n,+n drop shadow, or left unbordered using `font_edge_color`, and
uploaded as ARGB4444. During rendering, `theme_text()` draws each 22x22 cell offset by 3 px up and to the left.
The graphics characters (0xB0-0xDF: shades, box drawing, blocks) are drawn without borders to ensure continuous tiling. Because the edge
is modulated by the vertex text color, dark borders remain consistently dark regardless of
font color. Setting `font_edge = font` leaves the `FONT` texture unmodified (using standard 18x18 cells, intended for fonts
with pre-baked outlines or shadows like Manifest).

## Exit Handling

When exiting PotatoDC, exit paths are executed in the following priority order (`src/dc/platform.c`):

1. **GinBoot**, when embedded in the build (`make GINBOOT=path/1ST_READ.BIN`): intended
   for the Intro Collection / Manifest disc. Employs the Manifest exit loader hand-off
   (`Manifest\disc\hacking\EXIT_LOADER`): peripheral hardware is quiesced,
   operand caches are invalidated, GinBoot is copied to `0x8C010000` via P2 space, GINXFER.BIN
   registers are restored, and execution jumps via `rte`. Because PotatoDC itself resides at `0x8C010000`, the trampoline
   code (`src/dc/exitgo.s`) is relocated to a separate buffer and executed from RAM. GinBoot is
   stored bitwise-inverted (`tools/ginboot_inv.py`) to prevent GINXFER.BIN from detecting and
   corrupting its embedded `'SNIG'` block during launch.
   **Always embed the target disc's specific `1ST_READ.BIN`** (binhacked with its MSINFO offsets),
   rebuilding PotatoDC whenever the target executable changes.
2. **dcload**, if PotatoDC was booted over dcload-ip or dcload-serial.
3. **Dreamcast BIOS dashboard** as the default fallback.

Before exiting, connected VMU screens (A1-D1) are cleared and any pending game saves are written to the VMU.

**MODE button confirmation.** When pressing Y (MODE) outside of Run BIOS mode, the
frontend captures a snapshot of the full `vmue_state` structure (`g_mode_snap`, before the emulator processes
the button press). If the game subsequently triggers EXIT_EX within 2 seconds
(`MODE_GRACE_US`), PotatoDC intercepts the exit and displays a confirmation dialog (`CONFIRM_MODE`): pressing START
confirms termination, while pressing B restores the snapshot (retaining accumulated `flash_writes` so that
pending saves are not lost), allowing the game to continue uninterrupted. If an exit occurs later
(for example, via an in-game confirmation prompt confirmed with A), no secondary confirmation is displayed.

## BIOS Emulation

When no external BIOS dump is provided (the default), BIOS service calls are handled by native C routines
(`src/core/vmu_hle.c`). These functions were validated against Falco Girgis' annotated US
v1.05 disassembly ([gyrovorbis/vmu-bios-disassembly](https://github.com/gyrovorbis/vmu-bios-disassembly)):

| Service Call | Official BIOS Routine | High-Level Emulation (HLE) Implementation |
|---|---|---|
| `$0100` / `$0108` FM_WRT_EX / FM_WRTA_EX | FmWrtExGuard + FlashWritePage | Matching guard conditions: FmBank 0 and FmAddrHi <= 2 x GameLastBlock + 1 (single-block games cannot write, matching hardware BIOS behavior), page boundary alignment, identical register post-conditions to FlashProgramPage, and flash icon cleared with XBNK = 2; returns to `$0105` / `$010B` |
| `$0110` FM_VRF_EX | FlashVerifyPage | Identical behavior (ACC = XOR difference of first mismatched byte, or 0 if identical) |
| `$0120` FM_PRD_EX | FlashReadPage | Identical behavior: reads 128 bytes into `$80-$FF` (the read loop's `bz` opcode tests ACC as the destination pointer, rather than TRL; contrary to comments in some disassemblies), setting TRL = start + `$80`, ACC = 0, FPR = FmBank |
| `$0130` TIMER_EX | BaseTimerIsr + ClockTick | Complete calendar calculation including varying month lengths and leap years, YearDiv4 calculation, input state tracking, and IdleTicks / HalfSecTicks / FastTicks counters; preserves PSW; returns to `$0139` |
| `$0140` SLEEP_EX | SleepUntilWake | Powers down LCD, awaits button release, enables Port 3 interrupt, awakens on SLEEP button event, restores LCD, sets IdleTicks = 1 |
| `$01F0` EXIT_EX | ExitToBios | Halts program execution (returning to the file browser or exiting; triggers confirmation if pressed within 2 s of MODE) |

Games boot into the state established by GameModeLaunch (`OCR=$A3`, `SP=$7F`, RAM
bank 1, game icon enabled, `GameLastBlock` set, `BatteryCheck = 0`). Unimplemented features:
low-battery warning screens (Port 7 always reports nominal battery levels) and controller-docked
communication routines. The test suite `test/hletest.c` verifies HLE routine accuracy across 24 test cases.

Compatibility was tested across 127 VMS programs (`test/vmubatch.c`, executing for 40 seconds each with scripted inputs)
comparing the HLE engine against official US v1.05 (MD5 `322054c6...`),
Japanese, and 1999 prototype (v1.005) BIOS dumps: all configurations produced identical execution
traces. This testing resolved an edge-case bug where executing FM_PRD_EX from a 256-byte boundary
incorrectly copied 256 bytes and corrupted RAM `$00-$7F` (which previously caused PocketGTAmerica to hang on boot).

**Official BIOS integration.** Use `make BIOS=path/to/dump.bin` to embed a BIOS dump into the romdisk as
`VMU_BIOS.BIN`. In normal mode, PotatoDC also searches `/cd`, `/sd`, `/ide`, and `/pc` (in priority order)
for `VMU_BIOS.BIN` at the root, followed by any `*.bin` files inside a `BIOS`
directory (`add_bios()` automatically skips non-BIOS files and duplicate images);
standalone mode reads exclusively from the romdisk, avoiding unnecessary disc access on Ginsu compilations. A BIOS
image is accepted if it is exactly 64 KB and its firmware table (`$0100`, `$01F0`) is not empty.
Up to 10 valid dumps can be stored concurrently. By default
(`g_bios_auto`), PotatoDC uses its built-in HLE routines for optimal compatibility, unless a BIOS dump was
specifically embedded at build time (`/rd`, `make BIOS=`). The menu allows switching between any available BIOS.
Dumps are labeled in the UI as "Sega" followed by their version string (e.g. "BIOS: Sega v1.005
(1999/10/26)"). When using an official BIOS, system service calls execute real Sanyo firmware
routines; games still launch directly without navigating the VMU clock setup, and EXIT_EX terminates execution normally.

**Run BIOS mode** (available via START menu or pressing Y in the file browser when an official BIOS is
selected; the version string is parsed from the dump's
internal header by `bios_version()`). `start_bios()`
formats flash memory as an empty VMU (`vmue_format_flash()`, matching DreamPotato's
`FileSystem.InitializeFileSystem()` layout: root block 255, FAT block
254, directory blocks 253..241, 200 user blocks, system reserved blocks 200..240,
and game execution area 0..127, initialized with the current Dreamcast system time) and boots the BIOS from
reset (`vmue_boot_bios()`, setting PC to 0 in ROM, initiating initial clock setup). Setting
`bios_menu` ensures that EXIT_EX calls at `$01F0` return to the BIOS system menu
instead of halting execution. If a `.VMU` file is highlighted or running,
its 128 KB contents are loaded directly into flash (`g_bios_image`; unformatted files fall
back to an empty flash structure). Reset restarts execution with identical contents
(re-formatting or reloading the dump); Copy to VMU is hidden from the menu, and no data is written to
storage. On PC: run `VMU_BIOS=dump.bin build/test/vmurun.exe BIOS 20 out 60` (empty VMU)
or `VMU_BIOS=dump.bin BIOS_BOOT=1 build/test/vmurun.exe image.vmu ...`. Testing with the US
BIOS confirmed: initial date configuration, Game mode execution of an embedded Tetris game, MODE returning
cleanly to the BIOS menu via EXIT_EX, and accurate file management display (193 free blocks).

## Save Data Management

Implemented in `src/dc/save.c`. The core tracks total bytes written to flash memory
(`vmue_state.flash_writes`, updated by HLE FM_WRT calls as well as direct STF opcodes under
official BIOS execution).

- **Save file format**: standard VMU data package created using KOS' `vmu_pkg_build()`: short
  description "PotatoDC save", long description matching the game's title, application ID
  `POTATODC`, and a single 32x32 potato icon generated procedurally. Filename: `PDC` followed
  by the 8-digit hexadecimal CRC-32 of the original game file.
- **Payload layout**: `'PDCS'` signature, version 1, total page count (u16), CRC-32 and file size
  of the original program file (u32 each), followed by changed 128-byte pages formatted as page index
  (u16) and 128 bytes of data. Comparison spans the file's length rounded up to whole
  blocks. Saves requiring more than 40 blocks are rejected.
- **Write timing**: committed 2 seconds after the last flash write activity, as well as when the game stops
  or PotatoDC terminates; skipped if the payload CRC matches existing data on the VMU.
  Target card: the VMU containing an existing save file, otherwise the first card (A1 ... D2)
  where `vmufs_write()` succeeds; if a specific VMU is selected in the menu, only that card
  is accessed (for both loading and saving via `card()`).
- **Load sequence**: handled in `start_program()` following `vmue_load_game()`: the first card holding
  a valid save package with matching CRC and size applies its modified pages to flash memory.
- Copying a running game to a physical VMU transfers active flash contents (including modified save state)
  rather than the original program file.

## Configuration File

Settings are saved in `POTATODC.SYS`, a 2-block VMU data file (`settings_read()` /
`settings_write()` in `save.c`; short description "PotatoDC", long description
"PotatoDC settings", using the same potato icon). The 49-byte payload is serialized
in `main.c` (`settings_build()` / `settings_apply()`): `'PDCC'` header,
version 1, sound toggle, TV filter mode, destination VMU (0 for Auto, 1..8 for A1 ... D2), and BIOS mode (0 for
auto-detect `g_bios_auto`; 1 for Built-in/HLE; 2 for specific BIOS dump identified by 40-byte version string).

- **Loading**: executed by `settings_load()` at startup following `load_bios()` (in normal
  mode, immediately after the splash screen), scanning cards A1 ... D2. Standalone
  mode restores all options except BIOS selection, preserving stored BIOS configuration
  when rewriting settings.
- **Saving**: executed by `settings_store()` upon closing the START menu (main loop:
  `g_menu` transition 1 -> 0) and during `leave()`, occurring only if configuration has changed
  since loading (`g_set_saved`). Target card: original source card
  (`g_set_port`/`g_set_unit`), or resolved via `card()` (menu-selected VMU or first card with
  sufficient space).
- Loading and saving both show an on-screen notice for 3 seconds (`notice()`: in the theme layout,
  `panel_notice()` draws it centered near the bottom in the popup colors, opaque; in the plain
  layout it is row 14). Saving also makes that VMU beep once (`vmu_beep_start()`, if sound is
  enabled); loading does not. `leave()` ensures that the beep completes (up to 500 ms) before
  shutdown.

## Frontend Implementation Details

All user interface text is rendered within the standard television title-safe boundary. The virtual VMU LCD retains simulated
phosphor persistence (emulating software grayscale flickering); position, scaling, and
colors are defined by the active theme (`[lcd] scale`; 8x in the plain layout). Status indicators
(file, game, clock, flash; mapped to XRAM bank 2, bytes `$181`-`$184`) are displayed
below the screen. Audio is streamed via `snd_stream` at 22,050 Hz mono, while the LCD
framebuffer is mirrored in real time to slot 1 VMUs on all connected controllers (A1,
B1, C1, D1; rotated 180 degrees to account for the controller's inverted VMU orientation). While idling
outside games (splash screen, file browser, menus, credits), connected
VMUs display the theme icon (`VMUICON.bmp`, 48x32, converted to the 192-byte
`VMUICON.BIN` via `tools/bmp2vmu.py`; hot-plugged VMUs receive the icon upon connection).
All connected controllers provide concurrent input. Core API symbols utilize the
`vmue_` prefix to prevent collisions with KallistiOS' native `vmu_state`/`vmu_init` symbols. The KOS 2.3
ARM sound driver is patched in RAM at boot (`msr CPSR_c` -> `CPSR_fc`) to ensure reliable audio playback
in emulators like Flycast and Demul.

**Copy to VMU routine.** Detects available memory cards and requires user confirmation via button A before writing.
Pre-flight checks: verifies filesystem formatting, extracts filename and metadata from the VMI
(`$58`, `$64`) or DCI directory header, verifies that game data fits within 128 blocks
with blocks 0..n-1 unallocated, enforces the single-game-per-card limitation (replacing existing games of the same
title), and checks directory entry and block availability for data files. Written data
is verified via readback comparison. During transfer, the screen renders an active
percentage and progress bar: KOS' `vmu_block_write()` and `vmu_block_read()` functions
are wrapped at link time (`-Wl,--wrap`, defined in `Makefile`), advancing progress indicators and updating
the display on every 512-byte block transfer. When sound is enabled, the target VMU emits an
audible signal (`copy_beep()` using raw tone `0x000065F0`: a single beep for success, three
for failure; managed by `vmu_beep_poll()` each frame and finalized in `leave()`). Cards lacking
`MAPLE_FUNC_CLOCK` hardware fall back to TV audio tones (two rising notes on success,
one low tone on failure). Game audio is exclusively output through the TV: because docked VMUs
run from a 6 MHz clock, the VMU piezo buzzer cannot produce frequencies below approximately 3.9 kHz. If a VMI header
flags a file as "data" but its VMS binary contains executable game structures (reset vectors at offset 0,
header at `$200`), PotatoDC installs it as a game executable (resolving issues where titles like PNA / Paranoia
failed to execute on real VMUs due to incorrect VMI metadata).

## Core API Usage

```c
static vmue_state vmu;

vmue_init(&vmu, NULL);                    /* NULL = use internal HLE routines instead of official BIOS */
vmue_audio_config(&vmu, 22050, 8000);     /* Optional audio configuration */
vmue_load_game(&vmu, vms_data, vms_size); /* Loads into flash block 0, initializing boot state */
vmue_set_date(&vmu, 2026, 11, 15, 12, 0, 0);

/* Execute once per frame (60 Hz): */
vmue_set_buttons(&vmu, VMUE_BTN_A | ...);
vmue_run(&vmu, ticks);                    /* 32768 / 60: alternate between 546 and 547 ticks (see test/vmurun.c) */
vmue_get_lcd(&vmu, lcd);                  /* 48x32 framebuffer, 6 bytes per row, MSB = leftmost pixel */
icons = vmue_get_icons(&vmu);             /* Bitmask of VMUE_ICON_FILE / GAME / CLOCK / FLASH */
n = vmue_audio_read(&vmu, pcm, max);      /* Signed 16-bit mono audio samples */
if (vmu.status == VMUE_EXITED) ...        /* Program pressed MODE or invoked EXIT_EX */
```

DCI images must first be processed with `vmue_dci_decode()` (`src/core/vmu.h`).

## PC Testing and Diagnostics

Running `make test` builds native command-line binaries in `build/test/` using host GCC,
followed by execution of `hletest`. Example workflows:

```
build/test/vmurun.exe cd_root/roms/PNA.VMS 60 out/pna 30      # Outputs PNG frame contact sheet, WAV audio, and raw LCD logs
build/test/vmubatch.exe -s 40 cd_root/roms/*.vms              # Batch test suite: summary report per file
build/test/vmutrace.exe cd_root/roms/PNA.VMS 60                # Profiling and execution trace logging
VMU_BIOS=dump.bin build/test/vmurun.exe ...                   # Test using an official BIOS dump
build/test/vmubatch.exe -b dump.bin ...
```

Verified test cases (2026-11-15): **Very Much Useless / Noice (2008)**: complete demo execution
(checkerboard effects, logo rendering, 3D credits scroller, rotozoomer,
tunnel sequence); runs silently (does not initialize timer 1);
dynamically toggles between quartz and RC clock modes. **PNA / Paranoia**: all 16 scenes run
correctly; utilizes timer 1 as a 16-bit frame counter (silent in this mode, as only 8-bit timer 1
modes route audio to the speaker).

## Architectural Differences from DreamPotato

- Timing is calculated directly in 32,768 Hz quartz ticks using integer accumulators, avoiding
  expensive 64-bit arithmetic and floating-point math on the SH-4.
- Audio synthesis utilizes a fixed-point box filter over timer 1 output pulses, coupled with a DC blocking filter.
- In 16-bit timer mode, T0H/T1H registers only trigger overflow logic when an actual increment occurs.
- Timer 1 routes audio to the speaker strictly during 8-bit modes (DreamPotato incorrectly routed
  T1L pulses in 16-bit mode, generating buzzing in titles like PNA).
- Excludes serial port communication, Maple bus emulation, flash bank 1 filesystem support, save states, and debugging stubs.

## Compatibility and Roadmap

Verified in Flycast and partially in Demul (2026-11-18):

- Normal browser mode (theming, splash animations, `/cd` navigation, VMS and DCI loading,
  and real-time status icons) and standalone autoboot mode.
- GinBoot hand-off on Ginsu test compilations (PotatoDC -> GinBoot -> PotatoDC loop), across both operating modes.
- Copying to VMU verified against Flycast VMU images (progress tracking and readback validation), save file
  persistence (TrickStyleJr save creation and subsequent reload verified), and official BIOS dump detection.
- On a real console (2026-11-22): the theme on a TV (with the font outline), the CD lid
  (disc removed and swapped in the file browser), and the SD card.
- Host PC verification: 127 VMS programs verified to produce identical results across HLE and US/JP/prototype BIOS dumps;
  all 24 HLE unit tests pass.

Pending hardware testing on physical Dreamcast consoles: audio output fidelity, analog controller input,
LCD mirroring and blanking across physical VMUs (A1-D1), writing to real VMUs (verification beeps,
game execution from VMU flash), standalone Ginsu hand-off through Manifest, dcload and BIOS exit paths,
and Dreamcast memory card manager compatibility.
Demul limitations: direct framebuffer capture is unsupported; verification was limited to internal frame counters and VMU window rendering.

Not done:

- Compilation using the official Hitachi SHC toolchain (core architecture is C89-compliant but unverified on SHC).
- Extended filesystem management in flash bank 1 (FAT and directory tables): currently omitted as no tested software requires it.
- IDE (G1 ATA) hard drive support remains disabled by default (`IDE=1`) pending resolution of device discovery hangs in Demul.
