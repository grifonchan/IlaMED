import wave,numpy as np,sys
import ver0 as V
O='/mnt/Giochi/AmigaShare/prova_confronto/'; NM={'21':'livello1','22':'livello2','23':'livello3','24':'livello4','31':'finale'}
def put(src,dst):
    w=wave.open(src); x=np.frombuffer(w.readframes(int(__import__('os').environ.get('SECS',60))*44100),'<i2').reshape(-1,w.getnchannels()).astype(float); x=x if x.shape[1]==2 else np.repeat(x,2,1); m=x.mean(1)
    g=min(1600/(np.sqrt((np.diff(m)**2).mean())*8+1e-9),32000/abs(x).max()); y=np.round(x*g).astype('<i2'); w=wave.open(dst,'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100); w.writeframes(y.tobytes()); w.close(); return g,abs(y).max(),np.sqrt((y.astype(float)**2).mean(0)).astype(int)
if __name__=='__main__':                               # listen.py <folder tag> <suffix>
    for c,n in NM.items(): print(n,put(f'{sys.argv[1]}_{c}/m{c}.wav',O+n+'_'+sys.argv[2]+'.wav'))
