/*
 * IlaMED - many VGM files into one project: each file becomes a song, and
 * the instruments that sound the same are shared by all the songs.
 *
 * Two conversions of the same chip voice are not identical instruments: the
 * converter picks, for each file, how long its sample holds, the default
 * volume and a transpose that keeps the notes in the tracker's range. So the
 * sound is compared (the chip patch and the note it is rendered at, or the
 * sample data), and the new song's cells are changed to play the project's
 * instrument: notes moved by the difference in transpose, the old default
 * volume written where a note relied on it. The project's sample is rendered
 * longer when the new song holds notes longer. Not shared: a voice rendered at
 * another note (an FM voice at another octave sounds different, key scaling),
 * or whose notes would leave the tracker's range with the project's transpose.
 * Measured: PCM songs play exactly as converted alone; songs with shared FM
 * voices differ by a few % (RMS), from the other hold length.
 *
 * License: GPL-2.0-or-later
 */
#include "vgm2song.h"
#include "../chips/chippatch.h"
#include "../ila_math.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int instr_blank(const Instrument *in)
{
    return in->type == INST_EMPTY && !in->smp.length && !in->midi_ch && !in->synth;
}

/* the same sound, whatever the converter chose around it */
static int same_sound(const Instrument *a, const Instrument *b)
{
    if (a->type != b->type || a->finetune != b->finetune || a->synth || b->synth || a->midi_ch || b->midi_ch) return 0;
    if (a->type == INST_CHIP) {
        uint8_t x[CHIPPATCH_SER_SIZE], y[CHIPPATCH_SER_SIZE];
        ChipPatch pa = a->patch, pb = b->patch;
        memset(pa.name, 0, sizeof pa.name);
        memset(pb.name, 0, sizeof pb.name);
        chippatch_serialize(&pa, x);
        chippatch_serialize(&pb, y);
        /* the render note too: an FM voice rendered at another octave sounds different (key scaling) */
        return !memcmp(x, y, sizeof x) && a->chip_rel_ms == b->chip_rel_ms && a->chip_note == b->chip_note;
    }
    if (a->type == INST_SAMPLE)
        return a->smp.length && a->smp.length == b->smp.length && a->smp.loop_start == b->smp.loop_start &&
               a->smp.loop_len == b->smp.loop_len && a->smp.bits == b->smp.bits && a->smp.base_rate == b->smp.base_rate &&
               !memcmp(a->smp.data, b->smp.data, (size_t)a->smp.length * sizeof(int16_t));
    return 0;
}

/* Every cell of src that plays instrument i (with its own number or as the track's last one), in block order: a
 * conversion's sequence is its blocks in order. fn returns 0 to stop. */
typedef int (*CellFn)(Cell *c, int with_instr, void *ud);
static int each_cell_of(Song *src, int i, CellFn fn, void *ud)
{
    int t, b, r;
    for (t = 0; t < src->tracks; t++) {
        int cur = 0;
        for (b = 0; b < src->num_blocks; b++) {
            Block *blk = src->blocks[b];
            if (!blk) continue;
            for (r = 0; r < blk->rows; r++) {
                Cell *c = block_cell(blk, r, t);
                if (c->instr) cur = c->instr;
                if (cur == i && (c->note || c->instr) && !fn(c, c->instr == i, ud)) return 0;
            }
        }
    }
    return 1;
}

typedef struct { int shift, old_vol, new_vol; } Fix;

static int fits(Cell *c, int with_instr, void *ud)
{
    const Fix *f = (const Fix *)ud;
    (void)with_instr;
    if (c->note && c->note != NOTE_OFF) {
        int n = c->note + f->shift;
        if (n < 1 || n > 96) return 0;
    }
    return 1;
}

static int apply(Cell *c, int with_instr, void *ud)
{
    const Fix *f = (const Fix *)ud;
    if (c->note && c->note != NOTE_OFF) {
        c->note = (uint8_t)(c->note + f->shift);
        /* a note with its instrument starts at the instrument's volume: keep the old one */
        if (with_instr && !c->vol && f->old_vol != f->new_vol) c->vol = (uint8_t)(f->old_vol + 1);
    }
    return 1;
}

static int song_blank(const Song *s)
{
    int i, b;
    size_t k;
    if (song_count(s) != 1) return 0;
    for (i = 1; i <= MAX_INSTR; i++) if (!instr_blank(&s->instr[i])) return 0;
    for (b = 0; b < s->num_blocks; b++) {
        const Block *blk = s->blocks[b];
        for (k = 0; blk && k < (size_t)blk->rows * blk->tracks; k++) {
            const Cell *c = &blk->cells[k];
            if (c->note || c->instr || c->vol || c->cmd || c->arg || c->cmd2 || c->arg2) return 0;
        }
    }
    return 1;
}

int v2s_add_to_project(Song *dst, Song *src, uint32_t render_rate, int *shared)
{
    uint8_t premap[MAX_INSTR + 1];
    int i, j, nshared = 0, blank = song_blank(dst), at;
    if (!render_rate) render_rate = 22050;
    memset(premap, 0, sizeof premap);
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *a = &src->instr[i];
        if (instr_blank(a)) continue;
        for (j = 1; j <= MAX_INSTR; j++) {
            Instrument *b = &dst->instr[j];
            Fix f;
            if (instr_blank(b) || !same_sound(a, b)) continue;
            f.shift = a->transpose - b->transpose;
            f.old_vol = a->volume; f.new_vol = b->volume;
            if (!each_cell_of(src, i, fits, &f)) continue;
            each_cell_of(src, i, apply, &f);
            if (a->type == INST_CHIP) {
                /* the hold src needs, counted at dst's render note */
                double need = a->chip_hold_ms * ila_exp2((a->chip_note - b->chip_note) / 12.0);
                if (need > 4000) need = 4000;
                if (need > b->chip_hold_ms + 0.5) {
                    b->chip_hold_ms = (uint16_t)(need + 0.5);
                    instr_render_chip(b, render_rate, 1);
                }
            }
            premap[i] = (uint8_t)j;
            nshared++;
            break;
        }
    }
    at = song_merge_map(dst, src, premap);
    if (at < 0) return -1;
    if (blank && song_remove_song(dst, 0)) at--;
    if (shared) *shared = nshared;
    return at;
}

int v2s_add_file(Song *dst, const char *path, const V2SOptions *o, V2SReport *r, int *shared, char *msg, int msglen)
{
    uint32_t n;
    uint8_t *d = ila_load_file(path, &n);
    VgmFile v;
    Song *s;
    char err[96];
    const char *base = strrchr(path, '/'), *bs = strrchr(path, '\\'), *colon = strrchr(path, ':');
    int at;
    if (bs > base) base = bs;
    if (colon > base) base = colon;
    base = base ? base + 1 : path;
    if (shared) *shared = 0;
    if (!d) { snprintf(msg, (size_t)msglen, "%s: cannot read", base); return -1; }
    if (!vgm_parse(&v, d, n, err, sizeof err)) { free(d); snprintf(msg, (size_t)msglen, "%s: %s", base, err); return -1; }
    free(d);
    s = song_new();
    if (!s) { vgm_free(&v); snprintf(msg, (size_t)msglen, "%s: out of memory", base); return -1; }
    if (!vgm_to_song(&v, o, s, r)) {
        snprintf(msg, (size_t)msglen, "%s: %s", base, r->msg);
        song_free(s); vgm_free(&v);
        return -1;
    }
    if (!v.title[0]) {      /* no GD3 title: the file name without its extension */
        char *dot;
        snprintf(s->name, sizeof s->name, "%s", base);
        dot = strrchr(s->name, '.');
        if (dot && dot != s->name) *dot = 0;
    }
    vgm_free(&v);
    at = v2s_add_to_project(dst, s, o->render_rate, shared);
    song_free(s);
    if (at < 0) snprintf(msg, (size_t)msglen, "%s: the project is full (%d songs, %d instruments at most)", base, MAX_SONGS, MAX_INSTR);
    else snprintf(msg, (size_t)msglen, "%s: %s", base, r->msg);
    return at;
}
