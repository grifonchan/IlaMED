#!/usr/bin/env python3
"""What the two Paula drivers write in the registers, tick by tick: ilb_paula.c (compiled for this PC, the chip registers
mapped at their addresses) against ilb_play.s (run by Musashi as a 68020). Of each channel: the pointer written at a note's
start, then pointer, length, period and volume at the end of the tick; and DMACON. The waits on the beam are taken out, so
this checks the values, not the timing. Needs vamos' venv (machine68k):
    <vamos venv>/bin/python3 host/tests/paula_regs.py song.ilb [ticks]"""
import os, re, subprocess, sys, tempfile, machine68k as M

HERE = os.path.dirname(os.path.abspath(__file__)); PL = os.path.join(HERE, '..', '..', 'player')
ORG, CTX, FILE, EXIT, SNAP, RAM_KB = 0x1000, 0x20000, 0x100000, 0x400, 0x600, 16384

MAIN = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "ilb.h"
uint32_t snap[4];
#include "paula.c"
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); long n; uint8_t *d; static Ilb p; int t, c, ticks = atoi(argv[2]);
    if (mmap((void *)0xDFF000, 4096, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return 2;
    if (mmap((void *)0xBFE000, 8192, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return 2;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    d = mmap(0, (size_t)n, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (d == MAP_FAILED || fread(d, 1, (size_t)n, f) != (size_t)n) return 2;
    if (!ilb_open(&p, d, (uint32_t)n) || !ilb_start(&p, 0, 1, 22050)) return 3;
    ilb_paula_init();
    for (t = 0; t < ticks; t++) {
        memset(snap, 0, sizeof snap); W(DMACON) = 0;
        ilb_tick(&p); ilb_paula_update(&p);
        printf("%d %04x", t, W(DMACON));
        for (c = 0; c < 4; c++) {
            uint32_t r = 0x0A0 + c * 16;
            printf("  %ld %ld %u %u %u", snap[c] ? (long)(snap[c] - (uint32_t)(uintptr_t)d) : -1L, L(r) ? (long)(L(r) - (uint32_t)(uintptr_t)d) : -1L,
                   W(r + 4), W(r + 6), W(r + 8));
        }
        printf("\n");
    }
    return 0;
}
'''

def c_side(song, ticks, tmp):
    src = open(os.path.join(PL, 'ilb_paula.c')).read()
    src, a = re.subn(r'while \(n-- > 0\) \{ uint8_t v = CUSTOM\[VHPOSR\].*\}\n', 'int c; if (n == 18) for (c = 0; c < 4; c++) snap[c] = L(0x0A0 + c * 16);\n', src)
    src, b = re.subn(r'__asm volatile \("b(clr|set) #1,%0"[^;]*;', lambda m: '*pra &= (uint8_t)~2;' if m[1] == 'clr' else '*pra |= 2;', src)
    assert a == 1 and b == 2, 'ilb_paula.c changed: adapt this check'
    open(os.path.join(tmp, 'paula.c'), 'w').write(src); open(os.path.join(tmp, 'main.c'), 'w').write(MAIN)
    exe = os.path.join(tmp, 'c')
    subprocess.run(['gcc', '-O1', '-w', '-I', PL, '-I', tmp, '-o', exe, os.path.join(tmp, 'main.c'), os.path.join(PL, 'ilb.c')], check=True)
    return subprocess.run([exe, song, str(ticks)], check=True, capture_output=True, text=True).stdout.splitlines()

def asm_side(song, ticks, tmp):
    text = open(os.path.join(PL, 'ilb_play.s')).read()
    text = text.replace('        section ilb_code,code', '        org $%x' % ORG, 1)
    text, a = re.subn(r'(?m)^(\.wo:)', ''.join('        move.l  $%x.l,$%x.l\n' % (0xDFF0A0 + c * 16, SNAP + c * 4) for c in range(4)) + r'\1', text)
    text, b = re.subn(r'(?m)^(\.wo2:\s+cmp\.b\s+VHPOSR\(a6\),d1[^\n]*\n)\s+beq\s+\.wo2\n', r'\1', text)
    text, c = re.subn(r'(?m)^(\.w2:\s+cmp\.b\s+VHPOSR\(a6\),d1[^\n]*\n)\s+beq\s+\.w2\n', r'\1', text)
    assert (a, b, c) == (1, 1, 1), 'ilb_play.s changed: adapt this check'
    s, out, lst = (os.path.join(tmp, n) for n in ('p.s', 'p.bin', 'p.lst'))
    open(s, 'w').write(text)
    subprocess.run(['vasmm68k_mot', '-Fbin', '-m68020', '-opt-branch', '-L', lst, '-o', out, s], check=True, stdout=subprocess.DEVNULL)
    lst = open(lst).read()
    def sym(name):
        m = re.search(r'^%s\s+(?:\w+:)?([0-9A-Fa-f]+)\b' % name, lst, re.M) or re.search(r'^(?:\w+:)?([0-9A-Fa-f]+)\s+%s$' % name, lst, re.M)
        return int(m.group(1), 16)
    m = M.Machine(M.CPUType.M68020, RAM_KB); mem = m.mem; cpu = m.cpu
    data = open(song, 'rb').read()
    mem.w_block(ORG, open(out, 'rb').read()); mem.w_block(FILE, data)
    end = m.create_execute_end('exit')
    mem.w16(EXIT, 0xA000 | m.traps.alloc(lambda op, pc: end))
    def call(name, *args):
        sp = 0x80000
        for x in reversed(args): sp -= 4; mem.w32(sp, x)
        sp -= 4; mem.w32(sp, EXIT)
        cpu.w_sr(0x2700); cpu.w_isp(sp); cpu.w_sp(sp); cpu.w_pc(sym(name))
        m.execute(100_000_000)
        return cpu.r_reg(0)
    assert call('ilb_open', CTX, FILE, len(data)) and call('ilb_start', CTX, 0, 1, 22050)
    call('ilb_paula_init')
    lines = []
    for t in range(ticks):
        for c in range(4): mem.w32(SNAP + 4 * c, 0)
        mem.w16(0xDFF096, 0)
        call('ilb_tick', CTX); call('ilb_paula_update', CTX)
        line = '%d %04x' % (t, mem.r16(0xDFF096))
        for c in range(4):
            r = 0xDFF0A0 + 16 * c; s0, lc = mem.r32(SNAP + 4 * c), mem.r32(r)
            line += '  %d %d %u %u %u' % (s0 - FILE if s0 else -1, lc - FILE if lc else -1, mem.r16(r + 4), mem.r16(r + 6), mem.r16(r + 8))
        lines.append(line)
    return lines

def main():
    song = sys.argv[1]; ticks = int(sys.argv[2]) if len(sys.argv) > 2 else 3000
    with tempfile.TemporaryDirectory() as tmp:
        a, b = c_side(song, ticks, tmp), asm_side(song, ticks, tmp)
    bad = [(x, y) for x, y in zip(a, b) if x != y]
    name = os.path.basename(song)
    if bad or len(a) != len(b) or len(a) != ticks:
        print('%s: %d ticks differ (first: C "%s" / 68020 "%s")' % (name, len(bad), *(bad[0] if bad else ('', '')))); sys.exit(1)
    moves = sum(1 for p, q in zip(a, a[1:]) for c in range(4) if p.split()[2 + 5 * c + 1] != q.split()[2 + 5 * c + 1] and q.split()[2 + 5 * c] == '-1')
    print('%s: %d ticks, the two drivers write the same (%d pointers moved without a new note)' % (name, ticks, moves))

main()
