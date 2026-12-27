# The icon, made from the shaman of the player's own game (build3ds/gfx/sh.png, twice the size) on gold stone. Output is
# derived from the game: it stays in build3ds.
from PIL import Image
sh=Image.open('build3ds/gfx/sh.png').convert('RGB').resize((800,400),Image.NEAREST)
bg=Image.open('build3ds/gfx/menu_bg.png').convert('RGB') if __import__('os').path.exists('build3ds/gfx/menu_bg.png') else None
def make(n,scale,ox,oy):
    im=Image.new('RGB',(n,n)); c=n/2
    for y in range(n):
        for x in range(n):
            d=((x-c)**2+(y-c*.8)**2)**.5/n; k=max(0,1-1.15*d); j=((x*7+y*13)^(x*y))%9-4
            im.putpixel((x,y),(int(70+165*k+j),int(35+125*k+j),int(8+28*k)))
    fig=sh.crop((28,28,54,64)); key=sh.getpixel((2,2)); fig2=fig.resize((fig.width*scale,fig.height*scale),Image.NEAREST)
    mask=Image.new('L',fig2.size); mask.putdata([0 if p==key else 255 for p in fig2.getdata()])
    im.paste((25,12,4),(ox+scale,oy+scale),mask); im.paste(fig2,(ox,oy),mask)
    for i in range(n):
        for q,c1 in ((0,(48,24,6)),(1,(250,205,96)),(2,(120,70,18))):
            if n<48 and q==1: continue
            e=n-1-q
            for p in ((i,q),(q,i),(i,e),(e,i)):
                if q<=p[0]<=e and q<=p[1]<=e: im.putpixel(p,c1)
    return im
a=make(48,2,-2,1); a.save('build3ds/icon48.png'); a.resize((384,384),Image.NEAREST).save('build3ds/icon_big.png')
