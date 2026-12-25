#!/usr/bin/env python3
"""VGMs whose PCM comes from DAC streams (commands 0x90-0x95), and their checks.
   make_dac_stream_vgm.py oki out.vgm      an OKIM6258 (X68000) fed by a stream: a 1 kHz ADPCM tone at clock / 512, stop,
                                           the same bytes at clock / 768 (divider register 0x0C) on the left side only
   make_dac_stream_vgm.py ym8n out.vgm     an 8-bit tone on the YM2612 DAC, written with 0x8n from the data bank
   make_dac_stream_vgm.py ymstream out.vgm the same bytes, sent by a stream to register 0x2A
   make_dac_stream_vgm.py check oki song.wav   the tone of each half (1000 Hz, then 666.7 Hz), its right side silent
No data from any game: the tones are made here. The ADPCM encoder follows the OKI / Dialogic scheme of the data sheet
(steps 16 * 1.1^n, 49 of them; the step index moves -1 for small codes, +2, +4, +6, +8 for big ones)."""
import math, struct, sys, wave

STEPS = [int(16 * 1.1 ** n) for n in range(49)]
ADJ = [-1, -1, -1, -1, 2, 4, 6, 8]


def adpcm(samples):
    """12-bit samples -> bytes, low nibble first; the encoder tracks the decoder exactly"""
    pred, idx, nib = 0, 0, []
    for x in samples:
        ss = STEPS[idx]
        d = x - pred
        code = 8 if d < 0 else 0
        d = abs(d)
        if d >= ss: code |= 4; d -= ss
        if d >= ss // 2: code |= 2; d -= ss // 2
        if d >= ss // 4: code |= 1
        diff = ss >> 3
        if code & 1: diff += ss >> 2
        if code & 2: diff += ss >> 1
        if code & 4: diff += ss
        pred = max(-2048, min(2047, pred - diff if code & 8 else pred + diff))
        idx = max(0, min(48, idx + ADJ[code & 7]))
        nib.append(code)
    if len(nib) & 1: nib.append(0)
    return bytes(nib[i] | (nib[i + 1] << 4) for i in range(0, len(nib), 2))


def vgm(body, clocks, total, version=0x161, extra=()):
    h = bytearray(0x100)
    h[0:4] = b'Vgm '
    struct.pack_into('<I', h, 8, version)
    for off, val in clocks: struct.pack_into('<I', h, off, val)
    for off, val in extra: h[off] = val
    struct.pack_into('<I', h, 0x18, total)
    struct.pack_into('<I', h, 0x34, 0x100 - 0x34)
    d = h + body + b'\x66'
    struct.pack_into('<I', d, 4, len(d) - 4)
    return bytes(d)


def wait(body, n):
    while n: k = min(n, 65535); body.extend((0x61, k & 255, k >> 8)); n -= k


def make(kind, out):
    body = bytearray()
    if kind == 'oki':
        rate = 8000000 // 512                                   # 15625 nibbles a second
        tone = adpcm([int(1000 * math.sin(2 * math.pi * 1000 * i / rate)) for i in range(rate // 2)])
        body.extend((0x67, 0x66, 0x04)); body.extend(struct.pack('<I', len(tone))); body.extend(tone)
        body.extend((0x90, 0, 0x17, 0, 0x01))                   # stream 0 -> OKIM6258, register 1 (data)
        body.extend((0x91, 0, 0x04, 1, 0))                      # bank 4, step 1
        body.extend((0x92, 0)); body.extend(struct.pack('<I', rate // 2))
        body.extend((0xB7, 0x02, 0x00, 0xB7, 0x00, 0x02))       # both sides, play
        body.extend((0x95, 0, 0, 0, 0))                         # block 0
        wait(body, 30000)
        body.extend((0xB7, 0x00, 0x01))                         # stop
        wait(body, 4410)
        body.extend((0xB7, 0x0C, 0x01, 0xB7, 0x02, 0x01))       # clock / 768; the right side off
        body.extend((0x92, 0)); body.extend(struct.pack('<I', 8000000 // 768 // 2))
        body.extend((0xB7, 0x00, 0x02, 0x95, 0, 0, 0, 0))
        wait(body, 40000)
        body.extend((0xB7, 0x00, 0x01))
        wait(body, 4410)
        d = vgm(body, ((0x30, 4000000), (0x90, 8000000)), 30000 + 4410 + 40000 + 4410, extra=((0x94, 0x02),))
    else:
        rate = 11025
        pcm = bytes(128 + int(100 * math.sin(2 * math.pi * 441 * i / rate)) for i in range(rate))
        body.extend((0x52, 0x2B, 0x80, 0x53, 0xB6, 0xC0))       # DAC on, channel 6 on both sides
        body.extend((0x67, 0x66, 0x00)); body.extend(struct.pack('<I', len(pcm))); body.extend(pcm)
        wait(body, 441)
        if kind == 'ym8n':
            body.extend((0xE0, 0, 0, 0, 0))
            for i in range(len(pcm)): body.append(0x84)         # one byte, 4 samples
        else:
            body.extend((0x90, 0, 0x02, 0, 0x2A, 0x91, 0, 0x00, 1, 0, 0x92, 0)); body.extend(struct.pack('<I', rate))
            body.extend((0x93, 0, 0, 0, 0, 0, 0x01)); body.extend(struct.pack('<I', len(pcm)))   # from 0, len bytes
            wait(body, len(pcm) * 4)
        wait(body, 4410)
        d = vgm(body, ((0x2C, 7670454),), 441 + len(pcm) * 4 + 4410, version=0x160)
    open(out, 'wb').write(d)


def check_oki(path):
    w = wave.open(path)
    r, n = w.getframerate(), w.getnframes()
    a = struct.unpack('<%dh' % (n * 2), w.readframes(n))
    L, R = a[0::2], a[1::2]
    def pitch(x):                                               # zero crossings going up
        c = sum(1 for i in range(1, len(x)) if x[i - 1] < 0 <= x[i])
        return c * r / len(x)
    def rms(x): return math.sqrt(sum(v * v for v in x) / max(len(x), 1))
    s1 = slice(int(0.05 * r), int(0.45 * r))                   # the tone lasts 0.5 s at clock / 512, 0.75 s at / 768
    s2 = slice(int((34410 + 4000) * r / 44100), int((34410 + 30000) * r / 44100))
    f1, f2 = pitch(L[s1]), pitch(L[s2])
    l1, l2, r2 = rms(L[s1]), rms(L[s2]), rms(R[s2])
    print('first %.1f Hz (level %.0f), second %.1f Hz (left %.0f, right %.0f)' % (f1, l1, f2, l2, r2))
    ok = abs(f1 - 1000) < 15 and abs(f2 - 2000 / 3) < 10 and l1 > 500 and l2 > 500 and r2 < l2 / 20
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    if sys.argv[1] == 'check': check_oki(sys.argv[3])
    else: make(sys.argv[1], sys.argv[2])
