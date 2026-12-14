#!/usr/bin/env python3
"""A compact module against the chip it comes from, column by column, as the Amiga plays it.

    fidelity.py ILARENDER song.vgm song.ilb "columns" [-v] [--ref approved.ilb]      columns: as given to ilarender compact

Each Paula channel (ilarender a500) is paired with the chip channels of its column (ILA_VGM_ONLY), aligned and scaled with
one gain for the whole tune, and three things are listed, worst first, with the second:
  cuts     the module falls silent at a stroke (20 dB in 40 ms) while the chip goes on: heard as the music going mute, with
           only the drum's knock left (Pocket Gal 21 at 70.0 s, the lead's release taken for its end)
  thumps   energy under 200 Hz in the module far over what the chip has there (a sample that starts or ends on a level)
  clicks   a step between two samples far over the chip's steps around it
  levels   stretches 3 dB or more too loud or too quiet, missing or extra
  notes    stretches whose spectrum (1/3 octave) is far from the chip's: wrong pitch or timbre
Even approved modules have some of each (drum notes that end early, chord changes), so a module is judged against one that
was approved by ear: with --ref the exit code is 1 if it has a cut or a thump that the reference has not (within 0.15 s, in
the same column), and those are listed first. Without --ref, 1 if it has any cut or thump."""
import itertools, os, subprocess, sys, tempfile, wave
import numpy as np
from scipy.signal import butter, sosfilt, sosfiltfilt

CHIPS = ['SN76489', 'YM2413', 'YM2612', 'YM2151', 'SegaPCM', 'YM2203', 'YM2608', 'YM2610', 'YM3812', 'YM3526', 'Y8950', 'YMF262',
         'AY8910', 'OKIM6295', 'K051649', 'QSound', 'SID', 'K007232']
SR = 44100
THUMP, CLICK = 6.0, 5.0         # times the chip's own, see thumps() and clicks()


def rd(p):
    w = wave.open(p); x = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, w.getnchannels()).astype(float); w.close()
    return x.sum(1) / x.shape[1]


def run(args, env=None):
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)


def parse(cols, chip):
    out = []
    for col in cols.split(';'):
        c = []
        for part in col.split(','):
            part = part.strip()
            if not part: continue
            part = part.rstrip('*'); db = 0
            name, ch = part.split(':') if ':' in part else ('', part)
            if '-' in ch: ch, d = ch.split('-'); db = -int(d)
            inst = 0
            if '#' in name: name, i = name.split('#'); inst = int(i) - 1
            c.append((CHIPS.index(name) if name else chip, inst, int(ch) - 1, db))
        out.append(c)
    return out


def env(x, n, h):
    k = np.cumsum(np.r_[0.0, np.pad(x, (n // 2, n - n // 2)) ** 2])
    return np.sqrt(np.maximum(k[n:][:len(x):h] - k[:-n][:len(x):h], 0) / n)


def load(exe, vgm, ilb, cols, work):
    d = open(vgm, 'rb').read()
    if d[:2] == b'\x1f\x8b': import gzip; d = gzip.decompress(d)
    total = int.from_bytes(d[0x18:0x1c], 'little') / SR
    chip = 8 if int.from_bytes(d[0x50:0x54], 'little') else 5 if int.from_bytes(d[0x44:0x48], 'little') else 9
    C = []
    for col in parse(cols, chip):
        s = None
        for oc, inst, ch, db in col:
            p = os.path.join(work, 'chip_%d_%d_%d.wav' % (oc, inst, ch))
            if not os.path.exists(p): run([exe, 'vgm', vgm, p], dict(os.environ, ILA_VGM_ONLY='%d,%d,%d' % (oc, inst, ch)))
            y = rd(p) * 10 ** (db / 20); s = y if s is None else s + y
        C.append(s)
    M = []
    for c in range(len(C)):
        p = os.path.join(work, 'paula%d.wav' % c)
        run([exe, 'a500', ilb, p, '0', str(int(total) + 1), '0', str(1 << c)]); M.append(rd(p))
    n = min(min(map(len, C)), min(map(len, M)), int(total * SR))
    ac = butter(1, 15, 'high', fs=SR, output='sos')          # both AC-coupled, as any output is: a level that stays is not heard
    C = [sosfilt(ac, c[:n]) for c in C]; M = [m[:n + 4410] for m in M]
    # which Paula channel plays which column, and how early the module is: envelopes every millisecond
    ec = [env(c, 441, 44) for c in C]; em = [env(m[:n], 441, 44) for m in M]
    norm = lambda a: (a - a.mean()) / (np.linalg.norm(a - a.mean()) + 1e-9)
    best = max(itertools.permutations(range(len(C))), key=lambda pm: sum(float(norm(ec[i]) @ norm(em[pm[i]])) for i in range(len(C))))
    M = [M[best[i]] for i in range(len(C))]
    tc = norm(sum(ec)); lags = range(-60, 61)
    lag = max(lags, key=lambda L: float(tc @ np.roll(norm(sum(env(m[:n], 441, 44) for m in M)), L))) * 44
    M = [np.r_[np.zeros(lag), m][:n] if lag > 0 else m[-lag:][:n] for m in M]
    a = env(sum(C), 2205, 441); b = env(sum(M), 2205, 441); on = (a > .05 * a.max()) & (b > .05 * b.max())
    gain = float(np.median(a[on] / b[on]))
    M = [sosfilt(ac, m) for m in fold(C, [m * gain for m in M])]
    return C, M, best, lag / SR, gain


def fold(C, M):
    """A lone voice is doubled on the other side (the same sound on two Paula channels): give the copy back to the column
    whose chip channels are playing, so that each column is compared with its own sound"""
    h = SR // 200; n = len(M[0]); M = [m.copy() for m in M]
    W = lambda x: x[:n // h * h].reshape(-1, h)
    ec = [np.sqrt((W(c) ** 2).mean(1)) for c in C]
    for i, j in itertools.combinations(range(len(M)), 2):
        a, b = W(M[i]), W(M[j]); ea = np.sqrt((a ** 2).mean(1))
        eb = np.sqrt((b ** 2).mean(1))             # the same wave, whatever the two volumes are
        same = (ea > 3) & (eb > 3) & ((a * b).mean(1) > .97 * ea * eb)
        k = min(len(ec[i]), len(same)); to_i = ec[i][:k] >= ec[j][:k]
        for w in np.flatnonzero(same[:k]):
            src, dst = (a, b) if to_i[w] else (b, a)
            src[w] += dst[w]; dst[w] = 0
    return M


def places(t, score, limit, gap=.05):
    """one place for each run of score over limit: (worst score, its second)"""
    i = np.flatnonzero(score > limit); out = []
    for k in i:
        if out and t[k] - out[-1][2] < gap:
            if score[k] > out[-1][0]: out[-1][:2] = [float(score[k]), float(t[k])]
            out[-1][2] = t[k]
        else: out.append([float(score[k]), float(t[k]), t[k]])
    return [(s, x) for s, x, _ in out]


def peaks(x, h):
    n = len(x) // h
    return np.abs(x[:n * h]).reshape(n, h).max(1)


def near(p, k):
    q = p.copy()
    for s in range(1, k + 1): q[s:] = np.maximum(q[s:], p[:-s]); q[:-s] = np.maximum(q[:-s], p[s:])
    return q


def thumps(c, m, ref):
    sos = butter(4, 200, 'low', fs=SR, output='sos'); h = SR // 200
    a = peaks(sosfiltfilt(sos, c), h); b = peaks(sosfiltfilt(sos, m), h)
    return np.arange(len(a)) * h / SR, b / (near(a, 8) + .02 * ref)


def clicks(c, m, ref):
    h = SR // 200
    a = peaks(np.diff(c, prepend=0.0), h); b = peaks(np.diff(m, prepend=0.0), h)
    return np.arange(len(a)) * h / SR, b / (near(a, 8) + .03 * ref)


def cuts(c, m, ref):
    """the module's level falls to a quarter within 20 ms from a loud stretch, the chip's holds three quarters of its own"""
    a = env(c, 882, 220); b = env(m, 882, 220); d = 4                      # 20 ms windows every 5 ms, 20 ms apart
    was_a, was_b, now_a, now_b = a[:-d], b[:-d], a[d:], b[d:]
    on = (was_a > .35 * ref) & (was_b > .25 * ref) & (now_a > .75 * was_a) & (now_b < .25 * was_b)
    t = (np.arange(len(now_a)) + d / 2) * 220 / SR
    return t, np.where(on, was_a / ref, 0)


def levels(c, m, ref):
    a = env(c, 1323, 220); b = env(m, 1323, 220); floor = .03 * ref
    d = 20 * np.log10((b + floor) / (a + floor))
    return np.arange(len(a)) * 220 / SR, d


def spectra(x):
    N, H = 4096, 1024
    w = np.hanning(N); f = np.fft.rfftfreq(N, 1 / SR)
    edges = 60 * 2 ** (np.arange(0, 22) / 3)
    X = np.pad(x, (N // 2, N // 2))
    F = np.abs(np.fft.rfft(np.lib.stride_tricks.sliding_window_view(X, N)[::H] * w)) ** 2
    return np.sqrt(np.stack([F[:, (f >= lo) & (f < hi)].sum(1) for lo, hi in zip(edges, edges[1:])], 1))


def notes(c, m):
    A = spectra(c); B = spectra(m); n = min(len(A), len(B)); A, B = A[:n], B[:n]
    na = np.linalg.norm(A, axis=1); nb = np.linalg.norm(B, axis=1); top = np.percentile(na, 98) + 1e-9
    d = 1 - (A * B).sum(1) / (na * nb + 1e-9)
    d[(na < .08 * top) | (nb < .03 * top)] = 0
    return np.arange(n) * 1024 / SR, d


def compare(exe, vgm, ilb, cols, work):
    C, M, order, lag, gain = load(exe, vgm, ilb, cols, work)
    ref = float(np.percentile(env(sum(C), 2205, 441), 95))
    res = dict(order=order, lag=lag, gain=gain, cuts=[], thumps=[], clicks=[], loud=[], quiet=[], notes=[])
    for i, (c, m) in enumerate(zip(C, M)):
        t, s = cuts(c, m, ref); res['cuts'] += [(v, x, i + 1) for v, x in places(t, s, 0, .1)]
        t, s = thumps(c, m, ref); res['thumps'] += [(v, x, i + 1) for v, x in places(t, s, THUMP)]
        t, s = clicks(c, m, ref); res['clicks'] += [(v, x, i + 1) for v, x in places(t, s, CLICK)]
    # levels and notes: column by column, but a doubled voice plays on two channels, so the columns are compared alone
    for i, (c, m) in enumerate(zip(C, M)):
        t, d = levels(c, m, ref)
        for sign, key in ((1, 'loud'), (-1, 'quiet')):
            i_ = np.flatnonzero(sign * d > 6)
            for r in np.split(i_, np.flatnonzero(np.diff(i_) > 2) + 1):
                if len(r) >= 6: res[key].append((float(np.abs(d[r]).mean() * len(r) * .005), float(t[r[0]]), i + 1, float(t[r[-1]]), float(d[r].mean())))
        t, s = notes(c, m); res['notes'] += [(v, x, i + 1) for v, x in places(t, s, .25, .1)]
    t, s = levels(sum(C), sum(M), ref)
    res['mix'] = (float(np.mean(np.abs(s))), float(np.mean(np.abs(s) > 3)))
    for k in ('cuts', 'thumps', 'clicks', 'loud', 'quiet', 'notes'): res[k].sort(reverse=True)
    return res


if __name__ == '__main__':
    args = sys.argv[1:]; against = None
    if '--ref' in args: i = args.index('--ref'); against = args[i + 1]; del args[i:i + 2]
    n = 40 if '-v' in args else 10; args = [a for a in args if a != '-v']
    if len(args) != 4: sys.exit(__doc__)
    exe, vgm, ilb, cols = args
    with tempfile.TemporaryDirectory() as work:
        r = compare(exe, vgm, ilb, cols, work)
        q = compare(exe, vgm, against, cols, work) if against else None
    print('columns on Paula %s, module %+.0f ms, gain %.2f; mix: %.1f dB off on average, over 3 dB %.0f%% of the time'
          % ([p + 1 for p in r['order']], -r['lag'] * 1000, r['gain'], r['mix'][0], 100 * r['mix'][1]))
    bad = 0
    for k in ('cuts', 'thumps'):
        new = [p for p in r[k] if not q or not any(c == p[2] and abs(x - p[1]) < .15 for _, x, c in q[k])]
        bad += len(new)
        if q: print('%-7s not in the reference %d:' % (k, len(new)), ', '.join('%.2f c%d' % (x, c) for _, x, c in sorted(new, key=lambda p: -p[0])[:n]))
    for k in ('cuts', 'thumps', 'clicks', 'notes'):
        print('%-7s %d:' % (k, len(r[k])), ', '.join('%.2f c%d x%.1f' % (x, c, v) for v, x, c in r[k][:n]))
    for k in ('loud', 'quiet'):
        print('%-7s %d:' % (k, len(r[k])), ', '.join('%.2f-%.2f c%d %+.0f dB' % (a, b, c, d) for _, a, c, b, d in r[k][:n]))
    sys.exit(bad > 0)
