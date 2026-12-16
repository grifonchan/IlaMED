/* ILBK player: the sequencer and the software mixer (see ilb.h). Plain C, no libc beyond stdint: it runs on the
 * Amiga (68020+), on the PC (the converter checks it against the editor's own player) and anywhere else. */
#include "ilb.h"

#define NOTE_BASE 13
#define NOTE_OFF  0x80

static const uint8_t sine_tab[32] = {
    0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
    255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24
};
/* 65536 * 2^(j/12) and 65536 * 2^(-j/12) */
static const uint32_t up12[12] = { 65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715 };
static const uint32_t dn16[16] = { 65536, 61858, 58386, 55109, 52016, 49097, 46341, 43740, 41285, 38968, 36781, 34716, 32768, 30929, 29193, 27554 };

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t be16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }

int ilb_open(Ilb *p, const uint8_t *f, uint32_t size)
{
    uint32_t i;
    p->file = 0;
    if (size < 16 || f[0] != 'I' || f[1] != 'L' || f[2] != 'B' || f[3] != 'K' || f[4] != 2) return 0;
    if (!f[6]) return 0;
    if (be32(f + 8) + 4u * f[6] > size || be32(f + 12) + 4u * ((uint32_t)f[7] + 1) > size) return 0;
    for (i = 0; i < f[6]; i++) {                 /* every song, its sequence, its blocks */
        uint32_t so = be32(f + be32(f + 8) + 4 * i), nb, sl, j;
        if (so + 24 > size) return 0;
        nb = be16(f + so); sl = be16(f + so + 2);
        if (be32(f + so + 12) + 2 * sl > size || be32(f + so + 16) + 4 * nb > size || be32(f + so + 20) + 2u * f[so + 4] > size) return 0;
        for (j = 0; j < nb; j++) { uint32_t bo = be32(f + be32(f + so + 16) + 4 * j); if (bo + 2 > size || bo + 2 + 2 * be16(f + bo) > size) return 0; }
        if (so + 32 <= size && be32(f + so + 28)) {      /* the loops that change, and their copies */
            uint32_t e = be32(f + so + 28), n;
            for (;; e += 16) {
                if (e < so || e > size - 16) return 0;
                if (!be32(f + e)) break;
                n = be32(f + e + 8);
                if (!n || n > size) return 0;
                for (j = 0; j < 3; j++) if (j != 2 || be32(f + e + 12)) if (be32(f + e + (j == 2 ? 12 : 4 * j)) > size - n) return 0;
            }
        }
        for (j = 0; j < sl; j++) if (be16(f + be32(f + so + 12) + 2 * j) >= nb) return 0;
    }
    for (i = 1; i <= f[7]; i++) {                /* every instrument and its data */
        uint32_t io = be32(f + be32(f + 12) + 4 * i);
        if (io && (io + (f[5] & ILB_F_WAVE ? 36u : 28u) > size || be32(f + io) + be32(f + io + 4) > size)) return 0;
    }
    p->file = f;
    p->size = size;
    p->linear = 0;
    p->stopped = 1;
    return f[6];
}

static const uint8_t *inst_rec(const Ilb *p, int n)
{
    uint32_t o;
    if (n < 1 || n > p->file[7]) return 0;
    o = be32(p->file + be32(p->file + 12) + 4 * (uint32_t)n);
    return o ? p->file + o : 0;
}

static void load_block(Ilb *p)
{
    uint32_t o = be32(p->song + 16);
    uint32_t b = be16(p->file + be32(p->song + 12) + 2 * (uint32_t)p->seq_pos);
    if (b >= p->nblocks) b = 0;
    p->block = p->file + be32(p->file + o + 4 * b);
    p->rows = (uint16_t)be16(p->block);
    if (p->row >= p->rows) p->row = 0;
}

static void calc_tick_len(Ilb *p)
{
    if (p->rate) p->tick_len = (uint32_t)(((uint64_t)p->rate * 5 * 256 * 100) / (2u * (p->bpm100 ? p->bpm100 : 12500)));
}

void ilb_set_master(Ilb *p, int vol) { p->master = (uint8_t)(vol < 0 ? 0 : vol > 64 ? 64 : vol); }
void ilb_set_track_volume(Ilb *p, int track, int vol)
{
    const uint8_t *tt;
    if (!p->song || track < 0 || track >= p->tracks) return;
    if (vol < 0) vol = 0;
    if (vol > 64) vol = 64;
    tt = p->file + be32(p->song + 20);
    p->v[track].tvol = (uint8_t)(((tt[2 * track] & 0x7F) * vol) >> 6);
}

int ilb_start(Ilb *p, int song, int loop, uint32_t rate)
{
    uint32_t i;
    const uint8_t *tt;
    if (!p->file || song < 0 || song >= p->file[6]) return 0;
    p->song = p->file + be32(p->file + be32(p->file + 8) + 4 * (uint32_t)song);
    p->nblocks = (uint16_t)be16(p->song);
    p->seqlen = (uint16_t)be16(p->song + 2);
    p->tracks = p->song[4];
    if (p->tracks > ILB_MAX_TRACKS) p->tracks = ILB_MAX_TRACKS;
    p->tpl = p->song[5] ? p->song[5] : 6;
    p->bpm = (uint16_t)be16(p->song + 6);
    p->bpm100 = (uint32_t)p->bpm * 100 + (p->song[9] < 100 ? p->song[9] : 0);
    p->master = 64;
    p->loop = (uint8_t)loop;
    p->rate = rate;
    p->kstep = rate ? (uint32_t)(((uint64_t)ILB_PAULA_CLOCK << 16) / rate) : 0;
    p->seq_pos = p->row = p->tick = 0;
    p->next_seq = p->next_row = -1;
    p->loops = 0;
    p->tick_left = 0;
    p->shift = (uint8_t)(p->tracks > 16 ? 3 : p->tracks > 8 ? 2 : p->tracks > 4 ? 1 : 0);   /* headroom for the voices summed */
    p->echo_type = p->song[32]; p->echo_depth = p->song[33]; p->echo_level = p->song[36]; p->echo_fb = (int8_t)p->song[37];
    for (i = 0; i < 8; i++) p->echo_fir[i] = (int8_t)p->song[38 + i];
    p->echo_len = 0; p->echo_pos = 0; p->echo_on = 0;
    if (p->echo_type >= 1 && p->echo_type <= 3 && rate && p->echo_buf) {
        uint32_t ms = be16(p->song + 34);
        uint32_t len = (uint32_t)(((uint64_t)rate * (ms ? ms : 1)) / 1000);
        if (!len) len = 1;
        if (len <= p->echo_cap) {
            p->echo_len = len; p->echo_on = 1;
            for (i = 0; i < len * 2; i++) p->echo_buf[i] = 0;
        }
    }
    p->ptstart = p->song[26] & 1;
    p->invtab = be32(p->song + 28) ? p->file + be32(p->song + 28) : 0;
    if (p->invtab) {                             /* the loops as they were */
        const uint8_t *e;
        for (e = p->invtab; be32(e); e += 16) {
            uint8_t *a = (uint8_t *)p->file + be32(e), *b = be32(e + 12) ? (uint8_t *)p->file + be32(e + 12) : a;
            const uint8_t *c = p->file + be32(e + 4);
            uint32_t n = be32(e + 8);
            while (n--) *a++ = *b++ = *c++;
        }
    }
    p->sep = (int8_t)p->song[24];
    if (p->sep < -4 || p->sep > 4) p->sep = 0;
    p->gain = (uint16_t)be16(p->song + 10);
    if (!p->gain) p->gain = (uint16_t)(512 >> p->shift);
    p->filter = 0;
    p->stopped = (uint8_t)(p->seqlen == 0 || p->nblocks == 0);
    calc_tick_len(p);
    tt = p->file + be32(p->song + 20);
    for (i = 0; i < ILB_MAX_TRACKS; i++) {
        IlbVoice *v = &p->v[i];
        uint32_t k;
        uint8_t *z = (uint8_t *)v;
        for (k = 0; k < sizeof *v; k++) z[k] = 0;
        v->hold = v->decay = -1;
        if (i < p->tracks) { v->tvol = tt[2 * i] & 0x7F; v->dry = tt[2 * i] >> 7; v->pan = (int8_t)tt[2 * i + 1]; }
    }
    if (!p->stopped) load_block(p);
    return 1;
}

void ilb_stop(Ilb *p) { uint32_t i; p->stopped = 1; for (i = 0; i < ILB_MAX_TRACKS; i++) { p->v[i].smp = 0; p->v[i].trig = 0; } }

uint32_t ilb_tick_hz100(const Ilb *p) { return p->bpm100 * 2u / 5u; }

/* ProTracker's periods of the instrument, notes 1..36 (NULL = none) */
static const uint8_t *pt_tab(const Ilb *p, const uint8_t *in)
{
    uint32_t off = be32(in + 24) & 0xFFFFFF;
    return off ? p->file + off : 0;
}

/* period of a note for an instrument record */
static int32_t note_period(const Ilb *p, const uint8_t *in, int note)
{
    const uint8_t *tab = pt_tab(p, in);
    int n = note + (int8_t)in[24];
    int32_t k = note - NOTE_BASE;
    uint64_t pc2 = ((uint64_t)be16(in + 16) << 8) | in[22];        /* the period of C-2, 8 fraction bits */
    if (tab && n >= 1 && n <= 36) return (int32_t)be16(tab + 2 * (n - 1));
    if (k >= 0) return (int32_t)((pc2 * dn16[k % 12] + ((uint64_t)1 << (23 + k / 12))) >> (24 + k / 12));
    k = -k;
    return (int32_t)(((pc2 * up12[k % 12] << (k / 12)) + ((uint64_t)1 << 23)) >> 24);
}

/* 15xx: the period times 2^(-d/96), d = the note's fine tune minus the instrument's (that one is already in the period) */
static const uint32_t ftm[32] = { 73562, 73032, 72507, 71985, 71468, 70953, 70443, 69936, 69433, 68933, 68438, 67945, 67456, 66971, 66489, 66011, 65536, 65065, 64596, 64132, 63670, 63212, 62757, 62306, 61858, 61413, 60971, 60532, 60097, 59664, 59235, 58809 };
static int32_t fine_period(int32_t per, int d)
{
    if (d < -16) d = -16;
    if (d > 15) d = 15;
    return (int32_t)(((uint64_t)(uint32_t)per * ftm[d + 16] + 32768) >> 16);
}

static void trigger(Ilb *p, IlbVoice *v, uint32_t offset)
{
    const uint8_t *in = inst_rec(p, v->inst);
    uint32_t len, ls, ll;
    v->swap = 0;
    v->wrec = 0;
    v->moved = 0;
    len = in ? be32(in + 4) : 0;
    if (!len) { v->smp = 0; v->len = 1; return; }
    ls = be32(in + 8); ll = be32(in + 12);
    v->smp = (const int8_t *)(p->file + be32(in));
    v->len = len; v->lstart = ls; v->llen = ll > 2 && ls + ll <= len ? ll : 0;
    v->pos = 0; v->frac = 0;
    if (offset >= len) { if (!v->llen) { v->smp = 0; return; } offset = ls; }     /* past the end: in its loop, as ProTracker */
    v->pos = offset;
    v->trig = 1;
    if ((p->file[5] & ILB_F_WAVE) && v->llen && be16(in + 32) && in[34] && be32(in + 28) < ls) {   /* a moving loop */
        v->lstart = be32(in + 28);
        v->wrec = in;
        v->wcnt = (uint8_t)(in[34] + 1);          /* this tick's wave_tick() takes one off */
    }
}

/* the moving loops, once a tick */
static void wave_tick(Ilb *p)
{
    uint32_t t;
    for (t = 0; t < p->tracks; t++) {
        IlbVoice *v = &p->v[t];
        const uint8_t *in = v->wrec;
        v->moved = 0;
        if (!in || --v->wcnt) continue;
        v->wcnt = in[34];
        v->lstart += be16(in + 32);
        if (v->lstart >= be32(in + 8)) { v->lstart = be32(in + 8); v->wrec = 0; }
        v->moved = 1;
    }
}

int ilb_take_swap(const Ilb *p, IlbVoice *v)
{
    const uint8_t *in = inst_rec(p, v->swap);
    uint32_t len, ls, ll;
    v->swap = 0;
    v->llen = 0;
    v->wrec = 0;
    v->moved = 0;
    if (!in) return 0;
    len = be32(in + 4); ls = be32(in + 8); ll = be32(in + 12);
    if (ll <= 2 || ls + ll > len) return 0;
    v->smp = (const int8_t *)(p->file + be32(in));
    v->len = len; v->lstart = ls; v->llen = ll;
    return 1;
}

/* the voice's new instrument follows the sound that plays; at once if that came to its end */
static void next_smp(Ilb *p, IlbVoice *v)
{
    if (v->smp) { v->swap = v->inst; v->wrec = 0; }
    else if (v->len) trigger(p, v, 0xFFFFFFFFu);
}

/* 23Fy, once per tick but the first of a row (there only where the cell says so: a repeated row): the next byte of the loop is inverted when the speeds added up reach 128 */
static const uint8_t inv_add[16] = { 0, 5, 6, 7, 8, 10, 11, 13, 16, 19, 22, 26, 32, 43, 64, 128 };
static void invert_loop(Ilb *p, IlbVoice *v)
{
    const uint8_t *in, *e = p->invtab;
    uint32_t lp;
    if (!v->inv) return;
    v->inv_cnt = (uint8_t)(v->inv_cnt + inv_add[v->inv]);
    if (v->inv_cnt < 128) return;
    v->inv_cnt = 0;
    in = inst_rec(p, v->inst);
    if (!in || !e) return;
    lp = be32(in) + be32(in + 8);
    for (; be32(e); e += 16) {
        uint8_t *f = (uint8_t *)p->file;
        if (be32(e) != lp) continue;
        if (++v->inv_pos >= be32(e + 8)) v->inv_pos = 0;
        f[lp + v->inv_pos] ^= 0xFF;
        if (be32(e + 12)) f[be32(e + 12) + v->inv_pos] ^= 0xFF;
        return;
    }
}

/* ProTracker's 9xx: the start of the sample moves on from where it is */
static void move_start(Ilb *p, IlbVoice *v)
{
    const uint8_t *in = inst_rec(p, v->inst);
    uint32_t end = 0;
    if (v->start == 0xFFFFFFFFu || !v->last_offset) return;
    if (in) end = be32(in + 12) ? be32(in + 8) + be32(in + 12) : be32(in + 4);
    v->start += v->last_offset;
    if (v->start >= end) v->start = 0xFFFFFFFFu;
}

static int vclamp(int x) { return x < 0 ? 0 : x > 64 ? 64 : x; }

static void volslide(IlbVoice *v, int arg)
{
    if (arg >> 4) v->vol = vclamp(v->vol + (arg >> 4));
    else v->vol = vclamp(v->vol - (arg & 15));
}

static void porta_step(IlbVoice *v)
{
    if (!v->target) return;
    if (v->base < v->target) { v->base += v->porta; if (v->base > v->target) v->base = v->target; }
    else if (v->base > v->target) { v->base -= v->porta; if (v->base < v->target) v->base = v->target; }
    if (v->base == v->target) v->target = 0;
}

static int32_t clamp_period(const IlbVoice *v, int32_t per) { int32_t lo = v->minper ? v->minper : 16; return per < lo ? lo : per > 65535 ? 65535 : per; }

/* OctaMED hold / decay, once per tick: the hold counts down, then the volume falls by decay per tick (0: silence at once).
 * A row that has an instrument without a note, or a note with portamento, sustains the hold. */
static void hold_tick(IlbVoice *v)
{
    if (v->hold == 0) {
        int d = v->decay ? v->decay : v->vol;
        v->vol -= d;
        if (v->vol <= 0) { v->vol = 0; v->hold = v->decay = -1; }
    }
    if (v->hold > 0 && !v->hsus) v->hold--;
}

static void hold_peek(Ilb *p, uint32_t t)
{
    IlbVoice *v = &p->v[t];
    const uint8_t *r;
    uint32_t n, i;
    v->hsus = 0;
    if (v->hold <= 0 || p->row + 1 >= p->rows) return;
    r = p->block + be16(p->block + 2 + 2 * (uint32_t)(p->row + 1));
    n = *r++;
    for (i = 0; i < n; i++) {
        uint8_t m = *r++, note = 0, instr = 0, c1 = 0, c2 = 0;
        if (m & 1) note = *r++;
        if (m & 2) instr = *r++;
        if (m & 4) r++;
        if (m & 8) { c1 = r[0]; r += 2; }
        if (m & 16) { c2 = r[0]; r += 2; }
        if (i == t) {
            if ((!note && instr) || (note && note != NOTE_OFF && (c1 == 0x03 || c2 == 0x03))) v->hsus = 1;
            return;
        }
    }
}

static void set_inst(Ilb *p, IlbVoice *v, uint8_t inst)
{
    const uint8_t *in;
    v->inst = inst;
    in = inst_rec(p, inst);
    v->start = 0; v->inv_pos = 0;
    if (in) v->vol = in[18];
}

/* a note of the row, or one that waited for its tick; the row's effects are in v */
static void note_on(Ilb *p, IlbVoice *v, uint8_t note, int hasinst, uint32_t off)
{
    const uint8_t *in = inst_rec(p, v->inst);
    int k, tp = 0, tr, nn, fd = 0;
    int32_t per;
    if (note == NOTE_OFF) { v->vol = 0; return; }
    if (!in) return;
    for (k = 0; k < 2; k++) if (v->cmd[k] == 0x03 || v->cmd[k] == 0x05) tp = 1;
    tr = (int8_t)in[24]; nn = note + tr;
    if (nn < 1 && in[23] != 1) nn = 1;            /* a sample has a lowest note; a rendered chip instrument has none */
    if (nn > 96) nn = 96;
    per = note_period(p, in, nn - tr);
    for (k = 0; k < 2; k++) {
        if (v->cmd[k] == 0x15) per = fine_period(per, (int8_t)v->arg[k] - (int8_t)in[19]);
        if (v->cmd[k] == 0x0F && v->arg[k] == 0xFD) fd = 1;
    }
    v->minper = in[23];
    per = clamp_period(v, per);
    if (tp && v->base) v->target = per;
    else if (fd) { v->base = per; v->target = 0; }      /* 0FFD: the pitch changes, the sample goes on */
    else {
        v->base = per;
        if (!(v->wave & 0x04)) v->vpos = 0;
        if (!(v->wave & 0x40)) v->tpos = 0;
        trigger(p, v, off);
        if (hasinst) { v->hold = in[20] ? in[20] : -1; v->decay = in[20] ? in[21] : -1; }
    }
}

static void do_row(Ilb *p)
{
    const uint8_t *r = p->block + be16(p->block + 2 + 2 * (uint32_t)p->row);
    uint32_t n = *r++, t;
    for (t = 0; t < p->tracks; t++) {
        IlbVoice *v = &p->v[t];
        uint8_t mask = 0, note = 0, inst = 0, vcol = 0;
        int k, nine = 0;
        uint32_t off = 0;
        v->cmd[0] = v->cmd[1] = 0; v->arg[0] = v->arg[1] = 0;
        if (t < n) {
            mask = *r++;
            if (mask & 0x01) note = *r++;
            if (mask & 0x02) inst = *r++;
            if (mask & 0x04) vcol = *r++;
            if (mask & 0x08) { v->cmd[0] = r[0]; v->arg[0] = r[1]; r += 2; }
            if (mask & 0x10) { v->cmd[1] = r[0]; v->arg[1] = r[1]; r += 2; }
        }
        v->delay = 0; v->cut = 0;             /* a cut past the row's end never comes */
        for (k = 0; k < 2; k++) {
            if (v->cmd[k] == 0x1F && v->arg[k] >> 4) v->delay = v->arg[k] >> 4;
            if (v->cmd[k] == 0x19) { if (v->arg[k]) v->last_offset = (uint32_t)v->arg[k] * 256; off = v->last_offset; nine = p->ptstart; }
        }
        if (mask & 0x20) v->delay = 0;
        if (v->delay) { v->dnote = note; v->dinst = inst; v->dvol = vcol; note = inst = 0; mask &= (uint8_t)~2; }
        if (inst) set_inst(p, v, inst);
        if (mask & 0x20) next_smp(p, v);
        v->retrig = 0;
        if (mask & 0x80) invert_loop(p, v);
        if (p->ptstart) {
            if (nine && note && note != NOTE_OFF) move_start(p, v);
            off = v->start;
        }
        if (note) note_on(p, v, note, (mask & 2) != 0, off);
        if (vcol) v->vol = vclamp(vcol - 1);
        for (k = 0; k < 2; k++) {
            int cmd = v->cmd[k], arg = v->arg[k];
            switch (cmd) {
            case 0x08:
                if (note && note != NOTE_OFF && (mask & 2)) { v->hold = (arg & 15) ? (arg & 15) : -1; v->decay = (arg & 15) ? (arg >> 4) : -1; }
                break;
            case 0x03: case 0x05: if (cmd == 0x03 && arg) v->porta = (uint8_t)arg; break;
            case 0x04: case 0x14:
                if (arg >> 4) v->vspeed = (uint8_t)(arg >> 4);
                if (arg & 15) v->vdepth = (uint8_t)(arg & 15);
                break;
            case 0x07:
                if (arg >> 4) v->tspeed = (uint8_t)(arg >> 4);
                if (arg & 15) v->tdepth = (uint8_t)(arg & 15);
                break;
            case 0x09: if (arg) p->tpl = (uint8_t)(arg > 32 ? 32 : arg); break;
            case 0x0B: p->next_seq = (int16_t)arg; p->next_row = 0; break;
            case 0x0C: v->vol = vclamp(arg); break;
            case 0x0F:
                if (arg == 0x00) { p->next_row = 0; if (p->next_seq < 0) p->next_seq = (int16_t)(p->seq_pos + 1); }
                else if (arg <= 0xF0) { p->bpm = (uint16_t)(arg < 32 ? 32 : arg); p->bpm100 = (uint32_t)p->bpm * 100; calc_tick_len(p); }
                else if (arg == 0xFE) p->stopped = 1;
                else if (arg == 0xFF) { v->smp = 0; v->len = 0; v->trig = 0; }
                else if (arg == 0xF8 || arg == 0xF9) p->filter = (uint8_t)(arg - 0xF7);
                break;
            case 0x1F: if (arg & 15) v->retrig = (uint8_t)(arg & 15); break;
            case 0x23:
                if (arg >> 4 == 3) v->wave = (uint8_t)((v->wave & ~8) | (arg & 15 ? 8 : 0));
                else if (arg >> 4 == 4) v->wave = (uint8_t)((v->wave & ~7) | (arg & 7));
                else if (arg >> 4 == 7) v->wave = (uint8_t)((v->wave & ~0x70) | (arg & 7) << 4);
                else if (arg >> 4 == 15) { v->inv = (uint8_t)(arg & 15); invert_loop(p, v); }
                break;
            case 0x2B: p->bpm = (uint16_t)(240 + arg); p->bpm100 = (uint32_t)p->bpm * 100; calc_tick_len(p); break;
            case 0x2D: if (arg) { uint32_t t = 10u + (arg > 10 ? 10 : arg); p->bpm100 = (390625u + t) / (2u * t); p->bpm = (uint16_t)(p->bpm100 / 100); calc_tick_len(p); } break;
            case 0x2C: if (arg >= 8) { p->bpm100 = ((uint32_t)arg * 100000u + 132u) / 264u; p->bpm = (uint16_t)(p->bpm100 / 100); calc_tick_len(p); } break;
            case 0x2E: { int pn = (int8_t)arg; v->pan = (int8_t)(pn < -16 ? -16 : pn > 16 ? 16 : pn); break; }
            case 0x11: v->base = clamp_period(v, v->base - arg); break;
            case 0x12: v->base = clamp_period(v, v->base + arg); break;
            case 0x18: if (arg) v->cut = (uint8_t)arg; else v->vol = 0; break;
            case 0x1A: v->vol = vclamp(v->vol + arg); break;
            case 0x1B: v->vol = vclamp(v->vol - arg); break;
            case 0x1D: p->next_row = (int16_t)arg; if (p->next_seq < 0) p->next_seq = (int16_t)(p->seq_pos + 1); break;
            }
        }
        if (nine) move_start(p, v);
        if ((mask & 0x40) && v->inst) trigger(p, v, v->start);
        v->period = v->base;
        hold_peek(p, t);
        if (v->hold >= 0) hold_tick(v);
        v->vout = v->vol;
    }
}

/* ProTracker's waveforms: 0 sine, 1 ramp, 2 and 3 square; the second half is subtracted */
static int wave_at(int type, int pos, int second)
{
    type &= 3;
    if (!type) return sine_tab[pos & 31];
    if (type == 1) return second ? 255 - ((pos & 31) << 3) : (pos & 31) << 3;
    return 255;
}

/* tone portamento; with glissando (2331) what is heard is the semitone at the pitch or just above: returned as an offset */
static int32_t porta_tick(Ilb *p, IlbVoice *v, int32_t arp)
{
    const uint8_t *in = inst_rec(p, v->inst);
    int lo = 1, hi = 96, tr;
    if (!v->target) return arp;
    porta_step(v);
    if (!(v->wave & 8) || !in) return arp;
    tr = (int8_t)in[24];
    while (lo < hi) {
        int n = (lo + hi) / 2;
        if (note_period(p, in, n - tr) <= v->base) hi = n; else lo = n + 1;
    }
    return note_period(p, in, lo - tr) - v->base;
}

/* x semitones over the pitch: up ProTracker's table from its first note that is not over it, if there is a table and the note is in it */
static int32_t arpeggio(const Ilb *p, const IlbVoice *v, int x)
{
    const uint8_t *in = inst_rec(p, v->inst), *tab = in ? pt_tab(p, in) : 0;
    int n = 0;
    if (tab) {
        while (n < 36 && (int32_t)be16(tab + 2 * n) > v->base) n++;
        if (n + x < 36) return (int32_t)be16(tab + 2 * (n + x));
    }
    return (int32_t)(((uint32_t)v->base * dn16[x]) >> 16);
}

static void tick_fx(Ilb *p, IlbVoice *v)
{
    int k;
    int32_t vib = 0, arp = 0, trem = 0;
    invert_loop(p, v);
    if (v->delay && p->tick == v->delay) {
        v->delay = 0;
        if (v->dinst) set_inst(p, v, v->dinst);
        if (v->dnote) note_on(p, v, v->dnote, v->dinst != 0, v->start);
        if (v->dvol) v->vol = vclamp(v->dvol - 1);
    }
    for (k = 0; k < 2; k++) {
        int cmd = v->cmd[k], arg = v->arg[k];
        switch (cmd) {
        case 0x00:
            if (arg) {
                int ph = p->tick % 3, x = ph == 1 ? arg >> 4 : ph == 2 ? arg & 15 : 0;
                if (x) arp = arpeggio(p, v, x) - v->base;
            }
            break;
        case 0x01: v->base = clamp_period(v, v->base - arg); break;
        case 0x02: v->base = clamp_period(v, v->base + arg); break;
        case 0x03: arp = porta_tick(p, v, arp); break;
        case 0x05: arp = porta_tick(p, v, arp); volslide(v, arg); break;
        case 0x04: case 0x14: case 0x06: {
            int d = wave_at(v->wave, v->vpos, v->vpos & 32) * v->vdepth;
            d = cmd == 0x14 ? (d + 256) >> 9 : d >> 7;      /* the fine one to the nearest period: cut, a depth of 2 would do nothing */
            vib = (v->vpos & 32) ? -d : d;
            v->vpos = (uint8_t)((v->vpos + v->vspeed) & 63);
            if (cmd == 0x06) volslide(v, arg);
            break;
        }
        case 0x07: {
            int d = (wave_at(v->wave >> 4, v->tpos, v->vpos & 32) * v->tdepth) >> 6;      /* (the ramp looks at the vibrato's half: ProTracker's slip) */
            trem = (v->tpos & 32) ? -d : d;
            v->tpos = (uint8_t)((v->tpos + v->tspeed) & 63);
            break;
        }
        case 0x0A: case 0x0D: volslide(v, arg); break;
        }
    }
    if (v->cut && p->tick == v->cut) { v->vol = 0; v->cut = 0; }
    if (v->retrig && p->tick % v->retrig == 0 && v->inst) trigger(p, v, v->start);
    if (v->hold >= 0) hold_tick(v);
    v->period = clamp_period(v, v->base + vib + arp);
    v->vout = vclamp(v->vol + trem);
}

static void advance(Ilb *p)
{
    if (p->next_seq < 0 && p->next_row < 0) {
        if (++p->row >= p->rows) { p->row = 0; p->seq_pos++; }
    } else {
        p->seq_pos = (uint16_t)(p->next_seq >= 0 ? p->next_seq : p->seq_pos + 1);
        p->row = (uint16_t)(p->next_row >= 0 ? p->next_row : 0);
    }
    p->next_seq = p->next_row = -1;
    if (p->seq_pos >= p->seqlen) {
        p->loops++;
        if (p->loop) { p->seq_pos = 0; p->row = 0; }
        else { p->stopped = 1; return; }
    }
    load_block(p);
}

void ilb_tick(Ilb *p)
{
    uint32_t t;
    if (p->stopped) return;
    if (p->tick == 0) do_row(p);
    else for (t = 0; t < p->tracks; t++) tick_fx(p, &p->v[t]);
    if (p->file[5] & ILB_F_WAVE) wave_tick(p);
    if (++p->tick >= p->tpl) { p->tick = 0; advance(p); }
}

uint32_t ilb_echo_frames(const Ilb *p, int song, uint32_t rate)
{
    const uint8_t *s;
    uint32_t ms, len;
    if (!p->file || song < 0 || song >= p->file[6]) return 0;
    s = p->file + be32(p->file + be32(p->file + 8) + 4 * (uint32_t)song);
    if (s[32] < 1 || s[32] > 3) return 0;
    ms = be16(s + 34);
    len = (uint32_t)(((uint64_t)rate * (ms ? ms : 1)) / 1000);
    return len ? len : 1;
}

void ilb_set_echo_buffer(Ilb *p, int32_t *buf, uint32_t frames) { p->echo_buf = buf; p->echo_cap = frames; }

static int32_t eclip(int32_t v, int32_t lim) { return v > lim ? lim : v < -lim ? -lim : v; }

/* y[n] = x[n] + y[n - D] / 2^depth (type 2: the delayed sides are swapped) */
static void echo_plain(Ilb *p, uint32_t n)
{
    int32_t *acc = p->acc;
    uint32_t pos = p->echo_pos, i;
    int sh = p->echo_depth < 1 ? 1 : p->echo_depth > 9 ? 9 : p->echo_depth, cross = p->echo_type == 2;
    for (i = 0; i < n; i++, acc += 2) {
        int32_t *e = p->echo_buf + pos * 2;
        int32_t dl = cross ? e[1] : e[0], dr = cross ? e[0] : e[1];
        int32_t yl = eclip(acc[0] + (dl >> sh), 0x3fffffff), yr = eclip(acc[1] + (dr >> sh), 0x3fffffff);
        e[0] = yl; e[1] = yr;
        acc[0] = yl; acc[1] = yr;
        if (++pos >= p->echo_len) pos = 0;
    }
    p->echo_pos = pos;
}

/* the SNES echo: e = FIR(line[n - D ..]); y = x + e * level; line[n] = x + e * feedback */
static void echo_snes(Ilb *p, uint32_t n)
{
    int32_t *acc = p->acc;
    uint32_t pos = p->echo_pos, len = p->echo_len, i, off[8], frac[8], step;
    int c, k, plain;
    step = (uint32_t)(((uint64_t)p->rate << 8) / 32000);
    for (k = 0; k < 8; k++) { off[k] = (k * step) >> 8; frac[k] = (k * step) & 255; }
    plain = off[7] + 2 > len;
    for (k = 1; k < 8; k++) if (p->echo_fir[k]) break;
    if (k == 8) plain = 1;
    for (i = 0; i < n; i++, acc += 2) {
        int32_t *line = p->echo_buf + pos * 2;
        int32_t e[2];
        if (plain) {
            for (c = 0; c < 2; c++) e[c] = (line[c] >> 7) * p->echo_fir[0];
        } else {
            e[0] = e[1] = 0;
            for (k = 0; k < 8; k++) {
                uint32_t a, b;
                if (!p->echo_fir[k]) continue;
                a = pos + off[k]; if (a >= len) a -= len;
                b = a + 1; if (b >= len) b = 0;
                for (c = 0; c < 2; c++) {
                    int32_t s = p->echo_buf[a * 2 + c];
                    s += ((p->echo_buf[b * 2 + c] - s) >> 8) * (int32_t)frac[k];
                    e[c] += (s >> 7) * p->echo_fir[k];
                }
            }
        }
        for (c = 0; c < 2; c++) {
            int32_t x = acc[c], v = eclip(e[c], 0x1fffffff);
            line[c] = eclip(x + (v >> 7) * p->echo_fb, 0x1fffffff);
            acc[c] = eclip(x + (v >> 7) * (int32_t)p->echo_level, 0x1fffffff);
        }
        if (++pos >= len) pos = 0;
    }
    p->echo_pos = pos;
}

/* ---- software mixer ---- */
static void mix_voice(Ilb *p, IlbVoice *v, uint32_t n)
{
    int32_t vol, lv, rv;
    uint32_t pos, frac, end, sint, sfrac, i;
    int32_t *o = p->acc;
    if (!v->smp || !v->step) return;
    vol = (v->vout * v->tvol * p->master) >> 12;      /* 0..64 */
    lv = ((vol * (16 - v->pan) >> 4) * (int32_t)p->gain) >> 8;      /* gains, the song's mix gain folded in */
    rv = ((vol * (16 + v->pan) >> 4) * (int32_t)p->gain) >> 8;
    pos = v->pos; frac = v->frac;
    sint = v->step >> 16; sfrac = v->step & 0xFFFF;
    end = v->llen ? v->lstart + v->llen : v->len;
    for (i = 0; i < n; i++) {
        int32_t s;
        if (pos >= end) {
            if (v->swap) {
                pos -= end;
                if (!ilb_take_swap(p, v)) { v->smp = 0; break; }
                while (pos >= v->llen) pos -= v->llen;
                pos += v->lstart; end = v->lstart + v->llen;
            } else if (v->llen) pos -= v->llen;
            else { v->smp = 0; break; }
        }
        s = v->smp[pos];
        o[0] += s * lv;
        o[1] += s * rv;
        o += 2;
        frac += sfrac;
        pos += sint + (frac >> 16);
        frac &= 0xFFFF;
    }
    v->pos = pos; v->frac = frac;
}

void ilb_set_linear(Ilb *p, int on) { p->linear = on != 0; }

/* The same with a straight line between two samples. The sums have 8 more bits (a fraction). The multiplications are done once
 * for each sample of the source; from there to the next one the two sides only add. (ilb_play.s does the same, bit for bit.) */
static void mix_linear(Ilb *p, IlbVoice *v, uint32_t n)
{
    int32_t vol, lv, rv;
    uint32_t pos, frac, end, sint, sfrac;
    int32_t *o = p->acc;
    if (!v->smp || !v->step) return;
    vol = (v->vout * v->tvol * p->master) >> 12;
    lv = ((vol * (16 - v->pan) >> 4) * (int32_t)p->gain) >> 8;
    rv = ((vol * (16 + v->pan) >> 4) * (int32_t)p->gain) >> 8;
    pos = v->pos; frac = v->frac;
    sint = v->step >> 16; sfrac = v->step & 0xFFFF;
    end = v->llen ? v->lstart + v->llen : v->len;
    while (n) {
        int32_t s, d, xl, xr;
        if (pos >= end) {
            if (v->swap) {
                pos -= end;
                if (!ilb_take_swap(p, v)) { v->smp = 0; break; }
                while (pos >= v->llen) pos -= v->llen;
                pos += v->lstart; end = v->lstart + v->llen;
            } else if (v->llen) pos -= v->llen;
            else { v->smp = 0; break; }
        }
        s = v->smp[pos];                              /* the next one: after a loop's end its start, after the sound silence */
        d = (pos + 1 < end ? v->smp[pos + 1] : v->swap ? s : v->llen ? v->smp[v->lstart] : 0) - s;
        s = s * 256 + ((d * (int32_t)(frac >> 1)) >> 7);
        xl = s * lv; xr = s * rv;
        if (!sint) {
            int32_t il, ir;
            d = (d * (int32_t)(sfrac >> 1)) >> 8;
            il = d * lv * 2; ir = d * rv * 2;
            do {
                o[0] += xl; o[1] += xr; o += 2;
                xl += il; xr += ir;
                frac += sfrac;
            } while (--n && frac < 0x10000);
            pos += frac >> 16;
        } else {
            o[0] += xl; o[1] += xr; o += 2;
            n--;
            frac += sfrac;
            pos += sint + (frac >> 16);
        }
        frac &= 0xFFFF;
    }
    v->pos = pos; v->frac = frac;
}
/* the sums without their fraction, and back */
static void linear_down(Ilb *p, uint32_t n) { uint32_t i; for (i = 0; i < n * 2; i++) p->acc[i] = (p->acc[i] + 128) >> 8; }
static void linear_up(Ilb *p, uint32_t n) { uint32_t i; for (i = 0; i < n * 2; i++) p->acc[i] = eclip(p->acc[i], 0x7fffff) * 256; }

void ilb_mix(Ilb *p, int16_t *out, uint32_t frames)
{
    while (frames) {
        uint32_t n, t, i;
        if (p->stopped && !p->tick_left) {            /* the tail: silence */
            for (i = 0; i < frames * 2; i++) out[i] = 0;
            return;
        }
        if (p->tick_left < 256) {
            ilb_tick(p);
            p->tick_left += p->tick_len;
            for (t = 0; t < p->tracks; t++) {
                IlbVoice *v = &p->v[t];
                v->trig = 0;
                v->step = v->period > 0 ? p->kstep / (uint32_t)v->period : 0;
            }
        }
        n = p->tick_left >> 8;
        if (n > frames) n = frames;
        if (!n) n = 1;
        if (n > ILB_CHUNK) n = ILB_CHUNK;
        p->tick_left = p->tick_left > (n << 8) ? p->tick_left - (n << 8) : 0;
        for (i = 0; i < n * 2; i++) p->acc[i] = 0;
        {   /* the voices sent to the echo, the echo, then the dry ones (with no echo: all in one pass) */
            int pass;
            for (pass = 0; pass < 2; pass++) {
                for (t = 0; t < p->tracks; t++)
                    if ((p->echo_on ? p->v[t].dry : 0) == pass) { if (p->linear) mix_linear(p, &p->v[t], n); else mix_voice(p, &p->v[t], n); }
                if (pass || !p->echo_on) break;
                if (p->linear) linear_down(p, n);
                if (p->echo_type == 3) echo_snes(p, n); else echo_plain(p, n);
                if (p->linear) linear_up(p, n);
            }
            if (p->linear) linear_down(p, n);
        }
        if (p->sep) {
            int sh = 5 - (p->sep > 0 ? p->sep : -p->sep);
            for (i = 0; i < n; i++) {
                int32_t l = p->acc[i * 2], r = p->acc[i * 2 + 1];
                if (p->sep > 0) { p->acc[i * 2] = l - (r >> sh); p->acc[i * 2 + 1] = r - (l >> sh); }
                else { p->acc[i * 2] = l + (r >> sh); p->acc[i * 2 + 1] = r + (l >> sh); }
            }
        }
        for (i = 0; i < n * 2; i++) { int32_t a = p->acc[i]; out[i] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a); }
        out += n * 2;
        frames -= n;
    }
}
