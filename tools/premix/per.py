from vgmn import *
import bisect
def match(N,T,tol=250):
    by=collections.defaultdict(list)
    for n in N: by[(n['ch'],round(12*np.log2(n['hz']/440)),n['patch'],n['tl'])].append(n['t0'])
    ok=tot=0; bad=[]
    for n in N:
        if n['t0']<T: continue
        tot+=1; v=by[(n['ch'],round(12*np.log2(n['hz']/440)),n['patch'],n['tl'])]; i=bisect.bisect(v,n['t0']-T-tol)
        if i<len(v) and abs(v[i]-n['t0']+T)<=tol: ok+=1
        else: bad.append(n['t0'])
    return ok,tot,bad
L={'21':2270452,'22':2960138,'23':4541818,'24':3362047,'31':None}
for code in L:
    f,tot,N=parse(code); c=collections.Counter()
    ref=[n for n in N]
    # candidate periods: differences between like notes of the rarest kinds
    s=collections.defaultdict(list)
    for n in N: s[(n['ch'],round(12*np.log2(n['hz']/440)),n['patch'],n['tl'])].append(n['t0'])
    for k,v in s.items():
        if len(v)<60:
            for i,a in enumerate(v):
                for b in v[i+1:]: c[round((b-a)/400)*400]+=1
    res=[]
    for k,_ in c.most_common(300):
        if k>300000:
            ok,t,bad=match(N,k,500)
            if t>80: res.append((ok/t,k,ok,t))
    res.sort(reverse=True); print(code,'tot',tot,'migliori',[(round(a,3),k,o,t) for a,k,o,t in res[:6]])
    if L[code]: print('   loop del VGM',L[code],match(N,L[code],500)[:2])
