/* IlaMED - player command checks against the OctaMED SoundStudio manual
 * (appendix A): 0FF1-0FF5, 0FFD, 20xx, 2FEx. License: GPL-2.0-or-later */
#include "player.h"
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

    /* 2FE3: echo depth 3 (12.5%), the delay line is kept */
    setup();
    s->echo_type = 1; s->echo_depth = 1; s->echo_ms = 100;
    cell(0)->note = 13; cell(0)->instr = 1;
    cell(1)->cmd = 0x2F; cell(1)->arg = 0xE3;
    start();
    run_to(1, 1);
    CHECK(mx.echo_type == 1 && mx.echo_depth == 3, "2FE3 sets echo depth 3");

    song_free(s);
    mixer_free(&mx);
    printf(fails ? "playfx: %d FAILURES\n" : "playfx: all ok\n", fails);
    return fails != 0;
}
