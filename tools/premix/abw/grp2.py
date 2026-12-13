import re,sys,collections,itertools
W='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/'
NN={n:i for i,n in enumerate(['C-','C#','D-','D#','E-','F-','F#','G-','G#','A-','A#','B-'])}
def load(s):
    ins={}
    for l in open(W+f'i{s}.txt'):
        m=re.match(r'\s+([0-9A-F]{2}) \S+\s+(YM\d+) (\d+) .*? vol (\d+)',l)
        if m:
            tr=re.search(r' tr (-?\d+)',l); ins[m[1]]=(m[2]+'/'+m[3],int(m[4]),int(tr[1]) if tr else 0)
    raw=[l.split() for l in open(W+f'q{s}.txt')]; mr=64
    ev=collections.defaultdict(list)
    for p in raw:
        t=int(p[0]);r=int(p[2])*64+int(p[4]);n=p[5];e=ev[t]
        if n=='===':
            if e and e[-1][4] is None:e[-1][4]=r
        elif n!='---' and p[6] in ins:
            if e and e[-1][4] is None:e[-1][4]=r
            q=ins[p[6]]; v=int(p[10]); e.append([r,NN[n[:2]]+12*int(n[2],16)+q[2],q[0],q[1] if v<0 else v,None])
    for t in ev:
        if ev[t][-1][4] is None: ev[t][-1][4]=ev[t][-1][0]+8
    return ev
def shapes(ev,g,agew=1):
    on=sorted(set(e[0] for t in g for e in ev[t])); c=collections.Counter(); lens=collections.defaultdict(int)
    for i,r in enumerate(on):
        nx=on[i+1] if i+1<len(on) else r+16; v=[]
        for t in g:
            for e in ev[t]:
                if e[0]<=r<e[4]:
                    a=r-e[0]; v.append((e[1],e[2],e[3],0 if a==0 else 1 if a<4 else 2))
        if not v: continue
        m=min(x[0] for x in v); top=max(x[2] for x in v) or 1
        k=tuple(sorted((x[0]-m,x[1],round(x[2]*4/top),x[3]) for x in v)); c[(k,m//12 if 0 else 0)]+=1
        lens[(k,0)]=max(lens[(k,0)],min(nx,max(e[4] for t in g for e in ev[t] if e[0]<=r<e[4]))-r)
    return c,lens
def part(s,groups):
    ev=load(s); tot=0
    for g in groups:
        c,l=shapes(ev,g); n=sum(c.values()); top=[x for _,x in c.most_common()]; k=0;a=0
        for x in top:
            a+=x;k+=1
            if a>=.95*n: break
        print('  ',s,g,'eventi',n,'forme',len(c),'| per il 95%:',k,'| primi',top[:8]); tot+=len(c)
    print('  totale forme',tot)
if __name__=='__main__':
    part('21',[(0,1,2,6),(0,1,2),(5,4),(5,),(7,),(3,),(3,4)]); part('22',[(2,3,5,6),(0,),(4,7),(1,),(0,1)])
    part('23',[(0,),(1,),(2,7),(2,7,5,6),(3,),(3,4)]); part('24',[(4,5,6),(0,1),(0,2),(3,7),(1,),(2,)]); part('31',[(0,5),(1,4),(0,1,4,5),(2,3),(8,9),(7,6),(6,)])
