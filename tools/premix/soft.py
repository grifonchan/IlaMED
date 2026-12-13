"""How soft the chords of level 2 are: rise and fall in 5 ms steps, dirt above 3 kHz, steps at the joins"""
import numpy as np,wave,sys
from pmx2p import rd,parse
from scipy.signal import butter,sosfiltfilt
f,tot,N=parse('22'); ST=[rd(f's22_{k}.wav')[:60*44100] for k in range(9)]; st=sum(ST[k] for k in(1,2,6,7)); ns=sorted((n for n in N if n['ch']==1 and n['t0']<38*44100),key=lambda n:n['t0'])
hat=[n['t0'] for n in N if n['ch']==5]
def left(p): w=wave.open(p); return np.frombuffer(w.readframes(60*44100),'<i2').reshape(-1,2).astype(float)[:,0]
X={'accordi orig.':st,'acc+piatto or.':st+ST[5],'ideale A500':left('lad2.wav'),**{p.split('/')[0]:left(p) for p in sys.argv[1:]}}
lo=butter(4,[150,2500],'bp',fs=44100,output='sos'); hi=butter(4,[3000,12000],'bp',fs=44100,output='sos'); h=220
def ev(x,sos): y=sosfiltfilt(sos,x); return np.sqrt((y[:len(y)//h*h].reshape(-1,h)**2).mean(1))
ref=ev(st,lo); sh=[n for n in ns if n['t1']-n['t0']<11000]; lg=[n for n in ns if n['t1']-n['t0']>30000]
for k,x in X.items():
    e=ev(x,lo); u=ev(x,hi); L=max(range(-12,13),key=lambda q:np.dot(np.diff(ref)[200:6000],np.diff(e)[200+q:6000+q]))
    g=np.median([e[n['t0']//h+L+12:n['t0']//h+L+36].mean() for n in sh]); fr=lambda v,a,b,y:' '.join('%4.0f'%(20*np.log10(np.mean([y[n[v]//h+L+i] for n in (sh+lg)])/g+1e-4)) for i in range(a,b))
    nohat=[n for n in sh+lg if min(abs(q-n['t0']) for q in hat)>3000]; hh=20*np.log10(np.mean([u[n['t0']//h+L+12:n['t0']//h+L+30].mean() for n in nohat])/g) if nohat else 0
    print('%-15s ritardo %+d ms\n   attacco'%(k,L*5),fr('t0',-2,12,e),'\n   rilascio',fr('t1',-2,16,e),'\n   acuti sopra 3 kHz %.0f dB'%hh, '; nel lungo',' '.join('%3.0f'%(20*np.log10(np.mean([u[n['t0']//h+L+i:n['t0']//h+L+i+10].mean() for n in lg])/g)) for i in range(0,160,10)))
