#!/usr/bin/env python3
"""Left / right check of the VGM conversion: every chip channel alone, the original against the module.

v2s_ab.py compares in mono, so a voice on the wrong side does not show there. Here, for each channel:
  pan   the mean place of the sound, -1 left .. +1 right, original and module
  err   the mean distance between the two over time (50 ms windows, weighted by level), 0 = same place
  L, R  the module's level against the original's on that side, dB (a silent side is left out)

usage: pan_ab.py <ilarender> [--sec N] [--all] files...      (--all: also the channels that match)
"""
import os, subprocess, sys, tempfile, wave
import numpy as np

def rd(p, sec):
    w = wave.open(p); n = w.getnchannels(); r = w.getframerate()
    d = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float).reshape(-1, n)[:sec * r]
    if n == 1: d = np.repeat(d, 2, 1)
    k = r // 20; m = len(d) // k
    d = d[:m * k].reshape(m, k, 2)
    return (d - d.mean(1, keepdims=True)).std(1)          # windows x (L, R), without a constant level

def main():
    a = sys.argv[1:]; sec = 30; every = '--all' in a
    if every: a.remove('--all')
    if '--sec' in a: i = a.index('--sec'); sec = int(a[i + 1]); del a[i:i + 2]
    tool, files = a[0], a[1:]
    tot = []; env = dict(os.environ, ILA_CHANMAP='1')
    with tempfile.TemporaryDirectory() as W:
        for f in files:
            out = subprocess.run([tool, 'vgm2ilmd', f, W + '/s.ilmd'], env=env, capture_output=True, text=True, errors='replace').stdout
            for l in out.splitlines():
                if not l.startswith('MAP '): continue
                m = l.split(None, 6)
                if int(m[4]) < 0: continue
                for q in ('o', 'c'):
                    if os.path.exists(f'{W}/{q}.wav'): os.remove(f'{W}/{q}.wav')
                subprocess.run([tool, 'vgm', f, W + '/o.wav', str(sec)], env=dict(os.environ, ILA_VGM_ONLY=','.join(m[1:4])), capture_output=True)
                subprocess.run([tool, 'render', W + '/s.ilmd', W + '/c.wav', str(sec)], env=dict(os.environ, ILA_SOLO=m[4]), capture_output=True)
                try: o, c = rd(W + '/o.wav', sec), rd(W + '/c.wav', sec)
                except (OSError, wave.Error, EOFError): continue
                n = min(len(o), len(c)); o, c = o[:n], c[:n]
                s = lambda x: (x[:, 1] - x[:, 0]) / np.maximum(x.sum(1), 1e-9)
                wt = np.minimum(o.sum(1), c.sum(1))
                if wt.sum() < 10: continue
                err = (np.abs(s(o) - s(c)) * wt).sum() / wt.sum()
                po, pc = (s(o) * wt).sum() / wt.sum(), (s(c) * wt).sum() / wt.sum()
                lo, lc = np.sqrt((o ** 2).mean(0)), np.sqrt((c ** 2).mean(0))
                db = ['   -' if lo[k] < 2 or lc[k] < 2 else f'{20 * np.log10(lc[k] / lo[k]):+5.1f}' for k in (0, 1)]
                tot.append(err)
                if every or err > 0.1: print(f'{err:5.3f}  pan {po:+.2f} {pc:+.2f}  L {db[0]} R {db[1]}  {os.path.basename(f)[:34]:34} {m[6]}')
    if tot: print(f'{len(tot)} channels: mean err {np.mean(tot):.3f}, over 0.1: {sum(e > 0.1 for e in tot)}')
main()
