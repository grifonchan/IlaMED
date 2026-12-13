import sweep,pmx,diag,shutil
from pmx import *
B={'21':dict(span1=9,span=4,max=18,att=.08,fmin=21000),'22':dict(span1=5,span=8,max=18,att=.12,fmin=16000),'23':dict(span1=9,span=8,max=18,att=.08,fmin=16000),'24':dict(span1=9,span=8,max=18,att=.12,fmin=16000),'31':dict(span1=9,span=8,max=18,att=.05,fmin=26000)}
NM={'21':'livello1','22':'livello2','23':'livello3','24':'livello4','31':'finale'}; OUT='/mnt/Giochi/AmigaShare/prova_premix_a500/'; os.makedirs(OUT,exist_ok=True); A='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/'
def ev(code,p,filt=0):
    o=diag.lp(rd(A+f'o{code}.wav')); b=rd(p); b=diag.lp(b) if filt else b; g=rms(o); fl=diag.spec(o/g).sum(1).mean()*1e-5; return diag.cmpx(o/g,b/rms(b),fl)
for c in B:
    sz,log=pmx.build(c,dict(D,lmax=.12,keep=.98,v=0,**B[c])); print('==',NM[c],log.split('\n')[0]); print('  ',log.split('\n')[1])
    for e in ('ilmd','ilb','wav'): shutil.copy(W+f'm{c}.{e}',OUT+f'pocketgal_{NM[c]}.{e}')
    print('   premix 4 canali ',sz,ev(c,W+f'm{c}.wav'))
    sp.run([R,'a500',A+f'b{c}.ilb',W+'t.wav','0','60'],capture_output=True); print('   4 tracce, meta\' voci',os.path.getsize(A+f'b{c}.ilb'),ev(c,W+'t.wav'))
    p8=f'/mnt/Giochi/AmigaShare/prova_compatta_4/pocketgal_{NM[c]}_75'; print('   8 tracce (AGA)  ',os.path.getsize(p8+'.ilb'),ev(c,p8+'.wav',1))
    if sp.run([R,'a500',p8+'.ilb',W+'t.wav','0','60'],capture_output=True).returncode==0: print('   8 tracce su A500',ev(c,W+'t.wav'))
