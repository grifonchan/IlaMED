"""Looks for the sharing of the four Paula channels that needs the fewest bytes of mixes: random starts and single moves. search.py code seconds"""
import sys,os,time,random,collections,itertools
sys.path.insert(0,'/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx')
import pmx2p as P,rt
from pmx2p import *
from multiprocessing import Pool
c=sys.argv[1]; LIM=float(sys.argv[2])
f,tot,N0=parse(c); U=collections.Counter((n['ch'],n['patch'][0]) for n in N0)
CH={'24':[(0,),(1,),(2,)],'21':[(5,),(6,),(7,)]}[c]
chord=[u for u in U if (u[0],) in CH]; units=[[u for u in chord if not(c=='24' and u==(2,3))]]+([[(2,3)]] if c=='24' else [])+[[u] for u in sorted(U) if u not in chord]
_rd=P.rd; _m={}
def rdc(p):
    if p not in _m: _m[p]=_rd(p)
    return _m[p]
P.rd=rdc
def cost(a):
    g=[[u for i,k in enumerate(a) if k==q for u in units[i]] for q in range(4)]
    if any(not x for x in g): return 1e12,g,0
    o={**dict(P.D,lmax=.12,keep=.98,v=0,**rt.t6.O[c]),**dict(groups=g,budget=1e9,nmax=9999,span=12,span1=14,fmin=13000,satt=.1,plan=1,bal={})}
    r=P.build(c,o); snd=r[0]; b=0; nm=0
    for v in snd:
        e=v[0]; need=max(min(q['te']-q['t'],66150) for q in v)/44100
        if e['n']==1: b+=min(need,.2)*15000
        else: b+=min(need,.3)*15000; nm+=1
    return b,g,nm
def work(seed):
    R=random.Random(seed); end=time.time()+LIM; best=(1e12,)
    while time.time()<end:
        a=[R.randrange(4) for _ in units]; cur=cost(a); imp=True
        while imp and time.time()<end:
            imp=False; mv=[(i,q) for i in range(len(units)) for q in range(4) if q!=a[i]]; R.shuffle(mv)
            for i,q in mv:
                if time.time()>end: break
                z=a[:]; z[i]=q; n=cost(z)
                if n[0]<cur[0]: a,cur,imp=z,n,True
        if cur[0]<best[0]: best=cur
    return best
if __name__=='__main__':
    t=time.time(); k=cost([0]+[1+i%3 for i in range(len(units)-1)]); print('unita',units,'un calcolo',round(time.time()-t,2),'s',k[0])
    with Pool(14) as p: r=p.map(work,range(14))
    for x in sorted(r,key=lambda x:x[0])[:5]: print(round(x[0]),x[2],x[1])
