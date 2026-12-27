# After gen.py: what the D3D game counts in drawn frames goes by the clock instead. usage: animclock.py gen3ds_d
# The game runs 12 turns a second whatever is drawn, and movement between turns is interpolated with the measured frame rate. But
# flames, spells, blinking and the colours of the water take their picture from the number of frames drawn (497981): with 60
# instead of the 20 to 40 frames of its time they hurried. Now they read g_anim_clock, 30 a second (plat3ds.c).
import re,sys,glob
D=sys.argv[1]; ALL='80673b0 806f290 8075860 8125bd0 807a550 807a8b0 809d2a0 809d3e0 809d690 80a2560 80a0800 809fe70 8075a70'.split(); PART={'80708d0':('ebx','edi'),'8071c40':('ebx','edi')}   # these two interpolate as well
C='(uint32_t)(0x8497981u)'; done={}
def put(k,n=1): done[k]=done.get(k,0)+n
for p in sorted(glob.glob(D+'/f*.c')):
    s=open(p,encoding='utf8').read()
    if 'g_anim_clock' in s: done['old']=1; continue
    out=[]; fn=''; hit=0
    for l in s.split('\n'):
        m=re.match(r'(?:static )?void \w*?(8[0-9a-f]{6})\w*\(CPU \*R\) \{',l)      # also the original of a function that has a native one
        if m: fn=m.group(1)
        if C in l:
            if fn in ALL or (fn in PART and re.match(r'  \{ (%s) = '%'|'.join(PART[fn]),l)):
                n=l.replace('rd32(%s)'%C,'g_anim_clock').replace('rd8(%s)'%C,'(g_anim_clock & 0xffu)')
                if n!=l: put(fn); hit=1; l=n
        if 'f_804fbd0(R)' in l: l='  if (g_anim_step) '+l.strip(); put('colours'); hit=1                    # the cycle of colours
        if fn=='8075a70' and '0x819d9d0u' in l and '0x8u' in l: l=l.replace('0x8u','(8u * g_anim_step)'); put('turning'); hit=1
        # flights of the camera: three quarters of the frame rate, but 32 pictures at most, so from 43 frames a second on they went too fast
        if '0x849d172u' in l and re.search(r'\b0x20u',l): l=re.sub(r'\b0x20u','0x30u',l); put('flights'); hit=1
        out.append(l)
    if hit:
        s='\n'.join(out); i=s.index('void f_'); s=s[:i]+'extern uint32_t g_anim_clock, g_anim_step;\n'+s[i:]
        open(p,'w',encoding='utf8',newline='\n').write(s)
print('animation clock:',done)
if 'old' not in done: assert all(k in done for k in ALL) and all(k in done for k in PART) and done['colours']==1 and done['turning']==1 and done['flights']==16,'something was not found'
# "Press A" under the results of a map: whether it fits was asked for its upper edge only, so on 240 rows it hung over the lower one
n=0
for p in glob.glob(D+'/f*.c'):
    s=open(p,encoding='utf8').read(); old='{ uint32_t a = edi, b = ecx; uint32_t r = (a - b) & 0xffffffffu;  if ((int32_t)a <= (int32_t)b) goto L_81249d3; }'; new=old.replace('b = ecx;','b = ecx - (uint32_t)(int32_t)(int16_t)rd16(0x8492707u) - 2u;')
    if new in s: n+=1
    elif old in s: n+=1; open(p,'w',encoding='utf8',newline='\n').write(s.replace(old,new))
print('press A, results:',n); assert n==1
