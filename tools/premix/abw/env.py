import sys,wave,numpy as np
def rd(p):
    w=wave.open(p); return np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).astype(float).sum(1)
def env(x,h=441): n=len(x)//h; return np.sqrt((x[:n*h].reshape(n,h)**2).mean(1))
a,b=env(rd(sys.argv[1])),env(rd(sys.argv[2])); b*=np.sqrt((a**2).mean()/((b**2).mean()+1e-9))
best=max(range(-40,41),key=lambda o:np.corrcoef(a[100:2000],b[100+o:2000+o])[0,1]); b=b[max(best,0):] if best>=0 else np.r_[np.zeros(-best),b]
print('off',best,'corr',np.corrcoef(a[:2000],b[:2000])[0,1]); s=int(sys.argv[3]) if len(sys.argv)>3 else 300
for i in range(s,s+int(sys.argv[4]) if len(sys.argv)>4 else s+100): print(i,'%6d %6d'%(a[i],b[i]))
