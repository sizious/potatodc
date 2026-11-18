# PotatoDC - VMU Emulator

*A DreamPotato rewrite for the Sega Dreamcast.*

A Sega VMU emulator core in portable C89, ported from
[DreamPotato](https://github.com/RikkiGibson/DreamPotato) (MIT), and a
KallistiOS frontend built with DreamSDK that runs VMU programs on the
Dreamcast, with or without the Sega VMU BIOS.

## Repository

| Path | What |
|---|---|
| `src/core/` | Emulator core: C89, no dependencies (`vmu.h` is its API) |
| `src/dc/` | Dreamcast frontend (KallistiOS): modes, browser, themes, copy to VMU, exits |
| `test/` | PC test tools for the core (`make test`) |
| `tools/` | Build and asset scripts (Python, sh) |
| `themes/` | Themes; `dreamagain/` is the default |
| `samples/` | Not in the repository (ignored): VMS/DCI files for testing, put on the disc by `make cdi` when present |
| `Makefile` | Builds everything into `build/` |

## Building

From the DreamSDK shell, at the repository root:

```
make                                        # normal mode: build/potatodc.elf
make cdi                                    # + build/potatodc.cdi, samples/ (if present) on the disc (/cd)
make cdi CD_DIR=path/to/vms                 # same, with another folder of VMS/DCI files on the disc
make VMS=samples/PNA.VMS cdi                # standalone mode
make VMS=... GINBOOT=.../1ST_READ.BIN bin   # build/POTATODC.BIN for a Ginsu disc
make test                                   # PC test tools (build/test/), runs the BIOS checks
make clean
```

Other options: `THEME=dir` (or `THEME=` for none), `BKGND=` / `FONT=`,
`BIOS=dump.bin`, `IDE=1`; see the top of the `Makefile`. Run `make clean`
after changing `VMS`, `GINBOOT`, `BIOS` or the test defines. Test options:
`AUTOOPEN=1` (normal mode: opens `/cd` and starts the first file),
`AUTOPLAY=1` (presses A and the D-pad like `test/vmubatch.c`),
`AUTOCOPY=1` (standalone: R then A after 3 s), `AUTOCOPY=2` (R only, nothing
written), `AUTOEXIT=<seconds>` (leave by itself), `EXTRA_CFLAGS=...`.

`tools/make_test_disc.sh [file.VMS]` builds `build/testdisc/potatodc-ginsu.cdi`,
a minimal Ginsu disc (GinBoot from the menu disc + a GINSU.INI whose first app
is PotatoDC in standalone mode, GinBoot embedded as the exit). Leaving
PotatoDC shows GinBoot's splash, then PotatoDC again. Extra make options:
`MAKEOPTS="AUTOEXIT=20" tools/make_test_disc.sh samples/PNA.VMS`.

## Two modes

Programs are `.VMS` files (with an optional `.VMI` for the description and
VMU file name) or `.DCI` files (Nexus card dumps: the directory entry gives
the name, type and copy protection, the VMS header the description). Both work
in the browser, standalone mode (`make VMS=game.DCI`), copy to VMU and the PC
tools.

The mode is chosen at start-up from the romdisk:

- **Standalone** (`make VMS=...`): the romdisk holds one program. It starts at
  once, with no file browser. R trigger = copy it to a real VMU. START, or the
  program's own exit, leaves PotatoDC.
- **Normal** (`make`): no program in the romdisk. A splash screen fades in and
  out, then a file browser lists `/cd`, `/pc` (dcload) and `/sd` (SD card
  adapter), plus `/ide` (G1 ATA) in builds made with `IDE=1`; first FAT
  partition, read-only. The IDE probe is off by default: KOS sends IDENTIFY to
  the IDE slave on the GD-ROM's bus and waits for BSY with no timeout, which
  hung PotatoDC on a black screen in Demul. A = open / start, B = parent
  directory, D-pad left/right = page, X = sound on/off, Y = copy to a real VMU,
  START = leave PotatoDC.

Playing: D-pad, A, B as on the VMU, X = MODE, Y = SLEEP, L trigger = sound
on/off, START = back to the browser (normal mode). Every controller plays
(buttons combined).

## Game saves

Games save into their own file in flash. PotatoDC keeps those changes on a real
VMU (`src/dc/save.c`), as a normal data file the Dreamcast's memory card screen
shows: "PotatoDC save", the program's description and a potato icon, named
`PDC` + 8 hex digits of the CRC-32 of the original program file (one save per
program, on any card). It holds only the 128-byte pages that differ from the
original file (a few pages: usually 2 blocks; more than 40 blocks is refused).

- **Written** 2 s after the game's last flash write, and when the program stops
  or PotatoDC exits; an identical save is not rewritten. It goes to the card
  that already has it, else the first card (A1 ... D2) it fits on.
- **Loaded** when the program starts: every card is searched; the save is used
  only if its CRC and size match the program file.
- **Copy to VMU** of the program that is playing copies it with its saves.
- The play screen shows "Save: VMU A1", "Save: loaded, VMU A1", "Save: saved,
  VMU A1", "Save: no VMU", or the error. Without a VMU nothing is kept.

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

The VMU screens (A1-D1) are blanked first.

## Themes

`themes/<name>/` holds a theme: `THEME.INI` (where each text block, the list,
the VMU screen and its status icons, the progress bar and the help bar go,
plus the colours, VMU screen colours included), `BKGND`, `FONT`, an optional
`SPLASH` (normal mode), and button icons (`BTN_A`, ..., `BTN_L`, `BTN_R`,
`CURSOR`, `ARROW_UP`/`ARROW_DN`), each as `.png` or `.PVR`. `make` builds
`themes/dreamagain` (the Intro Collection look: Manifest's background, font
and buttons) by default; `make THEME=themes/other`, or `THEME=` for the plain
look. See `themes/README.md` and `themes/TEMPLATE.png`; `tools/png2pvr.py`
converts PNGs (no PIL needed). In normal mode a `POTATODC` folder on the SD
card, disc or PC overrides the built-in theme.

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
| `$01F0` EXIT_EX | ExitToBios | stops the program (the player goes back to its list / exits) |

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

**Official BIOS.** Put a dump of the VMU BIOS (64 KB) in the romdisk with
`make BIOS=path/to/dump.bin` (stored as `VMU_BIOS.BIN`). Normal mode also looks
for `VMU_BIOS.BIN` on `/cd`, `/sd` and `/pc`, in that order; standalone mode
only uses the romdisk, so a Ginsu disc is never read. With a BIOS the
program's calls run the real code; the game still starts directly (no BIOS
menu) and EXIT_EX still ends it. The play screen shows "BIOS: Sega" or
"BIOS: built-in". No BIOS is included: it is Sega's copyrighted code.

## Frontend details

Text stays inside the TV title-safe area. The VMU screen keeps a little
persistence (demos flicker pixels for grey shades), its size, place and
colours come from the theme (plain layout: 8x); the four VMU status icons
(file, game, clock, flash) are shown under it, lit as the program sets them.
Sound goes through `snd_stream` at 22050 Hz, and the screen is mirrored to the
VMU in the first slot of every controller (A1, B1, C1, D1; rotated 180
degrees, since a VMU sits upside down in the controller). Those VMU screens
are blanked when a program stops and when PotatoDC exits. Public names use the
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
block moves the progress and draws a frame. At the end a short beep plays
through the TV (two rising notes = verified, one low note = failed), even with
the emulator sound off. If the VMI says "data" but the VMS is laid out as a
game (interrupt vectors at 0, header at `$200`), it is installed as a game:
that is why PNA (Paranoia) never ran from the VMU, its VMI marks it as a data
file.

## Source files

| Path | What |
|---|---|
| `src/core/vmu.h` | Public API and machine state (`vmue_state`, about 140 KB, no malloc) |
| `src/core/vmu.c` | CPU (LC86K87), memory map, SFRs, timers T0/T1/base timer, interrupts, LCD, audio |
| `src/core/vmu_hle.c` | C stand-ins for the BIOS calls ($100 write, $110 verify, $120 read, $130 clock tick, $140 sleep, $1F0 exit) |
| `src/core/vmu_dci.c` | DCI files (Nexus card dumps): directory entry + byte-swapped data, decoded to VMS |
| `src/dc/main.c` | Frontend: modes, browser, screens, splash, copy to VMU, VMU mirror |
| `src/dc/theme.c` | Themes: THEME.INI, PVR images, font, icons |
| `src/dc/save.c` | Game saves on a real VMU |
| `src/dc/platform.c`, `src/dc/exitgo.s` | Storage mounts and the three exits (GinBoot hand-over) |
| `test/vmurun.c` | Runs a program headless: PNG contact sheet, WAV, raw LCD frames |
| `test/vmubatch.c` | Runs many programs headless, one line each (status, freeze, blank, sound) |
| `test/vmutrace.c` | Built with `-DVMUE_TRACE`: instructions/SFRs/stack/BIOS calls used, listing of executed code (`vmutrace f.vms 60 list`), linear disassembly (`... list 0480 0600`) |
| `test/hletest.c` | Checks of the BIOS stand-ins against the disassembly |
| `tools/png2pvr.py` | PNG <-> PVR (background, font, icons) |
| `tools/stage_theme.sh` | Copies / converts a theme folder into the romdisk |
| `tools/vms2dci.py` | VMS (+VMI) to DCI and back (`-d`) |
| `tools/make_template.py`, `tools/make_trigger_icons.py` | Theme template image, L/R trigger icons |
| `tools/ginboot_inv.py` | Stores GinBoot inverted for the build |
| `tools/make_test_disc.sh` | Ginsu test disc (see Building) |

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
build/test/vmurun.exe samples/PNA.VMS 60 out/pna 30      # PNG, WAV, LCD frames
build/test/vmubatch.exe -s 40 samples/*.VMS              # one line per file
build/test/vmutrace.exe samples/PNA.VMS 60                # what the program uses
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
official BIOS on the Dreamcast, the SD card (browser, `POTATODC` theme folder),
game saves on a real VMU (and how the Dreamcast's memory card screen shows them).
Demul: the screen cannot be captured there, only its frame counter and VMU
window were checked.

Not done:

- Building with the Hitachi SHC compiler (the core is written for it but untested there).
- A file system in flash bank 1 (directory and FAT): no program tested needs it.
- IDE (G1 ATA) support is off by default (`IDE=1`): its probe hangs Demul.
