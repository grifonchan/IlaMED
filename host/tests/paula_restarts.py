#!/usr/bin/env python3
"""Notes that a real Amiga did not restart: paula_restarts.py amiga.log pc.log (the logs of paula_log.py; make_slow_mod.py's song).
A lost restart lets the old loop go on, so the reloads after it are out of step with the model's."""
import bisect, sys

def load(name):
    r = {}
    for l in open(name).read().split('\n')[1:]:
        if l: a, b = l.split(); r.setdefault(int(a), []).append(float(b) / 709.379)
    return r

A, B = load(sys.argv[1]), load(sys.argv[2])
R = []                                     # channel, start, its first reload, length of a pass, the next start
for c in range(4):
    on = B.get(30 + c, [])
    for s, e in zip(on, on[1:] + [on[-1] + 100] if on else []):
        i = bisect.bisect(B[c], s + .05)
        if i < len(B[c]) and s + 4 < B[c][i] < e - 4: R.append((c, s, B[c][i], B[c][i] - s, e))
R.sort(key=lambda x: x[1])
if not R: sys.exit('no restarts in the model: A500_LOG from this version of ilarender?')

def hits(rs, o):
    n = 0
    for c, s, d, p, e in rs:
        L = A.get(c, []); j = bisect.bisect(L, d - o - .6); n += j < len(L) and L[j] + o < d + .6
    return n

o, n, lost = None, 0, []
for k in range(0, int(R[-1][1]) + 1, 2000):      # the CIA's tick is a little shorter than the model's: the two drift by some ms a minute
    rs = [r for r in R if k <= r[1] < k + 2000]
    if not rs: continue
    o = max([x / 8 for x in range(-240, 241)] if o is None else [o + x / 10 for x in range(-12, 13)], key=lambda x: hits(rs, x))
    for c, s, d, p, e in rs:
        w = [(x + o - d + p / 2) % p - p / 2 for x in A.get(c, []) if s + 2.5 < x + o < min(e - 1.5, d + 1.6 * p)]      # (the first passes: the first is a little shorter than the others)
        if not w: continue
        n += 1; w = sorted(w, key=abs)[len(w) // 2]
        if abs(w) > 2.2: lost.append((c, round(s)))
print('%d restarts, %d lost%s' % (n, len(lost), ': (channel, ms) %s' % lost[:10] if lost else ''))
sys.exit(bool(lost) or n < 50)
