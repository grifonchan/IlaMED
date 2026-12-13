import pmx2p as P,t6,rt,math,numpy as np,os
from pmx2p import *
P.W=rt.B+'rt1_24/'; P.build('24',{**dict(D,lmax=.12,keep=.98,v=0,**t6.O['24']),**dict(groups=rt.GG['24'],budget=1e9,nmax=9999,span=12,span1=14,fmin=13000,satt=.1,fmix=16574,rt=1)})
C=[list(map(int,l.split()[1:])) for l in open(P.W+'m24.txt') if l[0]=='C']; A=P.SINGLES['allv']; row=2562
f,tot,N=parse('24')
for a in A:
    for e in a['v']:
        ns=e['ns']
        if any(n['ch']==3 and n['patch'][0]==33 and n['t1']-n['t0']>30000 for n in ns) and e['t']<44100*22:
            cs=[c for c in C if c[1]==e['g'] and e['r']<=c[0]<e['r']+28]
            print('t %.2f'%(e['t']/44100),'voci',[(n['ch'],n['patch'][0],round(12*math.log2(n['hz']/440),2),n['tl'],'%.2f'%((n['t1']-n['t0'])/44100),[(round(t/44100,2) if t>999 else t,round(1200*math.log2(h/n['hz']))) for t,h in n['bend'][:4] if h>0]) for n in ns],'loop',a['loop'],len(a['y']),'fs',round(a['fs']),'vol',[(c[0]-e['r'],c[4],c[5],c[6]) for c in cs][:14])
