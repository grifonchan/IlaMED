s=open('pmx.py').read()
a='lv=[rms(sum(st[c] for c in g)) for g in groups]'; assert a in s; s=s.replace(a,'lv=[rms(sum(st[c] for c in set(c if isinstance(c,int) else c[0] for c in g))) for g in groups]')
i=s.index("    evs=[]\n"); j=s.index("    allv=[]\n"); new='''    full=rms(sum(st.values())[:44100*60])
    wst=o.get('_wst') or {c:np.diff(x,prepend=0.)*2+x*.6 for c,x in st.items()}      # rough ear weighting
    cs={c:np.r_[0,np.cumsum(x*x)] for c,x in wst.items()}
    lev=lambda c,a,b:math.sqrt(max(0.,cs[c][min(b,len(cs[c])-1)]-cs[c][min(a,len(cs[c])-1)])/max(1,b-a))
    ref=max(lev(c,0,tot) for c in st)+1e-9
    class Sub:
        def __init__(q,ch): q.ch=ch
        def __getitem__(q,sl): return sum(st[c][sl] for c in q.ch)
    semi=lambda n:int(round(12*math.log2(n['hz']/440)))
    bent=lambda n:any(b>0 and abs(12*math.log2(b/n['hz']))>.4 for _,b in n['bend'])
    def kind(vs):                                     # the sound of a set of voices: key, root
        root=min(semi(n) for n,a in vs); top=min(n['tl'] for n,a in vs)
        k=tuple(sorted((semi(n)-root,n['patch'],min(o['lvm'],(n['tl']-top+o['lvq']//2)//o['lvq']),0 if a==0 or o['age'] else 1) for n,a in vs))
        return (k+(('bend',root),) if any(bent(n) for n,a in vs) else k),root
    def col(n):                                       # a column takes whole channels, or one instrument of a channel (ch,first patch byte)
        for g,l in enumerate(groups):
            if (n['ch'],n['patch'][0]) in l: return g
        for g,l in enumerate(groups):
            if n['ch'] in l: return g
        return -1
    EV=[]
    for g,chs in enumerate(groups):
        ns=sorted((n for n in N if col(n)==g),key=lambda n:n['t0']); by=collections.OrderedDict()
        for n in ns: by.setdefault(int(round((n['t0']-s0)/row)),[]).append(n)
        rl=sorted(by)
        for i,r in enumerate(rl):
            new={n['ch']:n for n in by[r]}; t=min(n['t0'] for n in new.values()); te=min(n['t0'] for n in by[rl[i+1]]) if i+1<len(rl) else tot
            vs=[(n,0) for n in new.values()]+[(n,1) for n in ns if n['t0']<t and n['t1']>t+row*.25 and n['ch'] not in new and lev(n['ch'],t,t+1764)>o['dead']*lev(n['ch'],n['t0'],n['t0']+2205)]
            w=[(lev(n['ch'],t,min(te,t+4410))/ref)**.5*(min(te-t,11025)/44100+.15)*(1 if a==0 else .35) for n,a in vs]
            EV.append(dict(g=g,r=r,t=t,te=te,vs=vs,w=w))
    tw=sum(sum(e['w']) for e in EV); occ=collections.defaultdict(list)
    for ei,e in enumerate(EV):
        m=len(e['vs']); e['sub']={}
        for b in range(1,1<<m):
            ix=[q for q in range(m) if b>>q&1]
            if not any(e['vs'][q][1]==0 for q in ix): continue
            vs=[e['vs'][q] for q in ix]; k,root=kind(vs); occ[k].append((root,ei,sum(e['w'][q] for q in ix),b))
    cand=[]
    for k,v in occ.items():
        sp_=0 if k[-1][0]=='bend' else o['span1'] if len(k)==1 else o['span']
        for hi in sorted(set(q[0] for q in v)):
            a=[q for q in v if hi-sp_<=q[0]<=hi]; best={}
            for root,ei,w,b in a:
                if ei not in best or w>best[ei][0]: best[ei]=(w,b,root)
            E_=np.array(list(best)); cand.append((np.array([best[x][0] for x in best]),E_,k,hi,best,(1600. if len(k)==1 else 3300.)))
    import heapq
    cur=np.zeros(len(EV)); own=[None]*len(EV); spent=0.; sel=[]
    h=[(-c[0].sum()/c[5],x) for x,c in enumerate(cand)]; heapq.heapify(h)
    while h:
        _,x=heapq.heappop(h); c=cand[x]; gn=np.maximum(0,c[0]-cur[c[1]]).sum()/c[5]
        if gn<=tw*1e-9: continue
        if h and gn<-h[0][0]-1e-12: heapq.heappush(h,(-gn,x)); continue
        if spent+c[5]>o['budget'] or len(sel)>=o['nmax']: 
            if len(sel)>=o['nmax']: break
            continue
        spent+=c[5]; sel.append(x)
        for w,ei in zip(c[0],c[1]):
            if w>cur[ei]: cur[ei]=w; own[ei]=x
    kept=cur.sum()
    if o.get('score'): return kept/tw,len(sel)
    LOST.clear(); snd=collections.OrderedDict(); last={}; lost=collections.Counter(); al=collections.Counter(); wrong=0
    for ei in sorted(range(len(EV)),key=lambda q:(EV[q]['g'],EV[q]['r'])):
        e=EV[ei]; got=0
        for (n,a) in e['vs']: al[n['ch']]+=a==0
        if own[ei] is not None: got=cand[own[ei]][4][ei][1]
        p=last.get(e['g'])
        if p and all(n['t1']>e['t']+row*.25 and not any(n['ch']==m['ch'] and a==0 for m,a in e['vs']) for n in p['ns']):
            if sum(w for w,(n,a) in zip(e['w'],e['vs']) if any(n is m for m in p['ns']))>cur[ei]: p['te']=e['te']; [(lost.update([n['ch']]),LOST.append((n,e['g']))) for n,a in e['vs'] if a==0]; continue
        for q,(n,a) in enumerate(e['vs']):
            if a==0 and not got>>q&1: lost[n['ch']]+=1; LOST.append((n,e['g']))
        if not got: last[e['g']]=None; continue
        vs=[v for q,v in enumerate(e['vs']) if got>>q&1]; k,root=kind(vs)
        x=dict(g=e['g'],r=e['r'],t=e['t'],te=e['te'],key=k,root=root,n=len(vs),mix=Sub([n['ch'] for n,a in vs]),hz=min(n['hz'] for n,a in vs),mul=min(n['patch'][0]&15 and 1 or .5 for n,a in vs),ns=[n for n,a in vs],pit=sorted((semi(n),n['patch']) for n,a in vs))
        snd.setdefault(own[ei],[]).append(x); last[e['g']]=x
    snd=list(snd.values())
    log.append(f'tenuto {100*kept/tw:.0f}% del suono, suoni possibili {len(occ)}; note tolte per canale: '+' '.join(f'{c}:{lost[c]}/{al[c]}' for c in sorted(al)))
'''
s=s[:i]+new+s[j:]
a="    G=64/max(a['mx'] for a in allv)\n"; k=s.index(a)+len(a); e=s.index('\n',k)+1
assert 'SUONO SBAGLIATO' in s[k:e]
s=s[:k]+"""    bad=0
    for a in allv:
        for e in a['v']:
            d_=e['root']-a['ex']['root']; bad+=[(p+d_,q) for p,q in a['ex']['pit']]!=e['pit']
    log.append(f'note con altezza o strumento sbagliati: {bad} su {sum(len(a["v"]) for a in allv)}')
"""+s[e:]
s=s.replace("late=0.,onefx=0","late=0.,dead=.1,lvq=8,lvm=9,age=0,budget=60000,nmax=60,onefx=0")
s=s.replace('def build(code,o):','LOST=[]\ndef build(code,o):')
open('pmx2.py','w').write(s)
