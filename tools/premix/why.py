import struct,glob
M='/mnt/Giochi/AmigaShare/prova_premix_a500/mod/'
for p in sorted(glob.glob(M+'*.mod')):
    d=open(p,'rb').read(); n=d[950]; use={}
    for o in range(1084,1084+1024*n,4):
        s=(d[o]&0xf0)|(d[o+2]>>4); per=((d[o]&15)<<8)|d[o+1]
        if s and per: use.setdefault(s,[]).append(3546895/per)
    print(p.split('/')[-1],'sample: durata prima del loop, loop (ms), lettura kHz min-max, note')
    for i in range(31):
        L,ft,v,ls,ll=struct.unpack('>HBBHH',d[42+30*i:50+30*i])
        if L and i+1 in use:
            r=sorted(use[i+1]); m=r[len(r)//2]; print(f'   {i+1:2d} {L*2:6d} byte  {(ls*2 if ll>1 else L*2)/m*1000:5.0f}  loop {ll*2/m*1000 if ll>1 else 0:5.1f}  {r[0]/1000:4.1f}-{r[-1]/1000:4.1f}  {len(r)}')
