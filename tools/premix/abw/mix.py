# whole-mix distance from the original: aligned spectrogram, dB error where either is audible
import sys,wave,numpy as np
def rd(p):
    w=wave.open(p); x=np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).mean(1).astype(float); return x/(np.sqrt((x**2).mean())+1e-9)
N=2048;H=512;f=np.fft.rfftfreq(N,1/44100)
edges=50*2**(np.arange(0,8.6,1/6)); 
def spec(x):
    i=np.arange(0,len(x)-N,H)[:,None]+np.arange(N); S=np.abs(np.fft.rfft(x[i]*np.hanning(N)))**2
    c=np.cumsum(np.c_[np.zeros(len(S)),S],1); a=np.searchsorted(f,edges); 
    return np.array([c[:,max(q,p+1)]-c[:,p] for p,q in zip(a[:-1],a[1:])]).T
def db(S,fl): return 10*np.log10(S+fl)
o=spec(rd(sys.argv[1])); fl=o.sum(1).mean()*1e-5; O=db(o,fl)
hi=edges[:-1]>4000
for p in sys.argv[2:]:
    A=db(spec(rd(p)),fl); best=None
    for off in range(-40,41):
        a=max(0,off); b=max(0,-off); n=min(len(O)-a,len(A)-b,2400)
        if n<800: continue
        d=A[b:b+n]-O[a:a+n]; e=np.abs(d).mean()
        if best is None or e<best[0]: best=(e,off,d,O[a:a+n],A[b:b+n])
    e,off,d,oo,aa=best
    pk=np.maximum(oo.max(1),oo.max()-35)[:,None]; m=(np.maximum(oo,aa)>pk-40).astype(float)      # what is heard
    W=lambda q,c=slice(None):(q[:,c]*m[:,c]).sum()/max(m[:,c].sum(),1)
    lo=edges[:-1]<500; mi=~lo&~hi
    print('%-18s udibile %.2f (bassi %.2f medi %.2f alti %.2f) in piu %.2f in meno %.2f | alti + %.2f - %.2f | tutto %.2f'%(p.split('/')[-1],W(abs(d)),W(abs(d),lo),W(abs(d),mi),W(abs(d),hi),W(np.clip(d,0,None)),W(np.clip(-d,0,None)),W(np.clip(d,0,None),hi),W(np.clip(-d,0,None),hi),e))
