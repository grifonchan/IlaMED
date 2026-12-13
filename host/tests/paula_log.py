#!/usr/bin/env python3
"""What Paula did on a real Amiga (player/test_paula.c) against what ilarender a500 expects (A500_LOG=file).
   paula_log.py amiga.log pc.log [-v]
Each channel is a chain of passes (the time from a reload to the next): they must come in the same order, at the same
time and as long. Passes under 3 ms (silence, tiny loops) are too short for the polling program: told together."""
import sys
def rd(p):
    L = [l.split() for l in open(p)]; hz = float(L[0][1]); ev = {}
    for a, b in L[1:]: ev.setdefault(int(a), []).append(float(b) / hz * 1000)
    return ev
def passes(t):
    out = []                                    # [start, length], length 0 = a stretch of tiny ones
    for a, b in zip(t, t[1:]):
        if b - a < 3:
            if out and out[-1][1] == 0: continue
            out.append([a, 0])
        else: out.append([a, b - a])
    return out
A, B = rd(sys.argv[1]), rd(sys.argv[2]); bad = 0
t0 = min(v[0] for k, v in A.items() if k < 4) - min(v[0] for k, v in B.items() if k < 4)
for c in range(4):
    if len(A.get(c, [])) < 2 and len(B.get(c, [])) < 2: continue
    a, b = passes(A.get(c, [])), passes(B.get(c, []))
    end = min(a[-1][0] - t0, b[-1][0]) if a and b else 0
    b = [x for x in b if x[0] < end]; used = 0; ok = 0; late = 0; miss = []
    for s, n in b:
        while used < len(a) and a[used][0] - t0 < s - 4: used += 1
        k = used; hit = None
        while k < len(a) and a[k][0] - t0 < s + 4:
            if (n == 0) == (a[k][1] == 0) and abs(a[k][1] - n) < 1.5: hit = a[k]; break
            k += 1
        if hit: ok += 1; late = max(late, abs(hit[0] - t0 - s))
        else: miss.append((round(s), round(n, 1)))
    print('channel %d: %d passes of %d as expected, at most %.1f ms apart%s' % (c, ok, len(b), late, ' | missing (ms, length): %s' % miss[:8] if miss else ''))
    bad += len(miss) > 0.01 * len(b)
    if '-v' in sys.argv:
        for n, x in (('amiga', a), ('pc   ', b)): print('  ', n, ' '.join('%d:%.0f' % (s - (t0 if n == 'amiga' else 0), l) for s, l in x[:40]))
for w in (8, 9):
    a, b = A.get(w, []), B.get(w, [])
    if a or b: print('filter', 'on ' if w == 9 else 'off', ' amiga', [round(x - t0) for x in a][:12], ' pc', [round(x) for x in b][:12])
sys.exit(bad > 0)
