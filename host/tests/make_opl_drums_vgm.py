#!/usr/bin/env python3
"""An OPL VGM in rhythm mode: 16 beats, on each one the bass drum, snare, tom, cymbal and hi-hat keyed together.
   make_opl_drums_vgm.py out.vgm [ym3812|ym3526|y8950|ymf262|ym2413]"""
import struct, sys

chip = sys.argv[2] if len(sys.argv) > 2 else 'ym3812'
cmd, at, clock = {'ym3812': (0x5A, 0x50, 3579545), 'ym3526': (0x5B, 0x54, 3579545),
                  'y8950': (0x5C, 0x58, 3579545), 'ymf262': (0x5E, 0x5C, 14318180), 'ym2413': (0x51, 0x10, 3579545)}[chip]
body = bytearray()
def w(r, v): body.extend((cmd, r, v))
def wait(n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k

if chip == 'ym2413':                        # built-in drum sounds: pitches and volumes only
    for ch, f, b in ((6, 0x20, 0x05), (7, 0x50, 0x05), (8, 0xC0, 0x01)):
        w(0x10 + ch, f); w(0x20 + ch, b)
    w(0x36, 0x00); w(0x37, 0x00); w(0x38, 0x00)
    rhythm, keys = 0x0E, (0x20, 0x3F)
else:
    w(0x01, 0x20)
    for ch, slots in ((6, (0x10, 0x13)), (7, (0x11, 0x14)), (8, (0x12, 0x15))):
        for s in slots:
            w(0x20 + s, 0x01); w(0x40 + s, 0x00); w(0x60 + s, 0xF6); w(0x80 + s, 0x67); w(0xE0 + s, 0)
        w(0xA0 + ch, 0x57); w(0xB0 + ch, 0x09 if ch != 7 else 0x0A)
    rhythm, keys = 0xBD, (0x20, 0x3F)
for beat in range(16):
    w(rhythm, keys[0]); wait(441); w(rhythm, keys[1]); wait(11025 - 441)
body.append(0x66)

h = bytearray(0x80)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4)
struct.pack_into('<I', h, 8, 0x151)
struct.pack_into('<I', h, 0x18, 16 * 11025)
struct.pack_into('<I', h, 0x34, 0x80 - 0x34)
struct.pack_into('<I', h, at, clock)
open(sys.argv[1], 'wb').write(h + body)
