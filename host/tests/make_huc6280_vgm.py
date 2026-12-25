#!/usr/bin/env python3
"""make_huc6280_vgm.py out.vgm: a HuC6280 (PC Engine) VGM made here, no game data.
voice 1: a saw wave, four notes, then a square wave written to it, two notes (two wave patches), on the left only
voice 2: a drum written by the CPU through the DDA, three times the same (one sample), with silence between
voice 3: a sound sent by a DAC stream (VGM 0x90-0x95) to its DDA, twice
voice 5: three hits of noise
a conversion has: ch1 6 notes, DDA 2 3 notes, DDA 3 2 notes, noise 5 3 notes, and 3 PCM samples (the drum once, the stream, the noise)"""
import math, struct, sys

body = bytearray()
def w(r, v): body.extend((0xB9, r, v))
def wait(n):
    while n > 0:
        k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k
def sel(c): w(0, c)

# the DAC stream's data: a decaying 5-bit tone, 800 values
pcm = bytes([int(16.5 + 15 * math.exp(-i / 300) * math.sin(i * 0.31)) & 31 for i in range(800)] + [16])   # ends at the middle: no DC
body.extend((0x67, 0x66, 0x00)); body.extend(struct.pack('<I', len(pcm))); body.extend(pcm)

w(1, 0xFF)                                           # main balance: both sides full
for c in range(6):
    sel(c); w(4, 0x00); w(5, 0xFF)
sel(0); w(5, 0xF0)                                   # voice 1 on the left
for i in range(32): w(6, i)                          # a saw
sel(1); w(4, 0x40); w(6, 16); w(4, 0xDF)             # voice 2: DDA at its middle value (no DC), on, full volume
sel(2); w(4, 0x40); w(6, 16); w(4, 0xDF)             # voice 3: DDA for the stream
body.extend((0x90, 0, 0x1B, 2, 6))                   # stream 0: HuC6280, channel 3, register 6
body.extend((0x91, 0, 0x00, 1, 0))                   # its data: block type 0, one byte a step
body.extend((0x92, 0)); body.extend(struct.pack('<I', 7000))

drum = [int(16.5 + 15 * math.exp(-i / 120) * math.sin(i * 0.9 + i * i * 0.0004)) & 31 for i in range(600)] + [16]
notes = [0x1AC, 0x17D, 0x153, 0x11D, 0x1AC, 0x0FE]  # periods: about 261, 293, 329, 392, 261, 440 Hz
t = 0
for k, per in enumerate(notes):
    if k == 4:                                       # a new wave: the voice off, 32 steps of a square
        sel(0); w(4, 0x00); w(4, 0x40); w(4, 0x00)
        for i in range(32): w(6, 31 if i < 16 else 0)
    sel(0); w(2, per & 255); w(3, per >> 8); w(4, 0x9C)
    if k in (0, 2, 4):                               # the CPU's drum on voice 2, about 7 kHz
        sel(1)
        for v in drum:
            w(6, v); wait(6)
        t += len(drum) * 6
    if k in (1, 3):                                  # the stream on voice 3
        body.extend((0x93, 0)); body.extend(struct.pack('<I', 0)); body.append(1); body.extend(struct.pack('<I', len(pcm)))
    if k in (1, 3, 5):                               # noise on voice 5
        sel(4); w(7, 0x9C); w(4, 0x9A)
    wait(11025)
    sel(4); w(4, 0x00); w(7, 0x00)
    sel(0); w(4, 0x80)                               # volume 0: the note ends
    wait(4410)
body.append(0x66)

total = 0
p = 0
while p < len(body):                                 # the length in samples, for the header
    op = body[p]
    if op == 0x61: total += body[p + 1] | body[p + 2] << 8; p += 3
    elif op == 0xB9: p += 3
    elif op == 0x67: p += 7 + struct.unpack_from('<I', body, p + 3)[0]
    elif op in (0x90, 0x91): p += 5
    elif op == 0x92: p += 6
    elif op == 0x93: p += 11
    else: p += 1
h = bytearray(0x100); h[:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4); struct.pack_into('<I', h, 8, 0x171)
struct.pack_into('<I', h, 0x18, total); struct.pack_into('<I', h, 0x34, len(h) - 0x34)
struct.pack_into('<I', h, 0xA4, 3579545)
open(sys.argv[1], 'wb').write(h + body)
