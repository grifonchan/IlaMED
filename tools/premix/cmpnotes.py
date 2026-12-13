"""The notes and the grid the C converter finds against the prototype's. cmpnotes.py [codes]"""
import sys,glob,subprocess as sp,math,collections,vgmn
from pmx2p import CFG
R='/mnt/SSD_1Tb/Claude/IlaMED/build/'
for c in sys.argv[1:] or ('21','22','23','24','31'):
    l=[q.split() for q in sp.run([R+'premix/ct/notes',glob.glob(R+f'pocketgal/vgm/{c} *.vgm')[0]],capture_output=True,text=True).stdout.splitlines()]
    ch={int(q[1]):' '.join(q[2:-1]) for q in l if q[0]=='C'}; C=collections.defaultdict(list); P=collections.defaultdict(list)
    for q in l:
        if q[0]=='N': C[ch[int(q[3])]].append([int(q[1]),int(q[2]),float(q[7]),int(q[6])])
    f,tot,N=vgmn.parse(c)
    for n in N: P[n['ch']].append(n)
    print('==',c,'canali C:',{k:len(v) for k,v in C.items()}); print('   prototipo:',{k:len(v) for k,v in sorted(P.items())}); g=[q for q in l if q[0]=='G'][0]; print('   griglia C: trovata %s, fine %s, lunga %s fase %s | prototipo riga %.1f tpl %d'%(*g[1:5],*CFG[c][:2]))
    for k,v in sorted(P.items()):
        nm=[x for x in C if ('YM3812' in x or 'YM3526' in x or 'OPL' in x) and x.endswith('ch%d'%(k+1))]
        if not nm: print('   voce',k,'manca in C'); continue
        w=C[nm[0]]; used=set(); miss=0; dt=[]; de=[]; dp=0
        for n in v:
            b=min((i for i in range(len(w)) if i not in used),key=lambda i:abs(w[i][0]-n['t0']),default=None)
            if b is None or abs(w[b][0]-n['t0'])>300: miss+=1; continue
            used.add(b); dt.append(abs(w[b][0]-n['t0'])); de.append(abs(w[b][1]-(n['t1'] or tot))); dp+=abs(w[b][2]-(69+12*math.log2(n['hz']/440)))>.6
        print('   voce',k,nm[0],'note',len(v),'mancanti',miss,'in piu',len(w)-len(used),'inizio max',max(dt,default=0),'fine: oltre 5 ms',sum(q>220 for q in de),'altezza diversa',dp)
