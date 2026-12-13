"""Distance from the original in four bands (dB of the error of the magnitudes against the signal, lower is better). bands.py code basschannel bassdB wav..."""
import sys,wave,numpy as np
from pmx2p import rd
from scipy.signal import stft
def wv(p): w=wave.open(p); x=np.frombuffer(w.readframes(60*44100),'<i2').reshape(-1,w.getnchannels()).astype(float); return x.mean(1)
def sp(x): f,t,Z=stft(x,44100,nperseg=2048,noverlap=2048-512); return f,abs(Z)
def main(c,ch,db,ws):
    import os
    r=sum(rd(f's{c}_{k}.wav')[:60*44100]*(10**(db/20) if k==ch else 1) for k in range(9) if os.path.exists(f's{c}_{k}.wav')); env=lambda x:np.sqrt((x[:len(x)//441*441].reshape(-1,441)**2).mean(1)); f,R=sp(r); er=env(r)
    for p in ws:
        x=wv(p); n=min(len(x),len(r)); e=env(x); L=max(range(-30,31),key=lambda q:np.dot(np.diff(er)[100:4000],np.diff(e)[100+q:4000+q])); x=np.roll(x,-L*441); _,X=sp(x[:n]); Q=R[:,:X.shape[1]]; X=X[:,:Q.shape[1]]; out=[]
        g=(X*Q).sum()/(X*X).sum()
        for a,b in ((50,300),(300,1000),(1000,3000),(3000,9000)):
            m=(f>=a)&(f<b); out.append(10*np.log10(((X[m]*g-Q[m])**2).sum()/(Q[m]**2).sum()))
        print('%-22s'%p.split('/')[0],' '.join('%6.1f'%v for v in out))
if __name__=='__main__': main(sys.argv[1],int(sys.argv[2]),float(sys.argv[3]),sys.argv[4:])
