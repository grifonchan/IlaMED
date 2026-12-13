"""The five Pocket Gal songs the user chose, as recipes. python3 chosen.py [codes] rebuilds them (tag 'ok') and compares with the files that were heard."""
import subprocess,sys,os,hashlib
T=os.path.dirname(os.path.abspath(__file__)); B='/mnt/SSD_1Tb/Claude/IlaMED/build/premix/pmx/'
REC={'21':('g6',"rt=1,bal={1:-7},groups=[[2],[7,6,5,0,3],[4],[1]],att=.08,chatt=1,clean=1,lpx=1,lmin=.03,lmax=.1,keyoff=1,fmin=13000,fmax=14000,fmix=13500,emph=0,amax=.09,lcost=150"),
 '22':('z4',"rt=0,bal={0:-4},whole=4,keyoff=1,att=.12,agek=1,groups=[[1,2,6,7,5],[0],[3],[4]],fmin=13000"),
 '23':('b1',"rt=1,bal={2:-4},lmin=.03,lmax=.1,amax=.12,lcost=100,fmax=14500,fmix=14000,fmin=12000,clean=1,lpx=1,keyoff=1,alluse=1,att=.15,chatt=.55"),
 '24':('x1',"rt=1,bal={6:-7},groups=[[0,1,2,(4,118)],[3,(4,113)],[6],[5,7]],fmax=13500,fmin=11000,att=.08,chatt=.8,lmax=.07,lmin=.04,exact=[(4,113)],exfs=20000"),
 '31':('d1',"rt=1,bal={8:-7},lmin=.03,lmax=.1,amax=.12,lcost=100,fmax=14500,fmix=14000,fmin=12000,clean=1,lpx=1,keyoff=1,alluse=1,att=.15,chatt=.55,sounding=1,quietend=1")}
SHA={'21': 'e17bd2ea76480a7fd774581793ccf78c85c99ac992e8572ffb32c8a4dd019bc4',
 '22': '3155419a4a8d15bbca3e7fa3299a08ef136c3f88b13196940b1ba94f184c285d',
 '23': '88519a2aac928964e12ff2aa0474dc47268108520a0b2207c9ed98d2bb2dfc32',
 '24': 'bfc77f23a12d64266349022c965904d7102d6ddfff6b9b8d865db843a36ea12d',
 '31': '44c8e6fa36257a974e140e3fc76cb46053acb3813a04b3305062e5ddba95f461'}     # the files that were approved, whatever the folders hold now
if __name__=='__main__':
    ps=[(c,subprocess.Popen([sys.executable,T+'/rt.py',c,'ok',f'dict({REC[c][1]})'],stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,text=True)) for c in (sys.argv[1:] or REC)]
    for c,p in ps:
        e=p.communicate()[1]; a=open(B+f'ok_{c}/m{c}.ilb','rb').read(); print(c,len(a),'identico' if hashlib.sha256(a).hexdigest()==SHA[c] and not p.returncode else 'DIVERSO (%d) %s'%(len(a),e[-200:]))
