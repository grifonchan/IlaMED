/* IlaMED - the baked game music: converter (core/fmt_bake.c) and the C player (player/ilb.c) */
#include "song.h"
#include "fmt_bake.h"
#include "../../player/ilb.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static void sample(Instrument *in, int seed, int len)
{
    int16_t *d = (int16_t *)malloc((size_t)len * 2);
    int i;
    for (i = 0; i < len; i++) d[i] = (int16_t)(((i * seed) % 64 - 32) * 400);
    instr_clear(in);
    instr_set_sample(in, d, (uint32_t)len, 8287);
    in->smp.loop_start = 0; in->smp.loop_len = (uint32_t)len;
    free(d);
}

static void put(Song *s, int row, int track, int note, int instr, int cmd, int arg)
{
    Cell *c = block_cell(s->blocks[0], row, track);
    c->note = (uint8_t)note, c->instr = (uint8_t)instr; c->cmd = (uint8_t)cmd; c->arg = (uint8_t)arg;
}

static uint32_t energy(const int16_t *o, uint32_t n)
{
    uint64_t e = 0; uint32_t i;
    for (i = 0; i < n; i++) e += (uint64_t)((int32_t)o[i] * o[i]) >> 8;
    return (uint32_t)(e > 0xFFFFFFFFu ? 0xFFFFFFFFu : e);
}

int main(int argc, char **argv)
{
    Song *a = song_new(), *b = song_new();
    uint8_t *img = NULL;
    uint32_t size = 0, i;
    char rep[1024] = "";
    static Ilb p;
    static int16_t pcm[44100 * 2];
    uint32_t e0;

    song_set_tracks(a, 4);
    sample(&a->instr[1], 3, 400); sample(&a->instr[2], 5, 400);
    a->instr[3] = a->instr[2];                     /* a copy: the same sound under another number */
    a->instr[3].smp.data = (int16_t *)malloc(400 * 2); memcpy(a->instr[3].smp.data, a->instr[2].smp.data, 800);
    a->bpm = 250; a->tpl = 6;
    block_resize(a->blocks[0], 16);
    put(a, 0, 0, 25, 1, 0x0C, 40); put(a, 4, 1, 30, 3, 0, 0); put(a, 8, 2, 30, 2, 0x08, 0x21); put(a, 12, 0, 0x80, 0, 0, 0);
    put(a, 2, 3, 20, 1, 0x1F, 0x03);
    put(a, 5, 1, 0, 0, 0x30, 1);                    /* an effect the player does not have */
    song_set_tracks(b, 8);
    sample(&b->instr[1], 9, 200);
    put(b, 0, 7, 40, 1, 0, 0); put(b, 0, 6, 40, 1, 0x2E, 0x10);
    CHECK(song_merge(a, b) >= 0, "merge a second song");
    CHECK(song_count(a) == 2, "two songs");

    CHECK(bake_project(a, &img, &size, rep, sizeof rep), "bake");
    CHECK(strstr(rep, "30 x1") != NULL, "the report names the dropped effect");
    CHECK(strstr(rep, "1 shared") != NULL, "the identical instruments share their sample data");
    CHECK(ilb_open(&p, img, size) == 2, "the player opens the file");
    CHECK(img[5] == 0, "8 tracks in one song: no Paula flag");
    CHECK(!ilb_open(&p, img, 20) && !ilb_open(&p, img, size / 2), "a truncated file is refused");

    CHECK(ilb_open(&p, img, size) == 2, "opens again");
    CHECK(ilb_start(&p, 0, 1, 44100), "start song 0");
    ilb_mix(&p, pcm, 44100);
    e0 = energy(pcm, 44100 * 2);
    CHECK(e0 > 100000, "song 0 makes sound");
    CHECK(p.loops >= 1, "the song looped after one second (16 rows at 250 BPM / 6)");
    CHECK(ilb_start(&p, 1, 0, 44100), "start song 1");
    ilb_mix(&p, pcm, 4410);
    CHECK(energy(pcm, 4410 * 2) > 1000, "song 1 makes sound");
    CHECK(!ilb_start(&p, 2, 0, 44100), "no song 2");
    for (i = 0; i < 20; i++) ilb_tick(&p);          /* the tick alone (the Paula way) does not need a rate */
    CHECK(ilb_tick_hz100(&p) == 5000, "125 BPM = 50 ticks per second");   /* song 1 keeps the default tempo */

    free(img);

    /* fidelity details: BPM fraction, mix gain, 15xx fine tune, 0FFD, echo */
    {
        Song *c = song_new();
        uint8_t *im2 = NULL; uint32_t sz2 = 0;
        static Ilb q;
        static int16_t o1[22050 * 2], o2[22050 * 2];
        uint32_t k;
        song_set_tracks(c, 4);
        sample(&c->instr[1], 3, 400);
        block_resize(c->blocks[0], 16);
        c->bpm = 143; c->bpm_frac = 99;
        put(c, 0, 0, 25, 1, 0, 0);
        CHECK(bake_project(c, &im2, &sz2, rep, sizeof rep) && ilb_open(&q, im2, sz2) && ilb_start(&q, 0, 1, 44100), "bake a fractional tempo");
        CHECK(ilb_tick_hz100(&q) == (14399u * 2) / 5, "the BPM fraction is kept (143.99)");
        ilb_mix(&q, o1, 22050);
        free(im2);
        c->mix_gain = 200; c->bpm_frac = 0;
        CHECK(bake_project(c, &im2, &sz2, rep, sizeof rep) && ilb_open(&q, im2, sz2) && ilb_start(&q, 0, 1, 44100), "bake a gain of 200%");
        ilb_mix(&q, o2, 22050);
        { uint32_t e1 = energy(o1, 22050 * 2), e2 = energy(o2, 22050 * 2);
          CHECK(e2 > e1 * 3 && e2 < e1 * 5, "a mix gain of 200% makes the song twice as loud (four times the energy)"); }
        free(im2);
        /* 15xx: the period changes by the fine tune; 0FFD: the pitch changes, the sample is not struck again */
        c->mix_gain = 100;
        put(c, 4, 0, 25, 0, 0x15, 0xF8);                         /* -8 = one semitone down in period terms: higher pitch */
        put(c, 8, 0, 25, 0, 0x0F, 0xFD);
        CHECK(bake_project(c, &im2, &sz2, rep, sizeof rep) && strstr(rep, "15 x") == NULL && strstr(rep, "0F x") == NULL, "15xx and 0FFD are not dropped");
        CHECK(ilb_open(&q, im2, sz2) && ilb_start(&q, 0, 0, 0), "start without a mixer");
        {
            int32_t p0, p4;
            ilb_tick(&q);
            p0 = q.v[0].period;
            for (k = 1; k < 25; k++) ilb_tick(&q);              /* tick 24 = row 4 (6 ticks a line) */
            p4 = q.v[0].period;
            CHECK(p0 > 100 && p4 > p0 && (double)p4 / p0 > 1.055 && (double)p4 / p0 < 1.064, "15F8: the period is 2^(8/96) longer (one semitone lower)");
            q.v[0].trig = 0;
            for (k = 25; k < 49; k++) ilb_tick(&q);             /* tick 48 = row 8: 0FFD */
            CHECK(q.v[0].trig == 0 && q.v[0].period == p0, "0FFD: the pitch is the note's, the sample is not struck again");
        }
        free(im2);
        /* echo: the delay line comes from the caller; without it the song plays dry */
        c->echo_type = 1; c->echo_depth = 1; c->echo_ms = 100;
        CHECK(bake_project(c, &im2, &sz2, rep, sizeof rep) && ilb_open(&q, im2, sz2), "bake an echo");
        CHECK(ilb_echo_frames(&q, 0, 44100) == 4410, "100 ms at 44100 Hz = 4410 frames");
        CHECK(ilb_start(&q, 0, 1, 44100), "start dry");
        ilb_mix(&q, o1, 22050);
        { static int32_t line[4410 * 2]; ilb_set_echo_buffer(&q, line, 4410);
          CHECK(ilb_start(&q, 0, 1, 44100) && q.echo_on, "start with the delay line");
          ilb_mix(&q, o2, 22050);
          CHECK(memcmp(o1, o2, sizeof o1) != 0 && energy(o2, 22050 * 2) > energy(o1, 22050 * 2), "the echo adds to the sound"); }
        free(im2);
        song_free(c);
    }
    {   /* tremolo 07 and the fine vibrato 14; the file (8 tracks) is also what the assembler players are checked on */
        Song *c = song_new();
        uint8_t *im = NULL; uint32_t sz = 0, seen14 = 0;
        static Ilb q;
        int k, r, t;
        song_set_tracks(c, 8);
        sample(&c->instr[1], 3, 400); sample(&c->instr[2], 5, 260);
        block_resize(c->blocks[0], 32);
        put(c, 0, 0, 13, 1, 0x07, 0x48); c->blocks[0]->cells[0].cmd2 = 0x0C; c->blocks[0]->cells[0].arg2 = 40;
        put(c, 1, 0, 0, 0, 0x07, 0);
        put(c, 0, 1, 25, 1, 0x14, 0x82); put(c, 1, 1, 0, 0, 0x14, 0);
        for (r = 0; r < 32; r++)
            for (t = 2; t < 8; t++) {
                int x = r * 7 + t * 13;
                if (r % (t + 3) == 0) put(c, r, t, 13 + x % 30, 1 + (x & 1), 0x07, (x * 5) & 0xFF);
                else put(c, r, t, 0, 0, t & 1 ? 0x07 : 0x14, r & 1 ? 0 : (x * 11) & 0xFF);
                { Cell *e = block_cell(c->blocks[0], r, t); if (x % 5 == 1) { e->cmd2 = 0x0D; e->arg2 = (uint8_t)(x & 1 ? 0x30 : 0x02); } if (x % 5 == 2) { e->cmd2 = 0x04; e->arg2 = (uint8_t)x; } }
            }
        CHECK(bake_project(c, &im, &sz, rep, sizeof rep) && !strstr(rep, "07 x"), "07 is not dropped");
        CHECK(ilb_open(&q, im, sz) && ilb_start(&q, 0, 1, 0), "start the tremolo song");
        {
            static const int want[12] = { 40, 40, 52, 62, 64, 64, 40, 64, 62, 52, 40, 28 };
            for (k = 0; k < 12; k++) {
                ilb_tick(&q);
                CHECK(q.v[0].vout == want[k] && q.v[0].vol == 40, "0748: the volume goes 40 + sine * 8 / 64, held at 64, the note's own stays 40");
                if (q.v[1].period != q.v[1].base) seen14 = 1;
            }
            CHECK(seen14, "1482: the period moves");
        }
        if (argc > 1) { FILE *f = fopen(argv[1], "wb"); CHECK(f && fwrite(im, 1, sz, f) == sz, "write the file for the assembler checks"); if (f) fclose(f); }
        free(im);
        for (k = 1; k <= 3 && argc > 2; k++) {       /* with an echo of each kind, the stereo separation, a high level and some tracks dry */
            char name[512]; FILE *f;
            c->echo_type = (uint8_t)k; c->echo_depth = 2; c->echo_ms = 90; c->echo_level = 70; c->echo_fb = -40;
            for (t = 0; t < 8; t++) c->echo_fir[t] = (int8_t)(60 - t * 13);
            c->mix_gain = (uint16_t)(k == 1 ? 100 : 350); c->med_sep = (int8_t)(k == 1 ? 3 : -2);
            for (t = 0; t < 8; t++) { c->track[t].pan = (int8_t)(t * 4 - 13); c->track[t].no_echo = (uint8_t)(t & 1); }
            CHECK(bake_project(c, &im, &sz, rep, sizeof rep), "bake the echo songs");
            snprintf(name, sizeof name, "%s%d.ilb", argv[2], k);
            f = fopen(name, "wb"); CHECK(f && fwrite(im, 1, sz, f) == sz, "write an echo song"); if (f) fclose(f);
            free(im);
        }
        song_free(c);
    }
    {   /* the mixer that interpolates: a slow sine is a sine again, at the same level; asked for, not by itself */
        Song *c = song_new();
        uint8_t *im = NULL; uint32_t sz = 0;
        static Ilb q;
        static int16_t o[2][22050 * 2];
        int16_t d[32];
        double e[2];
        int k, i;
        song_set_tracks(c, 4);
        for (i = 0; i < 32; i++) d[i] = (int16_t)(30000 * sin(i * 6.283185307 / 32));
        instr_clear(&c->instr[1]); instr_set_sample(&c->instr[1], d, 32, 8287);
        c->instr[1].smp.loop_start = 0; c->instr[1].smp.loop_len = 32;
        put(c, 0, 0, 13, 1, 0, 0);
        CHECK(bake_project(c, &im, &sz, rep, sizeof rep) && ilb_open(&q, im, sz), "bake a sine");
        for (k = 0; k < 2; k++) {
            uint32_t pos, frac;
            double g = 0, n = 0;
            CHECK(ilb_start(&q, 0, 1, 44100) && !q.linear == !k, "ilb_start keeps the choice");
            ilb_mix(&q, o[k], 512);
            CHECK(q.v[0].smp != 0, "the sine plays");
            for (i = 0, pos = frac = 0; i < 512; i++) {      /* against the exact one, at the same places */
                double x = sin((pos + frac / 65536.0) * 6.283185307 / 32), y = o[k][i * 2];
                g += x * y; n += x * x;
                frac += q.v[0].step; pos = (pos + (frac >> 16)) & 31; frac &= 0xFFFF;
            }
            g /= n;
            for (i = 0, e[k] = 0, pos = frac = 0; i < 512; i++) {
                double x = g * sin((pos + frac / 65536.0) * 6.283185307 / 32) - o[k][i * 2];
                e[k] += x * x;
                frac += q.v[0].step; pos = (pos + (frac >> 16)) & 31; frac &= 0xFFFF;
            }
            e[k] = sqrt(e[k] / n) / g;
            ilb_set_linear(&q, 1);
        }
        printf("noise of a 32-byte sine: %.1f dB, %.1f dB with interpolation\n", 20 * log10(e[0]), 20 * log10(e[1]));
        CHECK(e[1] * 8 < e[0], "the interpolation takes away at least 18 dB of noise");
        CHECK(ilb_open(&q, im, sz) && !q.linear, "ilb_open sets the plain mixer");
        free(im); song_free(c);
    }
    song_free(a); song_free(b);
    if (!fails) printf("ilb: ok\n");
    return fails ? 1 : 0;
}
