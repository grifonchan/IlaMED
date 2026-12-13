import pmx
from mkmod import *
d=W+'g50/'
for k in range(9):
    if not os.path.exists(d+f's22_{k}.wav'): os.symlink(W+f's22_{k}.wav',d+f's22_{k}.wav')
if not os.path.exists(d+'mk'): os.symlink(W+'mk',d+'mk')
pmx.W=d; print(pmx.build('22',dict(D,lmax=.12,keep=.98,v=0,groups=[[1,2,6,7],[0,5],[3],[4]],span1=7,span=4,max=18,att=.08,fmin=22000,fsp=7))[1])
