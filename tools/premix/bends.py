from vgmn import *
for code in ('21','22','23','24','31'):
    f,tot,N=parse(code); print(code,{c:collections.Counter(round(max(abs(12*np.log2(b/n['hz'])) for t,b in n['bend'] if b>0),1) if any(b>0 for t,b in n['bend']) else 0 for n in N if n['ch']==c and n['bend']).most_common(5) for c in range(9) if any(n['ch']==c for n in N)})
