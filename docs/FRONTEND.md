# Dreamcast Frontend & Platform Integration

This document describes the Dreamcast-specific frontend architecture of PotatoDC, including storage management, video and audio output, controller input, menu systems, and exit mechanisms.

For the core emulator engine, see [EMULATION.md](EMULATION.md); for save management, see [SAVES_SETTINGS.md](SAVES_SETTINGS.md).

## Operating Modes

PotatoDC operates in one of two modes, determined at boot time:

1. **Normal Browser Mode**: Activated when no game is embedded in the romdisk. Displays the interactive file browser, storage navigation, visual theme, and START menu.
2. **Standalone Autoboot Mode**: Activated when a game was embedded at build time (`make VMS=...`), when the build names a program file on the disc (`make PROGRAM=...`), or when a Ginsu compilation menu names the program (on the command line, or by the executable's own name). Boots directly into the program without displaying the browser, after the splash screen; the splash is skipped when the exit goes to an exit program (started by a Ginsu menu, or built with `make EXITPROGRAM=` or `make EXITPROGRAM_EMBED=`).

### Standalone Execution from Disc (Ginsu Launch Context)

On Ginsu discs, PotatoDC can run standalone without requiring each game to be embedded into the binary:

1. A master menu launches PotatoDC through `GINSU.INI`'s `Ginsu.Command`.
2. `GINXFER.BIN` writes execution parameters into a `GINSU_COMMAND_XFER` block located within PotatoDC's memory (`g_ginsu_context` in `src/dc/platform.c`): the command line, already split into arguments (each one NUL-terminated, an empty one at the end, as `gsGetArgV()` reads them), and the base path (`Ginsu.Path`).
3. PotatoDC looks for the program (`find_external()` in `src/dc/main.c`), in this order:
   - **The first argument**: `Ginsu.Command = "\VMU\POTATODC.BIN NOICE.VMS"` plays `NOICE.VMS`, so one `POTATODC.BIN` serves every program. A relative name is in `Ginsu.Path`; one starting with `\` is from the disc root. The value must be quoted: INI values stop at a space (Ginsu.pdf, 7.2), and only the executable would arrive.
   - **The build's `PROGRAM=`**, if any (below).
   - **The executable's own name**: `\VMU\PNA.BIN` plays `PNA.VMS` next to it (one copy of the binary per program).
4. A name without an extension takes `NAME.VMS` (+ `NAME.VMI`), else `NAME.DCI`, else `NAME.VMU`. If found, PotatoDC enters standalone mode and launches the game immediately.

To build this multi-game binary (a plain `make bin` works too: started by a Ginsu menu, PotatoDC reads GinBoot from the disc at exit):
```sh
make EXITPROGRAM=/cd/1ST_READ.BIN bin            # exit program read from the disc at exit, nothing embedded
make EXITPROGRAM_EMBED=path/to/1ST_READ.BIN bin  # exit program embedded, as a fallback
```

### Standalone Execution from Disc Without Ginsu (`make PROGRAM=`)

Outside Ginsu, nothing tells a Dreamcast program its own file name, so the program to run is named at build time: `make PROGRAM=/VMU/NOICE.VMS cdi` stores only that path (from the disc root; `/cd/...` works too, and without an extension the `.VMS` / `.DCI` / `.VMU` lookup applies). At start-up, PotatoDC reads the file from the disc and runs it in standalone mode, like `VMS=`, but the program stays a plain file on the disc. The Makefile passes the path without its leading `/` (`PROGRAM_PATH`), as MSYS would otherwise turn it into a Windows path for the compiler.

## Storage Device Management

PotatoDC mounts storage devices using KallistiOS filesystem drivers:

| Mount Point | Device | Description |
|---|---|---|
| `/cd` | Optical Drive | GD-ROM / CD-R disc filesystem (`fs_iso9660`) |
| `/sd` | SD Card Adapter | Serial port SD card adapter (`fs_fat`, read-only) |
| `/pc` | Host PC | Active when booted over dcload-ip or dcload-serial |
| `/ide` | G1 ATA Hard Drive | Internal IDE drive; enabled only when built with `IDE=1` |

> [!NOTE]
> The IDE probe is disabled by default: KOS sends an `IDENTIFY` command to the IDE slave on the GD-ROM bus and waits indefinitely for `BSY` without a timeout, causing Demul to hang on a black screen.

### CD Lid Detection & Disc Swapping

In normal mode, `cd_lid_poll()` queries `cdrom_get_status()` 4 times per second (skipping checks when the drive is busy):

- `CD_STATUS_OPEN` or `CD_STATUS_NO_DISC` indicates that the drive lid is open.
- If the lid opens while browsing `/cd`, the file browser backs out to the device selection screen and displays `"Disc removed"`.
- When the lid is closed (or if it was opened and closed while a game was running), the browser navigates back into `/cd` (and its `ROMS` folder) and refreshes directory contents.
- KOS's `fs_iso9660` cache is invalidated automatically on status change, ensuring the new disc is read cleanly.
- Browsers viewing `/sd` or `/pc` remain unaffected. Drive emulators (such as GDEMU or MODE) do not report open lid events.

## Video & Display Subsystem

### Television Title-Safe Rendering

All UI text and elements are constrained within standard TV title-safe zones (x: 32-608, y: 24-456) to ensure complete visibility on CRT screens without overscan cropping.

### VMU LCD Screen Emulation

- **Scaling & Positioning**: Configured via `[lcd]` in `THEME.INI` (`scale`, `x`, `y`, `bezel`). The default layout uses 8x scale (384x256 pixels). Decimal scaling factors are supported while preserving the native 3:2 aspect ratio.
- **Phosphor Persistence**: Simulated grayscale persistence (`PERSIST = 96`) blends pixel states between frames to accurately reproduce VMU LCD response and software grayscale modulation.
- **Status Indicators**: VMU status icons (file, game, clock, flash) mapped to XRAM bank 2 (`$181`-`$184`) are rendered horizontally below the virtual LCD.
- **Real-Time Controller Mirroring**: The LCD framebuffer is mirrored in real time to the VMU in slot 1 of every connected controller (A1, B1, C1, D1), rotated 180 degrees to account for the inverted controller VMU slot. While idle in menus or browser, connected VMUs display the theme icon (`VMUICON.bmp`).

### Television Video Filtering (PVR Scaler)

For interlaced non-VGA video signals (composite, S-Video, RGB/SCART), PotatoDC allows adjusting PowerVR vertical line smoothing:

- **Sharp** (default): `PVR_Y_COEFF = 0xFF00` (unfiltered single-line display; crispest text).
- **Medium**: `PVR_Y_COEFF = 0xC020` (1/8, 3/4, 1/8 three-line blend).
- **Soft**: `PVR_Y_COEFF = 0x8040` (1/4, 1/2, 1/4 three-line blend; standard Dreamcast filtering).

Filter parameters are applied via `tv_filter_poll()` during `render_frame()` after `pvr_wait_ready()` and `pvr_wait_render_done()` to avoid hardware bus contention.

## Audio Subsystem

- Emulated VMU audio is streamed through KallistiOS' `snd_stream` driver at 22,050 Hz mono.
- At startup, PotatoDC patches the KOS 2.3 ARM sound driver in RAM (`msr CPSR_c` -> `CPSR_fc`) to guarantee consistent playback in emulators (Flycast, Demul) as well as real hardware.
- Game audio outputs exclusively through the TV: docked VMUs receive a 6 MHz clock, meaning the physical VMU buzzer cannot produce frequencies below ~3.9 kHz.

## Controller Input & Menus

- Inputs from all connected controllers are merged; the analog thumbstick mirrors the D-pad.
- **Controls**: A and B map to VMU A/B; X triggers SLEEP; Y triggers MODE; START opens the menu.
- **START Menu Navigation**: Up/Down navigates with accelerating auto-repeat; A selects; B or START cancels/closes.
- **Confirmation Dialogs**: Reset, Stop, Exit, and Run BIOS during gameplay prompt for confirmation (`g_confirm`: START confirms, B cancels; button A does not confirm, preventing accidental presses). Choosing Built-in/HLE while Run BIOS runs asks too (`CONFIRM_HLE`).
- **MODE Grace Period**: Pressing MODE (Y) takes a snapshot of emulator state (`g_mode_snap`). If the game terminates via `EXIT_EX` within 2 seconds (`MODE_GRACE_US`), a confirmation popup appears (`CONFIRM_MODE`); pressing B restores state and resumes execution uninterrupted.

## Exit Handling

When selecting **Exit** from the START menu, PotatoDC shuts down through one of three pathways (`src/dc/platform.c`):

1. **Exit program** (GinBoot on a Ginsu disc): The image is taken from, in this order: the file named at build time (`make EXITPROGRAM=/cd/...`, any KOS path and any program, read at exit time, nothing embedded); else, when a Ginsu menu started PotatoDC, the disc itself (`/cd/1ST_READ.BIN`, the disc's own binhacked boot binary), accepted only if it holds a Ginsu context block like GinBoot does. Either file is unscrambled first when libbincheck (`src/bincheck`) finds it scrambled, as a CD-R's `1ST_READ.BIN` is. Then the copy embedded at compile time (`make EXITPROGRAM_EMBED=...`), stored bitwise-inverted (`tools/exitprog_inv.py`) so GINXFER does not overwrite it at launch. A single generic build (no `EXITPROGRAM_EMBED`) thus works on every Ginsu disc, and needs no rebuild when the disc's MSINFO changes. Either way, PotatoDC quiesces hardware, flushes operand cache, copies the image to `0x8C010000` via P2 space using a relocated RAM trampoline (`src/dc/exitgo.s`), restores registers, and transfers control via `rte`. If no image can be used, the next pathway is taken. The former `GINBOOT=` option is refused with a message naming the new ones.
2. **dcload**: If booted over dcload-ip or dcload-serial, returns control to `dc-tool`.
3. **Dreamcast Dashboard**: Default fallback returning to the system BIOS menu.

Before exiting, connected VMU screens (A1-D1) are cleared, pending save data is flushed to flash, and any active settings beep is allowed to complete.
