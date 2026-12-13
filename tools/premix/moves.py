"""Which instruments change timbre while they are held (as the soft chord of level 2 does): brightness and level every 60 ms, from the chip's single channels"""
import sys,numpy as np,collections
from pmx2p import rd,parse
H=2646; w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100); m=(fr>60)&(fr<8000)
for c in sys.argv[1:]:
    f,tot,N=parse(c); g=collections.defaultdict(list)
    for n in N:
        if n.get('patch') and n['ch']<8+(c=='31') and n['t1']-n['t0']>.3*44100: g[(n['ch'],n['patch'][0])].append(n)
    for k,v in sorted(g.items()):
        x=rd(f's{c}_{k[0]}.wav'); rows=[]
        for n in v[:60]:
            r=[]
            for i in range(int(min(1.2,(n['t1']-n['t0'])/44100)/.06)):
                y=x[n['t0']+i*H:n['t0']+(i+1)*H]
                if len(y)<H: break
                s=abs(np.fft.rfft(y*w))**2; e=s[m].sum(); r.append((10*np.log10(e+1),(s[m]*fr[m]).sum()/(e+1)/n['hz']))
            rows.append(r)
        L=max(map(len,rows)); q=[[r[i] for r in rows if len(r)>i] for i in range(L)]
        l=[np.median([a[0] for a in z]) for z in q]; b=[np.median([a[1] for a in z]) for z in q]; d=b[2:] or b
        print(c,k,f'{len(v):3d} note  var. brillantezza dopo 0,12 s x{max(d)/max(min(d),.01):.1f}  ',' '.join('%.1f'%a for a in b),' | dB',' '.join('%.0f'%(a-max(l)) for a in l))
