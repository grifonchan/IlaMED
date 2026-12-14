#!/usr/bin/env python3
"""The checks that found what the ear heard in the compact modules (see docs/CONVERSIONI.md).

    check.py starts song.ilb BPM TPL                 starts of two columns under 30 ms apart: 0 wanted, or as in the original
    check.py loop   song.ilb BPM TPL song.wav        second pass against the first (song.wav: ilarender a500, two passes long)
    check.py look   original.wav module.wav SECOND [picture.png]     levels every 5 ms around SECOND, left and right, and a spectrogram
"""
import sys, wave
import numpy as np
from ilb2mod import ticks


def rd(p):
    w = wave.open(p); x = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, w.getnchannels()).astype(float)
    return (x if x.shape[1] > 1 else np.repeat(x, 2, 1)), w.getframerate()


def starts(ilb, bpm, tpl):
    N, V, total, back, odd = ticks(open(ilb, 'rb').read(), int(tpl)); k = 2.5 / float(bpm)
    E = sorted((t * k, c + 1) for c in range(len(N)) for t, n, s in N[c])
    L = [(round(a[0], 2), a[1], b[1]) for i, a in enumerate(E) for b in E[i + 1:i + 5] if 1e-6 < b[0] - a[0] < .03 and a[1] != b[1]]
    print(len(E), 'starts,', len(L), 'split', L[:12])


def loop(ilb, bpm, tpl, wav):
    N, V, total, back, odd = ticks(open(ilb, 'rb').read(), int(tpl)); k = 2.5 / float(bpm); x, sr = rd(wav); H = sr // 20
    a, z = int(back * k * sr), int(total * k * sr); n = min(z - a, len(x) - z)
    if n < sr: sys.exit('the WAV must hold two passes: %.0f s' % ((2 * total - back) * k))
    lv = lambda y: 10 * np.log10((y[:len(y) // H * H].reshape(-1, H * 2) ** 2).mean(1) + 1e3)
    d = lv(x[z:z + n]) - lv(x[a:a + n]); bad = np.flatnonzero(abs(d) > 6)
    print('goes back to %.2f s from %.2f s;' % (back * k, total * k), 'second pass - first, dB each 50 ms:', *('%d' % v for v in d[:20]), '| over 6 dB:', [(round(float(back * k + i * .05), 2), int(d[i])) for i in bad][:12])


def look(orig, mod, at, png=None):
    at = float(at); S = []
    for nm, p in (('original', orig), ('module', mod)):
        x, sr = rd(p); S.append((nm, x, sr)); H = sr // 200
        for c, side in enumerate(('left', 'right')):
            y = x[max(0, int((at - .1) * sr)):int((at + .1) * sr), c]; print('%-9s%-6s' % (nm, side), *('%5d' % v for v in np.sqrt((y[:len(y) // H * H].reshape(-1, H) ** 2).mean(1))))
    if png:
        import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
        fig, ax = plt.subplots(5, 1, figsize=(16, 20), sharex=True); t0 = max(0, at - 1.5)
        for i, (nm, x, sr) in enumerate(S):
            for c in (0, 1):
                y = x[int(t0 * sr):int((t0 + 3) * sr), c]; a = ax[i * 2 + c]
                a.specgram(y + np.random.default_rng(1).normal(0, .3, len(y)), NFFT=2048, Fs=sr, noverlap=1792, xextent=(t0, t0 + len(y) / sr), vmin=-25, vmax=45, cmap='magma'); a.set_ylim(0, 8000); a.set_title(f'{nm} {("left", "right")[c]}')
                H = sr // 100; ax[4].plot(t0 + np.arange(len(y) // H) * .01, np.sqrt((y[:len(y) // H * H].reshape(-1, H) ** 2).mean(1)), label=f'{nm} {("left", "right")[c]}')
        ax[4].legend(); ax[4].grid(); plt.tight_layout(); plt.savefig(png, dpi=60)


if __name__ == '__main__':
    f = dict(starts=starts, loop=loop, look=look).get(sys.argv[1] if len(sys.argv) > 1 else '')
    f(*sys.argv[2:]) if f else sys.exit(__doc__)
