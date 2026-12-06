#!/usr/bin/env python3
"""Compare two renders of the same song: duration, loudness envelope
correlation and dominant pitch per window. Exit 1 if they differ too much.
usage: compare_wav.py a.wav b.wav [min_corr [max_level_ratio]]"""
import sys, wave
import numpy as np


def load(fn):
    with wave.open(fn) as w:
        sr, ch, sw = w.getframerate(), w.getnchannels(), w.getsampwidth()
        raw = w.readframes(w.getnframes())
    if sw == 2:
        a = np.frombuffer(raw, dtype='<i2').astype(np.float64) / 32768
    elif sw == 4:
        a = np.frombuffer(raw, dtype='<f4').astype(np.float64)
    else:
        raise SystemExit('unsupported sample width')
    a = a.reshape(-1, ch).mean(axis=1)
    return sr, a


def resample(a, sr, to):
    if sr == to:
        return a
    n = int(len(a) * to / sr)
    return np.interp(np.linspace(0, len(a) - 1, n), np.arange(len(a)), a)


def envelope(a, sr, win=0.05):
    n = int(sr * win)
    m = len(a) // n
    return np.sqrt((a[:m * n].reshape(m, n) ** 2).mean(axis=1))


def main():
    sra, a = load(sys.argv[1])
    srb, b = load(sys.argv[2])
    min_corr = float(sys.argv[3]) if len(sys.argv) > 3 else 0.9
    b = resample(b, srb, sra)
    la, lb = len(a) / sra, len(b) / sra
    n = min(len(a), len(b))
    ea, eb = envelope(a[:n], sra), envelope(b[:n], sra)
    corr = float(np.corrcoef(ea, eb)[0, 1])
    # spectral similarity per 100 ms window (cosine of magnitude spectra)
    w = int(sra * 0.1)
    sims = []
    for i in range(0, n - w, w):
        fa = np.abs(np.fft.rfft(a[i:i + w] * np.hanning(w)))
        fb = np.abs(np.fft.rfft(b[i:i + w] * np.hanning(w)))
        if fa.sum() > 1e-3 and fb.sum() > 1e-3:
            sims.append(float(fa @ fb / (np.linalg.norm(fa) * np.linalg.norm(fb))))
    spec = float(np.mean(sims)) if sims else 0.0
    # overall level: the second render over the first (a tempo or gain that was left out shows here)
    level = float(np.std(b[:n]) / max(np.std(a[:n]), 1e-9))
    max_level = float(sys.argv[4]) if len(sys.argv) > 4 else 0
    ok = corr >= min_corr and spec >= min_corr and abs(la - lb) < 0.5 and (not max_level or 1 / max_level <= level <= max_level)
    print(f'len {la:.2f}s vs {lb:.2f}s  envelope corr {corr:.3f}  spectral sim {spec:.3f}  level {level:.2f}  {"OK" if ok else "FAIL"}')
    sys.exit(0 if ok else 1)


main()
