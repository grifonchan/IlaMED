import struct,glob,collections,numpy as np
RO='/mnt/SSD_1Tb/Claude/IlaMED/build/pocketgal/vgm/'
OPS=[(0,3),(1,4),(2,5),(8,11),(9,12),(10,13),(16,19),(17,20),(18,21)]
def parse(code):
    f=glob.glob(RO+code+' *.vgm')[0]; d=open(f,'rb').read(); i=0x34+struct.unpack('<I',d[0x34:0x38])[0]; t=0; R=[0]*256; cur=[None]*9; notes=[]; vols=[]; tot=struct.unpack('<I',d[0x18:0x1c])[0]
    def hz(c): 
        return 3000000/72*((R[0xA0+c]|(R[0xB0+c]&3)<<8))*2.0**(((R[0xB0+c]>>2)&7)-20)
    while i<len(d):
        x=d[i]
        if x==0x66: break
        if x==0x5a:
            a,v=d[i+1],d[i+2]; old=R[a]; R[a]=v
            if 0xB0<=a<=0xB8:
                c=a-0xB0
                if v&32 and not old&32:
                    m,k=OPS[c]; p=(R[0x20+m],R[0x40+m],R[0x60+m],R[0x80+m],R[0xE0+m],R[0x20+k],R[0x40+k]&0xC0,R[0x60+k],R[0x80+k],R[0xE0+k],R[0xC0+c])
                    n=dict(ch=c,t0=t,t1=None,hz=hz(c),patch=p,tl=R[0x40+k]&63,bend=[]); cur[c]=n; notes.append(n)
                elif old&32 and not v&32 and cur[c]: cur[c]['t1']=t; cur[c]=None
                elif v&32 and cur[c] and t>cur[c]['t0']: cur[c]['bend'].append((t,hz(c)))
            elif 0xA0<=a<=0xA8 and cur[a-0xA0] and v!=old:
                n=cur[a-0xA0]
                if t==n['t0']: n['hz']=hz(a-0xA0)
                else: n['bend'].append((t,hz(a-0xA0)))
            elif a in [0x40+o[1] for o in OPS] :
                c=[o[1] for o in OPS].index(a-0x40)
                if cur[c] and v!=old: cur[c].setdefault('tls',[]).append((t,v&63))
            i+=3
        elif 0x51<=x<=0x5f: i+=3
        elif x==0x61: t+=d[i+1]|d[i+2]<<8; i+=3
        elif x==0x62: t+=735;i+=1
        elif x==0x63: t+=882;i+=1
        elif 0x70<=x<=0x7f: t+=(x&15)+1;i+=1
        elif x in(0x50,0x4f): i+=2
        else: raise Exception(hex(x))
    for n in notes:
        if n['t1'] is None: n['t1']=tot
    return f,tot,notes
if __name__=='__main__':
    import sys
    for code in sys.argv[1:]:
        f,tot,N=parse(code); print('==',code,tot,len(N))
        for c in range(9):
            v=[n for n in N if n['ch']==c]
            if not v: continue
            print(' ch',c,'note',len(v),'timbri',len(set(n['patch'] for n in v)),'TL',sorted(collections.Counter(n['tl'] for n in v).items())[:8],'con bend',sum(bool(n['bend']) for n in v),'con TL mosso',sum('tls' in n for n in v),'vib/am',collections.Counter((n['patch'][0]>>6,n['patch'][5]>>6) for n in v))
        on=sorted(set(n['t0'] for n in N)); d=np.diff(on); print('  scarti fra attacchi',collections.Counter(int(round(x/100)) for x in d).most_common(12))
        # period of the music
        s=collections.defaultdict(list)
        for n in N: s[(n['ch'],round(n['hz']),n['patch'],n['tl'])].append(n['t0'])
        cc=collections.Counter()
        for k,v in s.items():
            for a in v:
                for b in v:
                    if b>a: cc[round((b-a)/300)]+=1
        big=[(k*300,v,len([n for n in N if n['t0']+k*300<tot])) for k,v in cc.most_common(4000) if k*300>400000]
        big.sort(key=lambda q:-q[1]/max(q[2],200)); print('  periodi (campioni, note uguali, note possibili)',big[:6])
