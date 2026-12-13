#!/usr/bin/env python3
"""A random MOD full of instruments without a note (ProTracker changes the sound at the end of the loop).
   make_swap_mod.py out.mod [seed] [channels 4 or 8] [plain: no other effects]"""
import random, struct, sys
out, seed, ch = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1, int(sys.argv[3]) if len(sys.argv) > 3 else 4
R = random.Random(seed)
PER = [856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113]
head, data = b'swap test'.ljust(20, b'\0'), b''
for i in range(31):
    n = [0, 32, 64, 128, 400, 1500, 4000, 9000][R.randrange(8)] if i < 12 else 0
    kind = R.randrange(4)                       # no loop, all of it, an attack and a loop, the start again
    ls, ll = (0, 2) if kind == 0 or n < 32 else (0, n) if kind == 1 else (n // 4 * 2, n // 8 * 2) if kind == 2 else (0, n // 4 * 2)
    if n and ls + ll > n: ll = n - ls
    w, a = R.choice([8, 16, 31, 32, 50]), R.randrange(40, 120)
    data += bytes(((a if (k % w) * 2 < w else -a) if i & 1 else int(a * (2 * (k % w) / w - 1))) & 255 for k in range(n))
    if n: data = data[:-n] + b'\0\0' + data[len(data) - n + 2:]       # silent first word: ProTracker loops it after a one-shot
    head += (b'i%d' % i).ljust(22, b'\0') + struct.pack('>HBBHH', n // 2, R.randrange(16) if R.random() < .2 else 0, R.choice([20, 40, 64]), ls // 2, ll // 2)
pats = b''
for p in range(4):
    for r in range(64):
        for c in range(ch):
            ins, per, fx, arg = 0, 0, 0, 0
            x = R.random()
            if x < .18 or (p == 0 and r == 0): ins, per = R.randrange(1, 14), R.choice(PER)
            elif x < .22: per = R.choice(PER)
            elif x < .48: ins = R.randrange(1, 14)
            elif x < .56: ins, per, fx, arg = R.randrange(1, 14), R.choice(PER), 3, R.randrange(1, 64)
            if len(sys.argv) < 5 and not fx and R.random() < .2: fx, arg = R.choice([(12, R.randrange(65)), (10, R.randrange(16)), (1, 3), (2, 3), (4, 0x47), (14, 0xD0 | R.randrange(1, 6)), (14, 0x90 | R.randrange(1, 6)), (9, R.randrange(20)), (14, 0xC0 | R.randrange(1, 6))])
            pats += bytes([(ins & 0xF0) | per >> 8, per & 255, (ins & 15) << 4 | fx, arg])
open(out, 'wb').write(head + bytes([4, 127] + list(range(4)) + [0] * 124) + (b'M.K.' if ch == 4 else b'8CHN') + pats + data)
