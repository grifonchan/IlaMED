/* 68000 check of player/ilb_play000.s against its C reference (player/ilb000_ref.c, whose sequencer is ilb.c's): run on
 * a 68000 (vamos -C 68000), the custom chip registers in RAM. Each tick: the voices the sequencers left, the CIA latch,
 * every byte of the mixed rings and of the echo lines, and the registers ilb0_hw / ilb0_dmaon / ilb0_setloop write.
 *   host/tests/ilb000_check.sh song.ilb [song] [ticks] [mixing period]   (exit 0: identical) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../player/ilb000.h"
#include "../../player/ilb000_ref.h"
#include "../../player/test_inv.h"

/* the context's layout, from the assembler's listing (ilb000_check.sh passes them) */
#ifndef V_SIZE
#error "build with ilb000_check.sh"
#endif

static uint8_t filebuf[4400000] __attribute__((aligned(4)));
static long ctx[ILB0_CTX_SIZE / 4 + 1];
static uint8_t hwa[512] __attribute__((aligned(4)));
static M0 m;

static uint32_t rd32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t rd16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }

static int cmp_hw(const char *what, unsigned long tick)
{
    int i;
    for (i = 0x96; i < 0xE0; i++)
        if (hwa[i] != m.hw[i]) {
            fprintf(stderr, "DIFFERENT at tick %lu, %s: register $%03x: assembler %04x, C %04x\n", tick, what, i & ~1,
                    (unsigned)rd16(hwa + (i & ~1)), (unsigned)rd16(m.hw + (i & ~1)));
            return 1;
        }
    return 0;
}

static int cmp_voices(unsigned long tick)
{
    const uint8_t *c = (const uint8_t *)ctx;
    int t;
    for (t = 0; t < m.tracks; t++) {
        const uint8_t *v = c + C_VOICES + t * V_SIZE;
        const IlbVoice *r = &m.p.v[t];
        uint32_t smp = rd32(v + V_SMP), per = rd32(v + V_PERIOD), vol = rd16(v + V_VOL), pos = rd32(v + V_POS), frac = rd16(v + V_FRAC);
        if (v[V_SWAP] != r->swap) { fprintf(stderr, "DIFFERENT at tick %lu, track %d: the sound that follows: assembler %d, C %d (smp %08x / %08x)\n", tick, t, v[V_SWAP], r->swap, (unsigned)smp, (unsigned)(uintptr_t)r->smp); return 1; }
        if (smp != (uint32_t)(uintptr_t)r->smp || per != (uint32_t)r->period || vol != (uint32_t)r->vol || rd16(v + V_VOUT) != (uint32_t)r->vout
            || (r->smp && (pos != r->pos || frac != (r->frac & 0xFFFF)))) {
            fprintf(stderr, "DIFFERENT at tick %lu, track %d: assembler smp %08x period %u vol %u pos %u.%04x, C smp %08x period %d vol %d pos %u.%04x\n",
                    tick, t, (unsigned)smp, (unsigned)per, (unsigned)vol, (unsigned)pos, (unsigned)frac,
                    (unsigned)(uintptr_t)r->smp, (int)r->period, (int)r->vol, (unsigned)r->pos, (unsigned)(r->frac & 0xFFFF));
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    FILE *f;
    long n = 0;
    int song = argc > 2 ? atoi(argv[2]) : 0, per = argc > 4 ? atoi(argv[4]) : 0, flags = (argc > 5 ? atoi(argv[5]) : 1) | (per ? 8 : 0), lend = flags & 16, c;

    unsigned long ticks = argc > 3 ? strtoul(argv[3], 0, 10) : 3000, t;
    uint32_t chip, other, mchip, mother, ring[4] = { 0, 0, 0, 0 };
    unsigned long achip, aother;
    int8_t *abuf = 0, *mbuf = 0;
    const uint8_t *cx = (const uint8_t *)ctx;
    flags &= 15;                            /* 16: this check's own, lend channels */
    if (CTX_SIZE != ILB0_CTX_SIZE || C_HW != ILB0_HW_OFF || C_LOOPS != ILB0_LOOPS_OFF || C_STOPPED != ILB0_STOPPED_OFF) {
        fprintf(stderr, "DIFFERENT: ilb000.h does not match the assembler (size %d, hw %x, loops %x, stopped %x)\n", CTX_SIZE, C_HW, C_LOOPS, C_STOPPED);
        return 1;
    }
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) { fprintf(stderr, "usage: test000 song.ilb [song] [ticks] [period]\n"); return 2; }
    for (;;) { size_t got = fread(filebuf + n, 1, 4096, f); if (!got) break; n += (long)got; if ((size_t)n + 4096 > sizeof filebuf) break; }
    fclose(f);
    if (!m0_init(&m, filebuf, (uint32_t)n, song, flags, per)) { fprintf(stderr, "C: not playable (over 8 tracks?)\n"); return 3; }
    if (!ilb0_init(ctx, filebuf, (unsigned long)n, song, flags, per)) { fprintf(stderr, "DIFFERENT: the assembler refused the file\n"); return 1; }
    *(uint8_t **)((uint8_t *)ctx + ILB0_HW_OFF) = hwa;
    m0_mem(&m, &mchip, &mother);
    ilb0_mem(ctx, &achip, &aother);
    chip = (uint32_t)achip; other = (uint32_t)aother;
    if (chip != mchip || other != mother) { fprintf(stderr, "DIFFERENT memory: assembler %u + %u, C %u + %u\n", (unsigned)chip, (unsigned)other, (unsigned)mchip, (unsigned)mother); return 1; }
    fprintf(stderr, "%d tracks, mixed channels %x, echo %d, period %u, ring %u, memory %u chip + %u other\n",
            m.tracks, m.mixmask, m.etype, m.mixper, m.ringlen, (unsigned)chip, (unsigned)other);
    if (chip + other) {
        abuf = (int8_t *)malloc(chip + other + 4);
        mbuf = (int8_t *)malloc(chip + other + 4);
        if (!abuf || !mbuf) { fprintf(stderr, "no memory\n"); return 2; }
        ilb0_buffers(ctx, abuf, abuf + chip);
        m0_buffers(&m, mbuf, mbuf + chip);
    }
    for (c = 0; c < 4; c++) ring[c] = rd32(cx + C_RING + 4 * c);
    if (!inv_begin(filebuf, song)) { fprintf(stderr, "no memory\n"); return 2; }
    for (t = 0; t < ticks; t++) {
        uint32_t ta, tm, x;
        inv_turn(filebuf, song, 0);
        ta = ilb0_tick(ctx) & 0xFFFF;
        inv_turn(filebuf, song, 1);
        tm = m0_tick(&m);
        if (!inv_same(filebuf, song)) { fprintf(stderr, "DIFFERENT at tick %lu: the inverted loops\n", t); return 1; }
        if (ta != tm) { fprintf(stderr, "DIFFERENT at tick %lu: timer assembler %u, C %u\n", t, (unsigned)ta, (unsigned)tm); return 1; }
        if (cmp_voices(t)) return 1;
        for (c = 0; c < 4; c++)
            if (m.mixmask & (1 << c)) {
                const int8_t *ra = (const int8_t *)(uintptr_t)ring[c];
                for (x = 0; x < m.ringlen; x++)
                    if (ra[x] != m.ring[c][x]) { fprintf(stderr, "DIFFERENT at tick %lu: ring %d byte %u: assembler %d, C %d (block at %u, %u samples)\n", t, c, (unsigned)x, ra[x], m.ring[c][x], (unsigned)m.wpos, (unsigned)m.spt); return 1; }
            }
        if (m.etype) {
            const int8_t *la = (const int8_t *)(uintptr_t)rd32(cx + C_ELINE);
            for (x = 0; x < 2 * m.elen; x++)
                if (la[x] != m.eline[x]) { fprintf(stderr, "DIFFERENT at tick %lu: echo line byte %u: assembler %d, C %d\n", t, (unsigned)x, la[x], m.eline[x]); return 1; }
        }
        if (lend) {                                             /* channels lent and given back, at every moment */
            static const uint8_t when[6] = { 8, 0, 8, 5, 15, 0 };
            if (t % 23 == 7) { ilb0_lend(ctx, when[t / 23 % 6]); m0_lend(&m, when[t / 23 % 6]); }
        }
        /* the registers keep what was written (ilb0_hw leaves a channel alone when its period and volume would be the
         * same again): compared as Paula holds them. DMACON is a strobe: cleared before each call, to see each write */
        if (t == 0) { memset(hwa, 0xEE, sizeof hwa); memset(m.hw, 0xEE, sizeof m.hw); }
        hwa[0x96] = hwa[0x97] = m.hw[0x96] = m.hw[0x97] = 0xEE;
        if (t == 0) {
            uint32_t sa = ilb0_hwstart(ctx), sm = m0_hwstart(&m, ring);
            if ((sa & 0xFF) != sm) { fprintf(stderr, "DIFFERENT at the start: started %x / %x\n", (unsigned)sa, (unsigned)sm); return 1; }
            if (cmp_hw("ilb0_hwstart", t)) return 1;
        } else {
            uint32_t sa = ilb0_hw(ctx), sm = m0_hw(&m);
            if ((sa & 0xFF) != sm) { fprintf(stderr, "DIFFERENT at tick %lu: started %x / %x\n", t, (unsigned)sa, (unsigned)sm); return 1; }
            if (cmp_hw("ilb0_hw", t)) return 1;
        }
        if (lend && t % 31 == 3) { ilb0_lend(ctx, t / 31 & 8); m0_lend(&m, t / 31 & 8); }
        ilb0_dmaon(ctx); m0_dmaon(&m);
        if (cmp_hw("ilb0_dmaon", t)) return 1;
        ilb0_setloop(ctx); m0_setloop(&m);
        if (cmp_hw("ilb0_setloop", t)) return 1;
    }
    fprintf(stderr, "identical over %lu ticks (%lu bytes of loops that change, loops %u)\n", ticks, inv_total, (unsigned)rd16(cx + ILB0_LOOPS_OFF));
    return 0;
}
