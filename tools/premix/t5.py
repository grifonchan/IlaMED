import pmx2 as P,ver0 as V,os,sys,time
from pmx2 import *
d='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/t5/'; W0=P.W
for c in('21','22','23','24','31'):
    for k in range(9):
        if not os.path.exists(d+f's{c}_{k}.wav'): os.symlink(W0+f's{c}_{k}.wav',d+f's{c}_{k}.wav')
if not os.path.exists(d+'mk'): os.symlink(W0+'mk',d+'mk')
P.W=d
O={'24':dict(row=2562,tpl=3,span1=9,span=8,att=.08,fmin=16000)}
ref,_=V.rd('../abw/o24.wav')
for gr in ([[0,1,2,3],[6,7],[4],[5]],[[0,1],[2,3],[4,7],[5,6]]):
    for bu in (30000,50000,60000):
        t=time.time(); q=P.build('24',dict(D,**dict(lmax=.12,keep=.98,v=0,groups=gr,budget=bu,**O['24']))); print(gr,bu,q[0],'%.0f s'%(time.time()-t)); print('\n'.join(l for l in q[1].split('\n') if 'griglia' not in l)); V.rep('',ref,V.rd(d+'m24.wav')[0]); sys.stdout.flush()
