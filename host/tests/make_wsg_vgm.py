#!/usr/bin/env python3
"""A VGM with IlaMED's Namco WSG command (0xD8), no game data: a made-up waveform.
   make_wsg_vgm.py out.vgm [15xx]
Voice 1 plays eight notes (A4 up the major scale), 0.25 s each with 0.05 s of rest, its volume stepping down
inside the note (as the Namco drivers do); voice 2 holds A2 on another wave for the first second; then the sound
is switched off for 0.5 s with voice 1 still at full volume (it must be silent). 15xx: the 8-voice board at 24 kHz."""
import struct, sys

big = len(sys.argv) > 2 and sys.argv[2] == '15xx'
clock = 24000 if big else 96000
body = bytearray()
def w(port, reg, val): body.extend((0xD8, port, reg, val))
def wait(n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k
def freq(v, hz):
    f = int(round(hz * 1048576 / clock))
    w(0, v * 8 + 2, f & 255); w(0, v * 8 + 3, (f >> 8) & 255); w(0, v * 8 + 4, (f >> 16) & 15)

for i in range(32):                                       # wave 0: a lopsided triangle, wave 1: a square
    w(1, i, min(15, i) if i < 20 else (31 - i) * 15 // 11)
    w(1, 32 + i, 13 if i < 16 else 2)
w(2, 0, 1)
w(0, 0, 0); w(0, 8, 1)
freq(1, 110.0); w(0, 9, 10)
for k, semi in enumerate((0, 2, 4, 5, 7, 9, 11, 12)):
    freq(0, 440.0 * 2 ** (semi / 12))
    for vol in (15, 13, 11, 9, 8):
        w(0, 1, vol); wait(2205)
    if k == 3: w(0, 9, 0)
    w(0, 1, 0); wait(2205)
w(0, 1, 15); freq(0, 440.0)
w(2, 0, 0); wait(22050)                                   # sound off: silent
w(0, 1, 0); w(2, 0, 1); wait(4410)
body.append(0x66)
h = bytearray(0x110)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 8, 0x172)
struct.pack_into('<I', h, 0x34, 0x110 - 0x34)
struct.pack_into('<I', h, 0x18, 8 * 6 * 2205 + 22050 + 4410)
h[0x100:0x104] = b'IWSG'
struct.pack_into('<I', h, 0x104, clock | (0x80000000 if big else 0))
d = h + body
struct.pack_into('<I', d, 4, len(d) - 4)
open(sys.argv[1], 'wb').write(d)
