/*
 * IlaMED - VGM player (see vgmplay.h)
 * License: GPL-2.0-or-later
 */
#include "vgmplay.h"
#include "inflate.h"
#include "ila_math.h"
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
        case 0x81: vc = VC_YM2608; rt = CHIPROM_ADPCM_B; break;
        case 0x82: vc = VC_YM2610; rt = CHIPROM_ADPCM_A; break;
        case 0x83: vc = VC_YM2610; rt = CHIPROM_ADPCM_B; break;
        case 0x88: vc = VC_Y8950; rt = CHIPROM_ADPCM_B; break;
        case 0x8B: vc = VC_OKIM6295; break;
        case 0x8F: vc = VC_QSOUND; break;
        case 0x8D: vc = VC_C140; break;
        case 0x94: vc = VC_K007232; break;
        case 0x84: vc = VC_YMF278B; break;
        case 0x87: vc = VC_YMF278B; rt = CHIPROM_RAM; break;
        case 0xBE: vc = VC_NAMCO52XX; break;            /* IlaMED's (tools/wsg): the 52XX's ROM */
        case 0xBF: vc = VC_NAMCO54XX; break;            /* and the 54XX's sounds recorded from MAME */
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
    if (c == VC_OKIM6258) chip_write(core, 1, 0, p->v->header_len > 0x94 ? p->v->header[0x94] : 0);   /* divider, DAC bits */
}

/* Mixing levels, calibrated against libvgm (the vgmrips reference player)
 * by rendering each chip of real VGMs in isolation with both players:
 * per-instance gain = base / instances * F, where F is libvgm's overall
 * volume normalisation (powers of two) estimated from its chip volume and
 * playback-amount tables. 256 = unity. */
static const struct { uint16_t base, lv_vol, lv_pb; } chip_lvl[VC_COUNT] = {
    /* SN76489  */ {  82, 0x80,  0x100 },
    /* YM2413   */ { 256, 0x200, 0x080 },
    /* YM2612   */ { 186, 0x100, 0x100 },
    /* YM2151   */ { 253, 0x100, 0x100 },
    /* SegaPCM  */ { 768, 0x180, 0x100 },
    /* YM2203   */ { 130, 0x100, 0x100 },
    /* YM2608   */ { 256, 0x80,  0x100 },
    /* YM2610   */ { 256, 0x80,  0x100 },
    /* YM3812   */ { 250, 0x100, 0x200 },
    /* YM3526   */ { 250, 0x100, 0x200 },
    /* Y8950    */ { 250, 0x100, 0x200 },
    /* YMF262   */ { 256, 0x100, 0x200 },
    /* AY8910   */ { 262, 0x100, 0x200 },
    /* OKIM6295 */ { 510, 0x100, 0x200 },     /* was 220: 7.3 dB under libvgm alone and beside FM (Aero Fighters, Nitro Ball, Seibu Cup Soccer) */
    /* K051649  */ {  63, 0x100, 0x100 },     /* libvgm: 0xA0 * 8/5 */
    /* QSound   */ { 256, 0x100, 0x100 },
    /* SID      */ { 192, 0x200, 0x100 },     /* reSID (amplified 1x 6581, 1.67x 8580; not a VGM chip) */
    /* K007232  */ { 256, 0x100, 0x100 },     /* and the extra header's volume (gain_of) */
    /* YMF278B  */ { 102, 0x100, 0x100 },     /* libvgm on six packs (with 0x7C = 0; header_gain adds the file's own) */
    /* NES      */ { 248, 0x100, 0x200 },     /* calibrated against libvgm (docs/CONVERSIONI.md) */
    /* GameBoy  */ { 192, 0xC0,  0x400 },     /* libvgm (SameBoy core) on six packs */
    /* HuC6280  */ { 256, 0x100, 0x100 },
    /* OKIM6258 */ { 448, 0x1C0, 0x200 },
    /* NamcoWSG */ { 226, 0x100, 0x100 },     /* MAME: Pac-Man +1.0 dB, Mappy +1.1 at 256 (Galaga boards mix it 6 dB lower); 8 voices: 3/8 */
    /* Namco52XX */ { 272, 0, 0x100 },        /* as MAME puts it against the WSG of the board: Bosconian, its 52XX at 256 is 0.5 dB under */
    /* Namco54XX */ { 237, 0, 0x100 },        /* its sounds (MAME's own level) at 256 are 0.7 dB over the WSG: Bosconian, Galaga. Both */
                                              /* left out of libvgm's estimate (0): the WSG plays as loud as on a board without them */
    /* C140     */ { 170, 0xAB,  0x180 },     /* libvgm: 0x100 * 2/3 (after the extra header); Final Lap 3, the same wave */
};

/* The file's own volume (header 0x7C), as libvgm applies it: 2^(n/32), n signed (0xC1 = -63). Rippers
 * set it where a chip comes out low (Gimmick!: 50, +9.4 dB, for its Sunsoft 5B); every chip gets it. libvgm reads it
 * whenever the header reaches it, whatever the version: 3 Count Bout (VGM 1.51, 18) was 3.3 dB under it. */
static double header_gain(const VgmFile *v)
{
    int n;
    if (v->header_len <= 0x7C) return 1.0;
    n = v->header[0x7C];
    if (n == 0xC1) n = 0xC0 - 0x100 + 1;
    else if (n > 0xC0) n -= 0x100;
    return n ? ila_exp2(n / 32.0) : 1.0;
}

/* The chip volume the extra header (VGM 1.70) gives instance inst of chip id, as written (bit 15: relative,
 * 0x100 = 1; else absolute, on the chip's own scale), -1 = none; id with bit 7: the chip's linked part (the SSG of a
 * YM2203, YM2608, YM2610). libvgm reads it when the header reaches 0xC0, whatever the version. */
static int header_volume(const VgmFile *v, int id, int inst)
{
    const uint8_t *h = v->header;
    uint32_t len = v->header_len, ext, at, vo, k, n;
    if (len < 0xC0 || !rd_le32(h + 0xBC)) return -1;
    ext = 0xBC + rd_le32(h + 0xBC);
    if (ext > len || len - ext < 12 || rd_le32(h + ext) < 12) return -1;
    vo = rd_le32(h + ext + 8);
    if (!vo || vo > len) return -1;
    at = ext + 8 + vo;
    if (at >= len) return -1;
    for (n = h[at], k = 0, at++; k < n && at + 4 <= len; k++, at += 4)
        if (h[at] == id && (h[at + 1] & 1) == inst) return h[at + 2] | (h[at + 3] << 8);
    return -1;
}

/* libvgm's number of each chip (its order of the clocks in the header), -1 = not a VGM chip of its own. The K007232
 * keeps its own reading (gain_of). */
static const int8_t lvgm_id[VC_COUNT] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C,     /* SN76489 .. YMF262 */
    0x12, 0x18, 0x19, 0x1F,                                                     /* AY8910, OKIM6295, K051649, QSound */
    -1, -1, 0x0D, 0x14, 0x13, 0x1B, 0x17, -1, -1, -1,                           /* SID, K007232, YMF278B .. Namco */
    0x1C,                                                                       /* C140 */
};

/* What the extra header's volume does to one part of a chip, as libvgm's GetChipVolume: a relative one multiplies its
 * volume, an absolute one (on libvgm's scale, after the share of two chips) replaces it. 1 when there is none. */
static double xhdr_factor(const VgmFile *v, int c, int linked, int inst, uint32_t vol)
{
    int hv;
    if (c >= VC_COUNT || lvgm_id[c] < 0 || c == VC_K007232 || !vol) return 1.0;
    hv = header_volume(v, lvgm_id[c] | (linked ? 0x80 : 0), inst);
    if (hv < 0) return 1.0;
    if (c == VC_K051649) vol = vol * 5 / 8;     /* libvgm's 0xA0, which it raises by 8/5 after the extra header */
    if (c == VC_C140) vol = vol * 3 / 2;        /* libvgm's 0x100, which it lowers to 2/3 after the extra header */
    return (hv & 0x8000) ? (hv & 0x7FFF) / 256.0 : hv / (double)vol;
}

/* libvgm's EstimateOverallVolume + NormalizeOverallVolume, as a factor */
static double overall_factor(const VgmFile *v)
{
    uint32_t tot = 0;
    double f = 1.0;
    int c;
    if (v->orig) v = v->orig;
    for (c = 0; c < VC_COUNT; c++) {
        uint32_t per;
        int n, i;
        if (!v->clock[c]) continue;
        n = v->dual[c] ? 2 : 1;
        per = chip_lvl[c].lv_vol / n;
        for (i = 0; i < n; i++) {
            /* the extra header's volume counts: Slam Dunk's SSG at 2.5x takes the sum past 0x300, and libvgm halves the
             * whole song (it was 6 dB over libvgm and clipped before) */
            tot += (uint32_t)(per * xhdr_factor(v, c, 0, i, per)) * chip_lvl[c].lv_pb / 256;
            if (c == VC_YM2203 || c == VC_YM2608 || c == VC_YM2610) {                         /* linked SSG */
                const uint32_t ssg = c == VC_YM2203 ? per / 2 : per;
                tot += (uint32_t)(ssg * xhdr_factor(v, c, 1, i, ssg)) * chip_lvl[c].lv_pb / 256;
            }
        }
    }
    /* chips IlaMED does not emulate still count in libvgm's estimate */
    {
        static const struct { uint8_t off; uint16_t vol, pb; } other[] = {
            { 0x40, 0xB0, 0x100 },  /* RF5C68 */   { 0x6C, 0x80, 0x200 },  /* RF5C164 */
            { 0x70, 0xE0, 0x100 },  /* PWM */      { 0x88, 0x40, 0x400 },  /* MultiPCM */
            { 0x8C, 0x11E, 0x100 }, /* uPD7759 */
        };
        unsigned k;
        for (k = 0; k < sizeof(other) / sizeof(other[0]); k++)
            if (other[k].off + 4u <= v->header_len && (rd_le32(v->header + other[k].off) & 0x3fffffff))
                tot += (uint32_t)other[k].vol * other[k].pb / 256;
    }
    if (!tot) return 1.0;
    if (tot <= 0x180) while (tot <= 0x180) { tot *= 2; f *= 2; }
    else while (tot > 0x300) { tot /= 2; f /= 2; }
    return f * header_gain(v);
}

static int gain_of(const VgmFile *v, int c, int inst, double norm)
{
    double g;
    int fm4 = 256;
    if (v->orig) {                  /* a view: an OPL plays at the level of the chip it stands for */
        if (IS_OPL(c)) {
            int pair = c == VC_YM3526;
            c = v->src_chip[pair][inst];
            inst = v->src_inst[pair][inst];
            if (c == VC_YMF278B) fm4 = v->fm4_gain;         /* an OPL4's FM, played by an OPL3 */
        }
        v = v->orig;
    }
    g = chip_lvl[c].base * norm / (v->dual[c] ? 2 : 1) * fm4 / 256;
    /* K007232, extra header (chip 0x2A). A relative volume is the board's level of each chip against the full
     * chip, not shared between two: 0.4 for Chequered Flag, where MAME and the arcade have it against the
     * YM2151. An absolute one replaces the chip's 0x100 */
    if (c == VC_NAMCOWSG && (v->clkflag[c] & 1)) g = g * 3 / 8;     /* the 15XX mixes 8 voices at 1/8 each */
    g *= xhdr_factor(v, c, 0, inst, chip_lvl[c].lv_vol / (v->dual[c] ? 2 : 1));     /* libvgm: its extra header volume */
    if (c == VC_K007232) {
        int hv = header_volume(v, 0x2A, inst);
        if (hv >= 0 && (hv & 0x8000)) g = chip_lvl[c].base * norm * (hv & 0x7FFF) / 256.0;
        else if (hv >= 0) g = g * hv / 256.0;
    }
    return (int)(g + 0.5);
}

/* The SSG of a YM2203, YM2608 or YM2610 against its FM, 256 = as calibrated: libvgm gives each part the extra header's
 * volume of its own, and gain_of already put the FM's on the whole chip. */
static int ssg_gain_of(const VgmFile *v, int c, int inst)
{
    double fm, ssg;
    uint32_t per;
    if (v->orig) v = v->orig;
    if (c != VC_YM2203 && c != VC_YM2608 && c != VC_YM2610) return 256;
    per = chip_lvl[c].lv_vol / (v->dual[c] ? 2 : 1);
    fm = xhdr_factor(v, c, 0, inst, per);
    ssg = xhdr_factor(v, c, 1, inst, c == VC_YM2203 ? per / 2 : per);
    return fm > 0 ? (int)(256.0 * ssg / fm + 0.5) : 256;
}

int vgmplay_chip_gain(const VgmFile *v, VgmChip c, int inst)
{
    return c < VC_COUNT ? gain_of(v, c, inst, overall_factor(v)) : 256;
}

int vgmplay_open(VgmPlayer *p, const VgmFile *v, uint32_t out_rate)
{
    int c, i;
    double norm = overall_factor(v);
    memset(p, 0, sizeof(*p));
    p->v = v;
    p->out_rate = out_rate;
    p->step = (uint32_t)(((uint64_t)44100 << 16) / out_rate);
    p->loops = -1;
    p->end_idx = v->nev;
    for (c = 0; c < VC_COUNT; c++) {
        ChipType t;
        if (!v->clock[c]) continue;
        t = vgm_chip_type((VgmChip)c);
        if (t == CHIP_COUNT) { p->missing++; continue; }
        for (i = 0; i <= v->dual[c]; i++) {
            VgmPlayChip *pc = &p->chip[c][i];
            /* OKIM6295: clock bit 31 = pin 7 (sample rate divider 132 vs 165) */
            /* OKIM6295: pin 7; SID: the 8580 */
            if (vgm_is_opl3(v, c)) pc->core = chip_create(CHIP_CORE_OPL3BANK, v->clock[c] * 4, out_rate);
            else if (c == VC_C140) pc->core = chip_create(t, v->clock[c] | ((uint32_t)(v->c140_type & 3) << 30), out_rate);
            else if (c == VC_AY8910) pc->core = chip_create(t, v->clock[c] | ((v->ay_type & 0xF0) ? 0x40000000u : 0), out_rate);
            else pc->core = chip_create(t, v->clock[c] | ((c == VC_OKIM6295 || c == VC_SID || c == VC_YM2413 || c == VC_GAMEBOY || c == VC_NES || c == VC_NAMCO52XX) && (v->clkflag[c] & 1) ? 0x80000000u : 0), out_rate);
            pc->st = (ChipStream *)malloc(sizeof(ChipStream));
            if (!pc->core || !pc->st) { vgmplay_close(p); return 0; }
            chip_stream_init(pc->st, pc->core, out_rate);
            pc->gain = gain_of(v, c, i, norm);
            chip_set_part_gain(pc->core, 1, ssg_gain_of(v, c, i));
            chip_setup(p, (VgmChip)c, i);
        }
    }
    load_blocks(p);
    p->ss = vgm_streams_new(v);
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
    vgm_streams_free(p->ss);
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
        if (e->chip == VC_YM2610 && e->port == 0 && e->reg == 0x10 && (m & (1u << 15))) *val &= ~0x80u;   /* ADPCM-B */
        if (e->chip == VC_YM2608 && e->port == 1 && e->reg == 0x00 && (m & (1u << 15))) *val &= ~0x80u;   /* its ADPCM */
        return 1;
    case VC_YM2151:
        if (e->reg == 0x08 && (m & (1u << (*val & 7)))) *val &= 7;
        return 1;
    case VC_YM2413:
        if (e->reg >= 0x20 && e->reg <= 0x28 && e->ch >= 0 && (m & (1u << e->ch))) *val &= ~0x10u;
        if (e->reg == 0x0E) {
            if (m & (1u << 6)) *val &= ~0x10u;
            if (m & (1u << 7)) *val &= ~0x09u;
            if (m & (1u << 8)) *val &= ~0x06u;
        }
        return 1;
    case VC_YM3812: case VC_YM3526: case VC_Y8950: case VC_YMF262:
        if (e->reg >= 0xB0 && e->reg <= 0xB8 && e->ch >= 0 && (m & (1u << e->ch))) *val &= ~0x20u;
        if (e->chip == VC_Y8950 && e->reg == 0x07 && (m & (1u << 9))) *val &= ~0x80u;       /* ADPCM */
        if (e->reg == 0xBD && (e->chip == VC_Y8950 || e->chip == VC_YMF262)) {   /* drums go with their channel */
            if (m & (1u << 6)) *val &= ~0x10u;
            if ((m & (1u << 7)) != 0) *val &= ~0x09u;
            if ((m & (1u << 8)) != 0) *val &= ~0x06u;
        } else if (e->reg == 0xBD) {
            /* rhythm: bit 9..13 = BD, SD, TOM, TC, HH. With none of them set, a muted channel
             * 7/8/9 takes its drums with it */
            static const uint8_t parent[5] = { 6, 7, 8, 8, 7 };
            int k;
            for (k = 0; k < 5; k++)
                if ((m & (1u << (9 + k))) || (!(m & (0x1Fu << 9)) && (m & (1u << parent[k])))) *val &= ~(0x10u >> k);
        }
        return 1;
    default:
        return 1;   /* PSG / PCM cores mute through chip_set_mute */
    }
}

/* SID music is timed to the SID's cycle. Its writes reach the SID cores ahead of their time, each with its time
 * (44.1 kHz sample << 5 | the cycle in it, the event's port): the core makes it at that cycle, whatever the output
 * rate. Port -1 tells a core which time its present cycle is; port -2 is a write made now (seeking). */
#define SID_NOW (-2)
#define SID_TIME_IS (-1)

static void sid_ahead(VgmPlayer *p, uint32_t until)
{
    const VgmFile *v = p->v;
    while (p->sid_idx < p->end_idx && v->ev[p->sid_idx].time <= until) {
        const VgmEvent *e = &v->ev[p->sid_idx++];
        VgmPlayChip *pc;
        if (e->kind != VE_WRITE || e->chip != VC_SID || (e->flags & VEF_MUTED)) continue;
        pc = &p->chip[VC_SID][e->inst & 1];
        if (pc->core) chip_write(pc->core, (int)((e->time << 5) | (e->port & 31u)), e->reg, e->val);
    }
}

static void sid_time_is(VgmPlayer *p, uint32_t time)
{
    int i;
    p->sid_frames = 0;
    for (i = 0; i < 2; i++) if (p->chip[VC_SID][i].core) chip_write(p->chip[VC_SID][i].core, SID_TIME_IS, 0, time);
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
    if (e->op == 0x67) {
        /* NES: the DMC's memory, at its CPU address. Drivers switch banks while they play: in the stream's order */
        uint32_t size;
        VgmPlayChip *pc;
        r = vgm_raw(p->v, e);
        size = rd_le32(r + 3);
        pc = &p->chip[VC_NES][size >> 31];
        size &= 0x7fffffff;
        if (r[2] == 0xC2 && size > 2 && pc->core) chip_write_rom(pc->core, CHIPROM_RAM, 0, (uint32_t)(r[7] | (r[8] << 8)), r + 9, size - 2);
    }
}

/* a write of a DAC stream, as the file's own writes are made */
static void do_stream(VgmPlayer *p, const VgmStreamWrite *w)
{
    VgmEvent e;
    vgm_stream_event(w, &e);
    if (e.chip == VC_YM2612 && e.reg == 0x2A && (p->chip[VC_YM2612][e.inst & 1].mute & (1u << 5))) e.val = 0x80;
    do_write(p, &e);
}

static void streams_until(VgmPlayer *p, uint32_t until)
{
    VgmStreamWrite w;
    while (vgm_streams_next(p->ss, until, &w)) do_stream(p, &w);
}

static void do_event(VgmPlayer *p, const VgmEvent *e, int replay)
{
    if (e->kind == VE_WRITE && e->chip == VC_SID) {     /* playing: sid_ahead() gave it already */
        VgmPlayChip *pc = &p->chip[VC_SID][e->inst & 1];
        if (replay && pc->core && !(e->flags & VEF_MUTED)) chip_write(pc->core, SID_NOW, e->reg, e->val);
        return;
    }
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
    if (p->ss) {
        VgmStreamWrite w;
        int k = 0;
        vgm_streams_seek(p->ss, time);
        /* a DAC holds the level it was last given; the OKIM6258 queues its bytes (one more would be heard) */
        while (vgm_streams_held(p->ss, &k, &w)) if (w.chip != VC_OKIM6258) do_stream(p, &w);
    }
    p->sid_idx = p->idx;
    sid_time_is(p, time);
}

void vgmplay_start(VgmPlayer *p, uint32_t time, int loops)
{
    /* SID music: a SID's state (its envelopes above all) comes from the time that passed, not only from the
     * writes, so the last 2 seconds before the start are played (not heard) */
    uint32_t warm = p->v->clock[VC_SID] ? (time < 2 * 44100 ? time : 2 * 44100) : 0;
    vgmplay_seek(p, time - warm);
    p->loops = loops;
    p->playing = 1;
    if (warm) {
        int16_t scratch[CHUNK * 2];
        uint32_t f = (uint32_t)((uint64_t)warm * p->out_rate / 44100);
        while (f && p->playing) {
            uint32_t n = f > CHUNK ? CHUNK : f;
            vgmplay_render(p, scratch, n);
            f -= n;
        }
        p->playing = 1;     /* pos is now at 'time', within a frame: the SID cores' cycle goes on from it */
    }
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
        if (p->sid_idx < p->idx) p->sid_idx = p->idx;
        /* the SID writes of the frames about to be made (at most CHUNK of them), before they are made */
        if (v->clock[VC_SID]) {
            /* pos gains step (rounded down) a frame, so it falls behind the SID cores' own cycles: by the
             * remainder of the division each frame. Ahead by that, by the frames about to be made, and 16 more */
            uint32_t behind = (uint32_t)(p->sid_frames * (((uint64_t)44100 << 16) % p->out_rate) / p->out_rate >> 16);
            sid_ahead(p, now + (uint32_t)(((uint64_t)CHUNK * p->step) >> 16) + behind + 16);
        }
        while (p->idx < p->end_idx && v->ev[p->idx].time <= now) do_event(p, &v->ev[p->idx++], 0);
        if (p->ss) streams_until(p, now + 1);   /* after the commands of this time */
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
                else {
                    p->idx = p->sid_idx = back; p->pos = ((uint64_t)v->ev[back].time << 16) | (p->pos & 0xffff);
                    if (p->ss) vgm_streams_seek(p->ss, v->ev[back].time);
                    if (v->clock[VC_SID]) sid_time_is(p, v->ev[back].time);
                }
                continue;
            }
        }
        {
            uint32_t next = p->idx < p->end_idx ? v->ev[p->idx].time
                          : (p->end_idx < v->nev ? v->ev[p->end_idx].time : v->total_samples);
            uint64_t target;
            if (p->ss) { uint32_t sw = vgm_streams_when(p->ss); if (sw < next) next = sw; }
            target = (uint64_t)next << 16;
            if (target > p->pos) {
                uint64_t need = (target - p->pos + p->step - 1) / p->step;
                if (need < n) n = (uint32_t)need;
            } else n = 1;
        }
        if (n > CHUNK) n = CHUNK;
        p->sid_frames += n;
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

int vgmplay_load_qsound_rom(const char *path)
{
    uint32_t n, rn = 0;
    uint8_t *d = ila_load_file(path, &n), *rom;
    int ok;
    if (!d) return 0;
    if (n >= 4 && rd_le32(d) == 0x04034b50) {
        rom = ila_zip_extract(d, n, "dl-1425.bin", &rn);
        free(d);
        if (!rom) return 0;
    } else { rom = d; rn = n; }
    ok = chip_qsound_set_dsp_rom(rom, rn);
    free(rom);
    return ok;
}
