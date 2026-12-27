<p align="center"><b>English</b> · <a href="README.pl.md">Polski</a></p>

# Populous: The Beginning on the Nintendo 3DS

The 1998 classic, running as a real 3DS program on the **old 3DS** and the **New 3DS**. No streaming and no PC emulator: the game's own code is translated for the console, drawn by its graphics chip and controlled with its buttons and touch screen.

<p align="center">
  <img src="docs/img/siege.gif" width="32%" alt="A village under attack">
  <img src="docs/img/lightning.gif" width="32%" alt="The shaman casts lightning">
  <img src="docs/img/turn.gif" width="32%" alt="Turning the world">
</p>

> ### You need your own copy of the game
> There is **no game in this repository** and no ready-made file to install. You build it on your PC from the game you bought. It is mostly waiting: one double click and a few minutes.
>
> **Buy it here:** [GOG](https://www.gog.com/en/game/populous_the_beginning) (this is the version it was made with) · [Steam](https://store.steampowered.com/app/2616430/Populous_The_Beginning/) (not tried yet, see [below](#does-the-steam-version-work))

## What works

| | |
|---|---|
| Consoles | old 3DS and New 3DS, both played on real hardware |
| Speed | 24 frames per second in missions, the game's own speed, measured on both. In big battles the old 3DS drops to about 18, for moments lower |
| Game | campaign, tutorial, saving and loading, films, music, all sounds |
| Bottom screen | map, spells, buildings, followers, messages |
| Encyclopaedia | point at a person or a building and press **B** |
| 3D | experimental, with the 3D slider. **So far only seen in an emulator**, so it may slow down an old 3DS |
| Languages | English. Polish if you own the Polish texts, see [below](#polish-texts) |
| Not there | multiplayer, the Undiscovered Worlds expansion |
| Not tried | 2DS and New 2DS |

<p align="center">
  <img src="docs/img/mission.png" width="32%" alt="A mission">
  <img src="docs/img/encyclopaedia.png" width="32%" alt="The encyclopaedia">
  <img src="docs/img/controls.png" width="32%" alt="The page with the controls">
</p>

---

# How to install it, step by step

There are three parts: get things ready, build on the PC, copy to the console. Take them in order.

## Part 1. Get things ready

**On the console**

- [ ] A 3DS with custom firmware (Luma3DS). If you do not have it, follow **[3ds.hacks.guide](https://3ds.hacks.guide/)** from start to end, then come back. It also gives you **FBI**, the program that installs games.
- [ ] About **600 MB** free on the SD card.
- [ ] **The sound file.** Without it the game is silent. You do this once:
  1. On the HOME menu hold **L**, press **Down** on the D-pad and press **SELECT**. A menu called *Rosalina* opens.
  2. Choose **Miscellaneous options...**
  3. Choose **Dump DSP firmware**, then leave with **B**.

**On the PC** (Windows 10 or 11, about 5 GB free)

- [ ] **The game, installed.** From GOG or Steam, the normal way.
- [ ] **Python.** Download it from [python.org](https://www.python.org/downloads/). In the first window of its installer tick **Add python.exe to PATH**, then click *Install Now*.
- [ ] **devkitPro**, the tools that make 3DS programs. Download `devkitProUpdater-....exe` from [its page](https://github.com/devkitPro/installer/releases). Keep clicking *Next*, and where it asks what to install make sure **3DS Development** is ticked. Leave the folder as it is (`C:\devkitPro`).

## Part 2. Build it on the PC

1. On this page click the green **Code** button, then **Download ZIP**.
2. Right-click the downloaded file, choose **Extract All**, and put it somewhere simple, for example `C:\populous-3ds`.
3. Open that folder and double-click **`BUILD.bat`**. If Windows shows a blue warning, click *More info*, then *Run anyway*. It appears for any script downloaded from the internet.
4. If it asks where your game is: open the folder of the game (the one with `D3DPopTB.exe` in it), **drag that folder onto the black window** and press **Enter**.
   - GOG usually puts it in `C:\GOG Games\`.
   - In Steam: right-click the game, *Manage*, *Browse local files*.
5. Wait until it says **Done**. That takes 2 to 10 minutes. The first time it also downloads a few small helpers.

You now have a new folder called **`SD`**.

## Part 3. Copy it to the console

1. Turn the console off, take the SD card out and put it into the PC.
2. Open the folder **`SD`**. Copy **everything inside it** (the folders `3ds` and `cias`) to the SD card, not into any other folder. If Windows asks whether to merge folders, say **yes**.

   The card should then look like this:

   ```
   SD card
   ├── 3ds
   │   ├── dspfirm.cdc        <- the sound file from part 1
   │   ├── populous.3dsx
   │   └── populous           <- the game's files (data, levels, Sound, Fmv...)
   ├── cias
   │   └── populous.cia
   └── (whatever was there before)
   ```
3. Put the card back and turn the console on.
4. Open **FBI**, choose **SD**, then **cias**, then **populous.cia**, then **Install CIA**. Confirm with **A**.
5. Press **HOME**. There is a new present on the HOME menu. Open it and play.

The first start takes a little longer, because the sounds are unpacked once.

---

# Controls

You can see this page in the game too: main menu, **CONTROLS** on the bottom screen.

| Button | What it does |
|---|---|
| Circle Pad | moves the cursor |
| **A** | choose, go there, attack |
| **B** | deselect; on a person or building: the encyclopaedia |
| **X** | go to the shaman |
| **Y** | next page on the bottom screen |
| **L** / **R** | turn the world |
| D-pad | move over the map |
| **START** | menu |
| **SELECT** | see the whole world |
| **SELECT** + up / down | zoom |
| **SELECT** + **Y** | frames per second on or off |
| Stylus | tap the map to go there; tap a spell or building, then aim and press **A** |

On the page with the followers, tap a picture to choose one of them, or **hold it to choose all of that kind**.

<p align="center"><img src="docs/img/3d.gif" width="560" alt="The two pictures of the 3D view, one after the other"><br><sub>What your left and right eye see in 3D, shown one after the other.</sub></p>

---

# When something goes wrong

| What you see | What to do |
|---|---|
| The black window closes at once or says Python was not found | Install Python again and tick **Add python.exe to PATH** |
| *devkitPro was not found* | Install devkitPro, with **3DS Development** ticked, into `C:\devkitPro` |
| *is not the version this port was made for* | See [the Steam question](#does-the-steam-version-work) |
| The game is silent | Do the step **The sound file** in part 1 |
| The game does not start or stays black | Check that `3ds/populous/D3DPopTB.exe` is on the card. A common mistake is to copy the folder `SD` itself instead of what is in it |
| FBI shows an error | Check the free space on the card and copy `populous.cia` again |
| 3D is slow | Push the 3D slider down. With the slider down 3D costs nothing |
| Something else | Open an [issue](../../issues). Say which console you have and attach `3ds/populous/log.txt` from the card. **Never attach files of the game** |

### Does the Steam version work?

Nobody has tried it yet. The port works with exact places inside the game's program, so it needs exactly the program it was made for (GOG, version 1.01). `BUILD.bat` checks this for you and stops if yours is different, so nothing can break. If you own it on Steam, please try and tell us in an issue what happened.

### Polish texts

The English edition has no Polish texts, and they belong to the publisher, so they are not here. If you own the Polish edition, find `lang07.dat` in its `language` folder and copy it to `3ds/populous/language/` on the card. The button **POLSKI** then appears in the main menu.

### Can you send me the finished file?

No, sorry. The finished `.cia` contains the game's code and sounds, and sharing it would be piracy. Please do not post yours either.

### Updating

Download the new version from here, run `BUILD.bat` again and install the new `populous.cia` over the old one. Your saves are in `3ds/populous/save` and stay. The new `SD` folder has an empty `save` folder, so nothing is overwritten.

---

# For the curious

`D3DPopTB.exe` is translated from x86 to C once (*static recompilation*), compiled for the ARM11, and its Windows and Direct3D calls are answered by a small layer written for the 3DS. The slow parts are replaced by hand-written code. How it is put together: [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Thanks

- **[OpenPopTB-MacOS](https://github.com/iagodemacedo/OpenPopTB-MacOS)** by iagodemacedo and contributors: the recompiler and the Windows layer this port started from (MIT). Without it there would be no 3DS version.
- [devkitPro](https://devkitpro.org), libctru and citro3d; [Luma3DS](https://github.com/LumaTeam/Luma3DS); [Azahar](https://github.com/azahar-emu/azahar) for testing; [makerom](https://github.com/3DSGuy/Project_CTR) and [bannertool](https://github.com/carstene1ns/3ds-bannertool) for the package.
- Photographs of the consoles from Wikimedia Commons: 3DS by Evan-Amos (public domain), New 3DS (CC0).
- Bullfrog, for the game.

## Legal

*Populous: The Beginning* is © 1998 Electronic Arts / Bullfrog Productions. This is a fan project, not connected with or approved by Electronic Arts, Bullfrog, GOG, Valve or Nintendo. The repository contains no code and no data of the game, only a few screenshots to show what it looks like. What you build (`SD`, `build3ds`, `gen3ds_d`) comes from your copy: **keep it to yourself**.

The code here is under the [MIT license](LICENSE). The license does not cover the game or anything made from it.
