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
    allv=[]
    if o.get('plan'): return snd,allv,row,s0,tot,st,log
    for v in snd:
        own=[e for e in v if 'forced' not in e]; ln=lambda e:min(e['te']-e['t'],int(1.5*44100))
        ex=max(own,key=lambda e:(ln(e)//2000,e['root'])); hi=max(e['root'] for e in v); up=2**((hi-ex['root'])/12)
        x=ex['mix'][ex['t']:ex['te']].copy(); need=max(e['te']-e['t'] for e in v)
        bw=bandw(x[:22050],o['keep']); fs=min(max(bw*2.3,o['fmin']/up),o['fmax']/up)
        single=ex['n']==1; P=0
        if single:
            hz=ex['hz']*ex['mul']; P=max(8,int(round(fs/hz/2))*2); fs=P*hz
        y,_=rs(x,int(round(fs))); fs_=fs
        e20=envl(y,int(fs/100)+1,int(max(fs/50,P or fs/25))); pk=e20.max()+1e-9; over=np.where(e20>pk*10**(-o['floor']/20))[0]; L=min(len(y),(over[-1]+3)*(int(fs/100)+1))
        A=int(o['att']*fs*(1 if single else o['chatt'])); loop=(0,0)
        if L>A+fs*0.1:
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
        if not loop[1]:
            y=y[:len(y)&~1]; k=min(len(y)//4,int(fs*.02)); y=y.copy(); y[-k:]*=np.linspace(1,0,k) if k else 1
        else: y=y[:A+ll]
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
            curves[(g,j)]=v; a.setdefault('mx',0); a['mx']=max(a['mx'],v[0])
    G=64/max(a['mx'] for a in allv)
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
    nfx=0; dv={}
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
                if k and abs(cur-tv)>max(1.5,tv*.15): cur=int(round(tv)); vol=cur
                if k==0: vol=cur
                d=cur-nx
                if tpl>1 and d>=(tpl-1)*.6 and cur>0: s=min(15,int(round(d/(tpl-1)))); fx=[0x0D,s]; cur2=max(0,cur-s*(tpl-1))
                else: cur2=cur
                if k==0: print('C',r,g,a['note']+e['root']-a['ex']['root'],i+1,vol,*fx,0,0,file=out)
                elif vol>=0 or fx[0]: print('C',r+k,g,0,0,vol,*fx,0,0,file=out); nfx+=1
                cur=cur2
    out.close()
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
