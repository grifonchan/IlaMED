import numpy as np,wave,sys
from pmx2p import rd,parse
f,tot,N=parse('22'); st=sum(rd(f's22_{k}.wav') for k in(1,2,6,7)); ns=sorted((n for n in N if n['ch']==1 and n['t0']<58*44100),key=lambda n:n['t0'])
def left(p): w=wave.open(p); return np.frombuffer(w.readframes(60*44100),'<i2').reshape(-1,2).astype(float)[:,0]
X={'originale':st,**{p[:8]:left(p) for p in sys.argv[1:]}}; H=1764; w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100); m=(fr>150)&(fr<4000)
for lo,hi,z in((.15,.25,9),(.7,.9,24)):
    v=[n for n in ns if lo<(n['t1']-n['t0'])/44100<hi][:20]
    for k,x in X.items():
        S=np.array([sum(abs(np.fft.rfft(x[n['t0']+i*H:n['t0']+i*H+H]*w))**2 for n in v)[m] for i in range(z)]); L=10*np.log10(S.sum(1)+1); print('%-10s'%k,' '.join('%4.0f'%q for q in L-L.max())); print(' '*10,' '.join('%4.0f'%q for q in (S*fr[m]).sum(1)/S.sum(1)))
