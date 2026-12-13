import re,sys,itertools,collections
W='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/'
NN={n:i for i,n in enumerate(['C-','C#','D-','D#','E-','F-','F#','G-','G#','A-','A#','B-'])}
for s in sys.argv[1:]:
    ev=collections.defaultdict(list)   # track -> [row,note,ins,vol,end]
    raw=[l.split() for l in open(W+f'q{s}.txt')]
    L=collections.Counter()
    for p in raw: L[int(p[2])]=max(L[int(p[2])],int(p[4]))
    base={};a=0
    for q in range(max(L)+1): base[q]=a; a+=64
    for p in raw:
        t=int(p[0]);r=base[int(p[2])]+int(p[4]);n=p[5]
        e=ev[t]
        if n=='===':
            if e and e[-1][4] is None: e[-1][4]=r
        elif n!='---' and p[6]!='00':
            if e and e[-1][4] is None: e[-1][4]=r
            e.append([r,NN[n[:2]]+12*int(n[2],16),p[6],p[10],None])
    tot=a
    for t in ev:
        if ev[t][-1][4] is None: ev[t][-1][4]=tot
    print('== ',s,'righe',tot)
    for t in sorted(ev): print('  t%d note %4d suona %3d%% altezze %d-%d strumenti %s durata media %.1f'%(t,len(ev[t]),100*sum(e[4]-e[0] for e in ev[t])/tot,min(e[1] for e in ev[t]),max(e[1] for e in ev[t]),dict(collections.Counter(e[2] for e in ev[t]).most_common(4)),sum(e[4]-e[0] for e in ev[t])/len(ev[t])))
    on={t:{e[0]:e for e in ev[t]} for t in ev}
    for x,y in itertools.combinations(sorted(ev),2):
        c=set(on[x])&set(on[y]); m=min(len(on[x]),len(on[y]))
        # rows where both sound at once
        sx=set(r for e in ev[x] for r in range(e[0],e[4])); sy=set(r for e in ev[y] for r in range(e[0],e[4]))
        ov=len(sx&sy)/max(1,min(len(sx),len(sy)))
        if len(c)>=.6*m or ov<.15: 
            sh=collections.Counter((on[x][r][2],on[y][r][2],on[y][r][1]-on[x][r][1]) for r in c)
            print('   %d+%d attacchi insieme %d/%d, forme %d, sovrapposte %d%%'%(x,y,len(c),m,len(sh),100*ov))
    # voices at once
    cnt=collections.Counter()
    for t in ev:
        for e in ev[t]:
            for r in range(e[0],e[4]): cnt[r]+=1
    print('   voci insieme:',sorted(collections.Counter(cnt[r] for r in range(tot)).items()))
    # all the notes that start on one row, as one sample: how many different, up to transposition
    rows=collections.defaultdict(list)
    for t in ev:
        for e in ev[t]: rows[e[0]].append((e[1],e[2]))
    sh=collections.Counter()
    for r,v in rows.items():
        v.sort(); sh[tuple((n-v[0][0],i) for n,i in v)]+=1
    print('   attacchi per riga',sorted(collections.Counter(len(v) for v in rows.values()).items()),'forme tutte insieme',len(sh),'di',len(rows))
