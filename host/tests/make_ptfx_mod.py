#!/usr/bin/env python3
"""Write a 4-channel M.K. module that exercises ProTracker effect quirks:
arpeggio (pitch must return to the note), EEx pattern delay (no retrigger),
EC0 cut, C00 + volume back (sample keeps running), 9xx offset memory (900),
E9x retrigger, 3xx arrival then 300, Bxx/Dxx. Used to compare IlaMED's
player with OpenMPT (which emulates PT2 for M.K. modules)."""
import math, struct, sys

PER = [856,808,762,720,678,640,604,570,538,508,480,453,
       428,404,381,360,339,320,302,285,269,254,240,226,
       214,202,190,180,170,160,151,143,135,127,120,113]

def cell(note=None, smp=0, fx=0, par=0):
    p = PER[note] if note is not None else 0
    return bytes([(smp & 0xF0) | (p >> 8), p & 255, ((smp & 15) << 4) | fx, par])

def main(out, cmds=''):
    # samples: 1 = looping saw (one cycle 32 bytes), 2 = long decaying square (offset tests)
    s1 = bytes((int(127 - i * 8) & 255) for i in range(32))
    s2 = bytearray()
    for i in range(16384):
        v = int(100 * (1 - i / 16384) * (1 if (i // 40) % 2 else -1))
        s2.append(v & 255)
    hdr = bytearray(b'pt fx test'.ljust(20, b'\0'))
    def sh(name, data, vol, ls, ll):
        return name.ljust(22, b'\0') + struct.pack('>HbBHH', len(data) // 2, 0, vol, ls // 2, max(ll // 2, 1))
    hdr += sh(b'saw loop', s1, 64, 0, 32)
    hdr += sh(b'square', bytes(s2), 48, 0, 0)
    for _ in range(29): hdr += bytes(22) + struct.pack('>HbBHH', 0, 0, 0, 0, 1)
    hdr += bytes([2, 127]) + bytes([0, 1] + [0] * 126) + b'M.K.'
    pats = []
    for p in range(2):
        rows = [[cell() for _ in range(4)] for _ in range(64)]
        pats.append(rows)
    r = pats[0]
    r[0][0] = cell(12, 1, 0x0, 0x37)          # C-2 arpeggio 037 for 4 rows
    r[1][0] = cell(None, 0, 0x0, 0x37)
    r[2][0] = cell(None, 0, 0x0, 0x37)
    r[4][0] = cell(None, 0, 0, 0)             # plain: must be back on C-2
    r[8][0] = cell(19, 1, 0xE, 0xE2)          # G-2 with pattern delay x2 (no retrigger)
    r[12][0] = cell(12, 1, 0xC, 0x00)         # C00: silent but running
    r[14][0] = cell(None, 0, 0xC, 0x40)       # volume back: sample continues
    r[16][0] = cell(12, 1, 0xE, 0xC0)         # EC0: cut immediately
    r[0][1] = cell(24, 2, 0x9, 0x10)          # C-3 square from offset 0x1000
    r[8][1] = cell(24, 2, 0x9, 0x00)          # 900: reuse 0x1000
    r[16][1] = cell(24, 2, 0xE, 0x93)         # E93 retrigger every 3 ticks
    r[0][2] = cell(12, 1, 0, 0)
    r[2][2] = cell(24, 0, 0x3, 0x08)          # porta up to C-3
    r[20][2] = cell(None, 0, 0x2, 0x04)       # slide down
    r[24][2] = cell(None, 0, 0x3, 0x00)       # 300 after arrival: nothing
    r[0][3] = cell(0, 1, 0xA, 0x00)           # low note
    r[32][3] = cell(None, 0, 0xD, 0x00)       # break to next pattern
    q = pats[1]
    q[0][0] = cell(7, 1, 0x4, 0x48)           # vibrato
    q[0][1] = cell(12, 1, 0x7, 0x48)          # tremolo
    q[8][1] = cell(12, 1, 0, 0)               # new note: tremolo phase resets
    q[16][0] = cell(None, 0, 0xB, 0x00)       # back to order 0? (ends the test: jump)
    if cmds.startswith('wave'):               # E3x, E4x, E7x, one voice at a time (wave0-3: what it plays; all the pattern is one channel)
        for rows in pats:
            for row in rows: row[:] = [cell() for _ in range(4)]
        r, q = pats
        k = int(cmds[4:])
        if k == 0:                            # glissando on, off, 5xx with it
            r[0][0] = cell(12, 1); r[4][0] = cell(None, 0, 0xE, 0x31); r[5][0] = cell(24, 0, 0x3, 0x05)
            for i in range(6, 20): r[i][0] = cell(None, 0, 0x3, 0)
            for i in range(20, 26): r[i][0] = cell(5 if i == 20 else None, 0, 0x3, 0x06)
            for i in range(26, 34): r[i][0] = cell(None, 0, 0x5, 0x01)
            r[34][0] = cell(None, 0, 0xE, 0x30); r[35][0] = cell(30, 1, 0x3, 0x07)
            for i in range(36, 60): r[i][0] = cell(None, 0, 0x3, 0)
        elif k in (1, 2):                     # the waveforms of vibrato, of tremolo; +4 = a note does not restart them
            fx = 4 if k == 1 else 7
            for n, w in enumerate((0, 1, 2, 3, 5, 6, 4, 0)):
                b = n * 8
                r[b][0] = cell(None, 0, 0xE, (0x40 if k == 1 else 0x70) | w)
                if k == 1: r[b + 1][0] = cell(12 + n, 1, 4, 0x3A)
                else: r[b + 1][0] = cell(12 + n, 1, 0xC, 0x20)       # half way: up and down are both heard
                for i in (2, 3, 5, 6): r[b + i][0] = cell(None, 0, fx, 0x36 if k == 2 and i == 2 else 0)
                r[b + 4][0] = cell(14 + n, 0, fx, 0)
        else:                                 # 6xx with a square, then the next pattern keeps the waveform
            r[0][0] = cell(12, 1, 0xE, 0x42); r[1][0] = cell(None, 0, 0x4, 0x2C)
            for i in range(2, 20): r[i][0] = cell(None, 0, 0x6, 0x01 if i < 12 else 0x10)
            r[20][0] = cell(None, 0, 0xD, 0)
            q[0][0] = cell(16, 1, 0x4, 0x18)
            for i in range(1, 16): q[i][0] = cell(None, 0, 0x4, 0)
            q[16][0] = cell(None, 0, 0xB, 0)
    elif cmds:                                # E5x, E6x, EDx, EEx: what the game player (ILBK) must do like ProTracker
        for rows in pats:
            for row in rows: row[:] = [cell() for _ in range(4)]
        r, q = pats
        for i in range(0, 64, 4): r[i][0] = cell(12 + i // 4 % 12, 1, 0xC, 8)      # low: two channels on nearly the same pitch beat
        for i in range(0, 64, 8):
            r[i][1] = cell(12 + i // 8, 2, 0xE, 0xD3)      # the note on tick 3
            r[i + 4][1] = cell(19, 2, 0xE, 0x57 if i & 8 else 0x58)
            r[i + 2][2] = cell(24, 1, 0xE, 0xD9)           # a delay over the speed: no note
        r[8][3] = cell(None, 0, 0xE, 0x60); r[15][3] = cell(None, 0, 0xE, 0x62)     # rows 8-15 three times
        r[20][3] = cell(None, 0, 0xE, 0xE3)                                         # row 20 four times as long
        r[40][3] = cell(None, 0, 0xD, 0x10)                                         # row 10 of the next: after its loop's start
        q[8][3] = cell(None, 0, 0xE, 0x60); q[19][3] = cell(None, 0, 0xE, 0x61)
        for i in range(0, 64, 2): q[i][0] = cell(12 + i // 2 % 20, 1, 0xC, 8); q[i][1] = cell(30 - i // 4, 2, 0xE, 0xD2)
        q[40][3] = cell(None, 0, 0xB, 0x00)
    body = b''.join(b''.join(c for c in row) for p in pats for row in p)
    with open(out, 'wb') as f:
        f.write(hdr + body + s1 + bytes(s2))

main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else '')
