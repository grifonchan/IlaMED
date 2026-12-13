"""Which voices share a Paula channel: size of the file for several groupings. python3 groups.py"""
import subprocess,sys,re,os
from concurrent.futures import ThreadPoolExecutor
T=os.path.dirname(os.path.abspath(__file__))
C={'21':("bal={1:-7}",{
 'a':"[[7,6,5,(0,240)],[1],[2],[4,3,(0,40)]]",
 'b':"[[7,6,5,(0,240)],[1,3,(4,40),(0,40)],[2],[(4,10),(4,240),(4,65)]]",
 'c':"[[7,6,5,(0,240),3],[1],[2],[4,(0,40)]]",
 'd':"[[7,6,5,0,3],[1],[2],[4]]",
 'e':"[[7,6,5,(0,240)],[1,3],[2],[4,(0,40)]]"}),
 '24':("bal={6:-7}",{
 'a':"[[0,1,2],[3],[4],[6,5,7]]",
 'b':"[[0,1,2,5,7],[3],[4],[6]]",
 'c':"[[0,1,2],[3,5,7],[4],[6]]",
 'd':"[[0,1,2],[3],[4,5,7],[6]]",
 'e':"[[0,1,2],[3,7],[4,5],[6]]"})}
def one(a):
    c,k,b,g=a; tag='g'+k
    p=subprocess.run([sys.executable,T+'/rt.py',c,tag,f"dict(rt=0,{b},keyoff=1,groups={g})"],capture_output=True,text=True); t=p.stdout
    open(f'{tag}_{c}.txt','w').write(t+p.stderr)
    r=[re.search(x,t) for x in (r'\.ilb (\d+)',r'fusi (\d+)',r'BUCHI (\S+) vuoti (\d+)',r'sbagliati: (\S+) su (\d+)')]
    return f"{c} {k} {g:60s} "+(' '.join(x.group(0) if x else '?' for x in r) if r[0] else p.stderr.strip().split('\n')[-1])
J=[(c,k,b,g) for c,(b,G) in C.items() for k,g in G.items()]
with ThreadPoolExecutor(6) as e: [print(l,flush=True) for l in e.map(one,J)]
