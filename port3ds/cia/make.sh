#!/bin/bash
# populous.cia from an elf already built: port3ds/cia/make.sh OUTDIR [GAME_DIR]. The packed sounds and the languages travel in it (romfs),
# the game itself stays on the SD card. Icon, picture and jingle are made from the player's own game: never publish the result.
set -e; cd "$(dirname "$0")/../.."; O=${1:-build3ds/d}; G=${2:-../PTB3DS/Populous 3}; T=/c/devkitPro/tools/bin; B=$(ls ../tools/bannertool/*/bannertool.exe)
python port3ds/cia/banner.py "$G"
$T/smdhtool --create "Populous: The Beginning" "Populous: The Beginning 3DS, version 0.2" "" build3ds/icon48.png $O/cia.smdh
$B makebanner -i build3ds/banner.png -a build3ds/banner.wav -o $O/cia.bnr
../tools/makerom/makerom.exe -f cia -o $O/populous.cia -elf $O/populous.elf -rsf port3ds/cia/populous.rsf -icon $O/cia.smdh -banner $O/cia.bnr -exefslogo -target t -ver 1073
ls -la $O/populous.cia
