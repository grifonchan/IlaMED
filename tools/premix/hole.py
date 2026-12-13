import sys,collections,numpy as np
import pmx2 as P
from pmx2 import *
import ver0 as V
def holes(c,cellsfile,wav):
    f,tot,N=parse(c); st=stems(c,f,tot)
    print('canale: strumento, quando suona (s), livello')
    for ch in range(9):
        ns=sorted((n for n in N if n['ch']==ch),key=lambda n:n['t0']); 
        seg=[]
        for n in ns:
            p=n['patch'][0]
            if seg and seg[-1][0]==p and n['t0']-seg[-1][2]<44100*2: seg[-1][2]=n['t1']; seg[-1][3]+=1
            else: seg.append([p,n['t0'],n['t1'],1])
        print(ch,' '.join(f'[{p} {a/44100:.0f}-{b/44100:.0f}s x{k} liv {rms(st[ch][a:b]):.0f}]' for p,a,b,k in seg))
    o=V.rd(f'../abw/o{c}.wav')[0]; m=V.rd(wav)[0]; L=min(len(o),len(m)); o,m=o[:L],m[:L]; H=22050
    bands=((60,200),(200,800),(800,2500),(2500,6000)); r=[]
    for i in range(L//H):
        w=np.hanning(H); A=abs(np.fft.rfft(o[i*H:i*H+H]*w))**2; B=abs(np.fft.rfft(m[i*H:i*H+H]*w))**2; fr=np.fft.rfftfreq(H,1/44100); r.append([10*np.log10((B[(fr>=a)&(fr<b)].sum()+1e4)/(A[(fr>=a)&(fr<b)].sum()+1e4)) for a,b in bands])
    r=np.array(r); r-=np.median(r,0); print('secondo: scarto per banda 60-200, 200-800, 800-2500, 2500-6000 Hz')
    for i,q in enumerate(r):
        if q.min()<-6: print(f'{i/2:5.1f}s',' '.join('%+5.1f'%v for v in q))
def score(c,wav,sec=60):                          # how much is missing, dB over a 3 dB tolerance, half seconds x bands
    o=V.rd('/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'+f'../abw/o{c}.wav')[0]; m=V.rd(wav)[0]; L=min(len(o),len(m)); o,m=o[:L],m[:L]; H=11025; bands=((60,200),(200,500),(500,1200),(1200,2500),(2500,6000)); r=[]; w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100)
    for i in range(L//H):
        A=abs(np.fft.rfft(o[i*H:i*H+H]*w))**2; B=abs(np.fft.rfft(m[i*H:i*H+H]*w))**2; r.append([(A[(fr>=a)&(fr<b)].sum()+1,B[(fr>=a)&(fr<b)].sum()+1) for a,b in bands])
    r=np.array(r); d=10*np.log10(r[...,1]/r[...,0]); d-=np.median(d,0); a=10*np.log10(r[...,0]); ok=a>a.max(0)-25
    q=np.where(ok,np.maximum(0,-d-3),0); return q.mean(),q.mean(0),int((np.where(ok,d,0)<-8).sum())
if __name__=='__main__': holes(sys.argv[1],None,sys.argv[2])
