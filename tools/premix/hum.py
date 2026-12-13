"""Where a channel goes on sounding and the original is silent: level every 0.1 s of the original, of its voices and of each Paula channel. hum.py code dir_with_c0..c3.wav [seconds]"""
import sys,numpy as np,wave,ver0 as V
from pmx2p import rd
c,d=sys.argv[1:3]; S=int(sys.argv[3]) if len(sys.argv)>3 else 12
def wv(p): w=wave.open(p); return np.frombuffer(w.readframes(S*44100),'<i2').reshape(-1,2).astype(float).sum(1)
o=V.rd(f'../abw/o{c}.wav')[0]; X={'orig':o if o.ndim==1 else o.mean(1)}; X.update({f'can{k}':wv(f'{d}/c{k}.wav') for k in range(4)})
db=lambda v:20*np.log10(v.std()+1e-2) if len(v) else -40
for a in range(0,S,3):
    print('s    ',' '.join('%4.1f'%(a+i*.1) for i in range(30)))
    for k,x in X.items(): print('%-5s'%k,' '.join('%4.0f'%db(x[int((a+i*.1)*44100):int((a+i*.1+.1)*44100)]) for i in range(30)))
