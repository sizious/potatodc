# PotatoDC - VMU Emulator

*A DreamPotato rewrite for the Sega Dreamcast.*

PotatoDC plays Visual Memory Unit (VMU) games and demos directly on the Sega Dreamcast,
on your TV. Select a VMU program from a disc or an SD card and play it
with your controller; the display is also mirrored onto VMUs connected to your
controllers. You can copy a program to a physical VMU to take it with you, and
your in-game progress is saved automatically.

It is based on [DreamPotato](https://github.com/RikkiGibson/DreamPotato), a
VMU emulator for the PC, rewritten to run natively on the Dreamcast.

## Features

- Plays VMU programs: `.VMS` files (with matching `.VMI` descriptors when present),
  `.DCI` files (Nexus memory card dumps), and `.VMU` files (full 128 KB VMU
  flash dumps containing an executable game)
- Runs without Sega's official VMU BIOS; an authentic BIOS dump can also be used if you
  have one
- Sound emulation, with VMU status icons (file, game, clock, flash) displayed below the screen
- Mirrors the game display to every VMU connected to a controller (slots A1, B1, C1, D1);
  while no program is running, they display the PotatoDC icon (the theme's `VMUICON.bmp`), and are cleared upon exit
- Copies programs to a physical VMU, complete with a progress bar and a completion beep from the VMU
- Preserves your game progress on a physical VMU, just like a standard save
- Television-friendly readability: text features a dark outline (2 px black by default), keeping
  it crisp and legible across composite, S-Video, and RGB/SCART video outputs
- Themes: background, font (and its outline), button icons, colors, layout, and splash screen
  can all be customized (see [themes/README.md](themes/README.md)); themes can
  also be loaded directly from a disc or an SD card as PNG or PVR images
- Can be built as a single-program autoboot disc, ideal for standalone releases or demo compilations
- START menu (in the browser and in-game): copy to VMU, reset, sound, TV filter, destination VMU,
  BIOS selection, Run BIOS, credits, and exit; the settings are remembered on a VMU

## Getting Started

1. Build `build/potatodc.cdi` (see [Building](#building)), or use a pre-built disc image.
2. Place the VMU programs you want to play **on the disc** (in `cd_root/roms` before building;
   see [What goes on the disc](#what-goes-on-the-disc-cd_root)), or on
   an **SD card** if your Dreamcast has an SD card adapter.
3. Burn the image or launch it with your preferred loader (GDEMU, MODE, etc.).
4. After the splash screen, select a storage device (`/cd` for the disc, `/sd` for the
   SD card), open folders with A, and launch a program with A. A device containing a
   `ROMS` folder opens directly into it (press B to navigate up).
5. To play programs from another disc, open the lid and swap discs: the file list returns
   to the device selection screen ("Disc removed"), then opens the new disc once the lid is closed. If a program
   is currently running, it continues uninterrupted (as it runs entirely from memory).

## Controls

**File Browser**

| Button | Action |
|---|---|
| D-pad / stick up, down | Navigate the list |
| D-pad / stick left, right | Page up / down |
| A | Open folder / launch program |
| B | Return to parent folder |
| START | Open menu |

**Gameplay**

| Button | VMU Button |
|---|---|
| D-pad or analog stick | D-pad |
| A, B | A, B |
| X | SLEEP |
| Y | MODE |
| START | Menu (pauses the program) |

L and R triggers are not used during gameplay.

**Menu (START)**

Actions affecting the current program (or browser list) appear first, followed by system settings:

| Item | Description |
|---|---|
| Resume | Returns to the game (during gameplay; same as pressing B) |
| Return | Returns to the file browser (from the browser; same as pressing B) |
| Reset | Restarts the running program (game progress is saved first) |
| Stop | Stops the program and returns to the file browser (disabled on single-program discs) |
| Copy to VMU | Copies the running program, or the selected file in the browser, to a physical VMU |
| Sound | Toggles VMU sound on or off (press A or Left/Right) |
| TV filter | Picture smoothing on standard TVs (composite, S-Video, RGB/SCART; hidden when using VGA): Sharp (default) offers crisp text, Medium slightly blends lines, and Soft (standard Dreamcast filtering) best stabilizes thin lines. Takes effect immediately (press A or Left/Right) |
| VMU | Destination VMU for saves and copies: Auto (the VMU that already contains the save, or the first one found) or a specific slot (A1, A2, B1 ... D2); press A or Left/Right to change |
| BIOS | Selects the VMU BIOS used to run programs: Built-in/HLE (PotatoDC's native implementation, default: highest compatibility) or any detected official BIOS dump (identified by version, e.g. "BIOS: Sega v1.005 (1999/10/26)"); press A or Left/Right to change (applies on next program launch or Reset; selecting Built-in/HLE while Run BIOS is active confirms before exiting to the file list). Disabled on single-program discs, which always use their embedded BIOS |
| Run BIOS | Also accessible via Y in the file browser. Boots the Sega BIOS with an empty VMU, simulating a real VMU with a fresh battery: set the date, then navigate its menus with MODE. If a `.VMU` image is selected (or running), that image serves as the VMU storage instead, displaying its files in the BIOS and launching its game in Game mode. Games launched from the BIOS return to it upon exit. Available only when an official Sega BIOS is selected; disabled on single-program discs. Nothing is saved |
| About | Displays version information and credits for PotatoDC and the active theme |
| Exit | Exits PotatoDC and returns to the host menu (disc loader), Dreamcast dashboard, or dcload |

Selecting Reset, Stop, Exit, or Run BIOS during gameplay prompts for confirmation: press START to confirm, or B to
cancel (A does not confirm, preventing accidental presses). Similarly, if a program
exits immediately after pressing MODE (Y), confirmation is requested: press START to return to the file list (or exit PotatoDC in standalone mode), or B to resume the program from before MODE was pressed. In menus, navigate using Up/Down (hold to repeat at increasing speed) and
press A; press B or START to close. Any
connected controller can be used, and the on-screen help bar at the bottom always
displays active button bindings.

## Copying a Program to a Real VMU

Press START and select **Copy to VMU**: this copies the running
program, or the file highlighted in the browser, to the VMU selected under **VMU** in
the menu (defaults to Auto: the first available VMU). PotatoDC validates the destination card before writing:
it checks that the card is formatted,
has sufficient free blocks, and does not already contain another game (a VMU
can hold only one game at a time). Press A to confirm or B to cancel. The screen
displays a real-time progress bar, and all written data is verified afterwards. If sound is enabled, the destination VMU
beeps upon completion, matching official Dreamcast behavior: a single beep on success, or three
beeps on failure (for memory cards without a speaker, two rising tones or one low tone
play through the TV instead).

You can then launch the game directly on the VMU via its built-in Game mode. When copying a
currently running program, your saved progress is transferred along with it.

## Game Saves

Games supporting save data (such as high scores and progress) write directly to flash memory. When playing
in PotatoDC, these changes are stored on a physical VMU as a compact save file
named "PotatoDC save", displaying the game's title alongside a custom potato icon. You can view,
copy, or delete this file in the Dreamcast memory card manager just like any standard game save.

- Saves are committed shortly after in-game saving occurs, as well as when exiting the
  game.
- When launching the same program again, its save is automatically detected and loaded from any connected VMU.
- The **VMU** option in the START menu selects where saves are stored: Auto (the VMU that already
  holds the save, otherwise the first one detected) or a specific slot (A1 ... D2), which locks
  all operations to that card. This preference is remembered across sessions (see below).
- The in-game display shows the save status, with the VMU used: "Save: loaded, VMU A1",
  "Saving...", "Save: saved, VMU A1", or "Save: no VMU" (when no memory card is present).

## Persistent Settings on VMU

START menu options (**Sound**, **TV filter**, **VMU**, and **BIOS**) are saved to a
compact file on your VMU: "PotatoDC settings" (`POTATODC.SYS`, 2 blocks, featuring the potato icon):

- On startup, PotatoDC loads configuration from the first VMU containing this file (checking A1, A2, B1 ... D2).
- Closing the START menu after modifying settings saves them back to that
  VMU (or, on first save, to the VMU configured in the menu: Auto chooses the first card with
  sufficient space). No write occurs if settings were not changed.
- An on-screen notification confirms the card used ("Settings loaded from VMU A1",
  "Settings saved to VMU A1"). When saving, that VMU also emits a single beep if sound is enabled.
- The selected BIOS is tracked by its version string, ensuring it is recognized regardless of filename or
  directory path; if the BIOS file is no longer accessible, PotatoDC falls back to the built-in BIOS. Single-program
  discs retain their embedded BIOS and leave this preference unchanged.
- If no VMU is available (or if all cards are full), PotatoDC functions normally using default settings,
  notifying you that settings could not be saved.

## Using an Official VMU BIOS (Optional)

PotatoDC does not require an official Sega VMU BIOS: it includes a custom high-level emulation (HLE) BIOS that behaves
identically across all tested programs. If you have a 64 KB dump of an official VMU BIOS,
place it at the root of the disc or SD card as `VMU_BIOS.BIN`, or under any name
ending in `.bin` inside a `BIOS` folder, or embed it at build time using `make BIOS=dump.bin`
(single-program discs exclusively use an embedded BIOS). Multiple dumps can be stored simultaneously (for example, US
and Japanese dumps in `BIOS/`): non-BIOS files and duplicate dumps
are automatically skipped. The built-in HLE BIOS remains the default due to its broad compatibility
(discs built with `make BIOS=` default to their embedded dump); the **BIOS** option in the START
menu lets you cycle through any detected dumps (displayed as "Sega" followed by version) and back.
No BIOS files are distributed with PotatoDC.

## Custom Themes Without Rebuilding

Create a folder named `THEME` at the root of your disc or SD card, and
place any custom theme files inside as PNG (or PVR) images:
`MAIN.PNG` (640x480), `MENU.PNG` and `ABOUT.PNG` (optional distinct backgrounds for the file browser
and About screens),
`FONT.PNG` (512x512), button icons (`BTN_A.PNG`, etc., 32x32),
`SPLASH.PNG`, and optionally `THEME.INI` (layout and colors) and
`ABOUT.TXT`. Each provided file overrides the corresponding built-in asset in PotatoDC, while missing files
retain their defaults. Files on an SD card take precedence over the optical disc. Single-program discs exclusively use
their built-in theme. See [themes/README.md](themes/README.md) for full details.

## Single Executable for Multi-Game Compilations (Ginsu Discs)

On discs featuring a Ginsu menu launcher (such as the DreamAgain Intro Collection), a single
`POTATODC.BIN` build can serve every VMU title on the disc, without embedding them. Either name
the program on its command line in `GINSU.INI` (quoted, as INI values stop at a space):

```ini
[NOICE]
Ginsu.Path    = \VMU
Ginsu.Command = "\VMU\POTATODC.BIN NOICE.VMS"
Manifest.Name = "Noice"
```

or copy `POTATODC.BIN` once per program, named after it: when the menu launches
`\VMU\PNA.BIN`, PotatoDC looks in the same directory for `PNA.VMS` (with `PNA.VMI`), then
`PNA.DCI`, and finally `PNA.VMU`. Either way the game starts immediately. Build it once using
the compilation's GinBoot (see [docs/FRONTEND.md](docs/FRONTEND.md)) so that exiting a game
returns cleanly to the master menu.

Without Ginsu, `make PROGRAM=/VMU/NOICE.VMS cdi` makes a disc that starts that program from
the disc itself, without embedding it (a Dreamcast program cannot know its own file name, so it
is given at build time).

## Exiting PotatoDC

Select **Exit** from the START menu. PotatoDC returns to the Dreamcast dashboard,
or to dcload when running over a development connection. On compilation discs like the DreamAgain Intro Collection, it returns to the
primary menu.

## Building

Building requires [KallistiOS](https://github.com/KallistiOS/KallistiOS) (KOS) alongside its
ports (libpng, zlib). On Windows, DreamSDK provides a preconfigured KallistiOS
environment. Run the following from a KallistiOS shell at the repository root:

```
make cdi                              # build/potatodc.cdi (includes cd_root/ on the disc, if present)
make cdi CD_DIR=path/to/my/vmu/files  # includes another folder of VMU programs on the disc
make VMS=path/to/game.VMS cdi         # a single-program autoboot disc: boots directly into that game
make cdi VERSION=1.001                # custom version string (default: VERSION in Makefile)
make THEME=themes/mytheme cdi         # builds with a custom theme
make clean
```

### What Goes on the Disc: `cd_root/`

Running `make cdi` copies the contents of `cd_root/` from the repository root (if present) to the
root of the disc image (`/cd`). You can create this folder manually; it is excluded from git (`.gitignore`),
as it is intended for your personal files:

```
cd_root/
  roms/            VMU programs (.VMS with .VMI, .DCI, .VMU images); /cd opens
                   directly into this folder
  bios/            Official VMU BIOS dumps (*.bin), if available; each dump
                   appears in the START menu's BIOS selection
  THEME/           Optional theme for testing without rebuilding (see "Custom Themes
                   Without Rebuilding" above)
```

Additional files and directories can be added as desired: all contents will be visible in the file browser under `/cd`.
Use `CD_DIR=folder` to specify an alternate directory, or `CD_DIR=` (empty) to build a disc without bundled files.

For advanced build configurations (embedding official BIOS dumps, automated test builds, Ginsu menu hand-off) and
in-depth technical documentation, refer to
[docs/README.md](docs/README.md).

## Status

PotatoDC runs reliably in the Flycast and Demul emulators, and its HLE BIOS replacement
produces identical execution results to official Sega BIOS dumps (US, Japanese, and a 1999 prototype) across
127 tested VMU programs. Testing on original Dreamcast hardware is ongoing: feedback and
compatibility reports are welcome.

## Credits and License

- **DreamPotato** by Rikki Gibson: original PC VMU emulator upon which PotatoDC is based (MIT).
- **VMU BIOS disassembly** by Falco Girgis (gyrovorbis): reference resource used to verify the HLE BIOS
  implementation.
- **KallistiOS**: the Dreamcast development library and SDK powering PotatoDC.
- The default theme adapts visual assets from the DreamAgain Intro Collection menu.

PotatoDC is distributed under the MIT License; see [LICENSE](LICENSE).
