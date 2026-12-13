/* ProTracker's E5x, E6x, E9x, ECx, EDx, EEx and tempos over 240 in the game player: random songs, the state of the voices at
 * every tick against the editor's player. ptcmd_test [first seed] [songs] [file.ilb: writes the first one, for the assembler checks] */
#include "song.h"
#include "player.h"
#include "mixer.h"
#include "fmt_mod.h"
#include "fmt_bake.h"
#include "../../player/ilb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TICKS = 6000 };
typedef struct { int tick, row, per[4], vol[4], ins[4]; uint32_t bpm; } St;
static St ed[TICKS + 1];
static int ned;
static Player pl;
static Mixer mx;

static void hook(void *ud, int tick, int row)
{
    int t;
    (void)ud;
    if (ned) for (t = 0; t < 4; t++) {       /* what the tick before left */
        const PlayTrack *k = &pl.t[t];
        int v = k->vol + k->trem_out;
        ed[ned - 1].per[t] = k->period; ed[ned - 1].vol[t] = v < 0 ? 0 : v > 64 ? 64 : v; ed[ned - 1].ins[t] = k->instr;
        ed[ned - 1].bpm = (uint32_t)pl.bpm;
    }
    if (ned <= TICKS - 1) { ed[ned].tick = tick; ed[ned].row = row; ned++; }
}

static unsigned seed;
static int rnd(int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) % (unsigned)n); }

static Song *make(int nsong)
{
    Song *s = song_new();
    int i, j, b, r, t;
    seed = (unsigned)nsong * 7919u + 1u;
    song_set_tracks(s, 4);
    for (i = 1; i <= 4; i++) {
        Instrument *in = &s->instr[i];
        int16_t d[4000];
        int len = 500 * i + 900;
        for (j = 0; j < len; j++) d[j] = (int16_t)((j * (2 * i + 1) % 64 - 32) * 400);
        instr_set_sample(in, d, (uint32_t)len, 8287);
        if (i & 1) { in->smp.loop_start = 100; in->smp.loop_len = 400; }
        if (i == 3) { in->hold = 7; in->decay = 2; }
        in->volume = (uint8_t)(20 + 10 * i); in->finetune = (int8_t)(i == 2 ? 3 : i == 4 ? -5 : 0);
    }
    s->tpl = 3 + rnd(6); s->bpm = 125;
    while (s->num_blocks < 4) song_add_block(s, 64);
    for (b = 0; b < 4; b++) {
        Block *bl = s->blocks[b];
        block_resize(bl, 64);
        for (r = 0; r < 64; r++) for (t = 0; t < 4; t++) {
            Cell *c = block_cell(bl, r, t);
            if (rnd(3) == 0) { c->note = (uint8_t)(13 + rnd(24)); c->instr = (uint8_t)(1 + rnd(4)); if (rnd(8) == 0) c->instr = 0; }
            else if (nsong % 2 && rnd(12) == 0) c->instr = (uint8_t)(1 + rnd(4));          /* alone: its volume, and it sustains a hold */
            if (rnd(3) == 0) switch (rnd(11)) {
                case 0: case 1: case 2: c->cmd = 0x1F; c->arg = (uint8_t)((1 + rnd(9)) << 4); break;
                case 3: c->cmd = 0x1F; c->arg = (uint8_t)(rnd(5) << 4 | (1 + rnd(4))); break;
                case 4: c->cmd = 0x1E; c->arg = (uint8_t)(1 + rnd(3)); break;
                case 5: if (c->note) { c->cmd = 0x15; c->arg = (uint8_t)(rnd(16) - 8); } break;
                case 6: c->cmd = 0x18; c->arg = (uint8_t)rnd(3); break;
                case 7: c->cmd = 0x19; c->arg = (uint8_t)rnd(12); break;      /* past the end of some */
                case 8: c->cmd = 0x1A; c->arg = (uint8_t)rnd(5); break;
                case 9: c->cmd = 0x2B; c->arg = (uint8_t)rnd(15); break;
                case 10: c->cmd = 0x0C; c->arg = (uint8_t)rnd(65); break;
            }
        }
        for (r = 0; r < 64; r++) for (t = 0; t < 4; t++) {       /* the volume column, the second effect */
            Cell *c = block_cell(bl, r, t);
            if (rnd(5) == 0) c->vol = (uint8_t)(1 + rnd(65));
            if (rnd(6) == 0) switch (rnd(4)) {
                case 0: if (c->cmd != 0x1F) { c->cmd2 = 0x1F; c->arg2 = (uint8_t)((1 + rnd(6)) << 4); } break;
                case 1: c->cmd2 = 0x1B; c->arg2 = (uint8_t)rnd(6); break;
                case 2: c->cmd2 = 0x0A; c->arg2 = (uint8_t)(rnd(2) ? 2 : 0x20); break;
                case 3: c->cmd2 = 0x01; c->arg2 = (uint8_t)rnd(3); break;
            }
        }
        for (t = 0; t < 2; t++) {           /* two loops, one in the other or across it */
            int a = rnd(20) + t * 5, z = a + 1 + rnd(20);
            Cell *c = block_cell(bl, a, t);
            for (j = 0; j < 4; j++) { if (block_cell(bl, a, j)->cmd == 0x1E) block_cell(bl, a, j)->cmd = block_cell(bl, a, j)->arg = 0; if (block_cell(bl, z, j)->cmd == 0x1E) block_cell(bl, z, j)->cmd = block_cell(bl, z, j)->arg = 0; }
            c->cmd = 0x16; c->arg = 0;
            c = block_cell(bl, z, t); c->cmd = 0x16; c->arg = (uint8_t)(1 + rnd(3));
        }
        if (b & 1) { Cell *c = block_cell(bl, 50 + rnd(10), 3); c->cmd = 0x1D; c->arg = (uint8_t)(b == 1 ? 30 : 0); }   /* into the middle of the next, after its loops' starts */
    }
    for (t = 0; t < 4; t++) {                /* the first row: every voice has a note (before one, the two players differ, in silence) */
        Cell *c = block_cell(s->blocks[0], 0, t);
        c->note = (uint8_t)(20 + t); c->instr = (uint8_t)(1 + t); if (c->cmd != 0x16) c->cmd = c->arg = 0; c->cmd2 = c->arg2 = c->vol = 0;
    }
    /* block 2 is entered at row 30 and leaves its loops behind */
    { Block *bl = s->blocks[2]; for (r = 0; r < 64; r++) for (t = 0; t < 4; t++) { Cell *c = block_cell(bl, r, t); if (c->cmd == 0x16) c->cmd = c->arg = 0; } }
    { Cell *c = block_cell(s->blocks[2], 10, 2), *e = block_cell(s->blocks[2], 14, 2); int k; for (k = 0; k < 4; k++) { if (block_cell(s->blocks[2], 14, k)->cmd == 0x1E) block_cell(s->blocks[2], 14, k)->cmd = 0; } c->cmd = 0x16; c->arg = 0; e->cmd = 0x16; e->arg = 2; }
    for (i = 0; i < 5; i++) s->seq[i] = (uint16_t)(i % 4);
    s->seq_len = 5;
    /* odd songs: instruments alone, which sustain a hold, and no repeated rows: across one the hold may differ by a step (the
     * editor looks at the row below, the player at the row that really comes next) */
    if (nsong % 2) for (b = 0; b < 4; b++) for (r = 0; r < 64; r++) for (t = 0; t < 4; t++) {
        Cell *c = block_cell(s->blocks[b], r, t);
        if (c->cmd == 0x16 || c->cmd == 0x1E) c->cmd = c->arg = 0;
    }
    return s;
}

int main(int argc, char **argv)
{
    int first = argc > 1 ? atoi(argv[1]) : 1, n = argc > 2 ? atoi(argv[2]) : 40, q, fails = 0;
    static int16_t out[4096 * 2];
    static Ilb p;
    for (q = first; q < first + n; q++) {
        Song *s = make(q);
        uint8_t *img = NULL;
        uint32_t size = 0;
        char rep[1500];
        int i, t, bad = 0;
        if (!bake_project(s, &img, &size, rep, sizeof rep) || strstr(rep, "left out (") || strstr(rep, "land on")) { printf("FAIL: seed %d, bake: %s\n", q, rep); return 1; }
        if (argc > 3 && q == first) { FILE *f = fopen(argv[3], "wb"); if (f) { fwrite(img, 1, size, f); fclose(f); } printf("%s", rep); }
        mixer_init(&mx, 44100, 4096); player_init(&pl, s, &mx);
        ned = 0; pl.tick_hook = hook;
        player_start(&pl, PLAY_SONG, 0, 0, 0);
        while (ned < TICKS && pl.mode != PLAY_STOP) player_render(&pl, out, 4096);
        if (!ilb_open(&p, img, size) || !ilb_start(&p, 0, 1, 0)) { printf("FAIL: seed %d: not playable\n", q); return 1; }
        for (i = 0; i < ned - 1 && !bad; i++) {
            if ((int)p.tick != ed[i].tick) { printf("FAIL: seed %d, tick %d: the editor is at tick %d of row %d, the player at tick %d\n", q, i, ed[i].tick, ed[i].row, p.tick); bad = 1; break; }
            ilb_tick(&p);
            for (t = 0; t < 4; t++) {
                int d = (ed[i].per[t] + 8) / 16 - (int)p.v[t].base;
                if (d < -2 || d > 2 || ed[i].vol[t] != p.v[t].vout || ed[i].ins[t] != p.v[t].inst || ed[i].bpm != p.bpm) {
                    printf("FAIL: seed %d, tick %d (row %d, tick %d), track %d: editor period %d vol %d ins %d bpm %u, player %d %d %d %u\n", q, i, ed[i].row, ed[i].tick, t,
                           (ed[i].per[t] + 8) / 16, ed[i].vol[t], ed[i].ins[t], (unsigned)ed[i].bpm, (int)p.v[t].base, (int)p.v[t].vout, p.v[t].inst, p.bpm);
                    bad = 1; break;
                }
            }
        }
        fails += bad;
        free(img); mixer_free(&mx); song_free(s);
    }
    {   /* loops that lean on another pattern, or are left by a jump, are said; a plain one is not */
        int k;
        for (k = 0; k < 4; k++) {
            Song *s = song_new();
            uint8_t *img = NULL; uint32_t size; char rep[1500]; Cell *c;
            int16_t d[64] = { 0, 9000, -9000 };
            song_set_tracks(s, 4); instr_set_sample(&s->instr[1], d, 64, 8287);
            while (s->num_blocks < 2) song_add_block(s, 64);
            s->seq[0] = 0; s->seq[1] = 1; s->seq_len = 2;
            c = block_cell(s->blocks[0], 0, 0); c->note = 13; c->instr = 1;
            c = block_cell(s->blocks[1], 8, 1); c->cmd = 0x16; c = block_cell(s->blocks[1], 12, 1); c->cmd = 0x16; c->arg = 2;
            if (k == 1) { c = block_cell(s->blocks[0], 20, 1); c->cmd = 0x16; c->arg = 1; }
            if (k == 2) { c = block_cell(s->blocks[0], 20, 2); c->cmd = 0x1D; c->arg = 10; }
            if (k == 3) { c = block_cell(s->blocks[1], 10, 2); c->cmd = 0x16; c = block_cell(s->blocks[1], 30, 2); c->cmd = 0x16; c->arg = 2; c = block_cell(s->blocks[1], 11, 1); c->cmd2 = 0x1D; }
            if (!bake_project(s, &img, &size, rep, sizeof rep) || (strstr(rep, "pattern loops start in another") != NULL) != (k == 1 || k == 2)) { printf("FAIL: loops case %d: %s\n", k, rep); fails++; }
            free(img); song_free(s);
        }
    }
    printf("ptcmd: %d songs, %d wrong\n", n, fails);
    return fails != 0;
}
