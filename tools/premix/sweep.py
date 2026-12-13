import sys,itertools
from multiprocessing import Pool
import pmx,diag,shutil,os,re
from pmx import *
def job(a):
    code,o,k=a; d=f'{W}w{os.getpid()}/'; os.makedirs(d,exist_ok=True)
    # each worker writes in its own folder
    for m in (pmx,diag): m.W=d
    for c in range(9):
        if not os.path.exists(f'{d}s{code}_{c}.wav'): os.symlink(f'{W}s{code}_{c}.wav',f'{d}s{code}_{c}.wav')
    if not os.path.exists(d+'mk'): os.symlink(W+'mk',d+'mk')
    oo=dict(D); oo.update(o); oo['v']=0
    try:
        sz,_=pmx.build(code,oo)
        f,tot,N=parse(code); st=pmx.stems(code,f,tot); full=sum(st.values())[:44100*60]; b=rd(d+f'm{code}.wav'); ga=rms(full); fl=diag.spec(full/ga).sum(1).mean()*1e-5
        r=diag.cmpx(lpf(full)/rms(lpf(full)),b/rms(b),fl); return code,sz,float(r.split()[0]),r,o
    except Exception as e: return code,0,99,repr(e),o
def lpf(x): return diag.lp(x)           # the original through the same output filter
if __name__=='__main__':
    codes=sys.argv[1].split(','); 
    grid=[dict(span1=s1,span=s,max=m,att=a,fmin=fm,lmax=.12,keep=.98) for s1 in (5,9) for s in (4,8) for m in (18,26,36) for a in (.05,.08,.12) for fm in (16000,21000,26000)]
    for c in codes: pmx.build(c,dict(D,v=0))                 # the stems
    with Pool(12) as p: res=p.map(job,[(c,o,i) for c in codes for i,o in enumerate(grid)],chunksize=4)
    for c in codes:
        for lim in (50000,60000,75000,100000,150000):
            q=[r for r in res if r[0]==c and 0<r[1]<=lim]
            if q: r=min(q,key=lambda r:r[2]); print(c,'<=',lim//1000,'KB:',r[1],r[3],{k:v for k,v in r[4].items() if k not in('lmax','keep')})
        bad=[r for r in res if r[0]==c and r[1]==0]; print('   errori',len(bad),bad[0][3] if bad else '')
