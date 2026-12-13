# per channel: original solo against our solo in the ILBK player, levels kept relative to each whole mix
import sys,os,subprocess as sp,wave,numpy as np
os.chdir('/mnt/SSD_1Tb/Claude/IlaMED'); W='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/'; R='build/host/ilarender'
vgm,tag=sys.argv[1],sys.argv[2]
def run(a,**e): return sp.run([R]+a,env={**os.environ,**e},capture_output=True,text=True).stdout
def rd(p):
    w=wave.open(p); return np.frombuffer(w.readframes(w.getnframes()),'<i2').reshape(-1,w.getnchannels()).mean(1).astype(float)
out=run(['vgm2ilmd',vgm,W+'c.ilmd'],ILA_V2S_KEEP='1',ILA_CHANMAP='1',**({} if tag=='norm' else {'ILA_V2S_SMALL':sys.argv[3] if len(sys.argv)>3 else '75'}))
run(['bake',W+'c.ilmd',W+'c.ilb']); run(['ilbplay',W+'c.ilb',W+'c.wav','0','60']); run(['vgmwav' if 0 else 'vgm',vgm,W+'co.wav','60'])
A,B=rd(W+'co.wav'),rd(W+'c.wav'); ga,gb=(A**2).mean()**.5,(B**2).mean()**.5
N=2048;H=512;f=np.fft.rfftfreq(N,1/44100); edges=50*2**(np.arange(0,8.6,1/6))
def spec(x):
    i=np.arange(0,len(x)-N,H)[:,None]+np.arange(N); s=np.abs(np.fft.rfft(x[i]*np.hanning(N)))**2
    c=np.cumsum(np.c_[np.zeros(len(s)),s],1); a=np.searchsorted(f,edges); return np.array([c[:,max(q,p+1)]-c[:,p] for p,q in zip(a[:-1],a[1:])]).T
fl=spec(A/ga).sum(1).mean()*1e-5
for l in out.splitlines():
    if not l.startswith('MAP'): continue
    _,c,i,ch,tr,n=l.split()[:6]
    if int(n)==0 or int(tr)<0: continue
    run(['vgm',vgm,W+'cs1.wav','60'],ILA_VGM_ONLY=f'{c},{i},{ch}'); run(['ilbplay',W+'c.ilb',W+'cs2.wav','0','60'],ILA_SOLO=tr)
    a,b=rd(W+'cs1.wav')/ga,rd(W+'cs2.wav')/gb; O,Q=10*np.log10(spec(a)+fl),10*np.log10(spec(b)+fl); best=None
    for off in range(-12,13):
        x=max(0,off);y=max(0,-off);m=min(len(O)-x,len(Q)-y); d=Q[y:y+m]-O[x:x+m]; e=abs(d).mean()
        if best is None or e<best[0]: best=(e,off,d,O[x:x+m],Q[y:y+m])
    e,off,d,o,q=best; pk=np.maximum(o.max(1),o.max()-35)[:,None]; m=np.maximum(o,q)>pk-35
    lv=lambda x:10*np.log10((x**2).mean()+1e-9); av=lambda z,k:(z*m)[:,k].sum()/max(m[:,k].sum(),1); lo=edges[:-1]<500;hi=edges[:-1]>4000;mi=~lo&~hi
    print(f'ch{int(ch)+1} note {n} livello {lv(a):6.1f} -> {lv(b):6.1f} | errore {av(abs(d),slice(None)):.2f} (b {av(abs(d),lo):.2f} m {av(abs(d),mi):.2f} a {av(abs(d),hi):.2f}) media {av(d,lo):+.1f} {av(d,mi):+.1f} {av(d,hi):+.1f} off {off}')
