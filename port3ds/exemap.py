# Which address of popTB.exe is which in D3DPopTB.exe: functions by their code with addresses masked, then by calls and order;
# variables by the operands of matched functions. usage: exemap.py popTB.exe D3DPopTB.exe out.json
import sys,json,re,struct,collections,difflib,bisect,pefile,capstone
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
class Exe:
    def __init__(s,p,tsv):
        pe=pefile.PE(p); s.im=pe.get_memory_mapped_image(); s.n=len(s.im); s.B=0x400000
        s.rel=set(e.rva for b in pe.DIRECTORY_ENTRY_BASERELOC for e in b.entries if e.type==3)
        s.f=sorted((int(l.split('\t')[0],16),int(l.split('\t')[2])) for l in open(tsv))
        s.at={}
        starts=[a for a,_ in s.f]
        for i,(a,z) in enumerate(s.f):
            end=min(a+max(z,1),starts[i+1] if i+1<len(starts) else a+z); s.at[a]=s.dis(a,end)
    def dis(s,a,end):
        o=a-s.B; code=s.im[o:end-s.B]; r=[]
        for x in md.disasm_lite(code,a):
            ad,sz,mn,op=x; refs=[struct.unpack_from('<I',s.im,ad-s.B+k)[0] for k in range(sz-3) if ad-s.B+k in s.rel]
            tgt=None
            if mn=='call' and op.startswith('0x'): tgt=int(op,16); op='F'
            elif mn[0]=='j' and op.startswith('0x'): op='J'
            t=op
            for v in refs: t=t.replace(hex(v),'A')
            r.append((ad,mn+' '+t,refs,tgt))
        return r
A=Exe(sys.argv[1],'re/export/functions.tsv'); D=Exe(sys.argv[2],'re/export_d3d/functions.tsv')
sig=lambda L:'\n'.join(x[1] for x in L)
sa=collections.defaultdict(list); sd=collections.defaultdict(list)
for a,L in A.at.items(): sa[sig(L)].append(a)
for a,L in D.at.items(): sd[sig(L)].append(a)
m={}; why={}
for k,v in sa.items():
    if len(v)==1 and len(sd.get(k,()))==1 and len(A.at[v[0]])>=5: m[v[0]]=sd[k][0]; why[v[0]]='same'
used=set(m.values()); var=collections.defaultdict(collections.Counter); done=set()
def pair(a,d):
    La,Ld=A.at[a],D.at[d]; ta=[x[1] for x in La]; td=[x[1] for x in Ld]
    if ta==td: al=[(i,i) for i in range(len(ta))]
    else:
        al=[]
        for i,j,n in difflib.SequenceMatcher(None,ta,td,False).get_matching_blocks():
            if n>=3: al+=[(i+k,j+k) for k in range(n)]
    new=[]
    for i,j in al:
        for p,q in zip(La[i][2],Ld[j][2]): var[p][q]+=1
        if La[i][3] and Ld[j][3]: new.append((La[i][3],Ld[j][3]))
        for p,q in zip(La[i][2],Ld[j][2]):
            if p in A.at and q in D.at: new.append((p,q))
    return new,len(al)/max(len(ta),len(td),1)
votes=collections.defaultdict(collections.Counter); keysA=sorted(A.at); keysD=sorted(D.at)
def near(a,d):
    L1,L2=A.at[a],D.at[d]
    if not L1 or not L2: return 0
    x=[t[1] for t in L1]; y=[t[1] for t in L2]
    if len(x)>4*len(y)+8 or len(y)>4*len(x)+8: return 0
    return difflib.SequenceMatcher(None,x,y,False).ratio()
for rnd in range(12):
    todo=[a for a in m if a not in done]
    if not todo: 
        # neighbours of matched functions
        got=0
        for k,a in enumerate(keysA):
            if a in m: continue
            for s in (-1,1):
                if 0<=k+s<len(keysA) and keysA[k+s] in m:
                    i=bisect.bisect_left(keysD,m[keysA[k+s]])-s
                    if 0<=i<len(keysD) and keysD[i] not in used and near(a,keysD[i])>.72: m[a]=keysD[i]; used.add(keysD[i]); why[a]='next'; got+=1; break
        if not got: break
        continue
    for a in todo:
        done.add(a); new,_=pair(a,m[a])
        for p,q in new: votes[p][q]+=1
    for p,c in votes.items():
        if p in m or p not in A.at: continue
        q,n=c.most_common(1)[0]
        if q in D.at and q not in used and (n>=2*(sum(c.values())-n)) and (near(p,q)>.45 or n>=3): m[p]=q; used.add(q); why[p]='call'
v={}
for p,c in var.items():
    q,n=c.most_common(1)[0]; v[p]=(q,n,sum(c.values()))
json.dump({'f':{'%x'%a:['%x'%d,why[a],round(near(a,d),3)] for a,d in m.items()},'v':{'%x'%p:['%x'%q,n,t] for p,(q,n,t) in v.items()}},open(sys.argv[3],'w'))
print(len(A.at),len(D.at),'functions matched',len(m),collections.Counter(why.values()),'variables',len(v),'clear',sum(n>=.8*t for _,n,t in v.values()))
