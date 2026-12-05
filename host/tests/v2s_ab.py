#!/usr/bin/env python3
"""VGM -> module fidelity: every channel of the original (soloed in the VGM
player) against the same track of the conversion (soloed in the module player).

usage: v2s_ab.py ilarender workdir file.vg[mz] ... [--sec N]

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

def compare(a, b):
    n = min(len(a), len(b)) // H - 3
    ra, sa = frames(a, n); rb, sb = frames(b, n)
    act = ra > max(30, ra.max() * 0.03)
    if act.sum() < 5: return None
    sim = (sa * sb).sum(1) / (np.linalg.norm(sa, axis=1) * np.linalg.norm(sb, axis=1) + 1e-9)
    env = np.corrcoef(ra, rb)[0, 1] if rb.std() > 0 else 0.0
    lvl = 20 * np.log10((np.sqrt((rb[act] ** 2).mean()) + 1) / (np.sqrt((ra[act] ** 2).mean()) + 1))
    gap = float((rb[act] < ra[act] * 0.1).mean())
    return dict(sim=float(sim[act].mean()), env=float(env), lvl=float(lvl), gap=gap, act=int(act.sum()))

def main():
    args = sys.argv[1:]
    sec = 30
    if '--sec' in args:
        i = args.index('--sec'); sec = int(args[i + 1]); del args[i:i + 2]
    tool, work, files = os.path.abspath(args[0]), args[1], args[2:]
    os.makedirs(work, exist_ok=True)
    rows = []
    for k, f in enumerate(files):
        ilmd = os.path.join(work, 's.ilmd')
        r = subprocess.run([tool, 'vgm2ilmd', f, ilmd], env=dict(os.environ, ILA_CHANMAP='1'), capture_output=True, text=True, errors='replace')
        chans = [l.split(None, 6) for l in r.stdout.splitlines() if l.startswith('MAP ')]
        if r.returncode or not chans:
            print('CONVERSION FAILED', f, r.stdout[-200:]); continue
        res, offs = [], []
        for _, chip, inst, ch, trk, notes, name in chans:
            o, c = os.path.join(work, 'o.wav'), os.path.join(work, 'c.wav')
            subprocess.run([tool, 'vgm', f, o, str(sec)], env=dict(os.environ, ILA_VGM_ONLY=f'{chip},{inst},{ch}'), capture_output=True)
            if int(trk) < 0:
                a = read(o)[0]
                if np.abs(a - np.median(a)).max() > 200: res.append((name, None))
                continue
            subprocess.run([tool, 'render', ilmd, c, str(sec)], env=dict(os.environ, ILA_SOLO=trk), capture_output=True)
            m = compare(read(o)[0], read(c)[0])
            if m: res.append((name, m)); offs.append(m['lvl'])
        med = float(np.median(offs)) if offs else 0
        for name, m in res:
            if m: m['lvl'] -= med
            rows.append((os.path.basename(f), name, m))
    with open(os.path.join(work, 'result.tsv'), 'w') as out:
        for f, name, m in rows:
            out.write(f'{f}\t{name}\t' + ('MISSING\n' if m is None else
                      f"{m['sim']:.3f}\t{m['env']:.3f}\t{m['lvl']:+.1f}\t{m['gap']:.2f}\t{m['act']}\n"))
    groups = {}
    for f, name, m in rows:
        g = name.split(' ch')[0].split('#')[0]
        groups.setdefault(g, []).append(m)
    print(f"{'chip':14s} {'chans':>5s} {'miss':>4s} {'spectr':>6s} {'envel':>6s} {'|lvl|dB':>7s} {'silent':>6s}")
    for g, l in sorted(groups.items()):
        h = [m for m in l if m]
        w = np.array([m['act'] for m in h]) if h else None
        av = lambda key, fn=lambda v: v: float(np.average([fn(m[key]) for m in h], weights=w)) if h else float('nan')
        print(f"{g:14s} {len(l):5d} {len(l) - len(h):4d} {av('sim'):6.3f} {av('env'):6.3f} {av('lvl', abs):7.1f} {av('gap'):6.2f}")

main()
