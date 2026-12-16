/* 68k check of ilb_play.s: the assembler player against the C player on the same file, mixing a few seconds: the two
 * outputs must be identical (they are the same algorithm in integers). Run on the 68k (vamos or a real Amiga):
 *   host/tests/ilb_asm_check.sh song.ilb [song [rate]]      LINEAR=1: the mixer that interpolates (ilb_set_linear) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ilb.h"
#include "test_inv.h"

extern int  a_open(void *, const uint8_t *, uint32_t) __asm__("ilb_open");
extern int  a_start(void *, int, int, uint32_t) __asm__("ilb_start");
extern void a_tick(void *) __asm__("ilb_tick");
extern void a_mix(void *, int16_t *, uint32_t) __asm__("ilb_mix");

extern void a_linear(void *, int) __asm__("ilb_set_linear");
extern void a_track_volume(void *, int, int) __asm__("ilb_set_track_volume");
extern uint32_t a_echo_frames(void *, int, uint32_t) __asm__("ilb_echo_frames");
extern void a_set_echo(void *, int32_t *, uint32_t) __asm__("ilb_set_echo_buffer");
#define ECHO_FRAMES 40000                                       /* 0.9 s at 44100: enough for the songs checked */
static int32_t echo_c[ECHO_FRAMES * 2], echo_a[ECHO_FRAMES * 2];
static uint8_t filebuf[1800000] __attribute__((aligned(4)));
static uint8_t ctxbuf[32768] __attribute__((aligned(4)));
extern char ILB_CTX_PAULA __asm__("ILB_CTX_PAULA");
static Ilb c;
static int16_t oc[1000 * 2], oa[1000 * 2];

int main(int argc, char **argv)
{
    FILE *f;
    long n = 0;
    uint32_t total = 0, rate = argc > 3 ? (uint32_t)atoi(argv[3]) : 44100, frames = rate * 20, odd = 1;
    int song = argc > 2 ? atoi(argv[2]) : 0, linear = argc > 4;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) { fprintf(stderr, "usage: test_asm song.ilb [song [rate]]\n"); return 2; }
    for (;;) { size_t got = fread(filebuf + n, 1, 4096, f); if (!got) break; n += (long)got; if ((size_t)n + 4096 > sizeof filebuf) break; }
    fclose(f);
    if (!ilb_open(&c, filebuf, (uint32_t)n) || !a_open(ctxbuf, filebuf, (uint32_t)n)) { fprintf(stderr, "not an ILBK file (or over %u bytes)\n", (unsigned)sizeof filebuf); return 2; }
    if (linear) { ilb_set_linear(&c, 1); a_linear(ctxbuf, 1); fprintf(stderr, "with interpolation\n"); }
    {   /* the song's echo: each player gets a delay line of its own */
        uint32_t fr = ilb_echo_frames(&c, song, rate), fa = a_echo_frames(ctxbuf, song, rate);
        if (fr != fa) { fprintf(stderr, "echo frames differ: C %u, assembler %u\n", (unsigned)fr, (unsigned)fa); return 1; }
        if (fr) fprintf(stderr, "echo: %u frames\n", (unsigned)fr);
        ilb_set_echo_buffer(&c, echo_c, ECHO_FRAMES);
        a_set_echo(ctxbuf, echo_a, ECHO_FRAMES);
    }
    if (!ilb_start(&c, song, 1, rate) || !a_start(ctxbuf, song, 1, rate)) { fprintf(stderr, "no such song\n"); return 2; }
    if (!inv_begin(filebuf, song)) { fprintf(stderr, "no memory\n"); return 2; }
    while (total < frames) {
        uint32_t k = 777, i;                                    /* an odd chunk: the ticks fall anywhere */
        if (argc > 3) { odd = odd * 1103515245 + 12345; k = 1 + (odd >> 16) % 1000; }       /* (with a rate given: any length) */
        if (k > frames - total) k = frames - total;
        if (total / 777 % 23 == 5) {                            /* now and then a track's volume (ilb_set_track_volume) */
            const int tr = (int)(total / 777 % 7) - 1, vol = (int)(total / 1554 % 70) - 3;
            ilb_set_track_volume(&c, tr, vol);
            a_track_volume(ctxbuf, tr, vol);
        }
        inv_turn(filebuf, song, 0);
        ilb_mix(&c, oc, k);
        inv_turn(filebuf, song, 1);
        a_mix(ctxbuf, oa, k);
        if (!inv_same(filebuf, song)) { fprintf(stderr, "DIFFERENT before frame %u: the inverted loops\n", (unsigned)(total + k)); return 1; }
        for (i = 0; i < k * 2; i++)
            if (oc[i] != oa[i]) { fprintf(stderr, "DIFFERENT at frame %u: C %d, assembler %d\n", total + i / 2, oc[i], oa[i]); return 1; }
        total += k;
    }
    /* with Paula ILB_CTX_PAULA bytes are enough: nothing is written after them */
    volatile uint32_t paula = (uint32_t)&ILB_CTX_PAULA;         /* (volatile: the compiler must not add it to an address) */
    memset(ctxbuf, 0x5A, sizeof ctxbuf);
    if (!a_open(ctxbuf, filebuf, (uint32_t)n) || !a_start(ctxbuf, song, 1, 0)) { fprintf(stderr, "DIFFERENT: it does not start for Paula\n"); return 1; }
    for (total = 0; total < 2000; total++) a_tick(ctxbuf);
    for (total = paula; total < sizeof ctxbuf; total++) if (ctxbuf[total] != 0x5A) { fprintf(stderr, "DIFFERENT: byte %u written, over ILB_CTX_PAULA\n", (unsigned)total); return 1; }
    total = frames;
    fprintf(stderr, "identical over %u frames (%lu bytes of loops that change)\n", total, inv_total);
    return 0;
}
