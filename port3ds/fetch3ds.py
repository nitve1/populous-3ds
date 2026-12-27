import socket,sys,time,os
ip,out,secs=sys.argv[1],sys.argv[2],int(sys.argv[3]); end=time.time()+secs+75; s=None
done=0
while not done:                      # the game may call twice: at its start with the log of the game before, at its end with its own
    s=None
    while time.time()<end:
        try: s=socket.create_connection((ip,5001),2); break
        except OSError: time.sleep(1)
    if not s: print('NO ANSWER'); sys.exit(1)
    try:
        s.settimeout(30); f=s.makefile('rb'); n=0
        while True:
            h=f.readline()
            if not h: break
            name,w,size=h.decode().split(); name=os.path.basename(name); w=int(w); size=int(size); d=f.read(size); n+=1
            if name.endswith('.raw') and len(d)==size:         # RGB565, column by column from the bottom up
                from PIL import Image
                a=Image.frombytes('RGB',(240,w),d,'raw','BGR;16').transpose(Image.Transpose.ROTATE_90)
                a.save(os.path.join(out,name[:-3]+'png'))
            elif name.endswith('.half') and len(d)==size:
                from PIL import Image
                Image.frombytes('RGB',(120,w//2),d,'raw','BGR;16').transpose(Image.Transpose.ROTATE_90).save(os.path.join(out,'fast_'+name[5:-4]+'png'))
            else: open(os.path.join(out,name),'wb').write(d)
        print('RECEIVED',n,'files')
        done=n==0 or name!='log_last.txt'; s.close()
    except OSError as e: print('BROKEN OFF',e); done=1
    if n==0: done=0
    time.sleep(1)
