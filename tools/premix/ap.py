"""the mixes that hold the moving chord: how long, how often"""
import sys,rt,pmx2p as P
import os
for k in range(9):
    if os.path.exists(f's24_{k}.wav') and not os.path.exists(f'ap_24/s24_{k}.wav'): os.symlink(os.path.abspath(f's24_{k}.wav'),f'ap_24/s24_{k}.wav')
if not os.path.exists('ap_24/mk'): os.symlink(os.path.abspath('mk'),'ap_24/mk')
P.W=os.path.abspath('ap_24')+'/'
P.build('24',{**dict(P.D,lmax=.12,keep=.98,v=0,**rt.t6.O['24']),**dict(groups=[[0,1,2,(4,118)],[3,(4,113)],[6],[5,7]],budget=1e9,nmax=9999,span=12,span1=14,fmin=13000,satt=.1,fmix=16574,rt=0,fmax=16574,keyoff=1,bal={6:-7})})
for a in sorted(P.SINGLES['allv'],key=lambda a:-max(e['te']-e['t'] for e in a['v'])):
    p=sorted(set(n['patch'][0] for n in a['ex']['ns']))
    if 86 in p: print(p,[round((e['te']-e['t'])/44100,2) for e in a['v']],'fs',int(a['fs']),'byte',len(a['y']),'eta',round(max((a['ex']['t']-n.get('on',n['t0']))/44100 for n in a['ex']['ns']),2))
