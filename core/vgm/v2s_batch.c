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
#include "../fmt_bake.h"
#include "../chips/chippatch.h"
#include "../ila_math.h"
#include "../sampleops.h"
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
        return !memcmp(x, y, sizeof x) && a->chip_rel_ms == b->chip_rel_ms && a->chip_note == b->chip_note &&
               a->chip_rate == b->chip_rate;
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

int v2s_small(const VgmFile *v, const V2SOptions *opt, int kb, Song *s, V2SReport *r, uint32_t *size)
{
    V2SOptions o = *opt;
    char rep[2048];
    long limit = (long)kb * 1000, room = limit - 12000;     /* the patterns' share, a guess for the first round */
    int pass;
    o.beat_rows = 1; o.quality = 2; o.loop_ms = 200; o.loop_rate = 28000;
    for (pass = 0; ; pass++) {
        uint8_t *d = NULL;
        uint32_t n = 0;
        o.max_bytes = limit <= 0 ? 0 : room < 4000 ? 4000 : (int)room;
        if (!vgm_to_song(v, &o, s, r)) return 0;
        if (!bake_project(s, &d, &n, rep, sizeof rep)) n = 0;
        free(d);
        if (size) *size = n;
        if (limit <= 0 || !n || (long)n <= limit || pass == 2 || room < 4000) return 1;
        room -= (long)n - limit + 500;
    }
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
    s = song_new();
    if (!s) { free(d); vgm_free(&v); snprintf(msg, (size_t)msglen, "%s: out of memory", base); return -1; }
    {   /* the samples stay linked to the file (or to its copy in the project) */
        V2SOptions oo = *o;
        oo.src_vgm = v2s_source_add(dst, path, d, n, o->keep_vgm);
        free(d); d = NULL;
        if (!vgm_to_song(&v, &oo, s, r)) {
            snprintf(msg, (size_t)msglen, "%s: %s", base, r->msg);
            song_free(s); vgm_free(&v);
            return -1;
        }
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

/* ------------------------------------------------------------------ */
/* the VGM files a project's samples came from, and Resample            */
/* ------------------------------------------------------------------ */
uint32_t ila_crc32(const uint8_t *d, uint32_t n)
{
    static uint32_t tab[256];
    uint32_t c = 0xFFFFFFFFu, i;
    if (!tab[1]) {
        for (i = 0; i < 256; i++) {
            uint32_t k, v = i;
            for (k = 0; k < 8; k++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            tab[i] = v;
        }
    }
    for (i = 0; i < n; i++) c = tab[(c ^ d[i]) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

int v2s_source_add(Song *s, const char *path, const uint8_t *file, uint32_t size, int keep)
{
    uint32_t crc;
    int i;
    if (!file || !size) return 0;
    crc = ila_crc32(file, size);
    for (i = 0; i < s->nvsrc; i++) if (s->vsrc[i].size == size && s->vsrc[i].crc == crc) break;
    if (i == s->nvsrc) {
        if (s->nvsrc >= MAX_VSRC) return 0;
        memset(&s->vsrc[i], 0, sizeof s->vsrc[i]);
        s->vsrc[i].size = size; s->vsrc[i].crc = crc;
        s->nvsrc++;
    }
    if (path && path[0]) snprintf(s->vsrc[i].path, sizeof s->vsrc[i].path, "%s", path);
    if (keep && !s->vsrc[i].data) {
        s->vsrc[i].data = (uint8_t *)malloc(size);
        if (s->vsrc[i].data) memcpy(s->vsrc[i].data, file, size);
    }
    return i + 1;
}

static uint8_t *load_checked(const char *path, const VgmSource *v)
{
    uint32_t n;
    uint8_t *d = path && path[0] ? ila_load_file(path, &n) : NULL;
    if (d && (n != v->size || ila_crc32(d, n) != v->crc)) { free(d); d = NULL; }
    return d;
}

static const char *file_part(const char *p)
{
    const char *a = strrchr(p, '/'), *b = strrchr(p, '\\'), *c = strrchr(p, ':');
    if (b > a) a = b;
    if (c > a) a = c;
    return a ? a + 1 : p;
}

uint8_t *v2s_source_load(Song *s, int vgm, const char *project_path, uint32_t *size)
{
    const VgmSource *v;
    uint8_t *d;
    if (vgm < 1 || vgm > s->nvsrc) return NULL;
    v = &s->vsrc[vgm - 1];
    *size = v->size;
    if (v->data || (s->vgm_data && s->vgm_size == v->size && ila_crc32(s->vgm_data, s->vgm_size) == v->crc)) {
        d = (uint8_t *)malloc(v->size);         /* its copy, or the VGM the project holds for the VGM Editor */
        if (d) memcpy(d, v->data ? v->data : s->vgm_data, v->size);
        return d;
    }
    d = load_checked(v->path, v);
    if (!d && project_path && project_path[0] && v->path[0]) {     /* beside the project */
        char p[600];
        const char *f = file_part(project_path);
        snprintf(p, sizeof p, "%.*s%s", (int)(f - project_path), project_path, file_part(v->path));
        d = load_checked(p, v);
    }
    return d;
}

int v2s_source_relink(Song *s, int vgm, const char *path)
{
    uint8_t *d;
    if (vgm < 1 || vgm > s->nvsrc) return 0;
    d = load_checked(path, &s->vsrc[vgm - 1]);
    if (!d) return 0;
    free(d);
    snprintf(s->vsrc[vgm - 1].path, sizeof s->vsrc[vgm - 1].path, "%s", path);
    return 1;
}

int v2s_source_keep(Song *s, int vgm, int keep, const char *project_path)
{
    VgmSource *v;
    if (vgm < 1 || vgm > s->nvsrc) return 0;
    v = &s->vsrc[vgm - 1];
    if (!keep) { free(v->data); v->data = NULL; return 1; }
    if (!v->data) {
        uint32_t n;
        v->data = v2s_source_load(s, vgm, project_path, &n);
    }
    return v->data != NULL;
}

int v2s_take_instruments(Song *dst, Song *src, int keep, const char *project_path, int *left)
{
    int map[MAX_VSRC + 1];
    int i, j = 1, n = 0, out = 0;
    memset(map, 0, sizeof map);
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *in = &src->instr[i];
        if (in->type == INST_EMPTY) continue;
        while (j <= MAX_INSTR && dst->instr[j].type != INST_EMPTY) j++;
        if (j > MAX_INSTR) { out++; continue; }
        if (in->src.vgm) {                     /* its VGM goes along, once for all the instruments from it */
            const int sv = in->src.vgm;
            if (sv <= src->nvsrc && !map[sv]) {
                uint32_t size = 0;
                uint8_t *b = v2s_source_load(src, sv, project_path, &size);
                map[sv] = b ? v2s_source_add(dst, src->vsrc[sv - 1].path, b, size, keep) : -1;
                if (map[sv] == 0) map[sv] = -1;
                free(b);
            }
            in->src.vgm = sv <= src->nvsrc && map[sv] > 0 ? (uint8_t)map[sv] : 0;
        }
        instr_clear(&dst->instr[j]);
        dst->instr[j] = *in;                    /* the data now belongs to dst */
        memset(in, 0, sizeof *in);
        instr_clear(in);
        n++; j++;
    }
    if (left) *left = out;
    return n;
}

int v2s_resample(Song *s, int ix, uint32_t rate, const uint8_t *vgm, uint32_t vgm_size, char *msg, int msglen)
{
    Instrument *in;
    Sample t;
    uint32_t cur;
    int from_vgm = 0;
    if (ix < 1 || ix > MAX_INSTR || rate < 1000 || rate > 96000) { snprintf(msg, (size_t)msglen, "Nothing to resample"); return 0; }
    in = &s->instr[ix];
    if (in->type == INST_CHIP) {                       /* rendered again from its patch */
        in->chip_rate = rate;
        if (!instr_render_chip(in, rate, 1)) { snprintf(msg, (size_t)msglen, "Render failed (out of memory?)"); return 0; }
        snprintf(msg, (size_t)msglen, "Instrument %02X rendered again from its chip patch at %lu Hz", ix, (unsigned long)rate);
        return 1;
    }
    if (in->type != INST_SAMPLE || !in->smp.length) { snprintf(msg, (size_t)msglen, "Instrument %02X has no sample", ix); return 0; }
    cur = in->src.vgm && in->src.cur_rate ? in->src.cur_rate : in->smp.base_rate;
    memset(&t, 0, sizeof t);
    if (in->src.vgm && vgm) {                          /* made again from the original */
        VgmFile v;
        char err[96];
        if (vgm_parse(&v, vgm, vgm_size, err, sizeof err)) {
            from_vgm = v2s_extract(&v, &in->src, &t);
            vgm_free(&v);
        }
    }
    if (!from_vgm) {                                   /* from the sample it has now */
        t = in->smp;
        t.data = (int16_t *)malloc((size_t)in->smp.length * sizeof(int16_t));
        if (!t.data) { snprintf(msg, (size_t)msglen, "Out of memory"); return 0; }
        memcpy(t.data, in->smp.data, (size_t)in->smp.length * sizeof(int16_t));
        t.base_rate = cur;
    }
    {
        uint32_t base = in->smp.base_rate;
        uint8_t bits = in->smp.bits;
        if (t.base_rate != rate && !smp_resample(&t, rate)) { free(t.data); snprintf(msg, (size_t)msglen, "Resample failed"); return 0; }
        free(in->smp.data);
        in->smp = t;
        in->smp.bits = bits;
        /* the same pitch: what played at cur Hz now plays at rate */
        in->smp.base_rate = (uint32_t)((double)base * rate / (cur ? cur : rate) + 0.5);
        if (in->src.vgm) in->src.cur_rate = rate;
        snprintf(msg, (size_t)msglen, "Instrument %02X: %lu Hz, %s%s", ix, (unsigned long)rate,
                 from_vgm ? "made again from the original VGM" : "from its sample", !from_vgm && rate > cur ? " (a higher rate adds nothing)" : "");
    }
    return 1;
}
