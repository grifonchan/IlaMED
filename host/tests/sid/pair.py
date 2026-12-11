import sys, wave, numpy as np
w = wave.open(sys.argv[1]); a = np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(float)[::2]
b = np.fromfile(sys.argv[2], np.int16).astype(float)
n = min(len(a), len(b)) - 2000; a = a[1000:n]; b0 = b
best = max(range(-60, 61), key=lambda s: np.corrcoef(a[100:-100], b0[1000 + s + 100:1000 + s + n - 1000 - 100])[0, 1])
c = np.corrcoef(a[100:-100], b0[1000 + best + 100:1000 + best + n - 1000 - 100])[0, 1]
print("sample corr %.4f at shift %d samples, rms ratio %.3f" % (c, best, a.std() / b.std()))
