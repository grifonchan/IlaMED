#!/usr/bin/env python3
"""a YM2413 note, then a rest as some drivers write it: the key still down, F-number 0. Silent on the chip"""
import struct, sys

body = bytearray()
def w(r, v): body.extend((0x51, r, v))
def wait(): body.extend((0x61, 0x44, 0xAC))

w(0x30, 0x30); w(0x10, 0xAC); w(0x20, 0x18); wait()
w(0x20, 0x00); w(0x10, 0x00); w(0x20, 0x10); wait()
body.append(0x66)
h = bytearray(0x80); h[:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4); struct.pack_into('<I', h, 8, 0x151)
struct.pack_into('<I', h, 0x34, 0x4C); struct.pack_into('<I', h, 0x10, 3579545); struct.pack_into('<I', h, 0x18, 88200)
open(sys.argv[1], 'wb').write(h + body)
