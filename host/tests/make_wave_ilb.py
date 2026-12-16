#!/usr/bin/env python3
"""make_wave_ilb.py in.ilb out.ilb: the same song with moving loops (ILB_F_WAVE), for the checks of the players.
Every loop of 8 bytes or more becomes a quarter of itself that goes on, step by step, to rest at the last quarter.
The instrument records are written again, 36 bytes each, before the file's last (silent) word."""
import struct, sys

d = bytearray(open(sys.argv[1], 'rb').read())
assert d[:4] == b'ILBK' and not d[5] & 2
highest = d[7]
tab = struct.unpack_from('>I', d, 12)[0]
out = d[:-2]
moving = 0
for i in range(1, highest + 1):
    at = struct.unpack_from('>I', d, tab + 4 * i)[0]
    if not at:
        continue
    rec = bytearray(d[at:at + 28]) + bytearray(8)
    ls, ll = struct.unpack_from('>II', rec, 8)
    win = (ll // 4) & ~1
    if ll >= 8:
        struct.pack_into('>II', rec, 8, ls + 3 * win, win)
        step = win if i % 2 else 2 * win              # (two steps of 2: past the end, it must stop on it)
        struct.pack_into('>IHBB', rec, 28, ls, step, 1 + i % 3, 0)
        moving += 1
    struct.pack_into('>I', out, tab + 4 * i, len(out))
    out += rec
out[5] |= 2
open(sys.argv[2], 'wb').write(out + b'\0\0')
print('%d moving loops' % moving)
