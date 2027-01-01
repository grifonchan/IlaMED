/*
 * IlaMED - Hudson HuC6280 PSG (PC Engine / TurboGrafx-16), written from the chip's documented behaviour
 * (the PSG's register description and the behaviour of MAME's and mednafen's emulations, read to learn
 * it; no code taken from them).
 *
 * Registers (VGM command 0xB9 aa dd, reg = aa & 0x0F, as the CPU's $0800-$0809):
 *   0  channel select (0-5); 2-7 act on the selected channel
 *   1  main balance: left in bits 7-4, right in bits 3-0
 *   2  frequency, bits 0-7      3  frequency, bits 8-11 (12 bits; 0 counts as 4096)
 *   4  control: bit 7 on, bit 6 DDA, bits 4-0 volume. DDA going from 1 to 0 puts the wave index back to 0;
 *      switching the channel on starts a full step
 *   5  channel balance (as reg 1)
 *   6  data: with DDA set, the value played directly; else the next step of the 32-step wave (5 bits),
 *      the index moving on only while the channel is off
 *   7  noise (channels 5 and 6): bit 7 on, bits 4-0 the frequency
 *   8  LFO frequency      9  LFO control: bit 7 halts it (and puts channel 2's index at 0), bits 1-0 the mode
 * Port 0x10 + n: the write goes to channel n whatever register 0 selects (a VGM DAC stream's writes).
 *
 * A wave step lasts 'frequency' clocks: the tone is clock / (32 * frequency). Noise: an 18-bit shift register
 * stepped every (31 - n) * 64 clocks (n = 31: every clock), output full up or full down. LFO: channel 2's wave,
 * stepped every frequency2 * reg8 clocks, is added to channel 1's frequency (times 1, 4 or 16 by the mode).
 * Volume: 1.5 dB steps; a side's attenuation is the sum of the main balance's, the channel volume's and the
 * channel balance's (a balance step is about 3 dB), 46.5 dB and more is silence.
 *
 * The output is made at the output rate: each voice's wave is averaged over the output sample (no aliasing
 * of the high notes, no 3.58 MHz loop).
 *
 * License: GPL-2.0-or-later
 */
#include "chip.h"
#include "../ila_math.h"
#include <stdlib.h>
#include <string.h>

#define FRB 8                          /* clocks in 24.8 fixed point */

typedef struct {
    uint16_t freq;
    uint8_t  ctl, bal, noise, dda, idx;
    uint8_t  wave[32];
    int32_t  tick;                     /* clocks (24.8) to the next step */
    int32_t  ntick;                    /* noise: clocks to its next step */
    uint32_t lfsr;
} HuVoice;

typedef struct {
    HuVoice  v[6];
    uint8_t  sel, mbal, lfo_freq, lfo_ctl;
    uint32_t clock, rate;
    int32_t  cps;                      /* clocks per output sample, 24.8 */
    int32_t  inv;                      /* (1 << 24) / cps */
    uint32_t mute;
    uint16_t amp[32];                  /* 1.5 dB steps from the voice's full level, 31 = silent */
} HuImpl;

/* a balance nibble on the 5-bit scale of the volume (0 = off) */
static int bal5(int n) { return n ? n * 2 + 1 : 0; }

static void hu_reset(void *p)
{
    HuImpl *h = (HuImpl *)p;
    int i;
    memset(h->v, 0, sizeof h->v);
    h->sel = h->mbal = h->lfo_freq = h->lfo_ctl = 0;
    for (i = 0; i < 6; i++) h->v[i].lfsr = 1;
}

static int32_t step_of(int per) { return (int32_t)(per ? per : 4096) << FRB; }

static void hu_write(void *p, int port, uint32_t reg, uint32_t val)
{
    HuImpl *h = (HuImpl *)p;
    int ch = port >= 0x10 ? port - 0x10 : h->sel, sel_ok = ch < 6;
    HuVoice *c = &h->v[sel_ok ? ch : 5];
    val &= 255;
    switch (reg & 15) {
    case 0: h->sel = (uint8_t)(val & 7); break;
    case 1: h->mbal = (uint8_t)val; break;
    case 2: if (sel_ok) c->freq = (uint16_t)((c->freq & 0xF00) | val); break;
    case 3: if (sel_ok) c->freq = (uint16_t)((c->freq & 0x0FF) | ((val & 15) << 8)); break;
    case 4:
        if (!sel_ok) break;
        if ((c->ctl & 0x40) && !(val & 0x40)) c->idx = 0;
        if (!(c->ctl & 0x80) && (val & 0x80)) c->tick = step_of(c->freq);
        c->ctl = (uint8_t)val;
        break;
    case 5: if (sel_ok) c->bal = (uint8_t)val; break;
    case 6:
        if (!sel_ok) break;
        if (c->ctl & 0x40) c->dda = (uint8_t)(val & 31);
        else {
            c->wave[c->idx] = (uint8_t)(val & 31);
            if (!(c->ctl & 0x80)) c->idx = (uint8_t)((c->idx + 1) & 31);
        }
        break;
    case 7: if (sel_ok) c->noise = (uint8_t)val; break;
    case 8: h->lfo_freq = (uint8_t)val; break;
    case 9:
        if (val & 0x80) { h->v[1].idx = 0; h->v[1].tick = step_of(h->v[1].freq) * (h->lfo_freq ? h->lfo_freq : 1); }
        h->lfo_ctl = (uint8_t)val;
        break;
    default: break;
    }
}

/* the wave of voice c over one output sample, x256 (one step = -16..15) */
static int32_t wave_avg(HuImpl *h, HuVoice *c, int32_t per)
{
    int32_t left = h->cps, acc = 0, cyc = per * 32;
    while (left > 0) {
        if (c->tick <= 0) c->tick = per;
        if (cyc <= left && c->tick == per && cyc < h->cps / 2) {       /* whole cycles: their mean */
            int32_t k = left / cyc, s = 0, i;
            for (i = 0; i < 32; i++) s += c->wave[i] - 16;
            acc += k * s * per;
            left -= k * cyc;
            continue;
        }
        if (c->tick > left) { acc += (c->wave[c->idx] - 16) * left; c->tick -= left; break; }
        acc += (c->wave[c->idx] - 16) * c->tick;
        left -= c->tick;
        c->tick = 0;
        c->idx = (uint8_t)((c->idx + 1) & 31);
    }
    return (int32_t)(((int64_t)acc * h->inv) >> 16);
}

static int32_t noise_avg(HuImpl *h, HuVoice *c)
{
    int32_t left = h->cps, acc = 0, per = ((31 - (c->noise & 31)) * 64) << FRB;
    if (per <= 0) per = 1 << FRB;
    while (left > 0) {
        int32_t o = (c->lfsr & 1) ? 15 : -16;
        if (c->ntick > left) { acc += o * left; c->ntick -= left; break; }
        if (c->ntick > 0) { acc += o * c->ntick; left -= c->ntick; }
        c->ntick = per;
        c->lfsr = (c->lfsr >> 1) | ((((c->lfsr) ^ (c->lfsr >> 1) ^ (c->lfsr >> 11) ^ (c->lfsr >> 12) ^ (c->lfsr >> 17)) & 1) << 17);
    }
    return (int32_t)(((int64_t)acc * h->inv) >> 16);
}

static void hu_render(void *p, int16_t *out, uint32_t frames)
{
    HuImpl *h = (HuImpl *)p;
    int ml = bal5(h->mbal >> 4), mr = bal5(h->mbal & 15);
    while (frames--) {
        int32_t l = 0, r = 0, mod = 0;
        int k, lfo = (h->lfo_ctl & 3) && !(h->lfo_ctl & 0x80);
        if (lfo) {                     /* channel 2's wave, stepped at its frequency times the LFO's */
            HuVoice *m = &h->v[1];
            int32_t per = step_of(m->freq) * (h->lfo_freq ? h->lfo_freq : 1), left = h->cps;
            if (per < (1 << FRB)) per = 1 << FRB;
            mod = (m->wave[m->idx] - 16) << (((h->lfo_ctl & 3) - 1) * 2);
            while (left > 0) {
                if (m->tick <= 0) m->tick = per;
                if (m->tick > left) { m->tick -= left; break; }
                left -= m->tick; m->tick = 0;
                m->idx = (uint8_t)((m->idx + 1) & 31);
            }
        }
        for (k = 0; k < 6; k++) {
            HuVoice *c = &h->v[k];
            int32_t s, al, vl, vr, part;
            if (!(c->ctl & 0x80)) continue;
            if (k >= 4 && (c->noise & 0x80)) { s = noise_avg(h, c); part = 8 + k; }
            else if (c->ctl & 0x40) { s = (c->dda - 16) << 8; part = 6 + k; }
            else if (lfo && k == 1) continue;          /* the modulator ran above, and is not heard */
            else {
                int32_t per = step_of(c->freq);
                if (lfo && k == 0) { per += mod << FRB; if (per < (1 << FRB)) per = 1 << FRB; }
                s = wave_avg(h, c, per);
                part = k;
            }
            if ((h->mute >> part) & 1) continue;
            al = 31 - (c->ctl & 31);
            vl = (31 - ml) + al + (31 - bal5(c->bal >> 4));
            vr = (31 - mr) + al + (31 - bal5(c->bal & 15));
            l += (s * h->amp[vl > 31 ? 31 : vl]) >> 8;
            r += (s * h->amp[vr > 31 ? 31 : vr]) >> 8;
        }
        *out++ = clip16(l); *out++ = clip16(r);
    }
}

/* bits 0-5: the voices' waves, 6-11 their DDA, 12-13 the noise of voices 5 and 6 (the converter's channels). A mask
 * of voices only (the editor's) mutes all of each voice */
static void hu_mute(void *p, uint32_t m)
{
    if (!(m & 0x3FC0)) m |= ((m & 0x3F) << 6) | (((m >> 4) & 3) << 12);
    ((HuImpl *)p)->mute = m;
}
static void hu_destroy(void *p) { free(p); }
static const ChipVTable hu_vt = { hu_destroy, hu_reset, hu_write, hu_render, NULL, hu_mute, NULL };

void *huc6280_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    HuImpl *h = (HuImpl *)calloc(1, sizeof(*h));
    int i;
    if (!h) return NULL;
    h->clock = clock & 0x3fffffff;
    h->rate = out_rate;
    h->cps = (int32_t)(((uint64_t)h->clock << FRB) / out_rate);
    if (h->cps < 1) h->cps = 1;
    h->inv = (int32_t)((1u << 24) / (uint32_t)h->cps);
    /* full level: six voices at their loudest just fit in 16 bits */
    for (i = 0; i < 31; i++) h->amp[i] = (uint16_t)(341.33 * ila_exp2(-i * 1.5 / 6.0206) + 0.5);
    h->amp[31] = 0;
    hu_reset(h);
    *rate = out_rate; *vt = &hu_vt;
    return h;
}
