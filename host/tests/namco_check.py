#!/usr/bin/env python3
"""namco_check.py chip.wav module.wav: the test of make_namco_vgm.py. The chip render has the 15XX's speech (330 Hz),
the 52XX's two samples (500 Hz for 0.5 s, 250 Hz for 0.25 s, then quiet), the 54XX's tone, its noise stopped by
the command, and silence after; the module has every part at the chip's level (3 dB)."""
import sys, wave
import numpy as np

def load(f):
    w = wave.open(f)
    a = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float).reshape(-1, w.getnchannels()).mean(1)
    return w.getframerate(), a

sr, a = load(sys.argv[1])
_, b = load(sys.argv[2])
bad = []
def seg(x, t0, t1): return x[int(t0 * sr):int(t1 * sr)]
def rms(x, t0, t1):
    s = seg(x, t0, t1)
    return float(np.sqrt((s ** 2).mean())) if len(s) else 0.0
def peak_hz(t0, t1):
    s = seg(a, t0, t1)
    sp = np.abs(np.fft.rfft(s * np.hanning(len(s)), 1 << 17))
    sp[:int(60 * (1 << 17) / sr)] = 0
    return np.argmax(sp) * sr / (1 << 17)
parts = [('speech', 0.05, 0.95, 330), ('52XX sample 1', 1.05, 1.45, 500), ('52XX sample 2', 1.62, 1.82, 250),
         ('54XX tone', 2.02, 2.18, 300), ('54XX tone + noise', 2.22, 2.38, None), ('speech + 52XX', 3.05, 3.95, None)]
for name, t0, t1, hz in parts:
    lv = rms(a, t0, t1)
    if lv < 300: bad.append('%s silent (%.0f)' % (name, lv)); continue
    if hz:
        f = peak_hz(t0, t1)
        if abs(f / hz - 1) > 0.02: bad.append('%s at %.1f Hz, not %d' % (name, f, hz))
    m = rms(b, t0, t1)
    d = 20 * np.log10(m / lv) if m > 0 else -99
    if abs(d) > 3: bad.append('module %s %.1f dB from the chip' % (name, d))
for name, t0, t1 in (('after sample 2', 1.9, 1.98), ('after the stop', 2.65, 2.95), ('the end', 4.1, 4.4)):
    q = rms(a, t0, t1)
    if q > 100: bad.append('%s not quiet (%.0f)' % (name, q))
# the noise stops when it is told to: the tone's tail alone is far quieter than with the noise
if rms(a, 2.42, 2.5) > rms(a, 2.22, 2.38) / 3: bad.append('the 54XX noise did not stop')
print('chip: speech %.0f, 52XX %.0f / %.0f, 54XX %.0f / %.0f' % (rms(a, 0.05, 0.95), rms(a, 1.05, 1.45), rms(a, 1.62, 1.82),
      rms(a, 2.02, 2.18), rms(a, 2.22, 2.38)) + ('; ' + '; '.join(bad) if bad else ''))
sys.exit(1 if bad else 0)
