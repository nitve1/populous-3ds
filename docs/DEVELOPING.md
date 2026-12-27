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

`build.py` does all of it in seven steps and is the best place to start reading. It needs no make and no bash.
`port3ds/Makefile.d3d` and `port3ds/regen_d3d.sh` hold the lists of files, flags and hooks (`build.py` reads them from there) and can be used on their own.

| File | What |
|---|---|
| `port3ds/gpu3ds.c`, `drawlist.c` | the picture: queue to a thread on the second core, PICA200, 3D |
| `port3ds/panel3ds.c` | the bottom screen, drawn with the game's own graphics |
| `port3ds/gamepatch.c`, `names3ds.c`, `pl3ds.h` | changes to the game's pages and texts, languages |
| `port3ds/sound3ds.c`, `muspack.c`, `fxpack.c` | sound; effects and music are packed on the PC |
| `port3ds/movie3ds.c`, `runtime/tgq.c` | the films |
| `port3ds/plat3ds.c` | start, buttons, frame pacing, test scripts, the end |
| `port3ds/cia/` | icon, banner, jingle, package. |
| `re/export*/functions.tsv` | where the functions of the game begin (addresses only) |

## Things worth knowing

- Addresses in our sources are those of `popTB.exe`; `translate.py` turns `DA(x)` and others into those of `D3DPopTB.exe` with a map made by `exemap.py`.
- `POPTB_NATIVE=addr=name,...` replaces a function of the game by C of our own, `POPTB_AT` puts a hook in the middle of one.
- An emulator is no proof of speed. It knows no caches, no slow SD card and no other programs on the second core. On a console every file opened costs about 90 ms, no more than 15 may be open at once, and each cache flush is a request to another process.
- `MaxCpu` in `cia/populous.rsf` must stay `0xD9`. With 0 the second core is given out in slices of 25 ms and the picture takes 2.5 times as long.
- The three-dimensional picture moves each point by its distance, taken from the game's own depth lists. The `z` of a vertex is only its place in the drawing order.

## Testing

Put files into `/3ds/populous/` on the card:

| File | Effect |
|---|---|
| `script.txt` | input by itself: `MS click X Y`, `MS touch X Y`, `MS hold KEYS MS`, `MS shots EVERY_MS`, `MS quit`, see `plat3ds.c` |
| `mute.txt`, `sounddump.txt` | silence; everything played goes to `sound.raw`. **Check changes of the sound this way first**, a mistake can be very loud |
| `3d.txt` with a number 0 to 1 | the 3D slider, for emulators |
| `verbose.txt` | log of the calls |

`log.txt` has the frame rates, `frames.bin` the time of every single picture (`port3ds/frames.py`).

Never commit `gen*/`, `build3ds/`, `SD/` or anything else made from the game. `.gitignore` knows them.
