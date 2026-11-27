# PotatoDC - Technical Documentation Index

Internal architecture, technical specifications, and development documentation for PotatoDC. For user guides and getting started, see [README.md](../README.md).

## Documentation Modules

The technical documentation is organized into focused topical guides:

- **[BUILDING.md](BUILDING.md)**: Build environment setup (KallistiOS / DreamSDK), Makefile targets (`cdi`, `bin`, `test`), `cd_root/` disc packaging, build configuration flags, automated testing macros, and test disc generation.
- **[FRONTEND.md](FRONTEND.md)**: Dreamcast frontend architecture, operating modes (Browser vs. Standalone autoboot), storage device drivers (`/cd`, `/sd`, `/pc`, `/ide`), CD lid polling, PowerVR TV scaler filtering, controller input, and exit hand-off mechanisms (exit program/GinBoot, dcload, BIOS).
- **[EMULATION.md](EMULATION.md)**: VMU emulation core architecture, Sanyo LC86K87 CPU details, memory mapping, core public C API, High-Level Emulation (HLE) BIOS routines, official BIOS auto-detection, "Run BIOS" mode, and file formats (`.VMS`, `.DCI`, `.VMU`).
- **[SAVES_SETTINGS.md](SAVES_SETTINGS.md)**: Save data diff engine, flash write tracking, VMU save file structure (`PDCS`), persistent settings (`POTATODC.SYS`), and the physical VMU copy routine.
- **[TESTING.md](TESTING.md)**: Host PC testing tools (`hletest`, `vmurun`, `vmubatch`, `vmutrace`), compatibility results across 127 tested games, and physical console validation status.
- **[themes/README.md](../themes/README.md)**: Visual theme engine, PVR texture formats, font atlas layout, procedural text outline generation, and `THEME.INI` configuration parameters.

---

## Repository Structure

| Path | Description |
|---|---|
| `src/core/` | Emulator core: written in C89 with zero external dependencies (`vmu.h` provides public API) |
| `src/dc/` | Dreamcast frontend (KallistiOS): operating modes, file browser, theme loader, save management, VMU copier, and exit handlers |
| `test/` | Host PC test suite and validation tools for the emulation core (`make test`) |
| `tools/` | Build automation and asset conversion scripts (Python, shell) |
| `themes/` | Visual themes; `default/` is built in by default (see [themes/README.md](../themes/README.md)) |
| `cd_root/` | Excluded from repository (.gitignore): files packaged at disc root (`/cd`) by `make cdi` |
| `Makefile` | Project makefile; outputs all build artifacts to `build/` |

### Source Files

| Source File | Description | Documentation |
|---|---|---|
| `src/core/vmu.h` | Public API and machine state structure (`vmue_state`, ~140 KB, zero dynamic allocation) | [EMULATION.md](EMULATION.md) |
| `src/core/vmu.c` | Sanyo LC86K87 CPU core, memory mapping, SFRs, timers, interrupt dispatch, LCD controller, audio box filter | [EMULATION.md](EMULATION.md) |
| `src/core/vmu_hle.c` | High-Level Emulation (HLE) C routines replacing BIOS service calls ($100, $110, $120, $130, $140, $1F0) | [EMULATION.md](EMULATION.md) |
| `src/core/vmu_dci.c` | Nexus DCI card dump decoder: directory entry parsing and 4-byte endian correction | [EMULATION.md](EMULATION.md) |
| `src/core/vmu_image.c` | `.VMU` flash image extractor (128 KB): root block, directory records, and FAT traversal; game or data detection for bare VMS files | [EMULATION.md](EMULATION.md) |
| `src/dc/main.c` | Frontend lifecycle, operating modes, browser list, CD lid polling, menus, settings, splash animation, LCD mirroring | [FRONTEND.md](FRONTEND.md) |
| `src/dc/theme.c` | Theme engine: `THEME.INI` parsing, PVR texture loading, font atlas rendering, icon management | [themes/README.md](../themes/README.md) |
| `src/dc/save.c` | Save game management, flash write debouncing, diff page saving, and settings persistence | [SAVES_SETTINGS.md](SAVES_SETTINGS.md) |
| `src/dc/platform.c` | Storage device mounting, Ginsu launch context, and exit hand-off mechanisms (exit program/GinBoot, dcload, BIOS) | [FRONTEND.md](FRONTEND.md) |
| `src/bincheck/` | libbincheck (KallistiOS `utils/bincheck`, BSD 2-Clause): tells whether the exit program is scrambled, and unscrambles it | [FRONTEND.md](FRONTEND.md) |
| `src/dc/exitgo.s` | Relocated RAM trampoline for jumping into the exit program (GinBoot) at `0x8C010000` | [FRONTEND.md](FRONTEND.md) |
| `src/dc/version.c` | Version and timestamp formatting displayed on splash and About screens | [BUILDING.md](BUILDING.md) |
| `test/vmurun.c` | Headless execution runner: produces PNG frame contact sheets, WAV audio captures, and raw LCD logs | [TESTING.md](TESTING.md) |
| `test/vmubatch.c` | Automated batch test runner: executes test suites headless with single-line status summaries | [TESTING.md](TESTING.md) |
| `test/vmutrace.c` | Diagnostic profiler: logs instruction, SFR, stack, and BIOS execution traces | [TESTING.md](TESTING.md) |
| `test/hletest.c` | Unit test suite validating BIOS HLE routines against official disassembly behavior | [TESTING.md](TESTING.md) |
| `test/testcfg.h` | What the PC test tools share: frame rate, sound settings, the fixed test date, quartz ticks per frame | [TESTING.md](TESTING.md) |
| `tools/png2pvr.py` | Bidirectional converter between PNG and Sega PVR texture formats | [themes/README.md](../themes/README.md) |
| `tools/stage_theme.sh` | Prepares and converts theme assets for embedding into the romdisk | [themes/README.md](../themes/README.md) |
| `tools/vms2dci.py` | Bidirectional converter between VMS (+VMI) and DCI formats (`-d`) | [EMULATION.md](EMULATION.md) |
| `tools/make_font.py` | Generates the font atlas (`FONT.png`) from Topaz a500 TTF | [themes/README.md](../themes/README.md) |
| `tools/bmp2vmu.py` | Converts `VMUICON.bmp` to the 192-byte `VMUICON.BIN` shown on physical VMUs | [themes/README.md](../themes/README.md) |
| `tools/make_trigger_icons.py` | Generates the `BTN_L` / `BTN_R` icons from a font atlas | [themes/README.md](../themes/README.md) |
| `tools/make_template.py` | Draws the layout template (`themes/TEMPLATE.png`) | [themes/README.md](../themes/README.md) |
| `tools/exitprog_inv.py` | Inverts the embedded exit program's bits to prevent false signature matches during build packaging | [FRONTEND.md](FRONTEND.md) |
| `tools/make_test_disc.sh` | Builds a standalone Ginsu test disc image | [BUILDING.md](BUILDING.md) |
