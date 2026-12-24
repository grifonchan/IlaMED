#!/usr/bin/env python3
"""gaps.py chip.wav module.wav [max %]: the share of 20 ms windows where the chip sounds (within 20 dB of its
loudness) and the module is more than 9 dB under it: notes cut where the chip still sounds (a release lost).
Fails above max (default 2)."""
import sys, wave, array, math
def env(p):
    w = wave.open(p); c = w.getnchannels(); r = w.getframerate()
    a = array.array('h', w.readframes(w.getnframes())); n = int(r * 0.02) * c
    e = [10 * math.log10(sum(x * x for x in a[i:i + n]) / n + 1e-6) for i in range(0, len(a) - n, n)]
    top = sorted(e)[int(len(e) * 0.9)] if e else 0
    return [x - top for x in e]
a, b = env(sys.argv[1]), env(sys.argv[2]); m = min(len(a), len(b))
bad = sum(1 for i in range(m) if a[i] > -20 and b[i] - a[i] < -9)
pc = 100.0 * bad / max(1, m)
print('%.1f%% of the windows cut' % pc)
sys.exit(0 if pc <= (float(sys.argv[3]) if len(sys.argv) > 3 else 2) else 1)
