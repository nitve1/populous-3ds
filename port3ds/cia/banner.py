# The picture (256x128), the sound (3 s) and the icon for the HOME menu:
# the icon the shaman of the intro, the sound the start of the game's music: derived from the game, so they stay in build3ds.
# usage: banner.py GAME_DIR
import glob,io,os,sys,struct,subprocess,zipfile
from PIL import Image,ImageDraw,ImageEnhance,ImageFont
def film(at):                                      # the shaman with her mask, from the intro; its pictures are 1.82 wide
    r=subprocess.run([os.environ.get('FFMPEG','ffmpeg'),'-v','error','-ss',str(at),'-i',sys.argv[1]+'/Fmv/P3INTRO1.TGQ','-frames:v','1','-vf','crop=306:352:7:0,scale=1280:704:flags=lanczos','-f','rawvideo','-pix_fmt','rgb24','-'],capture_output=True,check=True).stdout
    return Image.frombytes('RGB',(1280,704),r)
def official():                                    # the official picture of the game: Steam keeps one on the PC, GOG puts a smaller one into the folder of the game
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,r'Software\Valve\Steam') as k: steam=winreg.QueryValueEx(k,'SteamPath')[0]
        for f in glob.glob(steam+'/appcache/librarycache/2616430/**/library_header.jpg',recursive=True):
            im=Image.open(f).convert('RGB'); w,h=im.size; return im.crop(((w-2*h)//2,0,(w+2*h)//2,h))
    except (ImportError,OSError): pass
    try:
        z=zipfile.ZipFile(sys.argv[1]+'/webcache.zip'); im=Image.open(io.BytesIO(z.read(next(i for i in z.namelist() if i.endswith('_glx_logo_2x.jpg'))))).convert('RGB'); w,h=im.size
        return im.crop((0,h-w//2,w,h))
    except (OSError,StopIteration,zipfile.BadZipFile): return film(69.6).crop((0,32,1280,672))      # neither: the shaman of the intro
def cover():                                       # with a label
    im=official()
    im=im.resize((1024,512),Image.LANCZOS).convert('RGBA'); d=ImageDraw.Draw(im); d.rounded_rectangle((776,384,1000,488),22,fill=(200,16,30,255),outline=(255,255,255,255),width=8)
    d.text((888,435),'3DS',font=ImageFont.truetype('arialbd.ttf',84),fill=(255,255,255,255),anchor='mm')
    m=Image.new('L',im.size); ImageDraw.Draw(m).rounded_rectangle((0,0,1023,511),36,fill=255); im.putalpha(m); im.resize((256,128),Image.LANCZOS).save('build3ds/banner.png')
cover()
shaman=ImageEnhance.Color(ImageEnhance.Brightness(film(69.6)).enhance(1.25)).enhance(1.15); IX=205
ic=ImageEnhance.Contrast(shaman.crop((IX,0,IX+620,620))).enhance(1.15).resize((384,384),Image.LANCZOS); g=ImageDraw.Draw(ic); g.rectangle((0,0,383,383),outline=(40,18,6),width=8); g.rectangle((8,8,375,375),outline=(240,196,92),width=8)
ic=ic.resize((48,48),Image.LANCZOS); ic.save('build3ds/icon48.png'); ic.resize((384,384),Image.NEAREST).save('build3ds/icon_big.png')
# The HOME menu takes 3 seconds at most and plays them once
d=open(sys.argv[1]+'/Sound/PopDrones22.SDT','rb').read(); a,b=struct.unpack('<2I',d[4:12])
subprocess.run([os.environ.get('FFMPEG','ffmpeg'),'-v','error','-y','-f','mp3','-ss','0.4','-i','-','-t','2.95','-af','volume=1.3,afade=t=in:d=0.15,afade=t=out:st=2.1:d=0.85','-ar','22050','-ac','2','-c:a','pcm_s16le','build3ds/banner.wav'],input=d[a+40:b],check=True)
