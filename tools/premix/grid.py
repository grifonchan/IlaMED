from vgmn import *
for code,lo,hi in (('21',1850,6000),('22',2200,4800),('23',1900,6100),('24',1600,5300),('31',1500,5000)):
    f,tot,N=parse(code); t=np.array([n['t0'] for n in N]); res=[]
    for rr in np.arange(lo,hi,.25):
        ph=np.angle(np.exp(2j*np.pi*t/rr).sum())/(2*np.pi)*rr; e=np.abs((t-ph+rr/2)%rr-rr/2); res.append((float(np.mean(e>735)),float(e.mean()),float(rr)))
    res.sort(key=lambda q:q[0]+q[1]/5000-q[2]/60000); out=[]
    for q in res:
        if all(abs(q[2]-p[2])>25 for p in out): out.append(q)
        if len(out)==6: break
    print(code,[(round(a,3),round(b),c) for a,b,c in out])
