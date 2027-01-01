/*
 * IlaMED - PSG chips: AY-3-8910 (emu2149, MIT) and SN76489 (emu76489, MIT)
 * Port/reg convention:
 *   AY8910 : reg = register 0..15, val = value
 *   SN76489: port 0 -> reg ignored, val = byte written to data port
 *            port 1 -> Game Gear stereo register (val)
 * License of this file: GPL-2.0-or-later
 */
#include "chip.h"
#include "emu2149.h"
#include "emu76489.h"
#include <stdlib.h>

/* The PSG cores output unipolar levels; a one-pole DC blocker (~27 Hz)
 * centres them like the reference player does (headroom, no mute clicks). */
typedef struct { int32_t x1, y1; } DcBlock;
static inline int32_t dc_block(DcBlock *d, int32_t x)
{
    int32_t y = x - d->x1 + ((d->y1 * 255) >> 8);
    d->x1 = x; d->y1 = y;
    return y;
}

/* ---------------- AY-3-8910 ---------------- */
typedef struct { PSG *psg; DcBlock dc; } AyImpl;

static void ay_destroy(void *p) { AyImpl *a = (AyImpl *)p; PSG_delete(a->psg); free(a); }
static void ay_reset(void *p) { PSG_reset(((AyImpl *)p)->psg); }
static void ay_write(void *p, int port, uint32_t reg, uint32_t val) { (void)port; PSG_writeReg(((AyImpl *)p)->psg, reg & 15, val & 255); }
static void ay_render(void *p, int16_t *out, uint32_t frames)
{
    AyImpl *a = (AyImpl *)p;
    while (frames--) {
        int32_t s = PSG_calc(a->psg);
        int16_t v = clip16(dc_block(&a->dc, s * 2));
        *out++ = v; *out++ = v;
    }
}
static void ay_mute(void *p, uint32_t mask) { PSG_setMask(((AyImpl *)p)->psg, mask & 7); }
static const ChipVTable ay_vt = { ay_destroy, ay_reset, ay_write, ay_render, NULL, ay_mute, NULL };

/* ---------------- SN76489 ---------------- */
typedef struct {
    SNG *sng; DcBlock dc[2];
    int latch_ch, latch_vol;   /* last latched register */
    uint8_t att[4];            /* attenuation the music asked for */
    uint32_t mute;
} SnImpl;

static void sn_destroy(void *p) { SnImpl *a = (SnImpl *)p; SNG_delete(a->sng); free(a); }
static void sn_reset(void *p) { SNG_reset(((SnImpl *)p)->sng); }
static void sn_write(void *p, int port, uint32_t reg, uint32_t val)
{
    SnImpl *a = (SnImpl *)p;
    (void)reg;
    val &= 255;
    if (port) { SNG_writeGGIO(a->sng, val); return; }
    /* channel mute: volume writes of muted channels become "off" (15) */
    if (val & 0x80) { a->latch_ch = (int)(val >> 5) & 3; a->latch_vol = (val & 0x10) != 0; }
    if (a->latch_vol) {
        int ch = a->latch_ch;
        a->att[ch] = (uint8_t)(val & 15);
        if ((a->mute >> ch) & 1) val = (val & 0xF0) | 15;
        if (!(val & 0x80)) val = 0x90 | (uint32_t)(ch << 5) | (val & 15);
    }
    SNG_writeIO(a->sng, val);
}
static void sn_render(void *p, int16_t *out, uint32_t frames)
{
    SnImpl *a = (SnImpl *)p;
    int32_t o[2];
    while (frames--) {
        SNG_calc_stereo(a->sng, o);
        *out++ = clip16(dc_block(&a->dc[0], o[0] * 2));
        *out++ = clip16(dc_block(&a->dc[1], o[1] * 2));
    }
}
static void sn_mute(void *p, uint32_t mask)
{
    SnImpl *a = (SnImpl *)p;
    int ch;
    mask &= 15;
    for (ch = 0; ch < 4; ch++)
        if (((mask ^ a->mute) >> ch) & 1)
            SNG_writeIO(a->sng, 0x90 | (uint32_t)(ch << 5) | (((mask >> ch) & 1) ? 15u : a->att[ch]));
    a->mute = mask;
    /* the player applies mutes between events, never between a latch and
     * its data byte, so the latch we leave behind does not matter */
}
static const ChipVTable sn_vt = { sn_destroy, sn_reset, sn_write, sn_render, NULL, sn_mute, NULL };

void *psg_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    if (t == CHIP_AY8910) {
        AyImpl *a = (AyImpl *)calloc(1, sizeof(*a));
        if (!a) return NULL;
        /* clock bit 30: a YM2149 (the VGM header's type 0x10 and up), with its own 32-step volume curve */
        a->psg = PSG_new(clock & 0x3fffffff, out_rate);
        if (!a->psg) { free(a); return NULL; }
        PSG_setVolumeMode(a->psg, (clock & 0x40000000) ? 1 : 2);
        PSG_setQuality(a->psg, 0);
        PSG_reset(a->psg);
        *rate = out_rate; *vt = &ay_vt;
        return a;
    }
    if (t == CHIP_SN76489) {
        SnImpl *a = (SnImpl *)calloc(1, sizeof(*a));
        if (!a) return NULL;
        a->sng = SNG_new(clock, out_rate);
        if (!a->sng) { free(a); return NULL; }
        SNG_set_quality(a->sng, 0);
        SNG_reset(a->sng);
        *rate = out_rate; *vt = &sn_vt;
        return a;
    }
    return NULL;
}
