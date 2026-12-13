"""Every instrument of a song, harmonic by harmonic, against the original: timbre.py code basschannel bassdB wav... Only where the partial is mostly that voice's."""
import numpy as np,wave,sys,os,collections
from vgmn import parse
from pmx2p import rd
c,bc,bd=sys.argv[1],int(sys.argv[2]),float(sys.argv[3]); f,tot,N=parse(c); S=60*44100
st={k:rd(f's{c}_{k}.wav')[:S]*(10**(bd/20) if k==bc else 1) for k in range(9) if os.path.exists(f's{c}_{k}.wav')}; ref=sum(st.values())
def wv(p): w=wave.open(p); return np.frombuffer(w.readframes(S),'<i2').reshape(-1,w.getnchannels()).astype(float).mean(1)
env=lambda x:np.sqrt((x[:len(x)//441*441].reshape(-1,441)**2).mean(1)); er=env(ref); X={}
for p in sys.argv[4:]:
    x=wv(p); e=env(x); L=max(range(-30,31),key=lambda q:np.dot(np.diff(er)[100:4000],np.diff(e)[100+q:4000+q])); x=np.roll(x,-L*441)[:len(ref)]; X[p.split('/')[0]]=np.r_[x,np.zeros(len(ref)-len(x))]*np.std(ref)/np.std(x)
g=collections.defaultdict(list)
for n in N:
    if n['t0']<S-30000 and n['ch'] in st: g[(n['ch'],n['patch'][0])].append(n)
B=((0,400),(400,1000),(1000,2200),(2200,4500),(4500,9000))
for k,v in sorted(g.items()):
    print(k,len(v),'note, durata med %.2f, livello %.0f'%(np.median([n['t1']-n['t0'] for n in v])/44100,20*np.log10(np.mean([st[k[0]][n['t0']:n['t1']].std() for n in v])+1)))
    acc={p:np.zeros((5,2)) for p in X}; own=np.zeros(5); allb=np.zeros(5)
    for n in v:
        H=int(min(max(n['t1']-n['t0'],3500),13000)); w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100); sl=slice(n['t0'],n['t0']+H); A=abs(np.fft.rfft(st[k[0]][sl]*w))**2; R=abs(np.fft.rfft(ref[sl]*w))**2; O=abs(np.fft.rfft((ref-st[k[0]])[sl]*w))**2 if 0 else None
        rest=sum(abs(np.fft.rfft(st[q][sl]*w))**2 for q in st if q!=k[0]); m=(A>4*rest)&(A>A.max()*1e-5)
        for i,(a,b) in enumerate(B):
            q=m&(fr>=a)&(fr<b); r=(fr>=a)&(fr<b); own[i]+=A[q].sum(); allb[i]+=A[r].sum()
            for p,x in X.items(): acc[p][i]+=(abs(np.fft.rfft(x[sl]*w))**2)[q].sum(),A[q].sum()
    pk=allb.max()
    for p in X: print('   %-8s'%p,' '.join('%6.1f'%(10*np.log10((a+1)/(b+1))) if own[i]>.05*allb[i] and allb[i]>pk*1e-3 else '     .' for i,(a,b) in enumerate(acc[p])))
