/* IlaMED - chip dispatch, info table, resampler. License: GPL-2.0-or-later */
#include "chip.h"
#include <stdlib.h>
#include <string.h>

static const ChipInfo g_info[CHIP_COUNT] = {
    { CHIP_YM2151,    CHIPFAM_FM,   "YM2151",   "OPM 8ch 4-op FM",              3579545,  8 },
    { CHIP_YM2612,    CHIPFAM_FM,   "YM2612",   "OPN2 6ch 4-op FM + DAC",       7670453,  6 },
    { CHIP_YM2203,    CHIPFAM_FM,   "YM2203",   "OPN 3ch FM + 3ch SSG",         3000000,  6 },
    { CHIP_YM2610,    CHIPFAM_FM,   "YM2610",   "OPNB FM + SSG + ADPCM-A/B",    8000000, 14 },
    { CHIP_YM3812,    CHIPFAM_FM,   "YM3812",   "OPL2 9ch 2-op FM",             3579545,  9 },
    { CHIP_AY8910,    CHIPFAM_PSG,  "AY-3-8910","PSG 3 tone + noise + env",     1789773,  3 },
    { CHIP_SN76489,   CHIPFAM_PSG,  "SN76489",  "DCSG 3 tone + noise",          3579545,  4 },
    { CHIP_NAMCO_WSG, CHIPFAM_WAVE, "NamcoWSG", "Namco 8-voice wavetable",        96000,  8 },
    { CHIP_K051649,   CHIPFAM_WAVE, "K051649",  "Konami SCC 5-voice wavetable", 1789773,  5 },
    { CHIP_OKIM6295,  CHIPFAM_PCM,  "MSM6295",  "OKI 4-voice ADPCM",            1056000,  4 },
    { CHIP_SEGAPCM,   CHIPFAM_PCM,  "SegaPCM",  "Sega 16-voice 8-bit PCM",     15625000, 16 },
    { CHIP_QSOUND,    CHIPFAM_PCM,  "QSound",   "Capcom QSound 16-voice PCM",   4000000, 16 },
    { CHIP_SID,       CHIPFAM_SID,  "SID",      "MOS 6581/8580 3 voices + filter", 985248, 3 },
    { CHIP_K007232,   CHIPFAM_PCM,  "K007232",  "Konami 2-voice 7-bit PCM",     3579545,  2 },
};

const ChipInfo *chip_info(ChipType t) { return (unsigned)t < CHIP_COUNT ? &g_info[t] : NULL; }

const ChipInfo *chip_info_by_name(const char *name)
{
    int i;
    for (i = 0; i < CHIP_COUNT; i++)
        if (!strcmp(g_info[i].name, name)) return &g_info[i];
    return NULL;
}

ChipCore *chip_create(ChipType t, uint32_t clock, uint32_t out_rate)
{
    ChipCore *c;
    static const ChipInfo opna = { CHIP_CORE_YM2608, CHIPFAM_FM, "YM2608", "OPNA", 7987200, 9 };
    static const ChipInfo opl3 = { CHIP_CORE_YMF262, CHIPFAM_FM, "YMF262", "OPL3", 14318180, 18 };
    static const ChipInfo opla = { CHIP_CORE_Y8950, CHIPFAM_FM, "Y8950", "MSX-Audio", 3579545, 9 };
    static const ChipInfo opll = { CHIP_CORE_YM2413, CHIPFAM_FM, "YM2413", "OPLL", 3579545, 9 };
    static const ChipInfo bank = { CHIP_CORE_OPL3BANK, CHIPFAM_FM, "YMF262", "OPL3 bank", 14318180, 9 };
    static const ChipInfo opl4 = { CHIP_CORE_YMF278B, CHIPFAM_FM, "YMF278B", "OPL4", 33868800, 42 };
    static const ChipInfo dmg = { CHIP_CORE_GAMEBOY, CHIPFAM_PSG, "GameBoy", "Game Boy APU: 2 pulses, wave, noise", 4194304, 4 };
    static const ChipInfo nes = { CHIP_CORE_NES, CHIPFAM_PSG, "NES APU", "2A03: 2 pulse, triangle, noise, DMC (+ FDS wave)", 1789773, 6 };
    static const ChipInfo huc = { CHIP_CORE_HUC6280, CHIPFAM_WAVE, "HuC6280", "PC Engine PSG", 3579545, 6 };
    static const ChipInfo m58 = { CHIP_CORE_OKIM6258, CHIPFAM_PCM, "OKIM6258", "OKI 1-voice 4-bit ADPCM", 8000000, 1 };
    static const ChipInfo n52 = { CHIP_CORE_NAMCO52XX, CHIPFAM_PCM, "Namco52XX", "Namco 52XX speech samples", 1536000, 1 };
    static const ChipInfo n54 = { CHIP_CORE_NAMCO54XX, CHIPFAM_PCM, "Namco54XX", "Namco 54XX noise (recorded)", 1536000, 3 };
    static const ChipInfo c140 = { CHIP_CORE_C140, CHIPFAM_PCM, "C140", "Namco C140: 24 PCM voices", 12288000, 24 };
    const ChipInfo *ci = t == CHIP_CORE_YM2608 ? &opna : t == CHIP_CORE_YMF262 ? &opl3 : t == CHIP_CORE_Y8950 ? &opla :
                         t == CHIP_CORE_OPL3BANK ? &bank : t == CHIP_CORE_YM2413 ? &opll : t == CHIP_CORE_YMF278B ? &opl4 :
                         t == CHIP_CORE_GAMEBOY ? &dmg : t == CHIP_CORE_NES ? &nes : t == CHIP_CORE_HUC6280 ? &huc :
                         t == CHIP_CORE_OKIM6258 ? &m58 :
                         t == CHIP_CORE_NAMCO52XX ? &n52 : t == CHIP_CORE_NAMCO54XX ? &n54 : t == CHIP_CORE_C140 ? &c140 : chip_info(t);
    if (t == CHIP_CORE_NES) {           /* its own create (not a PSG of chip_psg.c) */
        c = (ChipCore *)calloc(1, sizeof(*c));
        if (!c) return NULL;
        if (!(clock & 0x3fffffff)) clock |= nes.def_clock;
        c->type = t; c->clock = clock;
        c->impl = nes_create(clock, out_rate ? out_rate : 44100, &c->rate, &c->vt);
        if (!c->impl) { free(c); return NULL; }
        return c;
    }
    if (!ci) return NULL;
    c = (ChipCore *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (!(clock & 0x3fffffff)) clock |= ci->def_clock;
    if (!out_rate) out_rate = 44100;
    c->type = t;
    c->clock = clock;
    if (t == CHIP_CORE_GAMEBOY) c->impl = gb_create(clock, out_rate, &c->rate, &c->vt);
    else if (t == CHIP_CORE_HUC6280) c->impl = huc6280_create(clock, out_rate, &c->rate, &c->vt);
    else switch (ci->family) {
    case CHIPFAM_SID:  c->impl = sid_create(clock, out_rate, &c->rate, &c->vt); break;
    case CHIPFAM_FM:   c->impl = ymfm_create(t, clock, &c->rate, &c->vt); break;
    case CHIPFAM_PSG:  c->impl = psg_create(t, clock, out_rate, &c->rate, &c->vt); break;
    case CHIPFAM_WAVE: c->impl = wave_create(t, clock, out_rate, &c->rate, &c->vt); break;
    case CHIPFAM_PCM:  c->impl = pcm_create(t, clock, out_rate, &c->rate, &c->vt); break;
    }
    if (!c->impl) { free(c); return NULL; }
    return c;
}

void chip_destroy(ChipCore *c) { if (c) { c->vt->destroy(c->impl); free(c); } }
void chip_reset(ChipCore *c) { c->vt->reset(c->impl); }
void chip_write(ChipCore *c, int port, uint32_t reg, uint32_t val) { c->vt->write(c->impl, port, reg, val); }
void chip_render(ChipCore *c, int16_t *out, uint32_t frames) { c->vt->render(c->impl, out, frames); }
uint32_t chip_rate(const ChipCore *c) { return c->rate; }
ChipType chip_type(const ChipCore *c) { return c->type; }
void chip_write_rom(ChipCore *c, ChipRomType rt, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len)
{
    if (c->vt->write_rom) c->vt->write_rom(c->impl, rt, rom_size, start, data, len);
}
void chip_set_mute(ChipCore *c, uint32_t mask) { if (c->vt->set_mute) c->vt->set_mute(c->impl, mask); }
void chip_set_part_gain(ChipCore *c, int part, int gain) { if (c && c->vt->set_part_gain) c->vt->set_part_gain(c->impl, part, gain); }

/* ---- ROM helper ---- */
void chiprom_write(ChipRom *r, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len)
{
    uint32_t need = start + len;
    if (rom_size > need) need = rom_size;
    if (need > r->size) {
        uint8_t *n = (uint8_t *)realloc(r->data, need);
        if (!n) return;
        memset(n + r->size, 0xff, need - r->size);
        r->data = n; r->size = need;
    }
    if (len) memcpy(r->data + start, data, len);
}
void chiprom_free(ChipRom *r) { free(r->data); r->data = NULL; r->size = 0; }

/* ---- linear resampler ---- */
void chip_stream_init(ChipStream *s, ChipCore *core, uint32_t out_rate)
{
    memset(s, 0, sizeof(*s));
    s->core = core;
    s->in_rate = chip_rate(core);
    s->out_rate = out_rate;
    s->step = (uint32_t)(((uint64_t)s->in_rate << 16) / out_rate);
    s->frac = 0x10000; /* force fetch on first frame */
    s->gain = 256;
}

#define CS_CHUNK 256
void chip_stream_mix(ChipStream *s, int32_t *acc, uint32_t frames)
{
    int16_t *tmp = s->tmp;
    uint32_t i;
    if (s->in_rate == s->out_rate) {
        while (frames) {
            uint32_t n = frames > CS_CHUNK ? CS_CHUNK : frames;
            chip_render(s->core, tmp, n);
            for (i = 0; i < n * 2; i++) acc[i] += (tmp[i] * s->gain) >> 8;
            acc += n * 2; frames -= n;
        }
        return;
    }
    /* Generic path: pull exactly as many native frames as needed */
    while (frames) {
        uint32_t n = frames > CS_CHUNK / 2 ? CS_CHUNK / 2 : frames;
        /* native frames needed for n output frames */
        uint32_t need = (uint32_t)(((uint64_t)s->frac + (uint64_t)s->step * n) >> 16);
        uint32_t got = 0, k = 0;
        if (need > CS_CHUNK) { n = 1; need = (s->frac + s->step) >> 16; if (need > CS_CHUNK) need = CS_CHUNK; }
        if (need) chip_render(s->core, tmp, need);
        for (i = 0; i < n; i++) {
            int32_t l, r, f;
            s->frac += s->step;
            while (s->frac >= 0x10000 && got < need) {
                s->frac -= 0x10000;
                s->prev[0] = s->cur[0]; s->prev[1] = s->cur[1];
                s->cur[0] = tmp[got * 2]; s->cur[1] = tmp[got * 2 + 1];
                got++;
            }
            if (s->frac >= 0x10000) s->frac &= 0xffff;
            f = (int32_t)(s->frac >> 1);  /* 0..32767 */
            l = s->prev[0] + (((s->cur[0] - s->prev[0]) * f) >> 15);
            r = s->prev[1] + (((s->cur[1] - s->prev[1]) * f) >> 15);
            acc[k++] += (l * s->gain) >> 8;
            acc[k++] += (r * s->gain) >> 8;
        }
        acc += n * 2; frames -= n;
    }
}
