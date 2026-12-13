import sys
from pmx import *
from scipy.signal import lfilter
def lp(x): a=1-math.exp(-2*math.pi*4421/44100); return lfilter([a],[1,a-1],x)     # the A500's fixed output filter
N_=2048;H=512;fr=np.fft.rfftfreq(N_,1/44100);ed=50*2**(np.arange(0,8.6,1/6))
def spec(x):
    i=np.arange(0,len(x)-N_,H)[:,None]+np.arange(N_); s=np.abs(np.fft.rfft(x[i]*np.hanning(N_)))**2; c=np.cumsum(np.c_[np.zeros(len(s)),s],1); a=np.searchsorted(fr,ed); return np.array([c[:,max(q,p+1)]-c[:,p] for p,q in zip(a[:-1],a[1:])]).T
def cmpx(a,b,fl):
    O,Q=10*np.log10(spec(a)+fl),10*np.log10(spec(b)+fl); best=None
    for off in range(-8,9):
        x=max(0,off);y=max(0,-off);m=min(len(O)-x,len(Q)-y); d=Q[y:y+m]-O[x:x+m]; e=abs(d).mean()
        if best is None or e<best[0]: best=(e,off,d,O[x:x+m],Q[y:y+m])
    e,off,d,o,q=best; pk=np.maximum(o.max(1),o.max()-35)[:,None]; m=np.maximum(o,q)>pk-40; av=lambda z,k:(z*m)[:,k].sum()/max(m[:,k].sum(),1)
    lo=ed[:-1]<500;hi=ed[:-1]>4000;mi=~lo&~hi; return f'{av(abs(d),slice(None)):.2f} (b {av(abs(d),lo):.2f} m {av(abs(d),mi):.2f} a {av(abs(d),hi):.2f}) media b {av(d,lo):+.1f} m {av(d,mi):+.1f} a {av(d,hi):+.1f}'
def report(code,per=True):
    f,tot,N=parse(code); st=stems(code,f,tot); gr=CFG[code][2]; n=44100*60; full=sum(st.values())[:n]; b=rd(W+f'm{code}.wav'); ga=rms(full); gb=rms(b); fl=spec(full/ga).sum(1).mean()*1e-5
    print(code,'A500 ',cmpx(full/ga,b/gb,fl))
    if per:
        for g,ch in enumerate(gr):
            sp.run([R,'a500',W+f'm{code}.ilb',W+'t.wav','0','60','0',str(1<<g)],capture_output=True); x=rd(W+'t.wav'); o=sum(st[c] for c in ch)[:n]
            print('   canale',g+1,ch,'livello %.1f -> %.1f'%(20*math.log10(rms(o)/ga+1e-9),20*math.log10(rms(x)/gb+1e-9)),cmpx(o/ga,x/gb,fl))
if __name__=='__main__':
    for c in sys.argv[1:]: report(c)
