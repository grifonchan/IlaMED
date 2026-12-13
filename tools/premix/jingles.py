"""Pocket Gal's short pieces, with the finale's recipe. jingles.py tag "dict(extra)" [codes]"""
import sys,os,glob,subprocess as sp,concurrent.futures as cf
import pmx2p as P,rt,t6
# code: row, tpl, columns (the last is Paula channel 4), bass
J={'25':(5114,6,[[0,1],[2],[4],[3]],2),'26':(7629,9,[[2,5,6,7],[1],[0,4],[3]],1),'27':(3748,4,[[0],[5,7,8],[1],[6,2,3,4]],5),'28':(6836,8,[[0,1],[4,6,7],[2,3],[5]],4),
 '29':(4794,5,[[1,5,6,7],[0],[3],[2,4]],0),'2A':(4782,5,[[0,5,6,7],[1],[3,4],[2]],1),'2B':(1867,2,[[0,1,2,3],[4,7],[6],[5]],4),'2C':(2698,3,[[0,1,2],[4,6],[3],[5]],4),
 '2D':(5110,6,[[0,1,2],[5,7],[3],[6,4]],5),'2F':(4783,5,[[0,1],[6],[2,3,4,5],[7]],6),'30':(3567,4,[[2,3,4],[1],[6],[0]],1)}
L=dict(rt=1,lmin=.03,lmax=.1,amax=.12,lcost=100,fmax=14500,fmix=14000,fmin=12000,clean=1,lpx=1,keyoff=1,alluse=1,att=.15,chatt=.55,sounding=1,quietend=1)
A='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/abw/'
def one(c,tag,x):
    r,t,g,b=J[c]; P.CFG[c]=(r,t,g); rt.GG[c]=g; rt.BASS[c]=b; t6.O[c]=dict(span1=9,span=8,att=.12,fmin=16000)
    if not os.path.exists(A+f'o{c}.wav'): sp.run([P.R,'vgm',glob.glob(f'/mnt/SSD_1Tb/Claude/IlaMED/build/pocketgal/vgm/{c} *.vgm')[0],A+f'o{c}.wav','60'],capture_output=True)
    o={**L,'bal':{b:-6},**x}; o.update(x.get(c,{})); [o.pop(k,None) for k in J]
    with open(rt.B+f'{tag}_{c}.txt','w') as f: sys.stdout=f; rt.go(c,tag,**o)
if __name__=='__main__':
    tag=sys.argv[1]; x=eval(sys.argv[2]) if len(sys.argv)>2 else {}; C=sys.argv[3:] or list(J)
    if len(C)>1: ps=[(c,sp.Popen([sys.executable,__file__,tag,repr(x),c],stderr=sp.PIPE,text=True)) for c in C]; [print(c,(p.communicate()[1] or '')[-300:]) for c,p in ps if p.wait() or 0]
    else: one(C[0],tag,x)
