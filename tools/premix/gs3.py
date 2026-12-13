import t6,sys,os
from t6 import *
import pmx2 as P
U={'21':[[7],[6],[5],[(0,240)],[(4,240)],[1],[2],[(4,65),(4,10)],[3,(4,40),(0,40)]],'22':[[1,2,6,7],[0],[3],[4],[5]],
   '23':[[0],[1],[5],[(5,113),6,7],[2],[3,4]],'24':[[0],[1],[2],[3],[4],[6],[5,7]],'31':[[0],[1],[2],[3],[(4,67)],[4],[8],[6,7]]}
def parts(n,k,mx):
    def rec(i,c):
        if i==n:
            if len(c)==k: yield [list(q) for q in c]
            return
        for q in range(len(c)):
            if len(c[q])<mx: c[q].append(i); yield from rec(i+1,c); c[q].pop()
        if len(c)<k: c.append([i]); yield from rec(i+1,c); c.pop()
    yield from rec(0,[])
ST={}; S0=P.stems
def one(a):
    c,g,x=a; P.W=t6.W0
    if c not in ST: ST.clear(); f,tot,N=P.parse(c); ST[c]=S0(c,f,tot)
    P.stems=lambda *q:ST[c]
    try: return P.build(c,dict(P.D,**dict(dict(lmax=.12,keep=.98,v=0,score=1,budget=58000,groups=g,**t6.O[c]),**x))),g,x
    except Exception as e: return (0,repr(e)),g,x
if __name__=='__main__':
    with Pool(12) as p:
        for c in (sys.argv[1].split(',') if len(sys.argv)>1 else ['24','31','21','23']):
            n=len(U[c]); js=[]
            for q in parts(n,4,4):
                g=[sum((U[c][i] for i in s),[]) for s in q]; g.sort(key=lambda s:(U[c][n-1 if c!='22' else 4][0] in s)); js.append((c,g,dict(age=1)))
            r=sorted(p.imap_unordered(one,js,4),key=lambda q:-q[0][0]); print('==',c,len(js))
            for s,g,x in r[:8]: print('  %.3f %s'%(s[0],s[1]),g)
            print('  senza restrizioni di spazio:',[one_[0][0] for one_ in p.map(one,[(c,r[0][1],dict(age=1,budget=1e9,nmax=999))])])
            for x in (dict(age=1,span=12),dict(age=1,span1=14),dict(age=1,span=12,span1=14)): print('  ',x,['%.3f'%q[0][0] for q in p.map(one,[(c,r[i][1],x) for i in range(3)])])
            sys.stdout.flush()
