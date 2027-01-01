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
 *  Konami K007232 (VGM 0x41 aa dd -> chip_write(0, aa, dd); bit 7 of aa = 2nd chip)
 *    reg 0-5 voice A, 6-11 voice B: period lo, period hi / mode, start (17 bits, 3 bytes), key on
 *    0x1F: the board read register 'dd' (a read of 5 or 11 is a key on too)
 *    0x0D loop (bit 0 A, bit 1 B); 0x10-0x13 volume A left / right, B left / right; 0x14 / 0x15 bank of A / B
 *    (0x10 up are the boards' glue, as in VGM files). rate = clock / 128
 *    Behaviour from MAME's k007232.cpp and libvgm's (BSD-3-Clause; no code taken)
 *  OKI MSM6258 (VGM 0xB7 aa dd -> chip_write(0, aa, dd)): see its section
 *  Namco 52XX (IlaMED's command 0xD9 pp rr dd -> chip_write(pp, rr, dd); ROM: block 0xBE): a Fujitsu MB8843 whose
 *    program plays 4-bit samples from the board's ROMs. port 0 reg 0 = the command (n = 1-15 plays sample n, 0 does
 *    nothing). The ROM starts with a table: entry k = byte k (low) and byte k + 16 (high); sample n runs from entry
 *    n - 1 to entry n (to the end of the ROM if that is not past it), low nibble first, at clock / 384 (4000 Hz on
 *    both boards). The nibble drives a 4-bit DAC and the board's filter: Bosconian 80 Hz high-pass (Q 0.3) and
 *    2400 Hz low-pass (Q 0.9); clock bit 31 = Pole Position: 100 Hz / 1200 Hz (Q 0.3 / 0.8), inverted, its level
 *    as MAME puts it against Bosconian's. Found by recording MAME (its program runs the MCU) and matching the ROM; filters from MAME's
 *    galaga_a.cpp and polepos_a.cpp (values only, no code taken)
 *  Namco 54XX (command 0xDA; bank: block 0xBF): an MCU driving analog noise filters, nothing in a ROM: IlaMED
 *    plays the sounds tools/wsg cut from MAME's output. port 0 reg 0-2 = its sound types A, B, C: dd = n + 1 starts
 *    sound n of the bank, 0 stops. Bank: u16 count, u16 rate, count x (u32 first sample, u32 length), then signed
 *    16-bit little-endian samples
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
    uint8_t  nmk, bank[4];    /* NMK112 (registers 0x0E, 0x10-0x13) */
    uint32_t base;            /* register 0x0F << 18 */
} OkiImpl;
static uint8_t oki_rd(const OkiImpl *o, uint32_t off) { return chiprom_rd(&o->rom, ila_oki_map(off, o->nmk, o->base, o->bank)); }

/* the difference a nibble makes at a step: an eighth of the step, plus a quarter, a half and the whole step for
 * bits 0, 1 and 2, bit 3 the sign; the step then moves down one place or up 2, 4, 6, 8 (0..48) */
int ila_oki_diff(int *step, int nib)
{
    int ss = oki_steps[*step];
    int diff = ss >> 3;
    if (nib & 1) diff += ss >> 2;
    if (nib & 2) diff += ss >> 1;
    if (nib & 4) diff += ss;
    if (nib & 8) diff = -diff;
    *step += oki_idx_adj[nib & 7];
    if (*step < 0) *step = 0;
    if (*step > 48) *step = 48;
    return diff;
}

/* Shared OKI/Dialogic ADPCM nibble decoder (also used by the Chip Lab codec) */
int16_t ila_oki_decode_nibble(int32_t *signal, int *step, int nib)
{
    *signal += ila_oki_diff(step, nib);
    if (*signal > 2047) *signal = 2047;
    if (*signal < -2048) *signal = -2048;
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
    o->nmk = 0; o->base = 0; memset(o->bank, 0, sizeof(o->bank));
}
static void oki_command(OkiImpl *o, uint8_t d)
{
    int i;
    if (o->cmd >= 0) {
        uint32_t base = (uint32_t)o->cmd * 8;
        uint32_t start = (((uint32_t)oki_rd(o, base) << 16) | (oki_rd(o, base + 1) << 8) | oki_rd(o, base + 2)) & 0x3ffff;
        uint32_t end = (((uint32_t)oki_rd(o, base + 3) << 16) | (oki_rd(o, base + 4) << 8) | oki_rd(o, base + 5)) & 0x3ffff;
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
    case 0x0E: o->nmk = (uint8_t)val; break;
    case 0x0F: o->base = (val & 0xff) << 18; break;
    case 0x10: case 0x11: case 0x12: case 0x13: o->bank[reg & 3] = (uint8_t)val; break;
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
                uint8_t b = oki_rd(o, v->addr >> 1);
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
static const ChipVTable oki_vt = { oki_destroy, oki_reset, oki_write, oki_render, oki_rom, oki_mute, NULL };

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
static const ChipVTable spcm_vt = { spcm_destroy, spcm_reset, spcm_write, spcm_render, spcm_rom, spcm_mute, NULL };

/* ================= QSound (HLE) =================
 * Port of the DL-1425 high-level emulation by superctr and Valley Bell
 * (MAME qsoundhle.cpp, BSD-3-Clause): 16 PCM voices with 4.12 pitch,
 * echo, the "Q1" FIR filters and the dry/wet delay lines. The pan tables
 * and filter taps live in the DSP's internal ROM (dl-1425.bin, from
 * MAME's qsound.zip); without it a constant-power dry pan is used and
 * the filtered (3D) path is silent. */
#define QS_PAN_TAB      0x110
#define QS_ADPCM_TAB    0x9dc
#define QS_FILTER_TAB   0xd53
#define QS_PAN_DRY      0
#define QS_PAN_WET      98
#define QS_PAN_CH       196
#define QS_FILTER_SIZE  95
#define QS_DELAY_BASE   0x554
#define QS_DELAY_BASE2  0x53c
enum { QS_INIT1 = 0x288, QS_INIT2 = 0x61a, QS_REFRESH1 = 0x039, QS_REFRESH2 = 0x04f, QS_NORMAL1 = 0x314, QS_NORMAL2 = 0x6b2 };

static uint16_t *qs_dsp;     /* 4096 words, shared by all instances (NULL = fallback) */

int chip_qsound_set_dsp_rom(const uint8_t *d, uint32_t len)
{
    uint32_t i;
    if (!d || len < 0x2000) return 0;
    if (!qs_dsp) qs_dsp = (uint16_t *)malloc(0x1000 * sizeof(uint16_t));
    if (!qs_dsp) return 0;
    for (i = 0; i < 0x1000; i++) qs_dsp[i] = (uint16_t)(d[i * 2] | (d[i * 2 + 1] << 8));
    return 1;
}
int chip_qsound_has_dsp_rom(void) { return qs_dsp != NULL; }

static uint16_t qs_fallback[0x1000];   /* pan tables only, computed */
static int qs_fallback_ready;

static void qs_make_fallback(void)
{
    int i;
    /* dry pan: constant power, levels in the DSP's negative Q14 format */
    for (i = 0; i <= 32; i++) {
        double a = (double)i / 32.0 * 1.5707963;
        int16_t l = (int16_t)(-16384.0 * __builtin_cos(a) + 0.5), r = (int16_t)(-16384.0 * __builtin_sin(a) - 0.5);
        qs_fallback[QS_PAN_TAB + QS_PAN_DRY + i] = (uint16_t)l;
        qs_fallback[QS_PAN_TAB + QS_PAN_CH + QS_PAN_DRY + i] = (uint16_t)r;
        qs_fallback[QS_PAN_TAB + QS_PAN_DRY + 0x30 + i] = (uint16_t)l;
        qs_fallback[QS_PAN_TAB + QS_PAN_CH + QS_PAN_DRY + 0x30 + i] = (uint16_t)r;
    }
    /* ADPCM step table (Yamaha-style multipliers) */
    {
        static const int16_t st[16] = { 154, 154, 128, 102, 77, 58, 58, 58, 58, 58, 58, 58, 77, 102, 128, 154 };
        for (i = 0; i < 16; i++) qs_fallback[QS_ADPCM_TAB + i] = (uint16_t)st[i];
    }
    qs_fallback_ready = 1;
}

static inline uint16_t qs_rom_w(uint16_t a)
{
    return qs_dsp ? qs_dsp[a & 0xfff] : qs_fallback[a & 0xfff];
}

typedef struct { uint16_t bank; int16_t addr; uint16_t phase, rate; int16_t loop_len, end_addr, volume, echo; } QsVoice;
typedef struct { uint16_t start_addr, end_addr, bank; int16_t volume; uint16_t flag; int16_t cur_vol, step_size; uint16_t cur_addr; } QsAdpcm;
typedef struct { int tap_count, delay_pos; uint16_t table_pos; int16_t taps[95], delay_line[95]; } QsFir;
typedef struct { int16_t delay, volume, write_pos, read_pos, delay_line[51]; } QsDelay;
typedef struct { uint16_t end_pos; int16_t feedback, length, last_sample, delay_line[1024], delay_pos; } QsEcho;

typedef struct {
    ChipRom  rom;
    QsVoice  voice[16];
    QsAdpcm  adpcm[3];
    uint16_t voice_pan[19];
    int16_t  voice_output[19];
    QsEcho   echo;
    QsFir    filter[2], alt_filter[2];
    QsDelay  wet[2], dry[2];
    uint16_t state, next_state, delay_update;
    int      state_counter;
    int16_t  out[2];
    uint16_t *regmap[256];
    uint32_t mute;
} QsImpl;

static int16_t qs_sample(QsImpl *q, uint16_t bank, uint16_t addr)
{
    return (int16_t)(chiprom_rd(&q->rom, ((uint32_t)(bank & 0x7fff) << 16) | addr) << 8);
}

static void qs_init_regmap(QsImpl *q)
{
    int i;
    memset(q->regmap, 0, sizeof(q->regmap));
    for (i = 0; i < 16; i++) {
        q->regmap[(i << 3) + 0] = &q->voice[(i + 1) % 16].bank;
        q->regmap[(i << 3) + 1] = (uint16_t *)&q->voice[i].addr;
        q->regmap[(i << 3) + 2] = &q->voice[i].rate;
        q->regmap[(i << 3) + 3] = &q->voice[i].phase;
        q->regmap[(i << 3) + 4] = (uint16_t *)&q->voice[i].loop_len;
        q->regmap[(i << 3) + 5] = (uint16_t *)&q->voice[i].end_addr;
        q->regmap[(i << 3) + 6] = (uint16_t *)&q->voice[i].volume;
        q->regmap[i + 0x80] = &q->voice_pan[i];
        q->regmap[i + 0xba] = (uint16_t *)&q->voice[i].echo;
    }
    for (i = 0; i < 3; i++) {
        q->regmap[(i << 2) + 0xca] = &q->adpcm[i].start_addr;
        q->regmap[(i << 2) + 0xcb] = &q->adpcm[i].end_addr;
        q->regmap[(i << 2) + 0xcc] = &q->adpcm[i].bank;
        q->regmap[(i << 2) + 0xcd] = (uint16_t *)&q->adpcm[i].volume;
        q->regmap[i + 0xd6] = &q->adpcm[i].flag;
        q->regmap[i + 0x90] = &q->voice_pan[16 + i];
    }
    q->regmap[0x93] = (uint16_t *)&q->echo.feedback;
    q->regmap[0xd9] = &q->echo.end_pos;
    q->regmap[0xe2] = &q->delay_update;
    q->regmap[0xe3] = &q->next_state;
    for (i = 0; i < 2; i++) {
        q->regmap[(i << 1) + 0xda] = &q->filter[i].table_pos;
        q->regmap[(i << 1) + 0xde] = (uint16_t *)&q->wet[i].delay;
        q->regmap[(i << 1) + 0xe4] = (uint16_t *)&q->wet[i].volume;
        q->regmap[(i << 1) + 0xdb] = &q->alt_filter[i].table_pos;
        q->regmap[(i << 1) + 0xdf] = (uint16_t *)&q->dry[i].delay;
        q->regmap[(i << 1) + 0xe5] = (uint16_t *)&q->dry[i].volume;
    }
}

static void qs_state_init(QsImpl *q)
{
    int mode = q->state == QS_INIT2, i;
    if (q->state_counter >= 2) { q->state_counter = 0; q->state = q->next_state; return; }
    if (q->state_counter == 1) { q->state_counter++; return; }
    memset(q->voice, 0, sizeof(q->voice));
    memset(q->adpcm, 0, sizeof(q->adpcm));
    memset(q->filter, 0, sizeof(q->filter));
    memset(q->alt_filter, 0, sizeof(q->alt_filter));
    memset(q->wet, 0, sizeof(q->wet));
    memset(q->dry, 0, sizeof(q->dry));
    memset(&q->echo, 0, sizeof(q->echo));
    for (i = 0; i < 19; i++) { q->voice_pan[i] = QS_PAN_TAB + 0x10; q->voice_output[i] = 0; }
    for (i = 0; i < 16; i++) q->voice[i].bank = 0x8000;
    for (i = 0; i < 3; i++) q->adpcm[i].bank = 0x8000;
    if (mode == 0) {
        q->wet[0].delay = 0; q->dry[0].delay = 46; q->wet[1].delay = 0; q->dry[1].delay = 48;
        q->filter[0].table_pos = QS_FILTER_TAB + QS_FILTER_SIZE * 1;
        q->filter[1].table_pos = QS_FILTER_TAB + QS_FILTER_SIZE * 2;
        q->echo.end_pos = QS_DELAY_BASE + 6;
        q->next_state = QS_REFRESH1;
    } else {
        q->wet[0].delay = 1; q->dry[0].delay = 0; q->wet[1].delay = 0; q->dry[1].delay = 0;
        q->filter[0].table_pos = 0xf73; q->filter[1].table_pos = 0xfa4;
        q->alt_filter[0].table_pos = 0xf73; q->alt_filter[1].table_pos = 0xfa4;
        q->echo.end_pos = QS_DELAY_BASE2 + 6;
        q->next_state = QS_REFRESH2;
    }
    q->wet[0].volume = q->dry[0].volume = q->wet[1].volume = q->dry[1].volume = 0x3fff;
    q->delay_update = 1;
    q->state_counter = 1;
}

static void qs_refresh(QsImpl *q, int mode2)
{
    int ch, i;
    for (ch = 0; ch < 2; ch++) {
        q->filter[ch].delay_pos = 0;
        q->filter[ch].tap_count = mode2 ? 45 : 95;
        for (i = 0; i < q->filter[ch].tap_count; i++) q->filter[ch].taps[i] = (int16_t)qs_rom_w((uint16_t)(q->filter[ch].table_pos + i));
        if (mode2) {
            q->alt_filter[ch].delay_pos = 0;
            q->alt_filter[ch].tap_count = 44;
            for (i = 0; i < 44; i++) q->alt_filter[ch].taps[i] = (int16_t)qs_rom_w((uint16_t)(q->alt_filter[ch].table_pos + i));
        }
    }
    q->state = q->next_state = mode2 ? QS_NORMAL2 : QS_NORMAL1;
}

static int16_t qs_voice_update(QsImpl *q, QsVoice *v, int32_t *echo_out)
{
    int16_t output = (int16_t)((v->volume * qs_sample(q, v->bank, (uint16_t)v->addr)) >> 14);
    int32_t np;
    *echo_out += (output * v->echo) << 2;
    np = v->rate + (((int32_t)v->addr << 12) | (v->phase >> 4));
    if ((np >> 12) >= v->end_addr) np -= ((int32_t)v->loop_len << 12);
    if (np < -0x8000000) np = -0x8000000;
    if (np > 0x7FFFFFF) np = 0x7FFFFFF;
    v->addr = (int16_t)(np >> 12);
    v->phase = (uint16_t)((np << 4) & 0xffff);
    return output;
}

static int16_t qs_adpcm_update(QsImpl *q, QsAdpcm *a, int16_t curr, int nibble)
{
    int8_t step;
    int32_t delta;
    if (!nibble) {
        if (a->cur_addr == a->end_addr) a->cur_vol = 0;
        if (a->flag) { curr = 0; a->flag = 0; a->step_size = 10; a->cur_vol = a->volume; a->cur_addr = a->start_addr; }
        step = (int8_t)(qs_sample(q, a->bank, a->cur_addr) >> 8);
    } else step = (int8_t)(qs_sample(q, a->bank, a->cur_addr++) >> 4);
    step >>= 4;
    delta = ((1 + abs(step << 1)) * a->step_size) >> 1;
    if (step <= 0) delta = -delta;
    delta += curr;
    if (delta < -32768) delta = -32768;
    if (delta > 32767) delta = 32767;
    a->step_size = (int16_t)(((int16_t)qs_rom_w((uint16_t)(QS_ADPCM_TAB + 8 + step)) * a->step_size) >> 6);
    if (a->step_size < 1) a->step_size = 1;
    if (a->step_size > 2000) a->step_size = 2000;
    return (int16_t)((delta * a->cur_vol) >> 16);
}

static int16_t qs_echo_apply(QsEcho *e, int32_t input)
{
    int32_t old = e->delay_line[e->delay_pos], last = e->last_sample, ns;
    e->last_sample = (int16_t)old;
    old = (old + last) >> 1;
    ns = input + ((old * e->feedback) << 2);
    e->delay_line[e->delay_pos++] = (int16_t)(ns >> 16);
    if (e->delay_pos >= e->length) e->delay_pos = 0;
    return (int16_t)old;
}

static int32_t qs_fir_apply(QsFir *f, int16_t input)
{
    int32_t output = 0;
    int tap = 0;
    for (; tap < f->tap_count - 1; tap++) {
        output -= (f->taps[tap] * f->delay_line[f->delay_pos++]) << 2;
        if (f->delay_pos >= f->tap_count - 1) f->delay_pos = 0;
    }
    output -= (f->taps[tap] * input) << 2;
    f->delay_line[f->delay_pos++] = input;
    if (f->delay_pos >= f->tap_count - 1) f->delay_pos = 0;
    return output;
}

static int32_t qs_delay_apply(QsDelay *d, int32_t input)
{
    int32_t out;
    d->delay_line[d->write_pos++] = (int16_t)(input >> 16);
    if (d->write_pos >= 51) d->write_pos = 0;
    out = d->delay_line[d->read_pos++] * d->volume;
    if (d->read_pos >= 51) d->read_pos = 0;
    return out;
}

static void qs_delay_update(QsDelay *d)
{
    int16_t nr = (int16_t)((d->write_pos - d->delay) % 51);
    d->read_pos = nr < 0 ? (int16_t)(nr + 51) : nr;
}

static void qs_normal(QsImpl *q)
{
    int32_t echo_in = 0;
    int i, ch, av;
    int16_t echo_out;
    q->echo.length = (int16_t)(q->echo.end_pos - (q->state == QS_NORMAL2 ? QS_DELAY_BASE2 : QS_DELAY_BASE));
    if (q->echo.length < 0) q->echo.length = 0;
    if (q->echo.length > 1024) q->echo.length = 1024;
    for (i = 0; i < 16; i++) {
        int muted = (q->mute >> i) & 1;
        int32_t gone = 0;                       /* a muted voice must not be heard in the echo either */
        int16_t o = qs_voice_update(q, &q->voice[i], muted ? &gone : &echo_in);
        q->voice_output[i] = muted ? 0 : o;
    }
    av = q->state_counter % 3;
    q->voice_output[16 + av] = qs_adpcm_update(q, &q->adpcm[av], q->voice_output[16 + av], q->state_counter / 3);
    echo_out = qs_echo_apply(&q->echo, echo_in);
    for (ch = 0; ch < 2; ch++) {
        int32_t wet = ch == 1 ? (int32_t)echo_out << 14 : 0;
        int32_t dry = ch == 0 ? (int32_t)echo_out << 14 : 0;
        int32_t out;
        for (i = 0; i < 19; i++) {
            uint16_t pi = (uint16_t)(q->voice_pan[i] + ch * QS_PAN_CH);
            dry -= q->voice_output[i] * (int16_t)qs_rom_w((uint16_t)(pi + QS_PAN_DRY));
            wet -= q->voice_output[i] * (int16_t)qs_rom_w((uint16_t)(pi + QS_PAN_WET));
        }
        if (dry < -0x1fffffff) dry = -0x1fffffff;
        if (dry > 0x1fffffff) dry = 0x1fffffff;
        if (wet < -0x1fffffff) wet = -0x1fffffff;
        if (wet > 0x1fffffff) wet = 0x1fffffff;
        dry <<= 2; wet <<= 2;
        wet = qs_fir_apply(&q->filter[ch], (int16_t)(wet >> 16));
        if (q->state == QS_NORMAL2) dry = qs_fir_apply(&q->alt_filter[ch], (int16_t)(dry >> 16));
        out = qs_delay_apply(&q->wet[ch], wet) + qs_delay_apply(&q->dry[ch], dry);
        out = (out + 0x2000) & ~0x3fff;
        out >>= 14;
        q->out[ch] = (int16_t)(out < -0x7fff ? -0x7fff : out > 0x7fff ? 0x7fff : out);
        if (q->delay_update) { qs_delay_update(&q->wet[ch]); qs_delay_update(&q->dry[ch]); }
    }
    q->delay_update = 0;
    if (++q->state_counter > 5) { q->state_counter = 0; q->state = q->next_state; }
}

static void qs_update_sample(QsImpl *q)
{
    switch (q->state) {
    case QS_REFRESH1: qs_refresh(q, 0); break;
    case QS_REFRESH2: qs_refresh(q, 1); break;
    case QS_NORMAL1: case QS_NORMAL2: qs_normal(q); break;
    default: qs_state_init(q); break;     /* boot / init1 / init2 */
    }
}

static void qs_reset(void *p)
{
    QsImpl *q = (QsImpl *)p;
    q->out[0] = q->out[1] = 0;
    q->state = 0;            /* boot -> init */
    q->state_counter = 0;
    q->next_state = QS_INIT1;
    /* the boot code goes to INIT1 */
    q->state = QS_INIT1;
}
static void qs_write(void *p, int port, uint32_t reg, uint32_t val)
{
    QsImpl *q = (QsImpl *)p;
    uint16_t *dst;
    (void)port;
    dst = q->regmap[reg & 0xff];
    if (dst) *dst = (uint16_t)val;
}
static void qs_render(void *p, int16_t *out, uint32_t frames)
{
    QsImpl *q = (QsImpl *)p;
    while (frames--) {
        qs_update_sample(q);
        *out++ = q->out[0];
        *out++ = q->out[1];
    }
}
static void qs_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((QsImpl *)p)->rom, rs, st, d, l);
}
static void qs_mute(void *p, uint32_t m) { ((QsImpl *)p)->mute = m; }
static void qs_destroy(void *p) { chiprom_free(&((QsImpl *)p)->rom); free(p); }
static const ChipVTable qs_vt = { qs_destroy, qs_reset, qs_write, qs_render, qs_rom, qs_mute, NULL };

/* ================= Konami K007232 ================= */
typedef struct {
    uint32_t addr, frac;    /* address in the 128 KB bank; 32 per output sample, a byte every 'period' */
    int      playing;
} K7Voice;

typedef struct {
    ChipRom  rom;
    uint8_t  reg[0x20];
    K7Voice  v[2];
    uint32_t mute;
} K7Impl;

/* the period of the voice whose registers start at r: modes of the high byte's bits 4-5 */
uint32_t ila_k007232_period(const uint8_t *r)
{
    uint32_t step;
    switch ((r[1] >> 4) & 3) {
    case 1:  step = (256u - r[0]) << 4; break;
    case 2:  step = (16u - (r[1] & 15u)) << 8; break;
    default: step = ((r[1] & 15u) << 8) | r[0]; break;
    }
    return step < 4096 ? 4096 - step : 1;
}

static void k7_reset(void *p)
{
    K7Impl *k = (K7Impl *)p;
    memset(k->reg, 0, sizeof(k->reg));
    memset(k->v, 0, sizeof(k->v));
    k->reg[0x10] = k->reg[0x13] = 255;          /* A on the left, B on the right until the board says */
}

static void k7_write(void *p, int port, uint32_t reg, uint32_t val)
{
    K7Impl *k = (K7Impl *)p;
    int on;
    (void)port;
    if (reg >= 0x20) return;
    k->reg[reg] = (uint8_t)val;
    on = ila_k007232_keyon(reg, val);
    if (on >= 0) {
        const uint8_t *r = k->reg + on * 6;
        K7Voice *v = &k->v[on];
        v->addr = r[2] | ((uint32_t)r[3] << 8) | ((uint32_t)(r[4] & 1) << 16);
        v->frac = 0;
        v->playing = 1;
    }
}

static void k7_render(void *p, int16_t *out, uint32_t frames)
{
    K7Impl *k = (K7Impl *)p;
    uint32_t period[2], bank[2];
    int i;
    for (i = 0; i < 2; i++) {
        period[i] = ila_k007232_period(k->reg + i * 6);
        bank[i] = (uint32_t)k->reg[0x14 + i] << 17;
    }
    while (frames--) {
        int32_t l = 0, r = 0;
        for (i = 0; i < 2; i++) {
            K7Voice *v = &k->v[i];
            int s;
            if (!v->playing) continue;
            if (bank[i] + v->addr >= k->rom.size) { v->playing = 0; continue; }
            s = (k->rom.data[bank[i] + v->addr] & 0x7F) - 0x40;
            if (!((k->mute >> i) & 1)) {
                l += s * k->reg[0x10 + i * 2];
                r += s * k->reg[0x11 + i * 2];
            }
            v->frac += 32;
            while (v->frac >= period[i]) {
                v->frac -= period[i];
                /* the byte with the end mark (bit 7) has been played: loop to the start set now, or stop */
                if ((chiprom_rd(&k->rom, bank[i] + v->addr) & 0x80) || v->addr >= 0x1FFFF) {
                    const uint8_t *g = k->reg + i * 6;
                    if (!((k->reg[0x0D] >> i) & 1)) { v->playing = 0; break; }
                    v->addr = g[2] | ((uint32_t)g[3] << 8) | ((uint32_t)(g[4] & 1) << 16);
                } else v->addr++;
            }
        }
        *out++ = clip16(l); *out++ = clip16(r);
    }
}
static void k7_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((K7Impl *)p)->rom, rs, st, d, l);
}
static void k7_mute(void *p, uint32_t m) { ((K7Impl *)p)->mute = m; }
static void k7_destroy(void *p) { chiprom_free(&((K7Impl *)p)->rom); free(p); }
static const ChipVTable k7_vt = { k7_destroy, k7_reset, k7_write, k7_render, k7_rom, k7_mute, NULL };


/* ================= OKI MSM6258 ================= */
/* One ADPCM voice that the CPU feeds a byte at a time (low nibble first), at clock / divider nibbles a second;
 * reg 0 control (bit 0 stop, bit 1 play), 1 data, 2 pan (bit 0 right off, bit 1 left off: the X68000's PPI),
 * 8-0x0B the clock (little endian, taken at 0x0B), 0x0C the divider (VGM's own registers, as libvgm has them).
 * The decoder is the OKI one of the data sheet, 12 bits with a clamp; the chip's DAC has 10 (VGM flags bit 3: 12).
 * Behaviour from the MSM6258 data sheet and libvgm's okim6258.c (BSD-3-Clause, read only; no code taken). Unlike
 * that core the decoder does not decay towards zero by itself (XM6's choice), and a muted voice goes on decoding.
 * The bytes wait in a small queue, as on the board, where the DMA controller keeps the chip fed: a byte written a
 * little early or late is played in its place. With nothing to play the output holds, and every other byte's time
 * falls by 1/16 a sample. The output goes through a capacitor, as on the board: a 10 Hz high pass takes away the
 * level the decoder wanders to (the data sheet's decoder never comes back to 0 by itself). */
typedef struct {
    uint32_t clock, clock0, out_rate, vclk, acc;
    uint8_t  div, div0, bits10, pan, mute, playing;
    uint8_t  fifo[8], fhead, fcount, cur, shift, starve, clkbuf[4];
    int32_t  signal, prev, now, hx, hy;
    int      step;
} M58Impl;

/* the 10 Hz high pass at a rate, its pole in 1/32768 */
static int32_t m58_pole(uint32_t rate) { return 32768 - (int32_t)(2058870u / (rate ? rate : 1)); }

/* one sample through it; *y is kept in 1/256 (rounding it each time would leave a level of its own) */
static int32_t m58_hp(int32_t x, int32_t *px, int32_t *y, int32_t pole)
{
    int32_t o;
    *y = (x - *px) * 256 + (int32_t)(((int64_t)*y * pole + 16384) >> 15);
    *px = x;
    o = (*y + 128) >> 8;
    return o > 32767 ? 32767 : o < -32768 ? -32768 : o;
}

static void m58_retune(M58Impl *m) { m->vclk = ila_m58_rate(m->clock, m->div); }

static void m58_reset(void *p)
{
    M58Impl *m = (M58Impl *)p;
    m->clock = m->clock0; m->div = m->div0;
    m->clkbuf[0] = (uint8_t)m->clock; m->clkbuf[1] = (uint8_t)(m->clock >> 8);
    m->clkbuf[2] = (uint8_t)(m->clock >> 16); m->clkbuf[3] = (uint8_t)(m->clock >> 24);
    m->pan = 0; m->playing = 0; m->fhead = m->fcount = 0; m->cur = 0; m->shift = 0; m->starve = 0;
    m->signal = 0; m->step = 0; m->prev = m->now = 0; m->acc = 0; m->hx = m->hy = 0;
    m58_retune(m);
}

static void m58_write(void *p, int port, uint32_t reg, uint32_t val)
{
    M58Impl *m = (M58Impl *)p;
    if (port == 1) {                    /* the VGM header's flags: divider, output bits */
        m->div0 = m->div = (uint8_t)(val & 3);
        m->bits10 = !(val & 8);
        m58_retune(m);
        return;
    }
    switch (reg) {
    case 0x00:
        if (val & 1) m->playing = 0;
        else if (val & 2) {
            if (!m->playing) { m->playing = 1; m->signal = 0; m->fcount = 0; m->starve = 0; }
            m->step = 0; m->shift = 0;      /* every play command starts the step again */
        } else m->playing = 0;
        break;
    case 0x01:
        if (m->fcount < 8) { m->fifo[(m->fhead + m->fcount) & 7] = (uint8_t)val; m->fcount++; }
        else m->fifo[(m->fhead + 7) & 7] = (uint8_t)val;    /* full: the newest byte is replaced */
        break;
    case 0x02: m->pan = (uint8_t)val; break;
    case 0x08: case 0x09: case 0x0A: case 0x0B:
        m->clkbuf[reg - 8] = (uint8_t)val;
        if (reg == 0x0B) {
            uint32_t c = m->clkbuf[0] | ((uint32_t)m->clkbuf[1] << 8) | ((uint32_t)m->clkbuf[2] << 16) | ((uint32_t)m->clkbuf[3] << 24);
            if (c) { m->clock = c; m58_retune(m); }
        }
        break;
    case 0x0C: m->div = (uint8_t)(val & 3); m58_retune(m); break;
    default: break;                     /* 0x10-0x17 in some files: no register of the chip */
    }
}

/* the next sample of the chip (12 bits << 4) */
static int32_t m58_next(M58Impl *m)
{
    int32_t o;
    if (!m->playing) return 0;
    if (!m->shift) {
        if (m->fcount) { m->cur = m->fifo[m->fhead]; m->fhead = (uint8_t)((m->fhead + 1) & 7); m->fcount--; m->starve = 0; }
        else if (m->starve < 254) m->starve++;
    }
    if (!m->starve) {
        m->signal += ila_oki_diff(&m->step, (m->cur >> m->shift) & 15);
        if (m->signal > 2047) m->signal = 2047;
        if (m->signal < -2048) m->signal = -2048;
    } else if (!(m->starve & 1)) m->signal = m->signal * 15 / 16;
    m->shift ^= 4;
    o = m->bits10 ? (m->signal & ~3) : m->signal;
    return o * 16;
}

static void m58_render(void *p, int16_t *out, uint32_t frames)
{
    M58Impl *m = (M58Impl *)p;
    const int32_t pole = m58_pole(m->out_rate);
    while (frames--) {
        int32_t s;
        m->acc += m->vclk;
        while (m->acc >= m->out_rate) { m->acc -= m->out_rate; m->prev = m->now; m->now = m58_next(m); }
        /* between the last two samples of the chip, as the other cores' resampler does */
        s = m->prev + (((m->now - m->prev) * (int32_t)((m->acc << 8) / m->out_rate)) >> 8);
        s = m58_hp(s, &m->hx, &m->hy, pole);
        if (m->mute & 1) s = 0;
        *out++ = (m->pan & 2) ? 0 : (int16_t)s;
        *out++ = (m->pan & 1) ? 0 : (int16_t)s;
    }
}

void ila_m58_decode(const uint8_t *in, uint32_t n, int16_t *out, int bits10, uint32_t rate)
{
    int32_t sig = 0, hx = 0, hy = 0, pole = m58_pole(rate);
    int step = 0;
    uint32_t i, k;
    for (i = 0; i < n; i++)
        for (k = 0; k < 2; k++) {
            int32_t o;
            sig += ila_oki_diff(&step, (in[i] >> (k * 4)) & 15);
            if (sig > 2047) sig = 2047;
            if (sig < -2048) sig = -2048;
            o = (bits10 ? (sig & ~3) : sig) * 16;
            *out++ = (int16_t)m58_hp(o, &hx, &hy, pole);
        }
}

static void m58_mute(void *p, uint32_t m) { ((M58Impl *)p)->mute = (uint8_t)(m & 1); }
static void m58_destroy(void *p) { free(p); }
static const ChipVTable m58_vt = { m58_destroy, m58_reset, m58_write, m58_render, NULL, m58_mute, NULL };

/* ================= Namco 52XX ================= */
typedef struct { float b0, b1, b2, a1, a2, x1, x2, y1, y2; } Biquad;
typedef struct {
    ChipRom  rom;
    uint32_t pos, end;          /* nibble being played, and the end (pos >= end: idle) */
    uint32_t frac, step;        /* 16.16: nibbles per output sample */
    int      nib;               /* what the DAC holds */
    float    gain;
    Biquad   hp, lp;
    uint32_t mute;
} N52Impl;

/* tan(x) for 0 <= x < 1.2 (the filters' prewarp): its series, then one halving */
static double n52_tan(double x)
{
    double h = x / 2, h2 = h * h, t = h * (1 + h2 * (1.0 / 3 + h2 * (2.0 / 15 + h2 * (17.0 / 315 + h2 * 62.0 / 2835))));
    return 2 * t / (1 - t * t);
}
/* a second order high-pass or low-pass at f Hz, quality q, by the bilinear transform with prewarp */
static void n52_biquad(Biquad *b, int high, double f, double q, uint32_t rate)
{
    double k, n;
    if (f > rate * 0.45) f = rate * 0.45;
    k = n52_tan(3.14159265358979 * f / rate);
    n = 1 / (1 + k / q + k * k);
    memset(b, 0, sizeof(*b));
    b->b0 = (float)(high ? n : k * k * n);
    b->b1 = (float)(high ? -2 * n : 2 * k * k * n);
    b->b2 = b->b0;
    b->a1 = (float)(2 * (k * k - 1) * n);
    b->a2 = (float)((1 - k / q + k * k) * n);
}
static float n52_run(Biquad *b, float x)
{
    float y = b->b0 * x + b->b1 * b->x1 + b->b2 * b->x2 - b->a1 * b->y1 - b->a2 * b->y2;
    b->x2 = b->x1; b->x1 = x; b->y2 = b->y1; b->y1 = y;
    return y;
}
static uint32_t n52_entry(const ChipRom *r, int k) { return chiprom_rd(r, (uint32_t)k) | ((uint32_t)chiprom_rd(r, (uint32_t)k + 16) << 8); }

static void n52_reset(void *p)
{
    N52Impl *n = (N52Impl *)p;
    n->pos = n->end = 0; n->frac = 0; n->nib = 8;
    n->hp.x1 = n->hp.x2 = n->hp.y1 = n->hp.y2 = 0;
    n->lp.x1 = n->lp.x2 = n->lp.y1 = n->lp.y2 = 0;
}
static void n52_write(void *p, int port, uint32_t reg, uint32_t val)
{
    N52Impl *n = (N52Impl *)p;
    int c = (int)(val & 15);
    uint32_t a, b;
    if (port || reg || !c) return;
    a = n52_entry(&n->rom, c - 1);
    b = n52_entry(&n->rom, c);
    if (b <= a) b = n->rom.size;
    n->pos = a * 2; n->end = b * 2; n->frac = 0;
}
static void n52_render(void *p, int16_t *out, uint32_t frames)
{
    N52Impl *n = (N52Impl *)p;
    while (frames--) {
        float y;
        int16_t s;
        if (n->pos < n->end) {
            uint8_t b = chiprom_rd(&n->rom, n->pos >> 1);
            n->nib = (n->pos & 1) ? b >> 4 : b & 15;
            n->frac += n->step;
            n->pos += n->frac >> 16;
            n->frac &= 0xffff;
        }
        y = n52_run(&n->lp, n52_run(&n->hp, (float)(n->nib * 2 - 15)));
        s = (n->mute & 1) ? 0 : clip16((int32_t)(y * n->gain));
        *out++ = s; *out++ = s;
    }
}
static void n52_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((N52Impl *)p)->rom, rs, st, d, l);
}
static void n52_mute(void *p, uint32_t m) { ((N52Impl *)p)->mute = m; }
static void n52_destroy(void *p) { chiprom_free(&((N52Impl *)p)->rom); free(p); }
static const ChipVTable n52_vt = { n52_destroy, n52_reset, n52_write, n52_render, n52_rom, n52_mute, NULL };

/* ================= Namco 54XX ================= */
typedef struct {
    ChipRom  rom;
    struct { uint32_t pos, end, frac; } v[3];
    uint32_t rate;              /* the output's */
    uint32_t mute;
} N54Impl;

static uint32_t n54_u32(const ChipRom *r, uint32_t a)
{
    return chiprom_rd(r, a) | ((uint32_t)chiprom_rd(r, a + 1) << 8) | ((uint32_t)chiprom_rd(r, a + 2) << 16) | ((uint32_t)chiprom_rd(r, a + 3) << 24);
}
static void n54_reset(void *p) { N54Impl *n = (N54Impl *)p; memset(n->v, 0, sizeof(n->v)); }
static void n54_write(void *p, int port, uint32_t reg, uint32_t val)
{
    N54Impl *n = (N54Impl *)p;
    uint32_t count = chiprom_rd(&n->rom, 0) | ((uint32_t)chiprom_rd(&n->rom, 1) << 8), base, at;
    if (port || reg > 2) return;
    n->v[reg].pos = n->v[reg].end = n->v[reg].frac = 0;
    if (!val || val > count) return;
    base = 4 + 8 * count;
    at = 4 + 8 * (val - 1);
    n->v[reg].pos = base + 2 * n54_u32(&n->rom, at);
    n->v[reg].end = n->v[reg].pos + 2 * n54_u32(&n->rom, at + 4);
}
static void n54_render(void *p, int16_t *out, uint32_t frames)
{
    N54Impl *n = (N54Impl *)p;
    uint32_t rate = chiprom_rd(&n->rom, 2) | ((uint32_t)chiprom_rd(&n->rom, 3) << 8), step;
    int i;
    if (!rate) rate = 44100;
    step = (uint32_t)(((uint64_t)rate << 16) / n->rate);
    while (frames--) {
        int32_t m = 0;
        for (i = 0; i < 3; i++) {
            uint32_t a = n->v[i].pos;
            if (a >= n->v[i].end) continue;
            if (!((n->mute >> i) & 1)) m += (int16_t)(chiprom_rd(&n->rom, a) | (chiprom_rd(&n->rom, a + 1) << 8));
            n->v[i].frac += step;
            n->v[i].pos += 2 * (n->v[i].frac >> 16);
            n->v[i].frac &= 0xffff;
        }
        *out++ = clip16(m); *out++ = clip16(m);
    }
}
static void n54_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    (void)rt;
    chiprom_write(&((N54Impl *)p)->rom, rs, st, d, l);
}
static void n54_mute(void *p, uint32_t m) { ((N54Impl *)p)->mute = m; }
static void n54_destroy(void *p) { chiprom_free(&((N54Impl *)p)->rom); free(p); }
static const ChipVTable n54_vt = { n54_destroy, n54_reset, n54_write, n54_render, n54_rom, n54_mute, NULL };

/* ------------------------------------------------------------------ */
/* After MAME's c140.cpp (R. Belmont) and libvgm's c219.c (R. Belmont, superctr, Valley Bell), BSD-3-Clause:     */
/* third_party/mame/LICENSE                                                                                        */
/* Namco C140: 24 voices, 16 registers each (volume right, left, frequency MSB, LSB, bank, mode, start, end, loop    */
/* MSB/LSB). Mode: bit 7 key on, bit 4 loop, bit 3 mu-law. Played as MAME / libvgm: linear between the sample bytes, */
/* each voice (value << 8) * volume >> 9 on its side                                                                */
/* ------------------------------------------------------------------ */
typedef struct { uint32_t frac, pos, start, end, loop; int32_t prev, last; uint8_t key; } C140Voice;
typedef struct {
    ChipRom   rom;
    uint8_t   reg[0x200];
    C140Voice v[24];
    int       type;           /* 0 System 2, 1 System 21, 2 the ASIC 219 */
    uint16_t  rnd;            /* 219: its noise */
    uint32_t  rate, mute;
} C140Impl;

static void c140_reset(void *p)
{
    C140Impl *k = (C140Impl *)p;
    memset(k->reg, 0, sizeof(k->reg)); memset(k->v, 0, sizeof(k->v));
    k->rnd = 0x1234;
}
/* the ASIC 219 (libvgm's c219.c): word addresses, a fetch each time the 16-bit phase wraps */
static void c219_write(C140Impl *k, uint32_t reg, uint32_t val)
{
    if (reg >= 0x1f8 && (reg & 1)) reg &= ~8u;
    k->reg[reg] = (uint8_t)val;
    if (reg < 0x100 && (reg & 15) == 5) {
        C140Voice *v = &k->v[reg >> 4];
        const uint8_t *R = k->reg + (reg & 0x1f0);
        if (val & 0x80) {
            v->loop = (uint32_t)(R[10] << 8 | R[11]) * 2; v->start = (uint32_t)(R[6] << 8 | R[7]) * 2;
            v->end = (uint32_t)(R[8] << 8 | R[9]) * 2;
            v->key = 1; v->pos = v->start; v->frac = 0xffff; v->prev = v->last = 0;
        } else v->key = 0;
    }
}
static void c219_render(C140Impl *k, int16_t *out, uint32_t frames)
{
    uint32_t j;
    for (j = 0; j < frames; j++) {
        int32_t l = 0, r = 0;
        int i;
        for (i = 0; i < 16; i++) {
            C140Voice *v = &k->v[i];
            const uint8_t *R = k->reg + i * 16;
            uint32_t nf;
            int32_t s;
            if (!v->key) continue;
            nf = v->frac + (uint32_t)(R[2] << 8 | R[3]);
            v->frac = nf & 0xffff;
            if (nf & 0x10000) {
                v->prev = v->last;
                if (R[5] & 0x04) { k->rnd = (uint16_t)((k->rnd >> 1) ^ ((-(k->rnd & 1)) & 0xfff6)); v->last = (int16_t)k->rnd; }
                else {
                    uint8_t b = chiprom_rd(&k->rom, ila_c219_addr(k->reg, i, v->pos));
                    v->last = (R[5] & 0x01) ? ila_c219_mulaw(b) : (int32_t)(int8_t)b * 256;
                    if (++v->pos == v->end) {
                        if (R[5] & 0x10) v->pos = v->loop;
                        else { v->key = 0; v->last = 0; }
                    }
                }
            }
            if ((k->mute >> i) & 1) continue;
            s = v->prev + (int32_t)(((int64_t)v->frac * (v->last - v->prev)) >> 16);
            if (R[5] & 0x40) s = -s;
            l += ((R[5] & 0x40) ? -s : s) * R[1];           /* as libvgm: the left side inverted twice */
            r += s * R[0];
        }
        *out++ = clip16(l >> 9); *out++ = clip16(r >> 9);
    }
}
static void c140_write(void *p, int port, uint32_t reg, uint32_t val)
{
    C140Impl *k = (C140Impl *)p;
    if (port == 1) return;
    reg &= 0x1ff;
    if (k->type == 2) { c219_write(k, reg, val); return; }
    k->reg[reg] = (uint8_t)val;
    if (reg < 0x180 && (reg & 15) == 5) {
        C140Voice *v = &k->v[reg >> 4];
        const uint8_t *R = k->reg + (reg & 0x1f0);
        if (val & 0x80) {
            v->key = 1; v->frac = 0; v->pos = 0; v->prev = v->last = 0;
            v->start = (uint32_t)(R[6] << 8 | R[7]); v->end = (uint32_t)(R[8] << 8 | R[9]); v->loop = (uint32_t)(R[10] << 8 | R[11]);
        } else v->key = 0;
    }
}
static void c140_render(void *p, int16_t *out, uint32_t frames)
{
    C140Impl *k = (C140Impl *)p;
    uint32_t j;
    if (k->type == 2) { c219_render(k, out, frames); return; }
    for (j = 0; j < frames; j++) {
        int32_t l = 0, r = 0;
        int i;
        for (i = 0; i < 24; i++) {
            C140Voice *v = &k->v[i];
            const uint8_t *R = k->reg + i * 16;
            uint32_t f = (uint32_t)(R[2] << 8 | R[3]), cnt, sz;
            int32_t dt;
            if (!v->key || !f) continue;
            sz = v->end - v->start;
            v->frac += f;
            cnt = (v->frac >> 16) & 0x7fff;
            v->frac &= 0xffff;
            v->pos += cnt;
            if (v->pos >= sz) {
                if (R[5] & 0x10) v->pos = v->loop - v->start;
                else { v->key = 0; continue; }
            }
            if (cnt) {
                uint8_t b = chiprom_rd(&k->rom, ila_c140_addr(k->type, R[4], v->start) + v->pos);
                v->prev = v->last;
                v->last = (R[5] & 0x08) ? ila_c140_mulaw(b) : (int32_t)(int8_t)b * 256;
            }
            if ((k->mute >> i) & 1) continue;
            dt = v->prev + (int32_t)(((int64_t)(v->last - v->prev) * (int32_t)v->frac) >> 16);
            l += (dt * R[1]) >> 9; r += (dt * R[0]) >> 9;
        }
        *out++ = clip16(l); *out++ = clip16(r);
    }
}
static void c140_rom(void *p, ChipRomType rt, uint32_t rs, uint32_t st, const uint8_t *d, uint32_t l)
{
    C140Impl *k = (C140Impl *)p;
    (void)rt;
    if (k->type == 2) {                     /* the 219's ROM: its bytes swapped in pairs (as libvgm) */
        uint8_t *sw = (uint8_t *)malloc(l + 1);
        uint32_t i;
        if (!sw) return;
        l &= ~1u;
        for (i = 0; i < l; i += 2) { sw[i] = d[i + 1]; sw[i + 1] = d[i]; }
        chiprom_write(&k->rom, rs, st, sw, l);
        free(sw);
        return;
    }
    chiprom_write(&k->rom, rs, st, d, l);
}
static void c140_mute(void *p, uint32_t m) { ((C140Impl *)p)->mute = m; }
static void c140_destroy(void *p) { chiprom_free(&((C140Impl *)p)->rom); free(p); }
static const ChipVTable c140_vt = { c140_destroy, c140_reset, c140_write, c140_render, c140_rom, c140_mute, NULL };

void *pcm_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    if (t == CHIP_CORE_NAMCO52XX) {
        N52Impl *n = (N52Impl *)calloc(1, sizeof(*n));
        int pp = (int)(clock >> 31);
        if (!n) return NULL;
        clock &= 0x3fffffff;
        n->step = (uint32_t)(((uint64_t)clock << 16) / 384 / out_rate);
        n52_biquad(&n->hp, 1, pp ? 100 : 80, 0.3, out_rate);
        n52_biquad(&n->lp, 0, pp ? 1200 : 2400, pp ? 0.8 : 0.9, out_rate);
        n->gain = pp ? -1180.0f : 1024.0f;     /* both 5 dB over MAME, as all the galaga.cpp boards here (Pole Position measured: 24.5 s) */
        n52_reset(n);
        *rate = out_rate; *vt = &n52_vt;
        return n;
    }
    if (t == CHIP_CORE_C140) {
        C140Impl *k = (C140Impl *)calloc(1, sizeof(*k));
        if (!k) return NULL;
        k->type = (int)(clock >> 30);
        k->rate = ila_c140_clock(clock & 0x3fffffff, k->type) / 288;
        if (!k->rate) k->rate = 42667;
        c140_reset(k);
        *rate = k->rate; *vt = &c140_vt;
        return k;
    }
    if (t == CHIP_CORE_NAMCO54XX) {
        N54Impl *n = (N54Impl *)calloc(1, sizeof(*n));
        if (!n) return NULL;
        n->rate = out_rate;
        *rate = out_rate; *vt = &n54_vt;
        return n;
    }
    switch ((int)t) {
    case CHIP_CORE_OKIM6258: {
        M58Impl *m = (M58Impl *)calloc(1, sizeof(*m));
        if (!m) return NULL;
        m->clock0 = clock & 0x3fffffff;
        m->out_rate = out_rate ? out_rate : 44100;
        m->div0 = 2; m->bits10 = 1;         /* until the header's flags come: 512, 10 bits */
        m58_reset(m);
        *rate = m->out_rate;
        *vt = &m58_vt;
        return m;
    }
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
        if (!q) return NULL;
        if (!qs_fallback_ready) qs_make_fallback();
        qs_init_regmap(q);
        qs_reset(q);
        /* VGM clocks below 10 MHz are the old 4 MHz convention (x15 = 60 MHz) */
        if (clock < 10000000) clock *= 15;
        *rate = clock / 2 / 1248;
        *vt = &qs_vt;
        return q;
    }
    case CHIP_K007232: {
        K7Impl *k = (K7Impl *)calloc(1, sizeof(*k));
        if (!k) return NULL;
        k7_reset(k);
        *rate = clock / 128;
        *vt = &k7_vt;
        return k;
    }
    default: return NULL;
    }
}
