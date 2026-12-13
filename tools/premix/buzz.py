"""Metal in the held chords of level 1: energy between the partials, and what beats at the loop's rate (6-30 Hz), against the original"""
import sys,wave,numpy as np
from vgmn import parse
from pmx2p import rd
f,tot,N=parse('21'); S=60*44100; st=[rd(f's21_{k}.wav')[:S]*(10**(-7/20) if k==1 else 1) for k in range(8)]; ref=sum(st)
def wv(p): w=wave.open(p); return np.frombuffer(w.readframes(S),'<i2').reshape(-1,2).astype(float)[:,int(sys.argv[1])]
V=[n for n in N if n['ch']==5 and n['t1']-n['t0']>.35*44100 and n['t0']<S-60000]; H=int(.3*44100); w=np.hanning(H); fr=np.fft.rfftfreq(H,1/44100)
own=st[0]+st[3]+st[5]+st[6]+st[7]
for nme,x in [('originale',own)]+[(p.split('/')[0],wv(p)) for p in sys.argv[2:]]:
    a=[];b=[]
    for n in V:
        i=n['t0']+int(.06*44100); y=x[i:i+H]; s=abs(np.fft.rfft(y*w))**2; m=np.zeros(len(fr),bool)
        for q in N:
            if q['ch'] in (0,5,6,7) and q['t0']<i+H and q['t1']>i:
                for h in range(1,40): m|=abs(fr-q['hz']*h/2)<14
        r=(fr>600)&(fr<6000); a.append(10*np.log10(s[r&~m].sum()/s[r].sum()))
        F=np.fft.rfft(y); F[(fr<1500)|(fr>6000)]=0; e=abs(np.fft.irfft(F,H)); e=np.convolve(e,np.ones(220)/220,'same')[300:-300:44]; e=e-np.polyval(np.polyfit(range(len(e)),e,2),range(len(e))); E=abs(np.fft.rfft(e*np.hanning(len(e)))); ff=np.fft.rfftfreq(len(e),44/44100); b.append(E[(ff>6)&(ff<30)].sum()/(abs(F)[(fr>1500)&(fr<6000)].std()+1))
    print('%-10s'%nme,len(V),'fra le armoniche %.1f dB'%np.mean(a),' battito %.2f'%np.mean(b))
