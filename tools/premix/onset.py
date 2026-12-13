"""The mixes themselves against the chip: level by band in the first 60 ms (percussion) and at 120-200 ms (chord alone). onset.py code "dict(...)" """
import sys,contextlib,io,numpy as np,rt,pmx2p as P
from pmx2p import rd
from scipy.signal import resample_poly,resample
with contextlib.redirect_stdout(io.StringIO()): rt.go(sys.argv[1],'lp',**eval(sys.argv[2]))
st={k:rd(f's{sys.argv[1]}_{k}.wav') for k in range(8)}; B=((100,400),(400,1000),(1000,2200),(2200,4500),(4500,6500))
def sp(x,fs):
    s=abs(np.fft.rfft(x*np.hanning(len(x))))**2/len(x)/fs; f=np.fft.rfftfreq(len(x),1/fs); return np.array([s[(f>=a)&(f<b)].sum() for a,b in B])*1.
T=[np.zeros((2,5)),np.zeros((2,5))]
for a in P.SINGLES['allv']:
    ex=a['ex']
    if ex['n']<3 or not any(n['ch']==3 for n in ex['ns']): continue
    fs=a['fs']; y=a['y'].copy(); A,ll=a['loop']
    if ll: y=np.r_[y,np.tile(y[A:A+ll],8)]
    o=sum(st[n['ch']][ex['t']:ex['t']+15000] for n in ex['ns']); k=np.dot(sp(y[:int(.2*fs)] if len(y)>.2*fs else y,fs)[:3],[1,1,1]); q=np.dot(sp(o[:int(min(.2,len(y)/fs)*44100)],44100)[:3],[1,1,1]); y=y*np.sqrt(q/k); W=len(a['v'])
    for z,(u,v) in enumerate(((0,.05),(.14,.22))):
        if len(y)>=v*fs: T[z][0]+=W*sp(y[int(u*fs):int(v*fs)],fs); T[z][1]+=W*sp(o[int(u*44100):int(v*44100)],44100)
for z,n in enumerate(('attacco 0-50 ms','tenuta 140-220 ms')): print(n,' '.join('%6.1f'%v for v in 10*np.log10(T[z][0]/T[z][1])))
