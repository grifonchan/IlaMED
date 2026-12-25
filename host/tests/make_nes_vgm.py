#!/usr/bin/env python3
"""Synthetic VGMs of the NES APU (no game data).
   make_nes_vgm.py apu out.vgm   one channel after the other: pulse 1 (the four duties, a decaying envelope, a sweep up),
                                 pulse 2 (constant volume, written lower each 50 ms), triangle (four notes, the linear
                                 counter ends them), noise (long mode at three periods, the short mode once), DMC (a
                                 sample in a RAM block at $C000 at two rates, then looped and stopped)
   make_nes_vgm.py fds out.vgm   the FDS wave channel: a 64-step wave, four notes with its volume envelope, one with
                                 the modulation unit's vibrato
   make_nes_vgm.py <kind> out.vgm <channels>   writes only those channels (p1,p2,tri,noi,dmc,fds): a channel alone"""
import math, struct, sys

body = bytearray()
only = set(sys.argv[3].split(',')) if len(sys.argv) > 3 else None
total = [0]
def wait(n):
    total[0] += n
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k
def w(r, v, ch=None):
    if only is not None and ch is not None and ch not in only: return
    body.extend((0xB4, r, v))

kind = sys.argv[1]
clock = 1789773
w(0x15, 0x0F); w(0x17, 0x40)
if kind == 'apu':
    # pulse 1: duties 0-3, envelope decay with period 3, length 0x08 index (160 frames)
    for i, per in enumerate((0x1AB, 0x17C, 0x153, 0x11C)):
        w(0x00, (i << 6) | 0x03, 'p1'); w(0x01, 0x00, 'p1'); w(0x02, per & 255, 'p1'); w(0x03, 0x08 | (per >> 8), 'p1')
        wait(13230)
    # a sweep up (the period lower every half frame step)
    w(0x00, 0xBF, 'p1'); w(0x01, 0x8A, 'p1'); w(0x02, 0x80, 'p1'); w(0x03, 0x0A, 'p1')
    wait(22050)
    w(0x00, 0x30, 'p1'); wait(2205)
    # pulse 2: constant volume 15 lowered each 50 ms, length halted
    for per in (0x0FD, 0x0E2, 0x0C9):
        w(0x04, 0xBF, 'p2'); w(0x06, per & 255, 'p2'); w(0x07, 0x08 | (per >> 8), 'p2')
        for v in range(15, 3, -2):
            w(0x04, 0xB0 | v, 'p2'); wait(2205)
        w(0x04, 0xB0, 'p2'); wait(2205)
    # triangle: four notes, the linear counter (0x30 quarter frames) ends them
    for per in (0x2A6, 0x23B, 0x1FC, 0x1AB):
        w(0x08, 0x30, 'tri'); w(0x0A, per & 255, 'tri'); w(0x0B, 0x08 | (per >> 8), 'tri')
        wait(13230)
    # noise: long mode at periods 4, 8, 12; short mode at 6. Decaying envelope (period 2)
    for m, p in ((0, 4), (0, 8), (0, 12), (1, 6)):
        w(0x0C, 0x02, 'noi'); w(0x0E, (m << 7) | p, 'noi'); w(0x0F, 0x08, 'noi')
        wait(13230)
    # DMC: 1 KB at $C000: 16 up steps, 16 down (a triangle wave in the delta counter)
    ram = bytes([0xFF, 0xFF, 0x00, 0x00] * 256)
    body.extend((0x67, 0x66, 0xC2)); body.extend(struct.pack('<I', len(ram) + 2)); body.extend(struct.pack('<H', 0xC000)); body.extend(ram)
    if only is None or 'dmc' in only:
        w(0x11, 0x40); w(0x12, 0x00); w(0x13, 0x3F)                 # level 64, $C000, 1009 bytes
        for rate in (0x0F, 0x0C):
            w(0x10, rate); w(0x15, 0x0F); w(0x15, 0x1F); wait(13230)
        w(0x10, 0x4E); w(0x15, 0x0F); w(0x15, 0x1F); wait(26460)     # looped
        w(0x15, 0x0F); wait(4410)
elif kind == 'fds':
    clock |= 0x80000000
    w(0x3F, 0x83)                                                  # $4023: sound on
    w(0x29, 0x80)                                                  # wave RAM writable
    for i in range(64): w(0x40 + i, int(31.5 + 31.5 * math.sin(2 * math.pi * i / 64) * 0.7 + 9 * math.sin(6 * math.pi * i / 64)) & 63, 'fds')
    w(0x29, 0x00)                                                  # master volume 2/2
    w(0x2A, 0xE8)
    for i, f in enumerate((0x2C0, 0x320, 0x3A8, 0x420)):
        w(0x20, 0x80 | 0x20, 'fds')                                # gain 32 at once
        w(0x22, f & 255, 'fds'); w(0x23, f >> 8, 'fds')
        w(0x20, 0x04, 'fds')                                       # then down, speed 4
        if i == 3:                                                 # the last one with a slow vibrato
            w(0x27, 0x80, 'fds')
            for k in range(32): w(0x28, (1, 1, 1, 1, 7, 7, 7, 7)[k % 8] if k < 16 else (7, 7, 7, 7, 1, 1, 1, 1)[k % 8], 'fds')
            w(0x24, 0x80 | 0x10, 'fds'); w(0x25, 0, 'fds'); w(0x26, 0x08, 'fds'); w(0x27, 0x00, 'fds')
        wait(17640)
        w(0x23, 0x80, 'fds'); w(0x27, 0x80, 'fds'); wait(2205)
    # a pulse beside it, to hear the balance
    w(0x00, 0xBC, 'p1'); w(0x02, 0xFD, 'p1'); w(0x03, 0x08, 'p1'); wait(22050)
body.append(0x66)
h = bytearray(0x100)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4)
struct.pack_into('<I', h, 8, 0x161)
struct.pack_into('<I', h, 0x18, total[0])
struct.pack_into('<I', h, 0x34, 0x100 - 0x34)
struct.pack_into('<I', h, 0x84, clock)
open(sys.argv[2], 'wb').write(h + body)
