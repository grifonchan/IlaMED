#!/usr/bin/env python3
"""1359 restarts at slow periods, at ever different points of the sound before: for player/test_paula.c on a real Amiga.
   make_slow_mod.py out.mod"""
import random, struct, sys
random.seed(7)
L = [160, 168, 176, 184]                  # bytes of the four looped samples: a lost restart is out of step
h = b'slow restarts'.ljust(20, b'\0')
for i in range(31):
    n = L[i] if i < 4 else 0
    h += b'x'.ljust(22, b'\0') + struct.pack('>HBBHH', n // 2, 0, 20 if n else 0, 0, n // 2 if n else 1)
h += bytes([6, 127]) + bytes(range(6)).ljust(128, b'\0') + b'M.K.'
P = [856, 808, 762, 720, 678, 640, 428, 214]
body = b''
for p in range(6):
    for r in range(64):
        for c in range(4):
            per = random.choice(P) if random.random() < .75 else 0
            ins = c + 1 if per else 0
            cmd, arg = (0xF, 5) if (p, r, c) == (0, 0, 0) else (0xE, 0x90 | random.choice((2, 3, 4))) if random.random() < .15 else (0, 0)
            body += bytes([(ins & 0xF0) | per >> 8, per & 255, (ins & 15) << 4 | cmd, arg])
smp = b''.join(bytes((40 if (k // 8) & 1 else 216) for k in range(n)) for n in L)
open(sys.argv[1], 'wb').write(h + body + smp)
