import sys,os,subprocess as sp,wave,math,struct
from vgmn import *
from scipy.signal import resample_poly,fftconvolve
from fractions import Fraction
R='/mnt/SSD_1Tb/Claude/IlaMED/build/host/ilarender'; PAL=3546895; W='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
#        row samples, tpl, groups (OPL channels); the last one is Paula channel 4, the effects'
CFG={'21':(5675.2,7,[[7,6,5,0],[1],[2],[3,4]]),'22':(4615.,5,[[1,2,6,7],[0],[3,4],[5]]),
     '23':(1971.,2,[[0,5,6,7],[2],[1,3],[4]]),'24':(5087.,7,[[0,1,2],[6],[4,3],[7,5]]),'31':(2383.,3,[[0,1],[8],[2,3],[4,6,7]])}
def rd(p):
    w=wave.open(p); return np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).mean(1).astype(float)
def stems(code,f,tot):
    out={}
    d=bytearray(open(f,'rb').read()); i=0x34+struct.unpack('<I',d[0x34:0x38])[0]
    while d[i]!=0x66:                       # the chip's vibrato and tremolo out
        x=d[i]
        if x==0x5a and 0x20<=d[i+1]<=0x35: d[i+2]&=0x3f
        i+=3 if 0x51<=x<=0x61 else 2 if x in(0x4f,0x50) else 1
    g=W+f's{code}.vgm'; open(g,'wb').write(d)
    for c in range(9):
        p=W+f's{code}_{c}.wav'
        if not os.path.exists(p): sp.run([R,'vgm',g,p,'400'],env={**os.environ,'ILA_VGM_ONLY':f'8,0,{c}'},capture_output=True)
        out[c]=rd(p)
    return out
def rms(x): return float(np.sqrt((x*x).mean())) if len(x) else 0.
def envl(x,h,win):      # level every h samples, window win
    c=np.cumsum(np.r_[0,x*x]); n=len(x); k=np.arange(0,max(n,1),h); a=np.clip(k,0,n); b=np.clip(k+win,0,n); return np.sqrt((c[b]-c[a])/np.maximum(b-a,1))
def rs(x,fs):
    q=Fraction(fs,44100).limit_denominator(400); return resample_poly(x,q.numerator,q.denominator),44100*q.numerator/q.denominator
def bandw(x,keep):
    S=np.abs(np.fft.rfft(x*np.hanning(len(x))))**2; f=np.fft.rfftfreq(len(x),1/44100)
    S=S*np.minimum(1,(f/300))**1.0; c=np.cumsum(S); return f[np.searchsorted(c,keep*c[-1])]
LOST=[]
MIXB=[];SINGLES={}
LOOPS=[]
def build(code,o):
    f,tot,N=parse(code); st=stems(code,f,tot); row,tpl,groups=CFG[code]; row=o.get('row') or row; tpl=o.get('tpl') or tpl; groups=[list(g) for g in (o.get('groups') or groups)]
    lv=[rms(sum(st[c] for c in set(c if isinstance(c,int) else c[0] for c in g))) for g in groups]; k=min(range(3),key=lambda k:abs(lv[k]**2+lv[3]**2-sum(lv[j]**2 for j in range(3) if j!=k))); groups=[groups[k]]+[groups[j] for j in range(3) if j!=k]+[groups[3]]   # left: channels 1 and 4
    t0=np.array([n['t0'] for n in N])
    best=None
    for rr in np.arange(row*0.988,row*1.012,row*2e-5):
        ph=np.angle(np.exp(2j*np.pi*t0/rr).sum())/(2*np.pi)*rr
        e=(t0-ph+rr/2)%rr-rr/2; q=np.abs(e).mean()
        if best is None or q<best[0]: best=(q,rr,ph)
    q,row,ph=best; s0=ph-row*math.ceil((ph-t0.min())/row-0.2) if ph>t0.min() else ph
    while s0>t0.min()+row*0.3: s0-=row
    rows=int((tot-s0)/row)+1; bpm=44100*2.5*tpl/row
    err=np.abs((t0-s0+row/2)%row-row/2)
    log=[f'griglia {row:.1f} campioni, errore medio {q:.0f}, fuori {int((err>row*.2).sum())}/{len(N)} note, {rows} righe, BPM {bpm:.2f} TPL {tpl}']
    ins=[];cells={};total=0
    full=rms(sum(st.values())[:44100*60])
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
        k=tuple(sorted((semi(n)-root,n['patch'],min(o['lvm'],(n['tl']-top+o['lvq']//2)//o['lvq']),0 if a==0 or o['age'] else a) for n,a in vs))
        return (k+(('bend',root),) if any(bent(n) for n,a in vs) else k),root
    if o.get('legato',1):                             # a pitch that moves inside a note: a new piece of the same note, without its attack
        from legato import steps
        for n in list(N):
            z=steps(n); e=n['t1']; n['bend']=[]
            for i,(t,q) in enumerate(z):
                N.append(dict(n,t0=t,t1=z[i+1][0] if i+1<len(z) else e,hz=n['hz']*2**(q/12),bend=[],leg=1,on=n['t0']))
            if z: n['t1']=z[0][0]
        N.sort(key=lambda n:n['t0'])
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
            vs=[(n,1 if 'leg' in n else 0) for n in new.values()]+[(n,max(1,int(round((t-n['t0'])/row))) if o.get('agek') else 1) for n in ns if n['t0']<t and n['t1']>t+row*.25 and n['ch'] not in new and lev(n['ch'],t,t+1764)>o['dead']*lev(n['ch'],n['t0'],n['t0']+2205)]
            w=[(lev(n['ch'],t,min(te,t+4410))/ref)**.5*(min(te-t,11025)/44100+.15)*(1 if a==0 else .35) for n,a in vs]
            EV.append(dict(g=g,r=r,t=t,te=te,vs=vs,w=w))
    tw=sum(sum(e['w']) for e in EV); occ=collections.defaultdict(list)
    for ei,e in enumerate(EV):
        m=len(e['vs']); e['sub']={}
        for b in range(1,1<<m):
            ix=[q for q in range(m) if b>>q&1]
            if not any(e['vs'][q][0]['t0']>=e['t'] for q in ix): continue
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
    allv=[]; SG={}
    roots=collections.defaultdict(set); hold=collections.defaultdict(list)
    for n in N: roots[n['patch']].add(semi(n)); 'leg' in n or hold[n['patch']].append(n)
    def one_(n):                                    # the instrument as it stays in memory: attack and one cycle, 8 bits, and its envelope
        top=max(roots[n['patch']]); w=(top-semi(n))//o['span1']; k=(n['patch'],w)
        if k not in SG:
            hi=max(q for q in roots[n['patch']] if (top-q)//o['span1']==w); c_=[q for q in hold[n['patch']] if (top-semi(q))//o['span1']==w and not bent(q)] or [q for q in hold[n['patch']] if (top-semi(q))//o['span1']==w] or hold[n['patch']]
            q=max(c_,key=lambda q:(min(q['t1']-q['t0'],13000)//2000,semi(q))); nx=min([z['t0'] for z in N if z['ch']==q['ch'] and z['t0']>q['t0']]+[tot]); x=st[q['ch']][q['t0']:min(nx,q['t0']+26000)]
            up=2**((hi-semi(q))/12); bw=bandw(x[:22050],o['keep']); hz=q['hz']*(1 if q['patch'][0]&15 else .5); P=max(8,int(round(min(max(bw*2.3,o['fmin']/up),o['fmax']/up)/hz/2))*2); P=max(P,int(round(44100/hz/2))*2) if o.get('clean') else P; fs=P*hz; y,_=rs(x,int(round(fs)))
            h=int(fs/100); e=np.array([rms(y[i:i+max(h,P)]) for i in range(0,max(1,len(y)-h),h)])+1e-6; dead=np.where(e>e.max()*.05)[0][-1]+1; A=int(o['satt']*fs); lp=dead*h>A+P*2
            if lp and A+P+8<len(y):
                z=y.copy(); ee=np.interp(np.arange(len(y))/h,np.arange(len(e))+.5,e); z[A:]=y[A:]*ee[A]/ee[A:]; f=P//2; r_=np.linspace(0,1,f,endpoint=False); z[A+P-f:A+P]=z[A+P-f:A+P]*(1-r_)+z[A-f:A]*r_; z=z[:A+P]
            else: z=y[:min(len(y),dead*h)]; lp=False
            am=np.abs(z).max()+1e-9; SG[k]=dict(z=z/am*127 if o.get('clean') else np.round(z/am*127),am=am,fs=fs,A=A,P=P,lp=lp,e=e/(e[min(len(e)-1,int(A/h))] if lp else 1),semi=semi(q))
        return SG[k]
    def synth(ex,fs,m,over=0):                               # the mix as the 68000 would make it: nearest byte, 64 volumes, a new one every 10 ms
        if o.get('clean') and not over:
            from scipy.signal import resample_poly
            return resample_poly(synth(ex,fs*4,m*4,1),1,4)[:m]
        y=np.zeros(m); pk=0; V_=[]
        for n in ex['ns']:
            s_=one_(n); t0_=max(0,ex['t']-n.get('on',n['t0']))/44100; t_=t0_+np.arange(m)/fs; pos=t_*s_['fs']*2**((semi(n)-s_['semi'])/12); ix=pos.astype(int); L=len(s_['z'])
            if s_['lp']: ix=np.where(ix<L,ix,s_['A']+(ix-s_['A'])%s_['P']); a=s_['z'][ix]; jx=np.where(ix+1<L,ix+1,s_['A']); a=a+(s_['z'][jx]-a)*(pos-np.floor(pos))*(1 if over else 0); ei=np.minimum((t_*100).astype(int),len(s_['e'])-1); ev=np.where(t_*s_['fs']*2**((semi(n)-s_['semi'])/12)<s_['A'],1,s_['e'][ei])
            else: a=np.where(ix<L,s_['z'][np.minimum(ix,L-1)],0); ev=np.ones(m)
            x=st[n['ch']][ex['t']:ex['t']+int(44100*.06)]; w=int(.06*fs); g=rms(x)/(rms((a*ev)[:w])+1e-9); V_.append((a,ev*g))
        G_=max(np.abs(sum(a*v for a,v in V_)).max(),1e-9)/127; vm=max(v.max() for a,v in V_)
        for a,v in V_: y+=a*v/vm if over else np.round(a*np.round(np.minimum(64,v/vm*64))/64)
        return y
    LOOPS.clear()
    def mixloop(ex,fs,need,uses=None):                        # a mix whose loop holds only the notes that go on: short notes and percussion end in the attack
        from scipy.signal import resample_poly
        dur=min(ex['te']-ex['t'],max(n['t1'] for n in ex['ns'])-ex['t'])/44100; mn=o['att']*o['chatt']; held=[]; short=[]
        if o.get('alluse') and uses:                  # the same sample plays many chords: a voice goes on in the loop when that is right for more time than it is wrong
            so=lambda q:sorted(q['ns'],key=lambda n:(semi(n),n['patch'],n['t1']-q['t'])); X_=[(q,so(q)) for q in uses]; me=so(ex); dur=max(min(q['te'],max(n['t1'] for n in q['ns']))-q['t'] for q in uses)/44100; ends={}
            for i_,n in enumerate(me):
                good=bad_=0.; en=0.
                for q,l_ in X_:
                    top=(min(q['te'],max(m_['t1'] for m_ in l_))-q['t'])/44100; e_=min((l_[i_]['t1']-q['t'])/44100,top); good+=max(0,e_-mn-.03); bad_+=max(0,top-max(e_,mn+.03)); en=max(en,e_)
                ends[id(n)]=en; (held if good>bad_ and one_(n)['lp'] else short).append(n)
        else:
            for n in ex['ns']: (held if (n['t1']-ex['t'])/44100>.8*dur and one_(n)['lp'] else short).append(n)
        def end(n):                                  # when a short note is over (or 24 dB under the mix)
            x=st[n['ch']][ex['t']:ex['t']+int(44100*.3)]; h=441; e=np.array([rms(x[i:i+h]) for i in range(0,len(x)-h,h)]); m_=rms(sum(st[q['ch']][ex['t']:ex['t']+4410] for q in ex['ns'])); k=np.where(e>m_*10**(-o.get('tail',24)/20))[0]; return min((ends[id(n)] if o.get('alluse') and uses else (n['t1']-ex['t'])/44100)+.01,(k[-1]+1)*.01 if len(k) else 0)
        A=max([mn]+[end(n) for n in short]); A=min(A,o.get('amax',.15)); looped=bool(held) and dur>A+o.get('lgap',.08); R=4; F=fs*R
        ll=0
        if looped:
            best=None; top=max(st_['v'] for st_ in [dict(v=1)])
            for q in range(int(o['lmin']*fs)//2*2,int(o['lmax']*fs)//2*2+2,2):
                c=[abs(1200*np.log2(max(1,round(n['hz']*ml(n)*q/fs))/(n['hz']*ml(n)*q/fs))) for n in held]; v_=max(c)+o.get('lcost',60)*q/fs
                if best is None or v_<best[0]: best=(v_,q,max(c))
            ll=best[1]; LOOPS.append((best[2],ll/fs,A,len(short)))
        A=int(A*fs)//2*2; m=(A+ll if looped else int(min(need,1.5)*fs)); t=np.arange(m*R)/F; y=np.zeros(m*R); z=np.zeros(m*R)
        for n in ex['ns']:
            s_=one_(n); t0_=max(0,ex['t']-n.get('on',n['t0']))/44100; rt_=s_['fs']*2**((semi(n)-s_['semi'])/12); t_=t0_+t; pos=t_*rt_; L=len(s_['z']); zz=s_['z']
            def at(pos,cyc):
                ix=pos.astype(int); f_=pos-np.floor(pos)
                if cyc: i0=s_['A']+(ix-s_['A'])%s_['P']; i1=s_['A']+(ix+1-s_['A'])%s_['P']; return zz[i0]+(zz[i1]-zz[i0])*f_
                if s_['lp']: i0=np.where(ix<L,ix,s_['A']+(ix-s_['A'])%s_['P']); i1=np.where(i0+1<L,i0+1,s_['A']); return zz[i0]+(zz[i1]-zz[i0])*f_
                return np.where(ix<L-1,zz[np.minimum(ix,L-1)]*(1-f_)+zz[np.minimum(ix+1,L-1)]*f_,0)
            a=at(pos,0); ev=np.where(pos<s_['A'],1,s_['e'][np.minimum((t_*100).astype(int),len(s_['e'])-1)]) if s_['lp'] else np.ones(len(t))
            w=int(.06*F); g=rms(st[n['ch']][ex['t']:ex['t']+2646])/(rms((a*ev)[:w])+1e-9); off=ends[id(n)] if o.get('alluse') and uses else (n['t1']-ex['t'])/44100; k_=np.clip(1-(t-off)/.015,0,1)
            if looped and n in short: k_=k_*np.clip((A/fs-t)/.012,0,1)
            y+=a*ev*g*k_
            if looped and n in held:
                hz=rt_/s_['P']; hz2=max(1,round(hz*ll/fs))/(ll/fs); pa=(t0_+A/fs)*rt_; z+=at(s_['A']+(pa-s_['A']+(t-A/fs)*hz2*s_['P'])%s_['P'],1)*g*ev[min(A*R,len(ev)-1)]
        if looped:
            w=int(.015*F); r_=np.clip((np.arange(m*R)-(A*R-w))/w,0,1); y=y*(1-r_)+z*r_; y=np.r_[y,np.tile(y[A*R:],4)]        # the filter sees the loop go round
        y=resample_poly(y,1,R)[:m]
        if looped: y_=resample_poly(np.tile(z[A*R:],6),1,R); y[A:]=y_[2*ll:3*ll]
        return y,((A,ll) if looped else (0,0))
    ml=lambda n:1 if n['patch'][0]&15 else .5
    if o.get('plan'): return snd,allv,row,s0,tot,st,log
    for v in snd:
        own=[e for e in v if 'forced' not in e]; ln=lambda e:min(e['te']-e['t'],int(1.5*44100),max(n['t1'] for n in e['ns'])-e['t'] if o.get('sounding') else 10**9)     # sounding: the note that lasts, not the one with a long silence after it
        ex=max(own,key=lambda e:(ln(e)//2000,e['root'])); hi=max(e['root'] for e in v); up=2**((hi-ex['root'])/12)
        x=ex['mix'][ex['t']:ex['te']].copy(); need=max(e['te']-e['t'] for e in v)
        bw=bandw(x[:22050],o['keep']); fs=min(max(bw*2.3,o['fmin']/up),o['fmax']/up)
        exact=ex['n']>1 and any((n['ch'],n['patch'][0]) in o.get('exact',()) for n in ex['ns'])     # voices whose mix is taken from the chip, at a rate of its own
        if exact: fs=min(max(bw*2.3,o['exfs']/up),o['exfs']/up)
        single=ex['n']==1; P=0
        if single:
            hz=ex['hz']*ex['mul']; P=max(8,int(round(fs/hz/2))*2); fs=P*hz
        mov=o.get('rt') and need/44100>=o.get('apmin',0) and any(n['patch'][0] in o.get('attp',{}) for n in ex['ns'])     # one cycle cannot hold a timbre that moves: that mix comes from the chip
        if o.get('rt') and not single and not mov and not exact: fs=min(fs,o['fmix']); m=int(len(x)/44100*fs); y=synth(ex,fs,min(m,int(fs*1.5))); MIXB.append((len(snd),ex['n']))
        else: y,_=rs(x,int(round(fs)))
        fs_=fs
        e20=envl(y,int(fs/100)+1,int(max(fs/50,P or fs/25))); pk=e20.max()+1e-9; over=np.where(e20>pk*10**(-o['floor']/20))[0]; L=min(len(y),(over[-1]+3)*(int(fs/100)+1))
        A=int(o['att']*fs*(1 if single else o['chatt'])); loop=(0,0)
        ap=[o['attp'][n['patch'][0]] for n in ex['ns'] if n['patch'][0] in o.get('attp',{})]     # instruments whose timbre moves: a longer attack
        if ap and (mov or not o.get('rt')) and need/44100>=o.get('apmin',0): A=max(A,min(int(max(ap)*fs),int(need/44100*fs*.8)))
        if ex['n']>=o.get('whole',99): A=len(y)         # a chord whose timbre moves: kept whole, no loop
        lx=o.get('lpx') and o.get('rt') and not single and not mov and not exact
        if lx:
            y,loop=mixloop(ex,fs,need/44100,v); A,ll=loop
            if not ll:                                  # nothing goes on: up to where it can be heard
                q_=envl(y,int(fs/100)+1,int(fs/50)); q_=np.where(q_>q_.max()*10**(-o['floor']/20))[0]; y=y[:min(len(y),(q_[-1]+3)*(int(fs/100)+1))]
        elif L>A+fs*0.1:
            h=max(P,int(fs/40)); ev=np.sqrt(np.convolve(y*y,np.ones(h)/h,'same'))+pk*1e-3
            z=y.copy(); z[A:]=y[A:]*(ev[A]/ev[A:])            # the fall is the volume's job
            if o['late'] and L>A*1.5:                         # the loop from later on, where the timbre has settled
                w=int(fs*.025); T=min(int(A+(need/44100*fs*.5-A)*o['late']),len(z)-int(fs*.25)-w); rng=int(P if single else fs*.05)
                if T>A+rng:
                    q=z[A-w:A]; b=max(range(T,T+rng),key=lambda k:float(np.dot(q,z[k-w:k]))/(np.linalg.norm(z[k-w:k])+1e-9)); r_=np.linspace(0,1,w,endpoint=False)
                    z=np.r_[z[:A-w],z[A-w:A]*(1-r_)+z[b-w:b]*r_,z[b:]]
            cand=[]; lo=P if single else int(o['lmin']*fs); hi_=min(int((o['lmax'] if not single else .0)*fs) or P,len(z)-A-8); w=max(16,int((P/2 if single else fs*0.012)))
            for ll in (range(P,P+1) if single else range(lo,hi_,1)):
                if A+ll+w>len(z) or A<w: continue
                a=z[A-w:A+w]; b=z[A+ll-w:A+ll+w]; cand.append((float(np.dot(a,b)/(np.linalg.norm(a)*np.linalg.norm(b)+1e-9))-0.1*ll/max(hi_,1),ll))
            if cand and max(cand)[0]>(.5 if single else .3):
                c,ll=max(cand); ll&=~1; A&=~1
                r_=np.linspace(0,1,w,endpoint=False); z[A+ll-w:A+ll]=z[A+ll-w:A+ll]*(1-r_)+z[A-w:A]*r_
                y=z[:A+ll]; loop=(A,ll)
            else: L=min(L,int(o['shot']*fs)); y=y[:L]
        else: y=y[:L]
        if o.get('quietend') and loop[1]:              # a loop lost in the 8 bit rounding is noise, not a held note: the sound ends there
            q_=envl(y,int(fs/100)+1,int(fs/50)); lv_=rms(y[loop[0]:loop[0]+loop[1]])
            if lv_<q_.max()*10**(-o.get('lfloor',22)/20) and lv_<np.abs(y).max()*3/127:
                loop=(0,0); q_=np.where(q_>q_.max()*10**(-30/20))[0]; y=y[:min(len(y),(q_[-1]+2)*(int(fs/100)+1))]
        if not loop[1]:
            y=y[:len(y)&~1]; k=min(len(y)//4,int(fs*(.002 if ex['n']>=o.get('whole',99) and any(n['t1']>ex['te']+900 for n in ex['ns']) else .02))); y=y.copy(); y[-k:]*=np.linspace(1,0,k) if k else 1
        else: y=y[:A+ll]
        if o.get('emph'):
            d=len(y); ls,ll_=loop; z=np.r_[y,np.tile(y[ls:ls+ll_],max(1,int(400//max(ll_,1))+1))[:400] if ll_ else np.zeros(400)]; F_=np.fft.rfft(np.r_[z[:200][::-1]*0,z]); fr_=np.fft.rfftfreq(len(z)+200,1/fs_)*(2**((hi-ex['root'])/12)); F_*=np.minimum(np.sqrt(1+(fr_/4421)**2),10**(o['emph']/20)); z=np.fft.irfft(F_,len(z)+200)[200:]; y=z[:d].copy()
            if ll_:                                      # the loop, filtered as it repeats
                w=min(ll_//4,24); r_=np.linspace(0,1,w,endpoint=False); y[ls+ll_-w:ls+ll_]=y[ls+ll_-w:ls+ll_]*(1-r_)+y[ls-w:ls]*r_ if ls>=w else y[ls+ll_-w:ls+ll_]
        amp=np.abs(y).max()+1e-9
        allv.append(dict(v=v,ex=ex,y=y,fs=fs_,loop=loop,amp=amp,hi=hi))
    # levels: what the volume column must do on every row
    need=[]
    ev_at={g:sorted([(e['r'],i,e) for i,a in enumerate(allv) for e in a['v'] if e['g']==g],key=lambda q:q[0]) for g in range(len(groups))}
    win=int(min(row,44100*.045))
    curves={}
    for g in ev_at:
        for j,(r,i,e) in enumerate(ev_at[g]):
            a=allv[i]; r2=ev_at[g][j+1][0] if j+1<len(ev_at[g]) else rows; ratio=2**((e['root']-a['ex']['root'])/12); fp=a['fs']*ratio
            x=e['mix'][e['t']:e['te']]; y=a['y']/a['amp']; A,ll=a['loop']; v=[]
            for k in range(r2-r):
                p=int(k*row); t=rms(x[p:p+win]) if p<len(x) else 0
                u=int(p/44100*fp); m=int(win/44100*fp)+1; ix=np.arange(u,u+m)
                if ll: ix=np.where(ix<A+ll,ix,A+(ix-A)%ll); sy=rms(y[ix])
                else: ix=ix[ix<len(y)]; sy=rms(y[ix])*math.sqrt(len(ix)/m) if len(ix) else 0
                v.append(t/sy if sy>.03 else (v[-1] if v and t>30*1e-3 else 0))
            if o.get('keyoff'):                          # all its notes let go: the sound ends there, it does not trail
                off=max(n['t1'] for n in e['ns'])-e['t']
                for k in range(1,len(v)):
                    if k*row>=off-row*.3:
                        q_=int(off); a_=rms(x[max(0,q_-1800):q_]); z_=rms(x[q_+1800:q_+3600])
                        if z_<a_*.2: e['cut']=k; v[k]=v[k-1]*.07; v[k+1:]=[0.]*(len(v)-k-1)
                        break
            if o.get('quietend'):                        # once its notes are let go the sound only falls, as the chip's does, down to nothing
                off=max(n['t1'] for n in e['ns'])-e['t']; T_=[rms(x[int(k*row):int(k*row)+win]) if int(k*row)<len(x) else 0 for k in range(len(v))]; top=max(T_+[1e-9])
                for k in range(1,len(v)):
                    if k*row>=off-row*.3:
                        v[k]=min(v[k],v[k-1])
                        if T_[k]<top*10**(-o.get('tfloor',30)/20): v[k:]=[0.]*(len(v)-k); break
            curves[(g,j)]=v; a.setdefault('mx',0); a['mx']=max(a['mx'],v[0])
    for (g,j),v in curves.items():                    # balance asked for, dB by column
        k_=10**(o.get('bal',{}).get(ev_at[g][j][2]['ns'][0]['ch'],0)/20); curves[(g,j)]=[q*k_ for q in v]
    for g in ev_at:
        for j,(r_,i,e) in enumerate(ev_at[g]): allv[i]['mx']=0
    for g in ev_at:
        for j,(r_,i,e) in enumerate(ev_at[g]): allv[i]['mx']=max(allv[i]['mx'],curves[(g,j)][0])
    G=64/max(a['mx'] for a in allv)
    SINGLES.clear(); SINGLES.update(SG); SINGLES['allv']=allv
    for n in N: one_(n)
    SINGLES.update(SG)
    bad=0
    for a in allv:
        for e in a['v']:
            d_=e['root']-a['ex']['root']; bad+=[(p+d_,q) for p,q in a['ex']['pit']]!=e['pit']
    log.append(f'note con altezza o strumento sbagliati: {bad} su {sum(len(a["v"]) for a in allv)}')
    for a in allv: a['sc']=min(1,max(a['mx']*G/64,o['quiet']))          # quiet sounds are a little lower in the sample, so the column keeps its steps
    out=open(W+f'm{code}.txt','w'); print('T',len(groups),int(round(bpm*100)),tpl,rows,file=out)
    for i,a in enumerate(allv,1):
        y=np.clip(np.round(a['y']/a['amp']*127*a['sc']),-128,127).astype('i1'); a['bytes']=len(y); total+=len(y)
        # plays at fs with the root note: base note placed so that every event fits 1..96
        fn=W+f'm{code}_{i}.raw'; open(fn,'wb').write(y.tobytes()); lo=min(e['root'] for e in a['v']); a['note']=max(25,14+a['ex']['root']-lo)
        print('I',i,fn,int(round(a['fs']*2**(-(a['note']-13)/12))) ,*a['loop'],f"g{a['v'][0]['g']+1}v{a['ex']['n']}x{len(a['v'])}",file=out)
    nfx=0; ndl=0; dv={}
    for g in ev_at:
        for j,(r,i,e) in enumerate(ev_at[g]): dv.setdefault(i,collections.Counter())[int(round(min(64,curves[(g,j)][0]*G/allv[i]['sc'])))]+=1
    for g in ev_at:
        for j,(r,i,e) in enumerate(ev_at[g]):
            a=allv[i]; v=[min(64,q*G/a['sc']) for q in curves[(g,j)]]; cur=int(round(v[0])); r2=r+len(v)
            for k in range(len(v)):
                if r+k>=rows: break
                fx=[0,0];vol=-1; tv=v[k]; nx=v[k+1] if k+1<len(v) else tv*.8
                if o['onefx']:                                  # ProTracker: one effect on a cell; the slide ends where the next row starts
                    n_=tpl-1
                    if k==0:
                        vol=cur; df=dv[i].most_common(1)[0][0]; sl=min(15,int(round((df-nx)/n_)))
                        if cur!=df and sl>0 and abs(cur-df)<=2+abs(cur-nx)*.6: vol=cur=df          # the fall matters more than the exact start
                        if cur==df and abs(cur-nx)>=n_*.6:
                            sl=int(round((cur-nx)/n_)); fx=[0x0D,min(15,sl)] if sl>0 else [0x0D,min(15,-sl)<<4] if sl<0 else [0,0]; cur=min(64,max(0,cur-max(-15,min(15,sl))*n_))
                    else:
                        sl=max(-15,min(15,int(round((cur-nx)/n_)))); end=min(64,max(0,cur-sl*n_))
                        if abs(cur-tv)>max(4,tv*.35) and abs(cur-tv)>abs(tv-nx): cur=int(round(tv)); vol=cur     # far off: set it
                        elif sl and abs(end-nx)<abs(cur-nx): fx=[0x0D,sl if sl>0 else (-sl)<<4]; cur=end
                        elif abs(cur-nx)>max(1.5,nx*.2): cur=int(round((tv+nx)/2)); vol=cur
                    if k==0: print('C',r,g,a['note']+e['root']-a['ex']['root'],i+1,vol,*fx,0,0,file=out)
                    elif vol>=0 or fx[0]: print('C',r+k,g,0,0,vol,*fx,0,0,file=out)
                    continue
                if e.get('cut')==k+1: nx=tv             # no slide towards the cut
                if e.get('cut')==k: cur=int(round(tv)); vol=cur
                if k and abs(cur-tv)>max(1.5,tv*.15): cur=int(round(tv)); vol=cur
                if k and o.get('quietend') and tv<.5 and cur>0: cur=0; vol=0     # all the way to silence
                if k==0: vol=cur
                d=cur-nx
                if tpl>1 and d>=(tpl-1)*.6 and cur>0: s=min(15,int(round(d/(tpl-1)))); fx=[0x0D,s]; cur2=max(0,cur-s*(tpl-1))
                else: cur2=cur
                if e.get('cut')==k and cur: fx=[0x0D,min(15,max(2,cur))]; cur2=0
                if k==0:
                    d_=int(round((e['t']-s0-r*row)/(row/tpl))) if o.get('groove',1) else 0; rr_=r      # off the row: note delay, from the row before if it comes early
                    if d_<0: rr_,d_=(r-1,tpl+d_) if r>0 and (j==0 or ev_at[g][j-1][0]<r-1) else (r,0)
                    if d_: ndl+=1
                    print('C',rr_,g,a['note']+e['root']-a['ex']['root'],i+1,vol,*(fx if rr_==r else [0,0]),31 if d_ else 0,d_*16,file=out)
                elif vol>=0 or fx[0]: print('C',r+k,g,0,0,vol,*fx,0,0,file=out); nfx+=1
                cur=cur2
    out.close()
    import split; log.append('note ritardate %d, righe %d -> %d'%((ndl,)+split.split(W+f'm{code}.txt')))
    sp.run([W+'mk',W+f'm{code}.txt',W+f'm{code}.ilmd'],check=True); b=sp.run([R,'bake',W+f'm{code}.ilmd',W+f'm{code}.ilb'],capture_output=True,text=True).stdout
    sz=os.path.getsize(W+f'm{code}.ilb'); log.append(f'suoni {len(allv)} (fusi {sum(a["ex"]["n"]>1 for a in allv)}), sample {total}, .ilb {sz}, G {G:.4f}')
    if o.get('v'): 
        for a in sorted(allv,key=lambda a:-a['bytes'])[:o['v']]: log.append(f"   {a['bytes']:6d} byte  canale {a['v'][0]['g']+1} voci {a['ex']['n']} usi {len(a['v'])} fs {a['fs']:.0f} loop {a['loop']}")
    sp.run([R,'a500',W+f'm{code}.ilb',W+f'm{code}.wav','0','60'],capture_output=True)
    log.append(sp.run(['python3','/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/mix.py',f'/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/o{code}.wav',W+f'm{code}.wav'],capture_output=True,text=True).stdout.strip())
    return sz,'\n'.join(log)
D=dict(span1=24,span=7,max=0,keep=.985,fmin=8000,fmax=27000,floor=36,att=.15,chatt=1.5,lmin=.06,lmax=.16,shot=.5,late=0.,dead=.1,lvq=8,lvm=9,age=0,budget=60000,nmax=60,onefx=0,fsp=12,quiet=.5,v=6)
if __name__=='__main__':
    o=dict(D); codes=[]
    for a in sys.argv[1:]:
        if '=' in a: k,v=a.split('='); o[k]=type(D[k])(float(v))
        else: codes.append(a)
    for c in codes: print('==',c); print(build(c,o)[1])
