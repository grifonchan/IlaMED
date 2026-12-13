/* The MOD export with one row per tick (core/fmt_modtick.c): more than 31 sounds, each of a level of its own, at many
 * volumes: every note of the MOD must sound at its instrument's level times its volume. */
#include "song.h"
#include "fmt_mod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
enum { INS = 45, LEN = 5000 };
static int level(int i) { return 12 + 2 * i; }

static Song *make(void)
{
    Song *s = song_new();
    int i, j, r, c, q, n = 0;
    s->tpl = 3; s->tracks = 4; s->bpm = 130;
    for (i = 1; i <= INS; i++) {
        Instrument *in = &s->instr[i];
        in->type = INST_SAMPLE; in->volume = 64;
        in->smp.length = LEN; in->smp.bits = 16; in->smp.base_rate = 8287;
        in->smp.data = (int16_t *)malloc(LEN * 2);
        for (j = 0; j < LEN; j++) in->smp.data[j] = (int16_t)(level(i) * 256);
        if (i & 1) { in->smp.loop_start = 1000; in->smp.loop_len = 600; }
    }
    if (!s->num_blocks) song_add_block(s, 64);
    if (s->num_blocks < 2) song_add_block(s, 64);
    s->seq[0] = 0; s->seq[1] = 1; s->seq_len = 2;
    for (q = 0; q < 2; q++) for (r = 0; r < 64; r++) for (c = 0; c < 4; c++) if ((r + c) % 3 == 0) {
        Cell *e = block_cell(s->blocks[q], r, c);
        e->instr = (uint8_t)(1 + n * 7 % INS); e->note = (uint8_t)(20 + n * 5 % 18); e->vol = (uint8_t)(1 + 8 + n * 11 % 56); n++;
    }
    /* back to the second block for ever */
    { Cell *e = block_cell(s->blocks[1], 63, 3); e->cmd = 0x0B; e->arg = 1; }
    return s;
}

int main(void)
{
    static const int tab[36] = { 856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113 };
    Song *s = make(), *m;
    ModExportOpts o;
    ModWarnings w;
    IlaBuf b;
    char err[128], q[200];
    modexp_default_opts(&o, s);
    o.format = MODEXP_TICK;
    CHECK(modexp_lost(s, &o, q, sizeof q) == 0, "this format loses nothing");
    CHECK(mod_export_mem(s, &o, &b, &w), "export");
    if (b.data) {
        const uint8_t *d = b.data;
        int npat = d[950], i, c, q, r, bad = 0, badvol = 0, badper = 0, notes = 0, per_ok, n = 0;
        uint32_t at[32], p = 1084u + 1024u * (uint32_t)npat;
        for (i = 0; i < 31; i++) {
            const uint8_t *h = d + 20 + 30 * i;
            uint32_t len = 2u * (uint32_t)(h[22] * 256 + h[23]), ll = 2u * (uint32_t)(h[28] * 256 + h[29]);
            at[i + 1] = p;
            if (len && ll <= 2) CHECK(!d[p] && !d[p + 1], "silence where a sample without a loop ends");
            p += len;
        }
        CHECK(p == b.size, "the sizes of the samples add up");
        CHECK(!memcmp(d + 1080, npat > 64 ? "M!K!" : "M.K.", 4), "tag");
        CHECK((d[1084 + 2] & 15) == 15 && d[1084 + 3] == 1, "speed 1");
        for (q = 0; q < 2; q++) for (r = 0; r < 64; r++) for (c = 0; c < 4; c++) if ((r + c) % 3 == 0) {
            int ins = 1 + n * 7 % INS, vol = 8 + n * 11 % 56, tick = (q * 64 + r) * 3, home, row, g, off, v, per, k;
            const uint8_t *e, *f;
            double want = level(ins) * vol / 64.0, got;
            n++;
            /* the place the song comes back to (tick 192) opens a pattern */
            home = (193 + 63) / 64; row = tick < 192 ? tick + 1 : home * 64 + tick - 192;
            e = d + 1084 + row * 16 + c * 4; f = e + 16;
            g = (e[0] & 0xF0) | (e[2] >> 4); per = ((e[0] & 15) << 8) | e[1];
            if (!g || !per) { bad++; continue; }
            notes++;
            off = (e[2] & 15) == 9 ? e[3] * 256 : 0;
            v = d[20 + 30 * (g - 1) + 25];
            if ((e[2] & 15) == 12) v = e[3]; else if ((f[2] & 15) == 12 && !((f[0] & 15) || f[1])) v = f[3];
            got = (int8_t)d[at[g] + (uint32_t)off + 300] * v / 64.0;
            if (got - want > 1.6 || want - got > 1.6) { badvol++; if (badvol < 4) printf("  row %d ch %d: level %.1f, wanted %.1f\n", row, c + 1, got, want); }
            for (k = 0, per_ok = 0; k < 36; k++) per_ok |= tab[k] == per;
            if (!per_ok) badper++;
        }
        CHECK(!bad, "every note is there"); CHECK(!badvol, "every note at its level"); CHECK(!badper, "periods of ProTracker's table");
        printf("  %d notes, %d patterns, %u bytes: %s\n", notes, npat, (unsigned)b.size, w.count ? w.msg[0] : "");
        { const uint8_t *e = d + 1084 + (3 * 64 + 63) * 16 + 256 * 8; int jump = 0; for (i = 0; i < npat * 256; i++) { e = d + 1084 + i * 4; if ((e[2] & 15) == 11) { jump++; CHECK(e[3] == 4, "it comes back to the right pattern"); } } CHECK(jump == 1, "one jump"); }
        m = song_new();
        CHECK(mod_import_mem(m, b.data, b.size, err, sizeof err), "read it back");
        song_free(m);
    }
    buf_free(&b);
    /* what it cannot do is said, and no file is made */
    { Cell *e = block_cell(s->blocks[0], 1, 0); e->cmd = 0x04; e->arg = 0x48; }
    CHECK(!mod_export_mem(s, &o, &b, &w) && w.count && strstr(w.msg[w.count - 1], "pitch"), "vibrato refused");
    { Cell *e = block_cell(s->blocks[0], 1, 0); e->cmd = e->arg = 0; }
    s->tpl = 32; s->seq[1] = s->seq[2] = 0; s->seq[3] = 1; s->seq_len = 4;
    CHECK(!mod_export_mem(s, &o, &b, &w) && w.count && strstr(w.msg[w.count - 1], "Too long"), "too long refused");
    song_free(s);
    {   /* more looped sounds than samples: the usual export leaves some out, and says how many */
        int i;
        s = make();
        for (i = 1; i <= INS; i++) { s->instr[i].smp.loop_start = 1000; s->instr[i].smp.loop_len = 600; }
        modexp_default_opts(&o, s);
        CHECK(modexp_lost(s, &o, q, sizeof q) && strstr(q, "14 sounds"), "the loss of the usual export is counted");
        { Cell *e = block_cell(s->blocks[0], 1, 0); e->cmd = 0x04; e->arg = 0x48; }
        CHECK(!modexp_lost(s, &o, q, sizeof q), "nothing proposed where one row per tick cannot do it");
        song_free(s);
    }
    printf("%s\n", fails ? "modtick: FAILED" : "modtick: ok");
    return fails != 0;
}
