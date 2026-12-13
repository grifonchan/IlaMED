"""The worst moments of a render: quarter seconds and bands where it falls furthest below the original, over its usual level. worst.py code wav... (a hole is what one hears, not the mean)"""
import sys,os,numpy as np,ver0 as V
B=((60,200),(200,500),(500,1200),(1200,2500),(2500,6000))
def table(c,p):
    o=V.rd(os.environ.get('ORIG','/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw')+f'/o{c}.wav')[0]; m=V.rd(p)[0]; H=11025; n=min(len(o),len(m))//H-1; w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100)
    r=np.array([[[(abs(np.fft.rfft(x[i*H:i*H+H]*w))**2)[(fr>=a)&(fr<b)].sum()+1 for a,b in B] for i in range(n)] for x in (o,m)]); d=10*np.log10(r[1]/r[0]); d-=np.median(d,0); a=10*np.log10(r[0]); return np.where(a>a.max(0)-15,d,0)
if __name__=='__main__':
    for p in sys.argv[2:]:
        d=table(sys.argv[1],p); ix=np.dstack(np.unravel_index(np.argsort(d.ravel())[:8],d.shape))[0]; print('%-16s'%p.split('/')[0],'sotto -8 dB:',int((d<-8).sum()),' peggiori:',' '.join(f'{i/4:.2f}s/{B[b][0]}Hz {d[i,b]:.0f}' for i,b in ix))
