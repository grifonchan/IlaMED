import sys,collections,os
import pmx2 as P,t6
from pmx2 import *
def show(c,g,x):
    P.W=t6.W0+'t8_2/24_0/' if c=='24' else t6.W0
    q=P.build(c,{**dict(D,lmax=.12,keep=.98,v=0,groups=g,**t6.O[c]),**x}); f,tot,N=parse(c)
    A=collections.Counter((n['ch'],n['patch'][0]) for n in N); B=collections.defaultdict(list)
    for n,_ in P.LOST: B[(n['ch'],n['patch'][0])].append(n['t0']/44100)
    print(q[0],[l for l in q[1].split('\n') if 'tenuto' in l or 'sbagliati' in l or 'fusi' in l])
    for k in sorted(A):
        if B[k]:
            h=collections.Counter(int(t)//5*5 for t in B[k]); print(k,f'perse {len(B[k])} di {A[k]}:',' '.join(f'{t}s:{n}' for t,n in sorted(h.items())))
if __name__=='__main__':
    show('24',[[0,1,2],[3,4],[6],[5,7]],dict(age=1,span=12,span1=14,fmin=13000,budget=58000)); f,tot,N=parse('24'); s=lambda n:int(round(12*math.log2(n['hz']/440)))+69
    for a,b in((0,4),(10,13),(41,45)):
        for ch in(0,1,2,3,4): print(a,ch,' '.join(f"{n['t0']/44100:.2f}:{s(n)}({(n['t1']-n['t0'])/44100:.2f})" for n in N if n['ch']==ch and a*44100<=n['t0']<b*44100)[:330])
