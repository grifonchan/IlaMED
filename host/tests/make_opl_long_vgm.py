#!/usr/bin/env python3
"""a YM3812 voice held 12 seconds, sustained: a faithful conversion must keep it sounding (samples were cut at 4 s)"""
import struct, sys

body = bytearray()
def w(r, v): body.extend((0x5A, r, v))
def wait(seconds):
    n = int(seconds * 44100)
    while n:
        k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k

w(0x01, 0x20)
for op, tl in ((0, 0x18), (3, 0x00)):
    w(0x20 + op, 0x21); w(0x40 + op, tl); w(0x60 + op, 0xF0); w(0x80 + op, 0x06)
w(0xC0, 0x06); w(0xA0, 0x81); w(0xB0, 0x2D); wait(12); w(0xB0, 0x0D); wait(1)
body.append(0x66)
h = bytearray(0x80); h[:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4); struct.pack_into('<I', h, 8, 0x151)
struct.pack_into('<I', h, 0x34, 0x4C); struct.pack_into('<I', h, 0x50, 3579545); struct.pack_into('<I', h, 0x18, 13 * 44100)
open(sys.argv[1], 'wb').write(h + body)
