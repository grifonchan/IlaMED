/* Do the functions of the two assembler players keep d2-d7/a2-a6, as a C caller expects? (ilb_open of the 68020 player did not
 * until 0.66: test_asm.c then compared 20 frames instead of 882000.)  regs_test song.ilb, under vamos: host/tests/ilb_asm_check.sh
 * ilb_paula_* and ilb0_install touch the hardware: not here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern long keeps(void *fn, long *regs, long a, long b, long c, long d);
#define F(n) extern char n __asm__(#n);
F(ilb_open) F(ilb_start) F(ilb_stop) F(ilb_set_master) F(ilb_tick_hz100) F(ilb_tick) F(ilb_mix) F(ilb_set_linear) F(ilb_echo_frames) F(ilb_set_echo_buffer)
F(ilb0_init) F(ilb0_mem) F(ilb0_buffers) F(ilb0_tick) F(ilb0_hw) F(ilb0_dmaon) F(ilb0_setloop) F(ilb0_hwstart) F(ilb0_off) F(ilb0_stop) F(ilb0_lend) F(ilb0_master)
long playable(void *ctx __asm("a0"), const void *file __asm("a1"), unsigned long size __asm("d0"), long song __asm("d1"), long flags __asm("d2"), long per __asm("d3")) __asm__("ilb0_init");
static long file[300000], ctx[9000], echo[200000], chip[20000], hw[256]; static short out[4000];
static int bad;
static void is(const char *name, long r) { static const char *n[] = { "d2", "d3", "d4", "d5", "d6", "d7", "a2", "a3", "a4", "a5", "a6" }; int k; for (k = 0; k < 11; k++) if (r >> k & 1) { fprintf(stderr, "%s changes %s\n", name, n[k]); bad = 1; } }
static long r[15];
static void fresh(void) { int k; for (k = 0; k < 15; k++) r[k] = 0x11110000L * (k & 7) + 0x5a5a + k; }
#define C20(f, a, b, c, d) (fresh(), keeps(&f, r, (long)(a), (long)(b), (long)(c), (long)(d)))
#define C00(f, d0, d1, d2, d3, a1, a2) (fresh(), r[0] = (long)(d0), r[1] = (long)(d1), r[2] = (long)(d2), r[3] = (long)(d3), r[8] = (long)ctx, r[9] = (long)(a1), r[10] = (long)(a2), keeps(&f, r, 0, 0, 0, 0))
int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0; long n, i, m;
    if (!f) return 2;
    n = (long)fread(file, 1, sizeof file, f); fclose(f);
    is("ilb_open", C20(ilb_open, ctx, file, n, 0)); is("ilb_echo_frames", C20(ilb_echo_frames, ctx, 0, 11374, 0)); is("ilb_set_echo_buffer", C20(ilb_set_echo_buffer, ctx, echo, 100000, 0));
    is("ilb_start", C20(ilb_start, ctx, 0, 1, 11374)); is("ilb_tick_hz100", C20(ilb_tick_hz100, ctx, 0, 0, 0)); is("ilb_set_master", C20(ilb_set_master, ctx, 50, 0, 0));
    for (m = i = 0; i < 800; i++) m |= C20(ilb_mix, ctx, out, 1 + i % 900, 0);
    is("ilb_mix", m); is("ilb_set_linear", C20(ilb_set_linear, ctx, 1, 0, 0)); for (m = i = 0; i < 800; i++) m |= C20(ilb_mix, ctx, out, 1 + i % 900, 0);
    is("ilb_mix, linear", m); for (m = i = 0; i < 800; i++) m |= C20(ilb_tick, ctx, 0, 0, 0);
    is("ilb_tick", m); is("ilb_stop", C20(ilb_stop, ctx, 0, 0, 0)); is("ilb_open (not a file)", C20(ilb_open, ctx, out, n, 0)); is("ilb_open (too short)", C20(ilb_open, ctx, file, 20, 0));
    memset(ctx, 0, sizeof ctx);
    is("ilb0_init", C00(ilb0_init, n, 0, 1, 0, file, 0));
    if (!playable(ctx, file, (unsigned long)n, 0, 1, 0)) goto end;         /* over 8 tracks: not for the 68000 player */
    ctx[0x6c / 4] = (long)hw; is("ilb0_mem", C00(ilb0_mem, 0, 0, 0, 0, 0, 0)); is("ilb0_buffers", C00(ilb0_buffers, 0, 0, 0, 0, chip, echo));
    is("ilb0_tick", C00(ilb0_tick, 0, 0, 0, 0, 0, 0)); is("ilb0_hwstart", C00(ilb0_hwstart, 0, 0, 0, 0, 0, 0));
    for (m = i = 0; i < 800; i++) { m |= C00(ilb0_dmaon, 0, 0, 0, 0, 0, 0); m |= C00(ilb0_setloop, 0, 0, 0, 0, 0, 0) << 0; m |= C00(ilb0_tick, 0, 0, 0, 0, 0, 0); m |= C00(ilb0_hw, 0, 0, 0, 0, 0, 0); }
    is("ilb0_dmaon, setloop, tick or hw", m); is("ilb0_lend", C00(ilb0_lend, 2, 0, 0, 0, 0, 0)); is("ilb0_master", C00(ilb0_master, 40, 0, 0, 0, 0, 0)); is("ilb0_stop", C00(ilb0_stop, 0, 0, 0, 0, 0, 0)); is("ilb0_off", C00(ilb0_off, 0, 0, 0, 0, 0, 0));
end:
    if (!bad) fprintf(stderr, "registers kept\n");
    return bad;
}
