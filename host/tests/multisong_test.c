/* IlaMED - several songs in one project: model, .ilmd round trip, merging with shared instruments */
#include "song.h"
#include "fmt_ilamed.h"
#include "fmt_mod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static void sample(Instrument *in, int seed, int len)
{
    int16_t *d = (int16_t *)malloc((size_t)len * 2);
    int i;
    for (i = 0; i < len; i++) d[i] = (int16_t)(i * seed);
    instr_clear(in);
    instr_set_sample(in, d, (uint32_t)len, 8000);
    free(d);
}

static void put(Song *s, int row, int track, int note, int instr)
{
    Cell *c = block_cell(s->blocks[0], row, track);
    c->note = (uint8_t)note, c->instr = (uint8_t)instr;
}

int main(void)
{
    Song *a = song_new(), *b = song_new(), *r = song_new();
    IlaBuf buf;
    char err[128] = "";
    int i;

    /* song A: instruments 1 (seed 3) and 2 (seed 5) */
    sample(&a->instr[1], 3, 200); sample(&a->instr[2], 5, 300);
    strcpy(a->name, "A"); a->bpm = 140;
    put(a, 0, 0, 25, 1); put(a, 1, 1, 30, 2);
    /* song B: instrument 1 is the same sound as A's 2, instrument 2 is new */
    sample(&b->instr[1], 5, 300); sample(&b->instr[2], 7, 100);
    strcpy(b->name, "B"); b->bpm = 90;
    put(b, 0, 0, 20, 1); put(b, 1, 0, 22, 2);

    CHECK(song_count(a) == 1 && instr_same(&a->instr[2], &b->instr[1]) && !instr_same(&a->instr[1], &b->instr[1]), "same / different");
    CHECK(song_merge(a, b) == 1, "merge returns the first new song");
    CHECK(song_count(a) == 2, "two songs");
    CHECK(a->instr[3].smp.length == 100 && !a->instr[4].smp.length, "only the new instrument took a number (3), B's 1 shared A's 2");
    CHECK(song_select(a, 1) && !strcmp(a->name, "B") && a->bpm == 90, "select B");
    CHECK(a->blocks[0]->cells[0].instr == 2 && a->blocks[0]->cells[a->blocks[0]->tracks].instr == 3, "B's cells point at the merged numbers");
    CHECK(song_select(a, 0) && !strcmp(a->name, "A") && a->bpm == 140, "back to A");
    CHECK(!strcmp(song_title(a, 1), "B"), "title of a parked song");

    /* .ilmd round trip with two songs, twice byte-identical */
    CHECK(ilmd_save_mem(a, &buf), "save");
    CHECK(ilmd_load_mem(r, buf.data, buf.size, err, sizeof err), "load");
    CHECK(song_count(r) == 2 && !strcmp(r->name, "A") && !strcmp(song_title(r, 1), "B"), "loaded titles");
    CHECK(r->instr[2].smp.length == 300 && r->instr[3].smp.length == 100, "instruments shared");
    CHECK(song_select(r, 1) && r->bpm == 90 && r->blocks[0]->cells[0].note == 20, "song B read back");
    CHECK(song_select(r, 0), "select 0");
    {
        IlaBuf again;
        CHECK(ilmd_save_mem(r, &again) && again.size == buf.size && !memcmp(again.data, buf.data, buf.size), "byte identical after a round trip");
        buf_free(&again);
    }
    buf_free(&buf);

    /* a MOD with both songs: one order list, one sample set, the trailer says where each song starts */
    {
        ModExportOpts eo;
        ModWarnings mw;
        IlaBuf mod;
        Song *m = song_new();
        char e2[128] = "";
        modexp_default_opts(&eo, r);
        CHECK(mod_export_mem(r, &eo, &mod, &mw), "export a two-song MOD");
        CHECK(mod_import_mem(m, mod.data, mod.size, e2, sizeof e2), "import it back");
        CHECK(song_count(m) == 2, "the MOD gives two songs back");
        CHECK(!strcmp(m->name, "A") && !strcmp(song_title(m, 1), "B"), "song names kept");
        CHECK(m->blocks[0]->cells[0].note >= 1, "song A has its notes");
        CHECK(song_select(m, 1), "select song B of the MOD");
        {
            int found = 0, rr, t;
            for (rr = 0; rr < m->blocks[0]->rows; rr++)
                for (t = 0; t < m->blocks[0]->tracks; t++) if (m->blocks[0]->cells[rr * m->blocks[0]->tracks + t].note) found++;
            CHECK(found >= 2, "song B has its notes");
        }
        CHECK(m->instr[1].smp.length > 0 && m->instr[2].smp.length > 0 && m->instr[3].smp.length > 0, "the instruments are one set for both songs");
        song_free(m);
        /* without the trailer (any other editor's copy): the jump back at the end of each song gives the songs */
        {
            uint32_t k, cut = 0;
            Song *m2 = song_new();
            for (k = 1084; k + 4 < mod.size; k++) if (!memcmp(mod.data + k, "ILMS", 4)) cut = k;
            CHECK(cut > 0, "the trailer is there");
            CHECK(mod_import_mem(m2, mod.data, cut, e2, sizeof e2), "import without the trailer");
            CHECK(song_count(m2) == 2, "the songs come back from the jumps alone");
            song_free(m2);
        }
        buf_free(&mod);
    }

    /* remove, new song */
    CHECK(song_new_song(r) == 2 && song_count(r) == 3, "new song");
    CHECK(song_remove_song(r, 1) && song_count(r) == 2, "remove");
    CHECK(song_remove_song(r, 0) && song_count(r) == 1 && r->cur_song == 0, "remove the current one");
    CHECK(!song_remove_song(r, 0), "the last cannot go");
    for (i = 0; i < 3; i++) song_new_song(r);
    song_free(a); song_free(b); song_free(r);
    printf("%s\n", fails ? "multisong: FAILED" : "multisong: ok");
    return fails != 0;
}
