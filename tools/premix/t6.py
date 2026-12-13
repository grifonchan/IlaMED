import pmx2 as P,ver0 as V,os,sys
from pmx2 import *
from multiprocessing import Pool
W0='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
NM={'21':'livello1','22':'livello2','23':'livello3','24':'livello4','31':'finale'}
O={'21':dict(span1=9,span=4,att=.08,fmin=22000),'22':dict(span1=9,span=4,att=.12,fmin=16000),'23':dict(span1=9,span=8,att=.08,fmin=16000),
   '24':dict(row=2562,tpl=3,span1=9,span=8,att=.08,fmin=16000),'31':dict(row=2399,tpl=3,span1=9,span=8,att=.12,fmin=16000)}
# columns: ..., drums last
G={'21':[[[7,6,5,(0,240)],[1],[2,4],[3,(4,40),(0,40)]],[[7,6,5,(0,240),(4,240)],[1],[2,(4,65),(4,10)],[3,(4,40),(0,40)]]],
   '22':[[[1,2,6,7],[0],[3,4],[5]],[[1,2,6,7],[0,5],[3],[4]],[[1,2,6,7],[0],[3],[4,5]]],
   '23':[[[0,1,5],[2],[6,7,(5,113)],[3,4]],[[0,1,5],[2],[6,7,(5,113),3],[4]]],
   '24':[[[0,1,2],[3,4],[6],[5,7]],[[0,1,2,3],[6],[4],[5,7]]],
   '31':[[[2,3],[8],[0,1,4],[6,7]],[[2,3,4],[8],[0,1],[6,7]],[[2,3,(4,67)],[8],[0,1,4],[6,7]]]}
X={}
def job(a):
    c,i,lim,tag,x=a; X.clear(); X.update(x); d=W0+f'{tag}/{c}_{i}/'; os.makedirs(d,exist_ok=True)
    for k in range(9):
        if not os.path.exists(d+f's{c}_{k}.wav'): os.symlink(W0+f's{c}_{k}.wav',d+f's{c}_{k}.wav')
    if not os.path.exists(d+'mk'): os.symlink(W0+'mk',d+'mk')
    P.W=d; lo,hi=8000,90000; b=None
    for _ in range(8):
        m=(lo+hi)/2; q=P.build(c,dict(D,**{**dict(lmax=.12,keep=.98,v=0,groups=G[c][i],budget=m,**O[c]),**X}))
        if q[0]<=lim: lo=m; b=m
        else: hi=m
    q=P.build(c,dict(D,**{**dict(lmax=.12,keep=.98,v=0,groups=G[c][i],budget=b or 8000,**O[c]),**X})); return c,i,d,q
if __name__=='__main__':
    lim=int(sys.argv[1]); x=eval(sys.argv[4]) if len(sys.argv)>4 else {}; js=[(c,i,lim,sys.argv[2],x) for c in G for i in range(len(G[c])) if len(sys.argv)<4 or not sys.argv[3] or c in sys.argv[3].split(',')]
    with Pool(5) as p:
        for c,i,d,q in p.imap(job,js):
            print('==',NM[c],G[c][i],q[0]); print('\n'.join(l for l in q[1].split('\n') if 'griglia' not in l and 'udibile' not in l)); V.rep('',V.rd(f'../abw/o{c}.wav')[0],V.rd(d+f'm{c}.wav')[0]); sys.stdout.flush()
