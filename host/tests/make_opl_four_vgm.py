#!/usr/bin/env python3
"""one OPL3 four-operator note in a chain (only operator 4 is heard), keyed on right after the voice is made
four-operator: ymfm left operators 3 and 4 silent then, on the chip and in the conversion"""
import struct, sys

body = bytearray()
def w(bank, r, v): body.extend((0x5E + bank, r, v))

w(1, 0x05, 1); w(1, 0x04, 1)
for s, mul, tl in ((0, 1, 0x1A), (3, 2, 0x14), (8, 3, 0x18), (11, 1, 0x00)):
    w(0, 0x20 + s, 0x20 | mul); w(0, 0x40 + s, tl); w(0, 0x60 + s, 0xF2); w(0, 0x80 + s, 0x26)
w(0, 0xC0, 0x36); w(0, 0xC3, 0x30); w(0, 0xA0, 0x81); w(0, 0xB0, 0x2D)
body.extend((0x61, 0x44, 0xAC, 0x61, 0x44, 0xAC)); w(0, 0xB0, 0x0D); body.extend((0x61, 0x22, 0x56, 0x66))
h = bytearray(0x80); h[:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4); struct.pack_into('<I', h, 8, 0x151)
struct.pack_into('<I', h, 0x34, 0x4C); struct.pack_into('<I', h, 0x5C, 14318180); struct.pack_into('<I', h, 0x18, int(2.5 * 44100))
open(sys.argv[1], 'wb').write(h + body)
