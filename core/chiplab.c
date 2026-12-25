/*
 * IlaMED - Chip Sample Lab engine (see chiplab.h)
 * License: GPL-2.0-or-later
 */
#include "chiplab.h"
#include "vgm/inflate.h"
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static void lab_free_core(ChipLab *l)
{
    if (l->attached && l->mix) { mixer_remove_stream(l->mix, chiplab_mix, l); l->attached = 0; }
    if (l->core) chip_destroy(l->core);
    free(l->stream);
    l->core = NULL;
    l->stream = NULL;
}

static int lab_make_core(ChipLab *l)
{
    int v;
    lab_free_core(l);
    for (v = 0; v < CHIPLIVE_VOICES; v++) { l->vnote[v] = -1; l->vage[v] = 0; }
    l->cur_chip = l->patch.chip;
    l->cur_clock = l->patch.clock;
    if (!chippatch_voices(l->patch.chip)) return 1;   /* PCM chips: no live synth */
    l->core = chip_create(chippatch_core(&l->patch), chippatch_opl3(&l->patch) ? l->patch.clock * 4 : l->patch.clock, l->mix->rate);
    l->stream = (ChipStream *)malloc(sizeof(ChipStream));
    if (!l->core || !l->stream) { lab_free_core(l); return 0; }
    chip_stream_init(l->stream, l->core, l->mix->rate);
    l->stream->gain = l->gain;
    chiplive_init(&l->live, l->core, &l->patch);
    l->tick_step = (uint32_t)(((uint64_t)l->mix->rate << 16) / 60);
    l->tick_pos = 0;
    l->attached = mixer_add_stream(l->mix, chiplab_mix, l) >= 0;
    return l->attached;
}

int chiplab_open(ChipLab *l, Mixer *mix, const ChipPatch *p)
{
    memset(l, 0, sizeof(*l));
    l->mix = mix;
    l->gain = 160;                 /* headroom for chords */
    l->patch = *p;
    return lab_make_core(l);
}

void chiplab_close(ChipLab *l)
{
    lab_free_core(l);
}

int chiplab_update(ChipLab *l)
{
    if (l->patch.chip != l->cur_chip || l->patch.clock != l->cur_clock || (l->core && chip_type(l->core) != chippatch_core(&l->patch)) || (!l->core && chippatch_voices(l->patch.chip)))
        return lab_make_core(l);
    if (l->core) chiplive_set_patch(&l->live, &l->patch);
    return 1;
}

static int is_4op(ChipType t)
{
    return t == CHIP_YM2151 || t == CHIP_YM2612 || t == CHIP_YM2203 || t == CHIP_YM2610;
}

int chiplab_set_chip(ChipLab *l, ChipType t)
{
    ChipPatch old = l->patch;
    chippatch_default(&l->patch, t);
    if (old.name[0]) memcpy(l->patch.name, old.name, sizeof(old.name));
    /* moving between 4-operator FM chips keeps the voice */
    if (t != old.chip && is_4op(t) && is_4op(old.chip)) {
        l->patch.u.fm = old.u.fm;
        l->patch.detune = old.detune;
        if (t == CHIP_YM2203) l->patch.u.fm.lfo = l->patch.u.fm.ams = l->patch.u.fm.pms = 0;
        if (t != CHIP_YM2151 && l->patch.u.fm.lfo > 8) l->patch.u.fm.lfo = 8;
    }
    return lab_make_core(l);
}

int chiplab_can_play(const ChipLab *l)
{
    return l->core != NULL;
}

void chiplab_note_on(ChipLab *l, int note)
{
    int v, n, best = -1;
    uint32_t oldest = 0xFFFFFFFFUL;
    if (!l->core) return;
    n = chippatch_voices(l->patch.chip);
    /* SN76489 periodic noise driven by tone 2: keep voice 2 free */
    if (l->patch.chip == CHIP_SN76489 && l->patch.u.psg.noise && (l->patch.u.psg.noise_period & 3) == 3) n = 2;
    for (v = 0; v < n; v++) if (l->vnote[v] == note) { best = v; break; }
    if (best < 0)
        for (v = 0; v < n; v++) if (l->vnote[v] < 0 && l->vage[v] < oldest) { oldest = l->vage[v]; best = v; }
    if (best < 0) {
        oldest = 0xFFFFFFFFUL;
        for (v = 0; v < n; v++) if (l->vage[v] < oldest) { oldest = l->vage[v]; best = v; }
    }
    if (best < 0) return;
    l->vnote[best] = note;
    l->vage[best] = ++l->age;
    chiplive_note_on(&l->live, best, note);
}

void chiplab_note_off(ChipLab *l, int note)
{
    int v;
    if (!l->core) return;
    for (v = 0; v < CHIPLIVE_VOICES; v++)
        if (l->vnote[v] == note) { chiplive_note_off(&l->live, v); l->vnote[v] = -1; }
}

void chiplab_all_off(ChipLab *l)
{
    int v;
    if (!l->core) return;
    for (v = 0; v < chippatch_voices(l->patch.chip); v++)
        if (l->vnote[v] >= 0) { chiplive_note_off(&l->live, v); l->vnote[v] = -1; }
}

void chiplab_mix(void *ud, int32_t *acc, uint32_t frames)
{
    ChipLab *l = (ChipLab *)ud;
    if (!l->core || !l->stream) return;
    l->stream->gain = l->gain;
    while (frames) {
        uint32_t to_tick = (l->tick_step - l->tick_pos + 0xFFFF) >> 16, n = frames;
        if (!to_tick) to_tick = 1;
        if (n > to_tick) n = to_tick;
        chip_stream_mix(l->stream, acc, n);
        {
            uint32_t i;
            for (i = 0; i < n * 2; i += 8) {
                int32_t v = acc[i] < 0 ? -acc[i] : acc[i];
                if (v > l->peak) l->peak = v;
            }
        }
        acc += n * 2;
        frames -= n;
        l->tick_pos += n << 16;
        if (l->tick_pos >= l->tick_step) { l->tick_pos -= l->tick_step; chiplive_tick(&l->live); }
    }
}

/* ------------------------------------------------------------------ */
/* Parameter tables                                                    */
/* ------------------------------------------------------------------ */
#define PG(f) (uint16_t)offsetof(ChipPatch, f)
#define PO(f) (uint16_t)offsetof(FmOp, f)
#define PL(f) (uint16_t)offsetof(OplOp, f)

static const LabParam g_opm[] = {
    { "Alg", PG(u.fm.alg), 0, 7, LP_U8 },   { "FB", PG(u.fm.fb), 0, 7, LP_U8 },
    { "AMS", PG(u.fm.ams), 0, 3, LP_U8 },   { "PMS", PG(u.fm.pms), 0, 7, LP_U8 },
    { "LFO", PG(u.fm.lfo), 0, 255, LP_U8 }, { "Detune", PG(detune), -64, 63, LP_S8 },
};
static const LabParam g_opn[] = {
    { "Alg", PG(u.fm.alg), 0, 7, LP_U8 },   { "FB", PG(u.fm.fb), 0, 7, LP_U8 },
    { "AMS", PG(u.fm.ams), 0, 3, LP_U8 },   { "PMS", PG(u.fm.pms), 0, 7, LP_U8 },
    { "LFO", PG(u.fm.lfo), 0, 8, LP_U8 },   { "Detune", PG(detune), -64, 63, LP_S8 },
};
static const LabParam g_opn_nolfo[] = {
    { "Alg", PG(u.fm.alg), 0, 7, LP_U8 },   { "FB", PG(u.fm.fb), 0, 7, LP_U8 },
    { "Detune", PG(detune), -64, 63, LP_S8 },
};
static const LabParam g_opl[] = {
    { "Conn", PG(u.opl.con), 0, 1, LP_U8 }, { "FB", PG(u.opl.fb), 0, 7, LP_U8 },
    { "Detune", PG(detune), -64, 63, LP_S8 },
    { "4op", PG(u.opl.four), 0, 1, LP_U8 },  { "Conn2", PG(u.opl.con2), 0, 1, LP_U8 },     /* an OPL3 voice */
};
static const LabParam g_ay[] = {
    { "Volume", PG(volume), 0, 15, LP_U8 },        { "Tone", PG(u.psg.tone), 0, 1, LP_U8 },
    { "Noise", PG(u.psg.noise), 0, 1, LP_U8 },     { "NPer", PG(u.psg.noise_period), 0, 31, LP_U8 },
    { "Env", PG(u.psg.env_on), 0, 1, LP_U8 },      { "EShape", PG(u.psg.env_shape), 0, 15, LP_U8 },
    { "EPer", PG(u.psg.env_period), 0, 32767, LP_U16 },
    { "Detune", PG(detune), -64, 63, LP_S8 },
    { "MacLen", PG(macro.len), 0, MACRO_LEN, LP_U8 }, { "MacLp", PG(macro.loop), 0, 255, LP_U8 },
};
static const LabParam g_sn[] = {
    { "Volume", PG(volume), 0, 15, LP_U8 },        { "Tone", PG(u.psg.tone), 0, 1, LP_U8 },
    { "Noise", PG(u.psg.noise), 0, 1, LP_U8 },     { "NRate", PG(u.psg.noise_period), 0, 3, LP_U8 },
    { "White", PG(u.psg.noise_white), 0, 1, LP_U8 },
    { "Detune", PG(detune), -64, 63, LP_S8 },
    { "MacLen", PG(macro.len), 0, MACRO_LEN, LP_U8 }, { "MacLp", PG(macro.loop), 0, 255, LP_U8 },
};
static const LabParam g_wave[] = {
    { "Volume", PG(volume), 0, 15, LP_U8 },        { "Detune", PG(detune), -64, 63, LP_S8 },
    { "MacLen", PG(macro.len), 0, MACRO_LEN, LP_U8 }, { "MacLp", PG(macro.loop), 0, 255, LP_U8 },
};

static const LabParam o_opm[] = {
    { "AR", PO(ar), 0, 31, LP_U8 }, { "D1R", PO(dr), 0, 31, LP_U8 }, { "D2R", PO(sr), 0, 31, LP_U8 },
    { "RR", PO(rr), 0, 15, LP_U8 }, { "D1L", PO(sl), 0, 15, LP_U8 }, { "TL", PO(tl), 0, 127, LP_U8 },
    { "KS", PO(ks), 0, 3, LP_U8 },  { "MUL", PO(mul), 0, 15, LP_U8 }, { "DT1", PO(dt), 0, 7, LP_U8 },
    { "DT2", PO(dt2), 0, 3, LP_U8 }, { "AM", PO(am), 0, 1, LP_U8 },
};
static const LabParam o_opn[] = {
    { "AR", PO(ar), 0, 31, LP_U8 }, { "DR", PO(dr), 0, 31, LP_U8 }, { "SR", PO(sr), 0, 31, LP_U8 },
    { "RR", PO(rr), 0, 15, LP_U8 }, { "SL", PO(sl), 0, 15, LP_U8 }, { "TL", PO(tl), 0, 127, LP_U8 },
    { "KS", PO(ks), 0, 3, LP_U8 },  { "MUL", PO(mul), 0, 15, LP_U8 }, { "DT", PO(dt), 0, 7, LP_U8 },
    { "AM", PO(am), 0, 1, LP_U8 },  { "SSG", PO(ssg), 0, 15, LP_U8 },
};
static const LabParam o_opl[] = {
    { "AR", PL(ar), 0, 15, LP_U8 }, { "DR", PL(dr), 0, 15, LP_U8 }, { "SL", PL(sl), 0, 15, LP_U8 },
    { "RR", PL(rr), 0, 15, LP_U8 }, { "TL", PL(tl), 0, 63, LP_U8 }, { "KSL", PL(ksl), 0, 3, LP_U8 },
    { "MUL", PL(mul), 0, 15, LP_U8 }, { "KSR", PL(ksr), 0, 1, LP_U8 }, { "EGT", PL(egt), 0, 1, LP_U8 },
    { "VIB", PL(vib), 0, 1, LP_U8 }, { "AM", PL(am), 0, 1, LP_U8 }, { "WS", PL(ws), 0, 7, LP_U8 },     /* 4-7: OPL3 */
};

#define N(a) (int)(sizeof(a) / sizeof(a[0]))

int chiplab_global_params(ChipType t, const LabParam **out)
{
    switch (t) {
    case CHIP_YM2151: *out = g_opm; return N(g_opm);
    case CHIP_YM2612: case CHIP_YM2610: *out = g_opn; return N(g_opn);
    case CHIP_YM2203: *out = g_opn_nolfo; return N(g_opn_nolfo);
    case CHIP_YM3812: *out = g_opl; return N(g_opl);
    case CHIP_AY8910: *out = g_ay; return N(g_ay);
    case CHIP_SN76489: *out = g_sn; return N(g_sn);
    case CHIP_NAMCO_WSG: case CHIP_K051649: *out = g_wave; return N(g_wave);
    default: *out = NULL; return 0;
    }
}

int chiplab_op_params(ChipType t, const LabParam **out, int *ops)
{
    switch (t) {
    case CHIP_YM2151: *out = o_opm; *ops = 4; return N(o_opm);
    case CHIP_YM2612: case CHIP_YM2203: case CHIP_YM2610: *out = o_opn; *ops = 4; return N(o_opn);
    case CHIP_YM3812: *out = o_opl; *ops = 2; return N(o_opl);
    default: *out = NULL; *ops = 0; return 0;
    }
}

int chiplab_operators(const ChipPatch *p, int ops)
{
    return p->chip == CHIP_YM3812 && p->u.opl.four ? 4 : ops;
}

static uint8_t *param_ptr(ChipPatch *p, const LabParam *pr, int op)
{
    uint8_t *base;
    if (op < 0) base = (uint8_t *)p;
    else if (p->chip == CHIP_YM3812) base = (uint8_t *)&p->u.opl.op[op & 3];
    else base = (uint8_t *)&p->u.fm.op[op & 3];
    return base + pr->off;
}

int chiplab_get(const ChipPatch *p, const LabParam *pr, int op)
{
    const uint8_t *q = param_ptr((ChipPatch *)p, pr, op);
    switch (pr->type) {
    case LP_S8: return *(const int8_t *)q;
    case LP_U16: { uint16_t v; memcpy(&v, q, 2); return v; }
    default: return *q;
    }
}

void chiplab_set(ChipPatch *p, const LabParam *pr, int op, int val)
{
    uint8_t *q = param_ptr(p, pr, op);
    if (val < pr->min) val = pr->min;
    if (val > pr->max) val = pr->max;
    /* a voice made four-operator with an empty second pair would be silent: it starts as a copy of the first */
    if (p->chip == CHIP_YM3812 && op < 0 && q == &p->u.opl.four && val && !p->u.opl.op[2].ar && !p->u.opl.op[3].ar) {
        p->u.opl.op[2] = p->u.opl.op[0];
        p->u.opl.op[3] = p->u.opl.op[1];
    }
    switch (pr->type) {
    case LP_S8: *(int8_t *)q = (int8_t)val; break;
    case LP_U16: { uint16_t v = (uint16_t)val; memcpy(q, &v, 2); break; }
    default: *q = (uint8_t)val; break;
    }
}

/* ------------------------------------------------------------------ */
/* PCM chips: pass a sample through the chip's codec ("colour")        */
/* ------------------------------------------------------------------ */
int16_t ila_oki_decode_nibble(int32_t *signal, int *step, int nib);
int     ila_oki_encode_nibble(int32_t *signal, int *step, int16_t sample12);

int chiplab_pcm_color(ChipType t, int16_t *d, uint32_t n)
{
    uint32_t i;
    switch (t) {
    case CHIP_OKIM6295:
    case CHIP_YM2610: {              /* OKI-style 4-bit ADPCM, 12-bit output */
        int32_t sig = 0;
        int step = 0;
        for (i = 0; i < n; i++) {
            int32_t v;
            ila_oki_encode_nibble(&sig, &step, (int16_t)(d[i] >> 4));
            v = sig * 16;
            d[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        return 1;
    }
    case CHIP_SEGAPCM:               /* 8-bit unsigned PCM */
        for (i = 0; i < n; i++) d[i] = (int16_t)(d[i] & 0xFF00);
        return 1;
    case CHIP_QSOUND:                /* 16-bit PCM in, 8-bit sample ROM */
        for (i = 0; i < n; i++) d[i] = (int16_t)(d[i] & 0xFF00);
        return 1;
    case CHIP_K007232:               /* 7-bit PCM */
        for (i = 0; i < n; i++) d[i] = (int16_t)(d[i] & 0xFE00);
        return 1;
    default:
        return 0;
    }
}

/* ------------------------------------------------------------------ */
/* Namco WSG: the waves of a game's sound PROM                         */
/* ------------------------------------------------------------------ */
/* CRC-32 of the sound PROMs MAME knows (the first file of each set's "namco" region: Pac-Man and its many
 * clones and bootlegs, Galaga, Dig Dug, Bosconian, Xevious, Mappy, Grobda, Super Pac-Man, Pac & Pal, Motos,
 * Phozon, Tower of Druaga, Gaplus...). Checksums only: no data of the ROMs */
static const uint32_t wsg_crc[] = {
    0xa9cc86bfu, 0x7a2815b4u, 0x550f06bcu, 0x2d9fbdd8u, 0xc29dea27u, 0x4bad7017u, 0xde2316c6u, 0x16a9166au, 0xad43688fu,
    0x66eb1467u, 0x94782db5u, 0x07104c40u, 0xe0074ee2u, 0x3cb61034u, 0x2accdfb4u, 0x0922b031u, 0x7b1f9b71u, 0x86d92b24u
};
#define WSG_TIMING_PROM 0x77245b66u      /* the second PROM of the Pac-Man / Galaga boards: not waves */

/* 256 bytes of 4-bit values; how rough they are as 8 waves (a colour table jumps much more than a wave) */
static long wsg_rough(const uint8_t *d)
{
    long r = 0;
    int w, i;
    for (i = 0; i < 256; i++) if (d[i] > 15) return -1;
    for (w = 0; w < 8; w++)
        for (i = 0; i < 32; i++) { int a = d[w * 32 + i], b = d[w * 32 + (i + 1) % 32]; r += a > b ? a - b : b - a; }
    return r;
}

int chiplab_wsg_rom(const uint8_t *d, uint32_t len, const char *label, ChipPatch out[8], char *found, int flen, char *msg, int mlen)
{
    uint8_t *prom = NULL;
    uint32_t pl = 0;
    char lb[15];
    int w, i;
    if (found && flen) found[0] = 0;
    if (len == 256 && wsg_rough(d) >= 0) {
        prom = (uint8_t *)malloc(256);
        if (prom) memcpy(prom, d, 256);
        pl = 256;
        if (found && flen) snprintf(found, (size_t)flen, "PROM");
    } else if (len >= 4 && d[0] == 'P' && d[1] == 'K') {
        char name[64], best[64] = "";
        uint32_t crc, size;
        long br = -1;
        int k;
        for (i = 0; !prom && ila_zip_entry(d, len, i, name, sizeof name, &crc, &size); i++) {
            if (size != 256) continue;
            for (k = 0; k < (int)(sizeof wsg_crc / sizeof wsg_crc[0]); k++)
                if (crc == wsg_crc[k]) { prom = ila_zip_extract(d, len, name, &pl); if (found && flen) snprintf(found, (size_t)flen, "%s", name); break; }
        }
        for (i = 0; !prom && ila_zip_entry(d, len, i, name, sizeof name, &crc, &size); i++) {
            uint8_t *m;
            uint32_t ml;
            long r;
            if (size != 256 || crc == WSG_TIMING_PROM || !(m = ila_zip_extract(d, len, name, &ml))) continue;
            r = ml == 256 ? wsg_rough(m) : -1;
            if (r >= 0 && (br < 0 || r < br)) { br = r; snprintf(best, sizeof best, "%s", name); }
            free(m);
        }
        if (!prom && best[0]) {
            prom = ila_zip_extract(d, len, best, &pl);
            if (found && flen) snprintf(found, (size_t)flen, "%s (guessed)", best);
        }
        if (!prom) { snprintf(msg, (size_t)mlen, "no sound PROM in this zip (a clone's may be in its parent's zip)"); return 0; }
    } else {
        snprintf(msg, (size_t)mlen, "not a ROM zip nor a 256-byte sound PROM");
        return 0;
    }
    if (!prom || pl != 256 || wsg_rough(prom) < 0) { free(prom); snprintf(msg, (size_t)mlen, "the sound PROM cannot be read"); return 0; }
    snprintf(lb, sizeof lb, "%s", label && label[0] ? label : "WSG");
    for (w = 0; w < 8; w++) {
        chippatch_default(&out[w], CHIP_NAMCO_WSG);
        for (i = 0; i < 32; i++) out[w].u.wave.wave[i] = (int8_t)(prom[w * 32 + i] * 16 - 128);
        snprintf(out[w].name, sizeof out[w].name, "%s wave %d", lb, w);
    }
    free(prom);
    return 8;
}

int chiplab_to_song(Song *s, int first, const ChipPatch *p, int n, int note, int hold_ms, int rel_ms, uint32_t rate, int *slots)
{
    int k = 0, i = first < 1 ? 1 : first;
    for (; k < n && i <= MAX_INSTR; i++) {
        Instrument *in = &s->instr[i];
        if (in->type != INST_EMPTY || in->name[0] || in->smp.data || in->midi_ch || in->synth) continue;   /* in use */
        instr_clear(in);
        in->volume = 64;
        in->type = INST_CHIP;
        in->patch = p[k];
        snprintf(in->name, sizeof in->name, "%s", p[k].name);
        in->chip_note = (uint8_t)(note + 35);
        in->chip_hold_ms = (uint16_t)hold_ms;
        in->chip_rel_ms = (uint16_t)rel_ms;
        in->chip_rate = rate;
        in->chip_dirty = 1;
        instr_render_chip(in, rate, 1);
        if (slots) slots[k] = i;
        k++;
    }
    return k;
}
