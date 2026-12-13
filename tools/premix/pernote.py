"""Every second, every voice: how much of it is in a render (projection on the partials it alone has there), dB against the original's balance"""
import sys,collections,numpy as np
from pmx2p import parse,rd
import ver0 as V
def run(c,wavs):
    f,tot,N=parse(c); st=[rd(f's{c}_{k}.wav') for k in range(9)]; W=[V.rd(w)[0] for w in wavs]; o=V.rd(f'../abw/o{c}.wav')[0]; H=4096; w=np.hanning(H); L=min([59*44100]+[len(x) for x in W]); nf=(L-H)//2048
    P=lambda x:np.array([abs(np.fft.rfft(x[i*2048:i*2048+H]*w))**2 for i in range(nf)])
    S=[P(s) for s in st]; tt=sum(S); X=[P(np.r_[x[441:],np.zeros(441)]) for x in W]+[P(o)]; out=[]
    for x in X:
        r=np.full((9,60),np.nan)
        for k in range(9):
            m=S[k]>5*(tt-S[k]); m&=S[k]>S[k].max()*1e-5
            for s in range(59):
                a=int(s*44100/2048); b=int((s+1)*44100/2048); q=m[a:b]
                if q.sum()>=6: r[k,s]=10*np.log10((x[a:b][q].sum()+1)/(S[k][a:b][q].sum()+1))
        out.append(r-np.nanmedian(r))
    lv=np.array([[10*np.log10(S[k][int(s*21.53):int((s+1)*21.53)].sum()+1) for s in range(59)] for k in range(9)])
    for k in range(9):
        if np.isfinite(out[0][k]).sum()==0: continue
        print('canale',k,'livello medio %.0f'%np.nanmedian(lv[k]))
        for n,r in zip([w.split('/')[-1][:14] for w in wavs]+['originale'],out): print('  %-14s'%n,' '.join('  .' if not np.isfinite(v) else '%3d'%round(v) for v in r[k,:59]))
run(sys.argv[1],sys.argv[2:])
