#!/usr/bin/env python3
"""What Paula did on a real Amiga (player/test_paula.c) against what ilarender a500 expects (A500_LOG=file).
   paula_log.py amiga.log pc.log [-v]
Each channel is a chain of passes (the time from a reload to the next): they must come in the same order, at the same
time and as long. Passes under 3 ms (silence, tiny loops) are too short for the polling program: told together."""
import sys
def rd(p):
    L = [l.split() for l in open(p)]; hz = float(L[0][1]); ev = {}
    for a, b in L[1:]: ev.setdefault(int(a), []).append(float(b) / hz * 1000 if int(a) < 10 else int(b))
    return ev
def passes(t):
    out = []                                    # [start, length], length 0 = a stretch of tiny ones
    for a, b in zip(t, t[1:]):
        if b - a < 3:
            if out and out[-1][1] == 0: continue
            out.append([a, 0])
        else: out.append([a, b - a])
    return out
def mixed(A, B):                                 # the 68000 player's mixed channels: the blocks, byte for byte, and the mixer's lead on Paula
    bad = 0
    for c in range(4):
        a, b = A.get(20 + c, []), B.get(20 + c, []); n = min(len(a), len(b))
        if not n: continue
        k = next((i for i in range(n) if a[i] != b[i]), None)
        print('channel %d mixed: %s; when Paula starts the ring again the mixer is at sample %d..%d (expected %d..%d)' % (c, '%d blocks identical' % n if k is None else 'block %d of %d is DIFFERENT' % (k, n),
              min(A[10 + c][2:]), max(A[10 + c][2:]), min(B[10 + c][2:]), max(B[10 + c][2:])))
        bad += k is not None
    return bad
A, B = rd(sys.argv[1]), rd(sys.argv[2]); bad = mixed(A, B)
t0 = min(v[0] for k, v in A.items() if k < 4) - min(v[0] for k, v in B.items() if k < 4)
# the program starts to listen a little after the first reload: the two are laid one over the other by all the long passes
import bisect
la, lb = [[(c, round(s, 2), n) for c in range(4) for s, n in passes(L.get(c, [])) if n > 8] for L in (A, B)]
def fit(d):
    by = {}
    for c, s, n in la: by.setdefault(c, []).append(s - t0 - d)
    return sum(1 for c, s, n in lb if c in by and (k := bisect.bisect(by[c], s - 1)) < len(by[c]) and by[c][k] < s + 1)
d = max((x / 2 for x in range(-20, 21)), key=lambda x: (fit(x), -abs(x))); t0 += d
if d: print('the first reload was seen %.1f ms late' % -d)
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
    # the same by the single reloads, at least 5 ms from the one before: the program is deaf during a tick's interrupt and sees some late, never early
    ra, rb = [x - t0 for x in A.get(c, [])], B.get(c, []); rb = [y for x, y in zip(rb, rb[1:]) if y - x > 5 and y < end]; seen = []; lost = []
    for y in rb:
        k = bisect.bisect(ra, y - 1)
        if k < len(ra) and ra[k] < y + 5: seen.append(ra[k] - y)
        else: lost.append(round(y))
    print('           %d reloads of %d seen, %d of them more than 1 ms late%s' % (len(seen), len(rb), sum(x > 1 for x in seen), ', at ms %s missing' % lost[:8] if lost else ''))
    bad += len(lost) > 0.01 * len(rb)
    if '-v' in sys.argv:
        for n, x in (('amiga', a), ('pc   ', b)): print('  ', n, ' '.join('%d:%.0f' % (s - (t0 if n == 'amiga' else 0), l) for s, l in x[:40]))
for w in (8, 9):
    a, b = A.get(w, []), B.get(w, [])
    if a or b: print('filter', 'on ' if w == 9 else 'off', ' amiga', [round(x - t0) for x in a][:12], ' pc', [round(x) for x in b][:12])
sys.exit(bad > 0)
