/*
 * IlaMED - OctaMED synth / hybrid instruments (see medsynth.h).
 * Event translation and tick rules follow OpenMPT's Load_med.cpp
 * (TranslateMEDSynthScript) and InstrumentSynth.cpp (BSD-3).
 * License: GPL-2.0-or-later
 */
#include "medsynth.h"
#include <stdlib.h>
#include <string.h>

enum {
    EV_MARKER = 1, EV_STOP, EV_JUMP, EV_DELAY, EV_SPEED, EV_ARPDEF, EV_JSCRIPT, EV_ENV,
    EV_PITCHRESET, EV_VOL, EV_WAVE, EV_VIBSPEED, EV_VIBDEPTH, EV_VOLSTEP, EV_PERSTEP, EV_HOLDDECAY
};

static const int8_t sine64[64] = {
    0,12,25,37,49,60,71,81,90,98,106,112,117,122,125,126,
    127,126,125,122,117,112,106,98,90,81,71,60,49,37,25,12,
    0,-12,-25,-37,-49,-60,-71,-81,-90,-98,-106,-112,-117,-122,-125,-126,
    -127,-126,-125,-122,-117,-112,-106,-98,-90,-81,-71,-60,-49,-37,-25,-12
};

MedSynth *medsynth_new(void)
{
    MedSynth *m = (MedSynth *)calloc(1, sizeof(MedSynth));
    if (m) { m->nwaves = 1; m->vol_speed = m->wf_speed = 1; }
    return m;
}

void medsynth_free(MedSynth *m)
{
    int i;
    if (!m) return;
    for (i = 1; i < MEDSYN_MAX_WAVES; i++) free(m->wave[i]);
    free(m);
}

/* ---------------- translation ---------------- */
static void add(MedSynth *m, int s, uint8_t type, uint8_t u8, uint16_t u16, int16_t i16, uint8_t b1, uint8_t b2)
{
    MedSynEv *e;
    if (m->nev[s] >= MEDSYN_MAX_EV) return;
    e = &m->ev[s][m->nev[s]++];
    e->type = type; e->u8 = u8; e->u16 = u16; e->i16 = i16; e->b1 = b1; e->b2 = b2;
}

static int is_jump(uint8_t t) { return t == EV_JUMP || t == EV_HOLDDECAY; }

/* ---------------- table bytes ---------------- */
int medsynth_cmd_has_arg(int b, int vol)
{
    switch (b) {
    case 0xFE: case 0xFA: case 0xF5: case 0xF4: case 0xF3: case 0xF2: case 0xF1: case 0xF0: return 1;
    case 0xF7: return !vol;
    }
    return 0;
}

const char *medsynth_cmd_name(int b, int vol)
{
    switch (b) {
    case 0xFF: return "END";
    case 0xFE: return "JMP";
    case 0xFD: return "ARE";
    case 0xFC: return "ARP";
    case 0xFB: return "HLT";
    case 0xFA: return vol ? "JWS" : "JVS";
    case 0xF7: return vol ? NULL : "VWF";
    case 0xF6: return vol ? NULL : "RES";
    case 0xF5: return vol ? "EN2" : "VBS";
    case 0xF4: return vol ? "EN1" : "VBD";
    case 0xF3: return "CHU";
    case 0xF2: return "CHD";
    case 0xF1: return "WAI";
    case 0xF0: return "SPD";
    }
    return NULL;
}

int medsynth_roles(const uint8_t *tbl, int n, int vol, uint8_t *role)
{
    int pos = 0, end = n;
    while (pos < n) {
        uint8_t b = tbl[pos];
        if (b == 0xFC) {                        /* ARP: notes up to (and eating) the first byte >= 0x80 */
            role[pos++] = MSR_CMD;
            while (pos < n) {
                if (tbl[pos] >= 0x80) { role[pos++] = MSR_ARPEND; break; }
                role[pos++] = MSR_ARPVAL;
            }
            continue;
        }
        if (medsynth_cmd_name(b, vol) || b == 0xF7 || b == 0xF6) {
            if (b == 0xFF && end == n) end = pos;
            role[pos++] = MSR_CMD;
            if (medsynth_cmd_has_arg(b, vol) && pos < n) role[pos++] = MSR_ARG;
            continue;
        }
        role[pos++] = MSR_VALUE;
    }
    return end;
}

static void translate(MedSynth *m, int s, const uint8_t *tbl, int n, int speed, int hold, int decay)
{
    int vol = s == 0, pos = 0, i;
    uint16_t marker_of[129];
    uint8_t role[128];
    m->nev[s] = 0;
    add(m, s, EV_SPEED, (uint8_t)speed, 0, 0, 1, 0);
    if (hold && vol) add(m, s, EV_HOLDDECAY, (uint8_t)hold, (uint16_t)decay, 0, 0, 0);
    for (i = 0; i <= 128; i++) marker_of[i] = MEDSYN_STOP;
    medsynth_roles(tbl, n, vol, role);
    while (pos < n) {
        uint8_t b = tbl[pos];
        int arg = pos + 1 < n ? tbl[pos + 1] : 0;      /* a level past the table end reads as 0 */
        marker_of[pos] = m->nev[s];
        add(m, s, EV_MARKER, 0, (uint16_t)pos, 0, 0, 0);
        if (role[pos] == MSR_VALUE) {
            if (vol && b <= 64) add(m, s, EV_VOL, b, 0, 0, 0, 0);
            else if (!vol) add(m, s, EV_WAVE, b, 0, 0, 0, 0);
            pos++;
            continue;
        }
        /* a command */
        switch (b) {
        case 0xFF: case 0xFB: add(m, s, EV_STOP, 0, 0, 0, 0, 0); break;
        case 0xFE: add(m, s, EV_JUMP, 0, (uint16_t)arg, 0, 0, 0); break;
        case 0xFC: {
            int first = m->nev[s], cnt = 0;
            pos++;
            while (pos < n && role[pos] == MSR_ARPVAL) { add(m, s, EV_ARPDEF, tbl[pos], 0, 0, 0, 0); cnt++; pos++; }
            if (pos < n) pos++;                        /* the byte that ended the list */
            if (cnt) m->ev[s][first].u16 = (uint16_t)cnt;
            continue;
        }
        case 0xFA: add(m, s, EV_JSCRIPT, (uint8_t)(vol ? 1 : 0), (uint16_t)arg, 0, 0, 0); break;
        case 0xF7: if (!vol) add(m, s, EV_ENV, (uint8_t)arg, 0, 0, 1, 0); break;
        case 0xF6: if (!vol) add(m, s, EV_PITCHRESET, 0, 0, 0, 0, 0); break;
        case 0xF5:
            if (vol) add(m, s, EV_ENV, (uint8_t)arg, 0, 0, 1, 1);
            else add(m, s, EV_VIBSPEED, (uint8_t)arg, 0, 0, 0, 0);
            break;
        case 0xF4:
            if (vol) add(m, s, EV_ENV, (uint8_t)arg, 0, 0, 0, 1);
            else add(m, s, EV_VIBDEPTH, (uint8_t)arg, 0, 0, 0, 0);
            break;
        case 0xF3: add(m, s, vol ? EV_VOLSTEP : EV_PERSTEP, 0, 0, (int16_t)arg, 0, 0); break;
        case 0xF2: add(m, s, vol ? EV_VOLSTEP : EV_PERSTEP, 0, 0, (int16_t)-arg, 0, 0); break;
        case 0xF1: add(m, s, EV_DELAY, 0, (uint16_t)((arg > 1 ? arg : 1) - 1), 0, 0, 0); break;
        case 0xF0: add(m, s, EV_SPEED, (uint8_t)arg, 0, 0, 0, 0); break;
        }
        pos += medsynth_cmd_has_arg(b, vol) ? 2 : 1;
    }
    /* jump targets: byte position -> first marker at or after it */
    for (i = 0; i < m->nev[s]; i++) {
        MedSynEv *e = &m->ev[s][i];
        int k, t = MEDSYN_STOP;
        if (!is_jump(e->type)) continue;
        for (k = e->u16; k < 128; k++) if (marker_of[k] != MEDSYN_STOP) { t = marker_of[k]; break; }
        e->u16 = (uint16_t)t;
    }
}

void medsynth_build(MedSynth *m, int hold, int decay)
{
    if (m->vol_len > 128) m->vol_len = 128;
    if (m->wf_len > 128) m->wf_len = 128;
    translate(m, 0, m->vol_tbl, m->vol_len, m->vol_speed, hold, decay);
    translate(m, 1, m->wf_tbl, m->wf_len, m->wf_speed, 0, 0);
}

/* ---------------- playing ---------------- */
static void script_reset(MedSynScript *s)
{
    memset(s, 0, sizeof(*s));
    s->cur = MEDSYN_STOP;
    s->step_speed = 1;
    s->vol_factor = 16384;
    s->vib_env = -1;
    s->arp_off = MEDSYN_STOP;
    s->hold = -1;
    s->decay = MEDSYN_STOP;
    s->vol_env = -1;
}

void medsynth_trigger(MedSynState *st)
{
    /* a synth note after a synth note keeps the volume until the table sets one
     * (OctaMED 1.03c: an EN1 table at speed 3 starts from the previous note's level) */
    int32_t keep = st->active ? st->sc[0].vol_factor : 16384;
    script_reset(&st->sc[0]);
    st->sc[0].vol_factor = keep;
    script_reset(&st->sc[1]);
    st->active = 1;
    st->wave = -1;
    st->wave_changed = 0;
}

static void jump_to(const MedSynth *m, int s, MedSynScript *sc, int pos)
{
    int i;
    for (i = 0; i < m->nev[s]; i++)
        if (m->ev[s][i].type == EV_MARKER && m->ev[s][i].u16 >= pos) { sc->next = (uint16_t)i; sc->ticks_remain = 0; return; }
}

void medsynth_jump(const MedSynth *m, MedSynState *st, int pos, int fresh)
{
    MedSynScript *sc = &st->sc[1];
    /* the script did not run yet: at least its first SPD must */
    if (fresh && sc->next == 0 && m->nev[1] && m->ev[1][0].type == EV_SPEED) {
        sc->step_speed = m->ev[1][0].u8;
        sc->steps_remain = 0;
    }
    jump_to(m, 1, sc, pos);
}

/* signed 8-bit value of waveform w at pos (envelopes), 0 if not there */
static int env_value(const MedSynth *m, int w, int pos, const int16_t *w0, uint32_t w0len)
{
    const int16_t *d;
    uint32_t len;
    if (w < 0 || w >= m->nwaves) return 0;
    if (w == 0) { d = w0; len = w0len; } else { d = m->wave[w]; len = m->wlen[w]; }
    if (!d || pos < 0 || (uint32_t)pos >= len) return 0;
    return d[pos] >> 8;
}

/* returns 1 when the tick ends here */
static int eval(const MedSynth *m, MedSynState *st, int s, const MedSynEv *e)
{
    MedSynScript *sc = &st->sc[s];
    switch (e->type) {
    case EV_STOP: sc->next = MEDSYN_STOP; return 1;
    case EV_JUMP: sc->next = e->u16; return 0;
    case EV_DELAY: sc->ticks_remain = e->u16; return 1;
    case EV_SPEED: sc->step_speed = e->u8; if (e->b1) sc->steps_remain = (uint8_t)(sc->step_speed ? sc->step_speed - 1 : 0); return 0;
    case EV_MARKER: return 0;
    case EV_ARPDEF:
        if (!e->u16) return 0;
        sc->next = (uint16_t)(sc->cur + e->u16);
        sc->arp_off = sc->cur;
        sc->arp_pos = 0;
        return 1;
    case EV_JSCRIPT:
        if (e->u8 < 2) { jump_to(m, e->u8, &st->sc[e->u8], e->u16); st->sc[e->u8].steps_remain = 0; }
        return 0;
    case EV_ENV:
        if (e->b2) sc->vol_env = (e->u8 & 0x3F) | (e->b1 ? 0x80 : 0);
        else sc->vib_env = e->u8;
        sc->vol_env_pos = 0;
        return 0;
    case EV_PITCHRESET: sc->semi = 0; sc->period_add = 0; sc->ticks_remain = 0; return 1;
    case EV_VOL: sc->vol_factor = e->u8 * 256; return 1;
    case EV_WAVE:
        if (e->u8 < m->nwaves && st->wave != e->u8) { st->wave = e->u8; st->wave_changed = 1; }
        return 1;
    case EV_VIBSPEED: sc->vib_speed = e->u8; return 0;
    case EV_VIBDEPTH: sc->vib_depth = e->u8; return 0;
    case EV_VOLSTEP: sc->vol_step = e->i16 * 256; return 0;
    case EV_PERSTEP: sc->period_step = e->i16; return 0;   /* Amiga period units */
    case EV_HOLDDECAY: sc->hold = e->u8; sc->decay = e->u16; return 0;
    }
    return 0;
}

static void script_tick(const MedSynth *m, MedSynState *st, int s, const int16_t *w0, uint32_t w0len)
{
    MedSynScript *sc = &st->sc[s];
    int n = m->nev[s];
    if (!n) return;
    if (sc->hold >= 0) {
        if (!sc->hold--) sc->next = sc->decay;
    }
    if (sc->step_speed && !sc->steps_remain--) {
        sc->steps_remain = (uint8_t)(sc->step_speed - 1);     /* MED: before a SPD on this very step */
        if (sc->vol_step) { sc->vol_factor += sc->vol_step; if (sc->vol_factor < 0) sc->vol_factor = 0; if (sc->vol_factor > 16384) sc->vol_factor = 16384; }
        if (sc->period_step) sc->period_add -= sc->period_step;
        if (sc->ticks_remain) sc->ticks_remain--;
        else {
            int jumps = 0;
            while (!sc->ticks_remain) {
                const MedSynEv *e;
                sc->cur = sc->next;
                if (sc->cur >= n) break;
                sc->next++;
                e = &m->ev[s][sc->cur];
                if (eval(m, st, s, e)) break;
                if (is_jump(e->type) && jumps++ > 10) break;     /* endless loop in the table */
            }
        }
    }
    /* volume envelope (EN1 / EN2), measured on OctaMED 1.03c: it moves on the last tick of each
     * step (every tick at speed 1, ticks 1, 3, 5... at speed 2), also in the step that sets it;
     * the volume is (sample + 128) / 4 rounded down */
    if (sc->vol_env >= 0 && (!sc->step_speed || sc->steps_remain == 0)) {
        int v = (env_value(m, sc->vol_env & 0x7F, sc->vol_env_pos, w0, w0len) + 128) >> 2;
        sc->vol_factor = (v < 0 ? 0 : v > 64 ? 64 : v) << 8;
        if (sc->vol_env_pos < 127) sc->vol_env_pos++;
        else if (sc->vol_env & 0x80) sc->vol_env_pos = 0;
    }
    if (sc->arp_off < n && m->ev[s][sc->arp_off].u16) {
        int cnt = m->ev[s][sc->arp_off].u16;
        sc->semi = m->ev[s][sc->arp_off + sc->arp_pos].u8;
        sc->arp_pos = (uint8_t)((sc->arp_pos + 1) % cnt);
    }
    if (sc->vib_depth) {
        int off;
        /* the phase moves before it is read (OctaMED 1.03c is one tick ahead of reading first) */
        sc->vib_pos = (sc->vib_pos + sc->vib_speed) % (32 * 16);
        off = sc->vib_pos / 16;
        if (sc->vib_env < 0) sc->vib_value = sine64[(off * 2) % 64];
        else sc->vib_value = env_value(m, sc->vib_env, off, w0, w0len);
    }
}

void medsynth_tick(const MedSynth *m, MedSynState *st, const int16_t *wave0, uint32_t wave0_len)
{
    if (!st->active) return;
    script_tick(m, st, 0, wave0, wave0_len);
    script_tick(m, st, 1, wave0, wave0_len);
}

/* 2^(-k/12) in 16.16, k = 0..127 */
static int32_t semi_factor(int k)
{
    static int32_t tab[128];
    static int ok;
    if (!ok) {
        int i;
        double f = 65536.0;
        for (i = 0; i < 128; i++) { tab[i] = (int32_t)(f + 0.5); f /= 1.0594630943592953; }
        ok = 1;
    }
    if (k < 0) k = 0;
    if (k > 127) k = 127;
    return tab[k];
}

int32_t medsynth_period(const MedSynState *st, int32_t p)
{
    int s;
    if (!st->active) return p;
    for (s = 0; s < 2; s++) {
        const MedSynScript *sc = &st->sc[s];
        if (sc->semi) p = (int32_t)(((int64_t)p * semi_factor(sc->semi)) >> 16);
        p += sc->period_add * 16;
        if (sc->vib_depth) p += sc->vib_value * sc->vib_depth / 16;   /* OpenMPT: value*depth/64 in 1/4 periods */
    }
    if (p < 16) p = 16;
    return p;
}

int medsynth_volume(const MedSynState *st, int vol, int octamed_even)
{
    int32_t f;
    if (!st->active) return vol;
    f = st->sc[0].vol_factor;
    /* OctaMED's Mix player keeps the synth volume in 32 steps: the table volume (0..64) is
     * rounded up to an even value, also when set directly (15 plays as 16; measured on 1.03c) */
    if (octamed_even) f = ((((f + 255) >> 8) + 1) & ~1) << 8;
    if (f > 16384) f = 16384;
    vol = (int)((int64_t)vol * f / 16384);
    vol = (int)((int64_t)vol * st->sc[1].vol_factor / 16384);
    return vol;
}

/* ---------------- .ilmd ---------------- */
uint32_t medsynth_save(const MedSynth *m, IlaBuf *b)
{
    uint32_t start = b->size;
    int i;
    buf_u8(b, m->vol_len); buf_u8(b, m->wf_len); buf_u8(b, m->vol_speed); buf_u8(b, m->wf_speed);
    buf_u8(b, m->hybrid); buf_u8(b, m->nwaves);
    buf_put(b, m->vol_tbl, 128);
    buf_put(b, m->wf_tbl, 128);
    for (i = 1; i < m->nwaves; i++) {
        uint32_t k;
        buf_be32(b, m->wlen[i]);
        for (k = 0; k < m->wlen[i]; k++) buf_u8(b, (uint8_t)(m->wave[i][k] >> 8));   /* synth waveforms are 8-bit */
    }
    return b->size - start;
}

MedSynth *medsynth_load(const uint8_t *d, uint32_t len, int hold, int decay)
{
    MedSynth *m;
    uint32_t off = 6 + 256;
    int i;
    if (len < off) return NULL;
    m = medsynth_new();
    if (!m) return NULL;
    m->vol_len = d[0]; m->wf_len = d[1]; m->vol_speed = d[2]; m->wf_speed = d[3];
    m->hybrid = d[4]; m->nwaves = d[5];
    if (m->nwaves < 1 || m->nwaves > MEDSYN_MAX_WAVES || m->vol_len > 128 || m->wf_len > 128) { medsynth_free(m); return NULL; }
    memcpy(m->vol_tbl, d + 6, 128);
    memcpy(m->wf_tbl, d + 134, 128);
    for (i = 1; i < m->nwaves; i++) {
        uint32_t wl, k;
        if (off + 4 > len) { medsynth_free(m); return NULL; }
        wl = ((uint32_t)d[off] << 24) | ((uint32_t)d[off + 1] << 16) | ((uint32_t)d[off + 2] << 8) | d[off + 3];
        off += 4;
        if (wl > len - off || wl > 0x100000) { medsynth_free(m); return NULL; }
        m->wave[i] = (int16_t *)malloc((wl ? wl : 1) * sizeof(int16_t));
        if (!m->wave[i]) { medsynth_free(m); return NULL; }
        for (k = 0; k < wl; k++) m->wave[i][k] = (int16_t)((int8_t)d[off + k] * 256);
        m->wlen[i] = wl;
        off += wl;
    }
    medsynth_build(m, hold, decay);
    return m;
}
