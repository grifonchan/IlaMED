"""Where the notes fall against the original, ms: the notes on the row and those off it"""
import numpy as np,sys,ver0 as V
from pmx2p import parse
from scipy.signal import butter,sosfilt
import t6; from pmx import CFG
def env(x): h=44; e=np.sqrt((sosfilt(butter(2,500,'hp',fs=44100,output='sos'),x)[:len(x)//h*h].reshape(-1,h)**2).mean(1)); return np.convolve(e,np.ones(3)/3,'same')
for c in sys.argv[1].split(','):
    f,tot,N=parse(c); o=t6.O[c]; row=o.get('row') or CFG[c][0]; t0=np.array([n['t0'] for n in N]); best=min((( lambda ph:(np.abs((t0-ph+rr/2)%rr-rr/2).mean(),rr,ph))(np.angle(np.exp(2j*np.pi*t0/rr).sum())/(2*np.pi)*rr) for rr in np.arange(row*.988,row*1.012,row*2e-5)),key=lambda q:q[0]); _,row,ph=best
    E=env(V.rd(f'../abw/o{c}.wav')[0]); on=sorted(set(int(n['t0']) for n in N if n['t0']<58*44100)); ev=[t for i,t in enumerate(on) if i==0 or t-on[i-1]>2500]
    for d in sys.argv[2:]:
        X=env(V.rd(f'{d}_{c}/m{c}.wav')[0]); A=[];Bb=[]
        for t in ev:
            i=t//44; a=np.maximum(0,np.diff(E[max(0,i-15):i+50])); 
            if i<60 or i+110>len(X) or a.max()<E.mean()*.15: continue
            q=[np.corrcoef(a,np.maximum(0,np.diff(X[i-15+k:i+50+k])))[0,1] for k in range(-40,41)]; m=int(np.nanargmax(q))
            if q[m]<.6: continue
            off=((t-ph+row/2)%row-row/2)/44.1; (A if abs(off)<8 else Bb).append(m-40)
        z=np.median(A); print(c,d,f'in griglia {len(A)}: errore medio {np.abs(np.array(A)-z).mean():.1f} ms;  fuori griglia {len(Bb)}: {np.abs(np.array(Bb)-z).mean():.1f} ms')
