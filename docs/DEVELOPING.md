# How the port is put together

```
D3DPopTB.exe (the player's copy)
   |  recomp/rebase.py    moved to 0x08000000, the start of the 3DS heap: guest addresses are real addresses
   |  recomp/gen.py       x86 -> C, one C function for each function of the game
   v
gen3ds_d/*.c              never committed
   |  + runtime/          the CPU, Win32, DirectX (shared with OpenPopTB-MacOS)
   |  + port3ds/          the 3DS: screens, buttons, sound, films, drawing
   v
populous.elf -> .3dsx (Homebrew Launcher), .cia (HOME menu)
```

## Building without the window

You need Windows, Python 3.9 or newer and devkitPro with 3DS Development.

```
python build.py                          finds the GOG or Steam copy by itself
python build.py "D:\Games\Populous 3"    or give its folder
python build.py --card E:\               copies the result to the SD card too
```

The result goes to `SD/`. `build.py` reads the lists of files, flags and hooks from `port3ds/Makefile.d3d` and `port3ds/regen_d3d.sh`, and those two can also be used on their own.

`Populous3DS.exe` is a window around `build.py` with the sources packed inside. `python tool/make.py` makes it with the C# compiler that comes with Windows. It keeps its working files and `log.txt` in `%LOCALAPPDATA%\Populous3DS`.

## Where things are

| File | What |
|---|---|
| `port3ds/gpu3ds.c`, `drawlist.c` | the picture: queue to a thread on the second core, PICA200, 3D |
| `port3ds/panel3ds.c` | the bottom screen, drawn with the game's own graphics |
| `port3ds/gamepatch.c`, `names3ds.c`, `pl3ds.h` | changes to the game's pages and texts, languages |
| `port3ds/sound3ds.c`, `muspack.c`, `fxpack.c` | sound; effects and music are packed on the PC |
| `port3ds/movie3ds.c`, `runtime/tgq.c` | the films |
| `port3ds/plat3ds.c` | start, buttons, frame pacing, test scripts, the end |
| `port3ds/cia/` | icon, banner, jingle, package |
| `tool/` | the window for players |
| `re/export*/functions.tsv` | where the functions of the game begin (addresses only) |

## Things worth knowing

- Addresses in our sources are those of `popTB.exe`; `translate.py` turns `DA(x)` and others into those of `D3DPopTB.exe` with a map made by `exemap.py`.
- `POPTB_NATIVE=addr=name,...` replaces a function of the game by C of our own, `POPTB_AT` puts a hook in the middle of one.
- Don't trust an emulator for speed: it doesn't model caches, the slow SD card or the other programs on the second core. On a console every file opened costs about 90 ms, no more than 15 may be open at once, and libctru's cache flushes are requests to another process (12 ms a picture). `mem3ds.c` sends them straight to the kernel, which needs call 84 in `cia/populous.rsf`.
- `MaxCpu` in `cia/populous.rsf` must stay `0xD9`. With 0 the second core is given out in slices of 25 ms and the picture takes 2.5 times as long.
- 3D moves each point by its distance, taken from the game's own depth lists. The `z` of a vertex is only its place in the drawing order.

## Testing

Put files into `/3ds/populous/` on the card:

| File | Effect |
|---|---|
| `script.txt` | input by itself: `MS click X Y`, `MS touch X Y`, `MS hold KEYS MS`, `MS shots EVERY_MS`, `MS quit`, see `plat3ds.c` |
| `mute.txt`, `sounddump.txt` | silence; everything played goes to `sound.raw`. **Check changes of the sound this way first**, a mistake can be very loud |
| `3d.txt` with a number 0 to 1 | the 3D slider, for emulators |
| `verbose.txt` | log of the calls |

`log.txt` has the frame rates, `frames.bin` the time of every single picture (`port3ds/frames.py`).

To measure speed, build with `XFLAGS="-DPROF -DBENCH -DBENCH_RUN=40"` and put a saved game as `SAVGAM08.HDR` and `SAVGAM08.L00` into `build3ds/crowd`. Then `BENCH=1 LIGHT=1 TRIAL=Profil ID=0xF90C2 port3ds/cia/make.sh OUTDIR` makes a separate title that loads the save, plays it and quits. `profil.txt` on the card has the results (`bench3ds.c`). `LIGHT` leaves out the sounds, so the normal version must have been started on that console before.

Never commit `gen*/`, `build3ds/`, `SD/` or anything else made from the game. `.gitignore` knows them.
