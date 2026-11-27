# Building and Packaging PotatoDC

This guide covers building PotatoDC, configuring build options, setting up disc images, and producing standalone or compilation test discs. For general documentation, see [README.md](../README.md); for internal architecture notes, see the [documentation index](README.md).

## Build Prerequisites

Building requires [KallistiOS](https://github.com/KallistiOS/KallistiOS) (KOS) along with port libraries for `libpng` and `zlib` (used for PNG theme texture decoding at runtime). On Windows, [DreamSDK](https://dreamsdk.org/) provides a complete preconfigured environment.

## Make Targets

Execute build commands from a KallistiOS shell at the repository root:

```sh
make                                        # Builds normal browser binary: build/potatodc.elf
make cdi                                    # Builds disc image build/potatodc.cdi (bundles cd_root/ if present)
make cdi CD_DIR=path/to/vms                 # Builds disc image bundling a custom folder of VMS/DCI files
make VMS=cd_root/roms/PNA.VMS cdi           # Standalone mode: disc boots directly into the specified game
make PROGRAM=/roms/PNA.VMS cdi              # Standalone mode, the program read from the disc (not built in)
make VMS=... EXITPROGRAM=/cd/1ST_READ.BIN bin       # build/POTATODC.BIN, exit program read from the disc
make VMS=... EXITPROGRAM_EMBED=.../1ST_READ.BIN bin # build/POTATODC.BIN, exit program embedded
make test                                   # Compiles and runs host PC test tools (build/test/)
make clean                                  # Cleans build artifacts in build/
```

Always run `make clean` after changing `VMS`, `EXITPROGRAM_EMBED`, `BIOS`, or automated test preprocessor defines.

## Disc Root Directory: `cd_root/`

When running `make cdi`, the directory `cd_root/` at the repository root is copied to the root of the disc (`/cd`) via `CD_DIR ?= $(wildcard cd_root)`, passed to `mkdcdisc` with `-D`. This directory is excluded by `.gitignore` so you can populate it freely with your own files:

```
cd_root/
  roms/            VMU programs (.VMS with .VMI, .DCI, .VMU images); /cd opens
                   directly into this folder
  bios/            Official VMU BIOS dumps (*.bin), if available; each dump
                   appears in the START menu's BIOS selection
  theme/           Optional theme for testing without rebuilding (see themes/README.md)
```

- Any additional files and folders can be placed here; all contents appear in the file browser under `/cd`.
- Use `CD_DIR=folder` to bundle an alternate folder instead.
- Use `CD_DIR=` (empty) to build a disc without bundled content.

## Makefile Configuration Flags

| Flag | Default | Description |
|---|---|---|
| `THEME=dir` | `themes/default` | Selects theme to embed into romdisk (`THEME=` disables theme for plain UI) |
| `MAIN=file` | (theme default) | Overrides background image (`.png` or `.pvr`) |
| `FONT=file` | (theme default) | Overrides bitmap font atlas (`.png` or `.pvr`) |
| `BIOS=dump.bin` | (none) | Embeds a 64 KB official VMU BIOS dump into romdisk as `VMU_BIOS.BIN` |
| `VERSION=x.xxx` | `1.000` | Overrides version string displayed on splash, About screen, and disc `IP.BIN` |
| `IDE=1` | (disabled) | Enables G1 ATA / IDE hard drive probe (`/ide`); disabled by default to avoid Demul hangs |
| `EXTRA_CFLAGS=...` | (empty) | Appends additional compiler flags |

## Automated Testing Flags

These compile-time macros automate interface interactions for batch testing and CI:

| Macro | Description |
|---|---|
| `AUTOOPEN=1` | Normal mode: automatically navigates into `/cd` and launches the first game |
| `AUTOPLAY=1` | Simulates gamepad input (button A and D-pad) matching `test/vmubatch.c` |
| `AUTOMENU=1` | Opens START menu after 5 seconds, navigates to the VMU selector, and presses A |
| `AUTOCOPY=1` | Standalone mode: opens the copy screen after 3 seconds, then presses A |
| `AUTOCOPY=2` | Standalone mode: opens the copy screen only (no flash write) |
| `AUTOEXIT=<sec>` | Automatically terminates execution after the specified duration in seconds |
| `DEBUG=1` | No optimization (`-O0` instead of `-O2`), debug info (`-g`) and `gdb_init()` at start-up, right after the version line: PotatoDC stops and waits for GDB, over dcload-ip / dcload-serial, or the serial port at 57600 bauds without dcload |

Example debug session: `make clean`, then `make DEBUG=1`, start `build/potatodc.elf` with dcload's
`dc-tool` and its `-g` option (it opens a GDB port on the PC), then connect
`sh-elf-gdb build/potatodc.elf` to it with `target remote :2159`.

Example test build:
```sh
make cdi AUTOOPEN=1 AUTOEXIT=30
```

## Standalone Test Disc Creation: `tools/make_test_disc.sh`

The script `tools/make_test_disc.sh` creates `build/testdisc/potatodc-ginsu.cdi`, a minimal Ginsu disc image containing GinBoot and a `GINSU.INI` whose primary entry launches PotatoDC in standalone mode, with GinBoot embedded as the exit program:

```sh
# Builds test disc running PNA.VMS with automatic exit after 20 seconds:
MAKEOPTS="AUTOEXIT=20" tools/make_test_disc.sh cd_root/roms/PNA.VMS

# External mode (program adjacent to binary, discovered via Ginsu context):
EXTERNAL=1 tools/make_test_disc.sh cd_root/roms/PNA.VMS
# Argument mode (one POTATODC.BIN, the program on its Ginsu command line):
ARGUMENT=1 tools/make_test_disc.sh cd_root/roms/NOICE.VMS
```

Custom paths can be supplied via environment variables `MENU_DISC` and `GINBOOT_BIN`.
