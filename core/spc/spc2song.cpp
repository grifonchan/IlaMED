/*
 * IlaMED - SNES music (.spc) import
 *
 * The emulator runs the game's own sound program. Every millisecond or two the
 * state of the eight voices is noted (key-ons, envelope, volume, pitch); the
 * samples are decoded from sound RAM when a voice is keyed on. From that:
 * one track per voice, one instrument per sample.
 * The echo becomes the song echo, noise a noise sample, pitch modulated notes samples of their own.
 * License: GPL-2.0-or-later
 */
#include "spc.h"
#include "../ila_math.h"
#include "SNES_SPC.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE      32000
#define STEP      64              /* sample pairs between two looks at the voices (2 ms) */
#define VOICES    8
#define BASE_RATE 8000            /* instrument rate at C-2 */
#define MAX_SECS  600
#define MAX_SMP   MAX_INSTR
#define MAX_PCM   (8192 * 16 * 3)

namespace {

struct State { uint16_t env, pitch; int8_t l, r; };
struct Note { uint32_t t0; int smp; int voice; int baked; };
struct Smp {
    uint32_t hash;
    int rate;                     /* 0 = BASE_RATE */
    int16_t *data;
    uint32_t len, lstart, llen;
    int min_note, max_note, instr;
};

struct Ctx {
    State *st;                    /* nsteps * VOICES */
    uint32_t nsteps;
    Note *notes;
    uint32_t nnotes, cap;
    Smp smp[MAX_SMP];
    int nsmp, lost;
    int used_echo, used_noise, used_pmod;
    int edl, efb, evol, mvol, eon;            /* echo settings at the first echoed note */
    int8_t fir[8];
};

static int run(SNES_SPC *spc, const uint8_t *d, uint32_t size)
{
    if (spc->init() || spc->load_spc(d, (long)size)) return 0;
    spc->clear_echo();
    return 1;
}

/* ---- BRR ---- */
static void brr_block(const uint8_t *ram, uint32_t addr, int16_t *out, int *p1, int *p2)
{
    int head = ram[addr & 0xFFFF], range = head >> 4, filter = (head >> 2) & 3, i;
    for (i = 0; i < 16; i++) {
        int b = ram[(addr + 1 + i / 2) & 0xFFFF];
        int s = (i & 1) ? (b & 15) : (b >> 4);
        int a = *p1, c = *p2;
        if (s >= 8) s -= 16;
        s = range <= 12 ? (s << range) >> 1 : (s < 0 ? -2048 : 0);
        if (filter == 1) s += a + ((-a) >> 4);
        else if (filter == 2) s += a * 2 + ((-a * 3) >> 5) - c + (c >> 4);
        else if (filter == 3) s += a * 2 + ((-a * 13) >> 6) - c + ((c * 3) >> 4);
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        s = (int16_t)(s * 2) >> 1;            /* 15 bits, as the chip */
        *p2 = a;
        *p1 = s;
        out[i] = (int16_t)(s * 2);
    }
}

/* blocks from addr to the one with the end flag; returns their number */
static int brr_blocks(const uint8_t *ram, uint32_t addr, int *looped)
{
    int n;
    for (n = 0; n < 7281; n++) {
        int head = ram[(addr + n * 9) & 0xFFFF];
        if (head & 1) { *looped = (head >> 1) & 1; return n + 1; }
    }
    *looped = 0;
    return n;
}

/* the sample of source srcn, as an index into x->smp (-1: none) */
static int find_sample(Ctx *x, const uint8_t *ram, int dir, int srcn)
{
    uint32_t e = (uint32_t)(dir * 0x100 + srcn * 4) & 0xFFFF;
    uint32_t start = ram[e] | (ram[(e + 1) & 0xFFFF] << 8);
    uint32_t loop = ram[(e + 2) & 0xFFFF] | (ram[(e + 3) & 0xFFFF] << 8);
    int looped, lloop, n, ln = 0, i, k, pass, p1 = 0, p2 = 0;
    uint32_t hash = 2166136261u, len, lstart = 0, llen = 0;
    int16_t *pcm;
    Smp *s;
    n = brr_blocks(ram, start, &looped);
    if (looped) ln = brr_blocks(ram, loop, &lloop);
    for (i = 0; i < n * 9; i++) hash = (hash ^ ram[(start + i) & 0xFFFF]) * 16777619u;
    for (i = 0; i < ln * 9; i++) hash = (hash ^ ram[(loop + i) & 0xFFFF]) * 16777619u;
    for (i = 0; i < x->nsmp; i++) if (x->smp[i].hash == hash) return i;
    if (x->nsmp >= MAX_SMP) { x->lost++; return -1; }
    len = (uint32_t)(n + ln * 3) * 16;
    if (len > MAX_PCM) { ln = 0; len = (uint32_t)n * 16; }
    pcm = (int16_t *)malloc(len * sizeof(int16_t));
    if (!pcm) { x->lost++; return -1; }
    for (i = 0; i < n; i++) brr_block(ram, start + i * 9, pcm + i * 16, &p1, &p2);
    len = (uint32_t)n * 16;
    if (ln) {
        /* the loop: when it is the tail of the sample it is repeated once more, so that the
         * filter has settled in the pass that loops; otherwise it is appended three times */
        int tail = loop >= start && loop < start + n * 9 && (loop - start) % 9 == 0;
        for (pass = 0; pass < (tail ? 1 : 3); pass++) {
            for (k = 0; k < ln; k++) brr_block(ram, loop + k * 9, pcm + len + k * 16, &p1, &p2);
            len += (uint32_t)ln * 16;
        }
        llen = (uint32_t)ln * 16;
        lstart = len - llen;
    }
    s = &x->smp[x->nsmp];
    s->hash = hash; s->rate = 0; s->data = pcm; s->len = len; s->lstart = lstart; s->llen = llen;
    s->min_note = 1000; s->max_note = -1000; s->instr = 0;
    return x->nsmp++;
}

/* the chip's noise generator, as a looped sample played at the noise clock */
static int noise_sample(Ctx *x)
{
    const uint32_t hash = 0x4E4F4953u, len = 0x7FFF;
    int i, lfsr = 0x4000;
    int16_t *pcm;
    Smp *s;
    for (i = 0; i < x->nsmp; i++) if (x->smp[i].hash == hash) return i;
    if (x->nsmp >= MAX_SMP || !(pcm = (int16_t *)malloc(len * sizeof(int16_t)))) { x->lost++; return -1; }
    for (i = 0; i < (int)len; i++) {
        int fb = (lfsr << 13) ^ (lfsr << 14);
        lfsr = (fb & 0x4000) ^ (lfsr >> 1);
        pcm[i] = (int16_t)(lfsr * 2);
    }
    s = &x->smp[x->nsmp];
    s->hash = hash; s->rate = 0; s->data = pcm; s->len = len; s->lstart = 0; s->llen = len;
    s->min_note = 1000; s->max_note = -1000; s->instr = 0;
    return x->nsmp++;
}

/* the pitch register that plays a sample at the noise clock (FLG bits 0-4) */
static int noise_pitch(int flg)
{
    static const uint16_t hz[32] = { 1, 16, 21, 25, 31, 42, 50, 63, 83, 100, 125, 167, 200, 250, 333, 400, 500,
                                     667, 800, 1000, 1300, 1600, 2000, 2700, 3200, 4000, 5300, 6400, 8000, 10700, 16000, 32000 };
    int p = hz[flg & 31] * 4096 / RATE;
    return p > 0x3FFF ? 0x3FFF : p ? p : 1;
}

/* a pitch modulated note cannot be written as pitches: its sound, as it leaves the voice
 * (envelope included), becomes a sample of its own */
#define BAKE_MAX (RATE * 4)
struct Bake { int16_t *buf; uint32_t len; int note; };

static void bake_end(Ctx *x, Bake *b)
{
    uint32_t i, hash = 2166136261u;
    int k;
    if (!b->buf) return;
    while (b->len > 16 && !b->buf[b->len - 1]) b->len--;
    for (i = 0; i < b->len; i++) hash = (hash ^ (uint16_t)b->buf[i]) * 16777619u;
    for (k = 0; k < x->nsmp; k++) if (x->smp[k].hash == hash && x->smp[k].rate) break;
    if (k == x->nsmp && x->nsmp < MAX_SMP) {
        Smp *s = &x->smp[x->nsmp];
        int16_t *pcm = (int16_t *)realloc(b->buf, (b->len ? b->len : 1) * sizeof(int16_t));
        s->hash = hash; s->rate = RATE; s->data = pcm ? pcm : b->buf; s->len = b->len; s->lstart = s->llen = 0;
        s->min_note = 1000; s->max_note = -1000; s->instr = 0;
        x->nsmp++;
    } else {
        free(b->buf);
        if (k == x->nsmp) { x->lost++; k = x->notes[b->note].smp; x->notes[b->note].baked = 0; }
    }
    x->notes[b->note].smp = k;
    b->buf = NULL;
}

static void (*progress_cb)(void *, int);
static void *progress_ud;

static int capture(Ctx *x, SNES_SPC *spc, uint32_t nsteps)
{
    int shown = -1;
    SPC_DSP &dsp = spc->ila_dsp();
    short out[STEP * 2];
    uint32_t t;
    int v;
    Bake bake[VOICES];
    static int16_t tap[VOICES][STEP + 8];
    memset(bake, 0, sizeof(bake));
    dsp.ila_tap_start(&tap[0][0], STEP + 8);
    for (t = 0; t < nsteps; t++) {
        int kon;
        int got;
        if (progress_cb) {
            const int pc = (int)((uint64_t)t * 100 / nsteps);
            if (pc != shown) shown = pc, progress_cb(progress_ud, pc);
        }
        if (spc->play(STEP * 2, out)) break;
        kon = dsp.take_kon();
        got = dsp.ila_tap_take();
        for (v = 0; v < VOICES; v++)
            if (bake[v].buf) {
                int n = bake[v].len + got > BAKE_MAX ? (int)(BAKE_MAX - bake[v].len) : got;
                memcpy(bake[v].buf + bake[v].len, tap[v], n * sizeof(int16_t));
                bake[v].len += n;
            }
        for (v = 0; v < VOICES; v++) {
            State *s = &x->st[t * VOICES + v];
            s->env = (uint16_t)dsp.voice_env(v);
            s->l = (int8_t)dsp.read(v * 16 + 0);
            s->r = (int8_t)dsp.read(v * 16 + 1);
            s->pitch = (uint16_t)((dsp.read(v * 16 + 2) | (dsp.read(v * 16 + 3) << 8)) & 0x3FFF);
            int noise = (dsp.read(0x3D) >> v) & 1;
            if (noise) s->pitch = (uint16_t)noise_pitch(dsp.read(0x6C));
            if (!(kon & (1 << v))) continue;
            int pmod = v && (dsp.read(0x2D) & (1 << v));
            bake_end(x, &bake[v]);
            if (noise) x->used_noise = 1;
            if (pmod) x->used_pmod = 1;
            if (!x->used_echo && (dsp.read(0x4D) & (1 << v)) && (dsp.read(0x2C) || dsp.read(0x3C))) {
                int k, l = (int8_t)dsp.read(0x2C), r = (int8_t)dsp.read(0x3C);
                int ml = (int8_t)dsp.read(0x0C), mr = (int8_t)dsp.read(0x1C);
                x->used_echo = 1;
                for (k = 0; k < 8; k++) x->fir[k] = (int8_t)dsp.read(k * 16 + 0x0F);
                x->eon = dsp.read(0x4D);
                x->edl = dsp.read(0x7D) & 15;
                x->efb = (int8_t)dsp.read(0x0D);
                x->evol = ((l < 0 ? -l : l) + (r < 0 ? -r : r)) / 2;
                x->mvol = ((ml < 0 ? -ml : ml) + (mr < 0 ? -mr : mr)) / 2;
            }
            if (x->nnotes >= x->cap) {
                uint32_t c = x->cap ? x->cap * 2 : 1024;
                Note *n = (Note *)realloc(x->notes, c * sizeof(Note));
                if (!n) return 0;
                x->notes = n; x->cap = c;
            }
            Note *n = &x->notes[x->nnotes];
            n->t0 = t; n->voice = v;
            n->baked = 0;
            n->smp = noise ? noise_sample(x) : find_sample(x, spc->ila_ram(), dsp.read(0x5D), dsp.read(v * 16 + 4));
            if (n->smp < 0) continue;
            if (pmod && x->nsmp < MAX_SMP - 64) {     /* leave room for ordinary samples */
                bake[v].buf = (int16_t *)malloc(BAKE_MAX * sizeof(int16_t));
                bake[v].len = 0; bake[v].note = (int)x->nnotes;
                n->baked = bake[v].buf != NULL;
            }
            x->nnotes++;
        }
    }
    for (v = 0; v < VOICES; v++) bake_end(x, &bake[v]);
    dsp.ila_tap_start(0, 0);
    x->nsteps = t;
    return 1;
}

/* the row length (in steps) on which the key-ons fall best; the longest of the good ones */
static double find_grid(const Ctx *x)
{
    const double lo = 640.0 / STEP, hi = 2500.0 / STEP;
    double best = -1e9, u, pick = hi;
    uint32_t i, n = x->nnotes > 600 ? 600 : x->nnotes;
    int pass;
    for (pass = 0; pass < 2; pass++)
        for (u = lo; u <= hi; u += 0.02) {
            /* fraction of key-ons within 2.5 steps (5 ms) of a row */
            int hit = 0;
            double score;
            for (i = 0; i < n; i++) {
                double q = (x->notes[i].t0 - x->notes[0].t0) / u, f = q - ila_floor(q + 0.5);
                if (f < 0) f = -f;
                if (f * u <= 2.5) hit++;
            }
            score = (double)hit / n - 5.0 / u;        /* minus what chance would give */
            if (!pass) { if (score > best) best = score; }
            else if (score >= best * 0.92) pick = u;
        }
    return pick;
}

static void pitch_to_note(int pitch, int *note, int *ft)
{
    double semis = 12.0 * ila_log2((pitch ? pitch : 1) * (RATE / 4096.0) / BASE_RATE) + NOTE_BASE;
    int q8 = (int)ila_floor(semis * 8.0 + 0.5);
    *note = (int)ila_floor((q8 + 4) / 8.0);
    *ft = q8 - *note * 8;
}

/* scale: the song's loudest voice is written as 64 (the mix gain makes up for it) */
static int level(const State *s, int env, double scale)
{
    int l = s->l < 0 ? -s->l : s->l, r = s->r < 0 ? -s->r : s->r;
    int v = (int)((double)env * (l > r ? l : r) * 64.0 * scale / (2047.0 * 127.0) + 0.5);
    return v > 64 ? 64 : v;
}

static int pan_of(const State *s)
{
    int l = s->l < 0 ? -s->l : s->l, r = s->r < 0 ? -s->r : s->r, m = l > r ? l : r;
    return m ? (r - l) * 16 / m : 0;
}

static void tag_text(char *dst, int dstlen, const uint8_t *src, int n)
{
    int i;
    for (i = 0; i < n && i < dstlen - 1 && src[i]; i++) dst[i] = src[i] >= 32 ? (char)src[i] : ' ';
    dst[i] = 0;
}

/* song length from the ID666 tag, in seconds (0 = not given) */
static int tag_seconds(const uint8_t *d)
{
    const uint8_t *p = d + 0xA9;
    int i, v = 0;
    if (d[0x23] != 26) return 0;
    for (i = 0; i < 3 && p[i] >= '0' && p[i] <= '9'; i++) v = v * 10 + p[i] - '0';
    if (i && (i == 3 || !p[i])) return v <= MAX_SECS ? v : MAX_SECS;
    v = p[0] | (p[1] << 8);                     /* binary tag */
    return !p[2] && v <= MAX_SECS ? v : 0;
}

static int build(Ctx *x, Song *song, char *msg, int msglen)
{
    uint32_t i, first = x->notes[0].t0, t;
    double u = find_grid(x);
    int rows, brows = 64, nblocks, ntracks = 0, track[VOICES], v, k, ni = 0, dropped = 0;
    uint32_t count[VOICES];
    Cell *grid;
    double top = 0, scale;
    /* the loudest any voice gets: the module's volumes use the whole 0..64 range */
    for (i = 0; i < x->nsteps * VOICES; i++) {
        const State *s = &x->st[i];
        int l = s->l < 0 ? -s->l : s->l, r = s->r < 0 ? -s->r : s->r;
        double a = (double)s->env * (l > r ? l : r) / (2047.0 * 127.0);
        if (a > top) top = a;
    }
    if (top < 0.05) top = 0.05;
    if (top > 1.0) top = 1.0;
    scale = 1.0 / top;
    for (i = 0; i < x->nnotes; i++) if (x->notes[i].t0 < first) first = x->notes[i].t0;
    rows = (int)((x->nsteps - first) / u) + 1;
    if (rows > brows * MAX_BLOCKS) brows = 128;
    if (rows > brows * MAX_BLOCKS) rows = brows * MAX_BLOCKS;
    memset(count, 0, sizeof(count));
    for (i = 0; i < x->nnotes; i++) count[x->notes[i].voice]++;
    for (v = 0; v < VOICES; v++) track[v] = count[v] ? ntracks++ : -1;
    /* the range of notes of every sample, for the instrument's transpose */
    for (i = 0; i < x->nnotes; i++) {
        const Note *n = &x->notes[i];
        uint32_t at = n->t0 + 2 < x->nsteps ? n->t0 + 2 : n->t0;
        int note, ft;
        Smp *s = &x->smp[n->smp];
        pitch_to_note(n->baked ? 4096 * BASE_RATE / RATE : x->st[at * VOICES + n->voice].pitch, &note, &ft);
        if (note < s->min_note) s->min_note = note;
        if (note > s->max_note) s->max_note = note;
    }
    for (k = 0; k < x->nsmp; k++) {
        Smp *s = &x->smp[k];
        Instrument *in;
        int tr = 0;
        if (s->max_note < s->min_note || ni >= MAX_INSTR) continue;
        in = &song->instr[++ni];
        s->instr = ni;
        in->type = INST_SAMPLE;
        /* The S-DSP's Gaussian interpolation is a fixed low-pass in the sample's own index domain (weights 372, 1305,
         * 372 / 2048 at fraction 0: -4 dB at fs/4, -11 dB at fs/2). Paula and the tracker mixers do not interpolate
         * like that: without this the voices come out brighter (+2..+9 dB above 2 kHz, measured on SRW4).
         * Loop-aware: the last sample before the end sees the loop start. */
        if (s->len > 2) {
            int16_t *g = (int16_t *)malloc(s->len * sizeof(int16_t));
            if (g) {
                uint32_t j;
                for (j = 0; j < s->len; j++) {
                    long p = j ? s->data[j - 1] : 0, q = j + 1 < s->len ? s->data[j + 1] : (s->llen ? s->data[s->lstart] : 0);
                    g[j] = (int16_t)((372 * p + 1305 * (long)s->data[j] + 372 * q + 1024) / 2049);
                }
                memcpy(s->data, g, s->len * sizeof(int16_t));
                free(g);
            }
        }
        if (!instr_set_sample(in, s->data, s->len, BASE_RATE)) return 0;
        in->volume = 64;
        if (s->llen) { in->smp.loop_start = s->lstart; in->smp.loop_len = s->llen; }
        /* tracker range C-1..B-8: move the whole instrument by octaves, room below for slides */
        while (s->min_note - tr < 13 && s->max_note - tr + 12 <= NOTE_MAX) tr -= 12;
        while (s->max_note - tr > NOTE_MAX && s->min_note - tr - 12 >= 1) tr += 12;
        in->transpose = (int8_t)tr;
        snprintf(in->name, sizeof(in->name), "SNES smp %d", ni);
    }
    grid = (Cell *)calloc((size_t)rows * ntracks, sizeof(Cell));
    if (!grid) return 0;
    for (v = 0; v < VOICES; v++) {
        uint32_t a = 0, next;
        int tr = track[v], pan_now = 99;
        if (tr < 0) continue;
        while (a < x->nnotes && x->notes[a].voice != v) a++;
        for (; a < x->nnotes; a = next) {
            const Note *n = &x->notes[a];
            const Smp *s = &x->smp[n->smp];
            uint32_t end;
            int row0, row, cur_vol = -1, cur_note = 0, cur_ft = 0;
            for (next = a + 1; next < x->nnotes && x->notes[next].voice != v; next++) ;
            end = next < x->nnotes ? x->notes[next].t0 : x->nsteps;
            row0 = (int)((n->t0 - first) / u + 0.5);
            if (!s->instr || row0 >= rows) continue;
            for (row = row0; row < rows; row++) {
                uint32_t ws = row == row0 ? n->t0 : first + (uint32_t)(row * u + 0.5);
                uint32_t we = first + (uint32_t)((row + 1) * u + 0.5);
                int env = 0, vol, note, ft, pan;
                const State *mid, *last;
                Cell *c = &grid[row * ntracks + tr];
                if (ws >= end || (next < x->nnotes && row >= (int)((end - first) / u + 0.5))) break;
                if (we > end) we = end;
                if (we <= ws) we = ws + 1;
                if (we > x->nsteps) we = x->nsteps;
                for (t = ws; t < we; t++) if (x->st[t * VOICES + v].env > env) env = x->st[t * VOICES + v].env;
                last = &x->st[(we - 1) * VOICES + v];
                t = row == row0 ? ws + 2 : (ws + we) / 2;
                if (t >= we) t = we - 1;
                mid = &x->st[t * VOICES + v];
                vol = level(last, n->baked ? 2047 : env, scale);
                pitch_to_note(n->baked ? 4096 * BASE_RATE / RATE : mid->pitch, &note, &ft);
                note -= s->instr ? song->instr[s->instr].transpose : 0;
                if (note < 1) note = 1;
                if (note > NOTE_MAX) note = NOTE_MAX;
                pan = pan_of(last);
                if (row == row0) {
                    if (c->note && c->note != NOTE_OFF) dropped++;
                    memset(c, 0, sizeof(*c));
                    c->note = (uint8_t)note; c->instr = (uint8_t)s->instr;
                    c->vol = (uint8_t)(vol + 1);
                    c->cmd = 0x15; c->arg = (uint8_t)(int8_t)ft;
                    if (pan != pan_now) { c->cmd2 = 0x2E; c->arg2 = (uint8_t)(int8_t)pan; pan_now = pan; }
                } else {
                    if (!env && we - ws > 1 && !n->baked) { c->note = NOTE_OFF; break; }
                    if (note != cur_note || ft != cur_ft) {       /* new pitch, the sample goes on */
                        c->note = (uint8_t)note;
                        c->cmd = 0x0F; c->arg = 0xFD;
                        c->cmd2 = 0x15; c->arg2 = (uint8_t)(int8_t)ft;
                    }
                    if (vol - cur_vol > cur_vol / 12 || cur_vol - vol > cur_vol / 12) c->vol = (uint8_t)(vol + 1);
                    else vol = cur_vol;
                    if (!c->cmd2 && (pan - pan_now > 2 || pan_now - pan > 2)) {
                        c->cmd2 = 0x2E; c->arg2 = (uint8_t)(int8_t)pan; pan_now = pan;
                    }
                }
                cur_vol = vol; cur_note = note; cur_ft = ft;
            }
        }
    }
    /* the song */
    if (!song_set_tracks(song, ntracks)) { free(grid); return 0; }
    nblocks = (rows + brows - 1) / brows;
    for (k = 0; k < nblocks; k++) {
        int n = rows - k * brows < brows ? rows - k * brows : brows;
        if (k ? song_add_block(song, n) < 0 : !block_resize(song->blocks[0], n)) { free(grid); return 0; }
        memcpy(song->blocks[k]->cells, grid + (size_t)k * brows * ntracks, (size_t)n * ntracks * sizeof(Cell));
        song->seq[k] = (uint16_t)k;
    }
    song->seq_len = nblocks;
    free(grid);
    for (k = 0; k < ntracks; k++) { song->track[k].volume = 64; song->track[k].pan = 0; }
    song->tpl = 1;
    {   /* the level of the chip, measured */
        int g = (int)(260.0 * top + 0.5);
        song->mix_gain = (uint16_t)(g < 1 ? 1 : g > 800 ? 800 : g);
    }
    {
        double bpm = 2.5 * RATE / (u * STEP);
        int c = (int)(bpm * 100.0 + 0.5);
        song->bpm = c / 100; song->bpm_frac = c % 100;
    }
    if (x->used_echo && x->edl && x->mvol) {
        int level = x->evol * 128 / x->mvol;
        song->echo_type = 3;
        song->echo_ms = (uint16_t)(x->edl * 16);
        song->echo_level = (uint8_t)(level > 255 ? 255 : level);
        song->echo_fb = (int8_t)(x->efb < -127 ? -127 : x->efb);
        memcpy(song->echo_fir, x->fir, 8);
        for (v = 0; v < VOICES; v++) if (track[v] >= 0) song->track[track[v]].no_echo = !(x->eon & (1 << v));
    }
    k = snprintf(msg, msglen, "SNES: %d tracks, %d instruments, %d rows", ntracks, ni, rows);
    if (dropped && k < msglen) k += snprintf(msg + k, msglen - k, ", %d notes dropped", dropped);
    if (x->used_pmod && k < msglen)
        snprintf(msg + k, msglen - k, ".\nPitch modulated notes became samples of their own");
    return 1;
}

} // namespace

extern "C" int spc_probe(const uint8_t *d, uint32_t size)
{
    return size >= 0x10180 && !memcmp(d, "SNES-SPC700 Sound File Data", 27);
}

extern "C" int spc_render(const uint8_t *d, uint32_t size, int16_t *out, uint32_t frames, int mute)
{
    SNES_SPC *spc = new SNES_SPC;
    int ok = spc && run(spc, d, size);
    if (ok) {
        spc->mute_voices(mute);
        while (frames) {
            uint32_t n = frames > 4096 ? 4096 : frames;
            if (spc->play((int)n * 2, out)) { ok = 0; break; }
            out += n * 2; frames -= n;
        }
    }
    delete spc;
    return ok;
}

extern "C" int spc_import_mem(Song *song, const uint8_t *d, uint32_t size, char *msg, int msglen);

extern "C" int spc_import_mem_progress(Song *song, const uint8_t *d, uint32_t size, char *msg, int msglen,
                                       void (*progress)(void *ud, int percent), void *ud)
{
    int ok;
    progress_cb = progress, progress_ud = ud;
    ok = spc_import_mem(song, d, size, msg, msglen);
    progress_cb = 0, progress_ud = 0;
    return ok;
}

extern "C" int spc_import_mem(Song *song, const uint8_t *d, uint32_t size, char *msg, int msglen)
{
    SNES_SPC *spc;
    Ctx *x;
    int secs, ok = 0, k;
    uint32_t nsteps;
    if (!spc_probe(d, size)) { snprintf(msg, msglen, "Not an SPC file"); return 0; }
    secs = tag_seconds(d);
    if (!secs) secs = 120;
    nsteps = (uint32_t)secs * (RATE / STEP);
    spc = new SNES_SPC;
    x = (Ctx *)calloc(1, sizeof(Ctx));
    if (x) x->st = (State *)malloc((size_t)nsteps * VOICES * sizeof(State));
    if (!spc || !x || !x->st) snprintf(msg, msglen, "Out of memory");
    else if (!run(spc, d, size)) snprintf(msg, msglen, "Damaged SPC file");
    else if (!capture(x, spc, nsteps)) snprintf(msg, msglen, "Out of memory");
    else if (!x->nnotes) snprintf(msg, msglen, "No notes found (a sound effect or a silent file?)");
    else if (!build(x, song, msg, msglen)) snprintf(msg, msglen, "Out of memory");
    else {
        ok = 1;
        if (d[0x23] == 26) {
            if (d[0x2E]) tag_text(song->name, sizeof(song->name), d + 0x2E, 32);
            tag_text(song->author, sizeof(song->author), d + (d[0xB0] >= 32 ? 0xB0 : 0xB1), 31);
        }
    }
    if (x) {
        for (k = 0; k < x->nsmp; k++) free(x->smp[k].data);
        free(x->notes); free(x->st); free(x);
    }
    delete spc;
    return ok;
}
