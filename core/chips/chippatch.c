/*
 * IlaMED - chip patches: register mapping, live play, offline render
 * License: GPL-2.0-or-later
 */
#include "chippatch.h"
#include <stdlib.h>
#include <string.h>
#include "ila_math.h"

double ila_note_hz(int note) { return 440.0 * ila_exp2((note - 69) / 12.0); }

static double patch_hz(const ChipPatch *p, int note)
{
    return ila_note_hz(note) * ila_exp2(p->detune / 600.0);   /* detune in 2-cent steps */
}

int chippatch_voices(ChipType t)
{
    switch (t) {
    case CHIP_YM2151: return 8;
    case CHIP_YM2612: return 6;
    case CHIP_YM2203: return 3;
    case CHIP_YM2610: return 4;
    case CHIP_YM3812: return 9;
    case CHIP_AY8910: return 3;
    case CHIP_SN76489: return 3;
    case CHIP_NAMCO_WSG: return 8;
    case CHIP_K051649: return 5;
    default: return 0;
    }
}

/* ------------------------------------------------------------------ */
/* Defaults                                                            */
/* ------------------------------------------------------------------ */
void chippatch_default(ChipPatch *p, ChipType chip)
{
    const ChipInfo *ci = chip_info(chip);
    int i;
    memset(p, 0, sizeof(*p));
    p->chip = chip;
    p->clock = ci ? ci->def_clock : 0;
    p->volume = 15;
    p->macro.loop = 0xff;
    strcpy(p->name, "Init");
    switch (ci ? ci->family : CHIPFAM_PCM) {
    case CHIPFAM_FM:
        if (chip == CHIP_YM3812) {
            OplPatch *o = &p->u.opl;
            o->con = 0; o->fb = 5;
            o->op[0].ar = 15; o->op[0].dr = 4; o->op[0].sl = 6; o->op[0].rr = 6; o->op[0].tl = 28; o->op[0].mul = 1; o->op[0].egt = 1;
            o->op[1].ar = 15; o->op[1].dr = 3; o->op[1].sl = 4; o->op[1].rr = 6; o->op[1].tl = 0;  o->op[1].mul = 1; o->op[1].egt = 1;
        } else {
            /* classic "electric piano / bass" style alg 4 patch */
            FmPatch *f = &p->u.fm;
            f->alg = 4; f->fb = 5;
            for (i = 0; i < 4; i++) {
                FmOp *o = &f->op[i];
                o->ar = 31; o->dr = 8; o->sr = 2; o->rr = 6; o->sl = 3; o->mul = 1; o->ks = 1;
                o->tl = (i == 1 || i == 3) ? 0 : 30;
            }
            f->op[2].mul = 2;
        }
        break;
    case CHIPFAM_PSG:
        p->u.psg.tone = 1;
        p->u.psg.noise_period = 8;
        p->u.psg.noise_white = 1;
        p->u.psg.env_shape = 0x0e;
        p->u.psg.env_period = 512;
        break;
    case CHIPFAM_WAVE:
        for (i = 0; i < 32; i++)  /* triangle */
            p->u.wave.wave[i] = (int8_t)(i < 16 ? -128 + i * 16 : 127 - (i - 16) * 16);
        break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* FM helpers                                                          */
/* ------------------------------------------------------------------ */
static const uint8_t opm_off[4] = { 0, 16, 8, 24 };   /* op1..op4 -> M1 C1 M2 C2 slots */
static const uint8_t opn_off[4] = { 0, 8, 4, 12 };
static const uint8_t opl_mod[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
/* carrier mask per algorithm (bit n = op n+1) */
static const uint8_t fm_carriers[8] = { 8, 8, 8, 8, 10, 14, 14, 15 };

static void opn_voice(ChipType t, int voice, int *port, int *chn, int *code)
{
    if (t == CHIP_YM2610) {
        static const int map[4][2] = { {0, 1}, {0, 2}, {1, 1}, {1, 2} };
        *port = map[voice & 3][0]; *chn = map[voice & 3][1];
    } else {
        *port = voice / 3; *chn = voice % 3;
    }
    *code = *chn | (*port << 2);
}

static int fm_tl(const ChipPatch *p, int op, int vol15)
{
    int tl = p->u.fm.op[op].tl;
    if ((fm_carriers[p->u.fm.alg & 7] >> op) & 1) {
        tl += (15 - vol15) * 4;
        if (tl > 127) tl = 127;
    }
    return tl;
}

static void fm_load(ChipLive *l, int voice, int vol15)
{
    ChipCore *c = l->core;
    const ChipPatch *p = l->patch;
    const FmPatch *f = &p->u.fm;
    int i;
    if (p->chip == CHIP_YM2151) {
        int ch = voice & 7;
        chip_write(c, 0, 0x20 + ch, 0xC0 | ((f->fb & 7) << 3) | (f->alg & 7));
        chip_write(c, 0, 0x38 + ch, ((f->pms & 7) << 4) | (f->ams & 3));
        for (i = 0; i < 4; i++) {
            const FmOp *o = &f->op[i];
            int r = opm_off[i] + ch;
            chip_write(c, 0, 0x40 + r, ((o->dt & 7) << 4) | (o->mul & 15));
            chip_write(c, 0, 0x60 + r, fm_tl(p, i, vol15) & 127);
            chip_write(c, 0, 0x80 + r, ((o->ks & 3) << 6) | (o->ar & 31));
            chip_write(c, 0, 0xA0 + r, ((o->am & 1) << 7) | (o->dr & 31));
            chip_write(c, 0, 0xC0 + r, ((o->dt2 & 3) << 6) | (o->sr & 31));
            chip_write(c, 0, 0xE0 + r, ((o->sl & 15) << 4) | (o->rr & 15));
        }
    } else if (p->chip == CHIP_YM3812) {
        const OplPatch *o = &p->u.opl;
        int ch = voice % 9;
        for (i = 0; i < 2; i++) {
            const OplOp *op = &o->op[i];
            int r = opl_mod[ch] + (i ? 3 : 0);
            int tl = op->tl;
            if (i == 1 || o->con) { tl += (15 - vol15) * 2; if (tl > 63) tl = 63; }
            chip_write(c, 0, 0x20 + r, ((op->am & 1) << 7) | ((op->vib & 1) << 6) | ((op->egt & 1) << 5) | ((op->ksr & 1) << 4) | (op->mul & 15));
            chip_write(c, 0, 0x40 + r, ((op->ksl & 3) << 6) | (tl & 63));
            chip_write(c, 0, 0x60 + r, ((op->ar & 15) << 4) | (op->dr & 15));
            chip_write(c, 0, 0x80 + r, ((op->sl & 15) << 4) | (op->rr & 15));
            chip_write(c, 0, 0xE0 + r, op->ws & 3);
        }
        chip_write(c, 0, 0xC0 + ch, ((o->fb & 7) << 1) | (o->con & 1));
    } else {
        int port, chn, code;
        opn_voice(p->chip, voice, &port, &chn, &code);
        (void)code;
        for (i = 0; i < 4; i++) {
            const FmOp *o = &f->op[i];
            int r = opn_off[i] + chn;
            chip_write(c, port, 0x30 + r, ((o->dt & 7) << 4) | (o->mul & 15));
            chip_write(c, port, 0x40 + r, fm_tl(p, i, vol15) & 127);
            chip_write(c, port, 0x50 + r, ((o->ks & 3) << 6) | (o->ar & 31));
            chip_write(c, port, 0x60 + r, ((o->am & 1) << 7) | (o->dr & 31));
            chip_write(c, port, 0x70 + r, o->sr & 31);
            chip_write(c, port, 0x80 + r, ((o->sl & 15) << 4) | (o->rr & 15));
            chip_write(c, port, 0x90 + r, o->ssg & 15);
        }
        chip_write(c, port, 0xB0 + chn, ((f->fb & 7) << 3) | (f->alg & 7));
        if (p->chip != CHIP_YM2203)
            chip_write(c, port, 0xB4 + chn, 0xC0 | ((f->ams & 3) << 4) | (f->pms & 7));
    }
}

static void fm_freq(ChipLive *l, int voice, double hz, int keyon)
{
    ChipCore *c = l->core;
    ChipType t = l->patch->chip;
    uint32_t clock = c->clock;
    if (t == CHIP_YM2151) {
        int ch = voice & 7;
        double semis = 12.0 * ila_log2(hz / 440.0) + 12.0 * ila_log2(3579545.0 / clock);
        double n = semis + 4 * 12 + 8;       /* KC octave 4, index 8 = A */
        int ni, oct, idx, kf;
        if (n < 0) n = 0;
        if (n > 8 * 12 - 1) n = 8 * 12 - 1;
        ni = (int)n;
        kf = (int)((n - ni) * 64.0);
        oct = ni / 12; idx = ni % 12;
        chip_write(c, 0, 0x28 + ch, (oct << 4) | (idx + idx / 3));
        chip_write(c, 0, 0x30 + ch, kf << 2);
        if (keyon) chip_write(c, 0, 0x08, 0x78 | ch);
    } else if (t == CHIP_YM3812) {
        int ch = voice % 9;
        double rate = clock / 72.0;
        int block, fnum = 0;
        for (block = 0; block < 8; block++) {
            fnum = (int)(hz * (double)(1 << (20 - block)) / rate + 0.5);
            if (fnum < 1024) break;
        }
        if (block > 7) { block = 7; fnum = 1023; }
        if (l->patch->fblock && l->patch->fblock <= 8) {     /* the original's block, if the note fits it */
            int b = l->patch->fblock - 1, f = (int)(hz * (double)(1 << (20 - b)) / rate + 0.5);
            if (f >= 128 && f < 1024) { block = b; fnum = f; }
        }
        l->b0[voice] = (uint8_t)((block << 2) | ((fnum >> 8) & 3));
        chip_write(c, 0, 0xA0 + ch, fnum & 255);
        chip_write(c, 0, 0xB0 + ch, l->b0[voice] | (keyon || l->on[voice] == 1 ? 0x20 : 0));
    } else {
        int port, chn, code, block, fnum = 0;
        double rate = clock / (t == CHIP_YM2203 ? 72.0 : 144.0);
        opn_voice(t, voice, &port, &chn, &code);
        for (block = 0; block < 8; block++) {
            fnum = (int)(hz * 2097152.0 / rate / (double)(1 << block) + 0.5);   /* 2^21 / 2^B */
            if (fnum < 2048) break;
        }
        if (block > 7) { block = 7; fnum = 2047; }
        if (l->patch->fblock && l->patch->fblock <= 8) {     /* the original's block, if the note fits it */
            int b = l->patch->fblock - 1, f = (int)(hz * 2097152.0 / rate / (double)(1 << b) + 0.5);
            if (f >= 256 && f < 2048) { block = b; fnum = f; }
        }
        chip_write(c, port, 0xA4 + chn, (block << 3) | ((fnum >> 8) & 7));
        chip_write(c, port, 0xA0 + chn, fnum & 255);
        if (keyon) chip_write(c, 0, 0x28, 0xF0 | code);
    }
}

static void fm_off(ChipLive *l, int voice)
{
    ChipCore *c = l->core;
    ChipType t = l->patch->chip;
    if (t == CHIP_YM2151) chip_write(c, 0, 0x08, voice & 7);
    else if (t == CHIP_YM3812) chip_write(c, 0, 0xB0 + voice % 9, l->b0[voice]);
    else {
        int port, chn, code;
        opn_voice(t, voice, &port, &chn, &code);
        chip_write(c, 0, 0x28, code);
    }
}

/* ------------------------------------------------------------------ */
/* PSG / wave helpers                                                  */
/* ------------------------------------------------------------------ */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void ay_mixer(ChipLive *l)
{
    /* rebuild mixer from voice states */
    const PsgPatch *ps = &l->patch->u.psg;
    int v, mix = 0x3f;
    for (v = 0; v < 3; v++) {
        if (l->on[v] == 1 || (l->on[v] == 2 && ps->env_on)) {
            if (ps->tone) mix &= ~(1 << v);
            if (ps->noise) mix &= ~(8 << v);
        }
    }
    chip_write(l->core, 0, 7, (uint32_t)mix);
}

static void psgwave_freq(ChipLive *l, int voice, double hz)
{
    ChipCore *c = l->core;
    uint32_t clock = c->clock;
    switch (l->patch->chip) {
    case CHIP_AY8910: {
        int per = clampi((int)(clock / (16.0 * hz) + 0.5), 1, 4095);
        chip_write(c, 0, voice * 2, per & 255);
        chip_write(c, 0, voice * 2 + 1, per >> 8);
        break;
    }
    case CHIP_SN76489: {
        int per = clampi((int)(clock / (32.0 * hz) + 0.5), 1, 1023);
        chip_write(c, 0, 0, 0x80 | (voice << 5) | (per & 15));
        chip_write(c, 0, 0, (per >> 4) & 63);
        break;
    }
    case CHIP_K051649: {
        int per = clampi((int)(clock / (16.0 * hz) - 0.5), 9, 4095);
        chip_write(c, 1, voice * 2, per & 255);
        chip_write(c, 1, voice * 2 + 1, per >> 8);
        break;
    }
    case CHIP_NAMCO_WSG: {
        int f = clampi((int)(hz * 1048576.0 / clock + 0.5), 0, 0xfffff);
        chip_write(c, 0, voice * 8 + 2, f & 255);
        chip_write(c, 0, voice * 8 + 3, (f >> 8) & 255);
        chip_write(c, 0, voice * 8 + 4, (f >> 16) & 15);
        break;
    }
    default: break;
    }
}

static void psgwave_vol(ChipLive *l, int voice, int vol15)
{
    ChipCore *c = l->core;
    const ChipPatch *p = l->patch;
    switch (p->chip) {
    case CHIP_AY8910:
        chip_write(c, 0, 8 + voice, p->u.psg.env_on && vol15 ? 0x10 : (uint32_t)vol15);
        break;
    case CHIP_SN76489:
        chip_write(c, 0, 0, 0x90 | (voice << 5) | (p->u.psg.tone ? 15 - vol15 : 15));
        if (p->u.psg.noise) chip_write(c, 0, 0, 0xF0 | (15 - vol15));
        break;
    case CHIP_K051649:
        chip_write(c, 2, voice, (uint32_t)vol15);
        break;
    case CHIP_NAMCO_WSG:
        chip_write(c, 0, voice * 8 + 1, (uint32_t)vol15);
        break;
    default: break;
    }
}

static void wave_load(ChipLive *l, int voice)
{
    ChipCore *c = l->core;
    const ChipPatch *p = l->patch;
    int i;
    if (p->chip == CHIP_K051649) {
        for (i = 0; i < 32; i++) {
            if (voice < 4) chip_write(c, 0, voice * 32 + i, (uint8_t)p->u.wave.wave[i]);
            else chip_write(c, 4, i, (uint8_t)p->u.wave.wave[i]);
        }
    } else if (p->chip == CHIP_NAMCO_WSG) {
        int slot = voice & 7;
        for (i = 0; i < 32; i++)
            chip_write(c, 0, 0x100 + slot * 32 + i, (uint32_t)((p->u.wave.wave[i] + 128) >> 4));
        chip_write(c, 0, voice * 8 + 0, (uint32_t)slot);
    }
}

/* ------------------------------------------------------------------ */
/* Live API                                                            */
/* ------------------------------------------------------------------ */
static int macro_vol(const ChipPatch *p, int tick, int released)
{
    const ChipMacro *m = &p->macro;
    int v = p->volume;
    (void)released;
    if (m->len) {
        int i = tick;
        if (i >= m->len) i = m->loop != 0xff && m->loop < m->len ? m->loop + (tick - m->len) % (m->len - m->loop) : m->len - 1;
        v = v * m->vol[i] / 15;
    }
    return v;
}
static int macro_arp(const ChipPatch *p, int tick)
{
    const ChipMacro *m = &p->macro;
    int i = tick;
    if (!m->len) return 0;
    if (i >= m->len) i = m->loop != 0xff && m->loop < m->len ? m->loop + (tick - m->len) % (m->len - m->loop) : m->len - 1;
    return m->arp[i];
}

void chiplive_init(ChipLive *l, ChipCore *c, const ChipPatch *p)
{
    memset(l, 0, sizeof(*l));
    l->core = c;
    l->patch = p;
    switch (p->chip) {
    case CHIP_YM2151:
        chip_write(c, 0, 0x01, 0x00);
        chip_write(c, 0, 0x18, p->u.fm.lfo);
        chip_write(c, 0, 0x19, 0x00);
        chip_write(c, 0, 0x19, 0x80);
        chip_write(c, 0, 0x1B, 0x02);
        break;
    case CHIP_YM2612:
        chip_write(c, 0, 0x22, p->u.fm.lfo ? (0x08 | ((p->u.fm.lfo - 1) & 7)) : 0);
        chip_write(c, 0, 0x27, 0x00);
        chip_write(c, 0, 0x2B, 0x00);
        break;
    case CHIP_YM2203:
    case CHIP_YM2610:
        chip_write(c, 0, 0x27, 0x00);
        chip_write(c, 0, 0x07, 0x3f);  /* SSG silent */
        if (p->chip == CHIP_YM2610) chip_write(c, 0, 0x22, p->u.fm.lfo ? (0x08 | ((p->u.fm.lfo - 1) & 7)) : 0);
        break;
    case CHIP_YM3812:
        chip_write(c, 0, 0x01, 0x20);
        chip_write(c, 0, 0x08, 0x00);
        chip_write(c, 0, 0xBD, 0x00);
        break;
    case CHIP_AY8910:
        chip_write(c, 0, 7, 0x3f);
        break;
    case CHIP_SN76489: {
        int v;
        for (v = 0; v < 4; v++) chip_write(c, 0, 0, 0x9F | (v << 5));
        break;
    }
    case CHIP_K051649:
        chip_write(c, 3, 0, 0);
        break;
    default: break;
    }
    chiplive_set_patch(l, p);
}

void chiplive_set_patch(ChipLive *l, const ChipPatch *p)
{
    int v, n = chippatch_voices(p->chip);
    l->patch = p;
    for (v = 0; v < n; v++) {
        const ChipInfo *ci = chip_info(p->chip);
        if (ci->family == CHIPFAM_FM) fm_load(l, v, 15);
        else if (ci->family == CHIPFAM_WAVE) wave_load(l, v);
    }
}

void chiplive_note_on(ChipLive *l, int voice, int note)
{
    const ChipPatch *p = l->patch;
    const ChipInfo *ci = chip_info(p->chip);
    int arp;
    if (voice < 0 || voice >= chippatch_voices(p->chip)) return;
    l->note[voice] = note;
    l->tick[voice] = 0;
    arp = macro_arp(p, 0);
    if (ci->family == CHIPFAM_FM) {
        if (l->on[voice]) fm_off(l, voice);
        fm_load(l, voice, macro_vol(p, 0, 0));
        l->on[voice] = 1;
        fm_freq(l, voice, patch_hz(p, note + arp), 1);
        return;
    }
    l->on[voice] = 1;
    psgwave_freq(l, voice, patch_hz(p, note + arp));
    if (p->chip == CHIP_AY8910) {
        const PsgPatch *ps = &p->u.psg;
        if (ps->noise) chip_write(l->core, 0, 6, ps->noise_period & 31);
        if (ps->env_on) {
            chip_write(l->core, 0, 11, ps->env_period & 255);
            chip_write(l->core, 0, 12, ps->env_period >> 8);
            chip_write(l->core, 0, 13, ps->env_shape & 15);
        }
        ay_mixer(l);
    } else if (p->chip == CHIP_SN76489 && p->u.psg.noise) {
        chip_write(l->core, 0, 0, 0xE0 | ((p->u.psg.noise_white & 1) << 2) | (p->u.psg.noise_period & 3));
        if ((p->u.psg.noise_period & 3) == 3 && voice != 2) psgwave_freq(l, 2, patch_hz(p, note + arp));
    } else if (p->chip == CHIP_K051649) {
        l->keymask |= (uint8_t)(1 << voice);
        chip_write(l->core, 3, 0, l->keymask);
    }
    psgwave_vol(l, voice, macro_vol(p, 0, 0));
}

void chiplive_note_off(ChipLive *l, int voice)
{
    const ChipPatch *p = l->patch;
    const ChipInfo *ci = chip_info(p->chip);
    if (voice < 0 || voice >= chippatch_voices(p->chip) || !l->on[voice]) return;
    l->on[voice] = 2;
    if (ci->family == CHIPFAM_FM) { fm_off(l, voice); return; }
    /* PSG/wave chips have no release: cut (macro release could be added) */
    psgwave_vol(l, voice, 0);
    if (p->chip == CHIP_AY8910) ay_mixer(l);
    if (p->chip == CHIP_K051649) {
        l->keymask &= (uint8_t)~(1 << voice);
        chip_write(l->core, 3, 0, l->keymask);
    }
    l->on[voice] = 0;
}

void chiplive_tick(ChipLive *l)
{
    const ChipPatch *p = l->patch;
    const ChipInfo *ci = chip_info(p->chip);
    int v, n = chippatch_voices(p->chip);
    if (!p->macro.len) return;
    for (v = 0; v < n; v++) {
        int t, arp;
        if (l->on[v] != 1) continue;
        t = ++l->tick[v];
        arp = macro_arp(p, t);
        if (ci->family == CHIPFAM_FM) {
            int i;
            for (i = 0; i < 4; i++) {
                if (p->chip == CHIP_YM3812) break;
                if ((fm_carriers[p->u.fm.alg & 7] >> i) & 1) {
                    int vol = macro_vol(p, t, 0);
                    if (p->chip == CHIP_YM2151) chip_write(l->core, 0, 0x60 + opm_off[i] + (v & 7), fm_tl(p, i, vol));
                    else {
                        int port, chn, code;
                        opn_voice(p->chip, v, &port, &chn, &code);
                        chip_write(l->core, port, 0x40 + opn_off[i] + chn, fm_tl(p, i, vol));
                    }
                }
            }
            if (arp != macro_arp(p, t - 1)) fm_freq(l, v, patch_hz(p, l->note[v] + arp), 0);
        } else {
            psgwave_vol(l, v, macro_vol(p, t, 0));
            if (arp != macro_arp(p, t - 1)) psgwave_freq(l, v, patch_hz(p, l->note[v] + arp));
        }
    }
}

/* ------------------------------------------------------------------ */
/* Offline render                                                      */
/* ------------------------------------------------------------------ */
int16_t *chippatch_render(const ChipPatch *p, int note, uint32_t rate,
                          uint32_t hold_ms, uint32_t release_ms, uint32_t *len)
{
    ChipCore *core;
    ChipStream *stp;
    ChipLive live;
    uint32_t total, on_frames, pos = 0, tick_frames, next_tick, i;
    int32_t *acc;
    int16_t *out;
    int released = 0;

    *len = 0;
    if (hold_ms + release_ms > 20000) release_ms = hold_ms < 20000 ? 20000 - hold_ms : 0;
    on_frames = (uint32_t)((uint64_t)hold_ms * rate / 1000);
    total = on_frames + (uint32_t)((uint64_t)release_ms * rate / 1000);
    if (!total) return NULL;
    core = chip_create(p->chip, p->clock, rate);
    if (!core) return NULL;
    out = (int16_t *)malloc(total * sizeof(int16_t));
    stp = (ChipStream *)malloc(sizeof(ChipStream));
    acc = (int32_t *)malloc(512 * 2 * sizeof(int32_t));
    if (!out || !stp || !acc) { free(out); free(stp); free(acc); chip_destroy(core); return NULL; }
    chip_stream_init(stp, core, rate);
    chiplive_init(&live, core, p);
    chiplive_note_on(&live, 0, note);
    tick_frames = rate / 60;
    next_tick = tick_frames;

    while (pos < total) {
        uint32_t n = total - pos;
        if (n > 512) n = 512;
        if (!released && pos + n > on_frames) n = on_frames - pos;
        if (pos + n > next_tick) n = next_tick - pos;
        if (n) {
            memset(acc, 0, n * 2 * sizeof(int32_t));
            chip_stream_mix(stp, acc, n);
            for (i = 0; i < n; i++) out[pos + i] = clip16((acc[i * 2] + acc[i * 2 + 1]) >> 1);
            pos += n;
        }
        if (pos == next_tick) { chiplive_tick(&live); next_tick += tick_frames; }
        if (!released && pos >= on_frames) { chiplive_note_off(&live, 0); released = 1; }
    }
    chip_destroy(core);
    free(stp);
    free(acc);

    /* trim trailing silence after key off */
    {
        uint32_t end = total;
        while (end > on_frames && end > 1 && out[end - 1] > -48 && out[end - 1] < 48) end--;
        if (end < total) {
            int16_t *n2 = (int16_t *)realloc(out, (end ? end : 1) * sizeof(int16_t));
            if (n2) out = n2;
        }
        *len = end;
    }
    return out;
}

int ila_find_loop(const int16_t *s, uint32_t from, uint32_t to, uint32_t rate,
                  double freq_hz, uint32_t *loop_start, uint32_t *loop_len)
{
    double per;
    uint32_t start, k, best_k = 0, len;
    double best_err = 1e9;
    if (freq_hz <= 0 || to <= from + 4) return 0;
    per = rate / freq_hz;
    /* rising zero crossing near from */
    for (start = from; start + 1 < to; start++)
        if (s[start] <= 0 && s[start + 1] > 0) break;
    if (start + 1 >= to) return 0;
    start++;
    for (k = 1; k <= 64; k++) {
        double l = k * per, err;
        if (l < 64) continue;
        if (start + l >= to) break;
        err = ila_fabs(l - ila_floor(l + 0.5));
        if (err < best_err - 1e-6) { best_err = err; best_k = k; }
        if (err < 0.02) break;
    }
    if (!best_k) return 0;
    len = (uint32_t)(best_k * per + 0.5);
    *loop_start = start;
    *loop_len = len;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Serialisation                                                       */
/* ------------------------------------------------------------------ */
static void put_fmop(uint8_t *d, const FmOp *o)
{
    d[0] = o->ar; d[1] = o->dr; d[2] = o->sr; d[3] = o->rr; d[4] = o->sl; d[5] = o->tl;
    d[6] = o->ks; d[7] = o->mul; d[8] = o->dt; d[9] = o->dt2; d[10] = o->am; d[11] = o->ssg;
}
static void get_fmop(const uint8_t *d, FmOp *o)
{
    o->ar = d[0]; o->dr = d[1]; o->sr = d[2]; o->rr = d[3]; o->sl = d[4]; o->tl = d[5];
    o->ks = d[6]; o->mul = d[7]; o->dt = d[8]; o->dt2 = d[9]; o->am = d[10]; o->ssg = d[11];
}
static void put_oplop(uint8_t *d, const OplOp *o)
{
    d[0] = o->ar; d[1] = o->dr; d[2] = o->sl; d[3] = o->rr; d[4] = o->tl; d[5] = o->ksl;
    d[6] = o->mul; d[7] = o->ksr; d[8] = o->egt; d[9] = o->vib; d[10] = o->am; d[11] = o->ws;
}
static void get_oplop(const uint8_t *d, OplOp *o)
{
    o->ar = d[0]; o->dr = d[1]; o->sl = d[2]; o->rr = d[3]; o->tl = d[4]; o->ksl = d[5];
    o->mul = d[6]; o->ksr = d[7]; o->egt = d[8]; o->vib = d[9]; o->am = d[10]; o->ws = d[11];
}

/* Layout: 0 version, 1 chip, 2-5 clock, 6-29 name, 30 volume, 31 detune,
 * 32-111 union (80 bytes), 112 macro len, 113 loop, 114-177 vol, 178-241 arp */
void chippatch_serialize(const ChipPatch *p, uint8_t out[CHIPPATCH_SER_SIZE])
{
    uint8_t *u = out + 32;
    int i;
    memset(out, 0, CHIPPATCH_SER_SIZE);
    out[0] = 1;
    out[1] = (uint8_t)p->chip;
    wr_be32(out + 2, p->clock);
    memcpy(out + 6, p->name, 24);
    out[29] = p->fblock;      /* the name's last byte, always 0 */
    out[30] = p->volume;
    out[31] = (uint8_t)p->detune;
    switch (chip_info(p->chip)->family) {
    case CHIPFAM_FM:
        if (p->chip == CHIP_YM3812) {
            u[0] = p->u.opl.con; u[1] = p->u.opl.fb;
            put_oplop(u + 2, &p->u.opl.op[0]); put_oplop(u + 14, &p->u.opl.op[1]);
        } else {
            u[0] = p->u.fm.alg; u[1] = p->u.fm.fb; u[2] = p->u.fm.ams; u[3] = p->u.fm.pms; u[4] = p->u.fm.lfo;
            for (i = 0; i < 4; i++) put_fmop(u + 8 + i * 12, &p->u.fm.op[i]);
        }
        break;
    case CHIPFAM_PSG:
        u[0] = p->u.psg.tone; u[1] = p->u.psg.noise; u[2] = p->u.psg.noise_period; u[3] = p->u.psg.noise_white;
        u[4] = p->u.psg.env_on; u[5] = p->u.psg.env_shape; wr_be16(u + 6, p->u.psg.env_period);
        break;
    case CHIPFAM_WAVE:
        memcpy(u, p->u.wave.wave, 32);
        break;
    default: break;
    }
    out[112] = p->macro.len; out[113] = p->macro.loop;
    memcpy(out + 114, p->macro.vol, MACRO_LEN);
    memcpy(out + 178, p->macro.arp, MACRO_LEN);
}

int chippatch_deserialize(ChipPatch *p, const uint8_t *in, uint32_t len)
{
    const uint8_t *u = in + 32;
    int i;
    if (len < 242 || in[0] != 1 || in[1] >= CHIP_COUNT) return 0;
    chippatch_default(p, (ChipType)in[1]);
    p->clock = rd_be32(in + 2);
    memcpy(p->name, in + 6, 24); p->name[23] = 0;
    p->volume = in[30]; p->detune = (int8_t)in[31];
    p->fblock = in[29] <= 8 ? in[29] : 0;
    switch (chip_info(p->chip)->family) {
    case CHIPFAM_FM:
        if (p->chip == CHIP_YM3812) {
            p->u.opl.con = u[0]; p->u.opl.fb = u[1];
            get_oplop(u + 2, &p->u.opl.op[0]); get_oplop(u + 14, &p->u.opl.op[1]);
        } else {
            p->u.fm.alg = u[0]; p->u.fm.fb = u[1]; p->u.fm.ams = u[2]; p->u.fm.pms = u[3]; p->u.fm.lfo = u[4];
            for (i = 0; i < 4; i++) get_fmop(u + 8 + i * 12, &p->u.fm.op[i]);
        }
        break;
    case CHIPFAM_PSG:
        p->u.psg.tone = u[0]; p->u.psg.noise = u[1]; p->u.psg.noise_period = u[2]; p->u.psg.noise_white = u[3];
        p->u.psg.env_on = u[4]; p->u.psg.env_shape = u[5]; p->u.psg.env_period = rd_be16(u + 6);
        break;
    case CHIPFAM_WAVE:
        memcpy(p->u.wave.wave, u, 32);
        break;
    default: break;
    }
    p->macro.len = in[112] > MACRO_LEN ? MACRO_LEN : in[112];
    p->macro.loop = in[113];
    memcpy(p->macro.vol, in + 114, MACRO_LEN);
    memcpy(p->macro.arp, in + 178, MACRO_LEN);
    return 1;
}
