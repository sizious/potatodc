# VMU Emulation Core & BIOS Architecture

This document details the low-level VMU emulation core, CPU architecture, memory layout, High-Level Emulation (HLE) BIOS routines, and supported ROM formats.

For frontend documentation, see [FRONTEND.md](FRONTEND.md); for save data details, see [SAVES_SETTINGS.md](SAVES_SETTINGS.md).

## Core Architecture

PotatoDC's core (`src/core/`) is a C89 port of [DreamPotato](https://github.com/RikkiGibson/DreamPotato) by Rikki Gibson. It features zero dynamic heap allocation: the complete machine state is encapsulated in `vmue_state` (~140 KB).

### Architectural Differences from DreamPotato

- **Integer Timing**: Emulation timing is calculated in 32,768 Hz quartz ticks using integer phase accumulators rather than 100 ns .NET timestamps, eliminating 64-bit integer arithmetic and floating-point math on the SH-4.
- **Audio Box Filter**: Audio synthesis employs a fixed-point box filter over Timer 1 output pulses combined with a DC blocking filter.
- **Timer Overflow Logic**: In 16-bit timer mode, T0H/T1H registers only trigger overflow logic when an actual increment occurs (avoiding re-triggering bugs when reload is 0).
- **Speaker Routing**: Timer 1 routes audio to the speaker strictly during 8-bit modes (preventing buzzing artifacts caused by 16-bit cascade pulses).
- **Scope**: Omits unused subsystems (serial communication, Maple bus slave emulation, flash bank 1 filesystem, and debugger stubs).

## Memory Map & Registers

The Sanyo LC86K87 microcontroller utilizes segmented address spaces:

| Address Range | Space | Description |
|---|---|---|
| `$0000-$FFFF` | ROM / Flash Bank 0 / Flash Bank 1 | 64 KB instruction space switched via `EXT` register and `JMPF` opcodes |
| `$0000-$00FF` | RAM Bank 0 | System work RAM (BIOS variables, calendar, timer counters) |
| `$0000-$00FF` | RAM Bank 1 | Application work RAM (user program variables) |
| `$0100-$017F` | SFR | Special Function Registers (CPU control, timers, I/O ports) |
| `$0180-$01FF` | XRAM Banks 0-2 | Extended RAM (Bank 2 bytes `$181`-`$184` control LCD status indicators) |
| `$000-$1FF` (own space) | WRAM | Maple work RAM (512 bytes, `VMUE_WRAM_SIZE`): not in the data memory map; reached only through `VTRBF`, at the 9-bit address in `VRMAD1`/`VRMAD2` (auto-incremented when `VSEL` bit 4 is set) |

## Core Public API

```c
#include "vmu.h"

static vmue_state vmu;

/* Initialize machine state (NULL uses internal HLE routines): */
vmue_init(&vmu, NULL);

/* Optional audio configuration (sample rate, volume): */
vmue_audio_config(&vmu, 22050, 8000);

/* Load ROM data into flash block 0 and initialize boot registers: */
vmue_load_game(&vmu, vms_data, vms_size);

/* Set the VMU clock (the frontend uses the Dreamcast's clock): */
vmue_set_date(&vmu, year, month, day, hour, minute, second);

/* Per-frame loop (60 Hz): */
vmue_set_buttons(&vmu, VMUE_BTN_A | ...);
vmue_run(&vmu, ticks);               /* 32768 / 60: alternate between 546 and 547 ticks */
vmue_get_lcd(&vmu, lcd_framebuffer); /* 48x32 bits (192 bytes, MSB leftmost) */
icons = vmue_get_icons(&vmu);        /* VMUE_ICON_FILE / GAME / CLOCK / FLASH */
samples = vmue_audio_read(&vmu, pcm_buffer, max_samples);
if (vmu.status == VMUE_EXITED) ...   /* Program called EXIT_EX or pressed MODE */

/* Helpers: */
vmue_dci_decode(...);                /* .DCI -> VMS bytes */
vmue_vmu_extract_game(...);          /* the game inside a .VMU image */
vmue_looks_like_game(vms, size);     /* a bare VMS: game or data file */
vmue_format_flash(&vmu, ...);        /* an empty, formatted VMU (Run BIOS) */
```

## High-Level Emulation (HLE) BIOS Routines

When running without an official BIOS dump, PotatoDC intercepts calls to the vector table (`$0100-$01F0`) and executes native C implementations (`src/core/vmu_hle.c`):

| Vector | Routine | HLE Implementation Behavior |
|---|---|---|
| `$0100` / `$0108` | `FM_WRT_EX` / `FM_WRTA_EX` | Writes 128 bytes from RAM `$80-$FF` to flash. Guarded by `FmBank == 0` and `FmAddrHi <= 2 * GameLastBlock + 1`; enforces 128-byte page boundary alignment; clears flash icon (`XBNK = 2`) |
| `$0110` | `FM_VRF_EX` | Verifies flash page against RAM `$80-$FF`; returns XOR diff in ACC (0 if identical) |
| `$0120` | `FM_PRD_EX` | Reads 128 bytes from flash into RAM `$80-$FF`; sets TRL = start + `$80`, ACC = 0, FPR = FmBank |
| `$0130` | `TIMER_EX` | Base timer interrupt: calendar calculation (month lengths, leap years), button release tracking, and tick counters (`IdleTicks`, `HalfSecTicks`, `FastTicks`); preserves caller PSW |
| `$0140` | `SLEEP_EX` | Powers down LCD, enables Port 3 interrupts, halts until SLEEP button event, restores LCD |
| `$01F0` | `EXIT_EX` | Halts execution (`vmu->status = VMUE_EXITED`), triggering frontend exit handling |

All routines were verified against Falco Girgis' annotated US v1.05 disassembly ([gyrovorbis/vmu-bios-disassembly](https://github.com/gyrovorbis/vmu-bios-disassembly)).

## Official BIOS Integration & Run BIOS Mode

### BIOS Auto-Detection

PotatoDC supports using official 64 KB Sanyo BIOS dumps. Dumps can be placed at the disc or SD card root as `VMU_BIOS.BIN`, or inside a `BIOS/` directory as `*.bin`. Dumps are validated by size (64 KB) and firmware entry vectors (`$0100`, `$01F0`).

The START menu displays detected dumps labeled with their internal version strings (e.g. `BIOS: Sega v1.005 (1999/10/26)`).

### Run BIOS Mode

Selecting **Run BIOS** (or pressing Y in the browser when an official BIOS is selected) boots the Sanyo BIOS from reset (`PC = 0` in ROM):

- Flash memory is formatted as an empty VMU (`vmue_format_flash()`: root block 255, FAT block 254, directory blocks 253..241, 200 user blocks).
- If a `.VMU` flash image is selected in the browser, that image is loaded into flash instead (`g_bios_image`).
- `bios_menu` is set so that `EXIT_EX` returns to the BIOS system menu rather than halting emulation.
- Games launched from the BIOS return cleanly to the BIOS menu upon termination.

## Supported File Formats

- **`.VMS`**: Raw VMU executable or data payload. Paired with `.VMI` descriptors when present for metadata (title, file type, copy protection).
- **`.DCI`**: Nexus memory card dump format. A 32-byte header containing directory information, followed by data blocks stored with 4-byte reversed endianness. Decoded via `vmue_dci_decode()`.
- **`.VMU`**: Complete 128 KB flash dump (256 blocks of 512 bytes). Traversed via `vmue_vmu_extract_game()` to locate game executables using the root block, directory records, and FAT chains.
