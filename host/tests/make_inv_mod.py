#!/usr/bin/env python3
"""EFx (invert loop) and the start that 9xx leaves to the notes without an instrument number, to E9x and to EDx.
   make_inv_mod.py out.mod [tracks: 4 or 8]"""
import struct, sys
T = int(sys.argv[2]) if len(sys.argv) > 2 else 4
P = [428, 381, 339, 320, 285, 254, 226, 214]
half = lambda n: bytes(100 if k % 64 < 32 else 156 for k in range(n))        # as its bytes are inverted the sound goes and comes back
step = bytes((6 + k // 256 * 7) * (1 if (k // 16) & 1 else -1) & 255 for k in range(4096))      # the level says the place
S = [(half(64), 0, 64), (half(192), 64, 128), (half(256), 0, 64), (step, 0, 2)]      # data, loop start, length (the third: a loop from 0 in a longer sample)
C = {}
for pos in range(2):
    for r, x in ((0, 15), (16, 14), (32, 12), (48, 0)): C[pos, r, 0] = (P[(r // 16 + pos) % 8], 1 + r // 16 % 3, 14, 0xF0 | x)
    for r in range(0, 64, 8): C[pos, r, 1] = (P[r // 8], 3 if r % 16 == 0 else 0, 14, 0xFD) if r < 48 else (P[r // 8], 2, 3, 8)
    C[pos, 20, 2] = (0, 0, 14, 0xE2)                                         # the invert loops go on while the row waits
    for k, c in enumerate(((428, 4, 9, 3), (428, 0, 0, 0), (428, 0, 9, 0), (0, 0, 14, 0x93), (428, 4, 0, 0), (0, 0, 9, 5), (428, 0, 14, 0xD2), (428, 0, 9, 12), (428, 0, 0, 0), (381, 4, 9, 2))):
        C[pos, k * 6, 3] = c
    for t in range(4, T):                                                    # without EFx: two tracks that invert the same byte on the same tick undo each other
        for r in range(64):
            p, i, fx, a = C.get((pos, r, t - 4), (0, 0, 0, 0))
            if fx == 14 and a >> 4 == 15: fx = a = 0
            if (p or i or fx) and (r, t) != (20, 6): C[pos, r, t] = (p, i, fx, a)
h = b'invert loop, 9xx'.ljust(20, b'\0')
for i in range(31):
    d, ls, ll = S[i] if i < len(S) else (b'', 0, 2)
    h += b''.ljust(22, b'\0') + struct.pack('>HBBHH', len(d) // 2, 0, 40 if i < 3 else 64, ls // 2, ll // 2)
h += bytes([2, 127]) + bytes(range(2)).ljust(128, b'\0') + (b'M.K.' if T == 4 else b'%dCHN' % T)
for pos in range(2):
    for r in range(64):
        for c in range(T):
            p, i, fx, a = C.get((pos, r, c), (0, 0, 0, 0)); h += bytes([(i & 0xF0) | p >> 8, p & 255, (i & 15) << 4 | fx, a])
open(sys.argv[1], 'wb').write(h + b''.join(d for d, _, _ in S))
