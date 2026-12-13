"""Note delays (1Fx0, which ILBK does not have) as shorter rows: the row is cut where the note falls, with the speed (09) changed on the way"""
def split(fn):
    L=open(fn).read().split('\n'); T=[l for l in L if l[:1]=='T'][0].split(); nt,b,tpl,rows=map(int,T[1:]); head=[l for l in L if l[:1]=='I']; C={}
    for l in L:
        if l[:1]=='C': q=list(map(int,l.split()[1:])); C.setdefault(q[0],{})[q[1]]=q         # the last one written to a cell stands, as in mk
    out=[]; n=0; sp=tpl
    for r in range(rows):
        c=C.get(r,{}); cuts=sorted({0}|{q[8]>>4 for q in c.values() if q[7]==31 and 0<(q[8]>>4)<tpl}); 
        for i,a in enumerate(cuts):
            ln=(cuts[i+1] if i+1<len(cuts) else tpl)-a; cell={}
            for t,q in c.items():
                d=q[8]>>4 if q[7]==31 else 0
                if d==a: cell[t]=[n,t]+q[2:7]+[0,0]
                elif d<a and q[5]==13: cell[t]=[n,t,0,0,-1,13,q[6],0,0]                              # the slide goes on
            if ln!=sp: cell.setdefault(0,[n,0,0,0,-1,0,0,0,0]); cell[0][7:9]=[9,ln]; sp=ln
            out+=cell.values(); n+=1
    open(fn,'w').write('\n'.join([f'T {nt} {b} {tpl} {n}']+head+['C '+' '.join(map(str,q)) for q in out])+'\n'); return rows,n
