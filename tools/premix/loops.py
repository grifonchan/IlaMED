"""What ends up in the loops of the mixes: percussion tails, seams, length. loops.py code "dict(...)" """
import sys,contextlib,io,numpy as np,rt,pmx2p as P
from pmx2p import rd
c=sys.argv[1]
with contextlib.redirect_stdout(io.StringIO()): rt.go(c,'lp',**eval(sys.argv[2]))
st={k:rd(f's{c}_{k}.wav') for k in range(8)}; db=lambda a,b:20*np.log10((a+1e-9)/(b+1e-9))
print('voci | volte, durata max | attacco ms, loop ms | voci corte ancora vive al loop: dB sul resto | cucitura dB')
for a in sorted(P.SINGLES['allv'],key=lambda a:-len(a['v'])*max(e['te']-e['t'] for e in a['v'])):
    if a['ex']['n']<2: continue
    A,ll=a['loop']; need=max(e['te']-e['t'] for e in a['v'])/44100; fs=a['fs']; use=sum((e['te']-e['t'])/44100>A/fs for e in a['v']) if ll else 0; t=a['ex']['t']; r=[]
    if ll:
        s=slice(int(t+A/fs*44100),int(t+(A+ll)/fs*44100)); tot=sum(st[n['ch']][s] for n in a['ex']['ns'])
        for n in a['ex']['ns']:
            if n['t1']-n['t0']<.16*44100 and n['ch'] in (0,3): r.append('ch%d %.0f'%(n['ch'],db(st[n['ch']][s].std(),tot.std())))
        y=a['y']; w=min(40,ll//2,A); seam=db(np.abs(np.diff(y[A+ll-3:A+ll].tolist()+y[A:A+3].tolist())).max(),np.abs(np.diff(y[A:A+ll])).std()*1)
    print(sorted((n['ch'],n['patch'][0]) for n in a['ex']['ns']),'|',len(a['v']),'%.2f'%need,'in loop',use,'|','%.0f %.0f'%(A/fs*1000,ll/fs*1000),'|',r,'|','%.0f'%seam if ll else '-')
