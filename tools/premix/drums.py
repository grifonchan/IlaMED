from pmx import *
import collections
for c in('21','22','23','24','31'):
    f,tot,N=parse(c); st=stems(c,f,tot); G=collections.defaultdict(list)
    for n in N: G[n['patch']].append(n)
    print('==',c,len(N),'note')
    for p,v in sorted(G.items(),key=lambda q:-len(q[1])):
        ch=collections.Counter(n['ch'] for n in v); s=[int(round(12*math.log2(n['hz']/440)))+69 for n in v]
        T=[];F=[];B=[]
        for n in v[:40]:
            x=st[n['ch']][n['t0']:n['t0']+13000]
            if len(x)<8000: continue
            e=np.sqrt(np.convolve(x*x,np.ones(441)/441,'same')); k=e.argmax(); q=np.where(e[k:]<e[k]*.1)[0]; T.append((q[0] if len(q) else 13000)/44.1)
            S=np.abs(np.fft.rfft(x[:8192]*np.hanning(8192)))+1e-3; F.append(np.exp(np.log(S[20:2000]).mean())/S[20:2000].mean()); fr=np.fft.rfftfreq(8192,1/44100); B.append((S*S*fr).sum()/(S*S).sum())
        L=sorted((n['t1']-n['t0'])/44.1 for n in v)
        md=lambda a:sorted(a)[len(a)//2] if a else 0
        print(f"  {hash(p)&0xffff:04x} {len(v):4d} note, {len(set(s)):2d} altezze {min(s)}-{max(s)}, canali {dict(ch)}, calo a -20 dB {md(T):4.0f} ms, tenuta {md(L):4.0f} ms, rumore {md(F):.2f}, centro {md(B):5.0f} Hz, fb {p}"[:260])
