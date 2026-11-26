/*
 * IlaMED - PCM / ADPCM chips, written from public hardware descriptions
 * and the VGM specification.
 *
 *  OKI MSM6295 (VGM 0xB8 aa dd -> chip_write(0, aa, dd))
 *    reg 0x00 : command port, 0x0C : pin7 (rate select), 0x08-0x0B clock
 *    rate = clock / (pin7 ? 132 : 165)
 *  SegaPCM    (VGM 0xC0 aaaa dd -> chip_write(0, aaaa, dd))
 *    chip_write(1, 0, intf) sets the bank interface register (VGM header)
 *    rate = clock / 128
 *  QSound HLE (VGM 0xC4 mm ll rr -> chip_write(0, rr, mmll))
 *    rate = clock / 166
 *
 * License: GPL-2.0-or-later
 */
#include "chip.h"
#include <stdlib.h>
#include <string.h>

/* ================= OKI MSM6295 ================= */
static const int16_t oki_steps[49] = {
    16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449,
    494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552
};
static const int8_t oki_idx_adj[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
/* attenuation 0..-24 dB in ~3 dB steps, x32 */
static const uint8_t oki_vol[16] = { 32, 22, 16, 11, 8, 6, 4, 3, 2, 0, 0, 0, 0, 0, 0, 0 };

typedef struct {
    int      playing;
    uint32_t addr, end;   /* nibble addresses */
    int32_t  signal;
    int      step;
    int      vol;
} OkiVoice;

typedef struct {
    ChipRom  rom;
    OkiVoice v[4];
    int      cmd;         /* pending phrase (-1 none) */
    uint32_t clock;
    int      pin7;
    uint32_t mute;
} OkiImpl;

/* Shared OKI/Dialogic ADPCM nibble decoder (also used by the Chip Lab codec) */
int16_t ila_oki_decode_nibble(int32_t *signal, int *step, int nib)
{
    int ss = oki_steps[*step];
    int diff = ss >> 3;
    if (nib & 1) diff += ss >> 2;
    if (nib & 2) diff += ss >> 1;
    if (nib & 4) diff += ss;
    if (nib & 8) diff = -diff;
    *signal += diff;
    if (*signal > 2047) *signal = 2047;
    if (*signal < -2048) *signal = -2048;
    *step += oki_idx_adj[nib & 7];
    if (*step < 0) *step = 0;
    if (*step > 48) *step = 48;
    return (int16_t)*signal;
}

int ila_oki_encode_nibble(int32_t *signal, int *step, int16_t sample12)
{
    int ss = oki_steps[*step];
    int diff = sample12 - *signal;
    int nib = 0;
    if (diff < 0) { nib = 8; diff = -diff; }
    if (diff >= ss) { nib |= 4; diff -= ss; }
    if (diff >= ss >> 1) { nib |= 2; diff -= ss >> 1; }
    if (diff >= ss >> 2) { nib |= 1; }
    ila_oki_decode_nibble(signal, step, nib); /* keep decoder state in sync */
    return nib;
}

static void oki_reset(void *p)
{
    OkiImpl *o = (OkiImpl *)p;
    memset(o->v, 0, sizeof(o->v));
    o->cmd = -1;
}
static void oki_command(OkiImpl *o, uint8_t d)
{
    int i;
    if (o->cmd >= 0) {
        uint32_t base = (uint32_t)o->cmd * 8;
        uint32_t start = ((chiprom_rd(&o->rom, base) << 16) | (chiprom_rd(&o->rom, base + 1) << 8) | chiprom_rd(&o->rom, base + 2)) & 0x3ffff;
        uint32_t end = ((chiprom_rd(&o->rom, base + 3) << 16) | (chiprom_rd(&o->rom, base + 4) << 8) | chiprom_rd(&o->rom, base + 5)) & 0x3ffff;
        for (i = 0; i < 4; i++) {
            if ((d >> (4 + i)) & 1) {
                OkiVoice *v = &o->v[i];
                if (!v->playing && start < end) {
                    v->playing = 1;
                    v->addr = start * 2;
                    v->end = (end + 1) * 2;
                    v->signal = 0; v->step = 0;
                    v->vol = oki_vol[d & 15];
                }
            }
        }
        o->cmd = -1;
    } else if (d & 0x80) {
        o->cmd = d & 0x7f;
    } else {
        for (i = 0; i < 4; i++)
            if ((d >> (3 + i)) & 1) o->v[i].playing = 0;
    }
}
static void oki_write(void *p, int port, uint32_t reg, uint32_t val)
{
    OkiImpl *o = (OkiImpl *)p;
    (void)port;
    switch (reg) {
    case 0x00: oki_command(o, (uint8_t)val); break;
    case 0x08: o->clock = (o->clock & 0xffffff00) | val; break;
    case 0x09: o->clock = (o->clock & 0xffff00ff) | (val << 8); break;
    case 0x0A: o->clock = (o->clock & 0xff00ffff) | (val << 16); break;
    case 0x0B: o->clock = (o->clock & 0x00ffffff) | (val << 24); break;
    case 0x0C: o->pin7 = val & 1; break;
    }
}
static void oki_render(void *p, int16_t *out, uint32_t frames)
{
    OkiImpl *o = (OkiImpl *)p;
    while (frames--) {
        int32_t m = 0;
        int i;
        for (i = 0; i < 4; i++) {
            OkiVoice *v = &o->v[i];
            if (!v->playing) continue;
            {
                uint8_t b = chiprom_rd(&o->rom, v->addr >> 1);
                int nib = (v->addr & 1) ? (b & 15) : (b >> 4);
                int16_t s = ila_oki_decode_nibble(&v->signal, &v->step, nib);
                if (!((o->mute >> i) & 1)) m += s * v->vol;
            }
            if (++v->addr >= v->end) v->playing = 0;
        }
        m >>= 2;
        *out++ = clip16(m); *out++ = clip16(m);
    }
}
static void oki_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((OkiImpl *)p)->rom, rs, st, d, l);
}
static void oki_mute(void *p, uint32_t m) { ((OkiImpl *)p)->mute = m; }
static void oki_destroy(void *p) { chiprom_free(&((OkiImpl *)p)->rom); free(p); }
static const ChipVTable oki_vt = { oki_destroy, oki_reset, oki_write, oki_render, oki_rom, oki_mute };

/* ================= SegaPCM ================= */
typedef struct {
    ChipRom  rom;
    uint8_t  ram[0x100];
    uint8_t  low[16];
    int      bankshift;
    int      bankmask;
    uint32_t mute;
    int32_t  acc[256 * 2];   /* render scratch: no allocation while rendering */
} SpcmImpl;

static void spcm_set_intf(SpcmImpl *s, uint32_t intf)
{
    int mask;
    s->bankshift = intf & 0xff;
    if (!s->bankshift) s->bankshift = 12;
    mask = (int)(intf >> 16);
    if (!mask) mask = 0x70;
    s->bankmask = mask;
}
static void spcm_reset(void *p)
{
    SpcmImpl *s = (SpcmImpl *)p;
    memset(s->ram, 0xff, sizeof(s->ram));
    memset(s->low, 0, sizeof(s->low));
}
static void spcm_write(void *p, int port, uint32_t reg, uint32_t val)
{
    SpcmImpl *s = (SpcmImpl *)p;
    if (port == 1) { spcm_set_intf(s, val); return; }
    s->ram[reg & 0xff] = (uint8_t)val;
}
static void spcm_render_part(SpcmImpl *s, int16_t *out, uint32_t frames)
{
    uint32_t f;
    int32_t *acc = s->acc;
    int ch;
    memset(acc, 0, frames * 2 * sizeof(int32_t));
    for (ch = 0; ch < 16; ch++) {
        uint8_t *r = s->ram + ch * 8;
        if (!(r[0x86] & 1) && !((s->mute >> ch) & 1)) {
            uint32_t bank = (uint32_t)(r[0x86] & s->bankmask) << s->bankshift;
            uint32_t addr = ((uint32_t)r[0x85] << 16) | ((uint32_t)r[0x84] << 8) | s->low[ch];
            uint32_t loop = ((uint32_t)r[0x05] << 16) | ((uint32_t)r[0x04] << 8);
            uint32_t end = (uint32_t)r[6] + 1;
            for (f = 0; f < frames; f++) {
                int v;
                if ((addr >> 16) == end) {
                    if (r[0x86] & 2) { r[0x86] |= 1; break; }
                    addr = loop;
                }
                v = (int)chiprom_rd(&s->rom, bank + (addr >> 8)) - 0x80;
                acc[f * 2] += v * (r[2] & 0x7f);
                acc[f * 2 + 1] += v * (r[3] & 0x7f);
                addr = (addr + r[7]) & 0xffffff;
            }
            r[0x84] = (uint8_t)(addr >> 8);
            r[0x85] = (uint8_t)(addr >> 16);
            s->low[ch] = (r[0x86] & 1) ? 0 : (uint8_t)addr;
        }
    }
    for (f = 0; f < frames * 2; f++) out[f] = clip16(acc[f] >> 1);
}
static void spcm_render(void *p, int16_t *out, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames > 256 ? 256 : frames;
        spcm_render_part((SpcmImpl *)p, out, n);
        out += n * 2;
        frames -= n;
    }
}
static void spcm_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((SpcmImpl *)p)->rom, rs, st, d, l);
}
static void spcm_mute(void *p, uint32_t m) { ((SpcmImpl *)p)->mute = m; }
static void spcm_destroy(void *p) { chiprom_free(&((SpcmImpl *)p)->rom); free(p); }
static const ChipVTable spcm_vt = { spcm_destroy, spcm_reset, spcm_write, spcm_render, spcm_rom, spcm_mute };

/* ================= QSound (HLE) ================= */
typedef struct {
    uint32_t bank;
    uint16_t addr, loop, end;
    uint16_t freq, vol;
    uint32_t offset;   /* 12-bit fraction accumulator */
    int      key;
    int      lvol, rvol;
    int8_t   last;
} QsVoice;

typedef struct {
    ChipRom rom;
    QsVoice v[16];
    int     pan_table[33];
    uint32_t mute;
} QsImpl;

static void qs_reset(void *p)
{
    QsImpl *q = (QsImpl *)p;
    int i;
    memset(q->v, 0, sizeof(q->v));
    for (i = 0; i < 16; i++) { q->v[i].lvol = q->v[i].rvol = q->pan_table[16]; }
}
static void qs_write(void *p, int port, uint32_t reg, uint32_t val)
{
    QsImpl *q = (QsImpl *)p;
    (void)port;
    val &= 0xffff;
    if (reg < 0x80) {
        int ch = (int)(reg >> 3);
        QsVoice *v = &q->v[ch];
        switch (reg & 7) {
        case 0: q->v[(ch + 1) & 15].bank = (val & 0x7f) << 16; break;
        case 1: v->addr = (uint16_t)val; break;
        case 2: v->freq = (uint16_t)val; if (!val) v->key = 0; break;
        case 3: /* key on: restart */ v->key = 1; v->offset = 0; break;
        case 4: v->loop = (uint16_t)val; break;
        case 5: v->end = (uint16_t)val; break;
        case 6:
            if (!val) v->key = 0;
            else if (!v->key) { v->key = 1; v->offset = 0; v->last = 0; }
            v->vol = (uint16_t)val;
            break;
        }
    } else if (reg < 0x90) {
        int ch = (int)(reg - 0x80);
        int pd = (int)((val - 0x10) & 0x3f);
        if (pd > 32) pd = 32;
        q->v[ch].rvol = q->pan_table[pd];
        q->v[ch].lvol = q->pan_table[32 - pd];
    }
}
static void qs_render(void *p, int16_t *out, uint32_t frames)
{
    QsImpl *q = (QsImpl *)p;
    while (frames--) {
        int32_t l = 0, r = 0;
        int i;
        for (i = 0; i < 16; i++) {
            QsVoice *v = &q->v[i];
            uint32_t adv;
            if (!v->key) continue;
            v->offset += v->freq;
            adv = v->offset >> 12;
            v->offset &= 0xfff;
            if (adv) {
                uint32_t a = v->addr + adv;
                if (v->freq && a >= v->end) {
                    if (v->loop) a = (a - v->loop) & 0xffff;
                    else { a = v->end ? v->end - 1u : 0; v->key = 0; }
                }
                v->addr = (uint16_t)a;
                v->last = (int8_t)chiprom_rd(&q->rom, v->bank + v->addr);
            }
            if (!((q->mute >> i) & 1)) {
                /* as MAME's HLE: (sample << 8) * volume >> 14 */
                int32_t s = (v->last * (int32_t)v->vol) >> 6;
                l += (s * v->lvol) >> 8;
                r += (s * v->rvol) >> 8;
            }
        }
        *out++ = clip16(l); *out++ = clip16(r);
    }
}
static void qs_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((QsImpl *)p)->rom, rs, st, d, l);
}
static void qs_mute(void *p, uint32_t m) { ((QsImpl *)p)->mute = m; }
static void qs_destroy(void *p) { chiprom_free(&((QsImpl *)p)->rom); free(p); }
static const ChipVTable qs_vt = { qs_destroy, qs_reset, qs_write, qs_render, qs_rom, qs_mute };

/* integer sqrt for the constant-power pan table */
static int isqrt(uint32_t n)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > n) b >>= 2;
    while (b) {
        if (n >= r + b) { n -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return (int)r;
}

void *pcm_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    (void)out_rate;
    switch (t) {
    case CHIP_OKIM6295: {
        OkiImpl *o = (OkiImpl *)calloc(1, sizeof(*o));
        if (!o) return NULL;
        /* VGM: bit 31 of the clock = pin7 state */
        o->pin7 = (clock >> 31) & 1;
        o->clock = clock & 0x7fffffff;
        oki_reset(o);
        *rate = o->clock / (o->pin7 ? 132 : 165);
        *vt = &oki_vt;
        return o;
    }
    case CHIP_SEGAPCM: {
        SpcmImpl *s = (SpcmImpl *)calloc(1, sizeof(*s));
        if (!s) return NULL;
        spcm_set_intf(s, 0);
        spcm_reset(s);
        *rate = clock / 128;
        *vt = &spcm_vt;
        return s;
    }
    case CHIP_QSOUND: {
        QsImpl *q = (QsImpl *)calloc(1, sizeof(*q));
        int i;
        if (!q) return NULL;
        for (i = 0; i <= 32; i++) q->pan_table[i] = isqrt((uint32_t)i * 65536u / 32u); /* 256*sqrt(i/32) */
        qs_reset(q);
        *rate = clock / 166;
        *vt = &qs_vt;
        return q;
    }
    default: return NULL;
    }
}
