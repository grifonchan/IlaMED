#!/usr/bin/env python3
"""EEx with a jump on the same row (D05, B03), and samples whose loop does not fit: too long, or its start in bytes.
   make_delay_mod.py out.mod"""
import struct, sys
P = [428, 381, 339, 320, 285, 254, 226, 214, 190, 170, 160, 143]
def wave(n, loud): return bytes((loud if (k // 16) & 1 else 256 - loud) if k < n // 2 else (loud // 2 if (k // 8) & 1 else 256 - loud // 2) for k in range(n))
S = [(wave(1000, 100), 2, 1000), (wave(2000, 90), 1500, 900), (wave(800, 80), 0, 2)]      # data, loop start, loop length
C = {}
for pos in range(4):
    for r in range(0, 16, 2): C[pos, r, 0] = (P[(r // 2 + pos * 3) % 12], 1 + r // 2 % 3, 0, 0)
    for r in range(16): C[pos, r, 3] = (P[(r + pos * 5) % 12], 3, 0xC, 0x20)
C[0, 6, 1] = (0, 0, 14, 0xE3); C[0, 6, 2] = (0, 0, 13, 5)         # the delay goes on in pattern 1, over row 5: then row 6
C[1, 9, 2] = (0, 0, 14, 0xE2); C[1, 9, 1] = (0, 0, 11, 3)         # on to position 3, row 1
C[3, 12, 1] = (0, 0, 13, 0)
h = b'delay and jump'.ljust(20, b'\0')
for i in range(31):
    d, ls, ll = S[i] if i < len(S) else (b'', 0, 2)
    h += b''.ljust(22, b'\0') + struct.pack('>HBBHH', len(d) // 2, 0, 64, ls // 2, ll // 2)
h += bytes([4, 127]) + bytes(range(4)).ljust(128, b'\0') + b'M.K.'
for pos in range(4):
    for r in range(64):
        for c in range(4):
            p, i, fx, a = C.get((pos, r, c), (0, 0, 0, 0)); h += bytes([(i & 0xF0) | p >> 8, p & 255, (i & 15) << 4 | fx, a])
open(sys.argv[1], 'wb').write(h + b''.join(d for d, _, _ in S))
