"""Per instrument, along the note: level against the original at several times, absolute (one gain for the whole song)"""
import sys,collections,numpy as np,math
from pmx2p import parse,rd
import ver0 as V
def run(c,wavs,ts=(0.01,.2,.4,.7,1.0)):
    f,tot,N=parse(c); st={k:rd(f's{c}_{k}.wav') for k in range(9) }; W=[V.rd(w)[0] for w in wavs]; o=V.rd(f'../abw/o{c}.wav')[0]; H=6144; w=np.hanning(H); D=collections.defaultdict(lambda:collections.defaultdict(list))
    F=lambda x,p:abs(np.fft.rfft(x[p:p+H]*w))**2
    for n in N:
        for ti in ts:
            p=n['t0']+int(ti*44100)
            if p+H*.7>n['t1'] and ti>ts[0] or p+H>59*44100: continue
            S=[F(st[k],p) if len(st[k])>=p+H else np.zeros(H//2+1) for k in range(9)]; own=S[n['ch']]; oth=sum(S)-own; m=(own>6*oth)&(own>own.max()*.003)
            if m.sum()<2 or own.max()<1e4: continue
            m2=np.convolve(m,np.ones(3),'same')>0; D[(n['ch'],n['patch'][0])][ti].append([own[m].sum()]+[F(x,p-441)[m2].sum() for x in W]+[F(o,p)[m2].sum()])
    allr=np.array([r for k in D for r in D[k][ts[0]]]); g=np.median(10*np.log10(allr[:,1:]/allr[:,:1]),0)
    for k in sorted(D):
        print(k); 
        for ti in ts:
            r=np.array(D[k][ti])
            if len(r): q=10*np.log10(r[:,1:]/r[:,:1])-g; print(f'   {ti:4.2f}s x{len(r):3d} liv {10*np.log10(r[:,0].mean()):4.0f} ',' '.join('%+6.1f'%v for v in np.median(q,0)))
if __name__=='__main__': print('colonne:',*[w.split('/')[-1][:22] for w in sys.argv[2:]],'originale'); run(sys.argv[1],sys.argv[2:])
