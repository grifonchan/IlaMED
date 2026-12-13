"""The samples of single instruments: the note each comes from, its level along the attack and in the loop. single.py code "dict(...)" """
import sys,contextlib,io,numpy as np,rt,pmx2p as P
from pmx2p import rd
with contextlib.redirect_stdout(io.StringIO()): rt.go(sys.argv[1],'lp',**eval(sys.argv[2]))
for a in P.SINGLES['allv']:
    ex=a['ex']
    if ex['n']>1 or len(a['v'])<int(sys.argv[3]) : continue
    n=ex['ns'][0]; fs=a['fs']; y=a['y']; A,ll=a['loop']; h=int(fs*.02); x=rd(f"s{sys.argv[1]}_{n['ch']}.wav")[ex['t']:ex['t']+22050]
    db=lambda v:round(20*np.log10(v.std()+1e-3))
    print('voce',n['ch'],hex(n['patch'][0]),len(a['v']),'usi; da',round(ex['t']/44100,2),'s durata %.2f'%((n['t1']-ex['t'])/44100),'evento %.2f'%((ex['te']-ex['t'])/44100),'tl',n['tl'],'leg' if 'leg' in n else '','attacco %.0f ms, loop %d campioni = %.1f Hz, nota %.1f Hz'%(A/fs*1000,ll,fs/ll if ll else 0,n['hz']))
    print('   sample ogni 20 ms',[db(y[i:i+h]) for i in range(0,len(y)-h,h)],'loop',db(y[A:A+ll]) if ll else '-'); print('   chip   ogni 20 ms',[db(x[i*882:i*882+882]) for i in range(16)])
