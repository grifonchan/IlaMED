/* IlaMED - sample editing operations test */
#include "sampleops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "chips/chippatch.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static void mk(Sample *s, uint32_t n)
{
    uint32_t i;
    memset(s, 0, sizeof(*s));
    s->data = (int16_t *)malloc(n * 2);
    for (i = 0; i < n; i++) s->data[i] = (int16_t)i;
    s->length = n; s->base_rate = 8000; s->bits = 16;
}

/* rms of a sine of hz after going from 44100 to rate, as a share of what it was */
static double after(double hz, uint32_t rate)
{
    Sample s; uint32_t i; double e = 0;
    mk(&s, 20000);
    s.base_rate = 44100;
    for (i = 0; i < s.length; i++) s.data[i] = (int16_t)(10000 * sin(6.283185307179586 * hz * i / 44100));
    if (!smp_resample(&s, rate)) return -1;
    for (i = s.length / 4; i < s.length * 3 / 4; i++) e += (double)s.data[i] * s.data[i];
    e = sqrt(e / (s.length / 2)) / 7071;
    free(s.data);
    return e;
}

/* lowering the rate: what does not fit is removed, not folded back; loops stay whole */
static void filter_test(void)
{
    Sample s; uint32_t i, len; double e = 0, worst = 0;
    ChipPatch p; int16_t *d;
    CHECK(fabs(after(1000, 22050) - 1) < 0.01 && fabs(after(1000, 11025) - 1) < 0.01 && fabs(after(1000, 16000) - 1) < 0.01, "low tones kept");
    CHECK(after(14100, 22050) < 0.005 && after(9000, 11025) < 0.005 && after(10000, 16000) < 0.005, "high tones removed");
    /* a looped sine of 100 frames a period: after the halving the loop goes on without a step */
    mk(&s, 1000); s.base_rate = 44100; s.loop_start = 200; s.loop_len = 800;
    for (i = 0; i < 1000; i++) s.data[i] = (int16_t)(10000 * sin(6.283185307179586 * i / 100));
    CHECK(smp_resample(&s, 22050) && s.loop_start == 100 && s.loop_len == 400, "loop halved");
    for (i = 100; i < s.length; i++) { double v = fabs(s.data[i] - 10000 * sin(6.283185307179586 * i / 50)); if (v > worst) worst = v; }
    CHECK(worst < 30, "loop end filtered with what the loop plays next");
    free(s.data);
    /* a chip sound: an OPL sine of 14080 Hz (MUL 15 on 938.7 Hz) must not come back at 7970 Hz */
    chippatch_default(&p, CHIP_YM3812);
    p.u.opl.con = 1; p.u.opl.fb = 0; p.u.opl.op[0].tl = 63;
    p.u.opl.op[1].mul = 15; p.u.opl.op[1].dr = 0; p.u.opl.op[1].sl = 0;
    d = chippatch_render(&p, 82, 22050, 400, 0, &len);
    for (i = 2000; d && i < len && i < 8000; i++) e += (double)d[i] * d[i];
    CHECK(d && sqrt(e / 6000) < 500, "chip render filtered");   /* 346: a weak tone the 44100 Hz render has too; 2200 unfiltered */
    free(d);
    e = 0; d = chippatch_render(&p, 82, 44100, 400, 0, &len);
    for (i = 2000; d && i < len && i < 8000; i++) e += (double)d[i] * d[i];
    CHECK(d && sqrt(e / 6000) > 1500, "the same sound at 44100 Hz");
    free(d);
}

int main(void)
{
    Sample s;
    SmpClip c = { 0, 0 };
    SmpUndo u;
    memset(&u, 0, sizeof(u));
    mk(&s, 100);
    s.loop_start = 50; s.loop_len = 40;
    CHECK(smp_cut(&s, 10, 20, &c) && s.length == 90 && c.len == 10 && c.data[0] == 10 && s.data[10] == 20, "cut");
    CHECK(s.loop_start == 40 && s.loop_len == 40, "loop moves after cut");
    CHECK(smp_insert(&s, 10, c.data, c.len) && s.length == 100 && s.data[15] == 15, "paste back");
    CHECK(s.loop_start == 50 && s.loop_len == 40, "loop moves after paste");
    smp_undo_save(&u, &s);
    CHECK(smp_reverse(&s, 0, 100) && s.data[0] == 99 && s.data[99] == 0, "reverse");
    CHECK(smp_undo_restore(&u, &s) && s.data[0] == 0, "undo");
    CHECK(smp_undo_restore(&u, &s) && s.data[0] == 99, "redo");
    smp_undo_restore(&u, &s);
    CHECK(smp_crop(&s, 20, 70) && s.length == 50 && s.data[0] == 20, "crop");
    CHECK(s.loop_start == 30 && s.loop_len == 20, "loop clipped by crop");
    CHECK(smp_normalize(&s, 0, s.length) && s.data[49] == 32767, "normalize");
    CHECK(smp_fade(&s, 0, s.length, 1) && s.data[0] == 0 && s.data[49] == 32767, "fade in");
    CHECK(smp_gain(&s, 0, s.length, 50) && s.data[49] == 16383, "gain 50%");
    CHECK(smp_resample(&s, 16000) && s.length == 100 && s.base_rate == 16000 && s.loop_start == 60, "resample x2");
    CHECK(smp_to_8bit(&s, 0) && s.bits == 8 && (s.data[50] & 0xff) == 0, "8-bit");
    CHECK(smp_silence(&s, 0, 10) && s.data[5] == 0, "silence");
    free(s.data); smp_clip_free(&c); smp_undo_free(&u);
    filter_test();
    {   /* automatic loop: a tone of 50 frames with an attack; the loop is whole periods and wraps without a jump */
        Sample t;
        uint32_t ls = 0, ll = 0, i;
        memset(&t, 0, sizeof t);
        t.length = 8000; t.base_rate = 22050;
        t.data = (int16_t *)malloc(t.length * 2);
        for (i = 0; i < t.length; i++) {
            double a = i < 1000 ? 1.0 + (1000.0 - i) / 500.0 : 1.0;      /* louder at first, then steady */
            double ph = 2 * 3.14159265358979 * (double)i / 50.0;
            t.data[i] = (int16_t)(9000 * a * (sin(ph) + 0.3 * sin(3 * ph)));
        }
        CHECK(smp_find_loop(&t, &ls, &ll), "find loop");
        CHECK(ll % 50 <= 1 || ll % 50 >= 49, "loop is whole periods");
        CHECK(ls >= 1000 && ll >= 1500, "loop in the steady part, long");
        CHECK(abs(t.data[ls + ll - 1] - t.data[ls - 1]) < 400, "seamless wrap");
        memset(t.data, 0, t.length * 2);
        CHECK(!smp_find_loop(&t, &ls, &ll), "no loop in silence");
        free(t.data);
    }
    printf(fails ? "sampleops: %d FAILURES\n" : "sampleops: all ok\n", fails);
    return fails != 0;
}
