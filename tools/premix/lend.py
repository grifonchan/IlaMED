"""Which column to lend to the game's effects: after an effect the music takes the channel back at its next note. For every column: seconds of sound lost
to a 0.3 s effect at a random time (mean, and 95% worst), and the voices it has. lend.py [codes]"""
import sys,numpy as np,collections
from vgmn import parse
import rt
from chosen import REC
for c in sys.argv[1:] or REC:
    o=eval(f'dict({REC[c][1]})'); G=o.get('groups',rt.GG[c]); f,tot,N=parse(c); print(c,'canali Paula 1-4 (4 = effetti):')
    for g,l in enumerate(G):
        ns=[n for n in N if (n['ch'],n['patch'][0]) in l or (n['ch'] in l and not any((n['ch'],n['patch'][0]) in q for q in G))]; on=np.array(sorted(set(n['t0'] for n in ns))); R=np.random.default_rng(1); z=[]
        for t in R.uniform(0,tot,4000):
            e=t+.3*44100; k=np.searchsorted(on,e); nx=on[k] if k<len(on) else tot
            iv=sorted((max(t,n['t0']),min(nx,n['t1'])) for n in ns if n['t0']<nx and n['t1']>t); s=0; cur=t
            for a,b in iv:
                if b>cur: s+=b-max(a,cur); cur=b
            z.append(s/44100)
        print('  colonna',g+1,str(l)[:44].ljust(46),'perso in media %.2f s, peggiore %.2f s'%(np.mean(z),np.percentile(z,95)),' note',len(ns),' timbri',collections.Counter(n['patch'][0] for n in ns).most_common(3))
