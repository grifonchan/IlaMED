import re,sys
s=open(sys.argv[1],encoding='latin1').read(); r=[]
for n in sys.argv[2:]:
    m=re.search(rf"(?m)^{n}\s+[AE]:([0-9A-Fa-f]+)",s); r.append(str(int(m[1],16)) if m else 'MANCA_'+n)
print(','.join(r))
