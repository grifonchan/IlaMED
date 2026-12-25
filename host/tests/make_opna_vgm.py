#!/usr/bin/env python3
"""VGMs for the YM2608 (OPNA) ADPCM voice, no game data.
   make_opna_vgm.py adpcm out.vgm     eight notes of an ADPCM sample loaded by a data block (0x81), as the VGMRips files
   make_opna_vgm.py adpcmram out.vgm  the same sample written into the chip's RAM through its registers (port 1, 0x08),
                                      then the eight notes
   The FM and SSG voices stay silent: what sounds is the ADPCM voice."""
import struct, sys

mode, out = sys.argv[1], sys.argv[2]
body = bytearray()
def wait(n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k
def w(port, r, v): body.extend((0x56 + port, r, v))

size = 2048                                             # 64 blocks of 32 bytes (8-bit DRAM: addresses in 32 bytes)
data = bytes((0x17, 0x39, 0x5B, 0x6F, 0xE9, 0xC7, 0xA5, 0x81)[(i >> 2) & 7] for i in range(size))
end = size // 32 - 1

w(0, 0x29, 0x80)                                        # six FM channels (the YM2608's own mode)
if mode == 'adpcm':
    body.extend((0x67, 0x66, 0x81)); body.extend(struct.pack('<III', len(data) + 8, 0x40000, 0)); body.extend(data)
else:
    w(1, 0x00, 0x01); w(1, 0x00, 0x60)                  # reset, then memory write (record + external)
    w(1, 0x01, 0x02)                                    # 8-bit DRAM
    w(1, 0x02, 0); w(1, 0x03, 0); w(1, 0x04, end & 255); w(1, 0x05, end >> 8)
    w(1, 0x0C, 0xFF); w(1, 0x0D, 0xFF)
    for b in data: w(1, 0x08, b)
    w(1, 0x00, 0x00)
w(1, 0x01, 0xC2)                                        # both sides, 8-bit DRAM
w(1, 0x02, 0); w(1, 0x03, 0); w(1, 0x04, end & 255); w(1, 0x05, end >> 8)
w(1, 0x0B, 0xC0)                                        # level
for i in range(8):
    dn = 0x2000 + i * 0x0A00
    w(1, 0x09, dn & 255); w(1, 0x0A, dn >> 8)
    w(1, 0x00, 0xA0)                                    # play from memory
    wait(8000)
    w(1, 0x00, 0x01); w(1, 0x00, 0x00)                  # stop
    wait(3025)
body.append(0x66)

hdr = bytearray(0x80)
hdr[0:4] = b'Vgm '
struct.pack_into('<I', hdr, 0x04, len(hdr) + len(body) - 4)
struct.pack_into('<I', hdr, 0x08, 0x151)
struct.pack_into('<I', hdr, 0x18, 8 * (8000 + 3025))     # total samples
struct.pack_into('<I', hdr, 0x34, len(hdr) - 0x34)
struct.pack_into('<I', hdr, 0x48, 7987200)
open(out, 'wb').write(hdr + body)
