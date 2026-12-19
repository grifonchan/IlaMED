#!/usr/bin/env python3
"""A YM3812 VGM in rhythm mode: 16 beats, on each one the bass drum, snare, tom, cymbal and hi-hat keyed together.
   make_opl_drums_vgm.py out.vgm"""
import struct, sys

body = bytearray()
def w(r, v): body.extend((0x5A, r, v))
def wait(n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k

w(0x01, 0x20)
for ch, slots in ((6, (0x10, 0x13)), (7, (0x11, 0x14)), (8, (0x12, 0x15))):
    for s in slots:
        w(0x20 + s, 0x01); w(0x40 + s, 0x00); w(0x60 + s, 0xF6); w(0x80 + s, 0x67); w(0xE0 + s, 0)
    w(0xA0 + ch, 0x57); w(0xB0 + ch, 0x09 if ch != 7 else 0x0A)
for beat in range(16):
    w(0xBD, 0x20); wait(441); w(0xBD, 0x3F); wait(11025 - 441)
body.append(0x66)

h = bytearray(0x80)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4)
struct.pack_into('<I', h, 8, 0x151)
struct.pack_into('<I', h, 0x18, 16 * 11025)
struct.pack_into('<I', h, 0x34, 0x80 - 0x34)
struct.pack_into('<I', h, 0x50, 3579545)
open(sys.argv[1], 'wb').write(h + body)
