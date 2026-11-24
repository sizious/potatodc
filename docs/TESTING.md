# Testing, Validation, and Compatibility

This document describes the test harness, automated test tools, and compatibility validation results for PotatoDC.

For build instructions, see [BUILDING.md](BUILDING.md); for the emulation engine, see [EMULATION.md](EMULATION.md).

## Host PC Test Suite (`test/`)

Running `make test` builds native desktop binaries into `build/test/` using host GCC and executes the BIOS verification suite:

```sh
make test
```

### 1. `hletest` (HLE Unit Tests)

Validates the internal C High-Level Emulation routines (`src/core/vmu_hle.c`) against official hardware specifications from Falco Girgis' VMU BIOS disassembly:

- Verifies `FmWrtExGuard` page boundary alignment and single-block game write rejection.
- Validates `FlashVerifyPage` (`FM_VRF_EX`) XOR discrepancy calculations.
- Checks `FlashReadPage` (`FM_PRD_EX`) destination pointer handling and wrapping.
- Verifies base timer interrupt calendar logic, leap years, and tick counters.
- **Result**: All 27 unit test checks pass.

### 2. `vmurun` (Headless Frame Runner)

Executes a single VMU game headless for a specified number of seconds and outputs frame contact sheets and audio captures:

```sh
# Run PNA.VMS for 60 seconds of emulated time, capturing a contact sheet frame every 30 frames:
build/test/vmurun.exe cd_root/roms/PNA.VMS 60 out/pna 30

# Boot official BIOS on an empty virtual VMU:
VMU_BIOS=dump.bin build/test/vmurun.exe BIOS 20 out/bios 60

# Boot official BIOS using a complete 128 KB VMU flash image:
VMU_BIOS=dump.bin BIOS_BOOT=1 build/test/vmurun.exe game.vmu 30 out/game 60
```

Generated outputs:
- `<out_prefix>.png`: PNG contact sheet of LCD frames.
- `<out_prefix>.wav`: 22,050 Hz 16-bit PCM audio capture.
- `<out_prefix>.lcd`: Raw 192-byte frame dumps for playback verification.

### 3. `vmubatch` (Batch Test Runner)

Executes a scripted input test across a directory of ROMs and outputs single-line status summaries:

```sh
build/test/vmubatch.exe -s 40 cd_root/roms/*.vms
build/test/vmubatch.exe -b dump.bin -s 40 cd_root/roms/*.vms
```

Outputs tab-delimited metrics: execution status (`RUN`, `EXIT`, `BADCALL`), layout (`game` or `data?`, as `vmue_looks_like_game()` decides), freeze detection, distinct frame counts, blank frame percentage, audio activity percentage, and total flash writes.

### 4. `vmutrace` (Execution Tracer & Profiler)

When compiled with `-DVMUE_TRACE`, logs instruction execution, SFR access, stack depth, and linear disassemblies:

```sh
build/test/vmutrace.exe cd_root/roms/PNA.VMS 60 list
build/test/vmutrace.exe cd_root/roms/PNA.VMS 60 list 0480 0600
```

## Compatibility Results

### BIOS Parity Verification

Across 127 tested `.VMS` games and demos, PotatoDC's internal HLE BIOS routines produce identical execution traces to official Sega BIOS dumps:
- Sega US BIOS v1.05 (MD5 `322054c6...`)
- Sega Japanese BIOS
- Sega 1999 Prototype BIOS (v1.005)

### Tested Demos & Applications

- **Very Much Useless / Noice (2008)**: Complete demo execution verified (checkerboard patterns, 3D object rendering, credits scroller, rotozoomer, and tunnel effects). Runs silently (never initializes Timer 1). Correctly handles dynamic clock switching between quartz (32 kHz) and RC oscillator modes.
- **PNA / Paranoia**: All 16 scenes run without issue. Utilizes Timer 1 as a 16-bit frame counter (properly silenced, as only 8-bit Timer 1 modes route audio to the piezo speaker).
- **TrickStyleJr**: In-game save creation and subsequent load verified.

### Platform Validation Status

- **Flycast Emulator**: Full compatibility across normal browser mode, standalone autoboot mode, GinBoot hand-off loops, VMU saving, VMU copying, and BIOS selection.
- **Demul Emulator**: Verified frame counter and VMU window rendering (framebuffer capture unsupported in Demul).
- **Physical Dreamcast Console** (tested 2026-11-22):
  - TV display rendering with procedural font outline.
  - Optical disc drive lid detection and dynamic disc swapping in file browser.
  - SD card reader filesystem navigation and external theme loading.

### Pending Hardware Validation

- Long-duration audio output fidelity on physical hardware.
- Real-time LCD mirroring and blanking on physical VMUs across all four ports (A1-D1).
- Physical VMU flash writing, verification beeps, and subsequent standalone execution on the VMU itself.
- Standalone Ginsu exit hand-off back to the Manifest master menu.
- Dreamcast dashboard memory card manager verification of save file icons.
