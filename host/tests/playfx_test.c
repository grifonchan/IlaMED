/* IlaMED - player command checks against the OctaMED SoundStudio manual
 * (appendix A): 0FF1-0FF5, 0FFD, 20xx, 2FEx. License: GPL-2.0-or-later */
#include "player.h"
#include "fmt_mod.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } else printf("ok: %s\n", m); } while (0)

static Song *s;
static Mixer mx;
static Player pl;
static int16_t buf[2 * 64];

static void setup(void)
{
    static int16_t smp[40000];
    int i;
    if (s) song_free(s);
    s = song_new();
    song_set_tracks(s, 1);
    s->tpl = 6; s->bpm = 125; s->bpm_frac = 0;
    s->seq_len = 1; s->seq[0] = 0;
    for (i = 0; i < 40000; i++) smp[i] = (int16_t)((i % 200) * 100 - 10000);
    instr_set_sample(&s->instr[1], smp, 40000, 8287);
    s->instr[1].smp.loop_start = 0; s->instr[1].smp.loop_len = 40000;
    s->instr[1].volume = 64;
}

static void start(void)
{
    static int inited;
    if (inited) mixer_free(&mx);
    inited = 1;
    mixer_init(&mx, 44100, 64);
    player_init(&pl, s, &mx);
    player_start(&pl, PLAY_SONG, 0, 0, 0);
}

/* render until (row, tick) is being played */
static void run_to(int row, int tick)
{
    int guard = 100000;
    while (!(pl.row == row && pl.tick == tick) && guard--) player_render(&pl, buf, 16);
}

static Cell *cell(int row) { return block_cell(s->blocks[0], row, 0); }

int main(void)
{
    MixVoice *v = &mx.v[0];
    uint32_t pos, step;
    int i;

    /* 0FFD: new pitch, the sample is not replayed */
    setup();
    cell(0)->note = 13; cell(0)->instr = 1;                     /* C-2 */
    cell(2)->note = 16; cell(2)->cmd = 0x0F; cell(2)->arg = 0xFD; /* D#2 */
    start();
    run_to(1, 5); pos = v->pos; step = v->step;
    run_to(2, 1);
    CHECK(v->active && v->pos > pos, "0FFD keeps the sample position");
    CHECK(fabs((double)v->step / step - pow(2, 3 / 12.0)) < 0.002, "0FFD sets the pitch (3 semitones up)");

    /* 0FF4 / 0FF5: delay of 1/3 and 2/3 of a line (TPL 6: ticks 2 and 4) */
    setup();
    cell(0)->note = 13; cell(0)->instr = 1; cell(0)->cmd = 0x0F; cell(0)->arg = 0xF4;
    cell(1)->note = 13; cell(1)->instr = 1; cell(1)->cmd = 0x0F; cell(1)->arg = 0xF5;
    start();
    run_to(0, 1); CHECK(!v->active, "0FF4: silent on tick 1");
    run_to(0, 3); CHECK(v->active, "0FF4: playing on tick 3");
    run_to(1, 3); pos = v->pos;
    run_to(1, 5); CHECK(v->pos < pos, "0FF5: replayed on tick 4");

    /* 0FF1 = 1F03: retrigger every 3 ticks */
    setup();
    s->tpl = 12;
    cell(0)->note = 13; cell(0)->instr = 1; cell(0)->cmd = 0x0F; cell(0)->arg = 0xF1;
    start();
    run_to(0, 2); pos = v->pos;
    run_to(0, 4); CHECK(v->pos < pos, "0FF1: retrigger on tick 3 (TPL 12)");

    /* 20xx: relative offset, xx * 256 (signed) */
    setup();
    cell(0)->note = 13; cell(0)->instr = 1;
    cell(1)->cmd = 0x20; cell(1)->arg = 0x10;
    cell(2)->cmd = 0x20; cell(2)->arg = 0xF0;
    start();
    /* one tick of C-2 at 44.1 kHz is about 166 frames of the sample */
    run_to(0, 5); pos = v->pos;
    run_to(1, 1);
    CHECK(v->pos > pos + 4096 && v->pos < pos + 4096 + 400, "2010: 4096 bytes ahead");
    run_to(1, 5); pos = v->pos;
    run_to(2, 1);
    CHECK(v->pos + 4096 > pos && v->pos + 4096 < pos + 400, "20F0: 4096 bytes back");

    /* 2FE3: echo depth 1/16 (OctaMED: shift 7 - 3), the delay line is kept */
    setup();
    s->echo_type = 1; s->echo_depth = 1; s->echo_ms = 100;
    s->flags |= SONGF_MED_MIX;          /* an OctaMED Mix song: E3 = shift 4 */
    cell(0)->note = 13; cell(0)->instr = 1;
    cell(1)->cmd = 0x2F; cell(1)->arg = 0xE3;
    start();
    run_to(1, 1);
    CHECK(mx.echo_type == 1 && mx.echo_depth == 4, "2FE3 sets echo depth 1/16 (shift 4, as OctaMED)");

    /* "halve" (OctaMED 5-8 channel conversion): every sample at exactly half amplitude */
    setup();
    song_set_tracks(s, 6);
    for (i = 0; i < 6; i++) { block_cell(s->blocks[0], 0, i)->note = 13; block_cell(s->blocks[0], 0, i)->instr = 1; }
    start();
    run_to(0, 1);
#define AMP(k) (mx.v[k].lvol + mx.v[k].rvol)
    {
        int a0 = AMP(0), a3 = AMP(3);
        s->flags |= SONGF_MED_HALVE;
        run_to(1, 1);
        CHECK(AMP(0) * 2 == a0 && AMP(3) * 2 == a3 && mx.v[5].half, "halve: all tracks at half amplitude");
        s->flags &= ~SONGF_MED_HALVE;
        run_to(2, 1);
        CHECK(AMP(0) == a0 && !mx.v[5].half, "halve off: whole again");
    }

    /* mixer interpolation quality: a sine sample played slower (step 0.37) and an
     * almost-Nyquist one played faster (step 1.8, would alias) */
    {
        static int16_t sn[4096], hi[4096];
        static int16_t out[2 * 2048];
        const char *nm[4] = { "nearest", "linear", "cubic", "sinc" };
        double err[4], alias[4];
        int mode, i;
        for (i = 0; i < 4096; i++) {
            sn[i] = (int16_t)(16000 * sin(2 * M_PI * i * 0.2));
            hi[i] = (int16_t)(16000 * sin(2 * M_PI * i * 0.45));
        }
        for (mode = 0; mode < 4; mode++) {
            double e = 0, r = 0;
            mixer_free(&mx); mixer_init(&mx, 44100, 2048);
            mx.interp = mode; mx.master = 64; mx.gain = 100;
            mixer_play(&mx, 0, sn, 4095, 0, 4095, 0);
            mx.v[0].step = 24248;                         /* 0.37 */
            mixer_set_vol(&mx, 0, 64, 0);
            mixer_render(&mx, out, 2048);
            for (i = 64; i < 2048; i++) {                 /* (past the start transient) out = sample / 4 (centre pan: 1/2, master 64 gain 100: 1/2) */
                double ideal = 16000 * sin(2 * M_PI * (i * 24248 / 65536.0) * 0.2) / 4;
                e += (out[2 * i] - ideal) * (out[2 * i] - ideal); r += ideal * ideal;
            }
            err[mode] = 10 * log10(e / r);
            mixer_play(&mx, 0, hi, 4096, 0, 4096, 0);
            mx.v[0].step = 117965;                        /* 1.8: 0.81 cycles/frame, above Nyquist */
            mixer_render(&mx, out, 2048);
            e = 0;
            for (i = 0; i < 2048; i++) e += (double)out[2 * i] * out[2 * i];
            alias[mode] = 10 * log10(e / 2048 / (8000.0 * 8000 / 2) + 1e-12);
            printf("%-8s error %6.1f dB  alias %6.1f dB\n", nm[mode], err[mode], alias[mode]);
        }
        CHECK(err[3] < err[2] && err[2] < err[1] && err[1] < err[0], "interpolation error: sinc < cubic < linear < nearest");
        /* a short looped waveform (64 samples, one cycle): the taps across the loop point must wrap */
        {
            static int16_t cyc[64];
            double e = 0, r = 0;
            for (i = 0; i < 64; i++) cyc[i] = (int16_t)(16000 * sin(2 * M_PI * i / 64.0));
            mixer_free(&mx); mixer_init(&mx, 44100, 2048);
            mx.interp = MIX_INTERP_SINC; mx.master = 64; mx.gain = 100;
            mixer_play(&mx, 0, cyc, 64, 0, 64, 0);
            mx.v[0].step = 24248;
            mixer_set_vol(&mx, 0, 64, 0);
            mixer_render(&mx, out, 2048);
            for (i = 200; i < 2048; i++) {       /* after the first wrap: every later wrap counts */
                double ideal = 16000 * sin(2 * M_PI * (i * 24248 / 65536.0) / 64.0) / 4;
                e += (out[2 * i] - ideal) * (out[2 * i] - ideal); r += ideal * ideal;
            }
            printf("looped 64-sample cycle, sinc error %.1f dB\n", 10 * log10(e / r));
            CHECK(10 * log10(e / r) < -60, "sinc across loop wraps below -60 dB");
        }
        CHECK(err[3] < -60, "sinc error below -60 dB");
        CHECK(alias[3] < -30 && alias[3] < alias[1] - 20, "sinc removes aliasing (>= 30 dB, 20 dB better than linear)");
    }

    /* Stop and Continue: same row, and the tempo set by commands stays */
    {
        Player q;
        Cell *c;
        int r;
        static int16_t buf[2 * 512];
        Song *t = song_new();
        mixer_free(&mx); mixer_init(&mx, 44100, 2048);
        t->bpm = 125; t->tpl = 6;
        c = block_cell(t->blocks[0], 0, 0); c->cmd = 0x0F; c->arg = 90;
        c = block_cell(t->blocks[0], 0, 1); c->cmd = 0x09; c->arg = 3;
        c = block_cell(t->blocks[0], 20, 0); c->cmd = 0x0F; c->arg = 150;
        player_init(&q, t, &mx);
        CHECK(!player_continue(&q), "continue: nothing stopped yet");
        player_start(&q, PLAY_SONG, 0, 0, 0);
        while (q.row < 8) player_render(&q, buf, 256);
        r = q.row;
        player_stop(&q); player_stop(&q);
        CHECK(player_continue(&q) && q.mode == PLAY_SONG && q.row == r, "continue: same row and mode");
        CHECK(q.bpm == 90 && q.tpl == 3, "continue: keeps the tempo set before the stop");
        while (q.row < 24) player_render(&q, buf, 256);
        CHECK(q.bpm == 150, "continue: a later tempo command still applies");
        player_stop(&q);
        player_start(&q, PLAY_SONG, 0, 0, 0);
        CHECK(q.bpm == 90 && q.tpl == 3, "play from the start: the tempo of the first row");
        player_stop(&q);
        {
            int nb = song_add_block(t, 64);
            Cell *d;
            player_start(&q, PLAY_BLOCK, 0, nb, 0);
            while (q.row < 4) player_render(&q, buf, 256);
            CHECK(q.bpm == 90 && q.tpl == 3, "play block: the initial tempo");
            player_stop(&q);
            d = block_cell(t->blocks[nb], 2, 0); d->cmd = 0x0F; d->arg = 200;
            player_start(&q, PLAY_BLOCK, 0, nb, 0);
            while (q.row < 4) player_render(&q, buf, 256);
            CHECK(q.bpm == 200 && q.tpl == 3, "play block: a tempo command in the block changes it");
        }
        player_stop(&q);
        song_free(t);
    }

    /* MOD export at speed 1: 0FFD pitch changes become fine slides (tick 0),
     * the instrument is known across blocks and the mix gain is not lost */
    {
        Song *t = song_new();
        Instrument *in = &t->instr[1];
        ModExportOpts o;
        ModWarnings mw;
        IlaBuf out;
        int k, per, second, n;
        t->tpl = 1; t->tracks = 4; t->mix_gain = 400;
        in->type = INST_SAMPLE; in->volume = 10;
        in->smp.length = 1000; in->smp.bits = 16; in->smp.base_rate = 8287;
        in->smp.data = (int16_t *)calloc(1000, 2);
        for (k = 0; k < 1000; k++) in->smp.data[k] = (int16_t)((k & 31) < 16 ? 4000 : -4000);
        if (!t->num_blocks) song_add_block(t, 64);
        second = song_add_block(t, 64);
        t->seq[0] = 0; t->seq[1] = (uint8_t)second; t->seq_len = 2;
        { Cell *c = block_cell(t->blocks[0], 1, 0); c->note = 13; c->instr = 1; }
        /* next block: the held note a quarter tone up, no instrument number */
        { Cell *c = block_cell(t->blocks[second], 0, 0); c->note = 13; c->cmd = 0x0F; c->arg = 0xFD; c->cmd2 = 0x15; c->arg2 = 4; }
        modexp_default_opts(&o, t);
        CHECK(mod_export_mem(t, &o, &out, &mw), "mod export, speed 1");
        n = 1084 + (1 * 64) * 4 * 4;         /* row 0 of the second pattern */
        per = ((out.data[1084 + 16] & 15) << 8) | out.data[1084 + 17];
        CHECK(per == 428, "mod export: the note's period");
        {
            int p = per, r;
            for (r = 0; r < 8; r++) {
                const uint8_t *e = out.data + n + r * 16;
                CHECK(!(e[0] & 15) && !e[1], "mod export: pitch change does not replay the note");
                if ((e[2] & 15) == 0xE && (e[3] >> 4) == 1) p -= e[3] & 15;
            }
            /* 428 * 2^(-4/96) = 415.8 */
            CHECK(p == 416, "mod export: fine slides reach the new pitch");
        }
        {
            int m = 0, q;
            for (q = (int)out.size - 1000; q < (int)out.size; q++) if (abs((int8_t)out.data[q]) > m) m = abs((int8_t)out.data[q]);
            CHECK(m >= 60, "mod export: the mix gain raises the level");   /* 4000 x 4 */
        }
        buf_free(&out);
        song_free(t);
    }

    /* MOD export: a position jump follows the split of long blocks into patterns,
     * and an instrument wider than three octaves becomes two samples */
    {
        Song *t = song_new();
        Instrument *in = &t->instr[1];
        ModExportOpts o;
        ModWarnings mw;
        IlaBuf out;
        int nb, k, found = -1, a, b2;
        t->tracks = 4;
        in->type = INST_SAMPLE; in->volume = 40;
        in->smp.length = 2000; in->smp.bits = 8; in->smp.base_rate = 8287;
        in->smp.data = (int16_t *)calloc(2000, 2);
        if (!t->num_blocks) song_add_block(t, 64);
        block_resize(t->blocks[0], 128);
        nb = song_add_block(t, 32);
        t->seq[0] = 0; t->seq[1] = (uint16_t)nb; t->seq_len = 2;
        { Cell *c = block_cell(t->blocks[0], 0, 0); c->note = 5; c->instr = 1; }
        { Cell *c = block_cell(t->blocks[0], 4, 0); c->note = 60; c->instr = 1; }
        { Cell *c = block_cell(t->blocks[nb], 31, 1); c->cmd = 0x0B; c->arg = 1; }
        modexp_default_opts(&o, t);
        CHECK(mod_export_mem(t, &o, &out, &mw), "mod export, jump and wide instrument");
        for (k = 0; k < 64 * 4; k++) {          /* third pattern = the second block */
            const uint8_t *e = out.data + 1084 + 2 * 64 * 16 + k * 4;
            if ((e[2] & 15) == 0xB) found = e[3];
        }
        CHECK(found == 2, "mod export: 0B points at the pattern order of the block");
        a = out.data[1084 + 2] >> 4; b2 = out.data[1084 + 4 * 16 + 2] >> 4;
        CHECK(a && b2 && a != b2, "mod export: the high note uses a second sample");
        CHECK(block_cell(t->blocks[0], 4, 0)->instr == 1 && t->instr[255].type == INST_EMPTY, "mod export: the song is left as it was");
        buf_free(&out);
        song_free(t);
    }

    /* a chip instrument transposed below C-1 keeps going down; a sample stops at C-1 */
    {
        Song *t = song_new();
        Instrument *in = &t->instr[1];
        Player q;
        static int16_t buf[2048];
        int type, per[2];
        in->volume = 64; in->transpose = -24;
        in->smp.length = 1000; in->smp.bits = 16; in->smp.base_rate = 8363;
        in->smp.data = (int16_t *)calloc(1000, 2);
        if (!t->num_blocks) song_add_block(t, 64);
        { Cell *c = block_cell(t->blocks[0], 0, 0); c->note = 13; c->instr = 1; }
        for (type = 0; type < 2; type++) {
            in->type = type ? INST_CHIP : INST_SAMPLE;
            player_init(&q, t, &mx);
            player_start(&q, PLAY_SONG, 0, 0, 0);
            player_render(&q, buf, 256);
            per[type] = q.t[0].period;
            player_stop(&q);
        }
        CHECK(per[0] == player_note_period(1, 0), "sample: notes stop at C-1");
        CHECK(per[1] == player_note_period(1, 0) * 2, "chip instrument: an octave below C-1");
        song_free(t);
    }

    song_free(s);
    mixer_free(&mx);
    printf(fails ? "playfx: %d FAILURES\n" : "playfx: all ok\n", fails);
    return fails != 0;
}
