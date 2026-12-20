/* IlaMED - song model. License: GPL-2.0-or-later */
#include "song.h"
#include <stdlib.h>
#include <string.h>
#include "ila_math.h"

Cell block_cell_none;

Block *block_new(int rows, int tracks)
{
    Block *b;
    if (rows < 1) rows = 1;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    if (tracks < 1) tracks = 1;
    if (tracks > MAX_TRACKS) tracks = MAX_TRACKS;
    b = (Block *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->cells = (Cell *)calloc((size_t)rows * tracks, sizeof(Cell));
    if (!b->cells) { free(b); return NULL; }
    b->rows = (uint16_t)rows;
    b->tracks = (uint16_t)tracks;
    return b;
}

void block_free(Block *b) { if (b) { free(b->cells); free(b); } }

void block_set_width(Block *b, int width)
{
    int r, t;
    if (width <= 0 || width >= b->tracks) { b->width = 0; return; }
    for (r = 0; r < b->rows; r++)
        for (t = width; t < b->tracks; t++) memset(&b->cells[(size_t)r * b->tracks + t], 0, sizeof(Cell));
    b->width = (uint16_t)width;
}

int block_resize(Block *b, int rows)
{
    Cell *n;
    if (rows < 1) rows = 1;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    n = (Cell *)calloc((size_t)rows * b->tracks, sizeof(Cell));
    if (!n) return 0;
    memcpy(n, b->cells, (size_t)(rows < b->rows ? rows : b->rows) * b->tracks * sizeof(Cell));
    free(b->cells);
    b->cells = n;
    b->rows = (uint16_t)rows;
    return 1;
}

int block_set_tracks(Block *b, int tracks)
{
    Cell *n;
    int r, keep;
    if (tracks < 1) tracks = 1;
    if (tracks > MAX_TRACKS) tracks = MAX_TRACKS;
    if (tracks == b->tracks) return 1;
    n = (Cell *)calloc((size_t)b->rows * tracks, sizeof(Cell));
    if (!n) return 0;
    keep = tracks < b->tracks ? tracks : b->tracks;
    for (r = 0; r < b->rows; r++)
        memcpy(n + r * tracks, b->cells + r * b->tracks, (size_t)keep * sizeof(Cell));
    free(b->cells);
    b->cells = n;
    b->tracks = (uint16_t)tracks;
    if (b->width >= b->tracks) b->width = 0;      /* as wide as the song again */
    return 1;
}

int song_set_tracks(Song *s, int tracks)
{
    int i, ok = 1;
    if (tracks < 1) tracks = 1;
    if (tracks > MAX_TRACKS) tracks = MAX_TRACKS;
    for (i = 0; i < s->num_blocks; i++)
        if (s->blocks[i] && !block_set_tracks(s->blocks[i], tracks)) ok = 0;
    if (ok) s->tracks = tracks;
    return ok;
}

void instr_clear(Instrument *in)
{
    free(in->smp.data);
    medsynth_free(in->synth);
    memset(in, 0, sizeof(*in));
    in->volume = 64;
    in->smp.base_rate = 8287;
    in->chip_note = 60;
    in->chip_hold_ms = 1000;
    in->chip_rel_ms = 500;
}

int instr_set_sample(Instrument *in, const int16_t *data, uint32_t len, uint32_t rate)
{
    int16_t *d = NULL;
    if (len) {
        d = (int16_t *)malloc(len * sizeof(int16_t));
        if (!d) return 0;
        memcpy(d, data, len * sizeof(int16_t));
    }
    free(in->smp.data);
    in->smp.data = d;
    in->smp.length = len;
    memset(&in->src, 0, sizeof(in->src));      /* another sample: no longer the one a VGM gave (a conversion sets it after) */
    in->smp.loop_start = in->smp.loop_len = 0;
    if (rate) in->smp.base_rate = rate;
    if (!in->smp.bits) in->smp.bits = 16;
    if (in->type == INST_EMPTY) in->type = INST_SAMPLE;
    return 1;
}

int instr_render_chip(Instrument *in, uint32_t rate, int force)
{
    int16_t *s;
    uint32_t len, ls, ll;
    double hz;
    if (in->type != INST_CHIP) return 0;
    if (!force && !in->chip_dirty && in->smp.data) return 1;
    memset(&in->src, 0, sizeof(in->src));
    if (in->chip_rate >= 4000 && in->chip_rate <= 96000) rate = in->chip_rate;
    s = chippatch_render(&in->patch, in->chip_note, rate, in->chip_hold_ms, in->chip_rel_ms, &len);
    if (!s) return 0;
    free(in->smp.data);
    in->smp.data = s;
    in->smp.length = len;
    in->smp.bits = 16;
    in->smp.loop_start = in->smp.loop_len = 0;
    /* rendered note -> base rate so that the same note plays at 1:1 */
    hz = (double)rate * ila_exp2((NOTE_BASE - (in->chip_note - 35)) / 12.0);
    in->smp.base_rate = (uint32_t)(hz + 0.5);
    /* PSG/wave chips sustain forever: offer a loop in the held part */
    if (chip_info(in->patch.chip)->family != CHIPFAM_PCM) {
        uint32_t hold = (uint32_t)((uint64_t)in->chip_hold_ms * rate / 1000);
        /* a SID voice whose sustain is 0 fades to silence while held: no loop */
        if (chip_info(in->patch.chip)->family != CHIPFAM_FM &&
            !(in->patch.chip == CHIP_SID && !(in->patch.u.sid.sr >> 4)) &&
            ila_find_loop(s, hold / 2, hold, rate, ila_note_hz(in->chip_note), &ls, &ll)) {
            in->smp.loop_start = ls;
            in->smp.loop_len = ll;
            in->smp.length = ls + ll;     /* drop the release, loop sustains */
        }
        /* an FM voice held longer than 4 s (a converter asks for more only for such a note): loop it if it stands still */
        if (chip_info(in->patch.chip)->family == CHIPFAM_FM && in->chip_hold_ms > FM_LOOP_MS &&
            ila_find_steady_loop(s, hold / 2, hold < len ? hold : len, rate, ila_note_hz(in->chip_note), &ls, &ll)) {
            in->smp.loop_start = ls;
            in->smp.loop_len = ll;
            in->smp.length = ls + ll;
        }
    }
    in->chip_dirty = 0;
    return 1;
}

uint64_t instr_note_rate(const Instrument *in, int note)
{
    double semis = (note - NOTE_BASE) + in->transpose + in->finetune / 8.0;
    double r = in->smp.base_rate * ila_exp2(semis / 12.0);
    if (r > 4e6) r = 4e6;
    return (uint64_t)(r * 65536.0);
}

void note_name(int note, char out[4])
{
    static const char *nn = "C-C#D-D#E-F-F#G-G#A-A#B-";
    if (note == NOTE_NONE) { strcpy(out, "---"); return; }
    if (note == NOTE_OFF) { strcpy(out, "==="); return; }
    note--;
    out[0] = nn[(note % 12) * 2];
    out[1] = nn[(note % 12) * 2 + 1];
    out[2] = (char)('1' + note / 12);
    out[3] = 0;
}

void song_free_midi_msgs(Song *s)
{
    int i;
    for (i = 0; i < s->midi_nmsg; i++) free(s->midi_msg[i].data);
    free(s->midi_msg);
    s->midi_msg = NULL; s->midi_nmsg = 0;
}

static void sub_free(SubSong *u)
{
    int i;
    if (!u) return;
    for (i = 0; i < u->num_blocks; i++) block_free(u->blocks[i]);
    free(u);
}

/* The parked songs go; the project is one song again (the current one is not touched). */
static void song_drop_subs(Song *s)
{
    int i;
    for (i = 0; i < MAX_SONGS; i++) { sub_free(s->sub[i]); s->sub[i] = NULL; }
    s->nsongs = 1;
    s->cur_song = 0;
}

void song_clear(Song *s)
{
    int i;
    song_drop_subs(s);
    song_free_midi_msgs(s);
    memset(s->midi_ctl, 0, sizeof(s->midi_ctl));
    for (i = 0; i < s->num_blocks; i++) block_free(s->blocks[i]);
    for (i = 0; i <= MAX_INSTR; i++) instr_clear(&s->instr[i]);
    free(s->vgm_data);
    for (i = 0; i < s->nvsrc; i++) free(s->vsrc[i].data);
    memset(s->vsrc, 0, sizeof(s->vsrc)); s->nvsrc = 0;
    memset(s->blocks, 0, sizeof(s->blocks));
    s->vgm_data = NULL; s->vgm_size = 0;
    s->name[0] = s->author[0] = 0;
    strcpy(s->name, "Untitled");
    s->tracks = 4;
    s->bpm = 125;
    s->bpm_frac = 0;
    s->flags = 0;
    s->echo_type = 0; s->echo_depth = 2; s->echo_ms = 300; s->echo_level = 40; s->echo_fb = 48;
    memset(s->echo_fir, 0, sizeof(s->echo_fir)); s->echo_fir[0] = 127; s->med_sep = 0;
    s->mix_gain = 100;
    s->tpl = 6;
    s->lpb = 4;
    s->master_vol = 64;
    s->num_blocks = 0;
    for (i = 0; i < MAX_TRACKS; i++) {
        s->track[i].volume = 64;
        /* Amiga LRRL panning, softened */
        s->track[i].pan = (int8_t)(((i & 3) == 0 || (i & 3) == 3) ? -8 : 8);
        s->track[i].mute = 0;
        s->track[i].no_echo = 0;
    }
    song_add_block(s, 64);
    s->seq_len = 1;
    s->seq[0] = 0;
}

Song *song_new(void)
{
    Song *s = (Song *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    song_clear(s);
    return s;
}

void song_free(Song *s)
{
    int i;
    if (!s) return;
    song_drop_subs(s);
    for (i = 0; i < s->num_blocks; i++) block_free(s->blocks[i]);
    for (i = 0; i <= MAX_INSTR; i++) { free(s->instr[i].smp.data); medsynth_free(s->instr[i].synth); }
    song_free_midi_msgs(s);
    free(s->vgm_data);
    for (i = 0; i < s->nvsrc; i++) free(s->vsrc[i].data);
    free(s);
}

int song_add_block(Song *s, int rows)
{
    Block *b;
    if (s->num_blocks >= MAX_BLOCKS) return -1;
    b = block_new(rows, s->tracks);
    if (!b) return -1;
    s->blocks[s->num_blocks] = b;
    return s->num_blocks++;
}

int song_clone_block(Song *s, int idx)
{
    int n;
    Block *src, *dst;
    if (idx < 0 || idx >= s->num_blocks) return -1;
    src = s->blocks[idx];
    n = song_add_block(s, src->rows);
    if (n < 0) return -1;
    dst = s->blocks[n];
    if (!block_set_tracks(dst, src->tracks)) return n;
    memcpy(dst->cells, src->cells, (size_t)src->rows * src->tracks * sizeof(Cell));
    memcpy(dst->name, src->name, sizeof(dst->name));
    dst->width = src->width;
    return n;
}

void song_delete_block(Song *s, int idx)
{
    int i, j;
    if (idx < 0 || idx >= s->num_blocks || s->num_blocks <= 1) return;
    block_free(s->blocks[idx]);
    for (i = idx; i < s->num_blocks - 1; i++) s->blocks[i] = s->blocks[i + 1];
    s->num_blocks--;
    s->blocks[s->num_blocks] = NULL;
    for (i = j = 0; i < s->seq_len; i++) {
        if (s->seq[i] == idx) continue;
        s->seq[j++] = (uint16_t)(s->seq[i] > idx ? s->seq[i] - 1 : s->seq[i]);
    }
    s->seq_len = j ? j : 1;
    if (!j) s->seq[0] = 0;
}

/* ---------------------------------------------------------------- several songs in one project */
static void sub_pack(const Song *s, SubSong *u)
{
    memset(u, 0, sizeof *u);
    memcpy(u->name, s->name, sizeof u->name); memcpy(u->author, s->author, sizeof u->author);
    u->tracks = s->tracks, u->bpm = s->bpm, u->bpm_frac = s->bpm_frac, u->tpl = s->tpl, u->lpb = s->lpb;
    u->master_vol = s->master_vol, u->flags = s->flags;
    u->echo_type = s->echo_type, u->echo_depth = s->echo_depth, u->echo_ms = s->echo_ms;
    u->echo_level = s->echo_level, u->echo_fb = s->echo_fb;
    memcpy(u->echo_fir, s->echo_fir, sizeof u->echo_fir);
    u->med_sep = s->med_sep, u->mix_gain = s->mix_gain;
    u->num_blocks = s->num_blocks;
    memcpy(u->blocks, s->blocks, sizeof u->blocks);
    u->seq_len = s->seq_len;
    memcpy(u->seq, s->seq, sizeof u->seq);
    memcpy(u->track, s->track, sizeof u->track);
}

static void sub_unpack(Song *s, const SubSong *u)
{
    memcpy(s->name, u->name, sizeof s->name); memcpy(s->author, u->author, sizeof s->author);
    s->tracks = u->tracks, s->bpm = u->bpm, s->bpm_frac = u->bpm_frac, s->tpl = u->tpl, s->lpb = u->lpb;
    s->master_vol = u->master_vol, s->flags = u->flags;
    s->echo_type = u->echo_type, s->echo_depth = u->echo_depth, s->echo_ms = u->echo_ms;
    s->echo_level = u->echo_level, s->echo_fb = u->echo_fb;
    memcpy(s->echo_fir, u->echo_fir, sizeof s->echo_fir);
    s->med_sep = u->med_sep, s->mix_gain = u->mix_gain;
    s->num_blocks = u->num_blocks;
    memcpy(s->blocks, u->blocks, sizeof s->blocks);
    s->seq_len = u->seq_len;
    memcpy(s->seq, u->seq, sizeof s->seq);
    memcpy(s->track, u->track, sizeof s->track);
}

int song_count(const Song *s) { return s->nsongs < 1 ? 1 : s->nsongs; }

int song_select(Song *s, int idx)
{
    SubSong *keep, *in;
    if (idx < 0 || idx >= song_count(s)) return 0;
    if (idx == s->cur_song) return 1;
    in = s->sub[idx];
    if (!in) return 0;
    keep = (SubSong *)malloc(sizeof *keep);
    if (!keep) return 0;
    sub_pack(s, keep);
    sub_unpack(s, in);
    free(in);
    s->sub[idx] = NULL;
    s->sub[s->cur_song] = keep;
    s->cur_song = idx;
    return 1;
}

/* A song with the defaults of song_clear and no blocks. */
static void sub_defaults(SubSong *u)
{
    int i;
    memset(u, 0, sizeof *u);
    strcpy(u->name, "Untitled");
    u->tracks = 4, u->bpm = 125, u->tpl = 6, u->lpb = 4, u->master_vol = 64;
    u->echo_depth = 2, u->echo_ms = 300, u->echo_level = 40, u->echo_fb = 48, u->echo_fir[0] = 127, u->mix_gain = 100;
    for (i = 0; i < MAX_TRACKS; i++) {
        u->track[i].volume = 64;
        u->track[i].pan = (int8_t)(((i & 3) == 0 || (i & 3) == 3) ? -8 : 8);
    }
}

int song_new_song(Song *s)
{
    SubSong *u;
    Block *b;
    int n = song_count(s);
    if (n >= MAX_SONGS) return -1;
    u = (SubSong *)malloc(sizeof *u);
    b = block_new(64, 4);
    if (!u || !b) { free(u); block_free(b); return -1; }
    sub_defaults(u);
    u->num_blocks = 1, u->blocks[0] = b;
    u->seq_len = 1;
    s->sub[n] = u;
    s->nsongs = n + 1;
    return n;
}

int song_remove_song(Song *s, int idx)
{
    int n = song_count(s), i;
    if (n < 2 || idx < 0 || idx >= n) return 0;
    if (idx == s->cur_song && !song_select(s, idx == n - 1 ? idx - 1 : idx + 1)) return 0;
    sub_free(s->sub[idx]);
    for (i = idx; i < n - 1; i++) s->sub[i] = s->sub[i + 1];
    s->sub[n - 1] = NULL;
    s->nsongs = n - 1;
    if (s->cur_song > idx) s->cur_song--;
    return 1;
}

const char *song_title(const Song *s, int idx)
{
    if (idx == s->cur_song || idx < 0 || idx >= song_count(s)) return s->name;
    return s->sub[idx]->name;
}

void song_set_title(Song *s, int idx, const char *name)
{
    char *d;
    if (idx < 0 || idx >= song_count(s)) return;
    d = idx == s->cur_song ? s->name : s->sub[idx]->name;
    strncpy(d, name, 63); d[63] = 0;
}

/* ---------------------------------------------------------------- the same instrument */
static int instr_empty(const Instrument *in)
{
    return in->type == INST_EMPTY && !in->smp.length && !in->midi_ch && !in->synth;
}

int instr_same(const Instrument *a, const Instrument *b)
{
    int k;
    if (a->type != b->type || a->volume != b->volume || a->transpose != b->transpose || a->finetune != b->finetune ||
        a->hold != b->hold || a->decay != b->decay || a->midi_ch != b->midi_ch || a->midi_preset != b->midi_preset ||
        a->midi_flags != b->midi_flags || a->wave_first != b->wave_first || a->wave_step != b->wave_step || a->wave_wait != b->wave_wait)
        return 0;
    if (a->smp.length != b->smp.length || a->smp.loop_start != b->smp.loop_start || a->smp.loop_len != b->smp.loop_len ||
        a->smp.bits != b->smp.bits || a->smp.base_rate != b->smp.base_rate)
        return 0;
    if (a->smp.length && memcmp(a->smp.data, b->smp.data, (size_t)a->smp.length * sizeof(int16_t))) return 0;
    if (a->type == INST_CHIP) {
        uint8_t x[CHIPPATCH_SER_SIZE], y[CHIPPATCH_SER_SIZE];
        chippatch_serialize(&a->patch, x);
        chippatch_serialize(&b->patch, y);
        if (memcmp(x, y, sizeof x) || a->chip_note != b->chip_note || a->chip_hold_ms != b->chip_hold_ms ||
            a->chip_rel_ms != b->chip_rel_ms || a->chip_rate != b->chip_rate)
            return 0;
    }
    if (!a->synth != !b->synth) return 0;
    if (a->synth) {
        const MedSynth *x = a->synth, *y = b->synth;
        if (x->hybrid != y->hybrid || x->nwaves != y->nwaves || x->vol_len != y->vol_len || x->wf_len != y->wf_len ||
            x->vol_speed != y->vol_speed || x->wf_speed != y->wf_speed || memcmp(x->vol_tbl, y->vol_tbl, 128) ||
            memcmp(x->wf_tbl, y->wf_tbl, 128))
            return 0;
        for (k = 1; k < x->nwaves; k++)
            if (x->wlen[k] != y->wlen[k] || (x->wlen[k] && memcmp(x->wave[k], y->wave[k], (size_t)x->wlen[k] * sizeof(int16_t))))
                return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- joining projects */
static void remap_blocks(Block **blk, int n, const uint8_t *map)
{
    int i;
    for (i = 0; i < n; i++) {
        Block *b = blk[i];
        size_t j, nc = b ? (size_t)b->rows * b->tracks : 0;
        for (j = 0; j < nc; j++) b->cells[j].instr = map[b->cells[j].instr];
    }
}

int song_merge(Song *dst, Song *src) { return song_merge_map(dst, src, NULL); }

void song_check_sources(Song *s)
{
    int i;
    for (i = 1; i <= MAX_INSTR; i++) {
        InstrSrc *q = &s->instr[i].src;
        if (q->vgm && (q->vgm > s->nvsrc || !s->vsrc[q->vgm - 1].size || s->instr[i].type != INST_SAMPLE)) memset(q, 0, sizeof *q);
    }
}

int song_merge_map(Song *dst, Song *src, const uint8_t *premap)
{
    uint8_t map[MAX_INSTR + 1], vmap[MAX_VSRC + 1];
    int need_new[MAX_INSTR + 1];
    int i, j, nsrc = song_count(src), ndst = song_count(dst), nfree = 0, want = 0, first;
    memset(map, 0, sizeof map);
    memset(need_new, 0, sizeof need_new);
    if (ndst + nsrc > MAX_SONGS) return -1;
    for (i = 1; i <= MAX_INSTR; i++) {
        if (instr_empty(&src->instr[i])) continue;
        if (premap && premap[i] && !instr_empty(&dst->instr[premap[i]])) { map[i] = premap[i]; continue; }
        for (j = 1; j <= MAX_INSTR; j++)
            if (!instr_empty(&dst->instr[j]) && instr_same(&src->instr[i], &dst->instr[j])) { map[i] = (uint8_t)j; break; }
        if (!map[i]) need_new[i] = 1, want++;
    }
    for (j = 1; j <= MAX_INSTR; j++) if (instr_empty(&dst->instr[j])) nfree++;
    if (want > nfree) return -1;
    /* the VGM files src's samples came from go to dst (the same file once), and the links that move follow them.
     * src without any: its links are already dst's numbers (a VGM batch converts into a song of its own) */
    memset(vmap, 0, sizeof vmap);
    for (i = 0; i < src->nvsrc; i++) {
        VgmSource *v = &src->vsrc[i];
        if (!v->size) continue;
        for (j = 0; j < dst->nvsrc; j++) if (dst->vsrc[j].size == v->size && dst->vsrc[j].crc == v->crc) break;
        if (j == dst->nvsrc) {
            if (j >= MAX_VSRC) continue;
            dst->vsrc[j] = *v; v->data = NULL; dst->nvsrc++;
        } else if (!dst->vsrc[j].data && v->data) { dst->vsrc[j].data = v->data; v->data = NULL; }
        vmap[i + 1] = (uint8_t)(j + 1);
    }
    for (i = 1; i <= MAX_INSTR; i++) {
        if (!need_new[i]) continue;
        for (j = 1; j <= MAX_INSTR && !instr_empty(&dst->instr[j]); j++) {}
        dst->instr[j] = src->instr[i];                     /* the instrument, with its data, moves */
        memset(&src->instr[i], 0, sizeof src->instr[i]);
        if (src->nvsrc && dst->instr[j].src.vgm) {
            int k = dst->instr[j].src.vgm;
            dst->instr[j].src.vgm = (uint8_t)(k <= MAX_VSRC ? vmap[k] : 0);
            if (!dst->instr[j].src.vgm) memset(&dst->instr[j].src, 0, sizeof dst->instr[j].src);
        }
        map[i] = (uint8_t)j;
    }
    first = ndst;
    for (i = 0; i < nsrc; i++) {
        SubSong *u;
        if (i == src->cur_song) {
            u = (SubSong *)malloc(sizeof *u);
            if (!u) return -1;                              /* (out of memory: the instruments already moved) */
            sub_pack(src, u);
        } else u = src->sub[i], src->sub[i] = NULL;
        remap_blocks(u->blocks, u->num_blocks, map);
        dst->sub[ndst + i] = u;
    }
    dst->nsongs = ndst + nsrc;
    src->num_blocks = 0;
    memset(src->blocks, 0, sizeof src->blocks);
    src->nsongs = 1, src->cur_song = 0;
    return first;
}

const SubSong *song_view(const Song *s, int idx, SubSong *scratch)
{
    if (idx == s->cur_song || idx < 0 || idx >= song_count(s)) { sub_pack(s, scratch); return scratch; }
    return s->sub[idx];
}

void song_fields_park(Song *s, SubSong *out)
{
    static SubSong fresh;
    sub_pack(s, out);
    sub_defaults(&fresh);
    sub_unpack(s, &fresh);
}

void song_fields_restore(Song *s, const SubSong *from) { sub_unpack(s, from); }

int song_adopt_parked(Song *s, SubSong *u)
{
    int n = song_count(s);
    if (n >= MAX_SONGS) return -1;
    s->sub[n] = u;
    s->nsongs = n + 1;
    return n;
}

const uint16_t pt_periods[16][36] = {
    { 856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113 },
    { 850, 802, 757, 715, 674, 637, 601, 567, 535, 505, 477, 450, 425, 401, 379, 357, 337, 318, 300, 284, 268, 253, 239, 225, 213, 201, 189, 179, 169, 159, 150, 142, 134, 126, 119, 113 },
    { 844, 796, 752, 709, 670, 632, 597, 563, 532, 502, 474, 447, 422, 398, 376, 355, 335, 316, 298, 282, 266, 251, 237, 224, 211, 199, 188, 177, 167, 158, 149, 141, 133, 125, 118, 112 },
    { 838, 791, 746, 704, 665, 628, 592, 559, 528, 498, 470, 444, 419, 395, 373, 352, 332, 314, 296, 280, 264, 249, 235, 222, 209, 198, 187, 176, 166, 157, 148, 140, 132, 125, 118, 111 },
    { 832, 785, 741, 699, 660, 623, 588, 555, 524, 495, 467, 441, 416, 392, 370, 350, 330, 312, 294, 278, 262, 247, 233, 220, 208, 196, 185, 175, 165, 156, 147, 139, 131, 124, 117, 110 },
    { 826, 779, 736, 694, 655, 619, 584, 551, 520, 491, 463, 437, 413, 390, 368, 347, 328, 309, 292, 276, 260, 245, 232, 219, 206, 195, 184, 174, 164, 155, 146, 138, 130, 123, 116, 109 },
    { 820, 774, 730, 689, 651, 614, 580, 547, 516, 487, 460, 434, 410, 387, 365, 345, 325, 307, 290, 274, 258, 244, 230, 217, 205, 193, 183, 172, 163, 154, 145, 137, 129, 122, 115, 109 },
    { 814, 768, 725, 684, 646, 610, 575, 543, 513, 484, 457, 431, 407, 384, 363, 342, 323, 305, 288, 272, 256, 242, 228, 216, 204, 192, 181, 171, 161, 152, 144, 136, 128, 121, 114, 108 },
    { 907, 856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120 },
    { 900, 850, 802, 757, 715, 675, 636, 601, 567, 535, 505, 477, 450, 425, 401, 379, 357, 337, 318, 300, 284, 268, 253, 238, 225, 212, 200, 189, 179, 169, 159, 150, 142, 134, 126, 119 },
    { 894, 844, 796, 752, 709, 670, 632, 597, 563, 532, 502, 474, 447, 422, 398, 376, 355, 335, 316, 298, 282, 266, 251, 237, 223, 211, 199, 188, 177, 167, 158, 149, 141, 133, 125, 118 },
    { 887, 838, 791, 746, 704, 665, 628, 592, 559, 528, 498, 470, 444, 419, 395, 373, 352, 332, 314, 296, 280, 264, 249, 235, 222, 209, 198, 187, 176, 166, 157, 148, 140, 132, 125, 118 },
    { 881, 832, 785, 741, 699, 660, 623, 588, 555, 524, 494, 467, 441, 416, 392, 370, 350, 330, 312, 294, 278, 262, 247, 233, 220, 208, 196, 185, 175, 165, 156, 147, 139, 131, 123, 117 },
    { 875, 826, 779, 736, 694, 655, 619, 584, 551, 520, 491, 463, 437, 413, 390, 368, 347, 328, 309, 292, 276, 260, 245, 232, 219, 206, 195, 184, 174, 164, 155, 146, 138, 130, 123, 116 },
    { 868, 820, 774, 730, 689, 651, 614, 580, 547, 516, 487, 460, 434, 410, 387, 365, 345, 325, 307, 290, 274, 258, 244, 230, 217, 205, 193, 183, 172, 163, 154, 145, 137, 129, 122, 115 },
    { 862, 814, 768, 725, 684, 646, 610, 575, 543, 513, 484, 457, 431, 407, 384, 363, 342, 323, 305, 288, 272, 256, 242, 228, 216, 203, 192, 181, 171, 161, 152, 144, 136, 128, 121, 114 }
};

int cell_pt_swap(const Cell *c, const Instrument *in)
{
    int k, porta = 0, delay = 0;
    if (!c->instr || in->midi_ch || in->synth) return 0;
    /* the period goes on: only samples at the common rate (no sample at all = silence) */
    if (in->type == INST_CHIP || (in->type == INST_SAMPLE && in->smp.length && in->smp.base_rate != 8287)) return 0;
    if (!c->note) return 1;
    for (k = 0; k < 2; k++) {
        int cmd = k ? c->cmd2 : c->cmd, arg = k ? c->arg2 : c->arg;
        if (cmd == 0x03 || cmd == 0x05 || (cmd == 0x0F && arg == 0xFD)) porta = 1;
        if ((cmd == 0x1F && arg >> 4) || (cmd == 0x0F && (arg == 0xF2 || arg == 0xF4 || arg == 0xF5))) delay = 1;
    }
    return c->note != NOTE_OFF && porta && !delay;
}

int cell_pt_retrig(const Cell *c)
{
    return !c->note && ((c->cmd == 0x1F && c->arg && c->arg < 16) || (c->cmd2 == 0x1F && c->arg2 && c->arg2 < 16));
}

const uint8_t invert_speed[16] = { 0, 5, 6, 7, 8, 10, 11, 13, 16, 19, 22, 26, 32, 43, 64, 128 };

int blocks_invert(Block *const *blocks, int num_blocks, uint8_t mark[MAX_INSTR + 1])
{
    uint8_t has[MAX_TRACKS];
    int i, t, n = 0;
    size_t k;
    memset(has, 0, sizeof has);
    for (i = 0; i < num_blocks; i++)
        for (k = 0; blocks[i] && k < (size_t)blocks[i]->rows * blocks[i]->tracks; k++) {
            const Cell *c = &blocks[i]->cells[k];
            if ((c->cmd == 0x23 && c->arg > 0xF0) || (c->cmd2 == 0x23 && c->arg2 > 0xF0)) { n++; t = (int)(k % blocks[i]->tracks); if (t < MAX_TRACKS) has[t] = 1; }
        }
    for (i = 0; n && i < num_blocks; i++)
        for (k = 0; blocks[i] && k < (size_t)blocks[i]->rows * blocks[i]->tracks; k++) {
            t = (int)(k % blocks[i]->tracks);
            if (t < MAX_TRACKS && has[t] && blocks[i]->cells[k].instr) mark[blocks[i]->cells[k].instr] = 1;
        }
    return n;
}

int sample_loop_twin(const Sample *s)
{
    return s->data && s->loop_len > 2 && s->loop_start > s->loop_len && s->loop_start + s->loop_len == s->length &&
           !memcmp(s->data, s->data + s->loop_start, s->loop_len * sizeof *s->data);
}
