/*
 * IlaMED - VGM player (see vgmplay.h)
 * License: GPL-2.0-or-later
 */
#include "vgmplay.h"
#include <stdlib.h>
#include <string.h>

#define CHUNK 256

static void load_blocks(VgmPlayer *p)
{
    const VgmFile *v = p->v;
    uint32_t i, pcm_total = 0;
    /* pass 1: size of the YM2612 PCM bank */
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        const uint8_t *r;
        if (e->kind != VE_RAW || e->op != 0x67) continue;
        r = vgm_raw(v, e);
        if (r[2] == 0x00) pcm_total += rd_le32(r + 3) & 0x7fffffff;
    }
    if (pcm_total) p->pcm = (uint8_t *)malloc(pcm_total);
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        const uint8_t *r;
        uint32_t size, type;
        int inst;
        VgmChip vc = VC_NONE;
        ChipRomType rt = CHIPROM_MAIN;
        if (e->kind != VE_RAW || e->op != 0x67) continue;
        r = vgm_raw(v, e);
        type = r[2];
        size = rd_le32(r + 3);
        inst = (int)(size >> 31);
        size &= 0x7fffffff;
        if (type == 0x00) {
            if (p->pcm && p->pcm_len + size <= pcm_total) { memcpy(p->pcm + p->pcm_len, r + 7, size); p->pcm_len += size; }
            continue;
        }
        switch (type) {
        case 0x80: vc = VC_SEGAPCM; break;
        case 0x82: vc = VC_YM2610; rt = CHIPROM_ADPCM_A; break;
        case 0x83: vc = VC_YM2610; rt = CHIPROM_ADPCM_B; break;
        case 0x8B: vc = VC_OKIM6295; break;
        case 0x8F: vc = VC_QSOUND; break;
        default: break;
        }
        if (vc != VC_NONE && size >= 8 && p->chip[vc][inst].core)
            chip_write_rom(p->chip[vc][inst].core, rt, rd_le32(r + 7), rd_le32(r + 11), r + 15, size - 8);
    }
}

static void chip_setup(VgmPlayer *p, VgmChip c, int inst)
{
    ChipCore *core = p->chip[c][inst].core;
    if (!core) return;
    if (c == VC_SEGAPCM) chip_write(core, 1, 0, p->v->segapcm_intf);
    if (c == VC_OKIM6295) chip_write(core, 0, 0x0C, p->v->clkflag[c] & 1);
}

int vgmplay_open(VgmPlayer *p, const VgmFile *v, uint32_t out_rate)
{
    int c, i, n = 0;
    memset(p, 0, sizeof(*p));
    p->v = v;
    p->out_rate = out_rate;
    p->step = (uint32_t)(((uint64_t)44100 << 16) / out_rate);
    p->loops = -1;
    p->end_idx = v->nev;
    for (c = 0; c < VC_COUNT; c++) if (v->clock[c]) n += 1 + v->dual[c];
    for (c = 0; c < VC_COUNT; c++) {
        ChipType t;
        if (!v->clock[c]) continue;
        t = vgm_chip_type((VgmChip)c);
        if (t == CHIP_COUNT) { p->missing++; continue; }
        for (i = 0; i <= v->dual[c]; i++) {
            VgmPlayChip *pc = &p->chip[c][i];
            pc->core = chip_create(t, v->clock[c], out_rate);
            pc->st = (ChipStream *)malloc(sizeof(ChipStream));
            if (!pc->core || !pc->st) { vgmplay_close(p); return 0; }
            chip_stream_init(pc->st, pc->core, out_rate);
            /* several chips share the output: keep some headroom */
            pc->gain = n > 2 ? 128 : n == 2 ? 176 : 224;
            chip_setup(p, (VgmChip)c, i);
        }
    }
    load_blocks(p);
    return 1;
}

void vgmplay_close(VgmPlayer *p)
{
    int c, i;
    for (c = 0; c < VC_COUNT; c++)
        for (i = 0; i < 2; i++) {
            if (p->chip[c][i].core) chip_destroy(p->chip[c][i].core);
            free(p->chip[c][i].st);
        }
    free(p->pcm);
    memset(p, 0, sizeof(*p));
}

/* key-on filtering for muted channels on cores without a mute input */
static int filter_write(const VgmPlayChip *pc, const VgmEvent *e, uint32_t *val)
{
    uint32_t m = pc->mute;
    if (!m) return 1;
    switch (e->chip) {
    case VC_YM2612: case VC_YM2203: case VC_YM2608: case VC_YM2610:
        if (e->port == 0 && e->reg == 0x28) {
            int ch = (int)((*val & 3) + ((*val & 4) ? 3 : 0));
            if (m & (1u << ch)) *val &= 0x0F;
            return 1;
        }
        if (e->chip == VC_YM2612 && e->port == 0 && e->reg == 0x2A && (m & (1u << 5))) { *val = 0x80; return 1; }
        if (e->port == 0 && e->reg >= 8 && e->reg <= 10 && e->chip != VC_YM2612 && (m & (1u << (6 + e->reg - 8)))) { *val = 0; return 1; }
        if (e->chip == VC_YM2610 && e->port == 1 && e->reg == 0x00 && !(*val & 0x80)) {
            int k;
            for (k = 0; k < 6; k++) if (m & (1u << (9 + k))) *val &= ~(1u << k);
            return 1;
        }
        return 1;
    case VC_YM2151:
        if (e->reg == 0x08 && (m & (1u << (*val & 7)))) *val &= 7;
        return 1;
    case VC_YM3812: case VC_YM3526: case VC_Y8950: case VC_YMF262:
        if (e->reg >= 0xB0 && e->reg <= 0xB8 && e->ch >= 0 && (m & (1u << e->ch))) *val &= ~0x20u;
        return 1;
    default:
        return 1;   /* PSG / PCM cores mute through chip_set_mute */
    }
}

static void do_write(VgmPlayer *p, const VgmEvent *e)
{
    VgmPlayChip *pc = &p->chip[e->chip][e->inst & 1];
    uint32_t val = e->val;
    if (!pc->core || (e->flags & VEF_MUTED)) return;
    if (!filter_write(pc, e, &val)) return;
    switch (e->chip) {
    case VC_SN76489: chip_write(pc->core, e->port, 0, val); break;
    default: chip_write(pc->core, e->port, e->reg, val); break;
    }
}

static void do_raw(VgmPlayer *p, const VgmEvent *e, int replay)
{
    const uint8_t *r;
    if (e->op >= 0x80 && e->op <= 0x8F) {
        VgmPlayChip *pc = &p->chip[VC_YM2612][0];
        uint8_t s = p->pcm_pos < p->pcm_len ? p->pcm[p->pcm_pos] : 0x80;
        p->pcm_pos++;
        if (!replay && pc->core && !(e->flags & VEF_MUTED)) chip_write(pc->core, 0, 0x2A, (pc->mute & (1u << 5)) ? 0x80 : s);
        return;
    }
    if (e->op == 0xE0) {
        r = vgm_raw(p->v, e);
        p->pcm_pos = rd_le32(r + 1);
    }
}

static void do_event(VgmPlayer *p, const VgmEvent *e, int replay)
{
    if (e->kind == VE_WRITE) do_write(p, e);
    else if (e->kind == VE_RAW) do_raw(p, e, replay);
}

void vgmplay_seek(VgmPlayer *p, uint32_t time)
{
    const VgmFile *v = p->v;
    int c, i;
    for (c = 0; c < VC_COUNT; c++)
        for (i = 0; i < 2; i++)
            if (p->chip[c][i].core) { chip_reset(p->chip[c][i].core); chip_setup(p, (VgmChip)c, i); }
    p->pcm_pos = 0;
    p->idx = 0;
    while (p->idx < v->nev && v->ev[p->idx].time < time) do_event(p, &v->ev[p->idx++], 1);
    p->pos = (uint64_t)time << 16;
}

void vgmplay_start(VgmPlayer *p, uint32_t time, int loops)
{
    vgmplay_seek(p, time);
    p->loops = loops;
    p->playing = 1;
}

void vgmplay_stop(VgmPlayer *p)
{
    p->playing = 0;
}

void vgmplay_set_mute(VgmPlayer *p, VgmChip c, int inst, uint32_t mask)
{
    VgmPlayChip *pc;
    if (c >= VC_COUNT) return;
    pc = &p->chip[c][inst & 1];
    if (!pc->core) return;
    /* channels being muted now: key them off */
    if (mask & ~pc->mute) {
        uint32_t newm = mask & ~pc->mute;
        int ch;
        for (ch = 0; ch < 18; ch++) {
            if (!(newm & (1u << ch))) continue;
            switch (c) {
            case VC_YM2612: case VC_YM2203: case VC_YM2608: case VC_YM2610:
                if (ch < 6) chip_write(pc->core, 0, 0x28, (uint32_t)((ch % 3) | (ch >= 3 ? 4 : 0)));
                break;
            case VC_YM2151: if (ch < 8) chip_write(pc->core, 0, 0x08, (uint32_t)ch); break;
            default: break;
            }
        }
    }
    pc->mute = mask;
    chip_set_mute(pc->core, mask);
}

uint32_t vgmplay_time(const VgmPlayer *p)
{
    return (uint32_t)(p->pos >> 16);
}

void vgmplay_mix(void *ud, int32_t *acc, uint32_t frames)
{
    VgmPlayer *p = (VgmPlayer *)ud;
    const VgmFile *v = p->v;
    while (frames && p->playing) {
        uint32_t n = frames, now = (uint32_t)(p->pos >> 16);
        int c, i;
        while (p->idx < p->end_idx && v->ev[p->idx].time <= now) do_event(p, &v->ev[p->idx++], 0);
        if (p->idx >= p->end_idx) {
            /* end of the stream or of the played range */
            uint32_t back = (uint32_t)-1;
            if (p->loop_range) back = p->start_idx;
            else if (p->end_idx == v->nev && v->loop_ev >= 0 && (uint32_t)v->loop_ev < v->nev && p->loops != 0) back = (uint32_t)v->loop_ev;
            if (back == (uint32_t)-1) {
                /* let the last wait run out, then stop */
                if (now >= (p->end_idx < v->nev ? v->ev[p->end_idx].time : v->total_samples)) { p->playing = 0; break; }
            } else if (now >= (p->end_idx < v->nev ? v->ev[p->end_idx].time : v->total_samples)) {
                if (p->loops > 0) p->loops--;
                if (p->loop_range) vgmplay_seek(p, v->ev[back].time);
                else { p->idx = back; p->pos = ((uint64_t)v->ev[back].time << 16) | (p->pos & 0xffff); }
                continue;
            }
        }
        {
            uint32_t next = p->idx < p->end_idx ? v->ev[p->idx].time
                          : (p->end_idx < v->nev ? v->ev[p->end_idx].time : v->total_samples);
            uint64_t target = (uint64_t)next << 16;
            if (target > p->pos) {
                uint64_t need = (target - p->pos + p->step - 1) / p->step;
                if (need < n) n = (uint32_t)need;
            } else n = 1;
        }
        if (n > CHUNK) n = CHUNK;
        for (c = 0; c < VC_COUNT; c++)
            for (i = 0; i < 2; i++) {
                VgmPlayChip *pc = &p->chip[c][i];
                if (!pc->core) continue;
                pc->st->gain = pc->gain;
                chip_stream_mix(pc->st, acc, n);
            }
        acc += n * 2;
        frames -= n;
        p->pos += (uint64_t)n * p->step;
    }
}

void vgmplay_render(VgmPlayer *p, int16_t *out, uint32_t frames)
{
    int32_t acc[CHUNK * 2];
    while (frames) {
        uint32_t n = frames > CHUNK ? CHUNK : frames, k;
        memset(acc, 0, sizeof(acc));
        vgmplay_mix(p, acc, n);
        for (k = 0; k < n * 2; k++) out[k] = clip16(acc[k]);
        out += n * 2;
        frames -= n;
    }
}
