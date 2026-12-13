s=open('pmx2.py').read()
i=s.index("    def kind(vs):"); j=s.index("    allv=[]\n")
new='''    hm=lambda n:next((g for g,l in enumerate(groups) if (n['ch'],n['patch'][0]) in l),next((g for g,l in enumerate(groups) if n['ch'] in l),0))
    byc=collections.defaultdict(list)
    for n in N: n['row']=int(round((n['t0']-s0)/row)); byc[n['ch']].append(n)
    for l in byc.values():
        l.sort(key=lambda n:n['t0'])
        for a,b in zip(l,l[1:]+[None]): a['nx']=b['t0'] if b else tot
    M=sorted(N,key=lambda n:(n['row'],n['t0'])); pid={}; pl=collections.defaultdict(list)
    for n in M:
        b=max((12*math.log2(b/n['hz']) for _,b in n['bend'] if b>0),key=abs,default=0); n['pk']=(n['patch'],int(round(b))); n['pi']=pid.setdefault(n['pk'],len(pid)); pl[n['pi']].append(n)
        x=st[n['ch']][n['t0']:n['nx']]; h=441; e=np.sqrt((x[:len(x)//h*h].reshape(-1,h)**2).mean(1)) if len(x)>=h else np.array([1.]); q=np.where(e>e.max()*o['dead'])[0]; n['td']=min(n['t1'],n['t0']+(q[-1]+1)*h) if n['t1']-n['t0']>2*h else n['t1']; n['td']=max(n['td'],n['t0']+int(44100*.03))
    inp=[str(len(M))]; pr=o.get('prio',{})
    cnt=collections.Counter((n['ch'],n['patch'][0]) for n in N)
    for n in M:
        w=(lev(n['ch'],n['t0'],min(n['nx'],n['t0']+4410))/ref)**.5*pr.get((n['ch'],n['patch'][0]),pr.get(n['ch'],1.))*min(2.5,max(1,(100/cnt[(n['ch'],n['patch'][0])])**o.get('rare',.35)))
        inp.append(f"{n['ch']} {n['row']} {n['t0']/44100:.4f} {n['td']/44100:.4f} {semi(n)} {n['pi']} {n['tl']} {o.get('wa',.2)*w:.6f} {o.get('ws',.35)*w:.6f} {hm(n)} {int((n['ch'],n['patch'][0]) in o.get('lock',()) or n['ch'] in o.get('lock',()))|2*(1<<hm(n) if hm(n) in o.get('own',()) else 15-sum(1<<z for z in o.get('own',())))}")
    inp.append(str(len(pid))); info=[]
    for p in range(len(pid)):
        v=max(pl[p],key=lambda n:n['nx']-n['t0']); x=st[v['ch']][v['t0']:v['t0']+22050]; bw=bandw(x,o['keep']) if len(x)>2000 else 6000; fs=min(max(bw*2.3,o['fmin']),o['fmax']); dur=sorted((n['td']-n['t0'])/44100 for n in pl[p])[len(pl[p])*9//10]
        hz=v['hz']; b1=(fs*min(dur,o['att'])+100 if dur>.2 else fs*min(dur,o['shot'])); bm=fs*min(dur,o['att']*o['chatt']+o['lmax']*.75); inp.append(f"{b1:.0f} {max(bm,b1*.6):.0f} {o['span1'] if v['pk'][1]==0 else 2}")
    import json
    r=sp.run([HERE+'alloc',str(o['budget']),str(o['span']),str(o.get('nt',16)),str(o.get('beam',12)),str(o.get('swap',3))],input='\\n'.join(inp),capture_output=True,text=True); log.append(r.stderr.strip())
    if r.returncode: raise RuntimeError(r.stderr)
    class Sub:
        def __init__(q,ns): q.ns=ns
        def __getitem__(q,sl):
            y=None
            for n in q.ns:
                z=st[n['ch']][sl].copy(); z[max(0,n['nx']-sl.start):]=0; y=z if y is None else y+z
            return y
    per=[[] for _ in range(4)]; used=collections.Counter()
    for l in r.stdout.split('\\n'):
        if l[:1]=='E': q=list(map(int,l.split()[1:])); per[q[1]].append((q[0],q[2],[M[i] for i in q[4:]]))
    snd=collections.OrderedDict(); al=collections.Counter((n['ch'],n['patch'][0]) for n in N); got=collections.Counter(); rows_=0
    for g,l in enumerate(per):
        for k,(r_,w,ns) in enumerate(l):
            new=[n for n in ns if n['row']==r_]; t=min(n['t0'] for n in new); te=min(n['t0'] for n in l[k+1][2] if n['row']==l[k+1][0]) if k+1<len(l) else tot
            for n in new: got[(n['ch'],n['patch'][0])]+=1; n['hit']=1
            snd.setdefault(w,[]).append(dict(g=g,r=r_,t=t,te=te,key=None,root=min(semi(n) for n in ns),n=len(ns),mix=Sub(ns),hz=min(n['hz'] for n in ns),mul=min(n['patch'][0]&15 and 1 or .5 for n in ns),ns=ns,pit=sorted((semi(n),n['pi'],int(n['row']!=r_)) for n in ns)))
    nf=0
    for g,l in enumerate(per):                        # a long note that has to leave its column goes down first, unless it goes on inside the next mix
        es=sorted((e for v in snd.values() for e in v if e['g']==g),key=lambda e:e['r'])
        for e,f_ in zip(es,es[1:]):
            on=[n for n in e['ns'] if n['td']>e['te']+row*.5]; keep_=any(n is m for n in on for m in f_['ns'])
            if on and not keep_ and e['te']-e['t']>44100*.2: e['fade']=1; nf+=1
    log.append(f'note lunghe sfumate prima del taglio: {nf}')
    snd=list(snd.values()); LOST.clear(); LOST.extend((n,0) for n in N if 'hit' not in n)
    log.append('note tolte: '+' '.join(f'{c}/{p}:{al[(c,p)]-got[(c,p)]}/{al[(c,p)]}' for c,p in sorted(al))+f'  = {len(LOST)} di {len(N)}')
    bg=[rms(np.concatenate([e['mix'][e['t']:min(e['te'],e['t']+8000)] for v in snd for e in v if e['g']==g] or [np.zeros(8)])) for g in range(4)]; log.append('livello colonne '+' '.join('%.0f'%b for b in bg))
'''
s=s[:i]+new+s[j:]
s=s.replace("def build(code,o):","HERE='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'\ndef build(code,o):")
a=s.index("k=min(range(3),key=lambda k:abs(lv"); b=s.index("\n",a); s=s[:a]+s[b:]
s=s.replace("[(p+d_,q) for p,q in a['ex']['pit']]","[(p+d_,q,z_) for p,q,z_ in a['ex']['pit']]")
x="            curves[(g,j)]=v;"; assert s.count(x)==1
s=s.replace(x,"""            if e.get('fade') and o.get('fade',1):
                z=min(len(v)-1,max(1,int(round(44100*o.get('fadet',.12)/row))))
                for k in range(1,z+1): v[len(v)-k]*=(k-.5)/(z+.5)*.9+.05
"""+x)
open('pmx3.py','w').write(s)
