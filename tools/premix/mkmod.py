"""MOD (ProTracker, M.K.) straight from what pmx.build wrote"""
import collections,math,struct,sys,os,subprocess as sp
import pmx,diag
from pmx import *
TAB=[856,808,762,720,678,640,604,570,538,508,480,453,428,404,381,360,339,320,302,285,269,254,240,226,214,202,190,180,170,160,151,143,135,127,120,113]
def mkmod(txt,out,title):
    I={};C=[]
    for l in open(txt):
        p=l.split()
        if p[0]=='T': nt,b,tpl,rows=map(int,p[1:])
        elif p[0]=='I': I[int(p[1])]=dict(raw=open(p[2],'rb').read(),rate=int(p[3]),ls=int(p[4]),ll=int(p[5]))
        else: C.append(list(map(int,p[1:])))
    assert len(I)<=31 and nt<=4
    hz=lambda i,n:I[i]['rate']*2**((n-13)/12)
    st={}
    for i in I:                                   # finetune that puts the notes on ProTracker's table
        ns=sorted(set(c[2] for c in C if c[3]==i)); best=None
        for ft in range(-8,8):
            e=0;m={}
            for n in ns:
                x=12*math.log2(856/(PAL/hz(i,n)))-ft/8; k=round(x); m[n]=k; e=max(e,abs(x-k)+(10 if not 0<=k<36 else 0))
            if best is None or e<best[0]: best=(e,ft,m)
        st[i]=best; v=collections.Counter(c[4] for c in C if c[3]==i); I[i]['vol']=v.most_common(1)[0][0]
    npat=(rows+63)//64; pat=[bytearray(1024) for _ in range(npat)]; lost=0
    def put(r,t,s,per,fx,arg): o=(r%64)*16+t*4; pat[r//64][o:o+4]=bytes([(s&0xf0)|(per>>8),per&255,((s&15)<<4)|fx,arg])
    used={}
    for r,t,n,i,vol,cmd,arg,_,_ in C:
        fx=(0,0)
        if n:
            if vol!=I[i]['vol']:
                fx=(12,vol); lost+=cmd!=0
            elif cmd: fx=(10,arg)
            put(r,t,i,TAB[st[i][2][n]],*fx)
        elif vol>=0: put(r,t,0,0,12,vol)          # the level at the row's start wins over the slide
        elif cmd: put(r,t,0,0,10,arg)
        used[(r,t)]=1
    free=lambda r:[t for t in range(4) if (r,t) not in used]
    f=free(0) or free(1) 
    def force(p,r,fx,arg,busy):                   # a command the song cannot do without: an empty slot, else a slide's, else a volume's
        cost=lambda t:(t in busy,{0:0 if p[r*16+t*4+3]==0 else 3,10:1,12:2}.get(p[r*16+t*4+2]&15,3)); t=min(range(4),key=cost)
        p[r*16+t*4+2]=p[r*16+t*4+2]&0xf0|fx; p[r*16+t*4+3]=arg; return t
    t1=force(pat[0],0,15,tpl,[]); force(pat[0],0,15,round(b/100),[t1]); spd=2
    if rows%64: force(pat[-1],(rows-1)%64,13,0,[])
    d=title.encode()[:20].ljust(20,b'\0')
    for i in range(1,32):
        if i in I:
            x=I[i]; raw=x['raw']+b'\0'*(len(x['raw'])&1); x['raw']=raw
            d+=f'premix {i:02d}'.encode().ljust(22,b'\0')+struct.pack('>HBBHH',len(raw)//2,st[i][1]&15,x['vol'],x['ls']//2,x['ll']//2 if x['ll'] else 1)
        else: d+=bytes(22)+struct.pack('>HBBHH',0,0,0,0,1)
    d+=bytes([npat,127])+bytes(range(npat)).ljust(128,b'\0')+b'M.K.'+b''.join(pat)+b''.join(I[i]['raw'] for i in sorted(I)); open(out,'wb').write(d)
    print(f'  {os.path.basename(out)}: {len(d)} byte, {npat} pattern, {len(I)} sample, BPM {round(b/100)} TPL {tpl} (slot {spd}), errore di nota massimo {max(s[0] for s in st.values())*100:.0f} cent, slide persi {lost}')
if __name__=='__main__':
    B={'21':(dict(span1=9,span=4,max=18,att=.08,fmin=21000),'Pocket Gal livello 1'),
       '22':(dict(groups=[[1,2,6,7],[0,5],[3],[4]],span1=9,span=4,max=18,att=.12,fmin=16000),'Pocket Gal livello 2'),
       '23':(dict(groups=[[0,5,6,7],[2],[1,3],[4]],span1=9,span=8,max=18,att=.08,fmin=16000),'Pocket Gal livello 3'),
       '24':(dict(groups=[[0,1,2,3],[6,7],[4],[5]],row=2562,tpl=3,span1=9,span=8,max=18,att=.08,fmin=16000),'Pocket Gal livello 4'),
       '31':(dict(groups=[[0,1],[8,4],[2,3],[6,7]],row=2399,tpl=3,span1=9,span=8,max=18,att=.12,fmin=16000),'Pocket Gal finale')}
    B['21'][0].update(fmin=22000,fsp=7)
    OUT='/mnt/Giochi/AmigaShare/prova_premix_a500/mod/'; os.makedirs(OUT,exist_ok=True); A='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/'
    def tempo(row):                               # the ticks per row whose BPM is nearest to a whole number
        return min((t for t in range(3,9) if 60<44100*2.5*t/row<=255),key=lambda t:(round(abs(round(44100*2.5*t/row)/(44100*2.5*t/row)-1)*2000),-t))
    GR={'21':5675.75,'22':4624.25,'23':1973.5,'24':2562.25,'31':2399.0}
    d=W+'mod/'; os.makedirs(d,exist_ok=True)
    for c in B:
        for k in range(9):
            if not os.path.exists(d+f's{c}_{k}.wav'): os.symlink(W+f's{c}_{k}.wav',d+f's{c}_{k}.wav')
    if not os.path.exists(d+'mk'): os.symlink(W+'mk',d+'mk')
    pmx.W=d
    for c,(o,t) in B.items():
        sz,_=pmx.build(c,dict(D,lmax=.12,keep=.98,v=0,**o)); il=rd(d+f'm{c}.wav'); NM={'21':'livello1','22':'livello2','23':'livello3','24':'livello4','31':'finale'}; [__import__('shutil').copy(d+f'm{c}.{x}',OUT+f'../pocketgal_{NM[c]}.{x}') for x in ('ilmd','ilb','wav')]; _=pmx.build(c,dict(D,lmax=.12,keep=.98,v=0,**dict(o,onefx=1,tpl=tempo(GR[c])))); m=OUT+t.lower().replace(' ','_')+'.mod'; mkmod(d+f'm{c}.txt',m,t)
        sp.run([R,'bake',m,d+'t.ilb'],capture_output=True); sp.run([R,'a500',d+'t.ilb',m[:-4]+'.wav','0','60'],capture_output=True)
        x=diag.lp(rd(A+f'o{c}.wav')); b=rd(m[:-4]+'.wav'); g=rms(x); fl=diag.spec(x/g).sum(1).mean()*1e-5; e=lambda b:diag.cmpx(x/g,b/rms(b),fl)
        print('   MOD ',e(b)); print('   ILBK',sz,e(il))
