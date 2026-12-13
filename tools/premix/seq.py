import sys,bisect
S=sys.argv[1]; CLK=7093790.
def load(p): return [(int(a)/CLK,int(b,16),int(c,16)) for a,b,c in (l.split() for l in open(S+p))]
def notes(ev,t0,t1):                      # per channel 0-2: period writes (time, value)
    out=[]
    for ch in range(3):
        r=0xA6+16*ch; out.append([(t,v) for t,a,v in ev if a==r and t0<=t<t1])
    return out
ref=load('/g2.log'); A=notes(ref,29,60)
print('eventi nel riferimento',[len(a) for a in A])
def starts(a): return a
for p,t0,t1 in(('/g3.log',3,8),('/g3.log',10,14),('/g3.log',18,20),('/g3.log',20,26)):
    B=notes(load(p),t0,t1); 
    for ch in range(3):
        a,b=A[ch],B[ch]; best=(0,0)
        for k in range(min(6,len(b))):    # skip writes before the song starts
            n=0
            while n<len(a) and k+n<len(b) and a[n][1]==b[k+n][1]: n+=1
            best=max(best,(n,k))
        n,k=best
        if n<2: print(p,t0,'canale',ch+1,'NESSUNA CORRISPONDENZA',[v for _,v in a[:6]],[v for _,v in b[:6]]); continue
        d=[(b[k+i][0]-b[k][0])-(a[i][0]-a[0][0]) for i in range(n)]
        print(p,t0,'canale',ch+1,f'uguali {n} di {len(b)-k}, scarto di tempo {min(d)*1000:+.1f}..{max(d)*1000:+.1f} ms')
