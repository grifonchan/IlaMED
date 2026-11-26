/* IlaMED - sample editing operations test */
#include "sampleops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    printf(fails ? "sampleops: %d FAILURES\n" : "sampleops: all ok\n", fails);
    return fails != 0;
}
