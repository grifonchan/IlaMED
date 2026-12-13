import collections,math
from vgmn import parse
def steps(n,tmin=.045):                  # [(time, semitones from the note)] where the pitch settles for at least tmin
    b=[(t,12*math.log2(h/n['hz'])) for t,h in n['bend'] if h>0]; out=[]; cur=0.
    for i,(t,s) in enumerate(b):
        e=b[i+1][0] if i+1<len(b) else n['t1']
        if e-t>=tmin*44100 and abs(s-cur)>.4: out.append((t,s)); cur=s
    return out
if __name__=='__main__':
    for c in('21','22','23','24','31'):
        f,tot,N=parse(c); R=collections.defaultdict(lambda:[0,0,0,0,[]])
        for n in N:
            r=R[(n['ch'],n['patch'][0])]; r[0]+=1; s=steps(n); r[1]+=bool(s); r[2]+=len(s); r[3]+=len(n['bend'])
            if s and len(r[4])<2: r[4].append([round(n['t0']/44100,2),round((n['t1']-n['t0'])/44100,2)]+[(round((t-n['t0'])/44100,2),round(q,1)) for t,q in s[:5]])
        print('==',c); [print('  ',k,f'{v[0]} note, {v[1]} con legato, {v[2]} passi, {v[3]} scritture di altezza',v[4]) for k,v in sorted(R.items()) if v[3]]
