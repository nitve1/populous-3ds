<p align="center"><b>English</b> · <a href="README.pl.md">Polski</a></p>

<h1 align="center">Populous: The Beginning on the Nintendo 3DS</h1>

<p align="center">
  <a href="#how-to-get-it-running">How to get it running</a> ·
  <a href="#what-to-expect">What to expect</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#problems">Problems</a> ·
  <a href="#how-it-works">How it works</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/version-0.2.9-4c7a5e" alt="version: 0.2.9">
  <img src="https://img.shields.io/badge/runs%20on-Old%20%2B%20New%203DS-4a7f96" alt="runs on: Old + New 3DS">
  <img src="https://img.shields.io/badge/code-MIT-6b7280" alt="code: MIT">
</p>

<p align="center">
  <img src="docs/img/header-en.webp" width="100%" alt="Populous: The Beginning on a Nintendo 3DS">
</p>

Populous: The Beginning from 1998, running on the original 3DS and the New 3DS. The campaign is playable, with the map and spells on the touch screen. It runs directly on the console, with no emulator in between.

<p align="center">
  <img src="docs/img/siege.gif" width="32%" alt="A village under attack">
  <img src="docs/img/lightning.gif" width="32%" alt="The shaman casts lightning">
  <img src="docs/img/turn.gif" width="32%" alt="Turning the world">
</p>

You need to own the game on PC. The [GOG](https://www.gog.com/en/game/populous_the_beginning) and [Steam](https://store.steampowered.com/app/2616430/Populous_The_Beginning/) versions both work. I can't provide a ready-made 3DS file, since that would mean distributing the game itself, so there's a small Windows program that makes one from your copy.

## How to get it running

You need a 3DS with custom firmware. If yours doesn't have it yet, start with [3ds.hacks.guide](https://3ds.hacks.guide/). It also installs FBI, which you'll use in step 5.

On the PC, the program needs [devkitPro](https://devkitpro.org), a free set of tools for making 3DS programs. It turns your copy of the game into a 3DS version right on your computer. If you don't have devkitPro, the program starts its installer for you.

1. Install Populous from GOG or Steam.
2. Turn the console off and put its SD card into your PC. You need about 600 MB free on it.
3. Download **[Populous3DS.exe](https://github.com/nitve1/populous-3ds/releases/latest/download/Populous3DS.exe)** and open it. Windows may warn you about an unknown publisher, since the file isn't signed. Click *More info*, then *Run anyway*.
4. Click **Create** and wait until it says it's done.
5. Put the card back into the console and open FBI. Go to SD, then `cias`, pick `populous.cia` and choose *Install CIA*.

<p align="center">
  <img src="docs/img/tool.png" width="420" alt="The window of Populous3DS.exe">
</p>

The game is now on your HOME menu, wrapped as a present.

When the devkitPro installer opens, click *Next* until it finishes and don't change anything. It's a big download, but you only need it once. After that, making the game takes a few minutes.

No card reader at hand? Skip step 2. The program always leaves a folder called `Populous 3DS` on your desktop. Copy the two folders inside it, `3ds` and `cias`, to the main folder of the card whenever you can.

### If there's no sound

The 3DS needs one extra file before homebrew can play sound. You only have to do this once:

1. On the HOME menu, hold L and press Down and SELECT together.
2. Open *Miscellaneous options*.
3. Choose *Dump DSP firmware*.

## What to expect

Missions run at 24 frames per second, the same as on PC. Since 0.2.9 that includes big battles on the original 3DS: in my test battle it averages 24.0 fps, and 23.7 in the slowest five seconds. The same battle used to run at 12.6. The [changelog](CHANGELOG.md) has the rest of the numbers and what hasn't been tested yet.

It runs on the New 3DS too, but the last version played there was 0.2.7.

The campaign, tutorial, saves, cutscenes, music and sound effects are all there. Multiplayer and the Undiscovered Worlds expansion are not.

The game saves to slot 8 every 3 minutes. You can turn that off under SETTINGS on the bottom screen, which also has the battery options.

Loading after a finished level is still slow on the original 3DS and can take more than half a minute.

3D follows the slider, but it has only been checked in an emulator so far. If the game slows down, turn the slider off. I haven't tried a 2DS.

<p align="center">
  <img src="docs/img/mission.png" width="32%" alt="A mission">
  <img src="docs/img/encyclopaedia.png" width="32%" alt="The encyclopaedia">
  <img src="docs/img/controls.png" width="32%" alt="The controls page in the game">
</p>

## Controls

| Button | Action |
|---|---|
| Circle Pad | move the cursor |
| A | select, move, attack |
| B | deselect, or open the encyclopaedia when you point at a person or building |
| X | jump to the shaman |
| Y | next page on the bottom screen |
| L / R | turn the world |
| D-pad | scroll the map |
| START | menu |
| SELECT | view the whole world |
| SELECT + Up / Down | zoom |
| SELECT + Y | show or hide the frame rate |

Tap the map to go there. To cast a spell or place a building, tap it, aim with the Circle Pad and press A. On the followers page, a tap selects one follower and holding selects all of that kind.

The same list is in the game's main menu, under CONTROLS.

## Problems

**The program can't find my game.** Click *Browse...* and show it the folder with `D3DPopTB.exe`. On Steam, right-click the game and choose *Manage*, then *Browse local files*.

**It says my version is different.** It only works with the version GOG and Steam sell today. An old CD copy or a modded `.exe` won't do.

**It doesn't see my SD card.** It only looks for cards that have been used in a 3DS, so it can't write to the wrong drive. If yours isn't listed, copy the folder from the desktop yourself.

**The game won't start.** Check that `3ds/populous/D3DPopTB.exe` is on the card. If you copied by hand, make sure you copied `3ds` and `cias` themselves and not the `Populous 3DS` folder around them.

**Something else.** Open an [issue](../../issues), say which console you have and attach `3ds/populous/log.txt` from the card. Please don't attach any game files.

**How do I update?** Download the new Populous3DS.exe, run it and install the new `.cia` over the old one. Your saves stay.

**Can I play in Polish?** Yes, if you have the Polish edition. Click *Add...* in the program and pick `lang07.dat` from that edition's `language` folder. You can then switch languages in the main menu.

## How it works

The program translates `D3DPopTB.exe` from x86 machine code to C and compiles that for the 3DS. A layer written for this port stands in for Windows and Direct3D, and the slowest parts of the game are rewritten by hand. There's more in [docs/DEVELOPING.md](docs/DEVELOPING.md), including how to build it without the window.

## Thanks

This port is based on [OpenPopTB-MacOS](https://github.com/iagodemacedo/OpenPopTB-MacOS) by iagodemacedo and contributors. The recompiler and the Windows layer come from there.

It also relies on [devkitPro](https://devkitpro.org), libctru, citro3d, [Luma3DS](https://github.com/LumaTeam/Luma3DS), [Azahar](https://github.com/azahar-emu/azahar), [makerom](https://github.com/3DSGuy/Project_CTR) and [bannertool](https://github.com/carstene1ns/3ds-bannertool). The console photos on the controls page and at the top of this page are from Wikimedia Commons (3DS by Evan-Amos, public domain; New 3DS, CC0).

## Open source

The port is open source. All of its code is here, including the recompiler, the Windows program and the build script, under the [MIT license](LICENSE). You can read it, change it and use it in your own projects. You can also build `Populous3DS.exe` yourself with `python tool/make.py`.

The game isn't open source. That's why the build needs your own copy.

## Legal

Populous: The Beginning is © 1998 Electronic Arts / Bullfrog Productions. This is a fan project and has nothing to do with EA, Bullfrog, GOG, Valve or Nintendo. This repository contains none of the game's files, only screenshots and the artwork in the picture at the top. The files you make do contain the game, so please don't share them.

The MIT license covers only the code in this repository. It doesn't cover Populous: The Beginning or the files made from it, such as the translated code and the `.cia`.
