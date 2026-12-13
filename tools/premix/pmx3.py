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
HERE='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
def build(code,o):
    f,tot,N=parse(code); st=stems(code,f,tot); row,tpl,groups=CFG[code]; row=o.get('row') or row; tpl=o.get('tpl') or tpl; groups=[list(g) for g in (o.get('groups') or groups)]
    lv=[rms(sum(st[c] for c in set(c if isinstance(c,int) else c[0] for c in g))) for g in groups]; 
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
    hm=lambda n:next((g for g,l in enumerate(groups) if (n['ch'],n['patch'][0]) in l),next((g for g,l in enumerate(groups) if n['ch'] in l),0))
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
    r=sp.run([HERE+'alloc',str(o['budget']),str(o['span']),str(o.get('nt',16)),str(o.get('beam',12)),str(o.get('swap',3))],input='\n'.join(inp),capture_output=True,text=True); log.append(r.stderr.strip())
    if r.returncode: raise RuntimeError(r.stderr)
    class Sub:
        def __init__(q,ns): q.ns=ns
        def __getitem__(q,sl):
            y=None
            for n in q.ns:
                z=st[n['ch']][sl].copy(); z[max(0,n['nx']-sl.start):]=0; y=z if y is None else y+z
            return y
    per=[[] for _ in range(4)]; used=collections.Counter()
    for l in r.stdout.split('\n'):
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
    allv=[]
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
            if e.get('fade') and o.get('fade',1):
                z=min(len(v)-1,max(1,int(round(44100*o.get('fadet',.12)/row))))
                for k in range(1,z+1): v[len(v)-k]*=(k-.5)/(z+.5)*.9+.05
            curves[(g,j)]=v; a.setdefault('mx',0); a['mx']=max(a['mx'],v[0])
    G=64/max(a['mx'] for a in allv)
    bad=0
    for a in allv:
        for e in a['v']:
            d_=e['root']-a['ex']['root']; bad+=[(p+d_,q,z_) for p,q,z_ in a['ex']['pit']]!=e['pit']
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
