"""The mixes made by the Amiga while the song plays: sound (A500 simulator) and cost. python3 rt.py code name "dict(...)" """
import sys,os,collections,shutil
import pmx2p as P,t6,hole
from pmx2p import *
B='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
GG={'21':t6.G['21'][0],'22':t6.G['22'][0],'23':t6.G['23'][0],'24':[[0,1,2],[3,4],[6],[5,7]],'31':t6.G['31'][2]}
BASS={'21':1,'22':0,'23':2,'24':6,'31':8}
def go(c,tag,**x):
    x.setdefault('bal',{BASS[c]:-4})
    d=B+f'{tag}_{c}/'; os.makedirs(d,exist_ok=True)
    for k in range(9):
        if not os.path.exists(d+f's{c}_{k}.wav') and os.path.exists(B+f's{c}_{k}.wav'): os.symlink(B+f's{c}_{k}.wav',d+f's{c}_{k}.wav')
    if not os.path.exists(d+'mk'): os.symlink(B+'mk',d+'mk')
    P.W=d; o={**dict(D,lmax=.12,keep=.98,v=0,**t6.O[c]),**dict(groups=GG[c],budget=1e9,nmax=9999,span=12,span1=14,fmin=13000,satt=.1,fmix=16574,rt=1),**x}
    q=P.build(c,o); print('==',c,x); print('\n'.join(l for l in q[1].split('\n') if 'griglia' not in l and 'udibile' not in l))
    S=[v for k,v in P.SINGLES.items() if isinstance(k,tuple)]; A=P.SINGLES['allv']; by=sum(len(s['z']) for s in S); f,tot,N=parse(c)
    ev=sorted((e['t']/44100,i) for i,a in enumerate(A) for e in a['v'] if a['ex']['n']>1); res=[]
    for cache in (15000,20000,25000,30000):
        have=collections.OrderedDict(); used=0; jobs=[]; big=max((len(a['y']) for a in A if a['ex']['n']>1),default=0)
        for t,i in ev:
            b=len(A[i]['y'])
            if i in have: have.move_to_end(i); continue
            while used+b>cache and have: used-=have.popitem(last=False)[1]
            have[i]=b; used+=b; jobs.append((t,b*A[i]['ex']['n']*30))
        res.append(f"area {cache//1000} KB: {len(jobs)} mix fatti, CPU media {sum(j[1] for j in jobs)/7093790/(tot/44100)*100:.1f}%, 2 s peggiori {max((sum(j[1] for j in jobs if t-2<j[0]<=t) for t,_ in jobs),default=0)/7093790/2*100:.0f}%")
    print(f'strumenti singoli {len(S)}, {by} byte; mix diversi {sum(a["ex"]["n"]>1 for a in A)}, il piu lungo {big}'); print('\n'.join(res))
    print('sample: '+' '.join(f"v{a['ex']['n']}:ch{'+'.join(str(n['ch']) for n in a['ex']['ns'])}:{len(a['y'])}b x{len(a['v'])}" for a in sorted(A,key=lambda a:-len(a['y']))))
    P.LOOPS and print('loop: '+' '.join('%.0fc/%.0fms+%.0f' % (a,l*1000,A*1000) for a,l,A,_ in P.LOOPS))
    h=hole.score(c,d+f'm{c}.wav'); print('BUCHI %.2f vuoti %d'%(h[0],h[2]),d); sys.stdout.flush()
if __name__=='__main__': go(sys.argv[1],sys.argv[2],**(eval(sys.argv[3]) if len(sys.argv)>3 else {}))
