/*
 * IlaMED - wavetable chips, written from public hardware descriptions.
 *
 * Konami K051649 (SCC) - VGM compatible addressing (command 0xD2):
 *   port 0: waveform RAM, reg 0x00-0x7F (ch0..3, 32 bytes each; ch4 shares ch3)
 *   port 1: frequency, reg 0-9 (lo/hi pairs, 12-bit period)
 *   port 2: volume, reg 0-4 (4 bit)
 *   port 3: key on mask (val bit n = channel n)
 *   port 4: SCC+ waveform for ch4, reg 0x00-0x1F
 *   tone freq = clock / (16 * (period + 1)), clock as in VGM headers
 *   (1.79 MHz = MSX CPU clock / 2; i.e. CPU clock / (32 * (period + 1)))
 *
 * Namco WSG (Pac-Man/Galaga 3-voice, 15XX 8-voice) - IlaMED register map, used by the Chip Sample Lab
 * and by IlaMED's VGM command 0xD8 (recorded from MAME by tools/wsg; the boards' own layouts are
 * translated there):
 *   port 0, reg v*8+0 : waveform select 0..7
 *   port 0, reg v*8+1 : volume 0..15
 *   port 0, reg v*8+2/3/4 : frequency bits 0-7 / 8-15 / 16-19 (20-bit)
 *   port 0, reg v*8+5 : the 15XX's phase write: the counter's top 5 bits (Grobda's speech)
 *   port 0, reg 0x100 + w*32 + i, or port 1, reg w*32 + i : wave RAM sample (4-bit, 0..15)
 *   port 2, reg 0 : sound enable (bit 0; on after reset)
 *   the counter adds the frequency at the clock (96 kHz Pac-Man, 24 kHz the 15XX), wave index = its
 *   bits 15-19; a voice at volume 0 is silent and its counter stands still (as on the boards)
 *
 * License: GPL-2.0-or-later
 */
#include "chip.h"
#include <stdlib.h>
#include <string.h>

/* ---------------- SCC ---------------- */
typedef struct {
    int8_t   wave[5][32];
    uint16_t period[5];
    uint8_t  vol[5];
    uint8_t  keyon;
    uint32_t acc[5];     /* 5.27 phase */
    uint32_t inc[5];
    uint32_t clock, rate;
    uint32_t mute;
} SccImpl;

static void scc_calc_inc(SccImpl *s, int ch)
{
    /* 32 waveform steps per period: steps/s = 2 * clock / (period + 1);
     * phase increment in 5.27 fixed point */
    uint64_t num = (uint64_t)s->clock << 28;
    uint64_t den = (uint64_t)(s->period[ch] + 1) * s->rate;
    s->inc[ch] = s->period[ch] < 9 ? 0 : (uint32_t)(num / den);
}
static void scc_reset(void *p)
{
    SccImpl *s = (SccImpl *)p;
    int i;
    memset(s->wave, 0, sizeof(s->wave));
    memset(s->period, 0, sizeof(s->period));
    memset(s->vol, 0, sizeof(s->vol));
    memset(s->acc, 0, sizeof(s->acc));
    s->keyon = 0;
    for (i = 0; i < 5; i++) scc_calc_inc(s, i);
}
static void scc_write(void *p, int port, uint32_t reg, uint32_t val)
{
    SccImpl *s = (SccImpl *)p;
    switch (port) {
    case 0:
        if (reg < 0x80) {
            s->wave[reg >> 5][reg & 31] = (int8_t)val;
            if ((reg >> 5) == 3) s->wave[4][reg & 31] = (int8_t)val;
        }
        break;
    case 1:
        if (reg < 10) {
            int ch = reg >> 1;
            if (reg & 1) s->period[ch] = (uint16_t)((s->period[ch] & 0xff) | ((val & 15) << 8));
            else s->period[ch] = (uint16_t)((s->period[ch] & 0xf00) | (val & 255));
            scc_calc_inc(s, ch);
        }
        break;
    case 2: if (reg < 5) s->vol[reg] = val & 15; break;
    case 3: s->keyon = val & 31; break;
    case 4: if (reg < 32) s->wave[4][reg] = (int8_t)val; break;
    }
}
static void scc_render(void *p, int16_t *out, uint32_t frames)
{
    SccImpl *s = (SccImpl *)p;
    while (frames--) {
        int32_t m = 0;
        int ch;
        for (ch = 0; ch < 5; ch++) {
            if ((s->keyon >> ch) & 1 && !((s->mute >> ch) & 1)) {
                m += s->wave[ch][s->acc[ch] >> 27] * s->vol[ch];
            }
            s->acc[ch] += s->inc[ch];
        }
        m <<= 3;
        *out++ = clip16(m); *out++ = clip16(m);
    }
}
static void scc_mute(void *p, uint32_t m) { ((SccImpl *)p)->mute = m; }
static void scc_destroy(void *p) { free(p); }
static const ChipVTable scc_vt = { scc_destroy, scc_reset, scc_write, scc_render, NULL, scc_mute, NULL };

/* ---------------- Namco WSG ---------------- */
typedef struct {
    uint8_t  waveram[8][32];
    uint8_t  wsel[8], vol[8];
    uint32_t freq[8];
    uint32_t acc[8];        /* 20-bit hardware counter scaled: we keep 5.27 */
    uint32_t inc[8];
    uint32_t clock, rate;
    uint32_t mute;
    uint8_t  enable;
} WsgImpl;

static void wsg_default_waves(WsgImpl *w)
{
    int i, k;
    /* 8 generic waveforms (not taken from any ROM) */
    static const uint8_t sine[32] = { 8,9,11,12,13,14,14,15,15,15,14,14,13,12,11,9,8,6,4,3,2,1,1,0,0,0,1,1,2,3,4,6 };
    for (i = 0; i < 32; i++) {
        w->waveram[0][i] = sine[i];
        w->waveram[1][i] = i < 16 ? 15 : 0;                          /* square */
        w->waveram[2][i] = (uint8_t)(i / 2);                         /* saw */
        w->waveram[3][i] = (uint8_t)(i < 16 ? i : 31 - i);           /* triangle */
        w->waveram[4][i] = i < 8 ? 15 : 0;                           /* pulse 25% */
        w->waveram[5][i] = i < 4 ? 15 : 0;                           /* pulse 12.5% */
        k = sine[i] + sine[(i * 2) & 31] - 8;
        w->waveram[6][i] = (uint8_t)(k < 0 ? 0 : k > 15 ? 15 : k);   /* organ */
        w->waveram[7][i] = (uint8_t)((sine[i] + (i < 16 ? 15 : 0)) / 2); /* mix */
    }
}
static void wsg_calc_inc(WsgImpl *w, int v)
{
    /* hw: acc(20 bit) += freq each 1/clock; index = acc>>15  -> one cycle every 2^20 / freq ticks
     * we keep a 32-bit acc with index = acc >> 27: inc = freq * 2^12 * clock / rate */
    uint64_t n = (uint64_t)w->freq[v] * w->clock;
    w->inc[v] = (uint32_t)((n << 12) / w->rate);
}
static void wsg_reset(void *p)
{
    WsgImpl *w = (WsgImpl *)p;
    int v;
    memset(w->wsel, 0, sizeof(w->wsel));
    memset(w->vol, 0, sizeof(w->vol));
    memset(w->freq, 0, sizeof(w->freq));
    memset(w->acc, 0, sizeof(w->acc));
    w->enable = 1;
    wsg_default_waves(w);
    for (v = 0; v < 8; v++) wsg_calc_inc(w, v);
}
static void wsg_write(void *p, int port, uint32_t reg, uint32_t val)
{
    WsgImpl *w = (WsgImpl *)p;
    if (port == 2) { if (reg == 0) w->enable = val & 1; return; }
    if (port == 1) reg += 0x100;
    if (reg >= 0x100) {
        reg -= 0x100;
        if (reg < 256) w->waveram[reg >> 5][reg & 31] = val & 15;
        return;
    }
    if (reg < 64) {
        int v = reg >> 3;
        switch (reg & 7) {
        case 0: w->wsel[v] = val & 7; break;
        case 1: w->vol[v] = val & 15; break;
        case 2: w->freq[v] = (w->freq[v] & 0xfff00) | (val & 255); wsg_calc_inc(w, v); break;
        case 3: w->freq[v] = (w->freq[v] & 0xf00ff) | ((val & 255) << 8); wsg_calc_inc(w, v); break;
        case 4: w->freq[v] = (w->freq[v] & 0x0ffff) | ((val & 15) << 16); wsg_calc_inc(w, v); break;
        case 5: w->acc[v] = (w->acc[v] & 0x07ffffffu) | ((val & 31u) << 27); break;
        }
    }
}
static void wsg_render(void *p, int16_t *out, uint32_t frames)
{
    WsgImpl *w = (WsgImpl *)p;
    while (frames--) {
        int32_t m = 0;
        int v;
        for (v = 0; v < 8; v++) {
            if (!w->vol[v]) continue;
            if (!((w->mute >> v) & 1)) m += ((int)w->waveram[w->wsel[v]][w->acc[v] >> 27] - 8) * w->vol[v];
            w->acc[v] += w->inc[v];
        }
        m = w->enable ? m * 48 : 0;
        *out++ = clip16(m); *out++ = clip16(m);
    }
}
static void wsg_mute(void *p, uint32_t m) { ((WsgImpl *)p)->mute = m; }
static void wsg_destroy(void *p) { free(p); }
static const ChipVTable wsg_vt = { wsg_destroy, wsg_reset, wsg_write, wsg_render, NULL, wsg_mute, NULL };

void *wave_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    if (t == CHIP_K051649) {
        SccImpl *s = (SccImpl *)calloc(1, sizeof(*s));
        if (!s) return NULL;
        s->clock = clock; s->rate = out_rate;
        scc_reset(s);
        *rate = out_rate; *vt = &scc_vt;
        return s;
    }
    if (t == CHIP_NAMCO_WSG) {
        WsgImpl *w = (WsgImpl *)calloc(1, sizeof(*w));
        if (!w) return NULL;
        w->clock = clock; w->rate = out_rate;
        wsg_reset(w);
        *rate = out_rate; *vt = &wsg_vt;
        return w;
    }
    return NULL;
}
