import pmx3 as P,ver0 as V,os,sys,time
import t6
from pmx3 import *
# columns in Paula order: 1 and 4 on the left; the percussion's is the effects' one
H={'24':[[3,4],[6],[0,1,2],[5,7]],'22':[[3,4],[0],[1,2,6,7],[5]],'23':[[0,1,5],[2],[6,7,(5,113)],[3,4]],'31':[[4,0,1],[8],[2,3],[6,7]],'21':[[2,(4,65)],[1],[7,6,5,(0,240),(4,240)],[3,(4,40),(0,40)]]}
PR={'24':{3:1.8,6:1.6,7:1.4},'22':{3:2.,0:1.5},'23':{0:1.6,2:1.6},'31':{8:1.5,4:1.5},'21':{2:2.,1:1.5}}
def go(c,lim,tag,**x):
    d=P.HERE+f'{tag}_{c}/'; os.makedirs(d,exist_ok=True)
    for k in range(9):
        if not os.path.exists(d+f's{c}_{k}.wav'): os.symlink(P.HERE+f's{c}_{k}.wav',d+f's{c}_{k}.wav')
    if not os.path.exists(d+'mk'): os.symlink(P.HERE+'mk',d+'mk')
    P.W=d; b=x.pop('budget',lim-17000); best=None
    for it in range(x.pop('tries',6)):
        q=P.build(c,{**dict(D,lmax=.12,keep=.98,v=0,**t6.O[c]),**dict(span=12,span1=14,fmin=13000,prio=PR[c],groups=H[c],budget=b),**x})
        if q[0]<=lim and (best is None or q[0]>best[0]): best=(q[0],b)
        if lim*.975<q[0]<=lim: break
        b+=(lim*.99-q[0])*.8
    if best and best[0]!=q[0]: q=P.build(c,{**dict(D,lmax=.12,keep=.98,v=0,**t6.O[c]),**dict(span=12,span1=14,fmin=13000,prio=PR[c],groups=H[c],budget=best[1]),**x})
    print('==',c,x,q[0]); print('\n'.join(l for l in q[1].split('\n') if 'griglia' not in l and 'udibile' not in l)); V.rep('',V.rd(f'../abw/o{c}.wav')[0],V.rd(d+f'm{c}.wav')[0]); import hole; h=hole.score(c,d+f'm{c}.wav'); print('BUCHI %.2f (per banda %s), vuoti %d'%(h[0],' '.join('%.1f'%v for v in h[1]),h[2])); sys.stdout.flush(); return q
if __name__=='__main__':
    t=time.time(); go(sys.argv[1],int(sys.argv[2]),sys.argv[3],**(eval(sys.argv[4]) if len(sys.argv)>4 else {})); print('%.0f s'%(time.time()-t))
