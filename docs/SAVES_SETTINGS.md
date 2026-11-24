# Save Data Management & Persistent Settings

This document covers how PotatoDC persists in-game saves and emulator configuration to physical VMU memory cards.

For general architecture, see the [documentation index](README.md); for frontend features, see [FRONTEND.md](FRONTEND.md).

## In-Game Save Persistence (`src/dc/save.c`)

When running on real hardware or emulators, VMU games save progress directly by modifying their own flash memory blocks (via `FM_WRT_EX` / `FM_WRTA_EX` service calls or direct `STF` instructions under official BIOS execution).

PotatoDC captures these modifications and serializes them into standard Dreamcast VMU save files.

### Save Detection & Diff Engine

1. **Flash Write Tracking**: The core maintains a counter of bytes written to flash (`vmue_state.flash_writes`).
2. **Buffer Tracking**: At load time, PotatoDC caches the unmodified game binary in RAM (`g_orig`).
3. **Delayed Commit**: When `flash_writes` advances, PotatoDC initiates a 2-second debounce timer (`SAVE_DELAY_MS`). Once writes settle for 2 seconds (or when the program terminates / PotatoDC exits), the save engine scans modified 128-byte pages across the ROM space rounded up to block boundaries.
4. **Duplicate Rejection**: If the newly calculated save payload CRC matches the CRC already present on the card (`g_saved_crc`), the write is skipped.
5. **Block Limits**: Saves exceeding 40 VMU blocks are rejected (`SAVE_MAX_BLOCKS`) to preserve user memory.

### Save File Format

Saves are packaged using KallistiOS' `vmu_pkg_build()`:

| Field | Value |
|---|---|
| **Filename** | `PDC` + 8-digit uppercase hex CRC-32 of the original ROM file (e.g. `PDC1A2B3C4D`) |
| **Short Description** | `"PotatoDC save"` |
| **Long Description** | Game title extracted from the VMS / VMI header |
| **Application ID** | `"POTATODC"` |
| **Icon** | 32x32 4-bit ARGB4444 icon depicting a potato |

### Save Payload Structure (`PDCS`, `SAVE_*` in `src/dc/save.c`)

```
+-------------------------------------------------------------+
| Header: 'PDCS' (4 bytes)                                    |
| Version: 0x0001 (u16)                                       |
| Changed Page Count: N (u16)                                 |
| Original File CRC-32: (u32)                                 |
| Original File Size: (u32)                                   |
+-------------------------------------------------------------+
| Changed Page #1: Page Index (u16) + 128 bytes of page data  |
| Changed Page #2: Page Index (u16) + 128 bytes of page data  |
| ...                                                         |
| Changed Page #N: Page Index (u16) + 128 bytes of page data  |
+-------------------------------------------------------------+
```

### Save Restoration on Boot

When launching a game in `start_program()`, PotatoDC computes the original ROM CRC-32 and searches connected memory cards (A1..D2). The first card containing a matching `PDCxxxxxxxx` file with valid `'PDCS'` payload applies its modified pages to flash memory before the CPU begins execution.

### HUD Save Status

The gameplay screen provides real-time save notifications (`save_status()`):
- `"Save: loaded, VMU A1"`: Existing save was discovered and applied at boot.
- `"Save: VMU A1"`: A VMU is there, with no save for this program yet.
- `"Saving..."`: Save data is actively being written to the VMU.
- `"Save: saved, VMU A1"`: Save data successfully written to the VMU.
- `"Save: no VMU"` (or `"Save: no VMU A1"` when a slot is chosen in the menu): no memory card is available; in-game saves cannot be persisted.
- `"Save: VMU A1 full?"`, `"Save: failed"`, `"Save: too big (n blocks)"`: the save could not be written.

## Global Settings Persistence (`POTATODC.SYS`)

User configuration from the START menu is saved in a 2-block VMU system file named `POTATODC.SYS`:

- **Filename**: `POTATODC.SYS`
- **Short Description**: `"PotatoDC"`
- **Long Description**: `"PotatoDC settings"`
- **Application ID**: `"POTATODC"`
- **Icon**: Same 32x32 potato icon

### Settings Payload (`PDCC`, 49 bytes, `SET_*` in `src/dc/main.c`)

```
Offset  Size  Description
0x00    4     Magic bytes: 'PDCC'
0x04    1     Format version (1)
0x05    1     Sound enabled (0 = muted, 1 = active)
0x06    1     TV filter setting (0 = Sharp, 1 = Medium, 2 = Soft)
0x07    1     Target VMU slot (0 = Auto, 1..8 = A1..D2)
0x08    1     BIOS selection mode:
                0 = Auto / default (g_bios_auto)
                1 = Built-in / HLE routines
                2 = Official BIOS dump (matching version string below)
0x09    40    Target BIOS version string (null-padded)
```

### Settings Lifecycle

- **Load**: `settings_load()` scans cards A1..D2 at startup (after splash screen). In standalone mode, all settings except BIOS selection are restored, preserving the stored BIOS preference string.
- **Save**: `settings_store()` writes changes when exiting the START menu or during `leave()`. Writes occur only if settings have changed (`g_set_saved`). Targets the card from which settings were loaded, or the menu-configured slot (Auto selects the first card with sufficient space).
- **Feedback**: A 3-second on-screen notice confirms actions (`"Settings loaded from VMU A1"`, `"Settings saved to VMU A1"`). Saving emits a confirmation beep from the target VMU if sound is enabled.

## Physical VMU Copy Utility

Selecting **Copy to VMU** from the START menu copies a game directly to a connected memory card:

- If triggered during gameplay, the active flash memory contents (including current save state) are copied.
- If triggered from the file browser, the selected ROM file is copied.
- **Pre-flight Checks**: Confirms that the target VMU is formatted, contains sufficient free blocks, and does not already hold another game (VMUs support one game at a time).
- **Progress Tracking**: KOS' `vmu_block_write()` and `vmu_block_read()` are wrapped at link time (`-Wl,--wrap`), updating the progress bar on every 512-byte block transfer.
- **Audio Feedback**: The target VMU emits a completion beep (1 beep = verified success, 3 beeps = failure). Cards lacking speaker hardware trigger TV tones instead.
