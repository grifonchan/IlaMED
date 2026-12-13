"""Level 2 in steps, each with one more limit: 1 no vibrato, 2 a perfect A500 (four columns, 8 bits, its rate and filter, no loops)"""
import numpy as np,wave
from pmx2p import rd
from scipy.signal import lfilter,resample_poly
import listen as Li
st=[rd(f's22_{k}.wav')[:44100*60] for k in range(9)]; b=10**(-4/20)
def sv(p,l,r):
    m=max(abs(l).max(),abs(r).max()); x=np.stack([l,r],1)/m*30000; w=wave.open(p,'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100); w.writeframes(x.astype('<i2').tobytes()); w.close()
s=sum(st); sv('lad1.wav',s,s)
cols=[[0],[1,2,6,7],[3,4],[5]]; side=[1,0,1,0]; out=[np.zeros(44100*60),np.zeros(44100*60)]
for g,sd in zip(cols,side):
    x=sum(st[k]*(b if k==0 else 1) for k in g); y=resample_poly(x,1,2); m=abs(y).max(); env=np.repeat(np.maximum(np.sqrt((y[:len(y)//441*441].reshape(-1,441)**2).mean(1))*4,m*.02),441)[:len(y)]; env=np.r_[env,np.full(len(y)-len(env),m)]
    q=np.round(np.clip(y/env,-1,1)*127)/127*np.round(np.minimum(env/m,1)*64)/64*m; out[sd]+=np.repeat(q,2)[:len(out[sd])]
a=1-np.exp(-2*np.pi*4421/44100); out=[lfilter([a],[1,a-1],o) for o in out]; sv('lad2.wav',*out)
O=Li.O+'livello2_scala_'
for src,n in(('lad1.wav','1_senza_vibrato'),('lad2.wav','2_A500_ideale'),('l3_22/m22.wav','3_loop_lunghi'),('l4_22/m22.wav','4_loop_medi'),('l5_22/m22.wav','5_compatta')): print(n,Li.put(src,O+n+'.wav'))
