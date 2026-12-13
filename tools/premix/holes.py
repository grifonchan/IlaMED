# each Paula channel against the stems of its voices, 25 ms steps: where a voice that sounds is missing (worst.py's quarter seconds do not see holes of 25-100 ms). Run in build/premix/pmx
import sys,wave,numpy as np,subprocess as sp
import os; S=os.environ.get('TMPDIR','/tmp')+'/'; R='/mnt/SSD_1Tb/Claude/IlaMED/build/host/ilarender'
def rd(p):
    w=wave.open(p); return np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).astype(float).sum(1)/w.getnchannels()
def run(code,ilb,G,secs,tag,TH=8):
    H=1102; off=0; P=[]; 
    for k in range(4):
        f=S+f'{tag}{code}_c{k}.wav'; sp.run([R,'a500',ilb,f,'0',str(secs),'0',str(1<<k)],capture_output=True); P.append(rd(f))
    res={}
    for gi,g in enumerate(G):
        q=sum(rd(f's{code}_{h}.wav')[:secs*44100]*(10**(d/20)) for h,d in g)
        def lv(x,H=H):
            m=len(x)//H; return 10*np.log10((x[:m*H].reshape(m,H)**2).mean(1)+1)
        Q=lv(q); best=max(range(4),key=lambda k:np.corrcoef(np.maximum(lv(P[k])[:len(Q)],10)[:min(len(Q),len(lv(P[k])))],np.maximum(Q,10)[:min(len(Q),len(lv(P[k])))])[0,1])
        p=lv(P[best]); n=min(len(p),len(Q)); p,Q2=p[:n],Q[:n]; on=Q2>np.percentile(Q2,95)-22
        d=p-Q2; d-=np.median(d[on]); mn=np.minimum(Q2,np.minimum(np.r_[Q2[1:],99],np.r_[99,Q2[:-1]])); d2=p-mn; d2-=np.median((p-Q2)[on])
        bad=on&(d<-TH)&(d2<-TH+2); res[gi]=(bad,d,Q2)
        i=np.flatnonzero(bad); L=[]
        for z in i:
            if L and z-L[-1][1]<=2: L[-1][1]=z
            else: L.append([z,z])
        L=[(round(float(a*H/44100),2),int((b-a+1)*25),int(d[a:b+1].min())) for a,b in L]
        tot=sum(l[1] for l in L); print(tag,'voci',[h for h,_ in g],'Paula',best+1,'buchi',len(L),'ms totali',tot,'| i piu lunghi:',sorted(sorted(L,key=lambda l:-l[1])[:14]))
    return res
