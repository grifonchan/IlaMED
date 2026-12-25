#!/usr/bin/env python3
"""IlaMED: a Namco WSG log of tools/wsg/wsglog.lua -> a VGM with IlaMED's own WSG command 0xD8.

usage: wsglog2vgm.py wsg.log out.vgm [--from SEC] [--to SEC] [--n54 a.wav b.wav c.wav]

0xD8 pp rr dd (IlaMED's, not in the VGM specification; the chip has no VGM command):
  pp bit 7 = second chip, bits 0-6 = port
  port 0: voice registers, rr = voice * 8 + k: k 0 waveform 0-7, 1 volume 0-15, 2/3/4 frequency bits 0-7 / 8-15 /
          16-19 (20 bits), 5 = the 15XX's phase write (the counter's top 5 bits, Grobda's speech)
  port 1: wave RAM, rr = waveform * 32 + step, dd = 0-15 (the sound PROM)
  port 2: rr 0 = sound enable (dd 0/1)
0xD9 pp rr dd: the 52XX (Bosconian, Pole Position: a Fujitsu MB8843 that plays 4-bit samples from its own ROMs)
  port 0, rr 0: the command the chip receives, dd 0-15 (n plays sample n; 0 does nothing)
  its ROM: data block type 0xBE (as the VGM ROM blocks: total size, start, bytes), as the 52XX reads it
0xDA pp rr dd: the 54XX (noise: explosions, shots), its sounds cut from MAME's WAV (it is an MCU driving analog
  filters: nothing to read from a ROM)
  port 0, rr = sound type 0-2 (the chip's A, B, C: commands 1x, 2x, 5x): dd = n + 1 plays sound n of the bank from
  its start (a new one replaces the one playing), 0 stops it
  the bank: data block type 0xBF: u16 count, u16 rate (Hz), count x (u32 first sample, u32 length), then the
  signed 16-bit samples (little endian), MAME's own level
Header (0x110 bytes, past the 1.72 header whose 0xE8-0xFC are other chips' clocks): "IWSG" at 0x100, the chip clock at 0x104 (96000 Pac-Man / Galaga boards, 24000 the 15XX), bit 31
set for an 8-voice 15XX board (the board mixes its voices at 1/8 each, the 3-voice ones at 1/3); 0 = no WSG.
0x108: the 52XX's clock (1536000; 0 = none), bit 31 = the Pole Position board (its output filter: 100-1200 Hz
instead of Bosconian's 80-2400 Hz, inverted). 0x10C: the 54XX's clock (1536000; 0 = none).

The 54XX: each type is recorded alone (capture.sh: one MAME run per type, WSG and 52XX silenced, the other types'
play commands taken away). A sound is the parameters of its type (the 4 or 5 bytes of the last 3x, 4x, 6x, and for
C the volume 7x) and the play byte: every time it is played it is the same sound, cut from the time it was played
to its end (50 ms under -63 dB) or to the next sound of its type. The occurrence that rings out longest is kept.

Boards (raw register offsets from the log, translated here):
  pacman / galaga: 32 nibble registers; voice v: waveform at 5 + 5v, volume at 0x15 + 5v, frequency nibbles at
          0x11 + 5v .. 0x14 + 5v (bits 4-19) and, for voice 0 only, 0x10 (bits 0-3)
  15xx:   8 bytes a voice: +3 volume, +4/+5 frequency bits 0-15, +6 bits 16-19 (low nibble) and waveform (bits 4-6),
          +2 phase
By default the VGM starts at the first sound after the start button (the "S" line of the log) and ends with the log.
Prints the start time (seconds of emulation: where MAME's WAV, which starts at 0, lines up with the VGM)."""
import array, struct, sys, wave


def same_run(la, lb):
    """--same a.log b.log: the two logs are the same run (the same writes, at most 1 ms apart, up to 0.2 s before the
    end: MAME's scheduler moves a CPU by a few microseconds when one of the MCUs gets other commands)"""
    def rd(p):
        r, end = [], 0.0
        for ln in open(p):
            f = ln.split()
            if f and f[0] in ('W', 'N', 'E'): r.append((int(f[1]) + int(f[2]) / 1e18, f[0], f[3:]))
            elif f and f[0] == 'X': end = int(f[1]) + int(f[2]) / 1e18
        return r, end
    (a, ea), (b, eb) = rd(la), rd(lb)
    end = min(ea, eb) - 0.2
    a = [x for x in a if x[0] < end]; b = [x for x in b if x[0] < end]
    if len(a) != len(b): return 'different number of writes (%d, %d)' % (len(a), len(b))
    for x, y in zip(a, b):
        if x[1:] != y[1:] or abs(x[0] - y[0]) > 0.001: return 'differs at %.6f s' % x[0]
    return None


def main():
    a = sys.argv[1:]
    if a and a[0] == '--same':
        e = same_run(a[1], a[2])
        if e: raise SystemExit('%s: not the same run as %s: %s' % (a[2], a[1], e))
        return
    if len(a) < 2:
        raise SystemExit(__doc__)
    t_from = t_to = None
    if '--from' in a: t_from = float(a[a.index('--from') + 1])
    if '--to' in a: t_to = float(a[a.index('--to') + 1])
    board, clock, voices, name = 'pacman', 96000, 3, '?'
    prom = [0] * 256
    ev = []                     # (time, kind, a, b)
    t_start = t_end = None
    n52, n54, q52 = [], [], {}
    for ln in open(a[0]):
        f = ln.split()
        if not f: continue
        k = f[0]
        if k == 'H': board, clock, voices, name = f[1], int(f[2]), int(f[3]), f[4] if len(f) > 4 else '?'
        elif k == 'P': prom[int(f[1])] = int(f[2]) & 15
        elif k in ('W', 'E'):
            t = int(f[1]) + int(f[2]) / 1e18
            ev.append((t, k, int(f[3]), int(f[4]) if k == 'W' else 0))
        elif k == 'N':
            (n52 if f[3] == '52' else n54).append((int(f[1]) + int(f[2]) / 1e18, int(f[4]) & 255))
        elif k == 'Q': q52[int(f[1])] = bytes.fromhex(f[2])
        elif k == 'S': t_start = int(f[1]) + int(f[2]) / 1e18
        elif k == 'X': t_end = int(f[1]) + int(f[2]) / 1e18
    raw = [0] * 64
    norm = {}                   # (port, reg) -> value now
    out = []                    # (time, port, reg, value)

    def put(t, port, reg, val, force=False):
        if force or norm.get((port, reg)) != val:
            norm[(port, reg)] = val
            out.append((t, port, reg, val))

    def freq3(v):
        f = raw[0x10] if v == 0 else 0
        for i in range(4): f |= raw[v * 5 + 0x11 + i] << (4 + 4 * i)
        return f

    for t, k, o, d in ev:
        if k == 'E':
            put(t, 2, 0, o & 1)
            continue
        if board in ('pacman', 'galaga'):
            if o >= 32: continue
            raw[o] = d & 15
            if o in (5, 10, 15): put(t, 0, (o - 5) // 5 * 8, raw[o] & 7)
            elif o in (0x15, 0x1A, 0x1F): put(t, 0, (o - 0x15) // 5 * 8 + 1, raw[o])
            elif o >= 0x10:
                v = 0 if o == 0x10 else (o - 0x11) // 5
                fr = freq3(v)
                for i in range(3): put(t, 0, v * 8 + 2 + i, (fr >> (8 * i)) & (255 if i < 2 else 15))
        else:
            if o >= 64: continue
            raw[o] = d & 255
            v, r = o >> 3, o & 7
            if r == 3: put(t, 0, v * 8 + 1, d & 15)
            elif r == 2: put(t, 0, v * 8 + 5, d & 31, True)
            elif r in (4, 5, 6):
                b = v * 8
                put(t, 0, b + 2, raw[b + 4]); put(t, 0, b + 3, raw[b + 5]); put(t, 0, b + 4, raw[b + 6] & 15)
                if r == 6: put(t, 0, b, (d >> 4) & 7)

    # where the VGM starts: the first audible voice after the start button (a board without our WSG: the start)
    if t_from is None:
        st, t_from = {}, None
        for t, p, r, v in out:
            st[(p, r)] = v
            if t_start is not None and t < t_start: continue
            if st.get((2, 0), 1) and any(st.get((0, c * 8 + 1), 0) and (st.get((0, c * 8 + 2), 0) | st.get((0, c * 8 + 3), 0) | st.get((0, c * 8 + 4), 0)) for c in range(8)):
                t_from = t
                break
        if t_from is None: t_from = t_start or 0.0
    if t_to is None: t_to = t_end if t_end else (out[-1][0] if out else t_from)
    # the 52XX: its commands as it gets them, and its ROM
    rom52 = b''.join(q52[k] for k in sorted(q52))
    xs = []                     # (time, command, port, reg, value) beside the WSG's
    if rom52:
        for t, d in n52: xs.append((t, 0xD9, 0, 0, d & 15))
    # the 54XX: its sounds, from one recording per type
    bank, n54_rate, n54_cut = [], 44100, None
    if '--n54' in a and n54:
        k0 = a.index('--n54')
        n54_cut = cut54(n54, a[k0 + 1:k0 + 4], t_from, t_to)
        bank, plays = n54_cut
        for t, voice, idx in plays: xs.append((t, 0xDA, 0, voice, idx + 1))
    xs.sort(key=lambda e: e[0])
    allw = [(t, 0xD8, p, r, v) for t, p, r, v in out] + xs
    allw.sort(key=lambda e: e[0])
    # the state at t_from, then the writes
    st = {}
    for t, p, r, v in out:
        if t >= t_from: break
        st[(p, r)] = v
    body = bytearray()

    def wait(n):                # as IlaMED writes waits (0x7n up to 16 samples): the file saves back identical
        while n:
            k = min(n, 65535)
            body.extend(bytes((0x70 + k - 1,)) if k <= 16 else struct.pack('<BH', 0x61, k))
            n -= k

    def block(typ, data):       # a ROM data block: total size, start 0, the bytes
        body.extend(struct.pack('<BBBI', 0x67, 0x66, typ, (8 + len(data))) + struct.pack('<II', len(data), 0) + data)
    if rom52: block(0xBE, rom52)
    if bank:
        hd = struct.pack('<HH', len(bank), n54_rate)
        pcm, at = bytearray(), 0
        for smp in bank:
            hd += struct.pack('<II', at, len(smp))
            le = array.array('h', smp)
            if sys.byteorder != 'little': le.byteswap()
            pcm += le.tobytes()
            at += len(smp)
        block(0xBF, hd + pcm)
    if voices:
        for i in range(256): body += bytes((0xD8, 1, i, prom[i]))
        body += bytes((0xD8, 2, 0, st.get((2, 0), 1)))
        for c in range(voices):
            for kk in range(5): body += bytes((0xD8, 0, c * 8 + kk, st.get((0, c * 8 + kk), 0)))
    now = 0
    nw = 0
    for t, op, p, r, v in allw:
        if t < t_from: continue
        if t > t_to: break
        s_ = int(round((t - t_from) * 44100))
        if s_ > now: wait(s_ - now); now = s_
        body += bytes((op, p, r, v))
        nw += 1
    s_ = int(round((t_to - t_from) * 44100))
    if s_ > now: wait(s_ - now); now = s_
    body.append(0x66)
    gd3s = ['WSG %.1f-%.1f s' % (t_from, t_to), '', name, '', 'Arcade (MAME)', '', '', '', '', '', 'tools/wsg/capture.sh']
    g = b''.join(x.encode('utf-16-le') + b'\0\0' for x in gd3s)
    gd3 = b'Gd3 ' + struct.pack('<II', 0x100, len(g)) + g
    h = bytearray(0x110)
    h[0:4] = b'Vgm '
    struct.pack_into('<I', h, 8, 0x172)
    struct.pack_into('<I', h, 0x18, now)
    struct.pack_into('<I', h, 0x34, 0x110 - 0x34)
    h[0x100:0x104] = b'IWSG'
    struct.pack_into('<I', h, 0x104, (clock | (0x80000000 if voices == 8 else 0)) if voices else 0)
    if rom52: struct.pack_into('<I', h, 0x108, 1536000 | (0x80000000 if board == 'polepos' else 0))
    if bank: struct.pack_into('<I', h, 0x10C, 1536000)
    struct.pack_into('<I', h, 0x14, 0x110 + len(body) - 0x14)
    data = h + body + gd3
    struct.pack_into('<I', data, 4, len(data) - 4)
    open(a[1], 'wb').write(data)
    print('%s: %s board, %d Hz, %d voices; from %.4f s to %.4f s of emulation (%.1f s), %d writes'
          % (a[1], board, clock, voices, t_from, t_to, now / 44100, nw))
    if rom52:
        print('52XX: ROM %d bytes, %d commands' % (len(rom52), len([1 for t, d in n52 if t_from <= t <= t_to and d & 15])))
    if n54_cut:
        print('54XX: %d sounds (%.1f s, %d KB), %d plays' % (len(bank), sum(len(x) for x in bank) / n54_rate,
                                                          sum(len(x) for x in bank) * 2 // 1024, len(n54_cut[1])))


def load_mono(path):
    w = wave.open(path)
    ch, n = w.getnchannels(), w.getnframes()
    if w.getsampwidth() != 2 or w.getframerate() != 44100:
        raise SystemExit('%s: 16-bit 44100 Hz expected' % path)
    x = array.array('h', w.readframes(n))
    if sys.byteorder != 'little': x.byteswap()
    return x[::ch] if ch > 1 else x


Q54 = 24                        # under this (-63 dB) the 54XX is silent
def cut54(n54, wavs, t_from, t_to):
    """The 54XX's bytes -> (bank of sounds, [(time, voice, sound index)]); wavs: the recordings of types A, B, C."""
    types = {1: 0, 2: 1, 5: 2}
    par = {3: [0] * 4, 4: [0] * 4, 6: [0] * 5}
    vol_c, want, into = 0, 0, None
    plays = []                  # (time, type, key)
    for t, d in n54:
        hi = d >> 4
        if want:
            par[into][len(par[into]) - want] = d
            want -= 1
            continue
        if hi in (3, 4, 6): into, want = hi, (5 if hi == 6 else 4)
        elif hi == 7: vol_c = d & 15
        elif hi in types:
            pk = {1: 3, 2: 4, 5: 6}[hi]
            plays.append((t, hi, (hi, d, tuple(par[pk]), vol_c if hi == 5 else 0)))
    rec = {1: load_mono(wavs[0]), 2: load_mono(wavs[1]), 5: load_mono(wavs[2])}
    best = {}                   # key -> (rings out, length, start sample, type)
    for i, (t, hi, key) in enumerate(plays):
        x = rec[hi]
        s0 = int(round(t * 44100))
        nxt = next((tt for tt, hh, kk in plays[i + 1:] if hh == hi and tt > t + 0.0005), None)
        s1 = min(len(x), s0 + 6 * 44100, int(round(nxt * 44100)) if nxt else len(x))
        last, quiet, ended = s0, 0, False
        for b in range(s0, s1, 220):        # 5 ms blocks
            m = max((abs(v) for v in x[b:b + 220]), default=0)
            if m >= Q54: last, quiet = b + 220, 0
            else:
                quiet += 1
                if quiet >= 10 and last > s0: ended = True; break
        if last <= s0: continue             # nothing heard
        cand = (ended, last - s0, s0, hi)
        if key not in best or cand[:2] > best[key][:2]: best[key] = cand
    keys = sorted(best, key=lambda k: best[k][2])
    index = {k: i for i, k in enumerate(keys)}
    bank = []
    for k in keys:
        ended, n, s0, hi = best[k]
        bank.append(array.array('h', rec[hi][s0:s0 + n]))
    out = [(t, types[hi], index[key]) for t, hi, key in plays if key in index and t_from <= t <= t_to]
    return bank, out


main()
