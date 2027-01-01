/*
 * IlaMED - VGM parser / writer / event decoding (see vgm.h)
 * License: GPL-2.0-or-later
 */
#include "vgm.h"
#include "inflate.h"
#include "../sid/psid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* header clock slot of each chip */
static const uint8_t clk_off[VC_COUNT] = {
    0x0C, 0x10, 0x2C, 0x30, 0x38, 0x44, 0x48, 0x4C, 0x50, 0x54, 0x58, 0x5C,
    0x74, 0x98, 0x9C, 0xB4, 0, 0xE8, 0x60,
    0x84, 0x80, 0xA4, 0x90, 0, 0, 0,   /* NES, Game Boy, HuC6280, OKIM6258; Namco WSG, 52XX, 54XX (no slot: IWSG header) */
    0xA8                               /* C140 */
};
static const char *const chip_names[VC_COUNT] = {
    "SN76489", "YM2413", "YM2612", "YM2151", "SegaPCM", "YM2203", "YM2608", "YM2610",
    "YM3812", "YM3526", "Y8950", "YMF262", "AY8910", "OKIM6295", "K051649", "QSound", "SID", "K007232", "YMF278B",
    "NES", "GameBoy", "HuC6280", "OKIM6258", "NamcoWSG", "Namco52XX", "Namco54XX", "C140"
};

const char *vgm_chip_name(VgmChip c) { return c < VC_COUNT ? chip_names[c] : "?"; }

ChipType vgm_chip_type(VgmChip c)
{
    switch (c) {
    case VC_SN76489: return CHIP_SN76489;
    case VC_YM2612: return CHIP_YM2612;
    case VC_YM2151: return CHIP_YM2151;
    case VC_SEGAPCM: return CHIP_SEGAPCM;
    case VC_YM2203: return CHIP_YM2203;
    case VC_YM2608: return CHIP_CORE_YM2608;
    case VC_YM2610: return CHIP_YM2610;
    case VC_YM3812: case VC_YM3526: return CHIP_YM3812;   /* the OPL is a subset of the OPL2 */
    case VC_Y8950: return CHIP_CORE_Y8950;
    case VC_YM2413: return CHIP_CORE_YM2413;
    case VC_YMF262: return CHIP_CORE_YMF262;
    case VC_AY8910: return CHIP_AY8910;
    case VC_OKIM6295: return CHIP_OKIM6295;
    case VC_K051649: return CHIP_K051649;
    case VC_QSOUND: return CHIP_QSOUND;
    case VC_SID: return CHIP_SID;
    case VC_K007232: return CHIP_K007232;
    case VC_YMF278B: return CHIP_CORE_YMF278B;
    case VC_NAMCOWSG: return CHIP_NAMCO_WSG;
    case VC_GAMEBOY: return CHIP_CORE_GAMEBOY;
    case VC_NES: return CHIP_CORE_NES;
    case VC_HUC6280: return CHIP_CORE_HUC6280;
    case VC_OKIM6258: return CHIP_CORE_OKIM6258;
    case VC_NAMCO52XX: return CHIP_CORE_NAMCO52XX;
    case VC_NAMCO54XX: return CHIP_CORE_NAMCO54XX;
    case VC_C140: return CHIP_CORE_C140;
    default: return CHIP_COUNT;
    }
}

int vgm_chip_channels(VgmChip c)
{
    switch (c) {
    case VC_SN76489: return 4;
    case VC_YM2612: return 6;
    case VC_YM2151: return 8;
    case VC_SEGAPCM: return 16;
    case VC_YM2203: return 6;
    case VC_YM2608: return 16;
    case VC_YM2610: return 16;
    case VC_YM3812: case VC_YM3526: return 9;
    case VC_YM2413: return 9;
    case VC_Y8950: return 10;                          /* and the ADPCM voice */
    case VC_YMF262: return 18;
    case VC_AY8910: return 3;
    case VC_OKIM6295: return 4;
    case VC_K051649: return 5;
    case VC_QSOUND: return 16;
    case VC_SID: return 3;
    case VC_K007232: return 2;
    case VC_YMF278B: return 24;                        /* the wavetable voices (its FM is an OPL3's) */
    case VC_NAMCOWSG: return 8;                        /* 3 on the Pac-Man / Galaga boards */
    case VC_GAMEBOY: return 4;                         /* pulse 1 (sweep), pulse 2, wave, noise */
    case VC_NES: return 6;                             /* pulse 1, 2, triangle, noise, DMC, FDS */
    case VC_HUC6280: return 6;                         /* the converter also names their DDA (7-12) and noise (13-14) */
    case VC_OKIM6258: return 1;
    case VC_NAMCO52XX: return 1;
    case VC_NAMCO54XX: return 3;                       /* its sound types A, B, C */
    case VC_C140: return 24;
    default: return 0;
    }
}

/* ------------------------------------------------------------------ */
/* SID music files: run in a small C64 (core/sid/psid.c), the writes to  */
/* the SID become events of chip VC_SID                                 */
/* ------------------------------------------------------------------ */
static int g_sid_song, g_sid_secs = VGM_SID_DEFAULT_SECS;

void vgm_sid_options(int song, int seconds)
{
    g_sid_song = song < 0 ? 0 : song;
    g_sid_secs = seconds < 1 ? VGM_SID_DEFAULT_SECS : seconds > VGM_SID_MAX_SECS ? VGM_SID_MAX_SECS : seconds;
}

int vgm_is_sid(const uint8_t *d, uint32_t len)
{
    return psid_probe(d, len) || (len >= 8 + 0x76 && !memcmp(d, "ILSD", 4) && psid_probe(d + 8, len - 8));
}

uint8_t *vgm_sid_wrap(const uint8_t *sid, uint32_t len, int song, int seconds, uint32_t *out_len)
{
    uint8_t *o;
    if (len >= 8 && !memcmp(sid, "ILSD", 4)) { sid += 8; len -= 8; }
    o = (uint8_t *)malloc(len + 8);
    if (!o) return NULL;
    memcpy(o, "ILSD", 4);
    o[4] = 1; o[5] = (uint8_t)song; o[6] = (uint8_t)(seconds >> 8); o[7] = (uint8_t)seconds;
    memcpy(o + 8, sid, len);
    *out_len = len + 8;
    return o;
}

/* what vgm_write compares to know the events are still those made from the SID file */
static uint32_t ev_sum(const VgmFile *v)
{
    uint32_t h = 2166136261u, i;
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        uint32_t x = ((uint32_t)e->kind << 24) ^ ((uint32_t)e->flags << 16) ^ ((uint32_t)e->inst << 8) ^ e->reg;
        h = (h ^ x) * 16777619u;
        h = (h ^ e->val) * 16777619u;
    }
    h = (h ^ (uint32_t)v->loop_ev) * 16777619u;
    return h ^ v->nev;
}

typedef struct {
    VgmFile *v;
    uint32_t clock;
    uint64_t last;          /* samples */
    uint8_t  regs[2][25];
    uint32_t third, nomem;
} SidBuild;

static int push(VgmFile *v, const VgmEvent *e);

static void sid_wait(SidBuild *b, uint64_t t)
{
    VgmEvent e;
    if (t <= b->last) return;
    memset(&e, 0, sizeof e);
    e.kind = VE_WAIT; e.op = 0x61; e.ch = -1; e.val = (uint32_t)(t - b->last);
    if (!push(b->v, &e)) b->nomem++;
    b->last = t;
}

static void sid_write_cb(void *ud, uint64_t cyc, int sid, int reg, int val)
{
    SidBuild *b = (SidBuild *)ud;
    VgmEvent e;
    if (sid > 1) { b->third++; return; }
    uint64_t smp, at;
    if (b->regs[sid][reg] == val) return;              /* the same value again: nothing changes in a SID */
    b->regs[sid][reg] = (uint8_t)val;
    smp = cyc * 44100 / b->clock;
    at = cyc - (smp * b->clock + 44099) / 44100;       /* cycles after the sample's own (0-23) */
    if ((int64_t)at < 0) at = 0;
    sid_wait(b, smp);
    memset(&e, 0, sizeof e);
    e.kind = VE_WRITE; e.op = 0xD7; e.chip = VC_SID; e.inst = (uint8_t)sid; e.reg = (uint16_t)reg; e.val = (uint32_t)val; e.ch = -1;
    e.port = (uint8_t)(at > 31 ? 31 : at);
    if (!push(b->v, &e)) b->nomem++;
}

static void wr_le32(uint8_t *p, uint32_t v);
void vgm_retime(VgmFile *v);

/* A PSID plays forever and says nothing of where it repeats: the loop is where the notes start over.
 * The state at the end of every play call (each voice's frequency, control, attack/decay,
 * sustain/release, the filter routing and the volume; not the pulse width or the cutoff, which
 * often run on across the repeat) is compared with the one a period earlier; the shortest period
 * that holds from some point to the end of the capture, over at least one whole period, is the loop.
 * The events past its first repeat are dropped. */
static void sid_find_loop(VgmFile *v, double per)
{
    static const uint8_t used[] = { 0, 1, 4, 5, 6, 7, 8, 11, 12, 13, 14, 15, 18, 19, 20, 0x17, 0x18 };
    uint32_t n, k, i, j, P, L = 0, best = 0, cut, at;
    uint32_t *h;
    uint8_t r[2][32];
    if (per < 100 || !v->nev) return;
    n = (uint32_t)(v->total_samples / per);
    if (n < 202) return;
    n -= 2;                         /* the last calls may not have ended inside the capture */
    h = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (!h) return;
    memset(r, 0, sizeof r);
    for (k = 0, i = 0; k < n; k++) {
        double end = (k + 1) * per;
        uint32_t x = 2166136261u;
        for (; i < v->nev && v->ev[i].time < end; i++)
            if (v->ev[i].kind == VE_WRITE && v->ev[i].chip == VC_SID && v->ev[i].reg < 32) r[v->ev[i].inst & 1][v->ev[i].reg] = (uint8_t)v->ev[i].val;
        for (j = 0; j < sizeof used; j++) { x = (x ^ r[0][used[j]]) * 16777619u; x = (x ^ r[1][used[j]]) * 16777619u; }
        h[k] = x;
    }
    for (P = (uint32_t)(10.0 * 44100 / per); P <= n / 2; P++) {    /* not a short riff at the very end */
        int64_t q;
        if (h[n - 1] != h[n - 1 - P]) continue;
        for (q = (int64_t)n - 1 - P; q >= 0 && h[q] == h[q + P]; q--) ;
        if (n - P - (uint32_t)(q + 1) >= P) { best = P; L = (uint32_t)(q + 1); break; }
    }
    free(h);
    if (!best) return;
    cut = (uint32_t)((L + best) * per + 0.5);
    at = (uint32_t)(L * per + 0.5);
    for (i = 0; i < v->nev && v->ev[i].time < cut; i++) ;
    v->nev = i;
    vgm_retime(v);
    if (v->total_samples > cut && v->nev && v->ev[v->nev - 1].kind == VE_WAIT) {
        VgmEvent *w = &v->ev[v->nev - 1];
        w->val -= v->total_samples - cut;
    } else if (v->total_samples < cut) {
        VgmEvent e;
        memset(&e, 0, sizeof e);
        e.kind = VE_WAIT; e.op = 0x61; e.ch = -1; e.val = cut - v->total_samples;
        push(v, &e);
    }
    for (i = 0; i < v->nev && v->ev[i].time < at; i++) ;
    v->loop_ev = (int32_t)i;
    vgm_retime(v);
}

static int sid_load(VgmFile *v, const uint8_t *data, uint32_t len, char *err, int errlen)
{
    PsidHeader h;
    PsidStats st;
    SidBuild b;
    int song = g_sid_song, secs = g_sid_secs;
    if (!memcmp(data, "ILSD", 4)) {
        song = data[5]; secs = (data[6] << 8) | data[7];
        if (secs < 1) secs = VGM_SID_DEFAULT_SECS;
        data += 8; len -= 8;
    }
    if (!psid_header(data, len, &h, err, errlen)) return 0;
    if (song < 1 || song > h.songs) song = h.start;
    memset(&b, 0, sizeof b);
    b.v = v;
    b.clock = psid_clock(&h);
    if (!psid_run(data, len, song, (uint32_t)secs, sid_write_cb, &b, &st, err, errlen)) { vgm_free(v); return 0; }
    sid_wait(&b, (uint64_t)secs * 44100);
    v->header_len = 0x100;
    v->header = (uint8_t *)calloc(1, 0x100);
    v->sid = (uint8_t *)malloc(len);
    if (b.nomem || !v->header || !v->sid) { vgm_free(v); snprintf(err, (size_t)errlen, "out of memory"); return 0; }
    memcpy(v->header, "Vgm ", 4);
    wr_le32(v->header + 8, 0x171);
    wr_le32(v->header + 0x34, 0x100 - 0x34);
    memcpy(v->header + 0xF4, "ISID", 4);
    wr_le32(v->header + 0xF8, b.clock | (h.nsid >= 2 ? 0x40000000u : 0) | (h.model[0] == 8580 ? 0x80000000u : 0));
    v->version = 0x171;
    v->clock[VC_SID] = b.clock;
    v->dual[VC_SID] = h.nsid >= 2;
    v->clkflag[VC_SID] = h.model[0] == 8580;
    memcpy(v->sid, data, len);
    v->sid_len = len;
    v->sid_song = (uint16_t)song;
    v->sid_secs = (uint16_t)secs;
    v->sid_songs = (uint16_t)h.songs;
    v->sid_ntsc = (uint8_t)h.ntsc;
    snprintf(v->title, sizeof v->title, "%s", h.name);
    snprintf(v->author, sizeof v->author, "%s", h.author);
    snprintf(v->game, sizeof v->game, "%s", h.released);
    snprintf(v->system, sizeof v->system, "Commodore 64 (%s, %d)", h.ntsc ? "NTSC" : "PAL", h.model[0]);
    if (b.third) snprintf(v->missing_chips, sizeof v->missing_chips, "3rd SID");
    vgm_retime(v);
    if (st.calls) sid_find_loop(v, (double)secs * 44100 / st.calls);
    v->sid_sum = ev_sum(v);
    err[0] = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* command table                                                       */
/* ------------------------------------------------------------------ */
static uint32_t cmd_len(const uint8_t *p, uint32_t avail)
{
    uint8_t op = p[0];
    if (op >= 0x30 && op <= 0x3F) return 2;
    if (op >= 0x40 && op <= 0x4E) return 3;
    if (op == 0x4F || op == 0x50) return 2;
    if (op >= 0x51 && op <= 0x5F) return 3;
    if (op == 0x61) return 3;
    if (op == 0x62 || op == 0x63 || op == 0x66) return 1;
    if (op == 0x64) return 4;
    if (op == 0x67) { if (avail < 7) return 0; return 7 + (rd_le32(p + 3) & 0x7fffffff); }
    if (op == 0x68) return 12;
    if (op >= 0x70 && op <= 0x8F) return 1;
    if (op == 0x90 || op == 0x91 || op == 0x95) return 5;
    if (op == 0x92) return 6;
    if (op == 0x93) return 11;
    if (op == 0x94) return 2;
    if (op >= 0xA0 && op <= 0xBF) return 3;
    if (op >= 0xC0 && op <= 0xDF) return 4;
    if (op >= 0xE0) return 5;
    return 0;   /* 0x60, 0x65, 0x69-0x6F, 0x96-0x9F: undefined */
}

/* 0x51-0x5F (and 0xA1-0xAF for the 2nd chip): chip + port */
static const struct { uint8_t chip, port; } op5x[16] = {
    { VC_NONE, 0 },  { VC_YM2413, 0 }, { VC_YM2612, 0 }, { VC_YM2612, 1 },
    { VC_YM2151, 0 }, { VC_YM2203, 0 }, { VC_YM2608, 0 }, { VC_YM2608, 1 },
    { VC_YM2610, 0 }, { VC_YM2610, 1 }, { VC_YM3812, 0 }, { VC_YM3526, 0 },
    { VC_Y8950, 0 },  { VC_NONE, 0 },   { VC_YMF262, 0 }, { VC_YMF262, 1 }
};

/* decode a register write; returns 0 if p is not a (known) write */
static int decode_write(const uint8_t *p, VgmEvent *e)
{
    uint8_t op = p[0];
    e->kind = VE_WRITE; e->op = op; e->inst = 0; e->port = 0; e->reg = 0;
    if (op == 0x50 || op == 0x30) { e->chip = VC_SN76489; e->inst = op == 0x30; e->val = p[1]; return 1; }
    if (op == 0x4F || op == 0x3F) { e->chip = VC_SN76489; e->inst = op == 0x3F; e->port = 1; e->val = p[1]; return 1; }
    if ((op >= 0x51 && op <= 0x5F) || (op >= 0xA1 && op <= 0xAF)) {
        int k = op & 0x0f;
        if (op5x[k].chip == VC_NONE) return 0;
        e->chip = op5x[k].chip; e->port = op5x[k].port; e->inst = op >= 0xA1;
        e->reg = p[1]; e->val = p[2];
        return 1;
    }
    if (op == 0xA0) { e->chip = VC_AY8910; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0xB4) { e->chip = VC_NES; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0xB9) { e->chip = VC_HUC6280; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0x41) { e->chip = VC_K007232; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0xB3) { e->chip = VC_GAMEBOY; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0xB7) { e->chip = VC_OKIM6258; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0xB8) { e->chip = VC_OKIM6295; e->inst = p[1] >> 7; e->reg = p[1] & 0x7f; e->val = p[2]; return 1; }
    if (op == 0xC0) { e->chip = VC_SEGAPCM; e->inst = p[2] >> 7; e->reg = (uint16_t)((p[1] | (p[2] << 8)) & 0x7fff); e->val = p[3]; return 1; }
    if (op == 0xD4) { e->chip = VC_C140; e->inst = p[1] >> 7; e->reg = (uint16_t)(((p[1] & 0x7f) << 8) | p[2]); e->val = p[3]; return 1; }
    if (op == 0xC4) { e->chip = VC_QSOUND; e->reg = p[3]; e->val = ((uint32_t)p[1] << 8) | p[2]; return 1; }
    /* OPL4: port 0-1 its OPL3, port 2 the wavetable; bit 7 the second chip */
    if (op == 0xD0) { e->chip = VC_YMF278B; e->inst = p[1] >> 7; e->port = p[1] & 0x7f; e->reg = p[2]; e->val = p[3]; return 1; }
    if (op == 0xD2) { e->chip = VC_K051649; e->inst = p[1] >> 7; e->port = p[1] & 0x7f; e->reg = p[2]; e->val = p[3]; return 1; }
    /* IlaMED's own: bit 0 = which SID, bits 1-5 = the cycle in the sample (see chip_sid.cpp) */
    /* IlaMED's own: bit 7 = second chip, bits 0-6 = port (see vgm.h) */
    if (op == 0xD8) { e->chip = VC_NAMCOWSG; e->inst = p[1] >> 7; e->port = p[1] & 0x7f; e->reg = p[2]; e->val = p[3]; return 1; }
    if (op == 0xD9 || op == 0xDA) { e->chip = op == 0xD9 ? VC_NAMCO52XX : VC_NAMCO54XX; e->inst = p[1] >> 7; e->port = p[1] & 0x7f; e->reg = p[2]; e->val = p[3]; return 1; }
    if (op == 0xD7) { e->chip = VC_SID; e->inst = p[1] & 1; e->port = (p[1] >> 1) & 31; e->reg = p[2]; e->val = p[3]; return 1; }
    return 0;
}

static uint32_t encode_write(const VgmEvent *e, uint8_t *o)
{
    uint8_t op = e->op;
    o[0] = op;
    switch (op) {
    case 0x50: case 0x30: case 0x4F: case 0x3F: o[1] = (uint8_t)e->val; return 2;
    case 0xA0: case 0xB7: case 0xB8: case 0x41: case 0xB3: case 0xB4: case 0xB9: o[1] = (uint8_t)((e->reg & 0x7f) | (e->inst << 7)); o[2] = (uint8_t)e->val; return 3;
    case 0xC0: o[1] = (uint8_t)e->reg; o[2] = (uint8_t)(((e->reg >> 8) & 0x7f) | (e->inst << 7)); o[3] = (uint8_t)e->val; return 4;
    case 0xC4: o[1] = (uint8_t)(e->val >> 8); o[2] = (uint8_t)e->val; o[3] = (uint8_t)e->reg; return 4;
    case 0xD4: o[1] = (uint8_t)(((e->reg >> 8) & 0x7f) | (e->inst << 7)); o[2] = (uint8_t)e->reg; o[3] = (uint8_t)e->val; return 4;
    case 0xD0: case 0xD2: case 0xD8: case 0xD9: case 0xDA: o[1] = (uint8_t)((e->port & 0x7f) | (e->inst << 7)); o[2] = (uint8_t)e->reg; o[3] = (uint8_t)e->val; return 4;
    case 0xD7: o[1] = (uint8_t)((e->inst & 1) | ((e->port & 31) << 1)); o[2] = (uint8_t)e->reg; o[3] = (uint8_t)e->val; return 4;
    default:   o[1] = (uint8_t)e->reg; o[2] = (uint8_t)e->val; return 3;   /* 0x5x / 0xAx */
    }
}

const uint8_t *vgm_raw(const VgmFile *v, const VgmEvent *e) { return v->blob.data + e->val; }

uint32_t vgm_raw_len(const VgmFile *v, const VgmEvent *e)
{
    return cmd_len(v->blob.data + e->val, v->blob.size - e->val);
}

static uint32_t ev_wait(const VgmEvent *e)
{
    if (e->kind == VE_WAIT) return e->val;
    if (e->kind == VE_RAW && e->op >= 0x80 && e->op <= 0x8F) return e->op & 15;
    return 0;
}

/* ------------------------------------------------------------------ */
static int push(VgmFile *v, const VgmEvent *e)
{
    if (v->nev == v->cap) {
        uint32_t nc = v->cap ? v->cap * 2 : 4096;
        VgmEvent *n = (VgmEvent *)realloc(v->ev, nc * sizeof(VgmEvent));
        if (!n) return 0;
        v->ev = n; v->cap = nc;
    }
    v->ev[v->nev++] = *e;
    return 1;
}

static void gd3_str(const uint8_t *p, uint32_t len, uint32_t *pos, char *out, int outlen)
{
    int n = 0;
    while (*pos + 1 < len) {
        uint16_t c = (uint16_t)(p[*pos] | (p[*pos + 1] << 8));
        *pos += 2;
        if (!c) break;
        if (n < outlen - 1) out[n++] = (char)(c < 128 ? c : '?');
    }
    out[n] = 0;
}

/* the chips of the header that have no core: their parts are silent and not converted */
static void list_missing(VgmFile *v, const uint8_t *d, uint32_t len)
{
    static const struct { uint16_t off, ver; const char *name; } other[] = {
        { 0x40, 0x151, "RF5C68" },
        { 0x64, 0x151, "YMF271" }, { 0x68, 0x151, "YMZ280B" },
        { 0x6C, 0x151, "RF5C164" }, { 0x70, 0x151, "PWM" },
        { 0x88, 0x161, "MultiPCM" }, { 0x8C, 0x161, "uPD7759" }, { 0xA0, 0x161, "K054539" },
        { 0xAC, 0x161, "K053260" }, { 0xB0, 0x161, "Pokey" },
        { 0xC0, 0x171, "WonderSwan" }, { 0xC8, 0x171, "SAA1099" }, { 0xD8, 0x171, "C352" }, { 0xE0, 0x171, "GA20" } };
    uint32_t ver = rd_le32(d + 8), end = 0x40, i, n = 0;
    if (ver >= 0x150 && rd_le32(d + 0x34)) end = 0x34 + rd_le32(d + 0x34);
    /* the extra header of 1.70, when present, ends the clock fields */
    if (ver >= 0x170 && end > 0xC0 && rd_le32(d + 0xBC) && 0xBC + rd_le32(d + 0xBC) < end) end = 0xBC + rd_le32(d + 0xBC);
    for (i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        uint32_t o = other[i].off, clk;
        if (o + 4 > end || o + 4 > len || (ver < other[i].ver && o != 0x10)) continue;
        clk = rd_le32(d + o) & 0x3FFFFFFFu;
        if (clk < 1000 || clk > 100000000u || n + 12 >= sizeof(v->missing_chips)) continue;
        n += (uint32_t)snprintf(v->missing_chips + n, sizeof(v->missing_chips) - n, "%s%s", n ? ", " : "", other[i].name);
    }
}

static void parse_gd3(VgmFile *v)
{
    uint32_t pos = 12, len;
    char skip[8];
    if (!v->gd3 || v->gd3_len < 12) return;
    len = v->gd3_len;
    gd3_str(v->gd3, len, &pos, v->title, sizeof(v->title));
    gd3_str(v->gd3, len, &pos, skip, sizeof(skip));
    gd3_str(v->gd3, len, &pos, v->game, sizeof(v->game));
    gd3_str(v->gd3, len, &pos, skip, sizeof(skip));
    gd3_str(v->gd3, len, &pos, v->system, sizeof(v->system));
    gd3_str(v->gd3, len, &pos, skip, sizeof(skip));
    gd3_str(v->gd3, len, &pos, v->author, sizeof(v->author));
}

int vgm_parse(VgmFile *v, const uint8_t *data, uint32_t len, char *err, int errlen)
{
    uint8_t *unz = NULL;
    uint32_t data_start, pos, loop_abs = 0, gd3_abs = 0, eof_abs, i, end_pos = 0;
    uint32_t *evpos = NULL, evpos_cap = 0;
    int ok = 0, c;

    memset(v, 0, sizeof(*v));
    v->loop_ev = -1;
    buf_init(&v->blob);
    if (vgm_is_sid(data, len)) return sid_load(v, data, len, err, errlen);
    if (ila_is_gzip(data, len)) {
        unz = ila_gunzip(data, len, &len);
        if (!unz) { snprintf(err, errlen, "damaged .vgz (gzip)"); return 0; }
        data = unz;
    }
    if (len < 0x40 || memcmp(data, "Vgm ", 4)) { snprintf(err, errlen, "not a VGM file"); goto out; }
    list_missing(v, data, len);
    v->version = rd_le32(data + 8);
    data_start = (v->version >= 0x150 && rd_le32(data + 0x34)) ? 0x34 + rd_le32(data + 0x34) : 0x40;
    if (data_start < 0x40 || data_start >= len) { snprintf(err, errlen, "bad data offset"); goto out; }
    eof_abs = rd_le32(data + 4) ? 4 + rd_le32(data + 4) : len;
    if (eof_abs > len) eof_abs = len;
    if (rd_le32(data + 0x14)) gd3_abs = 0x14 + rd_le32(data + 0x14);
    if (rd_le32(data + 0x1C)) loop_abs = 0x1C + rd_le32(data + 0x1C);
    v->header_len = data_start;
    v->header = (uint8_t *)malloc(data_start);
    if (!v->header) goto oom;
    memcpy(v->header, data, data_start);

    for (c = 0; c < VC_COUNT; c++) {
        uint32_t clk;
        if (!clk_off[c] || (uint32_t)clk_off[c] + 4 > data_start) continue;
        /* 1.72 slots: in older files, and past the start of the extra header, these bytes are something else */
        if (c == VC_GAMEBOY && v->version < 0x161) continue;           /* a 1.61 slot */
        if (c == VC_NES && v->version < 0x161) continue;
        if (c == VC_HUC6280 && v->version < 0x161) continue;
        if (c == VC_K007232 && (v->version < 0x172 || (rd_le32(data + 0xBC) && 0xBC + rd_le32(data + 0xBC) < (uint32_t)clk_off[c] + 4))) continue;
        if (c == VC_OKIM6258 && v->version < 0x161) continue;
        if (c == VC_C140 && v->version < 0x161) continue;
        clk = rd_le32(data + clk_off[c]);
        v->dual[c] = (clk >> 30) & 1;
        v->clkflag[c] = (uint8_t)(clk >> 31);
        if (c == VC_YM2610) v->flags2610b = clk >> 31;
        v->clock[c] = clk & 0x3fffffff;
    }
    if (v->version < 0x110) {                   /* old files: OPN2/OPM clocks live in the OPLL slot */
        v->clock[VC_YM2612] = v->clock[VC_YM2151] = v->clock[VC_YM2413];
        v->dual[VC_YM2612] = v->dual[VC_YM2151] = v->dual[VC_YM2413];
    }
    if (data_start >= 0x100 && !memcmp(data + 0xF4, "ISID", 4)) {   /* IlaMED's: the SID of an edited SID file */
        uint32_t clk = rd_le32(data + 0xF8);
        v->clock[VC_SID] = clk & 0x3fffffff; v->dual[VC_SID] = (clk >> 30) & 1; v->clkflag[VC_SID] = (uint8_t)(clk >> 31);
    }
    if (data_start >= 0x108 && !memcmp(data + 0x100, "IWSG", 4)) {  /* IlaMED's: a Namco WSG recorded from MAME, past the */
        uint32_t clk = rd_le32(data + 0x104);                           /* 1.72 header (its 0xEC-0xFC are other chips) */
        v->clock[VC_NAMCOWSG] = clk & 0x3fffffff; v->dual[VC_NAMCOWSG] = (clk >> 30) & 1; v->clkflag[VC_NAMCOWSG] = (uint8_t)(clk >> 31);
        if (data_start >= 0x110) {                                      /* and the 52XX, the 54XX beside it */
            int k;
            for (k = 0; k < 2; k++) {
                VgmChip c = k ? VC_NAMCO54XX : VC_NAMCO52XX;
                clk = rd_le32(data + 0x108 + 4 * k);
                v->clock[c] = clk & 0x3fffffff; v->dual[c] = (clk >> 30) & 1; v->clkflag[c] = (uint8_t)(clk >> 31);
            }
        }
    }
    if (0x3C + 4 <= data_start) v->segapcm_intf = rd_le32(data + 0x3C);
    if (0x78 < data_start) v->ay_type = data[0x78];
    if (0x96 < data_start && v->version >= 0x161) v->c140_type = data[0x96];
    v->rate = 0x28 <= data_start ? rd_le32(data + 0x24) : 0;

    /* command stream */
    pos = data_start;
    for (;;) {
        VgmEvent e;
        uint32_t l;
        if (pos >= eof_abs) { snprintf(err, errlen, "no end-of-data command"); end_pos = pos; break; }
        if (data[pos] == 0x66) { end_pos = pos + 1; break; }
        l = cmd_len(data + pos, eof_abs - pos);
        if (!l || pos + l > eof_abs) { snprintf(err, errlen, "bad command %02X at %lX", data[pos], (unsigned long)pos); goto out; }
        memset(&e, 0, sizeof(e));
        e.ch = -1;
        if (decode_write(data + pos, &e)) {
            /* decoded */
        } else if (data[pos] == 0x61) {
            e.kind = VE_WAIT; e.op = 0x61; e.val = data[pos + 1] | (data[pos + 2] << 8);
        } else if (data[pos] == 0x62 || data[pos] == 0x63 || (data[pos] >= 0x70 && data[pos] <= 0x7F)) {
            e.kind = VE_WAIT; e.op = data[pos];
            e.val = data[pos] == 0x62 ? 735 : data[pos] == 0x63 ? 882 : (uint32_t)(data[pos] & 15) + 1;
        } else {
            e.kind = VE_RAW; e.op = data[pos];
            e.val = v->blob.size;
            buf_put(&v->blob, data + pos, l);
            if (v->blob.error) goto oom;
            if (!(e.op >= 0x80 && e.op <= 0x8F) && e.op != 0x67 && e.op != 0xE0 && e.op != 0x68 &&
                !(e.op >= 0x90 && e.op <= 0x95)) v->unsupported++;
        }
        if (v->nev == evpos_cap) {
            uint32_t nc = evpos_cap ? evpos_cap * 2 : 4096;
            uint32_t *n = (uint32_t *)realloc(evpos, nc * sizeof(uint32_t));
            if (!n) goto oom;
            evpos = n; evpos_cap = nc;
        }
        evpos[v->nev] = pos;
        if (!push(v, &e)) goto oom;
        pos += l;
    }
    if (loop_abs) {
        for (i = 0; i < v->nev; i++) if (evpos[i] == loop_abs) { v->loop_ev = (int32_t)i; break; }
        if (v->loop_ev < 0 && loop_abs == end_pos - 1) v->loop_ev = (int32_t)v->nev;
    }
    /* GD3 and whatever lies between the end command and it */
    if (gd3_abs && gd3_abs + 12 <= len && !memcmp(data + gd3_abs, "Gd3 ", 4)) {
        uint32_t gl = 12 + rd_le32(data + gd3_abs + 8);
        if (gd3_abs + gl <= len) {
            v->gd3 = (uint8_t *)malloc(gl);
            if (!v->gd3) goto oom;
            memcpy(v->gd3, data + gd3_abs, gl);
            v->gd3_len = gl;
            parse_gd3(v);
        }
        if (gd3_abs > end_pos) {
            v->trailer_len = gd3_abs - end_pos;
            v->trailer = (uint8_t *)malloc(v->trailer_len);
            if (!v->trailer) goto oom;
            memcpy(v->trailer, data + end_pos, v->trailer_len);
        }
    } else if (eof_abs > end_pos) {
        v->trailer_len = eof_abs - end_pos;
        v->trailer = (uint8_t *)malloc(v->trailer_len);
        if (!v->trailer) goto oom;
        memcpy(v->trailer, data + end_pos, v->trailer_len);
    }
    if (v->version < 0x110 && v->clock[VC_YM2413]) {     /* the shared clock: the chips that are written to */
        uint32_t i;
        uint8_t used = 0;
        for (i = 0; i < v->nev; i++) {
            const VgmEvent *e = &v->ev[i];
            if (e->kind != VE_WRITE) continue;
            if (e->chip == VC_YM2413) used |= 1;
            else if (e->chip == VC_YM2612) used |= 2;
            else if (e->chip == VC_YM2151) used |= 4;
        }
        if (!(used & 1)) v->clock[VC_YM2413] = 0;
        else {
            if (!(used & 2)) v->clock[VC_YM2612] = 0;
            if (!(used & 4)) v->clock[VC_YM2151] = 0;
        }
    }
    vgm_retime(v);
    err[0] = 0;
    ok = 1;
    goto out;
oom:
    snprintf(err, errlen, "out of memory");
out:
    free(evpos);
    free(unz);
    if (!ok) vgm_free(v);
    return ok;
}

void vgm_free(VgmFile *v)
{
    free(v->sid);
    free(v->header);
    free(v->ev);
    buf_free(&v->blob);
    free(v->trailer);
    free(v->gd3);
    memset(v, 0, sizeof(*v));
    v->loop_ev = -1;
}

/* ------------------------------------------------------------------ */
static void put_wait(IlaBuf *b, const VgmEvent *e)
{
    uint32_t n = e->val;
    if (e->op == 0x62 && n == 735) { buf_u8(b, 0x62); return; }
    if (e->op == 0x63 && n == 882) { buf_u8(b, 0x63); return; }
    if (e->op >= 0x70 && e->op <= 0x7F && n == (uint32_t)(e->op & 15) + 1) { buf_u8(b, e->op); return; }
    while (n) {
        uint32_t k = n > 65535 ? 65535 : n;
        if (k <= 16) buf_u8(b, (uint8_t)(0x70 + k - 1));
        else { buf_u8(b, 0x61); buf_le16(b, (uint16_t)k); }
        n -= k;
    }
}

static int write_any(const VgmFile *v, IlaBuf *b, int sid_file);
int vgm_write(const VgmFile *v, IlaBuf *b) { return write_any(v, b, 1); }
int vgm_write_vgm(const VgmFile *v, IlaBuf *b) { return write_any(v, b, 0); }

static int write_any(const VgmFile *v, IlaBuf *b, int sid_file)
{
    uint32_t i, loop_pos = 0, gd3_pos = 0, total = 0, loop_time = 0;
    uint8_t tmp[8];
    if (sid_file && v->sid && v->sid_sum == ev_sum(v)) {             /* as made from its SID file: the file, its song and length */
        uint8_t h[8] = { 'I', 'L', 'S', 'D', 1, (uint8_t)v->sid_song, (uint8_t)(v->sid_secs >> 8), (uint8_t)v->sid_secs };
        buf_put(b, h, 8);
        buf_put(b, v->sid, v->sid_len);
        return !b->error;
    }
    buf_put(b, v->header, v->header_len);
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        if ((int32_t)i == v->loop_ev) { loop_pos = b->size; loop_time = total; }
        switch (e->kind) {
        case VE_WRITE: buf_put(b, tmp, encode_write(e, tmp)); break;
        case VE_WAIT: put_wait(b, e); break;
        default: buf_put(b, vgm_raw(v, e), vgm_raw_len(v, e)); break;
        }
        total += ev_wait(e);
    }
    if (v->loop_ev == (int32_t)v->nev) { loop_pos = b->size; loop_time = total; }
    buf_u8(b, 0x66);
    if (v->trailer_len) buf_put(b, v->trailer, v->trailer_len);
    if (v->gd3_len) { gd3_pos = b->size; buf_put(b, v->gd3, v->gd3_len); }
    if (b->error) return 0;
    wr_le32(b->data + 0x04, b->size - 4);
    wr_le32(b->data + 0x14, gd3_pos ? gd3_pos - 0x14 : 0);
    wr_le32(b->data + 0x18, total);
    wr_le32(b->data + 0x1C, v->loop_ev >= 0 ? loop_pos - 0x1C : 0);
    wr_le32(b->data + 0x20, v->loop_ev >= 0 ? total - loop_time : 0);
    return 1;
}

/* ------------------------------------------------------------------ */
/* timing + channel assignment                                          */
/* ------------------------------------------------------------------ */
static const int8_t opl_slot_ch[32] = {
    0, 1, 2, 0, 1, 2, -1, -1, 3, 4, 5, 3, 4, 5, -1, -1,
    6, 7, 8, 6, 7, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
};

void vgm_retime(VgmFile *v)
{
    uint32_t i, t = 0;
    int sn_latch[2] = { 0, 0 }, oki_phrase[2] = { 0, 0 }, hu_sel[2] = { 0, 0 };
    for (i = 0; i < v->nev; i++) {
        VgmEvent *e = &v->ev[i];
        e->time = t;
        t += ev_wait(e);
        e->ch = -1;
        if (e->kind != VE_WRITE) {
            if (e->kind == VE_RAW && e->op >= 0x80 && e->op <= 0x8F) e->ch = 5;   /* YM2612 DAC */
            continue;
        }
        switch (e->chip) {
        case VC_SN76489:
            if (e->port) break;
            if (e->val & 0x80) sn_latch[e->inst & 1] = (e->val >> 5) & 3;
            e->ch = (int8_t)sn_latch[e->inst & 1];
            break;
        case VC_YM2612: case VC_YM2203: case VC_YM2608: case VC_YM2610: {
            int r = e->reg;
            if (e->port == 0 && r == 0x28) e->ch = (int8_t)((e->val & 3) + ((e->val & 4) ? 3 : 0));
            else if (e->chip == VC_YM2612 && e->port == 0 && (r == 0x2A || r == 0x2B)) e->ch = 5;
            else if (r >= 0x30 && r < 0xB8 && (r & 3) != 3) e->ch = (int8_t)((r & 3) + e->port * 3);
            else if (r < 0x10 && e->port == 0 && e->chip != VC_YM2612) {   /* SSG part */
                if (r < 6) e->ch = (int8_t)(6 + r / 2);
                else if (r >= 8 && r <= 10) e->ch = (int8_t)(6 + r - 8);
            } else if (e->chip == VC_YM2610 && e->port == 1 && r < 0x30 && r >= 0x08) e->ch = (int8_t)(9 + (r & 7) % 6);
            else if (e->chip == VC_YM2608 && e->port == 1 && r <= 0x10) e->ch = 15;          /* the ADPCM voice */
            if (e->ch >= vgm_chip_channels((VgmChip)e->chip)) e->ch = -1;
            break;
        }
        case VC_YM2151:
            if (e->reg == 0x08) e->ch = (int8_t)(e->val & 7);
            else if (e->reg >= 0x20) e->ch = (int8_t)(e->reg & 7);
            break;
        case VC_YM2413:
            if (e->reg >= 0x10 && e->reg < 0x40 && (e->reg & 15) < 9) e->ch = (int8_t)(e->reg & 15);
            break;
        case VC_YM3812: case VC_YM3526: case VC_Y8950: case VC_YMF262: {
            int r = e->reg, off = e->port ? 9 : 0;
            if (e->chip == VC_Y8950 && r >= 0x07 && r <= 0x19) e->ch = 9;
            else if ((r >= 0xA0 && r <= 0xA8) || (r >= 0xB0 && r <= 0xB8) || (r >= 0xC0 && r <= 0xC8)) e->ch = (int8_t)((r & 15) + off);
            else if ((r >= 0x20 && r < 0xA0) || r >= 0xE0) { int c = opl_slot_ch[r & 0x1f]; if (c >= 0) e->ch = (int8_t)(c + off); }
            break;
        }
        case VC_AY8910:
            if (e->reg < 6) e->ch = (int8_t)(e->reg / 2);
            else if (e->reg >= 8 && e->reg <= 10) e->ch = (int8_t)(e->reg - 8);
            break;
        case VC_OKIM6295:
            if (e->reg == 0) {
                int k = e->inst & 1;
                if (oki_phrase[k]) {
                    int m = (int)(e->val >> 4), c;
                    for (c = 0; c < 4; c++) if (m & (1 << c)) { e->ch = (int8_t)c; break; }
                    oki_phrase[k] = 0;
                } else if (e->val & 0x80) oki_phrase[k] = 1;
                else { int m = (int)(e->val >> 3) & 15, c; for (c = 0; c < 4; c++) if (m & (1 << c)) { e->ch = (int8_t)c; break; } }
            }
            break;
        case VC_SEGAPCM: e->ch = (int8_t)((e->reg >> 3) & 15); break;
        case VC_QSOUND:
            if (e->reg < 0x80) e->ch = (int8_t)(e->reg >> 3);
            else if (e->reg < 0x90) e->ch = (int8_t)(e->reg & 15);
            break;
        case VC_SID: e->ch = (int8_t)(e->reg < 0x15 ? e->reg / 7 : -1); break;
        case VC_HUC6280:                    /* 2-7 act on the channel register 0 selected */
            if ((e->reg & 15) == 0) hu_sel[e->inst & 1] = (int)(e->val & 7);
            if ((e->reg & 15) == 0 || ((e->reg & 15) >= 2 && (e->reg & 15) <= 7)) e->ch = (int8_t)(hu_sel[e->inst & 1] < 6 ? hu_sel[e->inst & 1] : -1);
            break;
        case VC_OKIM6258: if (e->reg < 3) e->ch = 0; break;
        case VC_C140: if (e->reg < 0x180) e->ch = (int8_t)(e->reg >> 4); break;
        case VC_K007232:
            if (ila_k007232_keyon(e->reg, e->val) >= 0) e->ch = (int8_t)ila_k007232_keyon(e->reg, e->val);
            else if (e->reg < 12) e->ch = (int8_t)(e->reg / 6);
            else if (e->reg >= 0x10 && e->reg < 0x14) e->ch = (int8_t)((e->reg - 0x10) / 2);
            else if (e->reg == 0x14 || e->reg == 0x15) e->ch = (int8_t)(e->reg - 0x14);
            break;
        case VC_YMF278B: {
            int r = e->reg;
            if (e->port == 2) {
                if (r >= 0x08 && r < 0xF8) { int c = (r - 0x08) % 24; e->ch = (int8_t)c; }   /* 24 voices per register group */
            }
            break;
        }
        case VC_GAMEBOY:                    /* NR10-14, NR21-24, NR30-34, NR41-44; the wave RAM is the wave voice's */
            if (e->reg < 0x14) e->ch = (int8_t)(e->reg / 5);
            else if (e->reg >= 0x20 && e->reg < 0x30) e->ch = 2;
            break;
        case VC_NES: {
            int r = e->reg;
            if (r < 0x14) e->ch = (int8_t)(r / 4);         /* pulse 1, 2, triangle, noise, DMC */
            else if (r >= 0x20) e->ch = 5;                 /* FDS (and $4023) */
            break;
        }
        case VC_K051649:
            if (e->port == 0 || e->port == 4) e->ch = (int8_t)(e->port == 4 ? 4 : e->reg >> 5);
            else if (e->port == 1) e->ch = (int8_t)(e->reg >> 1);
            else if (e->port == 2) e->ch = (int8_t)e->reg;
            if (e->ch > 4) e->ch = -1;
            break;
        case VC_NAMCOWSG:
            if (e->port == 0 && e->reg < 64) e->ch = (int8_t)(e->reg >> 3);    /* the wave RAM and the enable: global */
            break;
        case VC_NAMCO52XX: if (e->port == 0 && e->reg == 0) e->ch = 0; break;
        case VC_NAMCO54XX: if (e->port == 0 && e->reg < 3) e->ch = (int8_t)e->reg; break;
        default: break;
        }
    }
    v->total_samples = t;
    v->loop_samples = v->loop_ev >= 0 && (uint32_t)v->loop_ev < v->nev ? t - v->ev[v->loop_ev].time : 0;
}


/* ------------------------------------------------------------------ */
/* editing                                                              */
/* ------------------------------------------------------------------ */
int vgm_insert(VgmFile *v, uint32_t at, const VgmEvent *e)
{
    if (at > v->nev) at = v->nev;
    if (!push(v, e)) return 0;
    memmove(&v->ev[at + 1], &v->ev[at], (v->nev - 1 - at) * sizeof(VgmEvent));
    v->ev[at] = *e;
    if (v->loop_ev >= 0 && (int32_t)at <= v->loop_ev) v->loop_ev++;
    vgm_retime(v);
    return 1;
}

void vgm_delete(VgmFile *v, uint32_t at, uint32_t count)
{
    if (at >= v->nev) return;
    if (at + count > v->nev) count = v->nev - at;
    memmove(&v->ev[at], &v->ev[at + count], (v->nev - at - count) * sizeof(VgmEvent));
    v->nev -= count;
    if (v->loop_ev >= (int32_t)(at + count)) v->loop_ev -= (int32_t)count;
    else if (v->loop_ev >= (int32_t)at) v->loop_ev = (int32_t)at;
    vgm_retime(v);
}

void vgm_set_wait(VgmFile *v, uint32_t at, uint32_t samples)
{
    if (at >= v->nev || v->ev[at].kind != VE_WAIT) return;
    v->ev[at].val = samples;
    vgm_retime(v);
}

uint32_t vgm_find_time(const VgmFile *v, uint32_t time)
{
    uint32_t lo = 0, hi = v->nev;
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2;
        if (v->ev[m].time < time) lo = m + 1; else hi = m;
    }
    return lo;
}

/* ------------------------------------------------------------------ */
/* descriptions                                                         */
/* ------------------------------------------------------------------ */
static const char *opn_opreg(int r)
{
    static const char *n[] = { "DT/MUL", "TL", "KS/AR", "AM/DR", "SR", "SL/RR", "SSG-EG" };
    return (r >= 0x30 && r < 0xA0) ? n[(r >> 4) - 3] : "?";
}

void vgm_event_desc(const VgmEvent *e, char *out, int n)
{
    int r = e->reg;
    out[0] = 0;
    if (e->kind == VE_WAIT) { snprintf(out, n, "wait %lu", (unsigned long)e->val); return; }
    if (e->kind == VE_RAW) {
        if (e->op == 0x67) snprintf(out, n, "data block");
        else if (e->op >= 0x80 && e->op <= 0x8F) snprintf(out, n, "DAC sample, wait %d", e->op & 15);
        else if (e->op == 0xE0) snprintf(out, n, "PCM seek");
        else if (e->op >= 0x90 && e->op <= 0x95) {
            static const char *const sn[6] = { "setup", "data bank", "frequency", "START", "STOP", "START block" };
            snprintf(out, n, "DAC stream %s", sn[e->op - 0x90]);
        }
        else snprintf(out, n, "cmd %02X (kept)", e->op);
        return;
    }
    switch (e->chip) {
    case VC_YM2612: case VC_YM2203: case VC_YM2608: case VC_YM2610:
        if (e->port == 0 && r == 0x28) snprintf(out, n, "KEY %s", (e->val & 0xF0) ? "ON" : "OFF");
        else if (e->port == 0 && r == 0x2A) snprintf(out, n, "DAC data");
        else if (e->port == 0 && r == 0x2B) snprintf(out, n, "DAC %s", (e->val & 0x80) ? "enable" : "disable");
        else if (r >= 0x30 && r < 0xA0) snprintf(out, n, "%s op%d", opn_opreg(r), "1324"[(r >> 2) & 3] - '0');
        else if (r >= 0xA0 && r < 0xA4) snprintf(out, n, "FNUM lo");
        else if (r >= 0xA4 && r < 0xA8) snprintf(out, n, "BLOCK/FNUM hi");
        else if (r >= 0xA8 && r < 0xB0) snprintf(out, n, "CH3 special freq");
        else if (r >= 0xB0 && r < 0xB4) snprintf(out, n, "FB/ALG");
        else if (r >= 0xB4 && r < 0xB8) snprintf(out, n, "PAN/AMS/PMS");
        else if (r == 0x22) snprintf(out, n, "LFO");
        else if (r == 0x27) snprintf(out, n, "timer/CH3 mode");
        else if (r < 0x10 && e->port == 0 && e->chip != VC_YM2612) snprintf(out, n, "SSG reg %X", r);
        else if (e->chip == VC_YM2610 && e->port == 1 && r < 0x30) snprintf(out, n, "ADPCM-A reg %02X", r);
        else if (e->chip == VC_YM2610 && e->port == 0 && r >= 0x10 && r < 0x20) snprintf(out, n, "ADPCM-B reg %02X", r);
        else if (e->chip == VC_YM2608 && e->port == 1 && r <= 0x10) snprintf(out, n, "ADPCM reg %02X", r);
        else if (e->chip == VC_YM2608 && e->port == 0 && r >= 0x10 && r < 0x20) snprintf(out, n, "rhythm reg %02X", r);
        break;
    case VC_YM2151:
        if (r == 0x08) snprintf(out, n, "KEY %s", (e->val & 0x78) ? "ON" : "OFF");
        else if (r == 0x0F) snprintf(out, n, "noise");
        else if (r >= 0x18 && r <= 0x1B) snprintf(out, n, "LFO");
        else if (r >= 0x20 && r < 0x28) snprintf(out, n, "RL/FB/CON");
        else if (r >= 0x28 && r < 0x30) snprintf(out, n, "KC (note)");
        else if (r >= 0x30 && r < 0x38) snprintf(out, n, "KF (fine)");
        else if (r >= 0x38 && r < 0x40) snprintf(out, n, "PMS/AMS");
        else if (r >= 0x40) {
            static const char *nm[] = { "DT1/MUL", "TL", "KS/AR", "AM/D1R", "DT2/D2R", "D1L/RR" };
            snprintf(out, n, "%s op%d", nm[(r >> 5) - 2], "1324"[(r >> 3) & 3] - '0');
        }
        break;
    case VC_SN76489:
        if (e->port) snprintf(out, n, "GG stereo");
        else if (e->val & 0x80) snprintf(out, n, (e->val & 0x10) ? "volume %lu" : "tone lo/noise", (unsigned long)(15 - (e->val & 15)));
        else snprintf(out, n, "tone hi");
        break;
    case VC_AY8910:
        if (r < 6) snprintf(out, n, "tone %s", (r & 1) ? "hi" : "lo");
        else if (r == 6) snprintf(out, n, "noise period");
        else if (r == 7) snprintf(out, n, "mixer");
        else if (r <= 10) snprintf(out, n, "volume");
        else if (r <= 12) snprintf(out, n, "env period");
        else if (r == 13) snprintf(out, n, "env shape");
        break;
    case VC_YM3812: case VC_YM3526: case VC_Y8950: case VC_YMF262:
        if (r >= 0xA0 && r <= 0xA8) snprintf(out, n, "FNUM lo");
        else if (r >= 0xB0 && r <= 0xB8) snprintf(out, n, "KEY %s/BLOCK", (e->val & 0x20) ? "ON" : "OFF");
        else if (r >= 0xC0 && r <= 0xC8) snprintf(out, n, "FB/CON");
        else if (r == 0xBD) snprintf(out, n, "rhythm/depth");
        else if (r >= 0x20 && r < 0x40) snprintf(out, n, "AM/VIB/EGT/MUL");
        else if (r >= 0x40 && r < 0x60) snprintf(out, n, "KSL/TL");
        else if (r >= 0x60 && r < 0x80) snprintf(out, n, "AR/DR");
        else if (r >= 0x80 && r < 0xA0) snprintf(out, n, "SL/RR");
        else if (r >= 0xE0) snprintf(out, n, "waveform");
        break;
    case VC_OKIM6295:
        if (r == 0) snprintf(out, n, (e->val & 0x80) ? "phrase %lu" : (e->ch >= 0 ? "play/stop" : "command"), (unsigned long)(e->val & 0x7f));
        else snprintf(out, n, "reg %02X", r);
        break;
    case VC_SEGAPCM: snprintf(out, n, "ch%d reg %02X", (r >> 3) & 15, r & 0x87); break;
    case VC_OKIM6258:
        if (r == 0) snprintf(out, n, (e->val & 1) ? "STOP" : (e->val & 2) ? "PLAY" : "control %02lX", (unsigned long)e->val);
        else if (r == 1) snprintf(out, n, "data");
        else if (r == 2) snprintf(out, n, "pan%s%s", (e->val & 2) ? "" : " L", (e->val & 1) ? "" : " R");
        else if (r >= 8 && r <= 0x0B) snprintf(out, n, "clock byte %d", r - 8);
        else if (r == 0x0C) snprintf(out, n, "divider %d", (int)(e->val & 3));
        break;
    case VC_QSOUND: snprintf(out, n, r < 0x80 ? "voice reg %d" : "pan/misc", r & 7); break;
    case VC_C140: {
        static const char *const cn[12] = { "vol R", "vol L", "freq hi", "freq lo", "bank", "mode", "start hi", "start lo",
                                            "end hi", "end lo", "loop hi", "loop lo" };
        if (r < 0x180 && (r & 15) < 12) {
            if ((r & 15) == 5) snprintf(out, n, "v%d %s%s%s", r >> 4, (e->val & 0x80) ? "KEY ON" : "KEY OFF", (e->val & 0x10) ? " loop" : "", (e->val & 8) ? " mu-law" : "");
            else snprintf(out, n, "v%d %s", r >> 4, cn[r & 15]);
        } else snprintf(out, n, "reg %03X", r);
        break;
    }
    case VC_K007232: {
        static const char *const vn[6] = { "period lo", "period hi", "start lo", "start mid", "start hi", "KEY ON" };
        if (r < 12) snprintf(out, n, "%s %s", r < 6 ? "A" : "B", vn[r % 6]);
        else if (r == 0x0D) snprintf(out, n, "loop A%d B%d", (int)(e->val & 1), (int)((e->val >> 1) & 1));
        else if (r >= 0x10 && r < 0x14) snprintf(out, n, "%s volume %s", r < 0x12 ? "A" : "B", (r & 1) ? "right" : "left");
        else if (r == 0x1F) snprintf(out, n, ila_k007232_keyon(r, e->val) < 0 ? "read %lu" : "KEY ON (read %lu)", (unsigned long)e->val);
        else if (r == 0x14 || r == 0x15) snprintf(out, n, "%s bank %lu", r == 0x14 ? "A" : "B", (unsigned long)e->val);
        break;
    }
    case VC_YMF278B:
        if (e->port < 2) {
            if ((r >= 0xA0 && r <= 0xA8) || (r >= 0xB0 && r <= 0xB8)) snprintf(out, n, "FM %s", r < 0xB0 ? "FNUM lo" : (e->val & 0x20) ? "KEY ON/BLOCK" : "KEY OFF/BLOCK");
            else if (e->port == 1 && r == 0x05) snprintf(out, n, "FM NEW/NEW2");
            else snprintf(out, n, "FM reg %02X", r);
        } else {
            static const char *const gn[] = { "wave lo", "FNUM lo/wave hi", "OCT/FNUM hi", "TL", "KEY/DAMP/PAN", "LFO/VIB",
                                              "AR/D1R", "DL/D2R", "RC/RR", "AM" };
            if (r >= 0x68 && r < 0x80) snprintf(out, n, "%s pan %lu", (e->val & 0x80) ? "KEY ON" : "key off", (unsigned long)(e->val & 15));
            else if (r >= 0x08 && r < 0xF8) snprintf(out, n, "%s", gn[(r - 0x08) / 24]);
            else if (r == 0xF8 || r == 0xF9) snprintf(out, n, "mix %s", r == 0xF8 ? "FM" : "PCM");
            else if (r >= 0x03 && r <= 0x05) snprintf(out, n, "memory address");
            else if (r == 0x06) snprintf(out, n, "memory data");
            else if (r == 0x02) snprintf(out, n, "memory/wave headers");
            else snprintf(out, n, "PCM reg %02X", r);
        }
        break;
    case VC_NAMCOWSG: {
        static const char *const vn[6] = { "waveform", "volume", "freq lo", "freq mid", "freq hi", "phase" };
        if (e->port == 1) snprintf(out, n, "wave RAM %d:%02d", r >> 5, r & 31);
        else if (e->port == 2) snprintf(out, n, "sound %s", e->val & 1 ? "on" : "off");
        else if (r < 64 && (r & 7) < 6) snprintf(out, n, "%s", vn[r & 7]);
        break;
    }
    case VC_NAMCO52XX:
        if (e->port == 0 && e->reg == 0) snprintf(out, n, (e->val & 15) ? "play sample %u" : "command 0", (unsigned)(e->val & 15));
        break;
    case VC_NAMCO54XX:
        if (e->port == 0 && e->reg < 3 && e->val) snprintf(out, n, "type %c: sound %u", 'A' + e->reg, (unsigned)e->val);
        else if (e->port == 0 && e->reg < 3) snprintf(out, n, "type %c: stop", 'A' + e->reg);
        break;
    case VC_GAMEBOY: {
        static const char *const rn[0x17] = { "NR10 sweep", "NR11 duty/length", "NR12 envelope", "NR13 freq lo", "NR14 freq hi",
            "-", "NR21 duty/length", "NR22 envelope", "NR23 freq lo", "NR24 freq hi", "NR30 DAC", "NR31 length", "NR32 level",
            "NR33 freq lo", "NR34 freq hi", "-", "NR41 length", "NR42 envelope", "NR43 noise", "NR44", "NR50 volume", "NR51 pan",
            "NR52 power" };
        if (r < 0x17 && r % 5 == 4 && r < 0x14 && (e->val & 0x80)) snprintf(out, n, "%s TRIGGER", rn[r]);
        else if (r < 0x17) snprintf(out, n, "%s", rn[r]);
        else if (r >= 0x20 && r < 0x30) snprintf(out, n, "wave RAM %d-%d", (r - 0x20) * 2, (r - 0x20) * 2 + 1);
        break;
    }
    case VC_NES: {
        static const char *const rn[0x18] = {
            "pulse 1 duty/volume", "pulse 1 sweep", "pulse 1 period lo", "pulse 1 NOTE (period hi)",
            "pulse 2 duty/volume", "pulse 2 sweep", "pulse 2 period lo", "pulse 2 NOTE (period hi)",
            "triangle linear counter", "-", "triangle period lo", "triangle NOTE (period hi)",
            "noise volume", "-", "noise mode/period", "noise NOTE (length)",
            "DMC rate/loop", "DMC level", "DMC address", "DMC length", "-", "channels on", "-", "frame counter" };
        static const char *const fn[11] = { "FDS volume envelope", "-", "FDS freq lo", "FDS freq hi/halt", "FDS mod envelope",
                                            "FDS mod counter", "FDS mod freq lo", "FDS mod freq hi/halt", "FDS mod table",
                                            "FDS wave write/master volume", "FDS envelope speed" };
        if (r < 0x18) snprintf(out, n, "%s", rn[r]);
        else if (r >= 0x40) snprintf(out, n, "FDS wave %d", r - 0x40);
        else if (r == 0x3F) snprintf(out, n, "FDS sound on ($4023)");
        else if (r >= 0x20 && r < 0x2B) snprintf(out, n, "%s", fn[r - 0x20]);
        else snprintf(out, n, "reg %02X", r);
        break;
    }
    case VC_HUC6280: {
        static const char *const hn[10] = { "select", "main balance", "freq lo", "freq hi", "", "balance", "", "noise", "LFO freq", "LFO ctrl" };
        int k = r & 15;
        if (k == 0) snprintf(out, n, "select ch%lu", (unsigned long)(e->val & 7) + 1);
        else if (k == 4) snprintf(out, n, "%s%s vol %lu", (e->val & 0x80) ? "ON" : "off", (e->val & 0x40) ? " DDA" : "", (unsigned long)(e->val & 31));
        else if (k == 6) snprintf(out, n, "wave/DDA %lu", (unsigned long)(e->val & 31));
        else if (k == 7) snprintf(out, n, "noise %s %lu", (e->val & 0x80) ? "on" : "off", (unsigned long)(e->val & 31));
        else if (k < 10) snprintf(out, n, "%s", hn[k]);
        break;
    }
    case VC_K051649: {
        static const char *pn[] = { "waveform", "frequency", "volume", "key on", "wave ch5" };
        snprintf(out, n, "%s", e->port < 5 ? pn[e->port] : "?");
        break;
    }
    case VC_SID: {
        static const char *vn[7] = { "freq lo", "freq hi", "pulse lo", "pulse hi", "control", "attack/decay", "sustain/release" };
        if (r < 0x15 && r % 7 == 4)
            snprintf(out, n, "%s%s%s%s%s%s", (e->val & 1) ? "GATE" : "gate off", (e->val & 0x10) ? " tri" : "", (e->val & 0x20) ? " saw" : "",
                     (e->val & 0x40) ? " pulse" : "", (e->val & 0x80) ? " noise" : "", (e->val & 8) ? " test" : (e->val & 6) ? " ring/sync" : "");
        else if (r < 0x15) snprintf(out, n, "%s", vn[r % 7]);
        else if (r < 0x17) snprintf(out, n, "filter cutoff");
        else if (r == 0x17) snprintf(out, n, "resonance/route");
        else if (r == 0x18) snprintf(out, n, "mode/volume %lu", (unsigned long)(e->val & 15));
        break;
    }
    default: break;
    }
}
