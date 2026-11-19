# PotatoDC - VMU Emulator

*A DreamPotato rewrite for the Sega Dreamcast.*

PotatoDC plays Visual Memory Unit (VMU) games and demos on the Dreamcast
itself, on your TV. Pick a VMU program from a disc or an SD card and play it
with the controller; the picture also appears on the VMUs plugged into your
controllers. You can copy a program to a real VMU to take it with you, and
your game progress is kept.

It is based on [DreamPotato](https://github.com/RikkiGibson/DreamPotato), a
VMU emulator for the PC, rewritten to run on the Dreamcast.

## Features

- Plays VMU programs: `.VMS` files (with their `.VMI` when there is one),
  `.DCI` files (Nexus memory card dumps) and `.VMU` files (a whole VMU's
  memory: the game in it is played)
- Works without Sega's VMU BIOS; an official BIOS dump can be added if you
  have one
- Sound, and the VMU's status icons (file, game, clock, flash) under the screen
- Shows the game on every VMU plugged into a controller (slots A1, B1, C1, D1)
- Copies a program to a real VMU, with a progress bar and a beep when done
- Keeps your game progress on a real VMU, like a normal save
- Themes: background, font, button pictures, colours, layout and splash screen
  can all be changed (see [themes/README.md](themes/README.md)); a theme can
  also be put on the disc or an SD card, as PNG or PVR images
- Can be built as a one-program disc that starts straight away, for example
  for a demo compilation
- A START menu: sound on/off, copy to a VMU, credits, exit

## Getting started

1. Build `build/potatodc.cdi` (see [Building](#building)), or use one you were
   given.
2. Put the VMU programs you want to play **on the disc** (see Building), or on
   an **SD card** if your Dreamcast has an SD card adapter.
3. Burn the image or load it with your usual loader (GDEMU, MODE, ...), then
   start it.
4. After the splash screen, choose a device (`/cd` for the disc, `/sd` for the
   SD card), open folders with A and start a program with A.

## Controls

**File browser**

| Button | Action |
|---|---|
| D-pad / stick up, down | Move in the list |
| D-pad / stick left, right | Page up / down |
| A | Open a folder / start a program |
| B | Back to the parent folder |
| START | Menu |

**Playing**

| Button | VMU button |
|---|---|
| D-pad or analogue stick | D-pad |
| A, B | A, B |
| X | SLEEP |
| Y | MODE |
| START | Menu (the program pauses) |

L and R are not used.

**Menu (START)**

| Item | What it does |
|---|---|
| Sound | Turns the VMU sound on or off (A or left/right) |
| VMU | Which VMU saves and copies go to: Auto (the one that has the save, else the first one found) or A1, A2, B1 ... D2; A or left/right changes it |
| BIOS | Which VMU BIOS runs the programs: Built-in/HLE (PotatoDC's own) or one of the `VMU_BIOS.BIN` files found ("Sega /cd", "Sega /cd/BIOS" ...); A or left/right changes it, used from the next program start or Reset |
| Copy to VMU | Copies the program you are playing, or the one selected in the list, to a real VMU |
| Reset | Restarts the program you are playing (its progress is saved first) |
| Stop | Stops the program and goes back to the list (not on one-program discs) |
| Credits | Who made PotatoDC (and the theme) |
| Exit | Leaves PotatoDC |

In the menu, choose with up/down and press A; B or START closes it. Any
controller can be used, and the help bar at the bottom of the screen always
shows the buttons that work.

## Copying a program to a real VMU

Press START and choose **Copy to VMU**: it copies the program you are
playing, or the one selected in the list, to the VMU chosen with **VMU** in
the same menu (Auto: the first one found). PotatoDC checks it before writing
anything: that it is formatted,
that there is room, and that it doesn't already hold another game (a VMU
holds only one game at a time). Press A to write or B to cancel. The screen
shows the progress, the file is checked after writing, and a short beep tells
you it's done (two rising notes) or that it failed (one low note).

Then start the game on the VMU itself, from its game mode. If you copy the
program you are playing, your progress is copied with it.

## Game saves

Games that save (high scores, progress...) write into their own file. When you
play them in PotatoDC, those changes are kept on a real VMU as a small file
named "PotatoDC save", with the game's name and a potato icon. You can see it,
copy it or delete it in the Dreamcast's memory card screen like any save.

- The save is written a moment after the game saves, and when you leave the
  game.
- Next time you start the same program, its save is loaded from any VMU.
- **VMU** in the START menu chooses where saves go: Auto (the VMU that already
  has the save, else the first one found) or one VMU, A1 ... D2, which is then
  the only one used. The choice resets when PotatoDC restarts.
- The play screen shows what happened: "Save: loaded", "Save: saved", or
  "Save: no VMU" (then nothing is kept).

## Using an official VMU BIOS (optional)

PotatoDC doesn't need Sega's BIOS: it has its own replacement, which behaves
the same for all the programs tested. If you have a dump of a VMU BIOS
(64 KB), name it `VMU_BIOS.BIN` and put it at the root of the disc or SD card,
or in a `BIOS` folder there, or build it in with `make BIOS=dump.bin`
(one-program discs only use a built-in one). Several can be there (e.g. a US
one at the root and a Japanese one in `BIOS`): the first one found is used,
and **BIOS** in the START menu switches between them and the built-in one.
No BIOS is included with PotatoDC.

## Using your own theme without rebuilding

Make a folder named `THEME` at the root of the disc or of the SD card, and
put the theme files you want to change in it, as PNG (or PVR) images:
`BKGND.PNG` (640x480), `MENU.PNG` and `CREDITS.PNG` (optional, the list's
and the credits' own backgrounds),
`FONT.PNG` (512x512), button pictures (`BTN_A.PNG`, ..., 32x32),
`SPLASH.PNG`, and optionally `THEME.INI` (layout and colours) and
`CREDITS.TXT`. Each file replaces the one built into PotatoDC; the others stay
as they are. The SD card wins over the disc. One-program discs only use their
built-in theme. See [themes/README.md](themes/README.md) for the details.

## One PotatoDC for a whole compilation (Ginsu discs)

On a disc with a Ginsu menu (like the DreamAgain Intro Collection), PotatoDC
can be copied once per VMU program, each copy named after its program. When
the menu starts `\VMU\PNA.BIN`, PotatoDC looks next to itself for
`PNA.VMS` (with `PNA.VMI`), then `PNA.DCI`, then `PNA.VMU`, and plays it
straight away. The program doesn't have to be built in, so a single
`POTATODC.BIN` serves every VMU program on the disc. Build it once with the
menu disc's GinBoot (see [docs/TECHNICAL.md](docs/TECHNICAL.md)), so that
leaving the program returns to the menu.

## Leaving PotatoDC

Choose **Exit** in the START menu. PotatoDC returns to the Dreamcast's menu,
or to dcload when started from a PC. On the DreamAgain Intro Collection disc it returns to the
collection's menu.

## Building

You need [KallistiOS](https://github.com/KallistiOS/KallistiOS) (KOS), with its
ports (libpng, zlib). On Windows, DreamSDK provides a ready-to-use KallistiOS
environment. From the KallistiOS shell, at the root of this folder:

```
make cdi                              # build/potatodc.cdi (with your samples/ folder on the disc, if you made one)
make cdi CD_DIR=path/to/my/vmu/files  # with another folder of VMU programs on the disc
make VMS=path/to/game.VMS cdi         # a one-program disc: that program starts at once
make THEME=themes/mytheme cdi         # another theme
make clean
```

More options (official BIOS, test builds, the Intro Collection exit) and
everything about how PotatoDC works are in
[docs/TECHNICAL.md](docs/TECHNICAL.md).

## Status

PotatoDC runs in the Flycast and Demul emulators, and its BIOS replacement
gives the same results as Sega's BIOS (US, Japanese and a 1999 prototype) on
127 VMU programs. It has not been tested much on a real Dreamcast yet: please
report what works and what doesn't.

## Credits and license

- **DreamPotato** by Rikki Gibson: the VMU emulator PotatoDC is based on (MIT).
- **VMU BIOS disassembly** by gyrovorbis (Falco Girgis): used to check the BIOS
  replacement.
- **KallistiOS**: the Dreamcast development library PotatoDC is built on.
- The default theme uses the graphics of the DreamAgain Intro Collection menu.

PotatoDC is released under the MIT License, see [LICENSE](LICENSE).
