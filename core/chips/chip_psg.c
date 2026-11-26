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

/* ---------------- AY-3-8910 ---------------- */
typedef struct { PSG *psg; } AyImpl;

static void ay_destroy(void *p) { AyImpl *a = (AyImpl *)p; PSG_delete(a->psg); free(a); }
static void ay_reset(void *p) { PSG_reset(((AyImpl *)p)->psg); }
static void ay_write(void *p, int port, uint32_t reg, uint32_t val) { (void)port; PSG_writeReg(((AyImpl *)p)->psg, reg & 15, val & 255); }
static void ay_render(void *p, int16_t *out, uint32_t frames)
{
    PSG *psg = ((AyImpl *)p)->psg;
    while (frames--) {
        int32_t s = PSG_calc(psg);
        int16_t v = clip16(s * 2);
        *out++ = v; *out++ = v;
    }
}
static void ay_mute(void *p, uint32_t mask) { PSG_setMask(((AyImpl *)p)->psg, mask & 7); }
static const ChipVTable ay_vt = { ay_destroy, ay_reset, ay_write, ay_render, NULL, ay_mute };

/* ---------------- SN76489 ---------------- */
typedef struct { SNG *sng; } SnImpl;

static void sn_destroy(void *p) { SnImpl *a = (SnImpl *)p; SNG_delete(a->sng); free(a); }
static void sn_reset(void *p) { SNG_reset(((SnImpl *)p)->sng); }
static void sn_write(void *p, int port, uint32_t reg, uint32_t val)
{
    (void)reg;
    if (port) SNG_writeGGIO(((SnImpl *)p)->sng, val & 255);
    else SNG_writeIO(((SnImpl *)p)->sng, val & 255);
}
static void sn_render(void *p, int16_t *out, uint32_t frames)
{
    SNG *s = ((SnImpl *)p)->sng;
    int32_t o[2];
    while (frames--) {
        SNG_calc_stereo(s, o);
        *out++ = clip16(o[0] * 2);
        *out++ = clip16(o[1] * 2);
    }
}
static const ChipVTable sn_vt = { sn_destroy, sn_reset, sn_write, sn_render, NULL, NULL };

void *psg_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    if (t == CHIP_AY8910) {
        AyImpl *a = (AyImpl *)calloc(1, sizeof(*a));
        if (!a) return NULL;
        a->psg = PSG_new(clock, out_rate);
        if (!a->psg) { free(a); return NULL; }
        PSG_setVolumeMode(a->psg, 2);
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
