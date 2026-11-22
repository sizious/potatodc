# PotatoDC - VMU Emulator

*A DreamPotato rewrite for the Sega Dreamcast.*

PotatoDC plays Visual Memory Unit (VMU) games and demos directly on the Sega Dreamcast,
on your TV. Select a VMU program from a disc or an SD card and play it
with the controller; the display is also mirrored onto VMUs connected to your
controllers. You can copy a program to a real VMU to take it with you, and
your game progress is automatically saved.

It is based on [DreamPotato](https://github.com/RikkiGibson/DreamPotato), a
VMU emulator for the PC, rewritten to run natively on the Dreamcast.

## Features

- Plays VMU programs: `.VMS` files (with matching `.VMI` descriptors when present),
  `.DCI` files (Nexus memory card dumps), and `.VMU` files (full 128 KB VMU
  flash dumps containing an executable game)
- Works without Sega's official VMU BIOS; an authentic BIOS dump can also be added if you
  have one
- Sound emulation, and the VMU's status icons (file, game, clock, flash) displayed under the screen
- Mirrors the game display to every VMU connected to a controller (slots A1, B1, C1, D1);
  while no program runs, they show the PotatoDC icon (the theme's `VMUICON.bmp`), and they are blanked when you exit
- Copies programs to a real VMU, featuring a progress bar and a beep from the VMU when done
- Preserves your game progress on a real VMU, just like a normal save
- Text readable on a TV: the letters get a dark outline (2 px black by default), which stays
  visible through the blur of a composite, S-Video or RGB picture
- Themes: background, font (and its outline), button icons, colours, layout, and splash screen
  can all be customized (see [themes/README.md](themes/README.md)); themes can
  also be loaded directly from the disc or an SD card, as PNG or PVR images
- Can be built as a single-program autoboot disc, for example
  for a demo compilation or standalone release
- An in-game START menu: sound toggle, copy to VMU, credits, and exit

## Getting started

1. Build `build/potatodc.cdi` (see [Building](#building)), or use a pre-built disc image.
2. Place the VMU programs you want to play **on the disc** (in `cd_root/roms` before building,
   see [What goes on the disc](#what-goes-on-the-disc-cd_root)), or on
   an **SD card** if your Dreamcast has an SD card adapter.
3. Burn the image or launch it with your preferred loader (GDEMU, MODE, etc.).
4. After the splash screen, select a storage device (`/cd` for the disc, `/sd` for the
   SD card), open folders with A, and launch a program with A. A device that has a
   `ROMS` folder opens straight into it (B goes back up).
5. To play programs from another disc, open the lid and swap the disc: the list goes back
   to the devices ("Disc removed"), then into the new disc once the lid is closed. A program
   that is playing goes on meanwhile (it runs from memory).

## Controls

**File browser**

| Button | Action |
|---|---|
| D-pad / stick up, down | Navigate the list |
| D-pad / stick left, right | Page up / down |
| A | Open folder / launch program |
| B | Return to parent folder |
| START | Menu |

**Playing**

| Button | VMU button |
|---|---|
| D-pad or analogue stick | D-pad |
| A, B | A, B |
| X | SLEEP |
| Y | MODE |
| START | Menu (the program pauses) |

L and R are not used during gameplay.

**Menu (START)**

First what acts on the program (or the list), then the settings:

| Item | What it does |
|---|---|
| Resume | Goes back to the program (while playing; same as B) |
| Return | Goes back to the file list (in the file list; same as B) |
| Reset | Restarts the currently running program (progress is saved first) |
| Stop | Stops the program and returns to the file browser (unavailable on single-program discs) |
| Copy to VMU | Copies the currently running program, or the file selected in the browser, to a physical VMU |
| Sound | Toggles VMU sound on or off (A or Left/Right) |
| TV filter | Smoothing of the picture on a TV (composite, S-Video, RGB/SCART; not shown with a VGA box): Sharp (the default) gives crisper text, Medium blends lines a little, Soft (the Dreamcast usual) steadies thin lines most. Takes effect at once (A or Left/Right) |
| VMU | Destination VMU for saves and copies: Auto (the VMU that already has the save, otherwise the first one found) or a specific slot (A1, A2, B1 ... D2); press A or Left/Right to change |
| BIOS | Which VMU BIOS runs programs: Built-in/HLE (PotatoDC's own implementation, the default: the most compatible) or any detected official dump (shown by its version, e.g. "BIOS: Sega v1.005 (1999/10/26)"); press A or Left/Right to change (applies on next program launch or Reset; while Run BIOS is on screen, choosing Built-in/HLE asks first, then stops the Sega BIOS and returns to the file list). Not on single-program discs, which use their built-in BIOS |
| Run BIOS | Also Y in the file list. Starts the Sega BIOS on an empty VMU, like a real VMU with a new battery: set the date, then use its menus with MODE. With a `.VMU` image selected in the list (or playing), that image is the VMU's contents instead, so its files show in the BIOS and its game starts from Game mode. Games started from the BIOS return to it. Only when a Sega BIOS is selected, not on single-program discs; nothing is saved |
| About | PotatoDC's version and credits, and the theme's |
| Exit | Leaves PotatoDC and returns to the main program (the disc's menu), the Dreamcast menu, or dcload |

Reset, Stop, Exit, and Run BIOS while a program plays, ask first: START confirms, B
cancels (A does not, so it cannot be pressed by mistake). The same goes for a program
quitting just after MODE (Y): START goes back to the file list (standalone mode: leaves
PotatoDC), B goes back to the program as it was before MODE. In the menu, navigate with Up/Down (hold to repeat, faster and faster) and
press A; B or START closes it. Any
connected controller can be used, and the help bar at the bottom of the screen always
shows active buttons.

## Copying a program to a real VMU

Press START and choose **Copy to VMU**: this copies the currently running
program, or the file selected in the browser, to the VMU chosen with **VMU** in
the same menu (defaults to Auto: the first one found). PotatoDC validates the target card before writing
anything: that it is formatted,
that there is enough free space, and that it doesn't already hold another game (a VMU
holds only one game at a time). Press A to write or B to cancel. The screen
shows the progress bar and the written data is verified. With the sound on, the VMU that
received the copy then beeps, as with Dreamcast games: once when it is done, three
times when it failed (a memory card without a beeper: two rising notes or one low note
on the TV instead).

You can then start the game on the VMU itself, from its game mode. If you copy the
currently running program, your progress is copied with it.

## Game saves

Games that save (high scores, progress...) write into their own file. When you
play them in PotatoDC, those changes are kept on a real VMU as a compact file
named "PotatoDC save", with the game's title and a potato icon. You can view it,
copy it, or delete it in the Dreamcast's memory card manager like any normal save.

- The save is written shortly after the game saves, as well as when leaving the
  game.
- The next time you start the same program, its save is automatically loaded from any VMU.
- **VMU** in the START menu selects where saves go: Auto (the VMU that already
  has the save, else the first one found) or a specific slot (A1 ... D2), which is then
  the only one used. It is kept with the other settings (see below).
- The gameplay screen shows save status: "Save: loaded", "Save: saved", or
  "Save: no VMU" (in which case nothing is saved).

## Settings kept on a VMU

The START menu settings (**Sound**, **TV filter**, **VMU** and **BIOS**) are kept in a
small file on a VMU, "PotatoDC settings" (`POTATODC.SYS`, 2 blocks, with the potato icon):

- At start-up, PotatoDC reads it from the first VMU that has it (A1, A2, B1 ... D2).
- When you close the START menu after changing something, it is written to that same
  VMU (or, the first time, to the VMU chosen in the menu: Auto takes the first one with
  room). Nothing is written when nothing changed.
- Each time, a message says which VMU was used ("Settings loaded from VMU A1",
  "Settings saved to VMU A1"). When they are saved, that VMU also beeps once if the sound is on.
- The BIOS is remembered by its version, so it is found again whatever its file name or
  place; if it is not there any more, the built-in one is used. Single-program
  discs keep their own BIOS and leave this choice untouched.
- Without a VMU (or with a full one), PotatoDC works the same with the default settings,
  and says the settings could not be saved.

## Using an official VMU BIOS (optional)

PotatoDC does not require Sega's official BIOS: it includes a custom replacement that behaves
identically across all tested programs. If you have a 64 KB dump of an official VMU BIOS,
place it at the root of the disc or SD card as `VMU_BIOS.BIN`, or under any name
ending in `.bin` in a `BIOS` folder there, or embed it at build time with `make BIOS=dump.bin`
(single-program discs only use an embedded BIOS). Several dumps can be there (e.g. a US
and a Japanese one in `BIOS`): files that are not VMU BIOS dumps, and copies of one already
found, are skipped. The built-in BIOS stays the default, as it runs the most programs
well (a disc built with `make BIOS=` uses its embedded dump instead); **BIOS** in the START
menu switches to any dump found (shown as "Sega" and its version) and back.
No BIOS is included with PotatoDC.

## Using your own theme without rebuilding

Create a folder named `THEME` at the root of the disc or SD card, and
place any theme files you want to customize inside, as PNG (or PVR) images:
`MAIN.PNG` (640x480), `MENU.PNG` and `ABOUT.PNG` (optional distinct backgrounds for the file browser
and the About screen),
`FONT.PNG` (512x512), button icons (`BTN_A.PNG`, ..., 32x32),
`SPLASH.PNG`, and optionally `THEME.INI` (layout and colours) and
`ABOUT.TXT`. Each file replaces the corresponding asset built into PotatoDC; all other assets retain
their defaults. The SD card takes precedence over the disc. Single-program discs only use their
built-in theme. See [themes/README.md](themes/README.md) for full details.

## One PotatoDC for a whole compilation (Ginsu discs)

On a disc with a Ginsu menu (such as the DreamAgain Intro Collection), PotatoDC
can be copied once per VMU program, with each executable named after its program. When
the menu starts `\VMU\PNA.BIN`, PotatoDC looks in the same folder for
`PNA.VMS` (with `PNA.VMI`), then `PNA.DCI`, then `PNA.VMU`, and plays it
immediately. The program doesn't have to be embedded, so a single
`POTATODC.BIN` serves every VMU program on the disc. Build it once with the
menu disc's GinBoot (see [docs/TECHNICAL.md](docs/TECHNICAL.md)), so that
exiting the program returns cleanly to the menu.

## Leaving PotatoDC

Choose **Exit** in the START menu. PotatoDC returns to the Dreamcast dashboard,
or to dcload when launched from a PC. On the DreamAgain Intro Collection disc, it returns to the
collection's menu.

## Building

Building requires [KallistiOS](https://github.com/KallistiOS/KallistiOS) (KOS), along with its
ports (libpng, zlib). On Windows, DreamSDK provides a ready-to-use KallistiOS
environment. From the KallistiOS shell, at the repository root:

```
make cdi                              # build/potatodc.cdi (includes cd_root/ on the disc, if present)
make cdi CD_DIR=path/to/my/vmu/files  # includes another folder of VMU programs on the disc
make VMS=path/to/game.VMS cdi         # a single-program autoboot disc: boots directly into that game
make cdi VERSION=1.001                # another version number (default: VERSION in the Makefile)
make THEME=themes/mytheme cdi         # builds with another theme
make clean
```

### What goes on the disc: `cd_root/`

`make cdi` copies the `cd_root/` folder at the repository root, when there is one, to the
root of the disc (`/cd`). Create it yourself; it is not part of the repository (`.gitignore`),
since it is meant for your own files:

```
cd_root/
  roms/            VMU programs (.VMS with their .VMI, .DCI, .VMU images); /cd opens
                   straight into this folder
  bios/            official VMU BIOS dumps (*.bin), if you have any; the BIOS
                   option of the START menu offers each of them
  THEME/           a theme to try without rebuilding, optional (see "Using your own
                   theme without rebuilding" above)
```

Any other files and folders work too: everything is shown in the file browser under `/cd`.
`CD_DIR=folder` uses another folder instead, and `CD_DIR=` (empty) puts nothing on the disc.

More options (official BIOS embedding, test builds, the Intro Collection exit) and
full details on how PotatoDC works are in
[docs/TECHNICAL.md](docs/TECHNICAL.md).

## Status

PotatoDC runs in the Flycast and Demul emulators, and its BIOS replacement
gives identical results to Sega's official BIOS dumps (US, Japanese, and a 1999 prototype) on
127 VMU programs. Testing on real Dreamcast hardware is ongoing: please
report what works and what doesn't.

## Credits and license

- **DreamPotato** by Rikki Gibson: the VMU emulator PotatoDC is based on (MIT).
- **VMU BIOS disassembly** by gyrovorbis (Falco Girgis): used to check the BIOS
  replacement.
- **KallistiOS**: the Dreamcast development library PotatoDC is built on.
- The default theme uses the graphics of the DreamAgain Intro Collection menu.

PotatoDC is released under the MIT License; see [LICENSE](LICENSE).
