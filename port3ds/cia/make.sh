#!/bin/bash
# populous.cia from an elf already built: port3ds/cia/make.sh OUTDIR [GAME_DIR]. The packed sounds and the languages travel in it (romfs),
# the game itself stays on the SD card. Icon, picture and jingle are made from the player's own game: never publish the result.
# A trial that is to stand beside the game on the console: TRIAL=name ID=0x..... (an id of its own).
set -e; cd "$(dirname "$0")/../.."; O=${1:-build3ds/d}; G=${2:-../PTB3DS/Populous 3}; T=/c/devkitPro/tools/bin; B=$(ls ../tools/bannertool/*/bannertool.exe)
python port3ds/cia/banner.py "$G"; R=port3ds/cia/populous.rsf; N="Populous: The Beginning"; V=${TRIAL:-0.2.9}
if [ -n "$TRIAL" ]; then sed "s/0xF90B7/${ID:?}/; s/CTR-P-POPT/CTR-P-POPG/" $R > $O/trial.rsf; R=$O/trial.rsf; N="Populous $TRIAL"; fi
# MEM=72: more memory on an ordinary 3DS (72MB or 80MB). With 80 the HOME menu crawled without icons, and closing the game from it brought the console down (2026-12-28)
if [ -n "$MEM" ]; then sed "s/: 64MB/: ${MEM}MB/" $R > $O/mem.rsf; R=$O/mem.rsf; fi
# LIGHT=1: without the music and the effects (47 of 53 MB), for a console that has them on its card from an earlier version. Never for a release.
if [ -n "$LIGHT" ]; then rm -rf build3ds/romfs_light; mkdir -p build3ds/romfs_light; for f in build3ds/romfs/*; do case $f in */music.bin|*/fx.bin) ;; *) cp $f build3ds/romfs_light/;; esac; done; if [ -n "$BENCH" ]; then mkdir build3ds/romfs_light/bench; cp build3ds/crowd/* build3ds/romfs_light/bench/; fi; sed 's#build3ds/romfs#build3ds/romfs_light#' $R > $O/light.rsf; R=$O/light.rsf; fi
$T/smdhtool --create "$N" "Populous: The Beginning 3DS, version $V" "" build3ds/icon48.png $O/cia.smdh
$B makebanner -i build3ds/banner.png -a build3ds/banner.wav -o $O/cia.bnr
../tools/makerom/makerom.exe -f cia -o $O/populous.cia -elf $O/populous.elf -rsf $R -icon $O/cia.smdh -banner $O/cia.bnr -exefslogo -target t -ver 1085
ls -la $O/populous.cia
