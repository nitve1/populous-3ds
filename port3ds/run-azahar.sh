#!/bin/bash
# Build, copy to the emulator's SD card, (re)load it in the open emulator window with an input script (stdin)
# and wait N seconds. The window stays open. usage: echo "1000 shots 3000" | port3ds/run-azahar.sh SECONDS
set -e
cd "$(dirname "$0")/.."
E=$(cd ../tools/azahar/${AZ:-azahar-windows-msvc-2127.1.1} && pwd); PIDF=azahar${AZ:+-$AZ}.pid; D=$E/user/sdmc/3ds/populous
MK="${MAKEARGS:-OUT=build3ds/r}"   # a failed build must not load an older one
/c/mingw64/bin/make -f ${MF:-port3ds/Makefile} -j12 $MK > build3ds/make.log 2>&1 || { grep -E "error|undefined" build3ds/make.log | head; echo "BUILD FAILED"; exit 1; }
grep -E "warning" build3ds/make.log || true
cat > "$D/script.txt"
rm -f "$D"/shot_*.ppm "$D"/bot_*.ppm "$D/${LOGN:-log.txt}" 2>/dev/null || true
cp ${OUT:-build3ds/r}/populous.3dsx "$D/"
load() {
  powershell -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w port3ds/emu.ps1)" "$(cygpath -w "$E/azahar.exe")" "$(cygpath -w "$D/populous.3dsx")" "$(cygpath -w "$PWD/build3ds/$PIDF")"
  for i in $(seq 20); do [ -s "$D/${LOGN:-log.txt}" ] && return; sleep 0.5; done
}
P="$(cygpath -w "$PWD/build3ds/$PIDF")"; if [ -e build3ds/$PIDF.paused ]; then rm -f build3ds/$PIDF.paused; powershell -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w port3ds/pause.ps1)" "$P"; sleep 0.5; fi
load
if [ ! -e "$D/${LOGN:-log.txt}" ]; then   # emulation was stopped in the window: the restart key does nothing then, open it again
  powershell -NoProfile -Command "\$p = Get-Process -Id $(tr -dc 0-9 < build3ds/$PIDF) -EA SilentlyContinue; if (\$p -and \$p.ProcessName -eq 'azahar') { [void]\$p.CloseMainWindow(); if (-not \$p.WaitForExit(8000)) { \$p.Kill(); \$p.WaitForExit() } }"
  load
fi
[ -e "$D/${LOGN:-log.txt}" ] || { echo "NOT LOADED"; exit 1; }
sleep "$1"
rm -f "$D/script.txt"
powershell -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w port3ds/pause.ps1)" "$(cygpath -w "$PWD/build3ds/$PIDF")"   # the window stays, paused
touch build3ds/$PIDF.paused
