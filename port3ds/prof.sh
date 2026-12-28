#!/bin/bash
# A build that measures which recompiled functions take the time: every function notes its address on entry and
# puts the caller's back on exit, a 1 kHz sampler (plat3ds.c) counts. usage: port3ds/prof.sh SECONDS < script
set -e
cd "$(dirname "$0")/.."
: "${PROFX:=-DPROF}"; P=${PROFDIR:-build3ds/prof}; mkdir -p $P/gen $P/out
python - "${GENDIR:-gen3ds_r}" $P/gen <<'Y'
import re,sys,glob,os
for f in glob.glob(sys.argv[1]+'/*'):
    s=open(f,encoding='utf8').read()
    n=re.sub(r'^((?:static )?void [fo]_([0-9a-f]+)\(CPU \*R\) \{)$',r'\1 uint32_t p_ __attribute__((cleanup(prof_out))) = prof_cur; prof_cur = 0x\2u; prof_st[prof_d++ & 255] = 0x\2u;',s,flags=re.M)
    want=[x for x in os.environ.get('PROF_LABELS','').split(',') if x]   # these functions: every jump target separately
    for w in want:
        m=re.search(r'^(?:static )?void [fo]_%s\(CPU \*R\) \{ uint32_t.*?^}'%w,n,re.S|re.M)
        if m: n=n[:m.start()]+re.sub(r'^(L_([0-9a-f]+):;)$',r'\1 prof_cur = 0x\2u;',m.group(0),flags=re.M)+n[m.end():]
    n=n.replace('{ R->esp = esp; f_80a5d40(R);','{ extern volatile int prof_in, prof_id; prof_in = ++prof_id; } { R->esp = esp; f_80a5d40(R);').replace('{ R->esp = esp; f_80ec6f0(R);','{ R->esp = esp; f_80ec6f0(R); { extern volatile int prof_in; prof_in = 0; }')
    if n!=s: n='#include <stdint.h>\nextern volatile uint32_t prof_cur; extern volatile uint32_t prof_st[256]; extern volatile int prof_d; static inline void prof_out(uint32_t *p) { prof_cur = *p; prof_d--; }\n'+n
    d=sys.argv[2]+'/'+os.path.basename(f)
    if not os.path.exists(d) or open(d,encoding='utf8').read()!=n: open(d,'w',encoding='utf8',newline='\n').write(n)
Y
[ -n "$BUILDONLY" ] && { ${MK:-make} -f ${MF:-port3ds/Makefile} -j6 OUT=$P/out GENDIR=$P/gen "XFLAGS=$PROFX" 2>&1 | grep -E "error|Error" ; exit 0; }
OUT=$P/out MAKEARGS="OUT=$P/out GENDIR=$P/gen XFLAGS=$PROFX" port3ds/run-azahar.sh "$1"
for f in prof prof_menu prof_load; do python - ../tools/azahar/azahar-windows-msvc-2127.1.1/user/sdmc/3ds/populous/$f.txt <<'Y'
import sys,os
if not os.path.exists(sys.argv[1]): sys.exit()
print('==',os.path.basename(sys.argv[1]))
r=[l.split() for l in open(sys.argv[1])]; r=sorted(((int(n),a) for a,n in r),reverse=True); t=sum(n for n,_ in r); c=0
for n,a in r[:32]: c+=n; print("%-7x %5.1f%%  %5.1f%%"%(int(a,16)-0x7c00000,100*n/t,100*c/t))   # original addresses
print(t,'samples')
Y
done
