#!/usr/bin/env python3
"""Cycles of the 68020 mixer (player/ilb_play.s) on a song, counted by Musashi as a 68020 (no wait states, no cache misses: a real
machine takes longer). Needs vamos' venv (machine68k):
    <vamos venv>/bin/python3 host/tests/cyc020.py song.ilb [rate] [seconds] [song]
Prints the cycles an output frame takes and the millions of cycles a second, with the plain mixer and with ilb_set_linear."""
import os, re, subprocess, sys, tempfile, machine68k as M

ORG, CTX, OUT, FILE, EXIT, RAM_KB = 0x1000, 0x20000, 0x40000, 0x100000, 0x400, 8192

def main():
    a = sys.argv[1:]
    rate = int(a[1]) if len(a) > 1 else 44100; secs = int(a[2]) if len(a) > 2 else 10; song = int(a[3]) if len(a) > 3 else 0
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'player', 'ilb_play.s')
    with tempfile.TemporaryDirectory() as tmp:
        b, l, s2 = (os.path.join(tmp, n) for n in ('p.bin', 'p.lst', 'p.s'))
        with open(src) as f: text = f.read()
        with open(s2, 'w') as f: f.write(text.replace('        section ilb_code,code', '        org $%x' % ORG, 1))
        subprocess.run(['vasmm68k_mot', '-Fbin', '-m68020', '-opt-branch', '-L', l, '-o', b, s2], check=True, stdout=subprocess.DEVNULL)
        code = open(b, 'rb').read(); lst = open(l).read()
    def sym(name):
        m = re.search(r'^%s\s+(?:\w+:)?([0-9A-Fa-f]+)\b' % name, lst, re.M) or re.search(r'^(?:\w+:)?([0-9A-Fa-f]+)\s+%s$' % name, lst, re.M)
        return int(m.group(1), 16)
    m = M.Machine(M.CPUType.M68020, RAM_KB); mem = m.mem; cpu = m.cpu
    data = open(a[0], 'rb').read()
    if FILE + len(data) > RAM_KB * 1024 - 4096: sys.exit('the file is too big for this check')
    mem.w_block(ORG, code); mem.w_block(FILE, data)
    end = m.create_execute_end('exit')
    mem.w16(EXIT, 0xA000 | m.traps.alloc(lambda op, pc: end))
    def call(name, *args):
        sp = RAM_KB * 1024 - 256
        for x in reversed(args): sp -= 4; mem.w32(sp, x)
        sp -= 4; mem.w32(sp, EXIT)
        cpu.w_sr(0x2700); cpu.w_isp(sp); cpu.w_sp(sp); cpu.w_pc(sym(name))
        return m.execute(500_000_000).cycles, cpu.r_reg(0)
    for linear in (0, 1):
        if not call('ilb_open', CTX, FILE, len(data))[1]: sys.exit('not an ILBK file')
        call('ilb_set_linear', CTX, linear)
        if not call('ilb_start', CTX, song, 1, rate)[1]: sys.exit('no such song')
        tot = n = 0
        while n < rate * secs: tot += call('ilb_mix', CTX, OUT, 512)[0]; n += 512
        print(f'{os.path.basename(a[0])} at {rate} Hz, {"linear " if linear else "nearest"}: {tot / n:6.0f} cycles a frame, {tot / n * rate / 1e6:5.1f} million cycles a second')

main()
