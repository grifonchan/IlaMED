import sys,struct,collections,os
for p in sys.argv[1:]:
    d=open(p,'rb').read(); nch=4
    ins=[]
    for i in range(31):
        o=20+30*i; L,ft,v,ls,ll=struct.unpack('>HbBHH',d[o+22:o+30]); ins.append((L*2,v,ls*2,ll*2))
    np=max(d[952:952+128])+1; per=collections.defaultdict(list)
    for c in range(np*64*4):
        b=d[1084+4*c:1088+4*c]; s=(b[0]&0xf0)|b[2]>>4; q=(b[0]&15)<<8|b[1]
        if s and q: per[s].append(3546895/q)
    print(os.path.basename(p),os.path.getsize(p))
    tot=0
    for i,(L,v,ls,ll) in enumerate(ins,1):
        if per[i]:
            r=sorted(per[i]); m=r[len(r)//2]
            print('  %2d len %6d loop %6d+%5d vol %2d  note %4d  Hz %5d-%5d med %5d  attacco %.2fs'%(i,L,ls,ll if ll>2 else 0,v,len(r),r[0],r[-1],m,(ls if ll>2 else L)/m))
