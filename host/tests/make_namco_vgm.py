#!/usr/bin/env python3
"""A VGM with the Namco boards' sound beside the WSG, no game data: IlaMED's commands 0xD8 (WSG), 0xD9 (52XX) and
0xDA (54XX) with made-up content.
   make_namco_vgm.py out.vgm
0-1 s     the 15XX speaks: voices 0 and 2 at frequency 0, their phase rewritten every 10 samples (a 330 Hz staircase)
1-2 s     the 52XX plays sample 1 (a 500 Hz square of nibbles, 0.5 s), then sample 2 (a 250 Hz one, 0.25 s)
2-3 s     the 54XX: type A plays sound 1 (a decaying 300 Hz tone, 0.6 s), type C sound 2 (noise, 0.4 s) stopped at 0.2 s
3-4 s     the same speech as at 0 s (it must be the same sample) and the 52XX's sample 1 again
The ROM of the 52XX: its table (entry k = byte k, byte k + 16) and the nibbles; the 54XX's bank: two sounds."""
import struct, sys, math

body = bytearray()
def wsg(port, reg, val): body.extend((0xD8, port, reg, val))
def n52(val): body.extend((0xD9, 0, 0, val))
def n54(typ, val): body.extend((0xDA, 0, typ, val))
def wait(n):                    # as IlaMED writes them (0x7n up to 16 samples): the file saves back identical
    while n:
        k = min(n, 65535)
        body.extend((0x70 + k - 1,) if k <= 16 else (0x61, k & 255, k >> 8))
        n -= k
def block(typ, data): body.extend(struct.pack('<BBBIII', 0x67, 0x66, typ, 8 + len(data), len(data), 0) + data)

# 52XX ROM: sample 1 from 0x20, sample 2 after it (4000 nibbles a second, low nibble first)
s1 = [(13 if (i // 4) % 2 else 2) for i in range(2000)]          # 500 Hz square, 0.5 s
s2 = [(12 if (i // 8) % 2 else 3) for i in range(1000)]          # 250 Hz, 0.25 s
def pack(n): return bytes((n[i] | (n[i + 1] << 4)) for i in range(0, len(n), 2))
d1, d2 = pack(s1), pack(s2)
ent = [0x20, 0x20 + len(d1), 0x20 + len(d1) + len(d2)]
rom = bytearray(32)
for k, e in enumerate(ent): rom[k] = e & 255; rom[k + 16] = e >> 8
rom += d1 + d2
block(0xBE, bytes(rom))
# 54XX bank at 44100 Hz
t1 = [int(9000 * math.exp(-i / 8000.0) * math.sin(2 * math.pi * 300 * i / 44100)) for i in range(26460)]
seed, t2 = 12345, []
for i in range(17640):
    seed = (seed * 1103515245 + 12345) & 0x7fffffff
    t2.append(((seed >> 16) & 0x3fff) - 0x2000)
bank = struct.pack('<HH', 2, 44100) + struct.pack('<IIII', 0, len(t1), len(t1), len(t2))
bank += b''.join(struct.pack('<h', v) for v in t1 + t2)
block(0xBF, bank)

for i in range(32):                                               # wave 0: a ramp (the speech's steps)
    wsg(1, i, i // 2)
wsg(2, 0, 1)
def speech():
    for v in (0, 2): wsg(0, v * 8, 0); wsg(0, v * 8 + 1, 15)
    for k in range(4410):                                         # 1 s, 330 Hz of steps 4 and 28
        ph = 4 if (k * 330 * 2 * 10 // 44100) % 2 else 28
        for v in (0, 2): wsg(0, v * 8 + 5, ph)
        wait(10)
    for v in (0, 2): wsg(0, v * 8 + 1, 0)
speech()                                                          # 0-1 s
n52(1); wait(26460); n52(2); wait(17640)                          # 1-2 s
n54(0, 1); wait(8820); n54(2, 2); wait(8820); n54(2, 0); wait(26460)   # 2-3 s
n52(1); speech()                                                  # 3-4 s
wait(22050)
body.append(0x66)
h = bytearray(0x110)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 8, 0x172)
struct.pack_into('<I', h, 0x34, 0x110 - 0x34)
h[0x100:0x104] = b'IWSG'
struct.pack_into('<III', h, 0x104, 24000 | 0x80000000, 1536000, 1536000)
# the length: the sum of the waits
p, tot = 0, 0
while p < len(body):
    op = body[p]
    if op == 0x61: tot += body[p + 1] | (body[p + 2] << 8); p += 3
    elif 0x70 <= op <= 0x7F: tot += op - 0x6F; p += 1
    elif op == 0x67: p += 7 + struct.unpack_from('<I', body, p + 3)[0]
    elif op == 0x66: p += 1
    else: p += 4
struct.pack_into('<I', h, 0x18, tot)
d = h + body
struct.pack_into('<I', d, 4, len(d) - 4)
open(sys.argv[1], 'wb').write(d)
