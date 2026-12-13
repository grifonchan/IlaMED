"""Harmonics of the high melody of level 4 (voices 3 and 4 in unison) against the original, dB"""
import numpy as np,wave,sys
from vgmn import parse
from pmx2p import rd
f,tot,N=parse('24'); st=[rd(f's24_{k}.wav')[:60*44100] for k in range(8)]
def wv(p): w=wave.open(p); return np.frombuffer(w.readframes(60*44100),'<i2').reshape(-1,2).astype(float).mean(1)
ref=sum(st[k]*(10**(-7/20) if k==6 else 1) for k in range(8)); H=22050; w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100)
V=[n for n in N if n['ch']==4 and n['patch'][0]==113 and n['t1']-n['t0']>.45*44100 and n['t0']<57*44100]
def en(x,n,h): s=abs(np.fft.rfft(x[n['t0']+1500:n['t0']+1500+H]*w))**2; return s[(fr>n['hz']*h-9)&(fr<n['hz']*h+9)].sum()+1
for p in sys.argv[1:]:
    x=wv(p); g=(np.std(ref)/np.std(x))**2; print('%-8s'%p.split('/')[0],len(V),'note; armoniche 1-6: media dB', ' '.join('%6.1f'%(10*np.log10(sum(en(x,n,h)*g for n in V)/sum(en(ref,n,h) for n in V))) for h in range(1,7)))
