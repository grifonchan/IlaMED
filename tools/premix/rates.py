"""At what rate each mix really plays (a chord moved down plays slower: Paula's images come into the ear's range). rates.py code "dict(...)" """
import sys,contextlib,io,collections,rt,pmx2p as P
with contextlib.redirect_stdout(io.StringIO()): rt.go(sys.argv[1],'lp',**eval(sys.argv[2]))
h=collections.Counter()
for a in P.SINGLES['allv']:
    if a['ex']['n']<2: continue
    r=sorted(a['fs']*2**((e['root']-a['ex']['root'])/12) for e in a['v'])
    for e in a['v']: h[int(a['fs']*2**((e['root']-a['ex']['root'])/12)//1000)]+=(e['te']-e['t'])/44100
    if len(a['v'])>7: print(len(a['v']),'volte, fs sample %d, suonato a %d-%d Hz, byte %d'%(a['fs'],r[0],r[-1],len(a['y'])),'semitoni',sorted(collections.Counter(e['root']-a['ex']['root'] for e in a['v']).items()))
t=sum(h.values()); print('secondi per kHz:',' '.join(f'{k}k:{100*v/t:.0f}%' for k,v in sorted(h.items())))
