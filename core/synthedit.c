/*
 * IlaMED - editing OctaMED synth / hybrid instruments (see synthedit.h).
 * License: GPL-2.0-or-later
 */
#include "synthedit.h"
#include <stdlib.h>
#include <string.h>

static const int8_t sine32[32] = {
    0, 25, 49, 71, 90, 106, 117, 125, 127, 125, 117, 106, 90, 71, 49, 25,
    0, -25, -49, -71, -90, -106, -117, -125, -127, -125, -117, -106, -90, -71, -49, -25
};

int syned_type(const Instrument *in)
{
    if (!in->synth) return SYNED_SAMPLE;
    return in->synth->hybrid ? SYNED_HYBRID : SYNED_SYNTH;
}

static void default_tables(MedSynth *m)
{
    memset(m->vol_tbl, 0, sizeof(m->vol_tbl));
    memset(m->wf_tbl, 0, sizeof(m->wf_tbl));
    m->vol_tbl[0] = 0x40; m->vol_tbl[1] = 0xFF;      /* OctaMED's new synthsound: 40 END / 00 END */
    m->wf_tbl[0] = 0x00; m->wf_tbl[1] = 0xFF;
    m->vol_len = m->wf_len = 128;
    m->vol_speed = m->wf_speed = 1;
}

int syned_set_type(Instrument *in, int type)
{
    MedSynth *m = in->synth;
    if (type == SYNED_SAMPLE) {
        medsynth_free(in->synth);
        in->synth = NULL;
        return 1;
    }
    if (!m) {
        m = medsynth_new();
        if (!m) return 0;
        default_tables(m);
    }
    if (type == SYNED_SYNTH && (!in->synth || m->hybrid || !in->smp.data)) {
        /* waveform 0: a 32-byte sine, looped */
        int16_t w[32];
        int k;
        for (k = 0; k < 32; k++) w[k] = (int16_t)(sine32[k] * 256);
        if (!instr_set_sample(in, w, 32, in->smp.base_rate ? in->smp.base_rate : 8363)) {
            if (m != in->synth) medsynth_free(m);
            return 0;
        }
        in->smp.loop_start = 0; in->smp.loop_len = 32; in->smp.bits = 8;
    }
    if (type == SYNED_HYBRID && !in->smp.data) {      /* a hybrid needs a sample */
        if (m != in->synth) medsynth_free(m);
        return 0;
    }
    m->hybrid = type == SYNED_HYBRID;
    in->synth = m;
    if (in->type == INST_EMPTY) in->type = INST_SAMPLE;
    if (!in->volume) in->volume = 64;
    syned_rebuild(in);
    return 1;
}

uint8_t *syned_table(MedSynth *m, int seq) { return seq ? m->wf_tbl : m->vol_tbl; }

static int tlen(const MedSynth *m, int seq) { return seq ? m->wf_len : m->vol_len; }

int syned_lines(const MedSynth *m, int seq)
{
    uint8_t role[128];
    int end = medsynth_roles(seq ? m->wf_tbl : m->vol_tbl, tlen(m, seq), seq == 0, role);
    return end < tlen(m, seq) ? end + 1 : end;
}

/* jump levels that point into table 'seq': JMP in it, JWS / JVS (FA) in the other one.
 * A level > pos moves by delta; one inside a deleted range lands on pos. */
static void fix_jumps(MedSynth *m, int seq, int pos, int delta)
{
    int s;
    for (s = 0; s < 2; s++) {
        uint8_t *t = syned_table(m, s), role[128];
        int n = tlen(m, s), i;
        medsynth_roles(t, n, s == 0, role);
        for (i = 0; i + 1 < n; i++) {
            int v;
            if (role[i] != MSR_CMD || role[i + 1] != MSR_ARG) continue;
            if (!((s == seq && t[i] == 0xFE) || (s != seq && t[i] == 0xFA))) continue;
            v = t[i + 1];
            if (delta > 0 && v > pos) v += delta;
            else if (delta < 0 && v > pos) v = v + delta < pos ? pos : v + delta;
            if (v > 127) v = 127;
            t[i + 1] = (uint8_t)v;
        }
    }
}

static void table_ins(MedSynth *m, int seq, int pos, uint8_t b)
{
    uint8_t *t = syned_table(m, seq);
    int n = tlen(m, seq);
    memmove(t + pos + 1, t + pos, (size_t)(n - pos - 1));
    t[pos] = b;
}

static void table_del(MedSynth *m, int seq, int pos, int cnt)
{
    uint8_t *t = syned_table(m, seq);
    int n = tlen(m, seq);
    memmove(t + pos, t + pos + cnt, (size_t)(n - pos - cnt));
    memset(t + n - cnt, 0, (size_t)cnt);
}

int syned_insert(MedSynth *m, int seq, int pos)
{
    int lines = syned_lines(m, seq);
    if (pos < 0 || pos >= lines || lines > SYNED_MAX_LINES) return 0;
    if (seq ? m->wf_len < 128 : m->vol_len < 128) { if (seq) m->wf_len = 128; else m->vol_len = 128; }
    table_ins(m, seq, pos, 0);
    fix_jumps(m, seq, pos, 1);
    return 1;
}

int syned_delete(MedSynth *m, int seq, int pos)
{
    uint8_t *t = syned_table(m, seq), role[128];
    int n = tlen(m, seq), end = medsynth_roles(t, n, seq == 0, role), cnt = 1;
    if (pos < 0 || pos >= end) return 0;                       /* END (and after) stays */
    if (role[pos] == MSR_ARG) pos--;
    if (role[pos] == MSR_CMD && medsynth_cmd_has_arg(t[pos], seq == 0) && pos + 1 < end) cnt = 2;
    table_del(m, seq, pos, cnt);
    fix_jumps(m, seq, pos, -cnt);
    return 1;
}

int syned_set_value(MedSynth *m, int seq, int pos, int v)
{
    uint8_t *t = syned_table(m, seq), role[128];
    int n = tlen(m, seq), end = medsynth_roles(t, n, seq == 0, role);
    if (pos < 0 || pos >= end || v < 0 || v > 255) return 0;
    if (role[pos] == MSR_CMD) {                                 /* the command becomes a plain value */
        if (medsynth_cmd_has_arg(t[pos], seq == 0) && pos + 1 < end) { table_del(m, seq, pos + 1, 1); fix_jumps(m, seq, pos + 1, -1); }
        if (v >= 0xF0) v = 0;
    } else if (role[pos] == MSR_VALUE || role[pos] == MSR_ARPVAL) {
        if (v >= 0x80 && role[pos] == MSR_ARPVAL) v &= 0x7F;    /* would end the ARP list */
        if (v >= 0xF0) v &= 0x7F;                               /* would read as a command */
    }
    t[pos] = (uint8_t)v;
    return 1;
}

int syned_set_cmd(MedSynth *m, int seq, int pos, int cmd)
{
    uint8_t *t = syned_table(m, seq), role[128];
    int n = tlen(m, seq), end = medsynth_roles(t, n, seq == 0, role), had_arg, want_arg;
    if (pos < 0 || pos >= end || cmd < 0xF0 || cmd == 0xFF) return 0;
    if (role[pos] == MSR_ARG || role[pos] == MSR_ARPVAL || role[pos] == MSR_ARPEND) {
        if (role[pos] == MSR_ARPEND && cmd == 0xFD) { t[pos] = 0xFD; return 1; }
        if (role[pos] != MSR_ARPVAL) return 0;                  /* a level stays a level */
    }
    had_arg = role[pos] == MSR_CMD && medsynth_cmd_has_arg(t[pos], seq == 0) && pos + 1 < end;
    want_arg = medsynth_cmd_has_arg(cmd, seq == 0);
    if (want_arg && !had_arg) {
        if (syned_lines(m, seq) > SYNED_MAX_LINES) return 0;
        table_ins(m, seq, pos + 1, 0);
        fix_jumps(m, seq, pos + 1, 1);
    } else if (!want_arg && had_arg) {
        table_del(m, seq, pos + 1, 1);
        fix_jumps(m, seq, pos + 1, -1);
    }
    t[pos] = (uint8_t)cmd;
    return 1;
}

int syned_key_cmd(int ch, int seq)
{
    switch (ch) {
    case 'h': return 0xFB;
    case 'j': return 0xFE;
    case 'J': return 0xFA;
    case 'w': return 0xF1;
    case 's': return 0xF0;
    case 'd': return 0xF2;
    case 'u': return 0xF3;
    }
    if (seq == 0) {
        if (ch == 'e') return 0xF4;
        if (ch == 'E') return 0xF5;
    } else {
        switch (ch) {
        case 'r': return 0xF6;
        case 'a': return 0xFC;
        case 'e': return 0xFD;
        case 'v': return 0xF4;
        case 'V': return 0xF5;
        case 'W': return 0xF7;
        }
    }
    return -1;
}

/* ---------------- waveforms ---------------- */
int syned_wave(Instrument *in, int w, int16_t **data, uint32_t *len)
{
    MedSynth *m = in->synth;
    if (!m || w < 0 || w >= m->nwaves) return 0;
    if (w == 0) { *data = in->smp.data; *len = in->smp.length; return in->smp.data != NULL; }
    *data = m->wave[w]; *len = m->wlen[w];
    return m->wave[w] != NULL;
}

static int16_t *resized(int16_t *d, uint32_t old, uint32_t len)
{
    int16_t *n = (int16_t *)malloc(len * sizeof(int16_t));
    uint32_t k;
    if (!n) return NULL;
    for (k = 0; k < len; k++) n[k] = (d && k < old) ? d[k] : 0;
    return n;
}

int syned_set_wave_len(Instrument *in, int w, uint32_t len)
{
    MedSynth *m = in->synth;
    int16_t *n;
    if (!m || w < 0 || w >= m->nwaves || (w == 0 && m->hybrid)) return 0;
    if (len < 2) len = 2;
    if (len > SYNED_WAVE_MAX) len = SYNED_WAVE_MAX;
    len &= ~1u;
    if (w == 0) {
        n = resized(in->smp.data, in->smp.length, len);
        if (!n) return 0;
        free(in->smp.data);
        in->smp.data = n; in->smp.length = len; in->smp.loop_start = 0; in->smp.loop_len = len;
    } else {
        n = resized(m->wave[w], m->wlen[w], len);
        if (!n) return 0;
        free(m->wave[w]);
        m->wave[w] = n; m->wlen[w] = len;
    }
    return 1;
}

int syned_preset(Instrument *in, int w, int kind)
{
    int16_t *d;
    uint32_t len, k;
    static uint32_t seed = 0x1234567u;
    if (!syned_wave(in, w, &d, &len) || (w == 0 && in->synth->hybrid)) return 0;
    for (k = 0; k < len; k++) {
        double x = (double)k / len;            /* 0 .. 1 */
        int v;
        switch (kind) {
        case SYNED_SINE: {
            /* sine from the 32-entry table, interpolated */
            double p = x * 32, f = p - (int)p;
            int a = sine32[(int)p & 31], b = sine32[((int)p + 1) & 31];
            v = (int)(a + (b - a) * f + (a + (b - a) * f >= 0 ? 0.5 : -0.5));
            break;
        }
        case SYNED_SAW:      v = (int)(127 - x * 255); break;
        case SYNED_RAMP:     v = (int)(-128 + x * 255); break;
        case SYNED_SQUARE:   v = x < 0.5 ? 127 : -128; break;
        case SYNED_TRIANGLE: v = x < 0.5 ? (int)(-128 + x * 2 * 255) : (int)(127 - (x - 0.5) * 2 * 255); break;
        case SYNED_NOISE:    seed = seed * 1103515245u + 12345u; v = (int)((seed >> 16) & 0xFF) - 128; break;
        default:             v = 0; break;
        }
        if (v > 127) v = 127;
        if (v < -128) v = -128;
        d[k] = (int16_t)(v * 256);             /* 8-bit, as OctaMED and the .ilmd save */
    }
    return 1;
}

int syned_add_wave(Instrument *in, int copy_of)
{
    MedSynth *m = in->synth;
    int16_t *src = NULL, *n;
    uint32_t len = 32, k;
    if (!m || m->nwaves >= MEDSYN_MAX_WAVES) return -1;
    if (copy_of >= 0 && syned_wave(in, copy_of, &src, &len) && !(copy_of == 0 && m->hybrid)) {
        if (len > SYNED_WAVE_MAX) len = SYNED_WAVE_MAX;
    } else { src = NULL; len = 32; }
    n = (int16_t *)malloc(len * sizeof(int16_t));
    if (!n) return -1;
    for (k = 0; k < len; k++) n[k] = src ? src[k] : 0;
    m->wave[m->nwaves] = n;
    m->wlen[m->nwaves] = len;
    return m->nwaves++;
}

int syned_del_wave(Instrument *in, int w)
{
    MedSynth *m = in->synth;
    int k;
    if (!m || w < 1 || w >= m->nwaves) return 0;
    free(m->wave[w]);
    for (k = w; k + 1 < m->nwaves; k++) { m->wave[k] = m->wave[k + 1]; m->wlen[k] = m->wlen[k + 1]; }
    m->nwaves--;
    m->wave[m->nwaves] = NULL; m->wlen[m->nwaves] = 0;
    return 1;
}

void syned_rebuild(Instrument *in)
{
    if (in->synth) medsynth_build(in->synth, in->hold, in->decay);
}
