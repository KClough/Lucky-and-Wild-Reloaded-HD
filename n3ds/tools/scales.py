"""scales.py <dir of s<seed>.bin> <out.h>: the real-world scale of each sprite format.

First from the road's 1/z under a sprite's feet, then from its neighbours in the list, which runs from far to near.
Seed 11 is not used for the table: its lines say how well the table fits a game it has not seen."""
import struct,collections,sys
SEEDS=(1,3,7,11)
frames=[]
for s in SEEDS:
    b=open(f'{sys.argv[1]}/s{s}.bin','rb').read(); p=0
    while p<len(b):
        h=struct.unpack_from('<226h',b,p); p+=452; sp=[struct.unpack_from('<10h',b,p+20*i) for i in range(h[0])]; p+=20*h[0]
        z=h[2:]
        if sum(1 for y in range(100,200) if z[y])>=20: frames.append((s,h[1],z,sp))
C=collections.defaultdict(list)
for _,_,z,sp in frames:
    for q in sp:
        y=q[3]+q[5]
        if q[1]>>4==10 and 0<=y<224 and 60<z[y]<900 and q[4]<q[6]: C[q[0]].append(q[4]/q[6]/z[y]*1024)
A={}
for f,v in C.items():
    v.sort(); n=len(v)
    if n>=15: A[f]=(v[n//2],(v[n*3//4]-v[n//4])/v[n//2],n)
good={f:a for f,a in A.items() if a[1]<.2}
allp=[q for fr in frames for q in fr[3] if q[1]>>4==10]
print('pri10 sprites',len(allp),'fmt known %.3f good %.3f'%(sum(q[0] in A for q in allp)/len(allp),sum(q[0] in good for q in allp)/len(allp)),len(A),len(good))
# train on seeds 1,3,7; check on 11
def lists(sel): return [[(q[0],q[4]/q[6],q[4],q[3]+q[5]) for q in sp if q[1]>>4 in(10,12) and q[3]+q[5]>50] for s,_,z,sp in frames if s in sel]
def med(v): v=sorted(v); return v[len(v)//2]
S={f:a[0] for f,a in A.items() if a[1]<.2}; W={f:min(a[2],2000)/ (a[1]+.05) for f,a in A.items() if a[1]<.2}
def est(L,S,i,zself=False):
    f,zm=L[i][:2]; v=[]
    for d in (1,2,3,4,5,6):
        for j in (i-d,i+d):
            if 0<=j<len(L) and L[j][0]!=f and L[j][0] in S: v.append(L[j][1]/S[L[j][0]])
        if len(v)>=4: break
    return med(v) if v else None
def score(LL,S):
    tot=inv=big=known=n=0
    for L in LL:
        r=[a[1]/S[a[0]] for a in L if a[0] in S]; n+=len(L); known+=len(r)
        for a,b in zip(r,r[1:]): tot+=1; inv+=b<a*.97; big+=b<a*.75
    return 'known %.3f inv %.3f big %.4f'%(known/n,inv/tot,big/tot)
tr=lists((1,3,7)); te=lists((11,)); base=dict(S); print('ground only', score(te,S))
for it in range(5):
    P=collections.defaultdict(list)
    for L in tr:
        for i,a in enumerate(L):
            if a[2]<6: continue
            e=est(L,S,i)
            if e: P[a[0]].append(a[1]/e)
    N={}
    for f,v in P.items():
        if len(v)<12: continue
        m=med(v); v=sorted(v); iq=(v[len(v)*3//4]-v[len(v)//4])/m
        if f in base: N[f]=(m*base[f]*base[f])**(1/3) if abs(m/base[f]-1)<.25 else m
        elif iq<.6: N[f]=m
    for f in base: N.setdefault(f,base[f])
    S=N; print(it,len(S),score(te,S))
with open(sys.argv[2],'w') as h:
    h.write("/* Measured by n3ds/tools (measure.sh): drawn size / native size of a sprite format where the road's zoom is 1024, times 1000. */\nstatic const unsigned short spr_scale[0x800] = {\n")
    L=["[0x%x]=%d"%(f,round(S[f]*1000)) for f in sorted(S)]
    for i in range(0,len(L),10): h.write("    "+", ".join(L[i:i+10])+",\n")
    h.write("};\n")
