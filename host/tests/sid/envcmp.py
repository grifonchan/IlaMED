# envcmp.py mine.wav ref.raw : RMS envelope (20 ms) correlation, level ratio, spectral centroid per voice-ish
import sys, wave, numpy as np
w = wave.open(sys.argv[1]); a = np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(float)
if w.getnchannels() == 2: a = a[::2]
b = np.fromfile(sys.argv[2], np.int16).astype(float)
n = min(len(a), len(b)); a = a[:n]; b = b[:n]
a -= a.mean(); b -= b.mean()
def env(x, w=882): k = len(x) // w; return np.sqrt((x[:k*w].reshape(k, w) ** 2).mean(1))
ea, eb = env(a), env(b)
best = max(range(-10, 11), key=lambda s: np.corrcoef(ea[10+s:len(ea)-10+s], eb[10:len(eb)-10])[0, 1])
c = np.corrcoef(ea[10+best:len(ea)-10+best], eb[10:len(eb)-10])[0, 1]
def cent(x):
    f = np.abs(np.fft.rfft(x[:len(x)//4096*4096].reshape(-1, 4096) * np.hanning(4096), axis=1)).mean(0)
    fr = np.fft.rfftfreq(4096, 1/44100); return (f * fr).sum() / f.sum()
print("env corr %.3f (shift %d x 20ms)  rms mine %.0f ref %.0f  centroid mine %.0f ref %.0f Hz" % (c, best, a.std(), b.std(), cent(a), cent(b)))
