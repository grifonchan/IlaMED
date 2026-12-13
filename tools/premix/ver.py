import wave,numpy as np
from math import log2
M='/mnt/Giochi/AmigaShare/prova_premix_a500/mod/'
def rd(p):
    w=wave.open(p); x=np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).mean(1).astype(float); return x[:60*w.getframerate()],w.getframerate()
N=4096;H=1024;win=np.hanning(N)
def S(x): n=(len(x)-N)//H; return np.array([np.abs(np.fft.rfft(x[i*H:i*H+N]*win)) for i in range(n)])
f=np.fft.rfftfreq(N,1/44100)
def chroma(s):
    c=np.zeros((len(s),12)); 
    for k in range(int(100/f[1]),int(2500/f[1])): c[:,int(round(12*log2(f[k]/440)))%12]+=s[:,k]**2
    c=np.sqrt(c); return c/(np.linalg.norm(c,axis=1)[:,None]+1e-9)
def flux(s): d=np.diff(np.log1p(s[:,5:900]/ (s.mean()+1e-9)),axis=0); d=np.maximum(d,0).sum(1); return d-d.mean()
def al(a,b):                                   # lag by onset correlation
    m=min(len(a),len(b)); r=range(-40,41); return max((np.corrcoef(a[max(0,k):m+min(0,k)],b[max(0,-k):m-max(0,k)])[0,1],k) for k in r)
def rep(n,o,t):
    so,st=S(o),S(t); c,k=al(flux(so),flux(st)); a=so[max(0,k):]; b=st[max(0,-k):]; m=min(len(a),len(b)); a,b=a[:m],b[:m]
    ch=(chroma(a)*chroma(b)).sum(1); hi=lambda s:20*np.log10((s[:,f>4000]**2).sum()**.5/(s**2).sum()**.5)
    q=[ch[i*m//4:(i+1)*m//4].mean() for i in range(4)]
    fla=lambda s:np.exp(np.log(s[:,10:900]+1e-3).mean(1)).mean()/s[:,10:900].mean()
    print(f'  {n:22s} attacchi {c:.2f} (sfasamento {k*H/44.1:+.0f} ms)  armonia {ch.mean():.3f} per quarto {" ".join("%.2f"%v for v in q)}  >4 kHz {hi(a):.1f}/{hi(b):.1f} dB  rumorosita {fla(a):.2f}/{fla(b):.2f}')
for c,n,g in(('21','livello_1','livello1'),('22','livello_2','livello2'),('23','livello_3','livello3'),('24','livello_4','livello4'),('31','finale','finale')):
    o,_=rd(f'../abw/o{c}.wav'); print(n); rep('MOD OpenMPT',o,rd(f'ver/pocket_gal_{n}.wav')[0]); rep('MOD simulatore A500',o,rd(M+f'pocket_gal_{n}.wav')[0]); rep('ILBK premix',o,rd(M+f'../pocketgal_{g}.wav')[0])
    import glob
    for p in sorted(glob.glob(f'/mnt/Giochi/AmigaShare/prova_compatta_4/*{"inale" if c=="31" else "ivello*"+n[-1]}*75*.wav'))[:1]: rep('8 tracce 75 KB',o,rd(p)[0])
