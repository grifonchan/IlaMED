#!/usr/bin/env python3
"""VGM -> module fidelity: every channel of the original (soloed in the VGM
player) against the same track of the conversion (soloed in the module player).

usage: v2s_ab.py ilarender workdir file.vg[mz] ... [--sec N]

Only what would be heard counts: frames of a channel more than 40 dB under the
loudest part of the original's full mix are ignored. The silence at the start
does not count either: the constant offset between the two full mixes is
measured once per file and removed.

Per channel: level (dB, relative to the file's median offset), correlation of
the 20 ms loudness envelope, spectral similarity of the frames where the
original sounds, and the share of its sounding time the conversion is silent.
"""
import os, subprocess, sys, wave
import numpy as np

def read(p):
    w = wave.open(p)
    d = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float)
    return d.reshape(-1, w.getnchannels()).mean(1), w.getframerate()

N, H = 2048, 882

def frames(x, n):
    x = np.pad(x, (0, max(0, n * H + N - len(x))))
    f = np.stack([x[i * H:i * H + N] for i in range(n)])
    f = f - f.mean(1, keepdims=True)
    rms = np.sqrt((f ** 2).mean(1))
    sp = np.abs(np.fft.rfft(f * np.hanning(N), axis=1))
    edges = np.unique(np.geomspace(2, N // 2, 48).astype(int))
    bands = np.stack([np.sqrt((sp[:, a:b] ** 2).sum(1)) for a, b in zip(edges, edges[1:])], 1)
    return rms, np.sqrt(bands)

def pitch(a, b, n, act):
    """Share of the sounding frames where the conversion has the original's
    strongest partial within 25 cents (long window: sees vibrato and slides)."""
    M, F = 4096, 32768
    ok = tot = 0
    win = np.hanning(M)
    for i in range(0, n, 2):
        if not act[i]:
            continue
        x, y = a[i * H:i * H + M], b[i * H:i * H + M]
        if len(x) < M or len(y) < M:
            break
        X = np.abs(np.fft.rfft((x - x.mean()) * win, F))
        Y = np.abs(np.fft.rfft((y - y.mean()) * win, F))
        k = int(np.argmax(X[8:])) + 8
        tot += 1
        lo, hi = int(k / 1.06), int(k * 1.06) + 2
        j = lo + int(np.argmax(Y[lo:hi]))
        if Y[j] < 0.2 * Y.max() or not (0 < j < len(Y) - 1) or not (k < len(X) - 1):
            continue
        def fine(S, p):
            l, c, r = S[p - 1], S[p], S[p + 1]
            d = l - 2 * c + r
            return p + (0.5 * (l - r) / d if d else 0)
        ok += abs(1200 * np.log2(fine(Y, j) / fine(X, k))) <= 25
    return ok / tot if tot else 0.0

def start_offset(a, b, rate):
    """Samples by which b (the module) is ahead of a (negative: behind), from the
    onsets of the two loudness envelopes, within half a second."""
    h = rate // 400
    def ac(x):                      # without the constant level (a YM2612 puts one out even when silent)
        w = rate // 20
        c = np.cumsum(np.concatenate([np.full(w // 2 + 1, x[0]), x, np.full(w - w // 2, x[-1])]))
        return x - (c[w:w + len(x)] - c[:len(x)]) / w
    a, b = ac(a), ac(b)
    def onsets(x):
        m = len(x) // h
        e = np.sqrt((x[:m * h].reshape(m, h) ** 2).mean(1))
        return np.maximum(np.diff(e, prepend=0), 0)
    x, y = onsets(a), onsets(b)
    m = min(len(x), len(y)); x, y = x[:m], y[:m]
    R = rate // 2 // h
    def score(l):
        return float(np.dot(x[l:], y[:m - l])) if l >= 0 else float(np.dot(x[:m + l], y[-l:]))
    # the onsets give candidates; the loudness envelope (10 ms) decides among them: slow attacks
    # and notes that start from a level already sounding fool the onsets alone
    def env(v):                     # 20 ms windows every 2.5 ms: not the waveform of a low note
        k = len(v) // h
        e = (v[:k * h].reshape(k, h) ** 2).mean(1)
        return np.sqrt(np.convolve(e, np.ones(8) / 8, 'same'))[:m]
    ea, eb = env(a), env(b)
    def corr(l):
        u, v = (ea[l:], eb[:m - l]) if l >= 0 else (ea[:m + l], eb[-l:])
        return float(np.corrcoef(u, v)[0, 1]) if u.std() > 0 and v.std() > 0 else -1.0
    sc = {l: score(l) for l in range(-R, R + 1)}
    peaks = sorted((l for l in sc if sc[l] >= max(sc.get(l - 1, 0), sc.get(l + 1, 0))), key=sc.get, reverse=True)[:12]
    cand = sorted({min(R, max(-R, l + d)) for l in peaks + [0] for d in (-2, -1, 0, 1, 2)})
    # evenly spaced notes match one note late as well as on time: only the spectrum tells them apart
    k = min(len(a) // H - 3, 600)
    def spec(l):
        (ra, sa), (_, sb) = frames(a, k), frames(align(b, l * h), k)
        on = ra > ra.max() * 0.03
        return float(((sa * sb).sum(1) / (np.linalg.norm(sa, axis=1) * np.linalg.norm(sb, axis=1) + 1e-9))[on].mean())
    best = sorted(cand, key=corr, reverse=True)
    near = []                                              # the best few, at least 10 ms apart
    for l in best:
        if all(abs(l - q) > 4 for q in near): near.append(l)
        if len(near) == 5: break
    return max(near, key=lambda l: corr(l) + 2 * spec(l)) * h

def align(c, off):
    return np.concatenate([np.zeros(off), c]) if off >= 0 else c[-off:]

def compare(a, b, floor):
    n = min(len(a), len(b)) // H - 3
    ra, sa = frames(a, n); rb, sb = frames(b, n)
    act = ra > max(30, ra.max() * 0.03, floor)
    if act.sum() < 5: return None
    sim = (sa * sb).sum(1) / (np.linalg.norm(sa, axis=1) * np.linalg.norm(sb, axis=1) + 1e-9)
    either = act | (rb > max(30, floor))
    env = np.corrcoef(ra[either], rb[either])[0, 1] if rb[either].std() > 0 and ra[either].std() > 0 else 0.0
    lvl = 20 * np.log10((np.sqrt((rb[act] ** 2).mean()) + 1) / (np.sqrt((ra[act] ** 2).mean()) + 1))
    gap = float((rb[act] < ra[act] * 0.1).mean())
    return dict(sim=float(sim[act].mean()), env=float(env), lvl=float(lvl), gap=gap, act=int(act.sum()), pit=float(pitch(a, b, n, act)))

def main():
    args = sys.argv[1:]
    sec = 30
    if '--sec' in args:
        i = args.index('--sec'); sec = int(args[i + 1]); del args[i:i + 2]
    rows_arg = []
    if '--rows' in args:                                   # force the row grid (44.1 kHz samples per row)
        i = args.index('--rows'); rows_arg = ['0', args[i + 1]]; del args[i:i + 2]
    tool, work, files = os.path.abspath(args[0]), args[1], args[2:]
    os.makedirs(work, exist_ok=True)
    rows = []
    for k, f in enumerate(files):
        ilmd = os.path.join(work, 's.ilmd')
        r = subprocess.run([tool, 'vgm2ilmd', f, ilmd] + rows_arg, env=dict(os.environ, ILA_CHANMAP='1'), capture_output=True, text=True, errors='replace')
        chans = [l.split(None, 6) for l in r.stdout.splitlines() if l.startswith('MAP ')]
        if r.returncode or not chans:
            print('CONVERSION FAILED', f, r.stdout[-200:]); continue
        o, c = os.path.join(work, 'o.wav'), os.path.join(work, 'c.wav')
        subprocess.run([tool, 'vgm', f, o, str(sec)], capture_output=True)
        subprocess.run([tool, 'render', ilmd, c, str(sec)], capture_output=True)
        (mix, rate), mod = read(o), read(c)[0]
        off = start_offset(mix, mod, rate)
        n = len(mix) // H - 3
        floor = frames(mix, n)[0].max() * 0.01            # -40 dB: not heard in the original
        print('OFFSET', os.path.basename(f), f'{off * 1000 / rate:.1f} ms', file=sys.stderr)
        res, offs = [], []
        for l in r.stdout.splitlines():
            if l.startswith('GAIN '): print('GAIN', os.path.basename(f), l[5:], file=sys.stderr)
        for _, chip, inst, ch, trk, notes, name in chans:
            subprocess.run([tool, 'vgm', f, o, str(sec)], env=dict(os.environ, ILA_VGM_ONLY=f'{chip},{inst},{ch}'), capture_output=True)
            if int(trk) < 0:
                a = read(o)[0]
                if frames(a, n)[0].max() > max(30, floor): res.append((name, None))
                continue
            subprocess.run([tool, 'render', ilmd, c, str(sec)], env=dict(os.environ, ILA_SOLO=trk), capture_output=True)
            m = compare(read(o)[0], align(read(c)[0], off), floor)
            if m: res.append((name, m)); offs.append(m['lvl'])
        med = float(np.median(offs)) if offs else 0
        for name, m in res:
            if m: m['raw'] = m['lvl']; m['lvl'] -= med
            rows.append((os.path.basename(f), name, m))
    with open(os.path.join(work, 'result.tsv'), 'w') as out:
        for f, name, m in rows:
            out.write(f'{f}\t{name}\t' + ('MISSING\n' if m is None else
                      f"{m['sim']:.3f}\t{m['env']:.3f}\t{m['lvl']:+.1f}\t{m['gap']:.2f}\t{m['act']}\t{m['raw']:+.1f}\t{m['pit']:.2f}\n"))
    groups = {}
    for f, name, m in rows:
        g = name.split(' ch')[0].split('#')[0]
        groups.setdefault(g, []).append(m)
    print(f"{'chip':14s} {'chans':>5s} {'miss':>4s} {'spectr':>6s} {'envel':>6s} {'|lvl|dB':>7s} {'silent':>6s} {'pitch':>6s}")
    for g, l in sorted(groups.items()):
        h = [m for m in l if m]
        w = np.array([m['act'] for m in h]) if h else None
        av = lambda key, fn=lambda v: v: float(np.average([fn(m[key]) for m in h], weights=w)) if h else float('nan')
        print(f"{g:14s} {len(l):5d} {len(l) - len(h):4d} {av('sim'):6.3f} {av('env'):6.3f} {av('lvl', abs):7.1f} {av('gap'):6.2f} {av('pit'):6.2f}")

main()
