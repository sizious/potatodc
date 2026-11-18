# PotatoDC - VMU Emulator

*A DreamPotato rewrite for the Sega Dreamcast.*

A Sega VMU emulator core in portable C89, ported from
[DreamPotato](https://github.com/RikkiGibson/DreamPotato) (MIT), and a
KallistiOS frontend (`dc/`, built with DreamSDK) that runs VMU programs (VMS
files) on the Dreamcast without the Sega VMU BIOS.

## Two modes

Programs are `.VMS` files (with an optional `.VMI` for the description and
VMU file name) or `.DCI` files (Nexus card dumps: the directory entry gives
the name, type and copy protection, the VMS header the description). Both work
in the browser, standalone mode (`make VMS=game.DCI`), copy to VMU and the PC
tools.

The mode is chosen at start-up from the romdisk:

- **Standalone** (`make VMS=...`): the romdisk holds one `.VMS` (and its `.VMI`).
  It starts at once, with no file browser. R trigger = copy it to a real VMU.
  START, or the program's own exit, leaves PotatoDC.
- **Normal** (`make`): empty romdisk. A file browser lists `/cd`, `/pc` (dcload)
  and `/sd` (SD card adapter), plus `/ide` (G1 ATA) in builds made with `IDE=1`;
  first FAT partition, read-only. The IDE probe is off by default: KOS sends
  IDENTIFY to the IDE slave on the GD-ROM's bus and waits for BSY with no
  timeout, which hung PotatoDC on a black screen in Demul.
  It shows directories and `.VMS` files; the selected file's VMI description is
  shown under the list. A = open / start, B = parent directory, D-pad left/right
  = page, Y = copy to a real VMU, START = leave PotatoDC.

Playing: D-pad, A, B as on the VMU, X = MODE, Y = SLEEP, L trigger = sound on/off
(X in the browser), START = back to the browser (normal mode).

## Leaving PotatoDC

In this order (`dc/platform.c`):

1. **GinBoot**, when the build embeds it (`make GINBOOT=path/1ST_READ.BIN`): for
   the Intro Collection / Manifest disc. Uses the hand-over of the Manifest exit
   loader (`Manifest\disc\hacking\EXIT_LOADER`), unchanged: hardware quiesced,
   operand cache purged, GinBoot copied to `0x8C010000` through P2, GINXFER.BIN's
   register state, `rte`. Since PotatoDC itself runs at `0x8C010000`, that code
   (`dc/exitgo.s`) is copied to a buffer and run from there. GinBoot is stored
   with every bit inverted (`ginboot_inv.py`), so GINXFER.BIN does not find and
   overwrite its `SNIG` block when Manifest starts PotatoDC.
   **Embed the disc's own `1ST_READ.BIN`** (binhacked with that disc's MSINFO),
   and rebuild PotatoDC when it changes, as for `build_exits.py`.
2. **dcload**, when PotatoDC was started from dcload-ip / dcload-serial.
3. **The BIOS menu** otherwise.

## Building (`dc/`)

```
cd dc
dreamsdk-runner make                          # normal mode: potatodc.elf
dreamsdk-runner make cdi                      # + potatodc.cdi; samples/ goes on the disc (/cd)
dreamsdk-runner make cdi CD_DIR=../roms       # same, with another folder of VMS files on the disc
dreamsdk-runner make VMS=../samples/PNA.VMS   # standalone mode
dreamsdk-runner make VMS=... GINBOOT=.../1ST_READ.BIN bin   # POTATODC.BIN for a Ginsu disc
```

Run `make clean` after changing `VMS` or `GINBOOT`. Test options: `AUTOOPEN=1` (normal mode: opens /cd and starts the first file), `AUTOCOPY=1`
(standalone: R then A after 3 s), `AUTOEXIT=<seconds>` (leave by itself).

`make_test_disc.cmd [file.VMS]` builds `test\potatodc-ginsu.cdi`, a minimal Ginsu
disc (GinBoot from the menu disc + a GINSU.INI whose first app is PotatoDC in
standalone mode, GinBoot embedded as the exit). Leaving PotatoDC shows GinBoot's
splash, then PotatoDC again. Extra make options: `set MAKEOPTS=AUTOEXIT=20`.

`samples/` holds the two demos used for testing (noice, PNA).

## Themes

`dc/themes/<name>/` holds a theme: `THEME.INI` (where each text block, the
list, the VMU screen, the progress bar and the help bar go, plus the colours,
VMU screen colours included), `BKGND`, `FONT`, an optional `SPLASH` (normal
mode, fades in and out), and button icons (`BTN_A`, ..., `BTN_L`, `BTN_R`,
`CURSOR`, `ARROW_UP`/`ARROW_DN`), each as `.png` or `.PVR`. `make` builds
`themes/dreamagain` (the Intro Collection look: Manifest's background, font
and buttons) by default; `make THEME=themes/other` or `THEME=` for none. See
`dc/themes/README.md`; `tools/png2pvr.py` converts PNGs (no PIL needed). In
normal mode a `POTATODC` folder on the SD card, disc or PC overrides the
built-in theme.

## Frontend details

Text stays inside the TV title-safe area (y 48-432). The LCD is drawn 8x with a
little persistence (demos flicker pixels for grey shades), sound goes through
`snd_stream` at 22050 Hz, and the screen is mirrored to the VMU in the first slot of every controller
(A1, B1, C1, D1; rotated 180 degrees, since a VMU sits upside down in the
controller). Those VMU screens are blanked when a program stops and when
PotatoDC exits. Every controller plays (buttons combined). Public
names use the `vmue_` prefix because KOS already has `vmu_state`/`vmu_init`. The
KOS 2.3 sound driver is patched at start-up (`msr CPSR_c` -> `CPSR_fc`) so the
stream also plays in Flycast/Demul.

**Copy to VMU.** Reads the first memory card found and only writes after A on
the confirm screen. Checks: card formatted, file name and type from the VMI
(`$58`, `$64`), a game must fit 128 blocks and needs blocks 0..n-1 free, only one
game per card (a game with the same name is replaced), data files need enough
free blocks and a directory slot. The file is read back and compared. While it is written and verified the
screen shows a percentage and a progress bar: KOS' `vmu_block_write()` and
`vmu_block_read()` are wrapped at link time (`-Wl,--wrap`, see `dc/Makefile`),
so every 512-byte block moves the progress and draws a frame. At the end a
short beep plays through the TV (two rising notes = verified, one low note =
failed), even with the emulator sound off. If the VMI
says "data" but the VMS is laid out as a game (code at 0, header at `$200`), it
is installed as a game: that is why PNA (Paranoia) never ran from the VMU, its
VMI marks it as a data file.

## Layout

| Path | What |
|---|---|
| `core/vmu.h` | Public API and machine state (`vmue_state`, about 140 KB, no malloc) |
| `core/vmu.c` | CPU (LC86K87), memory map, SFRs, timers T0/T1/base timer, interrupts, LCD, audio |
| `core/vmu_dci.c` | DCI files (Nexus card dumps): directory entry + byte-swapped data, decoded to VMS |
| `core/vmu_hle.c` | C stand-ins for the BIOS calls ($100 write, $110 verify, $120 read, $130 clock tick, $140 sleep, $1F0 exit) |
| `host/vmurun.c` | Headless PC test harness: PNG contact sheet, WAV, raw LCD frames |
| `dc/main.c` | Frontend: modes, browser, screens, copy to VMU |
| `dc/platform.c`, `dc/exitgo.s` | Storage mounts and the three exits (GinBoot hand-over) |
| `tools/vms2dci.py` | VMS (+VMI) to DCI and back (`-d`) |
| `host/vmubatch.c` | Runs many VMS files headless, one line each (status, freeze, blank, sound) |
| `host/hletest.c` | Checks of the BIOS stand-ins against the disassembly |
| `host/vmutrace.c` | Build with `-DVMUE_TRACE`: instructions/SFRs/stack used, listing of executed code (`vmutrace f.vms 60 list`), linear disassembly (`... list 0480 0600`) |

## Using the core

```c
static vmue_state vmu;

vmue_init(&vmu, NULL);                    /* NULL = no BIOS, use the stand-ins */
vmue_audio_config(&vmu, 22050, 8000);     /* optional */
vmue_load_game(&vmu, vms_data, vms_size); /* loads at flash block 0, boots like the BIOS */
vmue_set_date(&vmu, 2026, 11, 15, 12, 0, 0);

/* every frame (60 Hz): */
vmue_set_buttons(&vmu, VMUE_BTN_A | ...);
vmue_run(&vmu, ticks);                    /* 32768/60: alternate 546 and 547, see vmurun.c */
vmue_get_lcd(&vmu, lcd);                  /* 48x32, 6 bytes per row, MSB = left pixel */
n = vmue_audio_read(&vmu, pcm, max);      /* signed 16-bit mono */
if (vmu.status == VMUE_EXITED) ...        /* program pressed MODE / called EXIT_EX */
```

## Testing on the PC

Build with DreamSDK's MinGW64 gcc:

```
C:\DreamSDK\mingw64\bin\gcc -std=c89 -O2 -o host\vmurun.exe host\vmurun.c core\vmu.c core\vmu_hle.c
host\vmurun.exe path\to\game.VMS 60 out\game 30
```

Checked so far (2026-11-15):

- **Very Much Useless / Noice (2008)**: the whole demo runs: checkerboards, logo,
  twister, VMU logo, 3D object with credits scroller, rotozoomer, faces, "LCP 2008",
  tunnel. Silent (it never starts timer 1). Switches between quartz and RC clock.
- **PNA / Paranoia**: all 16 scenes. Uses timer 1 as a 16-bit frame counter; it is
  silent here because only the 8-bit timer 1 modes drive the speaker.

Not yet verified against real hardware timing.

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
- copy to VMU on Flycast's VMU A1 image (progress, verify), and the official
  BIOS loading path;
- on the PC: 127 VMS files behave the same with the built-in BIOS and the US,
  JP and 1999 prototype BIOSes (`host/vmubatch.c`), 24 BIOS checks pass.

Only on a real console (not tried yet): sound, pad input, the theme on a TV,
the screen mirror and blanking on real VMUs (A1-D1), copy to a real VMU (progress,
beep, then the game starting from the VMU, PNA included), standalone PotatoDC
from the Manifest disc back through GinBoot, the BIOS and dcload exits, an
official BIOS on the Dreamcast, the SD card (browser, `POTATODC` theme folder).
Demul: the screen cannot be captured there, only its frame counter and VMU
window were checked.

Not done:

- Keeping game saves: games write their saves into their own file in the
  emulated flash, which is lost when PotatoDC leaves the program.
- Building with the Hitachi SHC compiler (the core is written for it but untested there).
- A file system in flash bank 1 (directory and FAT): no program tested needs it.
- IDE (G1 ATA) support is off by default (`IDE=1`): its probe hangs Demul.
