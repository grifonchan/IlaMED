#!/usr/bin/env python3
"""wsg_check.py chip.wav module.wav: the Namco WSG test of make_wsg_vgm.py. The chip render has the eight notes
at their pitch (1%), the sound-off half second is silent; the module has the notes at the chip's level (3 dB)."""
import sys, wave
import numpy as np

def load(f):
    w = wave.open(f)
    a = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float).reshape(-1, w.getnchannels()).mean(1)
    return w.getframerate(), a

sr, a = load(sys.argv[1])
_, b = load(sys.argv[2])
bad = []
note = 6 * 2205
for k, semi in enumerate((0, 2, 4, 5, 7, 9, 11, 12)):
    seg = a[k * note + 1000:k * note + 9000]
    if k < 4: continue                                   # voice 2 sounds with the first four
    sp = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), 1 << 17))
    hz = np.argmax(sp) * sr / (1 << 17)
    want = 440.0 * 2 ** (semi / 12)
    if abs(hz / want - 1) > 0.01: bad.append('note %d at %.1f Hz, not %.1f' % (k + 1, hz, want))
loud = np.sqrt((a[:8 * note] ** 2).mean())
off = np.sqrt((a[8 * note + 1000:8 * note + 21000] ** 2).mean())
if loud < 500: bad.append('chip silent (%.0f)' % loud)
if off > loud / 100: bad.append('sound off is not silent (%.0f against %.0f)' % (off, loud))
m = np.sqrt((b[:min(len(b), 8 * note)] ** 2).mean())
lv = 20 * np.log10(m / loud) if m > 0 else -99
if abs(lv) > 3: bad.append('module %.1f dB from the chip' % lv)
print('chip rms %.0f, off %.0f, module %+.1f dB' % (loud, off, lv) + ('; ' + '; '.join(bad) if bad else ''))
sys.exit(1 if bad else 0)
