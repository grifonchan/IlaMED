import subprocess,sys,re,os
from concurrent.futures import ThreadPoolExecutor
T=os.path.dirname(os.path.abspath(__file__)); D1="rt=0,bal={1:-7},keyoff=1,groups=[[7,6,5,0,3],[1],[2],[4]]"; D4="rt=0,bal={6:-7},keyoff=1"
J=[('21','h1',D1+",att=.06"),('21','h2',D1+",att=.06,lmax=.06"),('21','h3',D1+",att=.07,lmax=.08,fmin=11000,fmax=16574"),('21','h4',D1+",att=.06,lmax=.06,fmin=9500,fmax=16574"),('21','h5',D1+",fmax=16574"),
 ('24','h1',D4+",attp={86:.6}"),('24','h2',D4+",attp={86:.6},fmax=16574"),('24','h3',D4+",attp={86:.6},att=.06,lmax=.06,fmax=16574"),('24','h4',D4+",attp={86:.45},att=.06,lmax=.06,fmin=10000,fmax=14000"),('24','h5',D4+",att=.06,lmax=.06,fmax=16574")]
def one(a):
    p=subprocess.run([sys.executable,T+'/rt.py',a[0],a[1],f"dict({a[2]})"],capture_output=True,text=True); t=p.stdout; open(f'{a[1]}_{a[0]}.txt','w').write(t+p.stderr)
    r=[re.search(x,t) for x in (r'\.ilb (\d+)',r'sample (\d+)',r'BUCHI (\S+) vuoti (\d+)')]; return a[0]+' '+a[1]+' '+a[2].split('keyoff=1')[1]+'  '+(' '.join(x.group(0) for x in r) if all(r) else p.stderr[-200:])
with ThreadPoolExecutor(6) as e: [print(l,flush=True) for l in e.map(one,J)]
