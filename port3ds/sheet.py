# contact sheet of the emulator screenshots: sheet.py DIR OUT.png [MAX]. 800x240 shots keep their detail (2x rows).
import glob,sys
from PIL import Image,ImageDraw
fs=sorted(glob.glob(sys.argv[1]+'/shot*.ppm'))[-int(sys.argv[3]) if len(sys.argv)>3 else -12:]
W=Image.new('RGB',(1600,480*((len(fs)+1)//2)))
for k,f in enumerate(fs):
    i=Image.open(f).convert('RGB').resize((800,480),Image.NEAREST); ImageDraw.Draw(i).text((2,2),f[-10:-4],fill=(255,0,255)); W.paste(i,(k%2*800,k//2*480))
W.save(sys.argv[2])
