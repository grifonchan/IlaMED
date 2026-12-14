#!/usr/bin/env python3
"""Thumps and sides that fall silent in a compact module, found on each Paula channel alone.

    python3 tools/premix/ponk.py build/host/ilarender song.ilb SECONDS [DRUMS [LIMIT]]      DRUMS: the Paula channel of the percussion, 0 = none (4)

offset: the mean of 25 ms against the channel's own level: a sample that carries a level (a PSG voice swings from 0 up) is
        far from 0 here, and each of its cuts is a thump. Over LIMIT (0.8) it is printed and the exit code is 1. A bass drum
        has slow swings of its own: the channel of the drums is printed but not judged.
sides:  where left (1, 4) or right (2, 3) is silent for 0.3 s or more while the other plays."""
import os, subprocess, sys, tempfile, wave
import numpy as np

def channel(exe, ilb, sec, mask):
    t = tempfile.mktemp('.wav'); subprocess.run([exe, 'a500', ilb, t, '0', sec, '0', str(mask)], check=True, stdout=subprocess.DEVNULL)
    w = wave.open(t); x = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, w.getnchannels()).astype(float); r = w.getframerate(); w.close(); os.remove(t)
    return x.sum(1), r

def runs(m, n):
    e = np.flatnonzero(np.diff(np.r_[0, m.astype(int), 0])); return [(a, b) for a, b in zip(e[::2], e[1::2]) if b - a >= n]

if __name__ == '__main__':
    if len(sys.argv) < 4: sys.exit(__doc__)
    exe, ilb, sec = sys.argv[1:4]; drums = int(sys.argv[4]) if len(sys.argv) > 4 else 4; limit = float(sys.argv[5]) if len(sys.argv) > 5 else .8; bad = 0; C = []
    for c in range(4):
        x, r = channel(exe, ilb, sec, 1 << c); C.append(x); n = r // 40; H = r // 100
        k = np.cumsum(np.r_[0, x]); m = (k[n:] - k[:-n])[::H] / n; on = np.abs(x) > 0
        if not on.any(): print('Paula', c + 1, 'never plays'); continue
        q = np.abs(m) / x[on].std(); p = runs(q > limit, 1) if c + 1 != drums else []; bad += len(p)
        print('Paula %d  offset at most %.2f at %.2f s%s' % (c + 1, q.max(), q.argmax() * H / r, '   OVER: %d places, %s' % (len(p), ', '.join('%.2f' % (a * H / r) for a, b in p[:10])) if p else ''))
    H = r // 20; lv = [np.sqrt((s[:len(s) // H * H].reshape(-1, H) ** 2).mean(1)) for s in (C[0] + C[3], C[1] + C[2])]
    for i, side in enumerate(('left', 'right')):
        p = runs((lv[i] < .03 * lv[i].max()) & (lv[1 - i] > .1 * lv[1 - i].max()), 6)
        print(side, 'silent alone:', ', '.join('%.2f-%.2f' % (a * .05, b * .05) for a, b in p) or 'never')
    sys.exit(bad > 0)
