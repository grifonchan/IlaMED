"""Notes that fall on the same row of the same channel (the first one is lost), and how far notes are from their row"""
import collections,math,numpy as np,sys
from pmx2p import parse
import t6; from pmx import CFG
for c in ('21','22','23','24','31'):
    f,tot,N=parse(c); o=t6.O[c]; row=o.get('row') or CFG[c][0]; tpl=o.get('tpl') or CFG[c][1]; t0=np.array([n['t0'] for n in N]); best=None
    for rr in np.arange(row*.988,row*1.012,row*2e-5):
        ph=np.angle(np.exp(2j*np.pi*t0/rr).sum())/(2*np.pi)*rr; e=(t0-ph+rr/2)%rr-rr/2; q=np.abs(e).mean()
        if best is None or q<best[0]: best=(q,rr,ph)
    q,row,ph=best; e=((t0-ph+row/2)%row-row/2)/44.1; by=collections.defaultdict(list)
    for n in N: by[(n['ch'],round((n['t0']-ph)/row))].append(n)
    col=[v for v in by.values() if len(v)>1]
    print(f'{c} riga {row/44.1:.0f} ms, tpl {tpl}, scarto medio {np.abs(e).mean():.0f} ms, oltre 15 ms: {(abs(e)>15).sum()} di {len(N)}; note perse sulla stessa riga: {sum(len(v)-1 for v in col)}', dict(collections.Counter((v[0]['ch'],v[0]['patch'][0]) for v in col)))
    print('    scarti',sorted(collections.Counter(int(round(x/5)*5) for x in e).items())); print('    esempi',[(round(v[0]['t0']/44100,2),round((v[1]['t0']-v[0]['t0'])/44.1)) for v in col[:8]])
