#!/bin/bash
# usage: tools/mp2test.sh GAME_DIR [frames]   (after tools/difftest.sh, whose objects of the plain build it links)
set -e
cd "$(dirname "$0")/.."; W=build3ds/dt; export TMP="$(cygpath -w $PWD/$W/tmp)" TEMP="$(cygpath -w $PWD/$W/tmp)"
F="-std=gnu11 -O2 -fno-strict-aliasing -fwrapv -w -Iruntime"; G=/c/mingw64/bin/gcc
$G $F -c runtime/mp2.c -o $W/mp2.o & $G $F -c tools/mp2test.c -o $W/mp2test.o & wait
$G -o $W/mp2test.exe $W/mp2test.o $W/mp2.o $W/fpu.o $W/src_old/*.o -lm
for e in 0 1 2 3 4; do $W/mp2test.exe "$1/popTB.exe" "$1/Sound/PopDrones22.SDT" $e ${2:-3000} $((e != 1)) $W/drone$e.raw > $W/mp2_$e.txt 2>&1 & done; wait
for e in 0 1 2 3 4; do echo "== track $e, half rate $((e != 1))"; cat $W/mp2_$e.txt; done
