#!/bin/bash
# usage: tools/difftest.sh OLD_GEN NEW_GEN popTB.exe [states]   (host gcc; the new one generated with POPTB_NOFTOL=1)
set -e
cd "$(dirname "$0")/.."; W=build3ds/dt
for v in old new; do
  [ $v = old ] && S=$1 || S=$2
  mkdir -p $W/src_$v
  python - $S $W/src_$v $v <<'Y'
import re,sys,os,glob
for f in glob.glob(sys.argv[1]+'/*.[ch]'):
    s=open(f,encoding='utf8').read()
    if not f.endswith(('funcs.h','table.c')):
        s=re.sub(r'\bf_([0-9a-f]+)\(R\);',r'xcall(R, 0x\1u);',s)
        s=re.sub(r'\bswitch \(','YIELD(); switch (',s)
        s=re.sub(r'\bwrf(32|64)\(',r'cwrf\1(',s)   # NaN bits depend on the operand order the host compiler picks
    if f.endswith('funcs.h'): s+='\nvoid xcall(CPU *R, uint32_t t);\nstatic inline double cnan_(double v) { return v == v ? v : (double)NAN; }\n#define cwrf32(a, v) wrf32(a, (float)cnan_(v))\n#define cwrf64(a, v) wrf64(a, cnan_(v))\n'
    if f.endswith('table.c'): s=re.sub(r'const ImportEntry.*','',s,flags=re.S).replace('#include "table.h"','typedef struct { uint32_t addr; gfn fn; } FnEntry;').replace('gen_fn_table_len',sys.argv[3]+'_len').replace('gen_fn_table',sys.argv[3]+'_table')
    s=re.sub(r'\bf_([0-9a-f]+)\b',sys.argv[3]+r'_\1',s)
    d=sys.argv[2]+'/'+os.path.basename(f)
    if not os.path.exists(d) or open(d,encoding='utf8').read()!=s: open(d,'w',encoding='utf8',newline='\n').write(s)
Y
done
cat > $W/mk <<'M'
S := $(wildcard src_old/*.c src_new/*.c)
O := $(S:.c=.o) main.o fpu.o
F := -std=gnu11 -O1 -fno-strict-aliasing -fwrapv -ffp-contract=off -w -I../../runtime
difftest.exe: $(O)
	gcc -o $@ $(O) -lm
src_old/%.o: src_old/%.c
	gcc $(F) -Isrc_old -c $< -o $@
src_new/%.o: src_new/%.c ../../runtime/rt_locals.h
	gcc $(F) -Isrc_new -c $< -o $@
main.o: ../../tools/difftest.c
	gcc $(F) -c $< -o $@
fpu.o: ../../runtime/fpu.c
	gcc $(F) -c $< -o $@
M
TMP=. TEMP=. /c/mingw64/bin/mingw32-make -C $W -f mk -j${J:-8} 2>&1 > $W/make.log || { grep -E "error" $W/make.log | head -30; exit 1; }
for i in 0 1 2 3 4 5 6 7; do timeout 100 $W/difftest.exe "$3" $i 8 ${4:-12} $2/x87net.txt > $W/out$i.txt 2>&1 || echo "part $i exit $?" & done; wait
cat $W/out*.txt | grep -v SUM | grep -v '^run ' > $W/all.txt; grep -c FAIL $W/all.txt || true; grep -h SUM $W/out*.txt
