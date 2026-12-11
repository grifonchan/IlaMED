#!/usr/bin/env python3
"""Cycles of the 68000 player (player/ilb_play000.s) on a song, counted by Musashi as a plain 68000 (no wait states:
on an A500 the chip RAM is shared with the display DMA, so the real figure is higher). Needs vamos' venv (machine68k):
    <vamos venv>/bin/python3 host/tests/cyc000.py song.ilb [ticks] [song] [mixing period] [flags]
Prints the cycles of ilb0_tick (sequencer + mixing) and ilb0_hw per tick, and the share of a 7.09 MHz 68000."""
import os, subprocess, sys, tempfile, machine68k as M

ORG, CTX, FILE, BUF, EXIT, RAM_KB = 0x1000, 0x20000, 0x100000, 0x80000, 0x400, 8192
CPU_HZ = 7093790

def sym(lst, name):
    for line in open(lst):
        p = line.split()
        if len(p) >= 2 and p[0] == name and p[1].startswith('E:'):
            return int(p[1][2:], 16)
        if len(p) >= 2 and p[1] == name and all(c in '0123456789ABCDEF' for c in p[0]):
            return int(p[0], 16)
    raise KeyError(name)

def main():
    a = sys.argv[1:]
    song_path = a[0]; ticks = int(a[1]) if len(a) > 1 else 1500; song = int(a[2]) if len(a) > 2 else 0
    per = int(a[3]) if len(a) > 3 else 0; flags = int(a[4]) if len(a) > 4 else 1
    if per: flags |= 8
    here = os.path.dirname(os.path.abspath(__file__))
    src = os.path.join(here, '..', '..', 'player', 'ilb_play000.s')
    tmpd = tempfile.TemporaryDirectory(); tmp = tmpd.name
    b, l = os.path.join(tmp, 'p.bin'), os.path.join(tmp, 'p.lst')
    subprocess.run(['vasmm68k_mot', '-Fbin', '-m68000', '-DILB0_NODRIVER=1', f'-L', l, '-o', b, src], check=True, stdout=subprocess.DEVNULL)
    # vasm -Fbin starts at 0: relocate by placing the code at ORG with an org line
    with open(src) as f: text = f.read()
    s2 = os.path.join(tmp, 'p.s')
    with open(s2, 'w') as f: f.write(text.replace('        section ilb0_code,code', '        org $%x' % ORG, 1))
    subprocess.run(['vasmm68k_mot', '-Fbin', '-m68000', '-DILB0_NODRIVER=1', '-L', l, '-o', b, s2], check=True, stdout=subprocess.DEVNULL)
    code = open(b, 'rb').read()
    m = M.Machine(M.CPUType.M68000, RAM_KB)
    mem = m.mem
    def put(addr, data):
        for i in range(0, len(data) - 3, 4): mem.w32(addr + i, int.from_bytes(data[i:i + 4], 'big'))
        for i in range(len(data) & ~3, len(data)): mem.w8(addr + i, data[i])
    put(ORG, code)
    data = open(song_path, 'rb').read()
    put(FILE, data)
    end = m.create_execute_end('exit')
    tid = m.traps.alloc(lambda op, pc: end)
    mem.w16(EXIT, 0xA000 | tid)
    cpu = m.cpu
    def call(name, regs):
        sp = RAM_KB * 1024 - 256
        sp -= 4; mem.w32(sp, EXIT)
        cpu.w_sr(0x2700); cpu.w_isp(sp); cpu.w_sp(sp)
        for k, v in regs.items(): cpu.w_reg(k, v & 0xffffffff)
        cpu.w_pc(sym(l, name))
        r = m.execute(50_000_000)
        return r.cycles, cpu.r_reg(0), cpu.r_reg(1)
    _, n, _ = call('ilb0_init', {8: CTX, 9: FILE, 0: len(data), 1: song, 2: flags, 3: per})
    if not n: sys.exit('not playable')
    mem.w32(CTX + sym(l, 'c_hw'), 0x3F0000)            # the custom chip in RAM
    _, chip, other = call('ilb0_mem', {8: CTX})
    call('ilb0_buffers', {8: CTX, 9: BUF, 10: BUF + chip})
    prof = os.environ.get('PROF')
    hits = {}
    if prof:
        def hook(pc):
            hits[pc] = hits.get(pc, 0) + 1
        cpu.set_instr_hook_callback(hook)
    tick, hw = [], []
    first = True
    for t in range(ticks):
        c, timer, _ = call('ilb0_tick', {8: CTX})
        tick.append((c, timer & 0xFFFF))
        c2, _, _ = call('ilb0_hwstart' if first else 'ilb0_hw', {8: CTX}); first = False
        hw.append(c2)
    # share of the CPU: cycles over the tick's own time (timer E-ticks x 10 CPU cycles)
    tot = sum(c for c, _ in tick) + sum(hw)
    time = sum(tm * 10 for _, tm in tick)
    worst = max((c + h) / (tm * 10) for (c, tm), h in zip(tick, hw))
    mode = mem.r8(CTX + sym(l, 'c_mixmask'))
    print(f'{os.path.basename(song_path)}: code {len(code)} bytes, ctx {sym(l, "ILB0_CTX_SIZE")} bytes, memory {chip} chip + {other} other, mixed channels {mode:x}')
    print(f'  ilb0_tick: mean {sum(c for c, _ in tick) / len(tick):.0f} cycles, max {max(c for c, _ in tick)};'
          f' ilb0_hw: mean {sum(hw) / len(hw):.0f}, max {max(hw)}')
    if prof:
        labels = []
        for line in open(l):
            p = line.split()
            if len(p) >= 2 and ':' in p[1] and not p[1].startswith('E:') and not p[0].startswith('.'):
                try: labels.append((int(p[1].split(':')[1], 16), p[0]))
                except ValueError: pass
        labels.sort()
        import bisect, collections
        agg = collections.Counter()
        addrs = [a for a, _ in labels]
        for pc, k in hits.items():
            i = bisect.bisect_right(addrs, pc) - 1
            agg[labels[i][1] if i >= 0 else '?'] += k
        tot_i = sum(agg.values())
        for name, k in agg.most_common(15): print(f'    {name:16s} {100 * k / tot_i:5.1f}% of instructions')
    loads = sorted((c + h) / (tm * 10) for (c, tm), h in zip(tick, hw))
    wi = max(range(len(tick)), key=lambda i: (tick[i][0] + hw[i]) / (tick[i][1] * 10))
    if os.environ.get('WORST'): print(f'  worst tick is #{wi}; 99th percentile {100 * loads[int(len(loads) * .99)]:.1f}%')
    print(f'  CPU of a 7.09 MHz 68000 (no wait states): mean {100 * tot / time:.1f}%, worst tick {100 * worst:.1f}%')

main()
