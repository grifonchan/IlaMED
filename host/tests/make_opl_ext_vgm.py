#!/usr/bin/env python3
"""VGMs for what only the OPL3, the Y8950 and the YM2413 have.
   make_opl_ext_vgm.py opl3 out.vgm    four-operator voices, waveforms 4-7, both banks, panning, the shared depths
   make_opl_ext_vgm.py opl3x2 out.vgm  the same on two YMF262
   make_opl_ext_vgm.py adpcm out.vgm   eight notes of a Y8950 ADPCM sample
   make_opl_ext_vgm.py opll out.vgm    a user instrument and eight built-in ones of a YM2413, one a channel
   make_opl_ext_vgm.py opl4 out.vgm    eight notes of a YMF278B wave held in its RAM (as the MSX MoonSound files)
   make_opl_ext_vgm.py opl4fm out.vgm  four notes on the FM part of a YMF278B (as the Fuuki FG-3 games), its FM mix at -9 dB"""
import struct, sys

body = bytearray()
def wait(n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k

if sys.argv[1] in ('opl3', 'opl3x2'):
    two = sys.argv[1] == 'opl3x2'
    def w(bank, r, v):
        body.extend((0x5E + bank, r, v))
        if two:                                                 # the second chip: the same, a tone higher
            body.extend((0xAE + bank, r, v + 40 if 0xA0 <= r <= 0xA8 and v < 216 else v))
    at, clock = 0x5C, 14318180 | (0x40000000 if two else 0)
    w(1, 0x05, 1); w(0, 0xBD, 0xC0); w(1, 0x04, 0x01)           # OPL3 mode, deep tremolo and vibrato, pair 1+4
    for bank, slots, wave in ((0, (0x00, 0x03, 0x08, 0x0B), (0, 1, 4, 5)), (1, (0x01, 0x04), (6, 7))):
        for s, ws in zip(slots, wave):
            w(bank, 0x20 + s, 0x61); w(bank, 0x40 + s, 0x10 if s in (0, 8, 1) else 0); w(bank, 0x60 + s, 0xF4); w(bank, 0x80 + s, 0x24); w(bank, 0xE0 + s, ws)
    w(0, 0xC0, 0x14); w(0, 0xC3, 0x11); w(1, 0xC1, 0x24)         # left, left, right
    for i in range(8):
        for bank, ch, f in ((0, 0, 0x57 + i * 20), (1, 1, 0xB0 - i * 9)):
            w(bank, 0xA0 + ch, f & 255); w(bank, 0xB0 + ch, 0x20 | 0x11)
        wait(8000)
        w(0, 0xB0, 0x11); w(1, 0xB1, 0x11); wait(3025)
elif sys.argv[1] == 'opll':
    def w(r, v): body.extend((0x51, r, v))
    at, clock = 0x10, 3579545
    for r, v in enumerate((0x21, 0x01, 0x18, 0x0F, 0xF4, 0xF2, 0x34, 0x25)): w(r, v)      # the user instrument
    for i in range(9):                                                                  # one a channel: no re-struck note
        ch = i
        f, b = 0xAC + i * 5, 4
        w(0x30 + ch, (i << 4) | (i % 3)); w(0x10 + ch, f & 255)
        w(0x20 + ch, 0x10 | ((i & 1) << 5) | (b << 1) | (f >> 8))
        wait(9000)
        w(0x20 + ch, ((i & 1) << 5) | (b << 1) | (f >> 8))                                  # key off, with and without sustain
        wait(2025)
elif sys.argv[1] == 'opl4fm':
    def w(port, r, v): body.extend((0xD0, port, r, v))
    at, clock = 0x60, 33868800
    w(1, 0x05, 0x03); w(2, 0xF8, 0x1B); w(2, 0xF9, 0x00)        # NEW, NEW2; FM mix 3 (-9 dB) as Fuuki's driver writes it
    for r, v in ((0x20, 0x01), (0x23, 0x01), (0x40, 0x18), (0x43, 0x00), (0x60, 0xF4), (0x63, 0xF4),
                 (0x80, 0x57), (0x83, 0x57), (0xC0, 0x30 | 0x06)):
        w(0, r, v)
    for i, fn in enumerate((0x157, 0x181, 0x1B0, 0x202)):
        w(0, 0xA0, fn & 0xFF); w(0, 0xB0, 0x20 | (4 << 2) | (fn >> 8))
        wait(11025)
        w(0, 0xB0, (4 << 2) | (fn >> 8)); wait(3000)
elif sys.argv[1] in ('opl4', 'opl4rel'):
    rel = sys.argv[1] == 'opl4rel'
    def w(port, r, v): body.extend((0xD0, port, r, v))
    at, clock = 0x60, 33868800
    ram = bytearray(0x200)
    # wave 384: header in bank 4 (the RAM's start, 2 MB), 8 bits at 0x200100, 64 samples, all looped; AR 15, RR 15
    # (opl4rel: RR 5, a release the gaps between the notes are filled with, as in Asura Blade)
    ram[0:12] = bytes((0x20, 0x01, 0x00, 0x00, 0x00, 0xFF, 0xC0, 0x00, 0xF0, 0x00, 0x05 if rel else 0x0F, 0x00))
    for i in range(64): ram[0x100 + i] = (0x60 if (i // 8) % 2 else 0xA0)
    body.extend((0x67, 0x66, 0x87)); body.extend(struct.pack('<III', len(ram) + 8, 0x10000, 0)); body.extend(ram)
    w(1, 0x05, 0x03); w(2, 0x02, 0x10)                          # NEW2: the wavetable; headers of 384 on in bank 4
    for i in range(8):
        fn = 0x100 + i * 90
        w(2, 0x38, 0x10 | (fn >> 7)); w(2, 0x20, ((fn & 0x7F) << 1) | 1); w(2, 0x08, 0x80)
        w(2, 0x50, ((0 if rel else i * 4) << 1) | 1); w(2, 0x68, 0x80)
        wait(5292 if rel else 8000)
        w(2, 0x68, 0x00); wait(5292 if rel else 3025)
else:
    def w(r, v): body.extend((0x5C, r, v))
    at, clock = 0x58, 3579545
    size = 8192
    data = bytes((0x17, 0x39, 0x5B, 0x6F, 0xE9, 0xC7, 0xA5, 0x81)[(i >> 2) & 7] for i in range(size))
    body.extend((0x67, 0x66, 0x88)); body.extend(struct.pack('<III', len(data) + 8, size, 0)); body.extend(data)
    w(0x08, 0x01)                                                # ROM: addresses in 32 bytes
    for i in range(8):
        w(0x07, 0x01); w(0x07, 0x00)
        w(0x09, 0); w(0x0A, 0); w(0x0B, (size // 32 - 1) & 255); w(0x0C, (size // 32 - 1) >> 8)
        dn = 0x4000 + i * 0x400
        w(0x10, dn & 255); w(0x11, dn >> 8); w(0x12, 0xC0); w(0x07, 0xA0)
        wait(11025)
body.append(0x66)
h = bytearray(0x80)
h[0:4] = b'Vgm '
struct.pack_into('<I', h, 4, len(h) + len(body) - 4)
struct.pack_into('<I', h, 8, 0x151)
struct.pack_into('<I', h, 0x34, 0x80 - 0x34)
struct.pack_into('<I', h, at, clock)
open(sys.argv[2], 'wb').write(h + body)
