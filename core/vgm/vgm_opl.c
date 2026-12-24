/*
 * IlaMED - the OPL family seen as OPL2 chips, for the VGM conversions
 * License: GPL-2.0-or-later
 *
 * A conversion knows one OPL, the YM3812. A YM3526 is its subset; so is the FM part of a Y8950 (whose ADPCM
 * voice stays on the Y8950). Each bank of a YMF262 is a YM3812 with eight waveforms and four-operator voices
 * (VgmFile.opl3): its two banks become two chips, their four-operator masks a write to register 0x03 of each.
 * The FM part of a YMF278B (OPL4, ports 0 and 1) is an OPL3 at 49515 Hz: it is seen the same way, its wavetable
 * voices (port 2) left to the YMF278B.
 * A YM2413 (OPLL) is not a YM3812, but it is made of the same operators: each of its writes becomes the OPL2
 * writes that do the same (its built-in instruments loaded into the operators, the release rates it uses at
 * key off written then). Its own DAC and the short damping before a re-struck note are not there.
 *
 * Playing a VGM file does not come through here: the chips play it as they are.
 */
#include "vgm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int writes(const VgmEvent *e, VgmChip c) { return e->kind == VE_WRITE && e->chip == c; }

/* a write to the FM part (ports 0 and 1) of the first YMF278B */
static int opl4_fm(const VgmEvent *e) { return writes(e, VC_YMF278B) && e->port < 2 && !e->inst; }

/* the channel (0-8 in its bank) of an OPL register, -1 for none */
static int opl_ch(int r)
{
    static const int8_t slot_ch[32] = { 0, 1, 2, 0, 1, 2, -1, -1, 3, 4, 5, 3, 4, 5, -1, -1,
                                        6, 7, 8, 6, 7, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    if ((r >= 0xA0 && r <= 0xA8) || (r >= 0xB0 && r <= 0xB8) || (r >= 0xC0 && r <= 0xC8)) return r & 15;
    if ((r >= 0x20 && r < 0xA0) || r >= 0xE0) return slot_ch[r & 0x1f];
    return -1;
}

typedef struct { VgmEvent *ev; uint32_t n, cap; int failed; } Out;

static void put(Out *o, const VgmEvent *e)
{
    if (o->n == o->cap) {
        uint32_t cap = o->cap + o->cap / 2 + 1024;
        VgmEvent *ev = (VgmEvent *)realloc(o->ev, (size_t)cap * sizeof *ev);
        if (!ev) { o->failed = 1; return; }
        o->ev = ev; o->cap = cap;
    }
    o->ev[o->n++] = *e;
}

/* ------------------------------------------------------------------ */
/* YM2413                                                               */
/* ------------------------------------------------------------------ */
typedef struct {
    uint8_t user[8], lo[9], hi[9], iv[9], rhythm;
    const uint8_t *rom;                  /* 15 instruments and the three of the drums, 8 bytes each */
    Out *out;
    VgmEvent at;                         /* the event being translated */
    uint8_t slot;                        /* the YM3812 it becomes */
} Opll;

static const uint8_t mod_slot[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };

static void opl(Opll *q, int ch, int reg, int val)
{
    VgmEvent e = q->at;
    e.chip = VC_YM3812; e.inst = q->slot; e.port = 0; e.ch = (int8_t)ch; e.reg = (uint16_t)reg; e.val = (uint32_t)val;
    put(q->out, &e);
}

static int drum_mode(const Opll *q, int c) { return (q->rhythm & 0x20) && c >= 6; }

static const uint8_t *patch(const Opll *q, int c)
{
    int i = drum_mode(q, c) ? 16 + c - 6 : q->iv[c] >> 4;
    return i ? q->rom + (i - 1) * 8 : q->user;
}

/* the sustain/release register of operator k: the OPLL releases at 5 with the channel's sustain bit, else a
 * percussive sound at 7 */
static void envelope(Opll *q, int c, int k)
{
    static const uint8_t drum[3][2] = { { 0x10, 0x10 }, { 0x01, 0x08 }, { 0x04, 0x02 } };
    const uint8_t *p = patch(q, c);
    int on = (q->hi[c] & 0x10) || (drum_mode(q, c) && (q->rhythm & drum[c - 6][k]));
    int rr = p[6 + k] & 15;
    if (!on && ((q->hi[c] & 0x20) || !(p[k] & 0x20))) {
        /* its fixed rates do not rise with the pitch as the OPL2's do: take off what the OPL2 will add */
        int kc = q->hi[c] & 15;                                  /* block and the F-number's high bit */
        int ks = p[k] & 0x10 ? kc : kc >> 2;
        rr = (q->hi[c] & 0x20 ? 5 : 7) - (ks + 1) / 4;       /* the nearest, the shorter tail at a tie */
        if (rr < 1) rr = 1;
    }
    opl(q, c, 0x80 + mod_slot[c] + 3 * k, (p[6 + k] & 0xF0) | rr);
}

static void load(Opll *q, int c)
{
    const uint8_t *p = patch(q, c);
    int k;
    for (k = 0; k < 2; k++) {
        int s = mod_slot[c] + 3 * k, ksl = p[2 + k] >> 6;
        int tl = k ? (q->iv[c] & 15) * 4 : drum_mode(q, c) && c > 6 ? (q->iv[c] >> 4) * 4 : p[2] & 63;
        opl(q, c, 0x20 + s, p[k]);
        opl(q, c, 0x40 + s, ((((ksl & 1) << 1) | (ksl >> 1)) << 6) | tl);     /* the KSL bits are the other way round */
        opl(q, c, 0x60 + s, p[4 + k]);
        opl(q, c, 0xE0 + s, (p[3] >> (3 + k)) & 1);
        envelope(q, c, k);
    }
    opl(q, c, 0xC0 + c, (p[3] & 7) << 1);
}

static void pitch(Opll *q, int c)
{
    int fnum = (((q->hi[c] & 1) << 8) | q->lo[c]) << 1;
    opl(q, c, 0xA0 + c, fnum & 255);
    opl(q, c, 0xB0 + c, ((q->hi[c] & 0x10) << 1) | (((q->hi[c] >> 1) & 7) << 2) | (fnum >> 8));
}

static void opll_start(Opll *q)
{
    int c;
    opl(q, -1, 0x01, 0x20);              /* waveform select */
    opl(q, -1, 0xBD, 0xC0);              /* the OPLL's vibrato and tremolo are the deep ones */
    for (c = 0; c < 9; c++) load(q, c);
}

static void opll_write(Opll *q, int r, int val)
{
    int c, k;
    if (r < 8) {
        q->user[r] = (uint8_t)val;
        for (c = 0; c < 9; c++) if (!drum_mode(q, c) && !(q->iv[c] >> 4)) load(q, c);
    } else if (r == 0x0E) {
        int old = q->rhythm;
        q->rhythm = (uint8_t)(val & 0x3F);
        if ((old ^ val) & 0x20) for (c = 6; c < 9; c++) load(q, c);
        else for (c = 6; c < 9; c++) for (k = 0; k < 2; k++) envelope(q, c, k);
        opl(q, -1, 0xBD, 0xC0 | (val & 0x3F));
    } else if (r >= 0x10 && r <= 0x38 && (r & 15) < 9) {
        c = r & 15;
        if (r < 0x20) { q->lo[c] = (uint8_t)val; pitch(q, c); }
        else if (r < 0x30) {
            int old = q->hi[c];
            q->hi[c] = (uint8_t)val;
            if ((old ^ val) & 0x30) for (k = 0; k < 2; k++) envelope(q, c, k);
            pitch(q, c);
        } else { q->iv[c] = (uint8_t)val; load(q, c); }
    }
}

const VgmFile *vgm_opl_view(const VgmFile *v, VgmFile *alias)
{
    int slot26 = -1, slot89 = -1, slot13 = -1, opl3, used = 0, newm = 0, adpcm = 0, j, fm4 = 0, fm4b = 0, fm4any;
    uint8_t c0[2][9], b0[2][9], held[2][9];     /* OPL4 FM: each voice's outputs, its last key register, a key-on held back */
    uint32_t i;
    Out out = { NULL, 0, 0, 0 };
    Opll opll[2];
    char left[64] = "";

    alias->ev = NULL;
    if (!v || v->viewed) return v;
    memset(c0, 0, sizeof c0); memset(b0, 0, sizeof b0); memset(held, 0, sizeof held);
    opl3 = v->clock[VC_YMF262] && !v->clock[VC_YM3812] && !v->clock[VC_YM3526] && !v->clock[VC_Y8950];
    if (v->clock[VC_YMF278B])           /* an OPL4 that plays notes on its FM part */
        for (i = 0; i < v->nev; i++)
            if (writes(&v->ev[i], VC_YMF278B) && v->ev[i].port < 2 && (v->ev[i].reg & 255) >= 0xB0 && (v->ev[i].reg & 255) <= 0xB8
                && (v->ev[i].val & 0x20)) { if (v->ev[i].inst) fm4b = 1; else fm4 = 1; }
    /* its FM is the OPL3 of this view when the file has no other OPL */
    fm4any = fm4;
    if (fm4 && (v->clock[VC_YMF262] || v->clock[VC_YM3812] || v->clock[VC_YM3526] || v->clock[VC_Y8950] || v->clock[VC_YM2413])) fm4 = 0;
    if (fm4) opl3 = 1;
    if (opl3) used = 2;                                 /* its two banks are both places */
    else if (v->clock[VC_YM3812]) used = v->dual[VC_YM3812] ? 2 : 1;
    if (v->clock[VC_YM3526] && used < 2 && !(used && v->dual[VC_YM3526])) { slot26 = used; used += v->dual[VC_YM3526] ? 2 : 1; }
    if (v->clock[VC_Y8950] && used < 2 && !(used && v->dual[VC_Y8950])) { slot89 = used; used += v->dual[VC_Y8950] ? 2 : 1; }
    if (v->clock[VC_YM2413] && used < 2 && !(used && v->dual[VC_YM2413])) { slot13 = used; used += v->dual[VC_YM2413] ? 2 : 1; }
    /* a third OPL, an OPL3 beside another OPL: there is no place for it */
#define LEFT(cond, name) do { if (cond) { size_t at = strlen(left); snprintf(left + at, sizeof left - at, "%s%s", at ? ", " : "", name); } } while (0)
    LEFT(v->clock[VC_YMF262] && !opl3, "YMF262");
    LEFT(fm4b || (fm4any && !fm4), "YMF278B FM");     /* a second OPL4's, or one beside another OPL */
    LEFT(v->clock[VC_YM3526] && slot26 < 0, "YM3526");
    LEFT(v->clock[VC_Y8950] && slot89 < 0, "Y8950 FM");
    LEFT(v->clock[VC_YM2413] && slot13 < 0, "YM2413");
#undef LEFT
    if (!opl3 && slot26 < 0 && slot89 < 0 && slot13 < 0 && !left[0]) return v;

    if (slot89 >= 0)
        for (i = 0; i < v->nev; i++)
            if (writes(&v->ev[i], VC_Y8950) && (v->ev[i].reg & 255) == 0x07 && (v->ev[i].val & 0x80)) adpcm = 1;
    out.cap = v->nev + v->nev / 8 + 1024;
    out.ev = (VgmEvent *)malloc((size_t)out.cap * sizeof *out.ev);
    if (!out.ev) return v;
    memset(opll, 0, sizeof opll);
    if (slot13 >= 0)
        for (j = 0; j <= v->dual[VC_YM2413]; j++) {
            opll[j].rom = ila_opll_rom(v->clkflag[VC_YM2413] & 1);
            opll[j].out = &out;
            opll[j].slot = (uint8_t)(slot13 + j);
            opll[j].at.kind = VE_WRITE;
            opll_start(&opll[j]);
        }

    *alias = *v;
    alias->loop_ev = -1;
    alias->viewed = 1;
    alias->orig = v;
#define SRC(pair, at, c, n) (alias->src_chip[pair][at] = (uint8_t)(c), alias->src_inst[pair][at] = (uint8_t)(n))
    for (j = 0; j < 2; j++) {
        SRC(0, j, VC_YM3812, j);
        SRC(1, j, VC_YM3526, j);
        if (opl3 && fm4) SRC(0, j, VC_YMF278B, 0);
        else if (opl3) { SRC(0, j, VC_YMF262, 0); SRC(1, j, VC_YMF262, 1); }
    }
    for (j = 0; j < 2; j++) {           /* j: the chip's first or second in the file */
        if (slot26 >= 0 && slot26 + j < 2) SRC(0, slot26 + j, VC_YM3526, j);
        if (slot89 >= 0 && slot89 + j < 2) SRC(0, slot89 + j, VC_Y8950, j);
        if (slot13 >= 0 && slot13 + j < 2) SRC(0, slot13 + j, VC_YM2413, j);
    }
#undef SRC
    if (left[0]) {
        size_t at = strlen(alias->missing_chips);
        snprintf(alias->missing_chips + at, sizeof alias->missing_chips - at, "%s%s", at ? ", " : "", left);
    }
    for (i = 0; i < v->nev; i++) {
        VgmEvent e = v->ev[i];
        int r = e.reg & 255;
        if ((int32_t)i == v->loop_ev) alias->loop_ev = (int32_t)out.n;
        if ((opl3 && !fm4 && writes(&e, VC_YMF262)) || (fm4 && opl4_fm(&e))) {
            int bank = e.port & 1;
            if (fm4) e.ch = (int8_t)opl_ch(r);
            /* a second YMF262 takes the YM3526's place, which this file does not use */
            e.chip = e.inst ? VC_YM3526 : VC_YM3812; e.inst = (uint8_t)bank; e.port = 0;
            if (e.ch >= 9) e.ch = (int8_t)(e.ch - 9);
            if (r >= 0x02 && r <= 0x04) {                      /* timers; bank 1: 0x04 pairs the channels */
                if (!bank || r != 0x04) continue;
                e.reg = 0x03; e.ch = -1;
                e.val = v->ev[i].val & 7; e.inst = 0; put(&out, &e);
                e.val = (v->ev[i].val >> 3) & 7; e.inst = 1; put(&out, &e);
                continue;
            }
            if (bank && r == 0x05) {
                newm = e.val & 1;
                if (fm4) put(&out, &v->ev[i]);  /* the OPL4 keeps it: NEW2 (bit 1) turns its wavetable on */
                continue;
            }
            if (bank && (r == 0xBD || r == 0x08 || r == 0x01)) continue;      /* one of each for the chip */
            if (r >= 0xC0 && r <= 0xC8 && !newm) e.val |= 0x30;               /* OPL2 mode: both sides */
            if (r >= 0xC0 && r <= 0xC8 && fm4) {
                /* the OPL4 mixes outputs A and B only (DO2); a voice on neither is silent there (Asura Blade keeps bank 1's
                 * first voices so), but the OPL3 bank of the view would play it on both sides: it goes to output C */
                int k = r - 0xC0;
                e.val &= ~0xC0u;
                if (newm && !(e.val & 0x30)) e.val |= 0x40;
                c0[bank][k] = (uint8_t)e.val;
                if (held[bank][k] && (e.val & 0x30)) {          /* an output now, the key still down: the note starts */
                    VgmEvent kon = e;
                    put(&out, &e);
                    kon.reg = (uint16_t)(0xB0 + k); kon.val = b0[bank][k];
                    put(&out, &kon);
                    held[bank][k] = 0;
                    continue;
                }
            }
            if (fm4 && r >= 0xB0 && r <= 0xB8) {
                /* a key-on on a voice with no output (its C0 on neither A nor B, as the chip starts in OPL3 mode): the OPL4
                 * does not sound it, and the conversion must not make a note of it */
                int k = r - 0xB0;
                b0[bank][k] = (uint8_t)e.val;
                held[bank][k] = newm && (e.val & 0x20) && !(c0[bank][k] & 0x30);
                if (held[bank][k]) e.val &= ~0x20u;
            }
            if (r >= 0xE0 && !newm) e.val &= 3;
            if (!bank && (r == 0xBD || r == 0x08)) {           /* vibrato and tremolo depth, note select: both banks */
                put(&out, &e);
                e.inst = 1; e.ch = -1;
                e.val &= r == 0xBD ? 0xC0 : 0x40;
            }
        } else if (slot26 >= 0 && writes(&e, VC_YM3526)) {
            if (r >= 0xE0) continue;                            /* an OPL has no waveforms */
            e.chip = VC_YM3812; e.inst = (uint8_t)(slot26 + e.inst);
        } else if (slot89 >= 0 && writes(&e, VC_Y8950) && (r >= 0x20 || r == 0x01)) {
            if (r >= 0xE0) continue;
            e.chip = VC_YM3812; e.inst = (uint8_t)(slot89 + e.inst);
        } else if (slot13 >= 0 && writes(&e, VC_YM2413)) {
            Opll *q = &opll[e.inst & 1];
            q->at = e;
            opll_write(q, r, (int)e.val);
            continue;
        }
        put(&out, &e);
    }
    if (out.failed) { free(out.ev); alias->ev = NULL; return v; }
    alias->ev = out.ev;
    alias->nev = alias->cap = out.n;

    if (fm4) {                          /* the OPL4's FM: an OPL3 clocked at the chip's clock / 684 (49515 Hz; ymfm), not / 288 */
        /* its level: the chip mixes the FM (its outputs A and B) through register 0xF8 of the wavetable port (FM left,
         * bits 0-2: 3 dB a step, 7 off; ymfm's scale of 2048). Measured on Asura Blade, the wavetable keyed off: the
         * view at the chip's level, correlation 0.9998 one sample later (the OPL4 resamples its FM) */
        static const uint16_t mix[8] = { 0x7fa, 0x5a4, 0x3fd, 0x2d2, 0x1fe, 0x169, 0xff, 0 };
        int m = 0;
        for (i = 0; i < v->nev; i++)
            if (writes(&v->ev[i], VC_YMF278B) && v->ev[i].port == 2 && !v->ev[i].inst && (v->ev[i].reg & 255) == 0xF8) { m = (int)(v->ev[i].val & 7); break; }
        alias->fm4_gain = (uint16_t)((256 * mix[m] + 1024) / 2048);
        alias->opl3 = 1;
        alias->clock[VC_YM3812] = (uint32_t)((uint64_t)v->clock[VC_YMF278B] * 72 / 684);
        alias->dual[VC_YM3812] = 1;
    } else if (opl3) {
        alias->opl3 = 1;
        if (v->dual[VC_YMF262]) {
            alias->opl3 = 3;
            alias->clock[VC_YM3526] = v->clock[VC_YMF262] / 4;
            alias->dual[VC_YM3526] = 1;
        }
        alias->clock[VC_YM3812] = v->clock[VC_YMF262] / 4;     /* the OPL2's rate per sample */
        alias->dual[VC_YM3812] = 1;
        alias->clock[VC_YMF262] = 0;
    } else {
        if (slot26 >= 0) {
            if (!alias->clock[VC_YM3812]) alias->clock[VC_YM3812] = v->clock[VC_YM3526];
            alias->clock[VC_YM3526] = 0;
        }
        if (slot89 >= 0) {
            if (!alias->clock[VC_YM3812]) alias->clock[VC_YM3812] = v->clock[VC_Y8950];
            if (!adpcm) alias->clock[VC_Y8950] = 0;
        }
        if (slot13 >= 0) {
            if (!alias->clock[VC_YM3812]) alias->clock[VC_YM3812] = v->clock[VC_YM2413];
            alias->clock[VC_YM2413] = 0;
            alias->opll |= (uint8_t)((v->dual[VC_YM2413] ? 3 : 1) << slot13);
        }
        alias->dual[VC_YM3812] = used > 1;
    }
    return alias;
}

void vgm_opl_view_free(const VgmFile *used, VgmFile *alias)
{
    if (used == alias) { free(alias->ev); alias->ev = NULL; }
}
