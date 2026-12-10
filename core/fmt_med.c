/*
 * IlaMED - OctaMED module import (MMD0..MMD3). See fmt_med.h.
 *
 * Every offset read from the file is bounds checked: a broken module must
 * never make the importer read outside the buffer (on the Amiga that would
 * take the whole machine down).
 *
 * License: GPL-2.0-or-later
 */
#include "fmt_med.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- bounds checked readers ---- */
typedef struct { const uint8_t *d; uint32_t n; } Rd;

static int in_range(const Rd *r, uint32_t off, uint32_t len) { return off <= r->n && len <= r->n - off; }
static unsigned u8(const Rd *r, uint32_t o) { return o < r->n ? r->d[o] : 0; }
static unsigned u16(const Rd *r, uint32_t o) { return in_range(r, o, 2) ? rd_be16(r->d + o) : 0; }
static uint32_t u32(const Rd *r, uint32_t o) { return in_range(r, o, 4) ? rd_be32(r->d + o) : 0; }
static void rstr(const Rd *r, uint32_t o, uint32_t len, char *out, uint32_t outlen)
{
    uint32_t i;
    for (i = 0; i + 1 < outlen && i < len && o + i < r->n && r->d[o + i]; i++) out[i] = (char)r->d[o + i];
    out[i] = 0;
}

/* ---- file structure offsets ---- */
#define SONG_HDR(so)   ((so) + 63 * 8)        /* MMDSong after 63 sample headers */
enum {                                        /* MMDSong, relative to SONG_HDR */
    SG_NUMBLOCKS = 0, SG_SONGLEN = 2, SG_SONG = 4, SG_TEMPO = 260, SG_TRANSPOSE = 262,
    SG_FLAGS = 263, SG_FLAGS2 = 264, SG_TEMPO2 = 265, SG_TRKVOL = 266, SG_MASTER = 282, SG_NUMSAMPLES = 283
};
enum {                                        /* MMD2Song inside song[256] */
    M2_PSEQTAB = 0, M2_SECTAB = 4, M2_TRKVOLS = 8, M2_NUMTRACKS = 12, M2_NUMPSEQ = 14,
    M2_TRKPAN = 16, M2_FLAGS3 = 20
};
enum {                                        /* MMD0Exp */
    EX_NEXTMOD = 0, EX_IEXT = 4, EX_IEXT_N = 8, EX_IEXT_SZ = 10, EX_IINFO = 20, EX_IINFO_N = 24,
    EX_IINFO_SZ = 26, EX_SONGNAME = 44, EX_SONGNAMELEN = 48, EX_DUMPS = 52, EX_CMD3X = 64
};
#define F_VOLHEX   0x10
#define F_STSLIDE  0x20
#define F_8CHANNEL 0x40
#define F2_BMASK   0x1F
#define F2_BPM     0x20
#define F2_MIX     0x80
#define F3_FREEPAN 0x02
#define IFLG_LOOP     0x01
#define IFLG_EXTPRESET 0x02
#define IFLG_PINGPONG 0x08

/* ---- tempo (OctaMED tempo modes to ProTracker-style BPM) ---- */
static double med_bpm(unsigned t, int is8ch, int mix, int bpmmode, int rpb)
{
    if (bpmmode && !is8ch) {
        if (t < 7) return 111.5;              /* observed in OctaMED 5 / SoundStudio */
        return t * rpb / 4.0;
    }
    /* 8-channel mode: a tick lasts 1.28 ms x (10 + tempo), measured on OctaMED SoundStudio 1.03c (tempos 1-10) */
    if (is8ch && t > 0) { if (t > 10) t = 10; return 1953.125 / (10 + t); }
    if (!mix && t > 0 && t <= 10) return (6.0 * 1773447.0 / 14500.0) / t;   /* SoundTracker tempo */
    if (mix && t < 8) return 157.86;
    return t / 0.264;
}

static int iround(double v) { return (int)(v + 0.5); }

/* ---- per instrument import info ---- */
typedef struct {
    int used;          /* has sound */
    int transpose;     /* sample transpose (semitones) */
    int map_shift;     /* note map shift (-24 for old synths / ext samples) */
    int emin, emax;    /* effective notes used */
    int octs;          /* octaves the sample was lowered by (base rate / 2^octs) */
} InsInfo;

typedef struct {
    Rd       r;
    int      ver;
    int      hw;               /* hardware mixing: lower note fold */
    int      is8ch, mix, bpmmode, rpb, volhex;
    int      transpose;        /* song play transpose */
    InsInfo  ins[64];
    MedReport *rep;
} Ctx;

/* MED cell note (1..0x7F) -> effective IlaMED note (with folding), 0 = none */
static int eff_note(const Ctx *c, int val, int ins, int vol7bit)
{
    /* OpenMPT note space (C-0 = 1): MMD0-2 add 48, MMD3 in Mix mode adds 24; the hardware mode is ProTracker's in every
     * version (1 = C-1, 13 = C-2), measured on OctaMED SoundStudio 1.03c */
    int n = val + (c->ver > 2 && !c->hw ? 24 : 48) + c->transpose, real, off;
    const InsInfo *ii = (ins > 0 && ins < 64) ? &c->ins[ins] : NULL;
    if (n > 1 + 131 && !vol7bit) n -= 108;
    else if (n > 120) n -= ((n - 109) / 12) * 12;
    if (n < 1) return -1000;
    if (ii) {
        n += ii->map_shift;
        real = n + ii->transpose;
        off = 61 + (c->hw ? 24 : 36);
        if (real >= off) n -= ((real - off + 12) / 12) * 12;
        n += ii->transpose;
    }
    return n - 48;                       /* IlaMED: C-2 (13) = OpenMPT C-5 (61) */
}

/* ---- effect translation: MED (cmd, p1, p2) -> IlaMED (cmd, arg) or volume ---- */
/* OctaMED's Mix mode plays C at 1046.5 Hz x 2^octave (its note table: 68583572/65536 Hz), so the
 * sample rate of our C-2 is 8372 Hz, not the 8363 of the Paula players (measured on OctaMED 1.03c) */
#define MED_MIX_C2 8372u
/* hardware mode: C-2 is Paula period 428, 8287 Hz on a PAL Amiga (OctaMED 1.03c plays it so, as ProTracker) */
#define MED_HW_C2  8287u

typedef struct { uint8_t cmd, arg; } Fx;

/* returns 1 = effect in *fx, 2 = volume in *vol (0..64), 0 = dropped / nothing */
/* commands that act on the whole song rather than on one track */
static int is_global_fx(int cmd)
{
    return cmd == 0x09 || cmd == 0x0B || cmd == 0x0F || cmd == 0x16 || cmd == 0x1D || cmd == 0x1E ||
           cmd == 0x2B || cmd == 0x2C || cmd == 0x2D || cmd == 0x2F;
}

static int conv_fx(Ctx *c, int cmd, int p, int p2, int has_note, int vol7bit, Fx *fx, int *vol)
{
    int lo = p > 15 ? 15 : p;
    (void)p2;
    fx->cmd = (uint8_t)cmd; fx->arg = (uint8_t)p;
    switch (cmd) {
    case 0x00: return p ? 1 : 0;                       /* arpeggio */
    case 0x01: case 0x02: return p ? 1 : 0;            /* slides (no effect memory) */
    case 0x03: return 1;
    case 0x04:                                         /* twice as deep as ProTracker */
        if (c->mix) return 1;                          /* Mix songs: the player does OctaMED's own vibrato */
        fx->arg = (uint8_t)((p & 0xF0) | ((p & 15) * 2 > 15 ? 15 : (p & 15) * 2));
        return 1;
    case 0x05: case 0x06: case 0x07: return 1;
    case 0x09: if (p > 0 && p <= 0x20) return 1; return 0;
    case 0x0A: case 0x0D: if (!p) return 0; fx->cmd = 0x0A; return 1;
    case 0x0B: return 1;
    case 0x0E: return 1;                               /* synth jump (waveform table) */
    case 0x08: return has_note ? 1 : 0;                /* hold (low) / decay (high), beside a note */
    case 0x15: {                                       /* finetune of this note: -8..7 (F8..07) */
        int ft = (int8_t)p;
        if (ft < -8 || ft > 7) break;
        fx->arg = (uint8_t)(ft & 0xFF);
        return has_note ? 1 : 0;
    }
    case 0x0C:
        if (!c->volhex) { if (p >= 0x99) return 0; *vol = (p >> 4) * 10 + (p & 15); }
        else if (!vol7bit) *vol = p & 0x7F;
        else *vol = ((p & 0x7F) + 1) / 2;
        if (*vol > 64) *vol = 64;
        return 2;
    case 0x0F:
        if (p == 0) return 1;                          /* pattern break */
        if (p <= 0xF0) {
            int bpm;
            if (!c->bpmmode && !c->is8ch && c->mix && p >= 8) { fx->cmd = 0x2C; return 1; }   /* SPD tempo, exact */
            if (c->is8ch && !c->mix && p >= 1) { fx->cmd = 0x2D; fx->arg = (uint8_t)(p > 10 ? 10 : p); return 1; }   /* 8-channel tempo, exact */
            bpm = p < 3 && !(c->is8ch && !c->mix) ? 0x70 : iround(med_bpm((unsigned)p, c->is8ch, c->mix, c->bpmmode, c->rpb));
            if (bpm < BPM_MIN) bpm = BPM_MIN;
            if (bpm <= 0xF0) { fx->arg = (uint8_t)bpm; return 1; }
            if (bpm > 240 + 255) { bpm = 240 + 255; c->rep->tempo_clamped++; }
            fx->cmd = 0x2B; fx->arg = (uint8_t)(bpm - 240);
            return 1;
        }
        switch (p) {
        case 0xF1: case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xFE: return 1;
        case 0xFD: return has_note ? 1 : 0;            /* set pitch without replaying */
        case 0xFF: return has_note ? 0 : 1;            /* note off */
        }
        return 0;                                      /* filter, MIDI pedal, set pitch */
    case 0x11: case 0x12: case 0x16: case 0x1A: case 0x1B: case 0x1E:
        fx->arg = (uint8_t)lo; return 1;
    case 0x14: if (!c->mix) fx->cmd = 0x04; return 1;  /* ProTracker depth (kept as 14 in Mix songs) */
    case 0x18: fx->arg = (uint8_t)lo; return 1;
    case 0x19: return 1;
    case 0x1D: return 1;
    case 0x1F:
        if (p & 0xF0) { fx->arg = (uint8_t)(p & 0xF0); return 1; }
        if (p & 0x0F) return 1;
        return 0;
    case 0x2E:
        if (p <= 0x10 || p >= 0xF0) return 1;
        return 0;
    case 0x20:                                         /* 20 00 = play the note backwards */
        if (!p && !p2) { if (has_note) return 1; return 0; }
        if (p) return 1;                               /* 20 xx: relative offset, xx*256 signed */
        break;
    case 0x21: case 0x22: return p ? 1 : 0;            /* fixed-ratio slides (00 does nothing: no memory) */
    case 0x2F:                                         /* E1..E6 echo depth; D0..D4 / DC..DF stereo separation */
        if ((p >= 0xE1 && p <= 0xE6) || (p >= 0xD0 && p <= 0xD4) || (p >= 0xDC && p <= 0xDF)) return 1;
        break;
    }
    if (cmd < 64) c->rep->cmd_dropped[cmd]++;
    return 0;
}

/* MIDI messages (MMDDumpData, sent by 10xx) and the 31-3F controller settings (MMDMIDICmd3x).
 * The controller types are taken in the order of OctaMED's cycle gadget (Standard MSB / LSB,
 * RPN MSB / LSB, NRPN MSB / LSB): not checked against the program */
static void load_midi(Ctx *c, Song *s, uint32_t ext)
{
    const Rd *r = &c->r;
    uint32_t d = in_range(r, ext + EX_DUMPS, 4) ? u32(r, ext + EX_DUMPS) : 0;
    uint32_t x = in_range(r, ext + EX_CMD3X, 4) ? u32(r, ext + EX_CMD3X) : 0;
    if (d && in_range(r, d, 8)) {
        int n = (int)u16(r, d), k;
        if (n > MIDI_MSG_MAX) n = MIDI_MSG_MAX;
        if (n > 0 && in_range(r, d + 8, (uint32_t)n * 4) && (s->midi_msg = (MidiMsg *)calloc((size_t)n, sizeof(MidiMsg))) != NULL) {
            for (k = 0; k < n; k++) {
                uint32_t mo = u32(r, d + 8 + 4 * (uint32_t)k), ml, mp;
                MidiMsg *m = &s->midi_msg[k];
                s->midi_nmsg = k + 1;
                if (!mo || !in_range(r, mo, 10)) continue;
                ml = u32(r, mo); mp = u32(r, mo + 4);
                if (u16(r, mo + 8) >= 20 && in_range(r, mo + 10, 20)) rstr(r, mo + 10, 20, m->name, sizeof(m->name));
                if (!ml || ml > (1u << 20) || !in_range(r, mp, ml) || !(m->data = (uint8_t *)malloc(ml))) continue;
                memcpy(m->data, r->d + mp, ml);
                m->len = ml;
            }
            c->rep->midi_msgs = s->midi_nmsg;
        }
    }
    if (x && in_range(r, x, 12) && u8(r, x) == 0) {     /* struct_vers 0 */
        int n = (int)u16(r, x + 2), k;
        uint32_t ty = u32(r, x + 4), nu = u32(r, x + 8);
        if (n > 15) n = 15;
        if (ty && nu && in_range(r, ty, (uint32_t)n) && in_range(r, nu, (uint32_t)n * 2))
            for (k = 0; k < n; k++) {
                unsigned t = u8(r, ty + k);
                s->midi_ctl[k].type = (uint8_t)(t <= 5 ? MIDICTL_CC + t : MIDICTL_NONE);
                s->midi_ctl[k].num = (uint16_t)(u16(r, nu + 2 * (uint32_t)k) & 0x3FFF);
            }
    }
}

/* a command on a track playing a MIDI instrument: OctaMED gives most numbers a MIDI meaning
 * (manual appendix A.2), the player interprets them so; the others are converted as usual */
static int conv_midi_fx(Ctx *c, int cmd, int p, int p2, int has_note, int vol7bit, Fx *fx, int *vol)
{
    switch (cmd) {
    case 0x00: case 0x05: case 0x01: case 0x02: case 0x03: case 0x04: case 0x0A: case 0x0D: case 0x0E:
    case 0x10: case 0x13: case 0x17: case 0x1C:
        fx->cmd = (uint8_t)cmd; fx->arg = (uint8_t)p;
        return 1;
    case 0x08: fx->cmd = 0x08; fx->arg = (uint8_t)p; return has_note ? 1 : 0;   /* hold only, both digits */
    case 0x0F:
        if (p == 0xFA || p == 0xFB) { fx->cmd = 0x0F; fx->arg = (uint8_t)p; return 1; }   /* hold pedal */
        break;
    case 0x15: case 0x18: case 0x19: case 0x1A: case 0x1B: return 0;        /* no effect with MIDI */
    default:
        if (cmd >= 0x31 && cmd <= 0x3F) { fx->cmd = (uint8_t)cmd; fx->arg = (uint8_t)p; c->rep->midi_ctrl_cmds++; return 1; }
    }
    return conv_fx(c, cmd, p, p2, has_note, vol7bit, fx, vol);
}

/* ---- blocks ---- */
typedef struct {
    uint32_t off;              /* block header */
    int tracks, rows;
    uint32_t cells;            /* first cell */
    int npages;
    uint32_t page[16];         /* extra command pages */
    uint32_t cmdext;           /* param2 table (0 none) */
    int vol7bit;
    uint32_t name, namelen;
} BlkInfo;

static int block_info(const Ctx *c, uint32_t off, BlkInfo *b)
{
    const Rd *r = &c->r;
    memset(b, 0, sizeof(*b));
    b->off = off;
    if (c->ver < 1) {
        if (!in_range(r, off, 2)) return 0;
        b->tracks = (int)u8(r, off); b->rows = (int)u8(r, off + 1) + 1;
        b->cells = off + 2;
        return in_range(r, b->cells, (uint32_t)b->tracks * b->rows * 3);
    }
    if (!in_range(r, off, 8)) return 0;
    b->tracks = (int)u16(r, off); b->rows = (int)u16(r, off + 2) + 1;
    b->cells = off + 8;
    if (!in_range(r, b->cells, (uint32_t)b->tracks * b->rows * 4)) return 0;
    {
        uint32_t bi = u32(r, off + 4);
        if (bi && in_range(r, bi, 36)) {
            uint32_t pt = u32(r, bi + 12), ce = u32(r, bi + 16);
            b->name = u32(r, bi + 4); b->namelen = u32(r, bi + 8);
            if (pt && in_range(r, pt, 4)) {
                int n = (int)u16(r, pt), k;
                if (n > 16) n = 16;
                for (k = 0; k < n; k++) {
                    uint32_t po = u32(r, pt + 4 + 4 * k);
                    if (po && in_range(r, po, (uint32_t)b->tracks * b->rows * 2)) b->page[b->npages++] = po;
                }
            }
            if (ce && in_range(r, ce, 4)) {
                uint32_t t = u32(r, ce);
                b->vol7bit = 1;                    /* SoundStudio: 7-bit volumes in this block */
                if (t && in_range(r, t, (uint32_t)b->tracks * b->rows)) b->cmdext = t;
            }
        }
    }
    return 1;
}

/* read cell (row, track): note value, instrument, list of (cmd, p1, p2) */
typedef struct { int note, ins, n; int cmd[17], p1[17], p2[17]; } MedCell;

static void read_cell(const Ctx *c, const BlkInfo *b, int row, int tr, MedCell *m)
{
    const Rd *r = &c->r;
    uint32_t i = (uint32_t)row * b->tracks + tr, cells = (uint32_t)b->tracks * b->rows;
    int k;
    memset(m, 0, sizeof(*m));
    if (c->ver < 1) {
        uint32_t o = b->cells + i * 3;
        unsigned a = u8(r, o), bb = u8(r, o + 1);
        m->note = a & 0x3F;
        m->ins = (int)((bb >> 4) | ((a & 0x80) >> 3) | ((a & 0x40) >> 1));
        m->cmd[0] = bb & 15; m->p1[0] = (int)u8(r, o + 2); m->n = 1;
    } else {
        uint32_t o = b->cells + i * 4;
        unsigned nv = u8(r, o);
        m->note = (nv & 0x7F) ? (int)(nv & 0x7F) : nv == 0x80 ? -1 : 0;   /* -1 = note cut */
        m->ins = (int)(u8(r, o + 1) & 0x3F);
        m->cmd[0] = (int)u8(r, o + 2); m->p1[0] = (int)u8(r, o + 3);
        m->p2[0] = b->cmdext ? (int)u8(r, b->cmdext + i) : 0;
        m->n = 1;
        for (k = 0; k < b->npages; k++) {
            m->cmd[m->n] = (int)u8(r, b->page[k] + i * 2);
            m->p1[m->n] = (int)u8(r, b->page[k] + i * 2 + 1);
            m->p2[m->n] = b->cmdext ? (int)u8(r, b->cmdext + cells * (k + 1) + i) : 0;
            m->n++;
        }
    }
}

/* ---- samples ---- */
static int16_t *read_pcm(const Rd *r, uint32_t off, uint32_t frames, int bits16, int stereo, int delta, uint32_t chan_bytes)
{
    int16_t *d = (int16_t *)malloc((frames ? frames : 1) * sizeof(int16_t));
    uint32_t i;
    if (!d) return NULL;
    for (i = 0; i < frames; i++) {
        int v;
        if (bits16) v = (int16_t)u16(r, off + i * 2);
        else v = (int8_t)u8(r, off + i) * 256;
        if (stereo) {
            int w = bits16 ? (int16_t)u16(r, off + chan_bytes + i * 2) : (int8_t)u8(r, off + chan_bytes + i) * 256;
            v = (v + w) / 2;
        }
        d[i] = (int16_t)v;
    }
    if (delta) {                              /* delta coded: running sum */
        int acc = 0;
        for (i = 0; i < frames; i++) {
            acc += bits16 ? d[i] : (d[i] >> 8);
            d[i] = bits16 ? (int16_t)acc : (int16_t)((int8_t)acc * 256);
        }
    }
    return d;
}

static void load_instruments(Ctx *c, Song *s, uint32_t smparr, int nsmp, uint32_t sh, uint32_t ext)
{
    const Rd *r = &c->r;
    uint32_t iext = ext ? u32(r, ext + EX_IEXT) : 0, iinfo = ext ? u32(r, ext + EX_IINFO) : 0;
    int iext_n = ext ? (int)u16(r, ext + EX_IEXT_N) : 0, iext_sz = ext ? (int)u16(r, ext + EX_IEXT_SZ) : 0;
    int iinfo_n = ext ? (int)u16(r, ext + EX_IINFO_N) : 0, iinfo_sz = ext ? (int)u16(r, ext + EX_IINFO_SZ) : 0;
    int i;
    (void)sh;
    for (i = 0; i < nsmp && i < 63; i++) {
        uint32_t io = u32(r, smparr + 4 * i), len;
        uint32_t sm = u32(r, 8) + (uint32_t)i * 8;              /* MMD0Sample */
        uint32_t xe = (iext && i < iext_n && iext_sz) ? iext + (uint32_t)i * iext_sz : 0;
        Instrument *in = &s->instr[i + 1];
        InsInfo *ii = &c->ins[i + 1];
        int type, glob = 64;
        uint32_t ls, ll;
        int loop_on, pingpong = 0;
        if (xe && !in_range(r, xe, (uint32_t)iext_sz)) xe = 0;
        instr_clear(in);
        in->smp.base_rate = c->mix ? MED_MIX_C2 : MED_HW_C2;
        if (iinfo && i < iinfo_n && iinfo_sz) rstr(r, iinfo + (uint32_t)i * iinfo_sz, (uint32_t)(iinfo_sz < 40 ? iinfo_sz : 40), in->name, sizeof(in->name));
        in->volume = (uint8_t)(u8(r, sm + 6) > 64 ? 64 : u8(r, sm + 6));
        ii->transpose = (int8_t)u8(r, sm + 7);
        ls = u16(r, sm) * 2u; ll = u16(r, sm + 2) * 2u;
        loop_on = u16(r, sm + 2) > 1;
        if (xe) {
            in->hold = (uint8_t)u8(r, xe); in->decay = (uint8_t)u8(r, xe + 1);
            in->finetune = (int8_t)u8(r, xe + 3);
            if (in->finetune < -8) in->finetune = -8;
            if (in->finetune > 7) in->finetune = 7;
            if (iext_sz > 18) glob = ((int)u8(r, xe + 18) + 1) / 2;
            if (glob > 64) glob = 64;
        }
        in->midi_ch = (uint8_t)(u8(r, sm + 4) <= 16 ? u8(r, sm + 4) : 0);
        in->midi_preset = u8(r, sm + 5);
        if (xe && iext_sz >= 4 && u8(r, xe + 2)) in->midi_flags |= MIDIF_NO_NOTEOFF;
        if (xe && iext_sz >= 8) {                /* V5: 16-bit preset, extended-preset flag */
            if (u16(r, xe + 6)) in->midi_preset = u16(r, xe + 6);
            if (u8(r, xe + 5) & IFLG_EXTPRESET) in->midi_flags |= MIDIF_EXT_PRESET;
        }
        if (in->midi_ch) c->rep->midi_instr++;
        if (!io || !in_range(r, io, 6)) continue;
        len = u32(r, io);
        type = (int16_t)u16(r, io + 4);
        if (type == -1 || type == -2) {          /* synth / hybrid: tables + all waveforms */
            uint32_t sy = io + 6, nw, w0, k;
            MedSynth *ms;
            c->rep->synth++;
            if (!in_range(r, sy, 272)) { c->rep->skipped_instr++; continue; }
            nw = u16(r, sy + 14);
            if (nw == 0 || nw > 64 || !in_range(r, sy + 272, 4 * nw)) { c->rep->skipped_instr++; continue; }
            /* MMDSynthInstr: decay, 3 reserved, loop start/len (words), vol/wf table len, vol/wf speed, waveforms */
            if (u16(r, sy + 8) > 128 || u16(r, sy + 10) > 128) { c->rep->skipped_instr++; continue; }
            ms = medsynth_new();
            if (!ms) { c->rep->skipped_instr++; continue; }
            ms->vol_len = (uint8_t)u16(r, sy + 8); ms->wf_len = (uint8_t)u16(r, sy + 10);
            ms->vol_speed = u8(r, sy + 12); ms->wf_speed = u8(r, sy + 13);
            ms->hybrid = type == -2;
            ms->nwaves = (uint8_t)nw;
            for (k = 0; k < 128; k++) { ms->vol_tbl[k] = u8(r, sy + 16 + k); ms->wf_tbl[k] = u8(r, sy + 144 + k); }
            for (k = 1; k < nw; k++) {          /* waveforms 1..n-1: word length + 8-bit data, looped */
                uint32_t wo = u32(r, sy + 272 + 4 * k), wl;
                if (wo <= 6 + 272 || !in_range(r, io + wo, 2)) continue;
                wl = u16(r, io + wo) * 2u;
                if (!wl || !in_range(r, io + wo + 2, wl)) continue;
                ms->wave[k] = read_pcm(r, io + wo + 2, wl, 0, 0, 0, 0);
                if (ms->wave[k]) ms->wlen[k] = wl;
            }
            medsynth_build(ms, in->hold, in->decay);
            in->synth = ms;
            w0 = u32(r, sy + 272);
            if (w0 <= 6 + 272 || !in_range(r, io + w0, 6)) { c->rep->skipped_instr++; continue; }
            if (type == -1) {
                uint32_t wl = u16(r, io + w0) * 2u;
                if (!wl || !in_range(r, io + w0 + 2, wl)) { c->rep->skipped_instr++; continue; }
                in->smp.data = read_pcm(r, io + w0 + 2, wl, 0, 0, 0, 0);
                in->smp.length = wl; in->smp.loop_start = 0; in->smp.loop_len = wl;
                if (c->ver <= 2) ii->map_shift = -24;
            } else {
                uint32_t hl = u32(r, io + w0);
                if ((int16_t)u16(r, io + w0 + 4) != 0 || !hl || !in_range(r, io + w0 + 6, hl)) { c->rep->skipped_instr++; continue; }
                in->smp.data = read_pcm(r, io + w0 + 6, hl, 0, 0, 0, 0);
                in->smp.length = hl;
                if (loop_on && ls < hl) { in->smp.loop_start = ls; in->smp.loop_len = ls + ll > hl ? hl - ls : ll; }
            }
            in->smp.bits = 8;
        } else if (type >= 0) {
            int bits16 = (type & 0x10) != 0, stereo = (type & 0x20) != 0, delta = (type & 0x40) != 0;
            int oct = type & 0x0F;
            uint32_t bytes = len * (stereo ? 2u : 1u), frames;
            if (type & 0x80) { c->rep->skipped_instr++; continue; }   /* packed (ADPCM): not supported */
            if (!in_range(r, io + 6, bytes)) { c->rep->skipped_instr++; continue; }
            frames = bits16 ? len / 2 : len;
            if (oct >= 1 && oct <= 6) {          /* multi-octave IFF: keep the first (shortest) octave */
                static const uint8_t nsp[7] = { 1, 5, 3, 2, 4, 6, 7 };
                frames /= (1u << nsp[oct]) - 1;
            } else if (oct == 7) ii->map_shift = -24;   /* two extra low octaves */
            if (!frames) { c->rep->skipped_instr++; continue; }
            in->smp.data = read_pcm(r, io + 6, frames, bits16, stereo, delta, len);
            in->smp.length = frames;
            in->smp.bits = (uint8_t)(bits16 ? 16 : 8);
            if (stereo) c->rep->stereo++;
            if (xe && iext_sz > 14) {            /* V7+: long loop and loop flags */
                ls = u32(r, xe + 10); ll = u32(r, xe + 14);
                if (iext_sz > 5) {
                    loop_on = (u8(r, xe + 5) & IFLG_LOOP) != 0;
                    pingpong = (u8(r, xe + 5) & IFLG_PINGPONG) != 0;
                }
            }
            if (loop_on && ls < frames && ll > 1) {
                if (ls + ll > frames) ll = frames - ls;
                in->smp.loop_start = ls; in->smp.loop_len = ll;
            }
        } else { c->rep->skipped_instr++; continue; }   /* VST / Highlife */
        if (!in->smp.data) { in->smp.length = 0; continue; }
        if (glob < 64) {                         /* instrument volume (0-127 in SoundStudio) into the data */
            uint32_t k;
            for (k = 0; k < in->smp.length; k++) in->smp.data[k] = (int16_t)(in->smp.data[k] * glob / 64);
            if (in->synth) {
                int w;
                for (w = 1; w < in->synth->nwaves; w++)
                    for (k = 0; k < in->synth->wlen[w]; k++) in->synth->wave[w][k] = (int16_t)(in->synth->wave[w][k] * glob / 64);
            }
        }
        if (pingpong && in->smp.loop_len > 2) {  /* unroll: loop forward then backward */
            uint32_t le = in->smp.loop_start + in->smp.loop_len, nl = le + in->smp.loop_len - 2, k;
            int16_t *nd = (int16_t *)realloc(in->smp.data, nl * sizeof(int16_t));
            if (nd) {
                for (k = 0; k < in->smp.loop_len - 2; k++) nd[le + k] = nd[le - 2 - k];
                in->smp.data = nd; in->smp.length = nl; in->smp.loop_len = nl - in->smp.loop_start;
                c->rep->pingpong++;
            }
        }
        in->type = INST_SAMPLE;
        ii->used = 1;
        ii->emin = 1000; ii->emax = -1000;
        c->rep->instruments++;
    }
}

/* ---- import ---- */
#define ERR(...) do { if (err) snprintf(err, (size_t)errlen, __VA_ARGS__); goto fail; } while (0)

int med_probe(const uint8_t *d, uint32_t size)
{
    return size >= 52 && d[0] == 'M' && d[1] == 'M' && d[2] == 'D' && d[3] >= '0' && d[3] <= '3';
}

/* One module of the file, whose header is at base (0 for the first; the others are chained through nextmod). All the
 * pointers inside a module are offsets from the start of the file. next: the offset of the next module, or 0. */
static int med_import_at(Song *s, const uint8_t *d, uint32_t size, uint32_t base, uint32_t *next, MedReport *rep, char *err, int errlen)
{
    static Ctx cx;
    static BlkInfo bi[MAX_BLOCKS];
    static int part_first[MAX_BLOCKS];        /* first IlaMED block of each MED block */
    static uint16_t seq_med[MAX_SEQ];         /* flat MED order (MED block numbers) */
    static int seq_map[MAX_SEQ + 1];          /* MED order position -> IlaMED sequence position */
    MedReport dummy;
    Ctx *c = &cx;
    const Rd *r;
    uint32_t so, sh, blkarr, smparr, ext;
    int nblocks, nsmp, tracks = 1, b, i, nseq = 0, nparts = 0, pass, flags, flags2, carry_ins[MAX_TRACKS];

    if (!rep) rep = &dummy;
    memset(rep, 0, sizeof(*rep));
    memset(c, 0, sizeof(*c));
    c->rep = rep;
    c->r.d = d; c->r.n = size;
    r = &c->r;
    *next = 0;
    if (base >= size || size - base < 52 || !((d[base] == 'M' && d[base + 1] == 'C' && d[base + 2] == 'N') || med_probe(d + base, size - base)) || d[base + 3] < '0' || d[base + 3] > '3') { if (err) snprintf(err, (size_t)errlen, "Not an OctaMED module"); return 0; }
    c->ver = d[base + 3] - '0';
    rep->version = c->ver;
    so = u32(r, base + 8); blkarr = u32(r, base + 16); smparr = u32(r, base + 24); ext = u32(r, base + 32);
    sh = SONG_HDR(so);
    if (so < 52 || !in_range(r, sh, 284) || blkarr < 52) { if (err) snprintf(err, (size_t)errlen, "Bad MED header"); return 0; }
    if (ext && !in_range(r, ext, 80)) ext = 0;
    nblocks = (int)u16(r, sh + SG_NUMBLOCKS);
    nsmp = (int)u8(r, sh + SG_NUMSAMPLES);
    if (nsmp > 63 || nblocks < 1 || !in_range(r, blkarr, (uint32_t)nblocks * 4)) { if (err) snprintf(err, (size_t)errlen, "Bad MED song"); return 0; }
    if (nsmp && (!smparr || !in_range(r, smparr, (uint32_t)nsmp * 4))) { if (err) snprintf(err, (size_t)errlen, "Bad MED instrument table"); return 0; }
    if (nblocks > MAX_BLOCKS) { if (err) snprintf(err, (size_t)errlen, "%d blocks: IlaMED holds %d", nblocks, MAX_BLOCKS); return 0; }
    if (ext) *next = u32(r, ext + EX_NEXTMOD);

    flags = (int)u8(r, sh + SG_FLAGS); flags2 = (int)u8(r, sh + SG_FLAGS2);
    c->mix = (flags2 & F2_MIX) != 0;
    c->hw = c->ver < 2 || !c->mix;
    c->is8ch = (flags & F_8CHANNEL) != 0;
    c->bpmmode = (flags2 & F2_BPM) != 0;
    c->rpb = 1 + (flags2 & F2_BMASK);
    c->volhex = (flags & F_VOLHEX) != 0;
    c->transpose = (int8_t)u8(r, sh + SG_TRANSPOSE);

    /* blocks: layout and width */
    for (b = 0; b < nblocks; b++) {
        uint32_t bo = u32(r, blkarr + 4 * b);
        if (!bo || !block_info(c, bo, &bi[b])) { memset(&bi[b], 0, sizeof(bi[b])); bi[b].rows = 64; continue; }
        if (bi[b].tracks > tracks) tracks = bi[b].tracks;
    }
    for (b = 0, nparts = 0; b < nblocks; b++) {
        part_first[b] = nparts;
        nparts += bi[b].rows > 0 ? (bi[b].rows + MAX_ROWS - 1) / MAX_ROWS : 1;
        if (bi[b].rows > MAX_ROWS) rep->blocks_split++;
    }
    if (nparts > MAX_BLOCKS) { if (err) snprintf(err, (size_t)errlen, "Too many blocks after splitting long ones (%d)", nparts); return 0; }
    rep->tracks = tracks;
    if (c->is8ch && !c->mix && tracks >= 5 && tracks <= 8) rep->chmode58 = tracks;
    rep->blocks = nblocks;
    if (tracks > MAX_TRACKS) { rep->tracks_dropped = tracks - MAX_TRACKS; tracks = MAX_TRACKS; }

    /* sequence (flat, as OpenMPT: sections one after the other) */
    if (c->ver < 2) {
        int len = (int)u16(r, sh + SG_SONGLEN);
        if (len > 256) len = 256;
        for (i = 0; i < len && nseq < MAX_SEQ; i++) {
            int blk = (int)u8(r, sh + SG_SONG + i);
            if (blk < nblocks) { seq_map[i] = nseq; seq_med[nseq++] = (uint16_t)blk; }
            else seq_map[i] = nseq;
        }
        seq_map[len < 0 ? 0 : len] = nseq;
    } else {
        uint32_t m2 = sh + SG_SONG;
        uint32_t pst = u32(r, m2 + M2_PSEQTAB), sct = u32(r, m2 + M2_SECTAB);
        int nps = (int)u16(r, m2 + M2_NUMPSEQ), nsec = (int)u16(r, sh + SG_SONGLEN), k, pos = 0;
        for (k = 0; k < nsec && in_range(r, sct, (uint32_t)nsec * 2); k++) {
            int sec = (int)u16(r, sct + 2 * k), len;
            uint32_t po;
            if (sec >= nps) continue;
            po = u32(r, pst + 4 * sec);
            if (!po || !in_range(r, po, 42)) continue;
            len = (int)u16(r, po + 40);
            for (i = 0; i < len && in_range(r, po + 42 + 2 * i, 2); i++) {
                int blk = (int)u16(r, po + 42 + 2 * i);
                if (pos <= MAX_SEQ) seq_map[pos] = nseq;
                pos++;
                if (blk < 0x8000 && blk < nblocks && nseq < MAX_SEQ) seq_med[nseq++] = (uint16_t)blk;
            }
        }
        if (pos <= MAX_SEQ) seq_map[pos] = nseq;
        for (i = pos + 1; i <= MAX_SEQ; i++) seq_map[i] = nseq;
    }
    if (!nseq) { seq_med[0] = 0; nseq = 1; }

    /* song */
    song_clear(s);
    block_free(s->blocks[0]); s->blocks[0] = NULL; s->num_blocks = 0;
    s->tracks = tracks;
    if (ext && u32(r, ext + EX_SONGNAME)) {
        uint32_t no = u32(r, ext + EX_SONGNAME), nl = u32(r, ext + EX_SONGNAMELEN);
        rstr(r, no, nl, s->name, sizeof(s->name));
    }
    {
        double fb = med_bpm(u16(r, sh + SG_TEMPO), c->is8ch, c->mix, c->bpmmode, c->rpb);
        int b100 = iround(fb * 100.0), bpm;
        int tpl = (int)u8(r, sh + SG_TEMPO2);
        bpm = b100 / 100;
        if (bpm < BPM_MIN) { bpm = BPM_MIN; b100 = BPM_MIN * 100; }
        if (bpm >= BPM_MAX) { bpm = BPM_MAX; b100 = BPM_MAX * 100; if (fb > BPM_MAX) rep->tempo_clamped++; }
        s->bpm = bpm;
        s->bpm_frac = b100 % 100;
        s->tpl = tpl < 1 ? 1 : tpl > 32 ? 32 : tpl;
        s->lpb = c->bpmmode ? c->rpb : 4;
    }
    if (u8(r, sh + SG_MASTER)) s->master_vol = (int)(u8(r, sh + SG_MASTER) > 64 ? 64 : u8(r, sh + SG_MASTER));
    if (!(flags & F_STSLIDE)) s->flags |= SONGF_MED_SLIDES;
    if (c->mix) s->flags |= SONGF_MED_MIX;
    /* track volume and pan */
    for (i = 0; i < MAX_TRACKS; i++) {
        s->track[i].pan = (int8_t)(((i & 3) == 0 || (i & 3) == 3) ? -16 : 16);   /* Amiga LRRL */
        s->track[i].volume = 64;
    }
    if (c->ver < 2) {
        for (i = 0; i < 16 && i < tracks; i++) { unsigned v = u8(r, sh + SG_TRKVOL + i); s->track[i].volume = (int8_t)(v > 64 ? 64 : v); }
    } else {
        uint32_t m2 = sh + SG_SONG, tv = u32(r, m2 + M2_TRKVOLS), tp = u32(r, m2 + M2_TRKPAN);
        int freepan = !c->hw && (u32(r, m2 + M2_FLAGS3) & F3_FREEPAN);
        if (tv && in_range(r, tv, (uint32_t)tracks))
            for (i = 0; i < tracks; i++) { unsigned v = u8(r, tv + i); s->track[i].volume = (int8_t)(v > 64 ? 64 : v); }
        {   /* volume adjust (%) and free pan halve the mix level, as in SoundStudio */
            unsigned va = u16(r, m2 + 24);
            int g = va ? (int)(va > 800 ? 800 : va) : 100;
            if (freepan) g /= 2;
            s->mix_gain = (uint16_t)(g < 1 ? 1 : g);
        }
        {   /* mix echo */
            unsigned et = u8(r, m2 + 28), ed = u8(r, m2 + 29), el = u16(r, m2 + 30);
            int sep = (int8_t)u8(r, m2 + 32);
            s->med_sep = (int8_t)(sep < -4 ? -4 : sep > 4 ? 4 : sep);
            if (et == 1 || et == 2) {
                s->echo_type = (uint8_t)et;
                s->echo_depth = (uint8_t)(ed ? (ed > 9 ? 9 : ed) : 1);
                s->echo_ms = (uint16_t)(el < 1 ? 1 : el > 2000 ? 2000 : el);
            }
        }
        if ((freepan || c->ver > 2) && tp && in_range(r, tp, (uint32_t)tracks))
            for (i = 0; i < tracks; i++) { int v = (int8_t)u8(r, tp + i); s->track[i].pan = (int8_t)(v < -16 ? -16 : v > 16 ? 16 : v); }
    }

    load_instruments(c, s, smparr, nsmp, sh, ext);
    if (ext) load_midi(c, s, ext);

    /* blocks: pass 0 measures the note range of each instrument, pass 1 writes */
    for (pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            /* instruments played below C-1: lower the sample by octaves */
            for (i = 1; i < 64; i++) {
                InsInfo *ii = &c->ins[i];
                if (!ii->used || ii->emin >= 1 || ii->emin > ii->emax) continue;
                ii->octs = (1 - ii->emin + 11) / 12;
                s->instr[i].smp.base_rate = (uint32_t)(((c->mix ? MED_MIX_C2 : MED_HW_C2) << 8) >> ii->octs) >> 8;
                if (!s->instr[i].smp.base_rate) s->instr[i].smp.base_rate = 1;
            }
            for (b = 0; b < nparts; b++) {
                if (song_add_block(s, 64) < 0) ERR("Out of memory");
            }
        }
        for (i = 0; i < MAX_TRACKS; i++) carry_ins[i] = 0;
        for (b = 0; b < nblocks; b++) {
            BlkInfo *k = &bi[b];
            int row, tr, last_ins[MAX_TRACKS];
            for (tr = 0; tr < MAX_TRACKS; tr++) last_ins[tr] = 0;
            if (pass == 1) {
                int p, np = k->rows > 0 ? (k->rows + MAX_ROWS - 1) / MAX_ROWS : 1;
                for (p = 0; p < np; p++) {
                    Block *bl = s->blocks[part_first[b] + p];
                    int rows = k->rows - p * MAX_ROWS;
                    if (rows > MAX_ROWS) rows = MAX_ROWS;
                    if (rows < 1) rows = k->rows > 0 ? 1 : 64;
                    if (!block_resize(bl, rows)) ERR("Out of memory");
                    if (k->tracks >= 1 && k->tracks < tracks) bl->width = (uint16_t)k->tracks;   /* OctaMED's tracks of this block */
                    if (k->name && k->namelen) rstr(r, k->name, k->namelen, bl->name, sizeof(bl->name));
                }
            }
            if (!k->cells) continue;
            for (row = 0; row < k->rows; row++)
                for (tr = 0; tr < k->tracks && tr < MAX_TRACKS; tr++) {
                    MedCell m;
                    int e = 0, j, nfx = 0, vol = -1, midi;
                    Fx fx[2];
                    read_cell(c, k, row, tr, &m);
                    if (m.ins) last_ins[tr] = carry_ins[tr] = m.ins;
                    /* MIDI track? A track without an instrument yet in this block goes on with the
                     * previous block's (in file order: a guess, but MIDI songs keep their
                     * instruments on their tracks) */
                    {
                        int mi = last_ins[tr] ? last_ins[tr] : carry_ins[tr];
                        midi = mi > 0 && mi < 64 && s->instr[mi].midi_ch;
                    }
                    if (m.note > 0 && midi) {
                        /* MIDI: the MED note as it is (1 = C-1 = MIDI note 0), with the song's and the
                         * instrument's transpose (measured) */
                        e = m.note + c->transpose + c->ins[last_ins[tr] ? last_ins[tr] & 63 : carry_ins[tr] & 63].transpose;
                        if (pass == 0) continue;
                    } else if (m.note > 0) {
                        e = eff_note(c, m.note, last_ins[tr], k->vol7bit);
                        if (pass == 0) {
                            InsInfo *ii = &c->ins[last_ins[tr] & 63];
                            if (e > -1000) { if (e < ii->emin) ii->emin = e; if (e > ii->emax) ii->emax = e; }
                            continue;
                        }
                    }
                    if (pass == 0) continue;
                    {
                        Block *bl = s->blocks[part_first[b] + row / MAX_ROWS];
                        Cell *ce = block_cell(bl, row % MAX_ROWS, tr);
                        if (m.note > 0 && e > -1000) {
                            int n = e + (midi ? 0 : 12 * c->ins[last_ins[tr] & 63].octs);
                            if (n < 1 || n > NOTE_MAX) { rep->notes_clamped++; n = n < 1 ? 1 : NOTE_MAX; }
                            ce->note = (uint8_t)n;
                        } else if (m.note < 0) ce->note = NOTE_OFF;
                        ce->instr = (uint8_t)m.ins;
                        for (j = 0; j < m.n; j++) {
                            Fx f;
                            int v = -1, res;
                            if (!m.cmd[j] && !m.p1[j]) continue;
                            res = (midi ? conv_midi_fx : conv_fx)(c, m.cmd[j], m.p1[j], m.p2[j], m.note != 0, k->vol7bit, &f, &v);
                            if (res == 2) {
                                if (vol < 0) { vol = v; continue; }
                                f.cmd = 0x0C; f.arg = (uint8_t)v;   /* second volume: as a command */
                                res = 1;
                            }
                            if (res != 1) continue;
                            if (f.cmd == 0x0B) {              /* position jump: remap to the IlaMED sequence */
                                int t = seq_map[f.arg];
                                f.arg = (uint8_t)(t > 255 ? 255 : t);
                            }
                            if (nfx < 2) fx[nfx++] = f;
                            else {
                                /* full: commands that drive the whole song (tempo, jumps,
                                 * loops) win over ones that only colour this track */
                                int q, repl = -1;
                                if (is_global_fx(f.cmd))
                                    for (q = 0; q < 2; q++) if (!is_global_fx(fx[q].cmd)) { repl = q; break; }
                                if (repl >= 0) fx[repl] = f;
                                rep->no_room++;
                            }
                        }
                        if (vol >= 0) ce->vol = (uint8_t)(vol + 1);
                        if (nfx > 0) { ce->cmd = fx[0].cmd; ce->arg = fx[0].arg; }
                        if (nfx > 1) { ce->cmd2 = fx[1].cmd; ce->arg2 = fx[1].arg; }
                    }
                }
        }
    }

    /* sequence: each MED block expands to its parts */
    s->seq_len = 0;
    for (i = 0; i < nseq; i++) {
        int blk = seq_med[i], p, np = bi[blk].rows > 0 ? (bi[blk].rows + MAX_ROWS - 1) / MAX_ROWS : 1;
        for (p = 0; p < np && s->seq_len < MAX_SEQ; p++) s->seq[s->seq_len++] = (uint16_t)(part_first[blk] + p);
    }
    if (rep->blocks_split) {
        /* split blocks shift later positions: fix 0B targets */
        static int pos_new[MAX_SEQ + 1];
        int q = 0;
        for (i = 0; i < nseq; i++) {
            int blk = seq_med[i];
            pos_new[i] = q;
            q += bi[blk].rows > 0 ? (bi[blk].rows + MAX_ROWS - 1) / MAX_ROWS : 1;
        }
        pos_new[nseq] = q;
        for (b = 0; b < s->num_blocks; b++) {
            Block *bl = s->blocks[b];
            int row, tr;
            for (row = 0; row < bl->rows; row++)
                for (tr = 0; tr < bl->tracks; tr++) {
                    Cell *ce = block_cell(bl, row, tr);
                    if (ce->cmd == 0x0B && ce->arg <= nseq) ce->arg = (uint8_t)(pos_new[ce->arg] > 255 ? 255 : pos_new[ce->arg]);
                    if (ce->cmd2 == 0x0B && ce->arg2 <= nseq) ce->arg2 = (uint8_t)(pos_new[ce->arg2] > 255 ? 255 : pos_new[ce->arg2]);
                }
        }
    }
    if (!song_set_tracks(s, tracks)) ERR("Out of memory");

    snprintf(rep->msg, sizeof(rep->msg), "MMD%d: %d tracks, %d blocks, %d instruments",
             c->ver, rep->tracks, nblocks, rep->instruments);
    return 1;
fail:
    song_clear(s);
    return 0;
}

static const char *cmd_name(int c)
{
    switch (c) {
    case 0x08: return "hold/decay";
    case 0x0E: return "synth jump";
    case 0x10: return "MIDI";
    case 0x13: return "MIDI pitchbend";
    case 0x15: return "finetune";
    case 0x17: return "MIDI volume";
    case 0x1C: return "MIDI preset";
    case 0x20: return "20 00 yy";
    case 0x21: return "slide up const";
    case 0x22: return "slide down const";
    case 0x29: return "relative offset";
    case 0x2F: return "2F";
    }
    return NULL;
}

/* A multi-module file: the first module is the song, the modules chained after it (nextmod) become the other songs of
 * the project; an instrument two modules have in common is kept once. */
int med_import_mem(Song *s, const uint8_t *d, uint32_t size, MedReport *rep, char *err, int errlen)
{
    uint32_t next = 0, last = 0;
    MedReport dummy;
    int n = 0, want;
    if (!rep) rep = &dummy;
    if (!med_import_at(s, d, size, 0, &next, rep, err, errlen)) return 0;
    want = size > 51 ? d[51] : 0;                    /* extra_songs: the number of songs - 1 (nextmod alone can be garbage) */
    while (next && want-- > 0 && next > last && next < size && n < MAX_SONGS - 1) {
        Song *t = song_new();
        MedReport r2;
        uint32_t after = 0;
        char e2[64];
        if (!t) break;
        last = next;
        if (med_import_at(t, d, size, next, &after, &r2, e2, sizeof e2) && song_merge(s, t) >= 0) n++;
        else rep->songs_skipped++;
        song_free(t);
        next = after;
    }
    rep->extra_songs = n;
    return 1;
}

void med_report_text(const MedReport *r, char *out, int outlen)
{
    int n = 0, i, k = 0;
#define ADD(...) do { if (n < outlen) n += snprintf(out + n, (size_t)(outlen - n), __VA_ARGS__); } while (0)
    out[0] = 0;
    ADD("%s\n", r->msg);
    if (r->chmode58) ADD("- OctaMED %d-channel mode (samples loaded in that mode are stored halved)\n", r->chmode58);
    if (r->tracks_dropped) ADD("- %d tracks beyond %d dropped\n", r->tracks_dropped, MAX_TRACKS);
    if (r->blocks_split) ADD("- %d blocks longer than %d rows split\n", r->blocks_split, MAX_ROWS);
    if (r->synth) ADD("- %d synth/hybrid instruments (tables and waveforms imported)\n", r->synth);
    if (r->stereo) ADD("- %d stereo samples mixed to mono\n", r->stereo);
    if (r->pingpong) ADD("- %d ping-pong loops unrolled\n", r->pingpong);
    if (r->skipped_instr) ADD("- %d instruments not loaded (packed or broken)\n", r->skipped_instr);
    if (r->midi_instr) ADD("- %d MIDI instruments (played on MIDI out)\n", r->midi_instr);
    if (r->midi_msgs) ADD("- %d MIDI messages (command 10)\n", r->midi_msgs);
    if (r->extra_songs) ADD("- %d more songs of the file imported as songs of the project\n", r->extra_songs);
    if (r->songs_skipped) ADD("- %d more songs could not be imported (no room or damaged)\n", r->songs_skipped);
    if (r->no_room) ADD("- %d commands lost (more than 2 in one cell)\n", r->no_room);
    if (r->notes_clamped) ADD("- %d notes out of range\n", r->notes_clamped);
    if (r->tempo_clamped) ADD("- %d tempos above the IlaMED range\n", r->tempo_clamped);
    for (i = 0; i < 64; i++) if (r->cmd_dropped[i]) k++;
    if (k) {
        ADD("- commands not supported:");
        for (i = 0; i < 64; i++)
            if (r->cmd_dropped[i]) {
                const char *nm = cmd_name(i);
                if (nm) ADD(" %02X %s (%lu)", i, nm, (unsigned long)r->cmd_dropped[i]);
                else ADD(" %02X (%lu)", i, (unsigned long)r->cmd_dropped[i]);
            }
        ADD("\n");
    }
#undef ADD
}
