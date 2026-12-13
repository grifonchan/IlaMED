"""Sound left on where the original's voices are silent: for each Paula channel, the tenths of a second where it stands far above its own voices. residue.py code tag..."""
import sys,subprocess as sp,os,numpy as np,wave,ast,re
from pmx2p import rd,R
import rt
def go(c,tag,S=int(os.environ.get('SECS',60))):
    d=f'{tag}_{c}'; m=re.search(r"'groups': (\[\[.*?\]\])[,}]",open(d+'.txt').read()); G=rt.GG[c] if not m else ast.literal_eval(m.group(1))
    # pmx2p puts the columns in an order of its own: the one whose level fits best
    H=4410; db=lambda x:np.array([20*np.log10(x[i*H:i*H+H].std()+1e-1) if i*H+H<=len(x) else -20 for i in range(S*10)]); P=[]
    for k in range(4):
        f=f'{d}/c{k}.wav'; sp.run([R,'a500',f'{d}/m{c}.ilb',f,'0',str(S),'0',str(1<<k)],capture_output=True); w=wave.open(f); P.append(db(np.frombuffer(w.readframes(S*44100),'<i2').reshape(-1,2).astype(float).sum(1)))
    Q=[db(sum(rd(f's{c}_{h}.wav') for h in set(q if isinstance(q,int) else q[0] for q in g))) for g in G]
    out=[]
    for k,p in enumerate(P):
        q=max(Q,key=lambda q:np.corrcoef(np.maximum(p,10),np.maximum(q,10))[0,1]); a=p-np.percentile(p,90); b=q-np.percentile(q,90); b_=np.maximum(b,np.r_[b[1:],-99]); b_=np.maximum(b_,np.r_[-99,b[:-1]]); bad=(a>-34)&(a-b_>12); out.append((int(bad.sum()),[round(float(i)/10,1) for i in np.where(bad)[0][:12]]))
    print('%-8s'%tag,c,'decimi di troppo:',sum(x[0] for x in out),' '.join(f'can{k+1}:{n} {l}' for k,(n,l) in enumerate(out) if n))
if __name__=='__main__':
    for t in sys.argv[2:]: go(sys.argv[1],t)
