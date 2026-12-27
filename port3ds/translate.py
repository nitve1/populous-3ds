# Copies our sources with the addresses of popTB.exe turned into those of D3DPopTB.exe (port3ds/exemap.py made the map).
# usage: translate.py exemap.json outdir file...
import sys,re,json,os
M=json.load(open(sys.argv[1])); F=M['f']; V=M['v']; out=sys.argv[2]; bad=0
hand={'46a080':'450f30','401750':'49d540','401bd0':'49d9b0','402880':'49e5c0','402910':'49e650','4051f0':'4a0f00','5712a0':'594b78','973eb4':'d0597c','973eb8':'d05980',
      '5c0000':None,'98a004':None,'98a008':None,'98a023':None,'550000':None,'57a000':None,'9b6000':None,'401000':'401000','56d000':'586000','400000':None,'500000':None}
os.makedirs(out,exist_ok=True)
for f in sys.argv[3:]:
    s=open(f,encoding='utf8').read()
    def sub(m):
        global bad
        k=m.group(1).lower(); a=int(k,16)
        if k in hand: return '0x'+(hand[k] or k)+(m.group(2) or '')
        if not 0x401000<=a<0x9b6000: return m.group(0)
        r=F.get(k) or V.get(k)
        if not r:
            line=s[s.rfind('\n',0,m.start())+1:s.find('\n',m.start())]
            if 'GA(' in line or 'G8(' in line or 'G16(' in line or 'G32(' in line or 'guest(' in line or 'widget' in line: print('%s: no address for %s: %s'%(f,k,line.strip()[:110])); bad+=1
            return m.group(0)
        return '0x'+r[0]+(m.group(2) or '')
    n=re.sub(r'\b0x([0-9a-fA-F]{6})(u?)\b',sub,s)
    n=re.sub(r'#include "(?!\.\./)([a-z0-9_]+\.h)"',lambda m:m.group(0),n)
    d=os.path.join(out,os.path.basename(f))
    if not os.path.exists(d) or open(d,encoding='utf8').read()!=n: open(d,'w',encoding='utf8',newline='\n').write(n)
sys.exit(bad>0)
