"""How loud each instrument is in a render against the original, followed on the partials of its own notes"""
import sys,collections,numpy as np,math
from pmx2p import parse,rd
import ver0 as V
def instr(c,wavs):
    f,tot,N=parse(c); st={k:rd(f's{c}_{k}.wav') for k in range(9)}; o=V.rd(f'../abw/o{c}.wav')[0]; R=collections.defaultdict(list); sm=sum(st.values())
    L=min(len(o),len(sm)); a=o[:L]; b=sm[:L]; g=np.dot(a,b)/np.dot(b,b); print('originale contro somma delle voci OPL: residuo %.1f dB, guadagno %.3f'%(10*np.log10(((a-g*b)**2).mean()/(a**2).mean()),g))
    W=[V.rd(w)[0] for w in wavs]; H=8192; w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100)
    def lag(x):                                        # where the render starts against the original
        n=44100*20; h=441; e=lambda y:np.diff(np.sqrt((y[:n//h*h].reshape(-1,h)**2).mean(1))); p,q=e(o),e(x); return max(range(-12,13),key=lambda k:np.dot(p[max(0,k):len(p)+min(0,k)],q[max(0,-k):len(q)-max(0,k)]))*h
    lg=[lag(x) for x in W]
    for n in N:
        if n['t0']>58*44100: continue
        p=n['t0']+300; S=[abs(np.fft.rfft(st[k][p:p+H]*w))**2 for k in range(9) if len(st[k])>=p+H]
        if len(S)<9: continue
        own=S[n['ch']]; oth=sum(S)-own; m=(own>9*oth)&(own>own.max()*.003)      # bins where this voice is nearly alone
        if m.sum()<2: continue
        m2=np.convolve(m,np.ones(3),'same')>0; e0=own[m].sum()
        R[(n['ch'],n['patch'][0])].append([e0]+[(abs(np.fft.rfft(x[p-l:p-l+H]*w))**2)[m2].sum() if 0<=p-l and len(x)>=p-l+H else np.nan for x,l in zip(W,lg)])
    return R,lg
if __name__=='__main__':
    c=sys.argv[1]; R,lg=instr(c,sys.argv[2:]); print('sfasamenti',lg); T_={}
    for k,v in R.items(): v=np.array(v); T_[k]=(len(v),10*np.log10(np.nanmean(v[:,0])),10*np.log10(np.nanmean(v[:,1:],0)/np.nanmean(v[:,0])),np.nanmedian(10*np.log10(v[:,1:]/v[:,:1]),0))
    ref=np.median([t[3] for t in T_.values()],0)
    for k,t in sorted(T_.items()): print(k,f'{t[0]:4d} note, livello {t[1]:.0f} dB; scarto (dB, media | mediana):',' '.join('%+5.1f|%+5.1f'%(a-r,b-r) for a,b,r in zip(t[2],t[3],ref)))
