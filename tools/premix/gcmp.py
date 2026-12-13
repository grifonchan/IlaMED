import sys,wave,numpy as np
S='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
def rd(p):
    w=wave.open(p);x=np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).mean(1).astype(float);r=w.getframerate(); n=len(x)//(r//50); return np.sqrt((x[:n*(r//50)].reshape(n,-1)**2).mean(1)),x,r
def sp(x,r):
    N=r//20; n=len(x)//N; F=np.abs(np.fft.rfft(x[:n*N].reshape(n,N)*np.hanning(N)))**2; f=np.fft.rfftfreq(N,1/r); e=80*2**(np.arange(0,6.1,1/3)); return 10*np.log10(np.array([F[:,(f>=a)&(f<b)].sum(1)+1 for a,b in zip(e[:-1],e[1:])]).T+1)
a,xa,ra=rd(S+'g50/m22.wav')
for p,t0,d in [(sys.argv[i],float(sys.argv[i+1]),float(sys.argv[i+2])) for i in range(1,len(sys.argv),3)]:
    b,xb,rb=rd(S+p); best=max(((np.corrcoef(a[:int(d*50)],b[k:k+int(d*50)])[0,1],k) for k in range(int(t0*50)-10,int(t0*50)+40) if k+int(d*50)<=len(b)),default=(0,0)); k=best[1]
    A,B=sp(xa[:int(d*ra)],ra),sp(xb[int(k/50*rb):int((k/50+d)*rb)],rb); m=min(len(A),len(B)); g=(A[:m]-B[:m]); m2=A[:m]>A.max()-40; g=g-np.median(g[m2]); print(p,'inizio %.2f s, inviluppo %.3f, spettro scarto %.2f dB'%(k/50,best[0],np.abs(g[m2]).mean()))
