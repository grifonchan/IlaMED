#!/usr/bin/env python3
"""make_gb_vgm.py out.vgm [cgb]: a Game Boy (DMG APU) VGM that uses what the chip does by itself, between the
writes. Seven parts, 0.8 s apart; in the conversion the notes per channel are 3, 2, 2, 2:
  0.0 s  pulse 1, 50 %, envelope falling from 15 (pace 2), no other write: the level must fall
  0.8 s  pulse 2, 25 %, ended by its length counter after 0.125 s (length 32)
  1.6 s  pulse 1, 12.5 %, a sweep up (pace 2, shift 4) until it overflows and stops the channel
  2.4 s  pulse 2, 75 %, retriggered every 1/60 s at the same pitch with the volume going down: one note
  3.2 s  wave channel, a saw; 4.0 s the DAC off, a square written into the wave RAM, triggered again: two notes
  4.8 s  noise, 15 bits; 5.6 s noise, 7 bits (each falling from 15)
  6.4 s  pulse 1 on the left only (NR51), held 0.6 s
cgb: clock bit 31 (a Game Boy Color)"""
import struct, sys

body = bytearray()
def wait(n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k
def w(reg, v): body.extend((0xB3, reg - 0xFF10, v))
S = 44100
step = int(0.8 * S)

w(0xFF26, 0x80); w(0xFF24, 0x77); w(0xFF25, 0xFF)            # on, full volume both sides, everything everywhere
def freq(hz, div): return 2048 - int(round(4194304 / (div * hz)))
# 0.0 s: pulse 1, envelope falling
f = freq(440, 128); w(0xFF10, 0x00); w(0xFF11, 0x80); w(0xFF12, 0xF2); w(0xFF13, f & 255); w(0xFF14, 0x80 | (f >> 8)); wait(step)
w(0xFF12, 0x00)                                                # DAC off: silent
# 0.8 s: pulse 2, length counter
f = freq(523.25, 128); w(0xFF16, 0x40 | 32); w(0xFF17, 0xF0); w(0xFF18, f & 255); w(0xFF19, 0xC0 | (f >> 8)); wait(step)
# 1.6 s: pulse 1, sweep up until the overflow
f = freq(220, 128); w(0xFF10, 0x24); w(0xFF11, 0x00); w(0xFF12, 0xF0); w(0xFF13, f & 255); w(0xFF14, 0x80 | (f >> 8)); wait(step)
w(0xFF10, 0x00); w(0xFF12, 0x00)
# 2.4 s: pulse 2, retriggered at the same pitch, the volume going down (the envelope made by retriggers)
f = freq(392, 128)
for k in range(24):
    w(0xFF16, 0xC0); w(0xFF17, max(1, 15 - k // 2) << 4); w(0xFF18, f & 255); w(0xFF19, 0x80 | (f >> 8)); wait(735)
w(0xFF17, 0x00); wait(step - 24 * 735)
# 3.2 s: wave channel, a saw, then a square written with the DAC off
w(0xFF1A, 0x00)
for i in range(16): w(0xFF30 + i, (i << 4) | i)                 # 0 0 1 1 ... 15 15: a saw
f = freq(220, 64); w(0xFF1A, 0x80); w(0xFF1C, 0x20); w(0xFF1D, f & 255); w(0xFF1E, 0x80 | (f >> 8)); wait(step)
w(0xFF1A, 0x00)
for i in range(16): w(0xFF30 + i, 0xFF if i < 8 else 0x00)
f = freq(330, 64); w(0xFF1A, 0x80); w(0xFF1D, f & 255); w(0xFF1E, 0x80 | (f >> 8)); wait(step)
w(0xFF1A, 0x00)
# 4.8 s, 5.6 s: noise, 15 and 7 bits
w(0xFF21, 0xF3); w(0xFF22, 0x32); w(0xFF23, 0x80); wait(step)
w(0xFF21, 0xF3); w(0xFF22, 0x5A); w(0xFF23, 0x80); wait(step)
w(0xFF21, 0x00)
# 6.4 s: pulse 1 on the left only
w(0xFF25, 0xF0 | 0x0E)
f = freq(330, 128); w(0xFF11, 0x80); w(0xFF12, 0xF0); w(0xFF13, f & 255); w(0xFF14, 0x80 | (f >> 8)); wait(int(0.6 * S))
w(0xFF12, 0x00); wait(int(0.4 * S))
body.append(0x66)

h = bytearray(0x100)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4)
struct.pack_into('<I', h, 8, 0x161)
struct.pack_into('<I', h, 0x18, int(7.4 * S))
struct.pack_into('<I', h, 0x34, 0x100 - 0x34)
struct.pack_into('<I', h, 0x80, 4194304 | (0x80000000 if len(sys.argv) > 2 and sys.argv[2] == 'cgb' else 0))
open(sys.argv[1], 'wb').write(h + body)
