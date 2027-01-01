/*
 * IlaMED - the Game Boy's sound (DMG APU; and the Game Boy Color's, clock bit 31), our own code written from the
 * documented behaviour of the chip (Pan Docs, gbdev wiki; MAME and SameBoy read to learn what it does).
 *
 * Registers as in VGM files (command 0xB3): reg = the address - 0xFF10, so NR10 = 0x00 ... NR52 = 0x16 and the
 * wave RAM at 0x20-0x2F. Four voices:
 *   1, 2  pulses of 12.5/25/50/75 %, (2048 - f) * 4 cycles a step of 8; volume envelope; voice 1 has the sweep
 *   3     32 steps of 4 bits from the wave RAM, (2048 - f) * 2 cycles a step, volume 100/50/25 % or off
 *   4     noise: a 15-bit (or 7-bit) LFSR clocked every (divider) << shift cycles; volume envelope
 * The frame sequencer (512 Hz) clocks the lengths at 256 Hz, the sweep at 128 Hz, the envelopes at 64 Hz. A voice
 * sounds through its DAC (NRx2 bits 3-7, NR30 bit 7): the DAC turns 0..15 into +1..-1, so a voice whose DAC is on
 * puts out a constant level even while silent; the capacitor of the output (a high-pass, 0.999958 a cycle) takes it
 * away. NR51 sends each voice left and/or right, NR50 is the master volume of each side (1..8).
 *
 * The same state machine runs alone, without sound, for the converter (gbapu_*): it tells what each voice does
 * at any time, between the writes too (envelopes, sweeps and lengths change the sound by themselves).
 *
 * The Game Boy Color differs here: the wave RAM can be written while the wave voice plays (the byte being read
 * changes), the lengths cannot be written with the APU off, and the wave RAM starts 00 FF 00 FF.
 *
 * License: GPL-2.0-or-later
 */
#include "chip.h"
#include <stdlib.h>
#include <string.h>

#define FS_CYCLES 8192          /* 4194304 / 512: one step of the frame sequencer */

typedef struct {
    uint8_t  on, len_en, vol, env_timer, env_run, pos, buf;
    uint16_t len;               /* steps of 256 Hz left (0: run out) */
    int32_t  timer;             /* cycles to its next step */
    uint16_t lfsr;
} GbCh;

typedef struct {
    uint8_t  r[0x30];           /* the registers as written (the sweep writes its frequency back) */
    GbCh     c[4];
    uint8_t  power, cgb, fs_step;
    uint32_t fs_cycles;
    uint8_t  sw_en, sw_timer, sw_neg;
    uint16_t sw_shadow;
    /* sound */
    uint32_t clock, rate, acc, mute;
    int32_t  hp[2];             /* the high-pass's charge, 8 fractional bits */
    int32_t  hp_k;              /* its factor a sample, 15 fractional bits */
} GbApu;

#define DAC_ON(a, i) ((i) == 2 ? ((a)->r[0x0A] & 0x80) != 0 : ((a)->r[(i) * 5 + 2] & 0xF8) != 0)

static uint16_t ch_freq(const GbApu *a, int i) { return (uint16_t)(((a->r[i * 5 + 4] & 7) << 8) | a->r[i * 5 + 3]); }

/* voice 1's next sweep frequency; past 2047 the voice stops */
static uint16_t sweep_calc(GbApu *a)
{
    int shift = a->r[0x00] & 7, nf;
    if (a->r[0x00] & 8) { nf = a->sw_shadow - (a->sw_shadow >> shift); a->sw_neg = 1; }
    else nf = a->sw_shadow + (a->sw_shadow >> shift);
    if (nf > 2047) a->c[0].on = 0;
    return (uint16_t)(nf < 0 ? 0 : nf);
}

static void length_tick(GbCh *c)
{
    if (c->len_en && c->len && !--c->len) c->on = 0;
}

static void fs_step(GbApu *a)
{
    int i;
    a->fs_step = (uint8_t)((a->fs_step + 1) & 7);
    if (!(a->fs_step & 1)) for (i = 0; i < 4; i++) length_tick(&a->c[i]);
    if (a->fs_step == 2 || a->fs_step == 6) {
        int pace = (a->r[0x00] >> 4) & 7;
        if (a->sw_timer && !--a->sw_timer) {
            a->sw_timer = (uint8_t)(pace ? pace : 8);
            if (a->sw_en && pace && a->c[0].on) {
                uint16_t nf = sweep_calc(a);
                if (nf <= 2047 && (a->r[0x00] & 7)) {
                    a->sw_shadow = nf;
                    a->r[0x03] = (uint8_t)nf; a->r[0x04] = (uint8_t)((a->r[0x04] & 0xF8) | (nf >> 8));
                    sweep_calc(a);
                }
            }
        }
    }
    if (a->fs_step == 7)
        for (i = 0; i < 4; i++) {
            GbCh *c = &a->c[i];
            int nrx2 = a->r[i * 5 + 2], pace = nrx2 & 7;
            if (i == 2 || !pace || !c->env_run) continue;
            if (c->env_timer && --c->env_timer) continue;
            c->env_timer = (uint8_t)pace;
            if ((nrx2 & 8) && c->vol < 15) c->vol++;
            else if (!(nrx2 & 8) && c->vol > 0) c->vol--;
            else c->env_run = 0;
        }
}

static void apu_clock(GbApu *a, uint32_t cycles)
{
    if (!a->power) return;
    a->fs_cycles += cycles;
    while (a->fs_cycles >= FS_CYCLES) { a->fs_cycles -= FS_CYCLES; fs_step(a); }
}

static uint32_t noise_period(const GbApu *a)
{
    int r = a->r[0x12] & 7, s = a->r[0x12] >> 4;
    return (uint32_t)(r ? r * 16 : 8) << s;
}

static void trigger(GbApu *a, int i)
{
    GbCh *c = &a->c[i];
    uint16_t full = i == 2 ? 256 : 64;
    c->on = 1;
    if (!c->len) {                   /* run out: a whole length again, one step less if the next step will not count it */
        c->len = full;
        if (c->len_en && !(a->fs_step & 1)) c->len--;
    }
    if (i == 2) { c->pos = 0; c->timer = (2048 - ch_freq(a, i)) * 2 + 6; }
    else if (i == 3) { c->lfsr = 0x7FFF; c->timer = (int32_t)noise_period(a); }
    else c->timer = (2048 - ch_freq(a, i)) * 4;
    if (i != 2) {
        int nrx2 = a->r[i * 5 + 2];
        c->vol = (uint8_t)(nrx2 >> 4);
        c->env_timer = (uint8_t)((nrx2 & 7) ? (nrx2 & 7) : 8);
        c->env_run = 1;
    }
    if (i == 0) {
        int pace = (a->r[0x00] >> 4) & 7, shift = a->r[0x00] & 7;
        a->sw_shadow = ch_freq(a, 0);
        a->sw_timer = (uint8_t)(pace ? pace : 8);
        a->sw_en = pace || shift;
        a->sw_neg = 0;
        if (shift) sweep_calc(a);
    }
    if (!DAC_ON(a, i)) c->on = 0;
}

static void power_off(GbApu *a)
{
    int i;
    uint16_t len[4];
    for (i = 0; i < 4; i++) len[i] = a->c[i].len;
    memset(a->r, 0, 0x17);            /* NR10-NR52; the wave RAM stays */
    memset(a->c, 0, sizeof a->c);
    if (!a->cgb) for (i = 0; i < 4; i++) a->c[i].len = len[i];      /* the DMG keeps its lengths */
    a->sw_en = a->sw_timer = a->sw_neg = 0; a->sw_shadow = 0;
    a->power = 0;
}

static void apu_write(GbApu *a, int reg, int val)
{
    int i, old;
    val &= 255;
    if (reg < 0 || reg >= 0x30) return;
    if (reg >= 0x20) {                                     /* the wave RAM */
        if (a->c[2].on) { if (a->cgb) a->r[0x20 + (a->c[2].pos >> 1)] = (uint8_t)val; }   /* a DMG misses it */
        else a->r[reg] = (uint8_t)val;
        return;
    }
    if (reg == 0x16) {
        if (!(val & 0x80)) { if (a->power) power_off(a); }
        else if (!a->power) { a->power = 1; a->fs_step = 7; a->fs_cycles = 0; }   /* the next step is 0 */
        a->r[0x16] = (uint8_t)(val & 0x80);
        return;
    }
    if (!a->power) {                                       /* only the lengths, on a DMG */
        if (a->cgb || (reg != 0x01 && reg != 0x06 && reg != 0x0B && reg != 0x10)) return;
        i = reg / 5;
        a->c[i].len = (uint16_t)(i == 2 ? 256 - val : 64 - (val & 63));
        return;
    }
    old = a->r[reg];
    a->r[reg] = (uint8_t)val;
    if (reg >= 0x14) return;                               /* NR50, NR51: read when mixing */
    i = reg / 5;
    switch (reg % 5) {
    case 0:
        if (reg == 0x00 && (old & 8) && !(val & 8) && a->sw_neg) a->c[0].on = 0;    /* negate used, then cleared */
        if (reg == 0x0A && !(val & 0x80)) a->c[2].on = 0;
        break;
    case 1:
        a->c[i].len = (uint16_t)(i == 2 ? 256 - val : 64 - (val & 63));
        break;
    case 2:
        if (i == 2) break;                                 /* NR32: the wave voice's level */
        if (a->c[i].on) {                                  /* "zombie" volume change while it sounds */
            int v = a->c[i].vol;
            if (!(old & 7) && a->c[i].env_run) v++;
            else if (!(old & 8)) v += 2;
            if ((old ^ val) & 8) v = 16 - v;
            a->c[i].vol = (uint8_t)(v & 15);
        }
        if (!(val & 0xF8)) a->c[i].on = 0;
        break;
    case 3:
        break;
    case 4: {
        GbCh *c = &a->c[i];
        int was = c->len_en;
        c->len_en = (val & 0x40) != 0;
        /* a length enabled in the half of the frame whose next step does not count it counts one now */
        if (!was && c->len_en && !(a->fs_step & 1) && c->len && !--c->len && !(val & 0x80)) c->on = 0;
        if (val & 0x80) trigger(a, i);
        break;
    }
    }
}

static void apu_reset(GbApu *a)
{
    int i, cgb = a->cgb;
    uint32_t clock = a->clock, rate = a->rate, mute = a->mute;
    int32_t k = a->hp_k;
    memset(a, 0, sizeof *a);
    a->cgb = (uint8_t)cgb; a->clock = clock; a->rate = rate; a->mute = mute; a->hp_k = k;
    for (i = 0; i < 16; i++) a->r[0x20 + i] = (uint8_t)(i & 1 ? 0xFF : 0x00);
}

/* ---- the converter's view ---- */
void *gbapu_new(int cgb)
{
    GbApu *a = (GbApu *)calloc(1, sizeof(GbApu));
    if (!a) return NULL;
    a->cgb = (uint8_t)(cgb != 0);
    apu_reset(a);
    return a;
}
void gbapu_free(void *a) { free(a); }
void gbapu_write(void *a, int reg, int val) { apu_write((GbApu *)a, reg, val); }
void gbapu_clock(void *a, uint32_t cycles) { apu_clock((GbApu *)a, cycles); }
const uint8_t *gbapu_regs(const void *a) { return ((const GbApu *)a)->r; }
void gbapu_voice(const void *p, int i, GbVoice *v)
{
    const GbApu *a = (const GbApu *)p;
    const GbCh *c = &a->c[i & 3];
    int nrx2 = a->r[(i & 3) * 5 + 2];
    i &= 3;
    memset(v, 0, sizeof *v);
    v->on = (uint8_t)(a->power && c->on);
    v->dac = (uint8_t)(a->power && DAC_ON(a, i));
    v->freq = ch_freq(a, i);
    if (i == 2) v->vol = (uint8_t)((a->r[0x0C] >> 5) & 3);
    else { v->vol = c->vol; v->env_up = (uint8_t)((nrx2 >> 3) & 1); v->env_pace = (uint8_t)(c->env_run ? nrx2 & 7 : 0); }
    v->duty = (uint8_t)(a->r[i * 5 + 1] >> 6);
    v->nr43 = a->r[0x12];
}

/* ---- sound ---- */
static const uint8_t duty_bits[4] = { 0x80, 0x81, 0xE1, 0x7E };     /* bit 7 - step: 12.5, 25, 50, 75 % high */

/* the sum of voice i's digital level (0..15) over n cycles, its steps advanced */
static uint32_t voice_sum(GbApu *a, int i, uint32_t n)
{
    GbCh *c = &a->c[i];
    uint32_t sum = 0, d;
    if (i < 2) {
        uint32_t per = (2048u - ch_freq(a, i)) * 4;
        int bits = duty_bits[a->r[i * 5 + 1] >> 6];
        while (n) {
            d = (bits >> (7 - c->pos)) & 1 ? c->vol : 0;
            if ((uint32_t)c->timer > n) { sum += d * n; c->timer -= (int32_t)n; break; }
            sum += d * (uint32_t)c->timer; n -= (uint32_t)c->timer;
            c->pos = (uint8_t)((c->pos + 1) & 7);
            c->timer = (int32_t)per;
        }
    } else if (i == 2) {
        uint32_t per = (2048u - ch_freq(a, i)) * 2;
        int lv = (a->r[0x0C] >> 5) & 3;
        while (n) {
            d = lv ? (uint32_t)(c->buf >> (lv - 1)) : 0;
            if ((uint32_t)c->timer > n) { sum += d * n; c->timer -= (int32_t)n; break; }
            sum += d * (uint32_t)c->timer; n -= (uint32_t)c->timer;
            c->pos = (uint8_t)((c->pos + 1) & 31);
            c->buf = (uint8_t)((a->r[0x20 + (c->pos >> 1)] >> (c->pos & 1 ? 0 : 4)) & 15);
            c->timer = (int32_t)per;
        }
    } else {
        uint32_t per = noise_period(a);
        int width = a->r[0x12] & 8, still = (a->r[0x12] >> 4) >= 14;     /* shifts 14 and 15: no clock */
        while (n) {
            d = (c->lfsr & 1) ? 0 : c->vol;
            if (still || (uint32_t)c->timer > n) { sum += d * n; if (!still) c->timer -= (int32_t)n; break; }
            sum += d * (uint32_t)c->timer; n -= (uint32_t)c->timer;
            {
                int fb = (c->lfsr ^ (c->lfsr >> 1)) & 1;
                c->lfsr = (uint16_t)((c->lfsr >> 1) | (fb << 14));
                if (width) c->lfsr = (uint16_t)((c->lfsr & ~0x40) | (fb << 6));
            }
            c->timer = (int32_t)per;
        }
    }
    return sum;
}

static void gb_render(void *p, int16_t *out, uint32_t frames)
{
    GbApu *a = (GbApu *)p;
    while (frames--) {
        uint32_t n;
        int32_t side[2] = { 0, 0 };
        int i, s;
        a->acc += a->clock;
        n = a->acc / a->rate; a->acc -= n * a->rate;
        if (a->power && n) {
            int nr50 = a->r[0x14], nr51 = a->r[0x15];
            apu_clock(a, n);
            for (i = 0; i < 4; i++) {
                int32_t an;
                if (!DAC_ON(a, i)) continue;
                /* the DAC: digital 0..15 -> +15..-15; a voice that is off gives its DAC 0 */
                an = (int32_t)(15 * n) - (a->c[i].on ? 2 * (int32_t)voice_sum(a, i, n) : 0);
                if ((a->mute >> i) & 1) continue;
                if (nr51 & (0x10 << i)) side[0] += an;
                if (nr51 & (1 << i)) side[1] += an;
            }
            side[0] = side[0] * (((nr50 >> 4) & 7) + 1) * 64 / (int32_t)n;
            side[1] = side[1] * ((nr50 & 7) + 1) * 64 / (int32_t)n;
        }
        for (s = 0; s < 2; s++) {                         /* the output capacitor */
            int32_t o = side[s] - (a->hp[s] >> 8);
            a->hp[s] = (side[s] << 8) - ((o * a->hp_k) >> 7);
            *out++ = clip16(o);
        }
    }
}

static void gb_reset(void *p) { apu_reset((GbApu *)p); }
static void gb_write(void *p, int port, uint32_t reg, uint32_t val) { (void)port; apu_write((GbApu *)p, (int)reg, (int)val); }
static void gb_mute(void *p, uint32_t m) { ((GbApu *)p)->mute = m; }
static void gb_destroy(void *p) { free(p); }
static const ChipVTable gb_vt = { gb_destroy, gb_reset, gb_write, gb_render, NULL, gb_mute, NULL };

void *gb_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    GbApu *a = (GbApu *)calloc(1, sizeof(GbApu));
    double k = 1.0, f = 0.999958;
    uint32_t n, cyc;
    if (!a) return NULL;
    a->cgb = (uint8_t)(clock >> 31);
    a->clock = clock & 0x3fffffff;
    a->rate = out_rate ? out_rate : 44100;
    /* 0.999958 to the power of the cycles in a sample, by squaring */
    for (cyc = a->clock / a->rate, n = cyc; n; n >>= 1, f *= f) if (n & 1) k *= f;
    a->hp_k = (int32_t)(k * 32768.0 + 0.5);
    apu_reset(a);
    *rate = a->rate; *vt = &gb_vt;
    return a;
}
