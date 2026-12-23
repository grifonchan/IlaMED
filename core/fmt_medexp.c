/*
 * IlaMED - OctaMED module export (MMD3). See fmt_medexp.h.
 *
 * Written from the behaviour fmt_med.c reads (the inverse of its rules), not from any OctaMED code:
 *  - notes: the file note is val = note + shift + 24 where shift brings the instrument's sample rate onto OctaMED's
 *    (Mix: C-2 = 8372 Hz, hardware mode: 8287 Hz, Paula period 428 on PAL) in whole semitones, the rest goes into the finetune;
 *  - notes above what OctaMED can play (Mix C-5, hardware C-4) lower the instrument by whole octaves: its sample is
 *    halved, the notes go down 12 per octave;
 *  - one effect column + the volume + the second effect column become the cell command and up to two extra pages.
 *
 * License: GPL-2.0-or-later
 */
#include "fmt_medexp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define F_VOLHEX   0x10
#define F_STSLIDE  0x20
#define F_8CHANNEL 0x40
#define F2_BPM     0x20
#define F2_MIX     0x80
#define F3_FREEPAN 0x02
#define IFLG_LOOP  0x01
#define IFLG_EXTPRESET 0x02
#define MED_MIX_C2 8372.0
#define MED_HW_C2  8287.0          /* period 428 on a PAL Amiga: OctaMED's hardware mode, measured */
#define IEXT_SZ    20
#define IINFO_SZ   40

typedef struct {
    int      kind;            /* 0 none, 1 sample, 2 midi only */
    int      shift;           /* whole semitones added to the notes (rate onto OctaMED's, minus 12 per octave lowered) */
    int      octs;            /* octaves the sample is halved */
    int      fine;            /* finetune of the file, -8..7 */
    double   resid;           /* semitones the finetune steps (1/8) leave out: the sample is resampled by them */
    int      maxn, minn;      /* highest and lowest note + T + shift used (before lowering) */
    int      used;
    int16_t *data;            /* the sample as written (NULL = the instrument's own) */
    uint32_t len, ls, ll;
    int      bits;
} Ins;

/* Plain C maths (no libm: the FamiOS build has none) */
static double dfloor(double v) { long i = (long)v; return (double)(v < (double)i ? i - 1 : i); }
static double dabs(double v) { return v < 0 ? -v : v; }
/* 12 * log2(ratio): whole octaves by scaling, the rest by the nearest of the twelve semitone ratios and a short series */
static double semitones(double ratio)
{
    static const double t[13] = { 1.0, 1.0594630943593, 1.1224620483094, 1.1892071150027, 1.2599210498949, 1.3348398541700,
                                  1.4142135623731, 1.4983070768767, 1.5874010519682, 1.6817928305074, 1.7817974362807,
                                  1.8877486253634, 2.0 };
    double oct = 0, x, ln;
    int k = 0;
    if (ratio <= 0) return 0;
    while (ratio >= 2.0) { ratio /= 2.0; oct += 12; }
    while (ratio < 1.0) { ratio *= 2.0; oct -= 12; }
    while (k < 11 && ratio >= t[k + 1]) k++;
    x = ratio / t[k] - 1.0;
    ln = x - x * x / 2 + x * x * x / 3 - x * x * x * x / 4;
    return oct + k + ln / 0.0577622650466621;
}

static void put16(IlaBuf *b, uint32_t off, uint32_t v) { b->data[off] = (uint8_t)(v >> 8); b->data[off + 1] = (uint8_t)v; }
static void put32(IlaBuf *b, uint32_t off, uint32_t v) { put16(b, off, v >> 16); put16(b, off + 2, v & 0xFFFF); }
static void align4(IlaBuf *b) { while (b->size & 3) buf_u8(b, 0); }

static int cmd_ok(int c)
{
    return (c >= 0x00 && c <= 0x1F) || c == 0x20 || c == 0x21 || c == 0x22 || c == 0x2E || c == 0x2F || (c >= 0x31 && c <= 0x3F);
}

typedef struct { uint8_t cmd, arg; } Fx;

/* one IlaMED command to the OctaMED (cmd, param) of the file; returns 0 when it has none */
/* the 0Fxx value of a BPM in a file whose tempo scale is rpb (BPM = value * rpb / 4); inexact: 1 when it had to round */
/* OctaMED 8-channel mode, tempo 1-10: a tick lasts 1.28 ms x (10 + tempo) (measured on SoundStudio 1.03c), BPM 177.6 .. 97.7 */
#define TEMPO8(k) (1953.125 / (10 + (k)))
static int tempo_value(double bpm, int rpb, int *inexact, int *clamped)
{
    int v;
    if (rpb == 0) {                            /* 8-channel mode: the nearest of its ten tempos */
        int k, best = 0;
        for (k = 1; k < 10; k++) if (dabs(TEMPO8(k + 1) - bpm) < dabs(TEMPO8(best + 1) - bpm)) best = k;
        *inexact = dabs(TEMPO8(best + 1) - bpm) > 0.005;
        *clamped = 0;
        return best + 1;
    }
    v = (int)dfloor(4.0 * bpm / rpb + 0.5);
    *inexact = dabs(v * rpb / 4.0 - bpm) > 0.005;
    *clamped = v > 240;
    if (v > 240) v = 240;
    if (v < 3) v = 3;
    return v;
}

static int out_fx(const SubSong *u, int hw, int rpb, int cmd, int arg, Fx *f, MedExportReport *rep)
{
    int ix, cl;
    f->cmd = (uint8_t)cmd; f->arg = (uint8_t)arg;
    if (!cmd && !arg) return 0;
    if (cmd == 0x2D) {                                                  /* OctaMED 8-channel tempo */
        if (!arg) return 0;
        f->cmd = 0x0F;
        if (rpb == 0) f->arg = (uint8_t)(arg > 10 ? 10 : arg);
        else { f->arg = (uint8_t)tempo_value(TEMPO8(arg > 10 ? 10 : arg), rpb, &ix, &cl); if (cl) rep->tempo_clamped++; }
        return 1;
    }
    if (cmd == 0x2B || (cmd == 0x0F && arg >= 3 && arg <= 0xF0)) {      /* tempo, on the scale of the file */
        f->cmd = 0x0F;
        f->arg = (uint8_t)tempo_value(cmd == 0x2B ? 240.0 + arg : (double)arg, rpb, &ix, &cl);
        if (cl) rep->tempo_clamped++;
        return 1;
    }
    if (cmd == 0x2C) { rep->cmd_dropped[cmd]++; return 0; }
    if (!cmd_ok(cmd)) { rep->cmd_dropped[cmd & 255]++; return 0; }
    if (cmd == 0x04 && !(u->flags & SONGF_MED_MIX)) f->cmd = 0x14;   /* hardware mode: ProTracker depth is 14 */
    if (cmd == 0x0F && arg > 0 && arg < 3) return 0;                  /* not a tempo, not a command */
    (void)hw;
    return 1;
}

/* the sample a song writes for instrument i, with the shift that puts the notes right */
static void plan_instr(const Song *s, int hw, int i, Ins *x)
{
    const Instrument *in = &s->instr[i];
    double rate = in->smp.base_rate ? (double)in->smp.base_rate : 8363.0, target = hw ? MED_HW_C2 : MED_MIX_C2, sh, fr;
    int si;
    memset(x, 0, sizeof *x);
    x->maxn = -1000; x->minn = 1000;
    if (in->midi_ch) x->kind = 2;
    if (in->smp.data && in->smp.length > 1) x->kind = x->kind ? x->kind : 1;
    if (x->kind != 1) return;
    sh = semitones(rate / target);
    si = (int)dfloor(sh + 0.5);
    fr = sh - si;
    x->shift = si + in->transpose;               /* the instrument's transposition goes along (it is the file's transpose) */
    x->fine = in->finetune + (int)dfloor(fr * 8.0 + 0.5);
    if (x->fine < -8) x->fine = -8;
    if (x->fine > 7) x->fine = 7;
    x->resid = fr - (x->fine - in->finetune) / 8.0;
}

/* 2^(st/12) for small st (|st| < 1): exp series of st * ln2 / 12 */
static double semis_ratio(double st)
{
    double y = st * 0.0577622650466621, r = 1, term = 1;
    int k;
    for (k = 1; k < 8; k++) { term *= y / k; r += term; }
    return r;
}

/* the sample played resid semitones higher at the same rate (linear interpolation) */
static int16_t *retune_sample(int16_t *d, uint32_t len, double resid, uint32_t *outlen)
{
    double q = semis_ratio(resid), pos;
    uint32_t n = (uint32_t)(len / q), k;
    int16_t *o;
    if (n < 2) { *outlen = len; return d; }
    o = (int16_t *)malloc(n * sizeof(int16_t));
    if (!o) { *outlen = len; return d; }
    for (k = 0; k < n; k++) {
        uint32_t i;
        double fr;
        pos = k * q; i = (uint32_t)pos; fr = pos - i;
        o[k] = (int16_t)(i + 1 < len ? d[i] + (d[i + 1] - d[i]) * fr : d[i < len ? i : len - 1]);
    }
    free(d);
    *outlen = n;
    return o;
}

/* halve the sample octs times (mean of pairs) */
static int16_t *lower_sample(const int16_t *d, uint32_t len, int octs, uint32_t *outlen)
{
    uint32_t n = len, k;
    int16_t *a = (int16_t *)malloc((len ? len : 1) * sizeof(int16_t)), *b;
    if (!a) return NULL;
    memcpy(a, d, len * sizeof(int16_t));
    while (octs-- > 0 && n > 2) {
        uint32_t m = n / 2;
        b = (int16_t *)malloc((m ? m : 1) * sizeof(int16_t));
        if (!b) { free(a); return NULL; }
        for (k = 0; k < m; k++) b[k] = (int16_t)(((int)a[2 * k] + (int)a[2 * k + 1]) / 2);
        free(a); a = b; n = m;
    }
    *outlen = n;
    return a;
}

/* raise the sample octs octaves (x2 each, linear interpolation) */
static int16_t *raise_sample(const int16_t *d, uint32_t len, int octs, uint32_t *outlen)
{
    uint32_t n = len, k;
    int16_t *a = (int16_t *)malloc((len ? len : 1) * sizeof(int16_t)), *b;
    if (!a) return NULL;
    memcpy(a, d, len * sizeof(int16_t));
    while (octs-- > 0 && n > 1 && n < (1u << 23)) {
        b = (int16_t *)malloc(n * 2 * sizeof(int16_t));
        if (!b) { free(a); return NULL; }
        for (k = 0; k < n; k++) { b[2 * k] = a[k]; b[2 * k + 1] = (int16_t)(((int)a[k] + (int)a[k + 1 < n ? k + 1 : k]) / 2); }
        free(a); a = b; n *= 2;
    }
    *outlen = n;
    return a;
}

static void put_name(IlaBuf *b, const char *s, int n)
{
    char t[64];
    memset(t, 0, sizeof t);
    {   /* the name, cut to n bytes, zero-padded */
        size_t l = strlen(s), m = (size_t)n < sizeof t ? (size_t)n : sizeof t - 1;
        memcpy(t, s, l < m ? l : m);
    }
    buf_put(b, t, (uint32_t)n);
}

/* One module for a song, appended at the end of out; returns its offset (the header) or 0xFFFFFFFF on failure. nextpatch:
 * the offset of the nextmod field is stored for the caller. */
static uint32_t write_module(IlaBuf *out, const Song *s, const SubSong *u, int ver, int hw8, int nsongs, uint32_t *nextfield, MedExportReport *rep)
{
    uint32_t base, hdr_song, sh, blkarr, smparr, ext, pst, pseq, sect, tvol, tpan, bi_off, names;
    int hw = !(u->flags & SONGF_MED_MIX) || ver < 2, tracks = u->tracks, nb = u->num_blocks, i, b, r, t;
    static Ins ins[MAX_INSTR + 1];
    uint32_t blkoff[MAX_BLOCKS], iinfo, iext, snm, dump_off = 0, cmd3x = 0, instoff[64];
    int highest = 0, last_i[MAX_TRACKS], carry_i[MAX_TRACKS], medrpb = 4, deftempo = 125;
    int limit, voff, vmin, ch8;
    /* OctaMED's hardware mode plays 4 tracks, or 5 to 8 in its 8-channel mode (song flag 0x40); more need Mix */
    /* 5-8 tracks: Mix keeps the BPM (the 8-channel mode has only ten tempos), unless the caller asked for the 8-channel mode */
    if (hw && tracks > 4 && ver >= 2 && !(hw8 && tracks <= 8)) { hw = 0; rep->mix_forced++; }
    if (hw && tracks > 8) rep->hw_over_8++;
    ch8 = hw && tracks >= 5 && tracks <= 8;
    /* file note = note + voff: Mix mode of MMD3 counts from 24 below, the hardware mode (any version) is ProTracker's
     * (1 = C-1, 13 = C-2 at period 428, 36 the highest), as measured on OctaMED SoundStudio 1.03c */
    limit = hw ? 36 : 48;
    voff = ver == 3 && !hw ? 24 : 0;
    vmin = voff ? -23 : 1;
    int nseq = u->seq_len > 0 ? u->seq_len : 1;

    base = out->size;
    if (base & 3) return 0xFFFFFFFFu;
    for (i = 1; i <= MAX_INSTR; i++) plan_instr(s, hw, i, &ins[i]);

    /* pass 1: which instruments the song uses and how high their notes go */
    for (t = 0; t < MAX_TRACKS; t++) carry_i[t] = 0;
    for (b = 0; b < nb; b++) {
        const Block *bl = u->blocks[b];
        if (!bl) continue;
        for (t = 0; t < MAX_TRACKS; t++) last_i[t] = carry_i[t];
        for (r = 0; r < bl->rows; r++)
            for (t = 0; t < tracks && t < bl->tracks; t++) {
                const Cell *c = &bl->cells[(size_t)r * bl->tracks + t];
                int ci = c->instr ? c->instr : last_i[t];
                if (c->instr) { last_i[t] = c->instr; carry_i[t] = c->instr; ins[c->instr].used = 1; }
                if (c->note >= 1 && c->note <= NOTE_MAX && ci > 0 && ci <= MAX_INSTR && ins[ci].kind == 1) {
                    int n = c->note + ins[ci].shift;
                    if (n > ins[ci].maxn) ins[ci].maxn = n;
                    if (n < ins[ci].minn) ins[ci].minn = n;
                }
            }
    }
    for (i = 1; i <= MAX_INSTR; i++) {
        Ins *x = &ins[i];
        const Instrument *in = &s->instr[i];
        if (i > 63) { if (x->used) rep->instr_over_63++; x->kind = 0; continue; }
        if (!x->used && !(x->kind == 2)) { x->kind = 0; continue; }
        if (x->kind == 0 && x->used && in->type == INST_EMPTY) rep->empty_used++;
        if (x->kind == 1) {
            x->octs = x->maxn > limit ? (x->maxn - limit + 11) / 12 : 0;
            if (x->octs > 6) x->octs = 6;
            if (x->minn < 1000 && x->minn - 12 * x->octs < vmin) {      /* notes below the file's range: the sample goes up */
                int q = (vmin - (x->minn - 12 * x->octs) + 11) / 12;
                x->octs -= q > 3 ? 3 : q;
            }
            x->shift -= 12 * x->octs;
            x->data = x->octs >= 0 ? lower_sample(in->smp.data, in->smp.length, x->octs, &x->len)
                                   : raise_sample(in->smp.data, in->smp.length, -x->octs, &x->len);
            if (!x->data) return 0xFFFFFFFFu;
            if (x->octs) rep->octave_lowered++;
            if (x->octs >= 0) { x->ls = in->smp.loop_start >> x->octs; x->ll = in->smp.loop_len >> x->octs; }
            else { x->ls = in->smp.loop_start << -x->octs; x->ll = in->smp.loop_len << -x->octs; }
            if (dabs(x->resid) > 0.002) {         /* the pitch the finetune steps cannot reach */
                uint32_t before = x->len;
                double q = semis_ratio(x->resid);
                x->data = retune_sample(x->data, x->len, x->resid, &x->len);
                if (x->len != before) { x->ls = (uint32_t)(x->ls / q); x->ll = (uint32_t)(x->ll / q); }
            }
            if (x->ls >= x->len) x->ll = 0;
            if (x->ls + x->ll > x->len) x->ll = x->len - x->ls;
            if (x->ll < 2) x->ll = 0;
            x->bits = in->smp.bits == 16 ? 16 : 8;
            if (in->type == INST_CHIP) rep->chip_as_sample++;
            if (in->synth) rep->synth_as_sample++;
        }
        if (x->kind) highest = i;
    }
    if (highest > rep->instruments) rep->instruments = highest;

    /* header (52 bytes) and song (63 samples + 284) */
    buf_put(out, ver == 3 ? "MMD3" : ver == 2 ? "MMD2" : "MMD1", 4);
    buf_be32(out, 0);                          /* modlen */
    hdr_song = out->size; buf_be32(out, 0);    /* song */
    buf_be16(out, 0); buf_be16(out, 0);        /* psecnum, pseq */
    blkarr = out->size; buf_be32(out, 0);
    buf_u8(out, 0); buf_zero(out, 3);          /* mmdflags */
    smparr = out->size; buf_be32(out, 0);
    buf_be32(out, 0);
    ext = out->size; buf_be32(out, 0);
    buf_be32(out, 0);
    buf_zero(out, 2 * 5);                      /* pstate pblock pline pseqnum actplayline */
    buf_u8(out, 0); buf_u8(out, (uint8_t)(nsongs > 0 ? nsongs - 1 : 0));     /* counter, extra_songs */
    put32(out, hdr_song, out->size);                   /* the song follows the header */
    sh = out->size + 63 * 8;
    for (i = 1; i <= 63; i++) {                /* MMD0Sample */
        const Ins *x = &ins[i];
        const Instrument *in = &s->instr[i];
        uint32_t rep_w = 0, replen_w = 1;
        if (x->kind == 1 && x->ll) { rep_w = (x->ls / 2) > 65535 ? 65535 : x->ls / 2; replen_w = (x->ll / 2) < 2 ? 2 : (x->ll / 2) > 65535 ? 65535 : x->ll / 2; }
        buf_be16(out, (uint16_t)rep_w); buf_be16(out, (uint16_t)replen_w);
        buf_u8(out, x->kind ? (uint8_t)in->midi_ch : 0);
        buf_u8(out, x->kind ? (uint8_t)(in->midi_preset & 0xFF) : 0);
        buf_u8(out, x->kind ? (uint8_t)(in->volume > 64 ? 64 : in->volume) : 0);
        buf_u8(out, 0);                        /* the transposition is in the notes */
    }
    buf_be16(out, (uint16_t)nb);               /* numblocks */
    pst = sect = tvol = tpan = 0;
    if (ver >= 2) {
        buf_be16(out, 1);                      /* songlen = sections */
        pst = out->size; buf_be32(out, 0);     /* playseqtable */
        sect = out->size; buf_be32(out, 0);    /* sectiontable */
        tvol = out->size; buf_be32(out, 0);
        buf_be16(out, (uint16_t)tracks);
        buf_be16(out, 1);                      /* numpseqs */
        tpan = out->size; buf_be32(out, 0);
        buf_be32(out, 1 | (hw ? 0 : F3_FREEPAN));    /* flags3: stereo (bit 0) and, in Mix mode, free pan */
        {
            uint32_t g = u->mix_gain ? u->mix_gain : 100;
            if (!hw) g *= 2;
            if (g > 800) g = 800;
            buf_be16(out, (uint16_t)g);        /* voladj */
        }
        buf_be16(out, (uint16_t)tracks);       /* channels: OctaMED's Mix mode plays this many (0 is not "all") */
        buf_u8(out, (uint8_t)(u->echo_type == 1 || u->echo_type == 2 ? u->echo_type : 0));
        buf_u8(out, (uint8_t)(u->echo_type == 1 || u->echo_type == 2 ? u->echo_depth : 0));
        buf_be16(out, (uint16_t)u->echo_ms);
        buf_u8(out, (uint8_t)(int8_t)u->med_sep);
        buf_zero(out, 223);
    } else {                                   /* MMD1: the block numbers of the order, one byte each */
        int k;
        buf_be16(out, (uint16_t)(nseq > 256 ? 256 : nseq));
        for (k = 0; k < 256; k++) buf_u8(out, (uint8_t)(k < nseq && u->seq_len > 0 ? u->seq[k] : 0));
        if (nseq > 256) rep->seq_cut++;
        if (u->echo_type) rep->echo_lost++;
        if (u->med_sep || (u->mix_gain && u->mix_gain != 100)) rep->gain_lost++;
    }
    if (ver == 2 && hw) { int k, any = 0; for (k = 0; k < tracks; k++) if (u->track[k].pan != (((k & 3) == 0 || (k & 3) == 3) ? -16 : 16)) any = 1; rep->pan_lost += any; }
    if (ver == 1) { int k, any = 0; for (k = 0; k < tracks; k++) if (u->track[k].pan != (((k & 3) == 0 || (k & 3) == 3) ? -16 : 16)) any = 1; rep->pan_lost += any; if (tracks > 16) rep->tracks_over_16++; }
    if ((u->flags & SONGF_MED_MIX) && hw) rep->mix_lost++;
    if (u->echo_type == 3) rep->snes_echo++;
    {
        double exact = u->bpm + u->bpm_frac / 100.0;
        int t2;
        /* BPM mode: tempo * lines-per-beat / 4 is the BPM, and OctaMED's tempo field must stay at or below 255 (above it the
         * program divides by zero). The 0Fxx commands of the cells use the same scale. Take the lines-per-beat with the
         * fewest tempo commands that cannot be written exactly, then the best fit of the starting tempo */
        {
            static const uint8_t order[] = { 4, 8, 16, 32, 2, 1, 3, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31 };
            long bestcost = -1;
            unsigned oi;
            medrpb = 4; deftempo = 125;
            for (oi = 0; oi < sizeof order; oi++) {
                int rb2 = order[oi], tt = (int)dfloor(4.0 * exact / rb2 + 0.5), bb, ix, cl;
                long cost = 0;
                double err;
                if (tt < 1 || tt > 255) continue;
                err = dabs(tt * rb2 / 4.0 - exact);
                for (bb = 0; bb < nb; bb++) {
                    const Block *bl = u->blocks[bb];
                    size_t k, n = bl ? (size_t)bl->rows * bl->tracks : 0;
                    for (k = 0; k < n; k++) {
                        const Cell *c = &bl->cells[k];
                        if (c->cmd == 0x2B || (c->cmd == 0x0F && c->arg >= 3 && c->arg <= 0xF0)) { tempo_value(c->cmd == 0x2B ? 240.0 + c->arg : c->arg, rb2, &ix, &cl); cost += (ix || cl) * 1000; }
                        if (c->cmd2 == 0x2B || (c->cmd2 == 0x0F && c->arg2 >= 3 && c->arg2 <= 0xF0)) { tempo_value(c->cmd2 == 0x2B ? 240.0 + c->arg2 : c->arg2, rb2, &ix, &cl); cost += (ix || cl) * 1000; }
                        if (c->cmd == 0x2D && c->arg) { tempo_value(TEMPO8(c->arg > 10 ? 10 : c->arg), rb2, &ix, &cl); cost += (ix || cl) * 1000; }
                        if (c->cmd2 == 0x2D && c->arg2) { tempo_value(TEMPO8(c->arg2 > 10 ? 10 : c->arg2), rb2, &ix, &cl); cost += (ix || cl) * 1000; }
                    }
                }
                cost += (long)(err * 100.0);
                if (rb2 != 4) cost += 1;                      /* 4 wins a tie: the usual scale */
                if (bestcost < 0 || cost < bestcost || (cost == bestcost && rb2 == u->lpb)) { bestcost = cost; medrpb = rb2; deftempo = tt; }
            }
        }
        t2 = deftempo * medrpb;
        if (ch8) {
            int ix, cl;
            medrpb = 0;
            deftempo = tempo_value(exact, 0, &ix, &cl);
            if (ix) rep->bpm_fraction++;
        } else if (dabs(t2 / 4.0 - exact) > 0.005) rep->bpm_fraction++;
        buf_be16(out, (uint16_t)deftempo);     /* deftempo */
    }
    buf_u8(out, 0);                            /* playtransp */
    buf_u8(out, (uint8_t)(F_VOLHEX | ((u->flags & SONGF_MED_SLIDES) ? 0 : F_STSLIDE) | (ch8 ? F_8CHANNEL : 0)));
    buf_u8(out, (uint8_t)((ch8 ? 3 : F2_BPM | (medrpb - 1)) | (hw ? 0 : F2_MIX)));    /* BPM mode (the 8-channel mode has its own tempos) */
    buf_u8(out, (uint8_t)(u->tpl < 1 ? 1 : u->tpl));
    if (ver >= 2) buf_zero(out, 16);
    else for (t = 0; t < 16; t++) { int v = t < tracks ? u->track[t].volume : 64; buf_u8(out, (uint8_t)(v < 0 ? 0 : v > 64 ? 64 : v)); }
    buf_u8(out, (uint8_t)(u->master_vol < 0 ? 0 : u->master_vol > 64 ? 64 : u->master_vol));
    buf_u8(out, (uint8_t)highest);
    (void)sh;

    if (ver >= 2) {
    /* play sequence: one section with all the positions */
        align4(out);
        put32(out, pst, out->size); buf_be32(out, out->size + 4);
        pseq = out->size;
        (void)pseq;
        put_name(out, u->name, 32); buf_be32(out, 0); buf_be32(out, 0);
        buf_be16(out, (uint16_t)nseq);
        for (i = 0; i < nseq; i++) buf_be16(out, (uint16_t)(u->seq_len > 0 ? u->seq[i] : 0));
        align4(out);
        put32(out, sect, out->size); buf_be16(out, 0); align4(out);
        put32(out, tvol, out->size);
        for (t = 0; t < tracks; t++) { int v = u->track[t].volume; buf_u8(out, (uint8_t)(v < 0 ? 0 : v > 64 ? 64 : v)); if (u->track[t].mute) rep->muted_tracks++; }
        align4(out);
        put32(out, tpan, out->size);
        for (t = 0; t < tracks; t++) buf_u8(out, (uint8_t)u->track[t].pan);
        align4(out);
    }

    /* blocks */
    put32(out, blkarr, out->size);
    bi_off = out->size;
    for (b = 0; b < nb; b++) buf_be32(out, 0);
    for (t = 0; t < MAX_TRACKS; t++) carry_i[t] = 0;
    for (b = 0; b < nb; b++) {
        const Block *bl = u->blocks[b];
        int rows = bl ? bl->rows : 1, np = 0, k;
        const int bw = bl && block_width(bl) < tracks ? block_width(bl) : tracks;   /* the block's own tracks */
        uint32_t binfo, pages, pgp[2];
        uint8_t *pg[2] = { NULL, NULL };
        blkoff[b] = out->size;
        put32(out, bi_off + 4 * (uint32_t)b, out->size);
        for (t = 0; t < MAX_TRACKS; t++) last_i[t] = carry_i[t];
        /* extra pages needed */
        if (bl)
            for (r = 0; r < rows; r++)
                for (t = 0; t < bw; t++) {
                    const Cell *c = &bl->cells[(size_t)r * bl->tracks + t];
                    int n = (c->cmd || c->arg) + (c->cmd2 || c->arg2) + (c->vol > 0);
                    if (n - 1 > np) np = n - 1 > 2 ? 2 : n - 1;
                }
        buf_be16(out, (uint16_t)bw); buf_be16(out, (uint16_t)(rows - 1));
        binfo = out->size; buf_be32(out, 0);
        for (k = 0; k < np; k++) { pg[k] = (uint8_t *)calloc(((size_t)rows * bw * 2 + 2), 1); if (!pg[k]) return 0xFFFFFFFFu; }
        for (r = 0; r < rows; r++)
            for (t = 0; t < bw; t++) {
                const Cell *c = bl ? &bl->cells[(size_t)r * bl->tracks + t] : NULL;
                uint8_t note = 0, insn = 0;
                Fx fx[3];
                int nfx = 0, j;
                if (c) {
                    int ci = c->instr ? c->instr : last_i[t];
                    if (c->instr) { last_i[t] = c->instr; carry_i[t] = c->instr; }
                    insn = (uint8_t)(c->instr > 63 ? 0 : c->instr);
                    if (c->note == NOTE_OFF) note = 0x80;
                    else if (c->note >= 1 && c->note <= NOTE_MAX) {
                        int v = c->note + voff;
                        if (ci > 0 && ci <= MAX_INSTR && ins[ci].kind == 1) v += ins[ci].shift;
                        else if (ci > 0 && ci <= MAX_INSTR && ins[ci].kind == 2) v = c->note;   /* MIDI: the note as it is */
                        if (v < 1 || v > 108) { rep->notes_clamped++; v = v < 1 ? 1 : 108; }
                        if (ci > 0 && ci <= MAX_INSTR && ins[ci].kind == 1 && v - voff > limit) { rep->notes_clamped++; v = limit + voff; }
                        note = (uint8_t)v;
                    }
                    if (out_fx(u, hw, medrpb, c->cmd, c->arg, &fx[nfx], rep)) nfx++;
                    if (out_fx(u, hw, medrpb, c->cmd2, c->arg2, &fx[nfx], rep)) nfx++;
                    if (c->vol > 0) { fx[nfx].cmd = 0x0C; fx[nfx].arg = (uint8_t)(c->vol - 1); nfx++; }
                }
                buf_u8(out, note); buf_u8(out, insn);
                buf_u8(out, nfx ? fx[0].cmd : 0); buf_u8(out, nfx ? fx[0].arg : 0);
                for (j = 1; j < nfx && j <= np; j++) { pg[j - 1][((size_t)r * bw + t) * 2] = fx[j].cmd; pg[j - 1][((size_t)r * bw + t) * 2 + 1] = fx[j].arg; }
            }
        /* BlockInfo (36 bytes) + name + page table */
        align4(out);
        pages = 0;
        if (np) {
            for (k = 0; k < np; k++) { pgp[k] = out->size; buf_put(out, pg[k], (uint32_t)rows * bw * 2); align4(out); }
            pages = out->size;
            buf_be16(out, (uint16_t)np); buf_be16(out, 0);
            for (k = 0; k < np; k++) buf_be32(out, pgp[k]);
        }
        names = 0;
        if (bl && bl->name[0]) { names = out->size; buf_put(out, bl->name, (uint32_t)strlen(bl->name) + 1); align4(out); }
        put32(out, binfo, out->size);
        buf_be32(out, 0);
        buf_be32(out, names); buf_be32(out, names ? (uint32_t)strlen(bl->name) + 1 : 0);
        buf_be32(out, pages); buf_be32(out, 0);
        buf_zero(out, 16);
        for (k = 0; k < np; k++) free(pg[k]);
    }
    (void)blkoff;

    /* instruments */
    for (i = 1; i <= 63; i++) {
        const Ins *x = &ins[i];
        const Instrument *in = &s->instr[i];
        instoff[i] = 0;
        if (x->kind != 1) continue;
        align4(out);
        instoff[i] = out->size;
        buf_be32(out, x->len * (x->bits == 16 ? 2u : 1u));
        buf_be16(out, (uint16_t)(x->bits == 16 ? 0x10 : 0));
        if (x->bits == 16) { uint32_t k; for (k = 0; k < x->len; k++) buf_be16(out, (uint16_t)x->data[k]); }
        else { uint32_t k; for (k = 0; k < x->len; k++) buf_u8(out, (uint8_t)(int8_t)(x->data[k] >> 8)); }
        (void)in;
    }
    align4(out);
    put32(out, smparr, out->size);
    for (i = 1; i <= highest; i++) buf_be32(out, instoff[i]);
    align4(out);

    /* names, MIDI data */
    iinfo = out->size;
    for (i = 1; i <= highest; i++) put_name(out, ins[i].kind ? s->instr[i].name : "", IINFO_SZ);
    align4(out);
    iext = out->size;
    for (i = 1; i <= highest; i++) {
        const Ins *x = &ins[i];
        const Instrument *in = &s->instr[i];
        int fl = 0;
        uint8_t e[IEXT_SZ];
        memset(e, 0, sizeof e);
        if (x->kind == 1 && x->ll) fl |= IFLG_LOOP;
        if (in->midi_flags & MIDIF_EXT_PRESET) fl |= IFLG_EXTPRESET;
        e[0] = in->hold; e[1] = in->decay; e[2] = (in->midi_flags & MIDIF_NO_NOTEOFF) ? 1 : 0;
        e[3] = (uint8_t)(int8_t)(x->kind == 1 ? x->fine : in->finetune);
        e[5] = (uint8_t)fl;
        e[6] = (uint8_t)(in->midi_preset >> 8); e[7] = (uint8_t)in->midi_preset;
        if (x->kind == 1) {
            uint32_t ls = x->ls, ll = x->ll;
            e[10] = (uint8_t)(ls >> 24); e[11] = (uint8_t)(ls >> 16); e[12] = (uint8_t)(ls >> 8); e[13] = (uint8_t)ls;
            e[14] = (uint8_t)(ll >> 24); e[15] = (uint8_t)(ll >> 16); e[16] = (uint8_t)(ll >> 8); e[17] = (uint8_t)ll;
        }
        e[18] = 127;
        buf_put(out, e, IEXT_SZ);
    }
    align4(out);
    snm = out->size;
    buf_put(out, u->name, (uint32_t)strlen(u->name) + 1);
    align4(out);
    if (s->midi_nmsg > 0 && s->midi_msg && base == 0) {   /* the MIDI messages: shared by the project, written in the first module */
        uint32_t *mo = (uint32_t *)calloc((size_t)s->midi_nmsg, 4), dstart;
        int k;
        if (!mo) return 0xFFFFFFFFu;
        for (k = 0; k < s->midi_nmsg; k++) {
            const MidiMsg *m = &s->midi_msg[k];
            uint32_t dp = out->size;
            if (m->len) { buf_put(out, m->data, m->len); align4(out); }
            mo[k] = out->size;
            buf_be32(out, m->len); buf_be32(out, m->len ? dp : 0); buf_be16(out, 20);
            put_name(out, m->name, 20); align4(out);
        }
        dstart = out->size;
        buf_be16(out, (uint16_t)s->midi_nmsg); buf_zero(out, 6);
        for (k = 0; k < s->midi_nmsg; k++) buf_be32(out, mo[k]);
        free(mo);
        dump_off = dstart;
    }
    {
        int any = 0, k;
        for (k = 0; k < 15; k++) if (s->midi_ctl[k].type) any = 1;
        if (any) {
            uint32_t ty, nu;
            align4(out);
            ty = out->size;
            for (k = 0; k < 15; k++) buf_u8(out, (uint8_t)(s->midi_ctl[k].type ? s->midi_ctl[k].type - MIDICTL_CC : 0));
            align4(out);
            nu = out->size;
            for (k = 0; k < 15; k++) buf_be16(out, s->midi_ctl[k].num);
            align4(out);
            cmd3x = out->size;
            buf_u8(out, 0); buf_u8(out, 0); buf_be16(out, 15); buf_be32(out, ty); buf_be32(out, nu);
        }
    }
    align4(out);
    put32(out, ext, out->size);
    {   /* MMD0Exp, 80 bytes */
        uint32_t e0 = out->size;
        buf_be32(out, 0);                      /* nextmod, patched by the caller */
        *nextfield = e0;
        buf_be32(out, iext); buf_be16(out, (uint16_t)highest); buf_be16(out, IEXT_SZ);
        buf_be32(out, 0); buf_be32(out, 0);    /* annotation */
        buf_be32(out, iinfo); buf_be16(out, (uint16_t)highest); buf_be16(out, IINFO_SZ);
        buf_zero(out, 44 - 28);                /* jumpmask .. notation info */
        buf_be32(out, snm); buf_be32(out, (uint32_t)strlen(u->name) + 1);
        buf_be32(out, dump_off);
        buf_zero(out, 64 - 56);
        buf_be32(out, cmd3x);
        buf_zero(out, 80 - 68);
    }
    buf_zero(out, 64);                         /* OctaMED reads past the ext: a module that ends with it loses its blocks and instruments */
    put32(out, base + 4, out->size - base);
    return base;
}

int med_export_has_hw58(Song *s)
{
    int i, n = song_count(s), any = 0;
    SubSong *scratch = (SubSong *)malloc(sizeof *scratch);
    if (!scratch) return 0;
    for (i = 0; i < n && !any; i++) {
        const SubSong *u = song_view(s, i, scratch);
        if (!(u->flags & SONGF_MED_MIX) && u->tracks >= 5 && u->tracks <= 8) any = 1;
    }
    free(scratch);
    return any;
}

int med_export_mem(Song *s, int ver, IlaBuf *out, MedExportReport *rep, char *err, int errlen)
{
    int hw8 = (ver & MEDEXP_HW8) != 0;
    ver &= 0xFF;
    if (ver < 1 || ver > 3) ver = 3;
    int n = song_count(s), i, ok = 0;
    SubSong *scratch = (SubSong *)malloc(sizeof *scratch);
    SubSong *keep = (SubSong *)malloc(sizeof *keep);
    MedExportReport dummy;
    uint32_t prev_next = 0;
    if (!rep) rep = &dummy;
    memset(rep, 0, sizeof *rep);
    buf_init(out);
    if (!scratch || !keep) goto done;
    if (n > 255) n = 255;
    for (i = 0; i < n; i++) {
        uint32_t nf = 0, at;
        const SubSong *u = song_view(s, i, scratch);
        memcpy(keep, u, sizeof *keep);
        at = write_module(out, s, keep, ver, hw8, n, &nf, rep);
        if (at == 0xFFFFFFFFu || out->error) { if (err) snprintf(err, (size_t)errlen, "Out of memory or a module that cannot be written"); goto done; }
        if (i > 0) put32(out, prev_next, at);
        prev_next = nf;
        rep->songs++;
    }
    snprintf(rep->msg, sizeof rep->msg, "MMD%d: %d song%s, %d instruments", ver, rep->songs, rep->songs == 1 ? "" : "s", rep->instruments);
    ok = 1;
done:
    free(scratch); free(keep);
    if (!ok) buf_free(out);
    return ok;
}

int med_export(Song *s, int ver, const char *path, MedExportReport *rep, char *err, int errlen)
{
    IlaBuf b;
    int ok;
    if (!med_export_mem(s, ver, &b, rep, err, errlen)) return 0;
    ok = ila_save_file(path, b.data, b.size);
    if (!ok && err) snprintf(err, (size_t)errlen, "Cannot write %s", path);
    buf_free(&b);
    return ok;
}

void med_export_report_text(const MedExportReport *r, char *out, int outlen)
{
    int n = 0, c;
    char *w = out;
#define ADD(...) do { if (n < outlen - 1) { int k_ = snprintf(w + n, (size_t)(outlen - n), __VA_ARGS__); if (k_ > 0) n += k_; } } while (0)
#define PL(k) ((k) == 1 ? "" : "s")
    if (outlen < 1) return;
    out[0] = 0;
    ADD("%s\n", r->msg);
    if (r->instr_over_63) ADD("- %d instrument number%s above 63: OctaMED has 63, the notes play nothing.\n", r->instr_over_63, PL(r->instr_over_63));
    if (r->chip_as_sample) ADD("- %d chip instrument%s written as the rendered sample.\n", r->chip_as_sample, PL(r->chip_as_sample));
    if (r->synth_as_sample) ADD("- %d synth/hybrid instrument%s: only the first waveform.\n", r->synth_as_sample, PL(r->synth_as_sample));
    if (r->empty_used) ADD("- %d instrument%s used but without sound.\n", r->empty_used, PL(r->empty_used));
    if (r->octave_lowered) ADD("- %d instrument%s halved: the notes are above OctaMED's range.\n", r->octave_lowered, PL(r->octave_lowered));
    if (r->notes_clamped) ADD("- %d note%s outside OctaMED's range.\n", r->notes_clamped, PL(r->notes_clamped));
    if (r->tempo_clamped) ADD("- %d tempo change%s above 240 BPM set to 240.\n", r->tempo_clamped, PL(r->tempo_clamped));
    if (r->mix_forced) ADD("- %d hardware-mode song%s with more than 4 tracks written in Mix mode (OctaMED's 5-8 channel mode has only ten tempos).\n", r->mix_forced, PL(r->mix_forced));
    if (r->hw_over_8) ADD("- %d song%s with more than 8 tracks in hardware mode: OctaMED plays 4 tracks there (8 in its 5-8 channel mode), the others may stay silent.\n", r->hw_over_8, PL(r->hw_over_8));
    if (r->mix_lost) ADD("- %d song%s in Mix mode: this format has only the hardware mode (slides and vibrato behave as ProTracker's).\n", r->mix_lost, PL(r->mix_lost));
    if (r->pan_lost) ADD("- %d song%s with track pans: this format has none (Amiga left/right).\n", r->pan_lost, PL(r->pan_lost));
    if (r->echo_lost) ADD("- %d song%s with echo: not in this format.\n", r->echo_lost, PL(r->echo_lost));
    if (r->gain_lost) ADD("- %d song%s with volume adjust or stereo separation: not in this format.\n", r->gain_lost, PL(r->gain_lost));
    if (r->tracks_over_16) ADD("- %d song%s with more than 16 tracks: track volumes only for the first 16.\n", r->tracks_over_16, PL(r->tracks_over_16));
    if (r->seq_cut) ADD("- %d song%s with more than 256 positions: cut at 256.\n", r->seq_cut, PL(r->seq_cut));
    if (r->snes_echo) ADD("- %d song%s with the SNES echo: not written.\n", r->snes_echo, PL(r->snes_echo));
    if (r->bpm_fraction) ADD("- %d song%s whose BPM could not be written exactly.\n", r->bpm_fraction, PL(r->bpm_fraction));
    if (r->muted_tracks) ADD("- Muted tracks play in OctaMED (the file has no mute).\n");
    for (c = 0; c < 256; c++)
        if (r->cmd_dropped[c]) ADD("- command %02X: %u time%s, no OctaMED equivalent.\n", c, (unsigned)r->cmd_dropped[c], PL(r->cmd_dropped[c]));
#undef ADD
#undef PL
}
