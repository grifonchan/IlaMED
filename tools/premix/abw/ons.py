import sys,wave,numpy as np
def rd(p):
    w=wave.open(p);x=np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).mean(1).astype(float);return x/(np.sqrt((x**2).mean())+1e-9)
N=1024;H=256;f=np.fft.rfftfreq(N,1/44100)
bands=[(0,500),(500,2000),(2000,6000),(6000,14000),(14000,22000)]
R={}
for p in sys.argv[1:]:
    x=rd(p); i=np.arange(0,len(x)-N,H)[:,None]+np.arange(N); s=np.abs(np.fft.rfft(x[i]*np.hanning(N)))**2
    print(p.split('/')[-1]); 
    for a,b in bands:
        e=s[:,(f>=a)&(f<b)].sum(1); L=10*np.log10(e+e.mean()*1e-2); d=L[3:]-L[:-3]; on=[k for k in range(1,len(d)-1) if d[k]>6 and d[k]>=d[k-1] and d[k]>d[k+1]]
        print('   %5d-%5d livello %5.1f dB  attacchi %d'%(a,b,10*np.log10(e.mean()/s.sum(1).mean()+1e-12),len(on)),['%.2f'%(k*H/44100) for k in on[:8]])
