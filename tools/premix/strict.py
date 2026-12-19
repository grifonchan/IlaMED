#!/usr/bin/env python3
"""A compact module against the chip it comes from, millisecond by millisecond. ANY finding fails.

    strict.py ILARENDER song.vgm|song.spc song.ilb "columns" [--seconds N] [-v]      columns: as given to ilarender compact

The reference is the chip itself (VGM: ilarender vgm one channel at a time; SPC: the voices with their echo). The module
is ilarender a500, one Paula channel at a time, without the A500's filter, aligned and scaled with one gain for the whole
tune. Levels are 5 ms windows every millisecond. Nothing is exempt, drums included.

Each side (Paula 1+4, 2+3) and the mix:
  hole    15 dB or more under the chip for 10 ms while the chip sounds
  onset   the level rises 18 dB or more in 6 ms where the chip rises 10 dB less than that (a note slammed in)
  loud    9 dB or more over anything the chip does within a tick (20 ms), for 5 ms
  side    one side silent for 20 ms while the other plays and the chip sounds on both
Each Paula channel against its column:
  click   a step between two samples over 4 times the chip's and the channel's own around it
  thump   under 200 Hz, over 4 times what the chip has there
  offset  the mean over 25 ms over 0.8 of the channel's usual level, and twice the chip's (ponk.py's test)

What it does not see: a click smaller than the module's own peak (injected steps of 0.8 of the peak and less pass), wrong notes, wrong pitch, timbre, noise floor, aliasing, anything under the levels above. A pass is
not a judgement of how it sounds: the ear decides."""
import itertools, os, subprocess, sys, tempfile, wave
import numpy as np
from scipy.signal import butter, sosfilt, sosfiltfilt
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fidelity import parse
from scipy.ndimage import percentile_filter, uniform_filter1d

SR = 44100
HOP, WIN = 44, 220          # 1 ms, 5 ms
HOLE, HOLE_MS = 15.0, 10
RISE, RISE_OVER = 18.0, 10.0
LOUD, LOUD_MS = 9.0, 5
CLICK = 2.5
THUMP = 4.0
SIDE_MS = 20
OFFSET = 0.8
TICK = 20                   # ms: a module's row falls within one tick of the chip's note
QUIET = 35.0                # dB under the tune's loud level: below this nothing is judged


def rd(p):
    w = wave.open(p); r = w.getframerate()
    x = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, w.getnchannels()).astype(float); w.close()
    if r != SR:
        t = np.arange(int(len(x) * SR / r)) * r / SR
        x = np.stack([np.interp(t, np.arange(len(x)), x[:, c]) for c in range(x.shape[1])], 1)
    return x


def run(args, env=None):
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)


def chip_columns(exe, src, cols, work, seconds):
    """the chip's sound column by column, stereo, and how long the tune is"""
    d = open(src, 'rb').read()
    out = []
    if d[:27] == b'SNES-SPC700 Sound File Data':
        if not seconds:
            sys.exit('an SPC needs --seconds: the length of the whole tune, loop included')
        sec = seconds
        for i, col in enumerate(cols.split(';')):
            p = os.path.join(work, 'chip%d.wav' % i)
            v = ','.join(c.split('-')[0].rstrip('*') for c in col.split(','))
            run([exe, 'vgm', src, p, str(sec)], dict(os.environ, ILA_SPC_VOICES=v)); out.append(rd(p))
        return out, sec
    if d[:2] == b'\x1f\x8b':
        import gzip; d = gzip.decompress(d)
    total = int.from_bytes(d[0x18:0x1c], 'little') / SR
    sec = min(seconds, total) if seconds else total
    chip = 8 if int.from_bytes(d[0x50:0x54], 'little') else 5 if int.from_bytes(d[0x44:0x48], 'little') else 9
    for col in parse(cols, chip):
        s = None
        for oc, inst, ch, db in col:
            p = os.path.join(work, 'chip_%d_%d_%d.wav' % (oc, inst, ch))
            if not os.path.exists(p):
                run([exe, 'vgm', src, p], dict(os.environ, ILA_VGM_ONLY='%d,%d,%d' % (oc, inst, ch)))
            y = rd(p) * 10 ** (db / 20); s = y if s is None else s + y
        out.append(s)
    return out, sec


def norc(x):
    """without the A500's fixed filter (one pole, 4.4 kHz), which an A1200 does not have"""
    a = 0.4674
    return (x - (1 - a) * np.r_[0.0, x[:-1]]) / a


def rms(x, win=WIN, hop=HOP):
    k = np.cumsum(np.r_[0.0, np.pad(x, (win // 2, win - win // 2)) ** 2])
    return np.sqrt(np.maximum(k[win:][:len(x):hop] - k[:-win][:len(x):hop], 0) / win)


def onset_env(x):
    e = np.log(rms(x, 441, 44) + 30)
    d = np.maximum(np.diff(e, prepend=e[0]), 0)
    return d - d.mean()


def lag_of(a, b, most):
    """samples to delay b so that its onsets fall on a's"""
    n = 1 << int(np.ceil(np.log2(len(a) + len(b))))
    c = np.fft.irfft(np.fft.rfft(a, n) * np.conj(np.fft.rfft(b, n)), n)
    L = np.arange(-most, most + 1)
    return int(L[np.argmax(c[L % n])]) * 44


def load(exe, src, ilb, cols, work, seconds):
    C, sec = chip_columns(exe, src, cols, work, seconds)
    M = []
    for c in range(4):
        p = os.path.join(work, 'paula%d.wav' % c)
        run([exe, 'a500', ilb, p, '0', str(int(sec) + 3), '0', str(1 << c)])
        M.append(norc(rd(p).sum(1)))
    n = int(sec * SR)
    ac = butter(1, 15, 'high', fs=SR, output='sos')
    n = min(n, min(len(c) for c in C))
    if not any(np.abs(c[:n]).max() > 0 for c in C):
        sys.exit('the chip reference is silent: wrong columns or channel numbers, nothing was checked')
    C = [sosfilt(ac, c[:n], axis=0) for c in C]
    mono = [c.mean(1) for c in C]
    lag = lag_of(onset_env(sum(mono)), onset_env(sum(M)[:n]), 1500)
    shift = lambda m: np.pad(np.r_[np.zeros(lag), m] if lag > 0 else m[-lag:], (0, n))[:n]
    M = [sosfilt(ac, shift(m)) for m in M]
    ec = [rms(c, 441, 44) for c in mono]; em = [rms(m, 441, 44) for m in M]
    norm = lambda a: (a - a.mean()) / (np.linalg.norm(a - a.mean()) + 1e-9)
    k = len(C)
    best = max(itertools.permutations(range(4), k), key=lambda pm: sum(float(norm(ec[i]) @ norm(em[pm[i]])) for i in range(k)))
    paula = list(best) + [c for c in range(4) if c not in best]
    while len(C) < 4:
        C.append(np.zeros((n, 2))); mono.append(np.zeros(n))
    Mc = [M[paula[i]] for i in range(4)]                      # by column
    a = rms(sum(mono), 2205, 441); b = rms(sum(Mc), 2205, 441); on = (a > .1 * a.max()) & (b > .1 * b.max())
    gain = float(np.median(a[on] / b[on]))
    Mc = [m * gain for m in Mc]
    return C, mono, Mc, paula, lag / SR, gain


def runs(mask, ms):
    e = np.flatnonzero(np.diff(np.r_[0, mask.astype(np.int8), 0]))
    return [(a, b) for a, b in zip(e[::2], e[1::2]) if b - a >= ms]


def near_max(x, k):
    from scipy.ndimage import maximum_filter1d
    return maximum_filter1d(x, 2 * k + 1, mode='nearest')


def check(exe, src, ilb, cols, work, seconds=0):
    C, mono, M, paula, lag, gain = load(exe, src, ilb, cols, work, seconds)
    ref = float(np.percentile(rms(sum(mono), 2205, 441), 95))
    F = 20 * np.log10(ref) - QUIET
    db = lambda e: np.maximum(20 * np.log10(e + 1e-9), F - 20)
    out = []        # (kind, second, seconds long, what, size)

    def add(kind, mask, ms, who, size):
        for a, b in runs(mask, ms):
            out.append((kind, a * HOP / SR, (b - a) * HOP / SR, who, float(size[a:b].max())))

    sos = butter(4, 200, 'low', fs=SR, output='sos')
    have = len(cols.split(';'))
    # click, thump, offset: Paula channel by channel, against its column of the chip
    for i in range(4):
        who = 'paula %d' % (paula[i] + 1)
        c, x = mono[i], M[i]
        h = HOP
        pk = lambda y: np.abs(y[:len(y) // h * h]).reshape(-1, h).max(1)
        dc, dm = pk(np.diff(c, prepend=0.0)), pk(np.diff(x, prepend=0.0))
        n = min(len(dc), len(dm)); dc, dm = dc[:n], dm[:n]
        # a click stands out of the chip's steps and of the module's own steps around it (Paula's images are everywhere)
        p9 = percentile_filter(dm, 90, 61)
        own = np.maximum(np.r_[np.zeros(33), p9][:n], np.r_[p9[33:], np.zeros(33)][:n])
        k = dm / (np.maximum(near_max(dc, 20), own) + .05 * ref)
        add('click', k > CLICK, 1, who, k)
        tc, tm = pk(sosfiltfilt(sos, c))[:n], pk(sosfiltfilt(sos, x))[:n]
        k = tm / (near_max(tc, 40) + .05 * ref)
        add('thump', k > THUMP, 1, who, k)
        # the channel's mean over 25 ms against its usual level (ponk.py), and the chip's mean there
        mean = lambda y: uniform_filter1d(y, 1102)[::h][:n]
        std = lambda y: float(np.sqrt(np.mean(y[np.abs(y) > .02 * ref] ** 2))) if (np.abs(y) > .02 * ref).any() else ref
        om = np.abs(mean(x)) / (std(x) + 1e-9); oc = near_max(np.abs(mean(c)) / (std(c) + 1e-9), 40)
        add('offset', (om > OFFSET) & (om > 2 * oc), 1, who, om)
    # hole, onset, loud: side by side and in the mix. Which column plays which note is the module's business; what is
    # heard is each side. The chip is taken at its quietest and loudest within one 20 ms tick, where the module's rows fall
    by = {paula[i]: M[i] for i in range(4)}
    chip = sum(C)
    views = [('left', chip[:, 0], by[0] + by[3]), ('right', chip[:, 1], by[1] + by[2]), ('mix', sum(mono), sum(M))]
    for who, c, m in views:
        a, b = db(rms(c)), db(rms(m))
        n = min(len(a), len(b)); a, b = a[:n], b[:n]
        add('hole', (near_min(a, TICK) > F + 10) & (b < near_min(a, TICK) - HOLE), HOLE_MS, who, near_min(a, TICK) - b)
        rise = lambda e: np.r_[np.zeros(3), e[6:] - e[:-6], np.zeros(3)]
        ra, rb = near_max(rise(a), TICK), rise(b)
        at = np.r_[b[3:], b[-3:]]
        add('onset', (rb > RISE) & (rb - ra > RISE_OVER) & (at > F + 10), 1, who, rb - ra)
        over = b - near_max(a, TICK)
        add('loud', (over > LOUD) & (b > F + 10), LOUD_MS, who, over)
    # sides: one of the two falls silent where the chip sounds on both
    side = [db(rms(by[0] + by[3])), db(rms(by[1] + by[2]))]
    cl, cr = db(rms(chip[:, 0])), db(rms(chip[:, 1]))
    centred = (np.abs(cl - cr) < 10) & (near_min(np.minimum(cl, cr), TICK) > F + 10)
    for k, nm in enumerate(('left', 'right')):
        n = min(len(centred), len(side[0]))
        d = side[1 - k][:n] - side[k][:n]
        add('side', centred[:n] & (side[k][:n] < F) & (side[1 - k][:n] > F + 10), SIDE_MS, nm + ' silent', d)
    out.sort(key=lambda f: f[1])
    return out, paula, lag, gain


def near_min(x, k):
    from scipy.ndimage import minimum_filter1d
    return minimum_filter1d(x, 2 * k + 1, mode='nearest')


if __name__ == '__main__':
    args = sys.argv[1:]; seconds = 0; every = '-v' in args; args = [a for a in args if a != '-v']
    if '--seconds' in args:
        i = args.index('--seconds'); seconds = float(args[i + 1]); seconds = int(seconds); del args[i:i + 2]
    if len(args) != 4:
        sys.exit(__doc__)
    exe, src, ilb, cols = args
    with tempfile.TemporaryDirectory() as work:
        out, paula, lag, gain = check(exe, src, ilb, cols, work, seconds)
    print('columns on Paula %s, module %+.0f ms, gain %.2f' % ([p + 1 for p in paula[:len(cols.split(';'))]], -lag * 1000, gain))
    kinds = {}
    for f in out:
        kinds.setdefault(f[0], []).append(f)
    for k in ('hole', 'onset', 'loud', 'click', 'thump', 'offset', 'side'):
        v = kinds.get(k, [])
        print('%-6s %4d' % (k, len(v)))
        for _, t, ln, who, s in (v if every else sorted(v, key=lambda f: -f[4] * min(f[2] * 1000 + 1, 100))[:6]):
            print('       %7.3f s (module %7.3f)  %4.0f ms  %-13s %.1f%s' % (t, t - lag, ln * 1000, who, s, 'x' if k in ('click', 'thump', 'offset') else ' dB'))
    print('FAIL: %d findings' % len(out) if out else 'PASS (see the top of strict.py for what this does not cover)')
    sys.exit(1 if out else 0)
