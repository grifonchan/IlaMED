#!/usr/bin/env python3
"""ProTracker MOD (M.K.) from a compact module's .ilb: every sound and every volume kept.

    ilb2mod.py in.ilb out.mod BPM TPL "title"

One row per tick (speed 1), so delays and volume slides need no effect of their own. More than 31 sounds share
samples, reached with 9xx: a sample ends with its one looped sound, the others before it are written out to the
length the song needs and stopped with C00. A 9xx leaves no room for the volume of its note, so a sound played at
volumes far apart is there once for each, its level in the data. BPM is rounded: a MOD has whole ones only."""
import collections, math, os, struct, sys
import numpy as np

PAL = 3546895.0
TAB = [856,808,762,720,678,640,604,570,538,508,480,453,428,404,381,360,339,320,302,285,269,254,240,226,214,202,190,180,170,160,151,143,135,127,120,113]
PAD = 420                                   # silence after a sound: the stop comes a tick late at worst


def cells(d):
    u = lambda f, o: struct.unpack_from('>' + f, d, o)
    song, = u('I', u('I', 8)[0]); nseq, = u('H', song + 2); sq, blk = u('II', song + 12)
    seq, B = u(f'{nseq}H', sq), {}
    for k in set(seq):
        b, = u('I', blk + 4 * k); B[k] = []
        for i in range(u('H', b)[0]):
            p = b + u('H', b + 2 + 2 * i)[0]; n = d[p]; p += 1; C = []
            for _ in range(n):
                m = d[p]; p += 1; c = dict(note=0, ins=0, v=-1, fx=[])
                if m & 1: c['note'] = d[p]; p += 1
                if m & 2: c['ins'] = d[p]; p += 1
                if m & 4: c['v'] = d[p] - 1; p += 1
                for bit in (8, 16):
                    if m & bit: c['fx'].append((d[p], d[p + 1])); p += 2
                C.append(c)
            B[k].append(C)
    return seq, B


def ticks(d, tpl):
    """per channel: notes [(tick, note, ins)] and the volume at every tick; total ticks, tick the song goes back to"""
    seq, B = cells(d); pos = row = t = 0; seen = {}; nt = max([4] + [len(r) for b in B.values() for r in b]); N = [[] for _ in range(nt)]; V = [[] for _ in range(nt)]; vol = [0] * nt; odd = collections.Counter()
    while (pos, row) not in seen:
        seen[pos, row] = t; C = B[seq[pos]][row]; brk = jmp = None; sl = [0] * nt
        for c, x in enumerate(C):
            if x['note'] and x['note'] < 128: N[c].append((t, x['note'], x['ins']))
            elif x['note']: odd['note %d' % x['note']] += 1
            if x['v'] >= 0: vol[c] = x['v']
            for f, a in x['fx']:
                if f == 9: tpl = a or tpl
                elif f == 0x0f and a == 0: brk = brk or 0
                elif f == 0x1d: brk = a
                elif f == 0x0b: jmp = a
                elif f == 0x0d: sl[c] = (a >> 4) - (a & 15) if not (a >> 4 and a & 15) else a >> 4
                else: odd['%02X%02X' % (f, a)] += 1
        for k in range(tpl):
            for c in range(nt):
                if k: vol[c] = min(64, max(0, vol[c] + sl[c]))
                V[c].append(vol[c])
        t += tpl
        if brk is not None or jmp is not None: pos, row = (pos + 1 if jmp is None else jmp), brk or 0
        else: row += 1
        if row >= len(B[seq[pos % len(seq)]]) and brk is None and jmp is None: pos, row = pos + 1, 0
        if pos >= len(seq): pos = 0
    return N, V, t, seen[pos, row], odd


def at(x, pos):                             # windowed sinc, x continued as given
    W = 16; i = np.floor(pos).astype(int); f = pos - i; k = np.arange(-W + 1, W + 1)
    g = np.sinc(k[None] - f[:, None]) * (.5 + .5 * np.cos(np.pi * np.clip((k[None] - f[:, None]) / W, -1, 1)))
    ix = i[:, None] + k[None]; v = np.where((ix >= 0) & (ix < len(x)), x[np.clip(ix, 0, len(x) - 1)], 0)
    return (v * g).sum(1)


def convert(src, out, bpm, tpl, title):
    d = open(src, 'rb').read(); N, V, total, back, odd = ticks(d, tpl); it, = struct.unpack_from('>I', d, 12); B = round(bpm); tick = 2.5 / B
    uses = collections.defaultdict(list)    # sound -> (channel, tick, note, ticks it sounds)
    for c in range(4):
        for i, (t, n, s) in enumerate(N[c]):
            e = N[c][i + 1][0] if i + 1 < len(N[c]) else total
            while e > t + 1 and V[c][e - 1] == 0: e -= 1
            uses[s].append((c, t, n, e - t))
    snd = {}; every = {}; src_of = {}       # a sound at volumes far apart: one entry each
    for s, U in uses.items():
        vs = collections.Counter(V[c][t] for c, t, n, l in U); left = dict(vs); k = 0; wide = 2 if len(uses) > 12 else 64
        while left:
            m = max(left, key=lambda v: sum(a for b, a in left.items() if abs(b - v) <= wide)); g = {v for v in left if abs(v - m) <= wide}
            every[s, k] = [u for u in U if V[u[0]][u[1]] in g]; left = {v: a for v, a in left.items() if v not in g}; k += 1
    for key, U in every.items():
        s = key[0]
        for u in U: src_of[u[0], u[1]] = key
        off, L, ls, ll = struct.unpack_from('>4I', d, struct.unpack_from('>I', d, it + 4 * s)[0]); P, = struct.unpack_from('>H', d, struct.unpack_from('>I', d, it + 4 * s)[0] + 16)
        x = np.frombuffer(d[off:off + L], np.int8).astype(float); P /= 2
        lo, hi = min(u[2] for u in U), max(u[2] for u in U)
        k = round(12 * math.log2(856 / P)); k = min(k, 35 - (hi - 25)); k = max(k, -(lo - 25))
        if k + hi - 25 > 35: sys.exit(f'sound {s}: more than three octaves')
        q = P / (856 / 2 ** (k / 12))       # new samples for an old one
        if ll:
            M = max(2, round(ll * q / 2) * 2); q = M / ll; A = math.ceil(ls * q / 2) * 2
        else: M = 0; A = int(L * q) // 2 * 2
        need = max(int(u[3] * tick * PAL / TAB[k + u[2] - 25]) + 2 for u in U) // 2 * 2
        if ll:                              # the loop goes round for as long as it must
            R = ls + ll; y = np.concatenate([x[:R], np.tile(x[ls:R], int(math.ceil((max(need, A + M) / q + 40 - R) / ll)) + 1 if max(need, A + M) / q + 40 > R else 1)])
            full = at(y, np.arange(max(need, A + M)) / q)
        else: full = at(x, np.arange(A) / q)
        snd[key] = dict(k=k, full=full, need=min(need, len(full)), tail=A + M, loop=M, uses=U, v=collections.Counter(V[c][t] for c, t, n, l in U))
    save = lambda s: snd[s]['need'] - snd[s]['tail'] if snd[s]['loop'] else -1
    rank = sorted(snd, key=save, reverse=True); n = count = len(snd)
    loops = [s for s in rank if save(s) > 0][:31]; rest = [s for s in rank if s not in loops]
    slots = [dict(tail=s, body=[]) for s in loops] + [dict(tail=None, body=[]) for _ in range(min(31, n) - len(loops))]
    top = lambda s: snd[s]['v'].most_common(1)[0][0]
    size = lambda s: (snd[s]['need'] + PAD + 255) & ~255
    for s in sorted(rest, key=lambda s: -len(snd[s]['uses'])):
        free = [g for g in slots if g['tail'] is None and not g['body']]
        if free: free[0]['body'].append(s); continue
        ok = [g for g in slots if sum(map(size, g['body'])) + size(s) <= 65280]
        def cost(g):
            m = g['body'] + ([g['tail']] if g['tail'] is not None else []); return (min(abs(top(a) - top(s)) for a in m) if m else 0, sum(map(size, g['body'])))
        min(ok, key=cost)['body'].append(s)
    where, smp, clip = {}, [], 0
    for g in slots:
        m = g['body'] + ([g['tail']] if g['tail'] is not None else [])
        bad = lambda s: sum(snd[s]['v'].values()) - snd[s]['v'].most_common(1)[0][1]
        g['body'].sort(key=bad, reverse=True); m = g['body'] + ([g['tail']] if g['tail'] is not None else [])
        w = collections.Counter()
        for s in m[1:] or m: w.update(snd[s]['v'])
        g['vol'] = max(map(top, m[1:] or m)); data = b''; ls = ll = 0
        for s in m:
            S = snd[s]; where[s] = (len(smp) + 1, len(data) // 256, S['k'], s == g['tail'] or len(m) == 1)
            S['gain'] = min(1, max(1, top(s)) / g['vol']) if g['vol'] and len(m) > 1 and s != m[0] else 1
            y = S['gain'] * S['full'][:S['tail'] if s == g['tail'] else S['need']].copy(); clip += int((abs(y) > 127.5).sum())
            if s != g['tail']: f = min(64, len(y)); y[-f:] *= np.linspace(1, 0, f) if len(S['full']) > S['need'] else 1
            b = np.clip(np.round(y), -128, 127).astype(np.int8).tobytes()
            if s == g['tail']: ls, ll = len(data) + S['tail'] - S['loop'], S['loop']
            elif len(m) > 1: b += bytes(size(s) - len(b))
            data += b
        assert len(data) < 131072 and len(data) % 2 == 0
        smp.append((data, g['vol'], ls, ll))
    # rows: an empty one with speed and tempo, then one per tick; the place the song goes back to opens a pattern
    R = [[[0, 0, 0, 0] for _ in range(4)] for _ in range(total + 1)]; late = []; over = 0
    R[0][0][2:] = [15, 1]; R[0][1][2:] = [15, B]
    for c in range(4):
        cur = 0; nt = {t: (n, s) for t, n, s in N[c]}; stop = {}; gain = 1
        for i, (t, n, s) in enumerate(N[c]):
            e = N[c][i + 1][0] if i + 1 < len(N[c]) else total; s = src_of[c, t]
            if not where[s][3]:             # a sound with another one after it: stopped where its data ends
                z = t + math.ceil(snd[s]['need'] / (PAL / TAB[where[s][2] + n - 25]) / tick)
                if z < e: stop.update({q: 1 for q in range(z, e)})
        for t in range(total):
            x = R[t + 1][c]
            if t in nt: gain = snd[src_of[c, t]]['gain']
            want = 0 if t in stop else min(64, round(V[c][t] / gain)); over += V[c][t] / gain > 65
            if t in nt:
                n, s = nt[t]; s = src_of[c, t]; g, o, k, _ = where[s]; x[0], x[1] = TAB[k + n - 25], g; cur = smp[g - 1][1]
                if o: x[2:] = [9, o]; late += [abs(cur - want)] if cur != want else []
                elif cur != want: x[2:] = [12, want]; cur = want
            elif cur != want: x[2:] = [12, want]; cur = want
    def put(r, fx, arg):
        c = min(range(4), key=lambda c: (R[r][c][2] == 9, R[r][c][0] > 0 and R[r][c][2] > 0, R[r][c][2] > 0))
        o = R[r][c][2:]; R[r][c][2:] = [fx, arg]
        if o[0] == 12 and r + 1 < len(R) and not R[r + 1][c][2]: R[r + 1][c][2:] = o
        return int(o[0] > 0)
    lost = 0; pats = []; cut = back + 1
    for a, b in ((0, cut), (cut, len(R))):
        if a and a < len(R): home = len(pats)
        for i in range(a, b, 64): pats.append((i, min(i + 64, b)))
    for a, b in pats[:-1]:
        if b - a < 64: lost += put(b - 1, 13, 0)
    lost += put(len(R) - 1, 11, home)
    if len(pats) > 100: sys.exit('too long for a MOD')      # what ProTracker plays
    f = title.encode()[:20].ljust(20, b'\0')
    for i in range(31):
        if i < len(smp): y, v, ls, ll = smp[i]; f += (b'sample %d' % (i + 1)).ljust(22, b'\0') + struct.pack('>HBBHH', len(y) // 2, 0, v, ls // 2, ll // 2 if ll else 1)
        else: f += bytes(22) + struct.pack('>HBBHH', 0, 0, 0, 0, 1)
    f += bytes([len(pats), 127]) + bytes(range(len(pats))).ljust(128, b'\0') + (b'M!K!' if len(pats) > 64 else b'M.K.')
    for a, b in pats:
        p = bytearray(1024)
        for r in range(a, b):
            for c, (per, g, fx, arg) in enumerate(R[r]): p[(r - a) * 16 + c * 4:(r - a) * 16 + c * 4 + 4] = bytes([g & 0xf0 | per >> 8, per & 255, (g & 15) << 4 | fx, arg])
        f += bytes(p)
    f += b''.join(y if ll else bytes(2) + y[2:] for y, _, _, ll in smp); open(out, 'wb').write(f)
    print(f'{os.path.basename(out)}: {len(f)} bytes, {len(uses)} sounds ({count} with their volumes) in {len(smp)} samples ({sum(len(s[0]) for s in smp)} bytes), {len(pats)} patterns, back to {home}, BPM {B} ({bpm}); notes {sum(map(len, N))}, '
          f'volume one tick late {len(late)} (most {max(late, default=0)}), too loud {over}, effects moved {lost}, clipped {clip}, unknown {dict(odd)}')


if __name__ == '__main__': convert(sys.argv[1], sys.argv[2], float(sys.argv[3]), int(sys.argv[4]), sys.argv[5])
