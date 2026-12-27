# The consoles on the page with the controls: photographs, turned to be seen from the front, with the game on their screens.
# port3ds/art/3ds.png: Evan-Amos, public domain; new3ds.png: CC0; both from Wikimedia Commons.
# usage: consoles.py TOP BOTTOM (pictures of the two screens, from the player's own game: the results stay in build3ds)
# -> build3ds/romfs/con0.bin (3DS), con1.bin (New 3DS): u16 w, h, ten places of controls (x, y), then w*h RGB565 and w*h alpha
import sys,struct
import numpy as np
from PIL import Image
W=132
def H(p,q):                                        # what maps q (straight) to p (the photograph)
    A=[]
    for (x,y),(u,v) in zip(p,q): A+=[[u,v,1,0,0,0,-x*u,-x*v,-x],[0,0,0,u,v,1,-y*u,-y*v,-y]]
    _,s,V=np.linalg.svd(np.array(A,float)); return V[-1].reshape(3,3)/V[-1][-1]
def ap(h,p): r=h@np.array([p[0],p[1],1.0]); return r[0]/r[2],r[1]/r[2]
def make(n,f,k,ox,oy,bx,by,lid,low,ctl,mm):
    im=Image.open(f'port3ds/art/{f}.png').convert('RGBA'); full=lambda p:((p[0]-ox)/k+bx,(p[1]-oy)/k+by)
    tw,th,bw,bh,body,tall=mm; S=20; cx=body/2; best=None
    for gap in np.arange(18,50,.5):                # the space between the screens is not known: the one that fits
        q=[(cx-tw/2,0),(cx+tw/2,0),(cx+tw/2,th),(cx-tw/2,th)]+[(cx-bw/2,th+gap),(cx+bw/2,th+gap),(cx+bw/2,th+gap+bh),(cx-bw/2,th+gap+bh)]
        p=[full(a) for a in lid+low]; h=H(p,q); e=sum(np.hypot(*(np.array(ap(h,b))-a)) for a,b in zip(p,q))
        if best is None or e<best[0]: best=(e,gap,h,q)
    e,gap,h,q=best; print(f,'gap',gap,'mm, off by',round(e/8,1),'pixels of the photograph')
    x0,y0=-6,-22; w,hh=int((body+12)*S/4),int((tall+30)*S/4); s=4/S      # millimetres to pixels of the big straight picture
    M=h@np.array([[s,0,x0],[0,s,y0],[0,0,1]]); M/=M[2][2]
    hi=im.convert('RGBa').transform((w,hh),Image.PERSPECTIVE,M.ravel()[:8],Image.BICUBIC).convert('RGBA')
    to=lambda p:((p[0]-x0)/s,(p[1]-y0)/s)
    for i,a in enumerate((0,4)):                   # the game on the screens
        c=[to(ap(np.linalg.inv(h),full(v))) for v in (lid+low)[a:a+4]]; l,t=min(v[0] for v in c),min(v[1] for v in c); r,b=max(v[0] for v in c),max(v[1] for v in c)
        g=Image.open(sys.argv[1+i]).convert('RGB'); g=g if i else g.crop((36,22,400,240)); hi.paste(g.resize((round(r-l)+2,round(b-t)+2),Image.LANCZOS),(round(l)-1,round(t)-1))
    box=hi.getchannel('A').point(lambda v:255*(v>128)).getbbox(); hi=hi.crop(box); z=W/hi.width; hi_=np.linalg.inv(h)
    pts=[]
    for c in ctl: u=to(ap(hi_,full(c))); pts.append((round((u[0]-box[0])*z),round((u[1]-box[1])*z)))
    sm=hi.convert('RGBa').resize((W,round(hi.height*z)),Image.LANCZOS).convert('RGBA'); sm.save(f'build3ds/con{n}.png'); a=np.array(sm).astype(int); print(sm.size,pts)
    c=((a[...,0]>>3)<<11|(a[...,1]>>2)<<5|a[...,2]>>3).astype('<u2')
    open(f'build3ds/romfs/con{n}.bin','wb').write(struct.pack('<2H',*sm.size)+b''.join(struct.pack('<2h',*p) for p in pts)+c.tobytes()+a[...,3].astype('u1').tobytes())
# corners and controls as read off copies of the photographs: L, stick, cross, select, R, X, A, B, Y, start
make(0,'3ds',.3752,10,5,82,71,[(330,80),(667,149),(597,357),(258,282)],[(255,364),(537,424),(455,611),(172,538)],
     [(150,280),(161,395),(110,490),(201,577),(700,400),(606,480),(627,516),(577,538),(559,500),(388,626)],(76.8,46,61.4,46,134,150))
make(1,'new3ds',.32636,825,5,79,25,[(1172,76),(1497,198),(1402,398),(1087,260)],[(1075,336),(1335,452),(1230,655),(962,510)],
     [(1000,255),(985,345),(925,427),(1275,686),(1485,465),(1390,542),(1411,588),(1362,602),(1343,555),(1292,651)],(84.5,50.7,67.6,50.7,142,162))
