/*
 * IlaMED - the NES APU (Ricoh 2A03 / 2A07) and the Famicom Disk System's wave channel, our own code written from
 * the behaviour the nesdev wiki describes (APU, APU Frame Counter, APU Envelope, APU Sweep, APU Length Counter,
 * APU Triangle, APU Noise, APU DMC, APU Mixer, FDS audio). No code or tables taken from other emulators; the
 * hardware's own constants (length table, noise and DMC periods, duty patterns) are the chip's documented values.
 *
 * VGM addressing (command 0xB4 aa dd, aa without its second-chip bit 7):
 *   0x00-0x1F = $4000-$401F, 0x20-0x3E = FDS $4080-$409E, 0x3F = $4023, 0x40-0x7F = FDS wave RAM $4040-$407F.
 * The DMC's memory is the CPU's $8000-$FFFF: chip_write_rom(CHIPROM_RAM, 0, cpu address, data, len), in the order
 * the VGM gives its RAM blocks (type 0xC2), as drivers switch banks while the music plays.
 * Clock bit 31 = the FDS is there. Voices for chip_set_mute: 0-1 pulses, 2 triangle, 3 noise, 4 DMC, 5 FDS.
 *
 * Every channel's output only changes when its timer runs out, so the render jumps from one such moment to the
 * next and adds up the mixer's output over each stretch of CPU cycles: an exact average over every output sample.
 *
 * License: GPL-2.0-or-later
 */
#include "chip.h"
#include <stdlib.h>
#include <string.h>

static const uint8_t len_table[32] = {
    10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
    12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30
};
static const uint16_t noise_ntsc[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
static const uint16_t noise_pal[16] = { 4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778 };
static const uint16_t dmc_ntsc[16] = { 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 };
static const uint16_t dmc_pal[16] = { 398, 354, 316, 298, 276, 236, 210, 198, 176, 148, 132, 118, 98, 78, 66, 50 };
static const uint8_t duty_bits[4] = { 0x02, 0x06, 0x1E, 0xF9 };      /* bit n = the output at sequencer step n */

#define TND_W(div) ((int32_t)(262144.0 / (div) * 16 + 0.5))     /* the weights of t, n, d, in 1/2^22 */
#define TND_N 2280

typedef struct { uint8_t start, div, decay, vol, cvol, loop; } NesEnv;

typedef struct {
    NesEnv   env;
    uint8_t  duty, seq, len, halt;
    uint8_t  sw_en, sw_per, sw_neg, sw_shift, sw_div, sw_reload;
    uint16_t period;
    int32_t  cnt;                  /* CPU cycles to the next step */
} NesPulse;

typedef struct {
    uint8_t  ctrl, lin_load, lin, reload, len, step;
    uint16_t period;
    int32_t  cnt;
} NesTri;

typedef struct {
    NesEnv   env;
    uint8_t  len, halt, mode, pidx;
    uint16_t lfsr;
    int32_t  cnt;
} NesNoise;

typedef struct {
    uint8_t  irq, loop, ridx, level, addr_reg, len_reg;
    uint8_t  shift, bits, buf, full, silent;
    uint16_t addr;
    uint32_t left;                 /* bytes still to fetch */
    int32_t  cnt;
} NesDmc;

typedef struct {
    uint8_t  wave[64], mod[64];
    uint8_t  vgain, vspeed, vdir, vdis, mgain, mspeed, mdir, mdis;
    uint8_t  wave_halt, env_halt, mod_halt, write, mvol, envmul, modpos, regs4023;
    int8_t   mcount;               /* 7-bit signed */
    uint16_t freq, mfreq;
    uint32_t wacc, macc;           /* 16-bit accumulators (the step is their overflow), 6-bit positions above */
    uint8_t  wpos, out;
    int32_t  vcnt, mcnt;           /* CPU cycles to the next envelope tick */
} NesFds;

typedef struct {
    NesPulse sq[2];
    NesTri   tri;
    NesNoise noi;
    NesDmc   dmc;
    NesFds   fds;
    uint8_t  enable, mode5, has_fds, quiet, pal;
    int32_t  fcnt;                 /* CPU cycles into the frame sequence */
    const uint16_t *noise_per, *dmc_per;
    uint8_t  ram[0x8000];          /* $8000-$FFFF */
    uint32_t clock, rate, step, frac;    /* CPU cycles a sample, 16.16 */
    uint32_t mute;
    int32_t  pulse_tab[31];                /* the mixer, full scale 1 << 20 */
    int32_t  tnd_tab[TND_N];               /* the triangle, noise and DMC share, by t/8227 + n/12241 + d/22638 in 1/2^18 */
    int32_t  fds_scale, w_t, w_n, w_d;
    int32_t  hp1, hp1x, hp2, hp2x, lp, fds_lp;   /* output filters */
    int64_t  fds_sum;                      /* the FDS's output over the cycles run, apart (it has its own low-pass) */
    int32_t  k_hp1, k_hp2, k_lp, k_fds;
    uint8_t  filters, primed;
} NesApu;

/* ---------------- units clocked by the frame sequencer ---------------- */
static void env_clock(NesEnv *e)
{
    if (e->start) { e->start = 0; e->decay = 15; e->div = e->vol; return; }
    if (e->div) { e->div--; return; }
    e->div = e->vol;
    if (e->decay) e->decay--;
    else if (e->loop) e->decay = 15;
}
static int env_out(const NesEnv *e) { return e->cvol ? e->vol : e->decay; }

static uint32_t sweep_target(const NesPulse *p, int n)
{
    uint32_t ch = p->period >> p->sw_shift;
    if (!p->sw_neg) return p->period + ch;
    return ch + (n == 0) > p->period ? 0 : p->period - ch - (n == 0);   /* pulse 1 adds the one's complement */
}
static int pulse_muted(const NesPulse *p, int n) { return p->period < 8 || (!p->sw_neg && sweep_target(p, n) > 0x7FF); }

static void quarter(NesApu *a)
{
    env_clock(&a->sq[0].env); env_clock(&a->sq[1].env); env_clock(&a->noi.env);
    if (a->tri.reload) a->tri.lin = a->tri.lin_load;
    else if (a->tri.lin) a->tri.lin--;
    if (!(a->tri.ctrl & 0x80)) a->tri.reload = 0;
}
static void half(NesApu *a)
{
    int n;
    for (n = 0; n < 2; n++) {
        NesPulse *p = &a->sq[n];
        if (p->len && !p->halt) p->len--;
        if (!p->sw_div && p->sw_en && p->sw_shift && !pulse_muted(p, n)) p->period = (uint16_t)sweep_target(p, n);
        if (!p->sw_div || p->sw_reload) { p->sw_div = p->sw_per; p->sw_reload = 0; }
        else p->sw_div--;
    }
    if (a->tri.len && !(a->tri.ctrl & 0x80)) a->tri.len--;
    if (a->noi.len && !a->noi.halt) a->noi.len--;
}

/* the frame sequencer's steps, in CPU cycles from its start */
static int32_t frame_at(const NesApu *a, int k)
{
    static const int32_t ntsc[5] = { 7457, 14913, 22371, 29829, 37281 }, pal[5] = { 8313, 16627, 24939, 33253, 41565 };
    return a->pal ? pal[k] : ntsc[k];
}
static int32_t frame_len(const NesApu *a) { return frame_at(a, a->mode5 ? 4 : 3) + 1; }
static int32_t frame_next(const NesApu *a)
{
    int k;
    for (k = 0; k < 5; k++) {
        if (k == 3 && a->mode5) continue;
        if (k == 4 && !a->mode5) break;
        if (frame_at(a, k) > a->fcnt) return frame_at(a, k) - a->fcnt;
    }
    return frame_len(a) - a->fcnt;
}
static void frame_step(NesApu *a)
{
    int32_t c = a->fcnt;
    if (c == frame_at(a, 0) || c == frame_at(a, 2)) quarter(a);
    else if (c == frame_at(a, 1) || c == frame_at(a, a->mode5 ? 4 : 3)) { quarter(a); half(a); }
    if (c >= frame_len(a)) a->fcnt = 0;
}

/* ---------------- DMC ---------------- */
static void dmc_restart(NesDmc *d)
{
    d->addr = (uint16_t)(0xC000 + d->addr_reg * 64);
    d->left = (uint32_t)d->len_reg * 16 + 1;
}
static void dmc_fetch(NesApu *a)
{
    NesDmc *d = &a->dmc;
    if (d->full || !d->left) return;
    d->buf = a->ram[d->addr & 0x7FFF];
    d->full = 1;
    d->addr = (uint16_t)(d->addr == 0xFFFF ? 0x8000 : d->addr + 1);
    if (!--d->left && d->loop) dmc_restart(d);
}
static void dmc_step(NesApu *a)
{
    NesDmc *d = &a->dmc;
    if (!d->silent) {
        if (d->shift & 1) { if (d->level <= 125) d->level += 2; }
        else if (d->level >= 2) d->level -= 2;
    }
    d->shift >>= 1;
    if (!--d->bits) {
        d->bits = 8;
        if (d->full) { d->shift = d->buf; d->full = 0; d->silent = 0; dmc_fetch(a); }
        else d->silent = 1;
    }
}

/* ---------------- FDS ---------------- */
static int32_t fds_env_period(const NesFds *f, int speed) { return 8 * (speed + 1) * (f->envmul ? f->envmul : 1); }
static void fds_env(NesFds *f, uint8_t *gain, int dir, int32_t *cnt, int speed, int dis, int32_t d)
{
    if (dis || f->env_halt || !f->envmul || f->wave_halt) return;
    *cnt -= d;
    while (*cnt <= 0) {
        *cnt += fds_env_period(f, speed);
        if (dir) { if (*gain < 32) (*gain)++; }
        else if (*gain) (*gain)--;
    }
}
/* the wave's pitch this moment, the modulation unit's counter and gain applied (nesdev, FDS audio) */
static int32_t fds_pitch(const NesFds *f)
{
    int32_t t = (int32_t)f->mcount * f->mgain, rem = t & 0xF, p;
    if (f->mod_halt) return f->freq;
    t >>= 4;
    if (rem && !(t & 0x80)) t += f->mcount < 0 ? -1 : 2;
    if (t >= 192) t -= 256;
    else if (t < -64) t += 256;
    t *= f->freq;
    rem = t & 0x3F;
    t >>= 6;
    if (rem >= 32) t++;
    p = (int32_t)f->freq + t;
    return p < 0 ? 0 : p;
}
static void fds_mod_step(NesFds *f)
{
    static const int8_t adj[8] = { 0, 1, 2, 4, 0, -4, -2, -1 };
    int v = f->mod[f->modpos & 63] & 7;
    if (v == 4) f->mcount = 0;
    else {
        int c = f->mcount + adj[v];
        c = (c + 64) & 127;
        f->mcount = (int8_t)(c - 64);
    }
    f->modpos = (uint8_t)((f->modpos + 1) & 63);
}
/* d CPU cycles of the FDS; its output (wave x gain) changes at the wave's steps */
static void fds_run(NesApu *a, int32_t d)
{
    NesFds *f = &a->fds;
    int32_t k;
    fds_env(f, &f->vgain, f->vdir, &f->vcnt, f->vspeed, f->vdis, d);
    fds_env(f, &f->mgain, f->mdir, &f->mcnt, f->mspeed, f->mdis, d);
    if (!f->mod_halt && f->mfreq) {
        uint32_t m = f->macc + (uint32_t)f->mfreq * (uint32_t)d;
        for (k = (int32_t)(m >> 16); k > 0; k--) fds_mod_step(f);
        f->macc = m & 0xFFFF;
    }
    if (!f->wave_halt && !f->write) {
        uint32_t w = f->wacc + (uint32_t)fds_pitch(f) * (uint32_t)d;
        f->wpos = (uint8_t)((f->wpos + (w >> 16)) & 63);
        f->wacc = w & 0xFFFF;
        f->out = f->wave[f->wpos];
    }
}
static int32_t fds_level(const NesApu *a)
{
    static const int32_t mv[4] = { 30, 20, 15, 12 };    /* 2/2, 2/3, 2/4, 2/5 of 30 */
    const NesFds *f = &a->fds;
    int g = f->vgain > 32 ? 32 : f->vgain;
    if ((a->mute >> 5) & 1) return 0;
    return (int32_t)f->out * g * mv[f->mvol & 3];        /* full: 63 * 32 * 30 */
}

static void fds_write(NesApu *a, uint32_t r, uint32_t v)
{
    NesFds *f = &a->fds;
    if (r >= 0x40 && r < 0x80) { if (f->write) f->wave[r - 0x40] = (uint8_t)(v & 63); return; }
    if (r == 0x3F) { f->regs4023 = (uint8_t)v; return; }
    switch (r + 0x60) {               /* $4080 + n */
    case 0x80: f->vdis = (uint8_t)(v >> 7); f->vdir = (uint8_t)((v >> 6) & 1); f->vspeed = (uint8_t)(v & 63);
        if (f->vdis) f->vgain = (uint8_t)(v & 63);
        f->vcnt = fds_env_period(f, f->vspeed); break;
    case 0x82: f->freq = (uint16_t)((f->freq & 0xF00) | v); break;
    case 0x83: f->freq = (uint16_t)((f->freq & 0xFF) | ((v & 15) << 8));
        f->wave_halt = (uint8_t)(v >> 7); f->env_halt = (uint8_t)((v >> 6) & 1);
        if (f->wave_halt) { f->wacc = 0; f->wpos = 0; }
        break;
    case 0x84: f->mdis = (uint8_t)(v >> 7); f->mdir = (uint8_t)((v >> 6) & 1); f->mspeed = (uint8_t)(v & 63);
        if (f->mdis) f->mgain = (uint8_t)(v & 63);
        f->mcnt = fds_env_period(f, f->mspeed); break;
    case 0x85: f->mcount = (int8_t)(((v & 127) ^ 64) - 64); break;
    case 0x86: f->mfreq = (uint16_t)((f->mfreq & 0xF00) | v); break;
    case 0x87: f->mfreq = (uint16_t)((f->mfreq & 0xFF) | ((v & 15) << 8)); f->mod_halt = (uint8_t)(v >> 7);
        if (f->mod_halt) f->macc = 0;
        break;
    case 0x88: if (f->mod_halt) {             /* two table entries a write, at the position the unit is at */
            f->mod[f->modpos & 63] = (uint8_t)(v & 7); f->mod[(f->modpos + 1) & 63] = (uint8_t)(v & 7);
            f->modpos = (uint8_t)((f->modpos + 2) & 63);
        } break;
    case 0x89: f->write = (uint8_t)(v >> 7); f->mvol = (uint8_t)(v & 3); break;
    case 0x8A: f->envmul = (uint8_t)v; break;
    default: break;
    }
}

/* ---------------- registers ---------------- */
static void apu_write(NesApu *a, uint32_t r, uint32_t v)
{
    v &= 255;
    if (r >= 0x20) { if (a->has_fds) fds_write(a, r, v); return; }
    if (r < 8) {
        NesPulse *p = &a->sq[r >> 2];
        switch (r & 3) {
        case 0: p->duty = (uint8_t)(v >> 6); p->halt = p->env.loop = (uint8_t)((v >> 5) & 1);
            p->env.cvol = (uint8_t)((v >> 4) & 1); p->env.vol = (uint8_t)(v & 15); break;
        case 1: p->sw_en = (uint8_t)(v >> 7); p->sw_per = (uint8_t)((v >> 4) & 7); p->sw_neg = (uint8_t)((v >> 3) & 1);
            p->sw_shift = (uint8_t)(v & 7); p->sw_reload = 1; break;
        case 2: p->period = (uint16_t)((p->period & 0x700) | v); break;
        case 3: p->period = (uint16_t)((p->period & 0xFF) | ((v & 7) << 8));
            if ((a->enable >> (r >> 2)) & 1) p->len = len_table[v >> 3];
            p->seq = 0; p->env.start = 1; break;
        }
        return;
    }
    switch (r) {
    case 0x08: a->tri.ctrl = (uint8_t)v; a->tri.lin_load = (uint8_t)(v & 127); break;
    case 0x0A: a->tri.period = (uint16_t)((a->tri.period & 0x700) | v); break;
    case 0x0B: a->tri.period = (uint16_t)((a->tri.period & 0xFF) | ((v & 7) << 8));
        if (a->enable & 4) a->tri.len = len_table[v >> 3];
        a->tri.reload = 1; break;
    case 0x0C: a->noi.halt = a->noi.env.loop = (uint8_t)((v >> 5) & 1); a->noi.env.cvol = (uint8_t)((v >> 4) & 1);
        a->noi.env.vol = (uint8_t)(v & 15); break;
    case 0x0E: a->noi.mode = (uint8_t)(v >> 7); a->noi.pidx = (uint8_t)(v & 15); break;
    case 0x0F: if (a->enable & 8) a->noi.len = len_table[v >> 3];
        a->noi.env.start = 1; break;
    case 0x10: a->dmc.irq = (uint8_t)(v >> 7); a->dmc.loop = (uint8_t)((v >> 6) & 1); a->dmc.ridx = (uint8_t)(v & 15); break;
    case 0x11: a->dmc.level = (uint8_t)(v & 127); break;
    case 0x12: a->dmc.addr_reg = (uint8_t)v; break;
    case 0x13: a->dmc.len_reg = (uint8_t)v; break;
    case 0x15:
        a->enable = (uint8_t)(v & 31);
        if (!(v & 1)) a->sq[0].len = 0;
        if (!(v & 2)) a->sq[1].len = 0;
        if (!(v & 4)) a->tri.len = 0;
        if (!(v & 8)) a->noi.len = 0;
        if (!(v & 16)) a->dmc.left = 0;
        else if (!a->dmc.left) { dmc_restart(&a->dmc); dmc_fetch(a); }
        break;
    case 0x17:
        a->mode5 = (uint8_t)(v >> 7);
        a->fcnt = 0;
        if (a->mode5) { quarter(a); half(a); }
        break;
    default: break;
    }
}

/* ---------------- running ---------------- */
static int32_t pulse_cycles(const NesPulse *p) { return ((int32_t)p->period + 1) * 2; }

/* the mixer's output now, without the filters (1 << 20 = full) */
static int32_t mix_now(const NesApu *a)
{
    int s = 0, t = 0, n = 0, d, k;
    for (k = 0; k < 2; k++) {
        const NesPulse *p = &a->sq[k];
        if (p->len && !pulse_muted(p, k) && ((duty_bits[p->duty] >> (p->seq & 7)) & 1) && !((a->mute >> k) & 1)) s += env_out(&p->env);
    }
    if (!((a->mute >> 2) & 1)) t = a->tri.step < 16 ? 15 - a->tri.step : a->tri.step - 16;
    if (a->noi.len && !(a->noi.lfsr & 1) && !((a->mute >> 3) & 1)) n = env_out(&a->noi.env);
    d = (a->mute >> 4) & 1 ? 0 : a->dmc.level;
    return a->pulse_tab[s] + a->tnd_tab[(t * a->w_t + n * a->w_n + d * a->w_d + 8) >> 4];
}

/* d CPU cycles; returns the sum of the mixer's output over them (or 0 when quiet: the state alone) */
static int64_t apu_run(NesApu *a, int32_t d)
{
    int64_t sum = 0;
    while (d > 0) {
        int32_t m = d, f = frame_next(a), k;
        int tri_on = a->tri.len && a->tri.lin && a->tri.period >= 2;
        if (f < m) m = f;
        if (!a->quiet) {
            for (k = 0; k < 2; k++) if (a->sq[k].period >= 8 && a->sq[k].cnt < m) m = a->sq[k].cnt;
            if (tri_on && a->tri.cnt < m) m = a->tri.cnt;
            if (a->noi.cnt < m) m = a->noi.cnt;
            if (a->has_fds && !a->fds.wave_halt && !a->fds.write) {     /* up to its next wave step, or modulation step */
                const NesFds *fd = &a->fds;
                int32_t p = fds_pitch(fd);
                if (p && (int32_t)((0x10000 - fd->wacc + p - 1) / p) < m) m = (int32_t)((0x10000 - fd->wacc + p - 1) / p);
                if (!fd->mod_halt && fd->mfreq && (int32_t)((0x10000 - fd->macc + fd->mfreq - 1) / fd->mfreq) < m)
                    m = (int32_t)((0x10000 - fd->macc + fd->mfreq - 1) / fd->mfreq);
            }
        }
        if (a->dmc.cnt < m) m = a->dmc.cnt;
        if (m < 0) m = 0;
        if (!a->quiet) { sum += (int64_t)mix_now(a) * m; if (a->has_fds) a->fds_sum += (int64_t)fds_level(a) * m; }
        /* time passes */
        if (!a->quiet) {
            for (k = 0; k < 2; k++) {
                NesPulse *p = &a->sq[k];
                if (p->period < 8) continue;
                if ((p->cnt -= m) <= 0) { p->cnt += pulse_cycles(p); p->seq = (uint8_t)((p->seq - 1) & 7); }
            }
            if (tri_on && (a->tri.cnt -= m) <= 0) { a->tri.cnt += a->tri.period + 1; a->tri.step = (uint8_t)((a->tri.step + 1) & 31); }
            if ((a->noi.cnt -= m) <= 0) {
                int fb = (a->noi.lfsr ^ (a->noi.lfsr >> (a->noi.mode ? 6 : 1))) & 1;
                a->noi.cnt += a->noise_per[a->noi.pidx];
                a->noi.lfsr = (uint16_t)((a->noi.lfsr >> 1) | (fb << 14));
            }
        }
        if (a->has_fds) fds_run(a, m);              /* quiet too: its envelopes and modulation are its volume and pitch */
        if ((a->dmc.cnt -= m) <= 0) { a->dmc.cnt += a->dmc_per[a->dmc.ridx]; dmc_step(a); }
        a->fcnt += m;
        if (m == f) frame_step(a);
        d -= m;
        if (!m && f) break;                         /* nothing can move: never loop for ever */
    }
    return sum;
}

static void nes_reset(void *impl)
{
    NesApu *a = (NesApu *)impl;
    int k;
    /* the channels and the sequencer (the memory, the clock and the tables stay) */
    memset(&a->sq, 0, sizeof a->sq); memset(&a->tri, 0, sizeof a->tri); memset(&a->noi, 0, sizeof a->noi);
    memset(&a->dmc, 0, sizeof a->dmc); memset(&a->fds, 0, sizeof a->fds);
    a->mode5 = 0; a->fcnt = 0;
    a->hp1 = a->hp1x = a->hp2 = a->hp2x = a->lp = a->fds_lp = 0;
    a->fds_sum = 0;
    a->primed = 0;
    a->frac = 0;
    a->enable = 0x0F;                   /* as libvgm: the channels answer without a write to $4015 first */
    a->noi.lfsr = 1;
    for (k = 0; k < 2; k++) a->sq[k].cnt = 2;
    a->tri.cnt = 1; a->noi.cnt = a->noise_per[0]; a->dmc.cnt = a->dmc_per[0];
    a->dmc.bits = 8; a->dmc.silent = 1;
    a->fds.envmul = 0xE8; a->fds.wave_halt = 1; a->fds.mod_halt = 1;
}

static void nes_write(void *impl, int port, uint32_t reg, uint32_t val) { (void)port; apu_write((NesApu *)impl, reg & 0x7F, val); }

static void nes_render(void *impl, int16_t *out, uint32_t frames)
{
    NesApu *a = (NesApu *)impl;
    while (frames--) {
        uint32_t c = a->frac + a->step;
        int32_t n = (int32_t)(c >> 16), x, y;
        a->frac = c & 0xFFFF;
        a->fds_sum = 0;
        x = n ? (int32_t)(apu_run(a, n) / n) >> 5 : 0;      /* 1 << 15 = full */
        if (a->has_fds && n) {                              /* the FDS, through its own low-pass */
            int32_t fv = (int32_t)(((a->fds_sum / n) * a->fds_scale) >> 21);
            a->fds_lp += (int32_t)(((int64_t)(fv - a->fds_lp) * a->k_fds) >> 16);
            x += a->fds_lp;
        }
        if (!a->primed) { a->hp1x = x; a->primed = 1; }        /* no thump from the chip's resting level at the start */
        if (a->filters) {
            /* high-pass 90 Hz, high-pass 440 Hz, low-pass 14 kHz, first order (nesdev, APU Mixer) */
            a->hp1 = a->hp1 + ((x - a->hp1x) << 0) - (int32_t)(((int64_t)a->hp1 * a->k_hp1) >> 16); a->hp1x = x;
            y = a->hp1;
            a->hp2 = a->hp2 + (y - a->hp2x) - (int32_t)(((int64_t)a->hp2 * a->k_hp2) >> 16); a->hp2x = y;
            y = a->hp2;
            a->lp += (int32_t)(((int64_t)(y - a->lp) * a->k_lp) >> 16);
            y = a->lp;
        } else {
            /* only the DC taken away (the chip's output is never negative), below anything heard */
            a->hp1 = a->hp1 + (x - a->hp1x) - (a->hp1 >> 9); a->hp1x = x;
            y = a->hp1;
        }
        *out++ = clip16(y); *out++ = clip16(y);
    }
}

static void nes_write_rom(void *impl, ChipRomType rt, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len)
{
    NesApu *a = (NesApu *)impl;
    uint32_t i;
    (void)rom_size; (void)rt;
    for (i = 0; i < len; i++) {
        uint32_t ad = (start + i) & 0xFFFF;
        if (ad >= 0x8000) a->ram[ad - 0x8000] = data[i];
    }
}
static void nes_mute(void *impl, uint32_t m) { ((NesApu *)impl)->mute = m; }
static void nes_destroy(void *impl) { free(impl); }
static const ChipVTable nes_vt = { nes_destroy, nes_reset, nes_write, nes_render, nes_write_rom, nes_mute, NULL };

/* 1 - e^(-2 pi fc / fs), in 16.16, without libm: e^-x by its series (x is small here) */
static int32_t one_pole(double fc, double fs)
{
    double x = 2.0 * 3.14159265358979 * fc / fs, e = 1, t = 1;
    int k;
    for (k = 1; k < 20; k++) { t *= -x / k; e += t; }
    return (int32_t)((1.0 - e) * 65536.0 + 0.5);
}

static int g_filters;
void ila_nes_filters(int on) { g_filters = on; }

static NesApu *nes_new(uint32_t clock, uint32_t rate)
{
    NesApu *a = (NesApu *)calloc(1, sizeof(*a));
    int k;
    if (!a) return NULL;
    a->has_fds = (uint8_t)(clock >> 31);
    clock &= 0x3FFFFFFF;
    if (!clock) clock = 1789773;
    a->clock = clock; a->rate = rate ? rate : 44100;
    a->pal = clock < 1730000;
    a->noise_per = a->pal ? noise_pal : noise_ntsc;
    a->dmc_per = a->pal ? dmc_pal : dmc_ntsc;
    a->step = (uint32_t)(((uint64_t)clock << 16) / a->rate);
    /* the mixer (nesdev, APU Mixer): pulse 95.88 / (8128 / n + 100), the rest 159.79 / (1 / (t/8227 + n/12241 + d/22638) + 100) */
    for (k = 0; k < 31; k++) a->pulse_tab[k] = k ? (int32_t)(95.88 / (8128.0 / k + 100.0) * 1048576.0 + 0.5) : 0;
    a->w_t = TND_W(8227); a->w_n = TND_W(12241); a->w_d = TND_W(22638);
    for (k = 0; k < TND_N; k++) {
        double sum = k / 262144.0;
        a->tnd_tab[k] = k ? (int32_t)(159.79 / (1.0 / sum + 100.0) * 1048576.0 + 0.5) : 0;
    }
    /* the FDS at full volume against a pulse at 15 (tuned against libvgm, docs/CONVERSIONI.md) */
    a->fds_scale = (int32_t)(65536.0 * 2.4 * a->pulse_tab[15] / (63.0 * 32 * 30) + 0.5);
    a->k_fds = one_pole(2000, a->rate);
    a->k_hp1 = one_pole(90, a->rate); a->k_hp2 = one_pole(440, a->rate); a->k_lp = one_pole(14000, a->rate);
    a->filters = (uint8_t)g_filters;
    nes_reset(a);
    return a;
}

void *nes_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    NesApu *a = nes_new(clock, out_rate ? out_rate : 44100);
    if (!a) return NULL;
    *rate = a->rate; *vt = &nes_vt;
    return a;
}

/* ---------------- the state alone, for the converter ---------------- */
void *ila_nes_new(uint32_t clock) { NesApu *a = nes_new(clock, 44100); if (a) a->quiet = 1; return a; }
void  ila_nes_free(void *s) { free(s); }
void  ila_nes_write(void *s, int reg, int val) { apu_write((NesApu *)s, (uint32_t)reg & 0x7F, (uint32_t)val); }
void  ila_nes_ram(void *s, uint32_t start, const uint8_t *data, uint32_t len) { nes_write_rom(s, CHIPROM_RAM, 0, start, data, len); }
void  ila_nes_run(void *s, uint32_t cycles) { NesApu *a = (NesApu *)s; while (cycles) { uint32_t n = cycles > 1u << 20 ? 1u << 20 : cycles; apu_run(a, (int32_t)n); cycles -= n; } }
uint32_t ila_nes_clock(const void *s) { return ((const NesApu *)s)->clock; }
const uint8_t *ila_nes_mem(const void *s) { return ((const NesApu *)s)->ram; }

/* what the converter sees: the level the next quarter frame gives (at most 4 ms on), so that a note starts at its write */
static int env_soon(const NesEnv *e) { return e->start && !e->cvol ? 15 : env_out(e); }

void ila_nes_voice(const void *s, int ch, NesVoice *v)
{
    const NesApu *a = (const NesApu *)s;
    memset(v, 0, sizeof *v);
    switch (ch) {
    case 0: case 1: {
        const NesPulse *p = &a->sq[ch];
        v->on = p->len && !pulse_muted(p, ch) && env_soon(&p->env);
        v->vol = env_soon(&p->env);
        v->period = p->period;
        v->duty = p->duty;
        v->hz = a->clock / (16.0 * (p->period + 1));
        break;
    }
    case 2:
        v->on = a->tri.len && (a->tri.reload ? a->tri.lin_load : a->tri.lin) && a->tri.period >= 2;
        v->vol = 15;
        v->period = a->tri.period;
        v->hz = a->clock / (32.0 * (a->tri.period + 1));
        break;
    case 3:
        v->on = a->noi.len && env_soon(&a->noi.env);
        v->vol = env_soon(&a->noi.env);
        v->period = a->noise_per[a->noi.pidx];
        v->duty = a->noi.pidx;
        v->mode = a->noi.mode;
        break;
    case 4:
        v->on = a->dmc.left > 0 || a->dmc.full;
        v->vol = a->dmc.left > 0;                   /* bytes still to fetch: a $4015 write starts a sample only when none are */
        v->period = a->dmc_per[a->dmc.ridx];
        v->duty = a->dmc.ridx;
        v->mode = a->dmc.loop;
        v->addr = (uint16_t)(0xC000 + a->dmc.addr_reg * 64);
        v->len = (uint32_t)a->dmc.len_reg * 16 + 1;
        v->level = a->dmc.level;
        v->hz = (double)a->clock / a->dmc_per[a->dmc.ridx];
        break;
    case 5: {
        const NesFds *f = &a->fds;
        int k;
        if (!a->has_fds) break;
        v->vol = f->vgain > 32 ? 32 : f->vgain;
        v->on = !f->wave_halt && f->freq && v->vol;
        v->period = f->freq;
        v->duty = f->mvol & 3;
        v->hz = (double)a->clock * fds_pitch(f) / (65536.0 * 64);
        for (k = 0; k < 64; k++) v->wave[k] = f->wave[k];
        break;
    }
    default: break;
    }
}
