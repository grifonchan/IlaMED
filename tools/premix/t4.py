import pmx,ver0 as V,sys
from mkmod import *
d=W+'t4/'
for c in('21','22','23','24','31'):
    for k in range(9):
        if not os.path.exists(d+f's{c}_{k}.wav'): os.symlink(W+f's{c}_{k}.wav',d+f's{c}_{k}.wav')
if not os.path.exists(d+'mk'): os.symlink(W+'mk',d+'mk')
pmx.W=d
B={'21':dict(groups=[[7,6,5,0],[1],[2],[3,4]],span1=9,span=4,max=18,att=.08,fmin=22000,fsp=7),'22':dict(groups=[[1,2,6,7],[0,5],[3],[4]],span1=9,span=4,max=18,att=.12,fmin=16000),
 '23':dict(groups=[[0,5,6,7],[2],[1,3],[4]],span1=9,span=8,max=18,att=.08,fmin=16000),'24':dict(groups=[[0,1,2,3],[6,7],[4],[5]],row=2562,tpl=3,span1=9,span=8,max=18,att=.08,fmin=16000),'31':dict(groups=[[0,1],[8,4],[2,3],[6,7]],row=2399,tpl=3,span1=9,span=8,max=18,att=.12,fmin=16000)}
for c,o in B.items():
    ref,_=V.rd(f'../abw/o{c}.wav'); print('==',c,flush=True)
    for n,x in(('com\'e ora',{}),('nessuna sostituzione',dict(max=0)),('+ loop lunghi 0,5 s',dict(max=0,lmax=.5,lmin=.2,att=.2)),('+ senza trasporre accordi',dict(max=0,lmax=.5,lmin=.2,att=.2,span=0))):
        try:
            q=pmx.build(c,dict(D,**{**dict(lmax=.12,keep=.98,v=0),**o,**x})); t=q[1]; print(n,q[0],[l for l in (t.split('\n') if isinstance(t,str) else t) if 'SBAGL' in l or 'suoni' in l]); V.rep('',ref,V.rd(d+f'm{c}.wav')[0])
            os.replace(d+f'm{c}.wav',d+f'{c}_{n.split()[-1] if n[0]=="+" else n.split()[0]}.wav')
        except Exception as e: print(n,'ERRORE',repr(e)[:200])
        sys.stdout.flush()
