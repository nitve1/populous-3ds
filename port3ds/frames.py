#!/usr/bin/env python3
# frames.py FILE [from_s to_s]: the black box of a game (frame_rec in plat3ds.c) as tables: how even it ran, what the slow pictures spend
import struct,sys
ST=['rest','turn','prepare','land','objects','2D','sort','handover','wait','show','rows','tris','things']
PART=['803dd20','807f510','807f480','80b8f50','803e3c0','80a5590','80eca90','801bae0','80b4760','801b6d0','8018950','8017510','8017b70','8018270','8017c40','8019a90','8104920','80f1270+801c050','8120250','801c120','808a900','80803f0','80b2670','-']
CNT=['land_pts','land_tris','objects','objects_out','sprites','sprites_out','batches','verts','heap','state']
d=open(sys.argv[1],'rb').read(); R=[]
for i in range(0,len(d)-127,128):
    v=struct.unpack_from('<I50H',d,i); r={'ms':v[0],'st':[x*8 for x in v[1:14]],'gpu':v[14]*8,'list':v[15]*8,'turns':v[16],'part':[x*8 for x in v[17:41]],'cnt':v[41:51]}; R.append(r)
for a,b in zip(R,R[1:]): b['dt']=b['ms']-a['ms']
R=[r for r in R[1:] if 0<r['dt']<2000]
if len(sys.argv)>3: R=[r for r in R if float(sys.argv[2])*1000<=r['ms']<float(sys.argv[3])*1000]
if not R: sys.exit('no pictures')
n=len(R); T=sorted(r['dt'] for r in R); tot=sum(T)
print('%d pictures in %.0f s, %.1f fps; ms: middle %d, slowest tenth %d, slowest hundredth %d, worst %d'%(n,tot/1000,1000*n/tot,T[n//2],T[n*9//10],T[n*99//100],T[-1]))
print('time spent below 24 fps: %.0f%%, below 15: %.0f%%'%(100*sum(t for t in T if t>42)/tot,100*sum(t for t in T if t>67)/tot))
def row(name,S):
    if not S: return
    m=lambda f:sum(f(r) for r in S)/len(S)/1000
    print('%-13s %5d  %5.1f |'%(name,len(S),sum(r['dt'] for r in S)/len(S)),' '.join('%s %.1f'%(ST[k],m(lambda r:r['st'][k])) for k in range(13) if m(lambda r:r['st'][k])>=.3),'| gpu %.1f list %.1f'%(m(lambda r:r['gpu']),m(lambda r:r['list'])),'| tris %d obj %d spr %d'%tuple(m(lambda r:r['cnt'][k])*1000 for k in (1,2,4)))
print('pictures of   number     ms | ms per stage')
for lo,hi in ((0,17),(17,25),(25,34),(34,42),(42,67),(67,100),(100,2000)): row('%d-%d ms'%(lo,hi),[r for r in R if lo<=r['dt']<hi])
TT=[r for r in R if r['turns']==1]
if TT:
    print('%d turns by themselves; ms middle/worst of their parts:'%len(TT))
    P=sorted(range(24),key=lambda k:-sum(r['part'][k] for r in TT))
    for k in P[:10]: x=sorted(r['part'][k] for r in TT); print('  %2d f_%s  mean %.2f  middle %.2f  slowest tenth %.2f  worst %.1f'%(k,PART[k],sum(x)/len(x)/1000,x[len(x)//2]/1000,x[len(x)*9//10]/1000,x[-1]/1000))
print('worst pictures:')
for r in sorted(R,key=lambda r:-r['dt'])[:8]: print('  at %.1f s: %d ms, turns %d:'%(r['ms']/1000,r['dt'],r['turns']),' '.join('%s %.0f'%(ST[k],r['st'][k]/1000) for k in range(13) if r['st'][k]>2000),'; parts',' '.join('%s %.0f'%(PART[k],r['part'][k]/1000) for k in range(24) if r['part'][k]>3000))
