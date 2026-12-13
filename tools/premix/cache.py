import pmx2p as P,t6,collections,math
from pmx2p import *
P.W='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
CPU=7093790
for c,i in(('21',0),('22',0),('23',0),('24',0),('31',2)):
    o=dict(D,lmax=.12,keep=.98,v=0,**t6.O[c]); snd,_,row,s0,tot,st,log=P.build(c,{**o,**dict(groups=t6.G[c][i],budget=1e9,nmax=9999,age=1,span=12,span1=14,fmin=13000,plan=1)})
    f,t_,N=parse(c); ev=[]; one=set(); 
    for k,v in enumerate(snd):
        n=v[0]['n']; need=max(e['te']-e['t'] for e in v)/44100; by=int(16500*min(need,.24))
        for e in v:
            for x in e['ns']: one.add(x['patch'])
            if n>1: ev.append((e['t']/44100,k,by,n))
    ev.sort(); tot_s=tot/44100; res=[]
    for cache in(20000,30000,40000):
        have=collections.OrderedDict(); used=0; jobs=[]
        for t,k,b,n in ev:
            if k in have: have.move_to_end(k); continue
            while used+b>cache: _,q=have.popitem(last=False); used-=q
            have[k]=b; used+=b; jobs.append((t,b*n*30))        # 30 cycles for each byte of each voice
        w=lambda s:max((sum(j[1] for j in jobs if t-s<j[0]<=t) for t in [j[0] for j in jobs]),default=0)/CPU/s*100
        res.append(f"{cache//1000} KB: {len(jobs)} mix, CPU media {sum(j[1] for j in jobs)/CPU/tot_s*100:.1f}%, 4 s peggiori {w(4):.0f}%")
    print(t6.NM[c],f'{tot_s:.0f} s, strumenti {len(one)}, mix diversi {sum(1 for v in snd if v[0]["n"]>1)}, ',[l for l in log if 'tenuto' in l][0][:22]); [print('    cache',r) for r in res]
