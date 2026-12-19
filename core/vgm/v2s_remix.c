/*
 * IlaMED - compact remix: see v2s_remix.h
 *
 * 1. every channel is rendered alone (its "stem");
 * 2. every sound is measured on its longest note: has it a pitch? then its harmonics give one cycle, and its first
 *    milliseconds (until the spectrum settles) the attack; else it is an excerpt (a drum, a noise, a voice);
 * 3. the channels are shared out: bass, melody, harmony, and on the fourth column what can be lost;
 * 4. each column becomes one track, one note at a time: the newest note leads, the volume column
 *    follows the stems, pitches that move are written row by row.
 *
 * License: GPL-2.0-or-later
 */
#include "v2s_remix.h"
#include "v2s_compact.h"
#include "vgmplay.h"
#include "../fmt_bake.h"
#include "../ila_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define RATE 44100
#define PI2 6.28318530717958647692
#define TOPRATE 28000.0                   /* what Paula can fetch */
#define MAXH 64

typedef struct { uint32_t t0, t1; double pitch; int chan, snd, vol, first, row, dly; } RNote;
typedef struct {
    int key, chan;                        /* V2SNote.ins; the channel of its model note */
    uint32_t t0, len;                     /* the model note: start, and how long its channel is its own */
    double f0, period, ratio, nominal;    /* measured pitch at the model, its period in frames, f0 / the note's nominal */
    int pitched, pcm;
    double amp[MAXH + 1], ph[MAXH + 1];
    int nh, attack;                       /* harmonics; frames until the spectrum settles */
    double lo, per, at;                   /* lowest pitch used; how periodic; the model note's pitch */
    int same;                             /* an excerpt the same as this one's */
    int move;                             /* a channel marked to move plays it */
} Tone;
typedef struct {                          /* an instrument of the module */
    int tone, win, loopo, n, top;
    double topm;                          /* the highest pitch it plays */
    double lo;
    int8_t *d;
    int len, loop, llen, up;              /* up: semitones added to its notes (the module has none under MIDI 36) */
    double span;                          /* an excerpt: the seconds its level is measured over */
    double rate, rms, lrms;               /* lrms: the level of an excerpt's looped tail */
    double need;                          /* an excerpt: the chip's seconds its longest use asks for */
    int mtone, mrel, mgain;               /* a layered excerpt: the second sound (-1 none), half semitones and 3 dB steps off the first */
    int nwin, wait;                       /* a moving wave: windows of llen from loop on, and the ticks each lasts (nwin 0: it rests) */
    double change;
} Inst;
typedef struct { uint8_t note, ins, cmd, arg, cmd2, arg2; int vol; } Out;          /* vol -1: none */
typedef struct {
    int tone, win, note, resume, lead, row;
    double level, pitch;
    int mate, mrel, mgain;                /* the note that starts with the lead and is mixed into its excerpt, -1 none */
} Ref;

typedef struct {
    int attack_ms; double drum_s; int drum_rate; double whole_s; int whole_rate, maxn, minloop, maxwin;
} Step;
static const Step steps[] = {
    { 80, .36, 11025, 2.5, 8287, 256, 64, 24 }, { 60, .28, 11025, 2.0, 8287, 128, 64, 20 }, { 45, .22, 9000, 1.6, 7000, 128, 64, 12 },
    { 30, .18, 9000, 1.2, 7000, 128, 64, 12 },  { 20, .13, 8287, .9, 6000, 64, 64, 10 },   { 8, .09, 7000, .6, 5500, 64, 32, 8 },
    { 0, .06, 6000, .4, 5000, 64, 32, 6 } };
#define NSTEP ((int)(sizeof steps / sizeof steps[0]))

typedef struct {
    const V2SOptions *o;
    V2ROptions *c;
    V2RReport *rr;
    int nch, nn, nt, ni;
    int16_t *st[V2S_MAX_CHAN];
    uint32_t len, back;
    int again;
    RNote *n;
    V2SPitch *p;
    int np, *pof;                         /* pof[i]: the first pitch move of note i, chained by pnext */
    int *pnext;
    Tone *t;
    Inst *in;
    Ref *ref;                             /* rows x 4 */
    int mix[4];                           /* 1: the column's channels sound together, mixed from the chip (v2s_compact) */
    Song *cm;                             /* that mix, as compact made it */
    V2CReport cmr;
    double row, s0;
    int rows, tpl;
    int lay, nlay;                        /* a layered excerpt is made from this many uses on; the notes that got one */
} Rx;

static double dsqrt(double x)
{
    double y;
    int i;
    if (x <= 0) return 0;
    y = ila_exp2(0.5 * ila_log2(x));
    for (i = 0; i < 3; i++) y = 0.5 * (y + x / y);
    return y;
}
static int iround(double x) { return (int)ila_floor(x + 0.5); }

#define SINN 4096
static double sint[SINN + 1];
static void sin_init(void)
{
    /* a quarter wave by its series, the rest by symmetry */
    int i;
    for (i = 0; i <= SINN / 4; i++) {
        double x = PI2 * i / SINN, t = x, s = x;
        int k;
        for (k = 3; k < 17; k += 2) { t *= -x * x / (k * (k - 1)); s += t; }
        sint[i] = s; sint[SINN / 2 - i] = s; sint[SINN / 2 + i] = -s; sint[SINN - i] = -s;
    }
}
static double sn(double turns)            /* sin(2 pi turns) */
{
    double p = (turns - ila_floor(turns)) * SINN;
    int i = (int)p;
    return sint[i] + (sint[i + 1 > SINN ? 0 : i + 1] - sint[i]) * (p - i);
}
static double cs(double turns) { return sn(turns + .25); }

static double pitch_hz(double m) { return 440.0 * ila_pow2_semis(m - 69); }

/* ------------------------------------------------------------------ */
/* stems                                                                */
/* ------------------------------------------------------------------ */
static int make_stems(Rx *x, const VgmFile *v, const V2SReport *r)
{
    VgmFile q = *v;
    uint32_t i;
    int c, k, j;
    enum { B = 4096 };
    int16_t *buf = (int16_t *)malloc(B * 2 * sizeof *buf);
    q.ev = (VgmEvent *)malloc((size_t)v->nev * sizeof *q.ev + 1);
    if (!q.ev || !buf) { free(q.ev); free(buf); return 0; }
    memcpy(q.ev, v->ev, (size_t)v->nev * sizeof *q.ev);
    for (i = 0; i < q.nev; i++)           /* the OPL's own vibrato and tremolo would be frozen in the samples */
        if (q.ev[i].kind == VE_WRITE && (q.ev[i].chip == VC_YM3812 || q.ev[i].chip == VC_YM3526) && (q.ev[i].reg & 0xFF) >= 0x20 && (q.ev[i].reg & 0xFF) <= 0x35) q.ev[i].val &= 0x3F;
    for (c = 0; c < x->nch; c++) {
        VgmPlayer p;
        int chip = r->chan[c].chip;
        uint32_t pos;
        if (!r->chan[c].notes) continue;
        x->st[c] = (int16_t *)calloc(x->len + B, sizeof(int16_t));
        if (!x->st[c] || !vgmplay_open(&p, &q, RATE)) { free(buf); free(q.ev); return 0; }
        vgmplay_start(&p, 0, 0);
        for (k = 0; k < VC_COUNT; k++) for (j = 0; j < 2; j++) {
            int ch = r->chan[c].ch;
            uint32_t keep = k == chip && j == r->chan[c].inst ? 1u << (k == VC_YM2612 && ch == 6 ? 5 : ch) : 0;
            vgmplay_set_mute(&p, (VgmChip)k, j, 0x3FFFF & ~keep);
        }
        for (pos = 0; pos < x->len; pos += B) {
            double g = x->c->db[c] ? ila_exp2(x->c->db[c] / 6.0206) : 1;
            vgmplay_render(&p, buf, B);
            for (j = 0; j < B; j++) {
                int s = iround((buf[j * 2] + buf[j * 2 + 1]) / 2 * g);
                x->st[c][pos + (uint32_t)j] = (int16_t)(s < -32767 ? -32767 : s > 32767 ? 32767 : s);
            }
        }
        vgmplay_close(&p);
        /* the chip's offset (the DAC's level at rest) is not sound */
        {
            double m = 0, k1 = .9971;     /* about 20 Hz */
            double out = 0, in = x->st[c][0];
            for (i = 0; i < x->len; i++) {
                double s = x->st[c][i];
                out = k1 * (out + s - in); in = s; m = out;
                x->st[c][i] = (int16_t)(m < -32767 ? -32767 : m > 32767 ? 32767 : iround(m));
            }
        }
    }
    free(buf); free(q.ev);
    return 1;
}

static double rms(const Rx *x, int c, uint32_t t, int n)
{
    double s = 0;
    int i;
    for (i = 0; i < n && t + (uint32_t)i < x->len; i++) { double v = x->st[c][t + (uint32_t)i]; s += v * v; }
    return n > 0 ? dsqrt(s / n) : 0;
}

/* ------------------------------------------------------------------ */
/* the sounds                                                           */
/* ------------------------------------------------------------------ */
static uint32_t heard(const Rx *x, const Tone *t, uint32_t cap);

/* how alike the signal is a lag later, -1 to 1 */
static double periodic(const int16_t *s, int n, double lag)
{
    double ab = 0, aa = 0, bb = 0, f;
    int i, l = (int)lag;
    f = lag - l;
    for (i = 0; i + l + 1 < n; i++) {
        double a = s[i], b = s[i + l] + (s[i + l + 1] - s[i + l]) * f;
        ab += a * b; aa += a * a; bb += b * b;
    }
    return ab / (dsqrt(aa) * dsqrt(bb) + 1);
}

/* the harmonics of f0 in n frames from a (a Hann window); phases from frame t0 */
static void harmonics(const Rx *x, int c, uint32_t a, int n, uint32_t t0, double f0, int nh, double *amp, double *ph)
{
    int h, i;
    for (h = 1; h <= nh; h++) {
        double re = 0, im = 0, sw = 0, w = h * f0 / RATE, c0 = cs(w), s0 = sn(w), pc, ps, hc, hs, hw = 1.0 / n;
        double wc = cs(hw), ws = sn(hw), a0 = (double)((int32_t)(a - t0)) * w;
        pc = cs(a0); ps = sn(a0); hc = 1; hs = 0;
        for (i = 0; i < n && a + (uint32_t)i < x->len; i++) {
            double win = .5 - .5 * hc, v = x->st[c][a + (uint32_t)i] * win, t;
            re += v * pc; im -= v * ps; sw += win;
            t = pc * c0 - ps * s0; ps = ps * c0 + pc * s0; pc = t;
            t = hc * wc - hs * ws; hs = hs * wc + hc * ws; hc = t;
        }
        re = 2 * re / (sw + 1e-9); im = 2 * im / (sw + 1e-9);
        amp[h] = dsqrt(re * re + im * im);
        /* phase as turns: the wave is amp * cos(2 pi (h f0 t + ph)) */
        {
            double u = 0, best = -1e30;
            int k;
            for (k = 0; k < 64; k++) { double d = re * cs(k / 64.0) + im * sn(k / 64.0); if (d > best) { best = d; u = k / 64.0; } }
            { double y0 = re * cs(u - 1 / 64.0) + im * sn(u - 1 / 64.0), y2 = re * cs(u + 1 / 64.0) + im * sn(u + 1 / 64.0), den = y0 - 2 * best + y2;
              if (den < -1e-9) u += .5 * (y0 - y2) / den / 64.0; }
            ph[h] = u;
        }
    }
}

static void analyse_tone(Rx *x, Tone *t, double nominal_midi, int half)
{
    int m = (int)(t->len > RATE ? RATE : t->len), skip, w, l;
    const int16_t *s = x->st[t->chan] + t->t0;
    double f0 = pitch_hz(nominal_midi) * (half ? .5 : 1), per = 0, lag = RATE / f0, q;
    t->nominal = pitch_hz(nominal_midi);
    skip = m > 4410 ? 1323 : m / 4;
    w = m - skip > 8192 ? 8192 : m - skip;
    if (!t->pcm) {
        int ws = (int)(lag * 8) < 1024 ? 1024 : (int)(lag * 8);
        if (ws > w) ws = w;
        for (q = lag * .96; q <= lag * 1.04; q += lag * .004) { double r = periodic(s + skip, ws, q); if (r > per) per = r; }
        if (per < .75) { double r = periodic(s + skip, ws, lag * 2); if (r > per + .05) { per = r; f0 /= 2; lag *= 2; } }
    } else {
        double best = 0, bl = 0, r[1500];
        for (l = 16; l < 1470 && l < w / 2; l++) { r[l] = periodic(s + skip, w < 4096 ? w : 4096, l); }
        { int top = l, dip = 0;
          for (l = 17; l < top - 1; l++) { if (r[l] < .3) dip = 1; if (dip && r[l] > best && r[l] >= r[l - 1] && r[l] >= r[l + 1]) best = r[l]; }
          dip = 0;
          for (l = 17; l < top - 1; l++) {
              if (r[l] < .3) dip = 1;
              if (dip && r[l] >= best * .92 && r[l] >= r[l - 1] && r[l] >= r[l + 1]) {
                  double den = r[l - 1] - 2 * r[l] + r[l + 1];
                  bl = l + (den < -1e-9 ? .5 * (r[l - 1] - r[l + 1]) / den : 0);
                  break;
              }
          }
        }
        per = bl > 0 ? best : 0;
        if (bl > 0) { lag = bl; f0 = RATE / bl; }
    }
    t->per = per;
    t->f0 = f0; t->period = lag; t->ratio = f0 / t->nominal;
    t->pitched = per > (t->pcm ? .85 : .3);      /* a sample that is not plainly periodic moves: kept as it is.
                                       * An FM timbre with odd ratios is still a note: only noise is not */
    if (!t->pcm && per < .6 && t->len < RATE / 5) t->pitched = 0;             /* short and hardly periodic: a hit */
}

/* the steady harmonics, and how long the sound takes to have them */
static void model_tone(Rx *x, Tone *t)
{
    int m = (int)(t->len > RATE ? RATE : t->len), w, at, k, h, odd;
    double a2[MAXH * 2 + 1], p2[MAXH * 2 + 1], e1 = 0, e2 = 0;
    t->nh = (int)(12000 / t->f0);
    if (t->nh > MAXH) t->nh = MAXH;
    if (t->nh < 1) t->nh = 1;
    w = (int)(t->period * 6);
    if (w < 1470) w = (int)(ila_floor(1470 / t->period) * t->period);
    if (w > m) w = m > (int)t->period ? m : (int)t->period;
    at = 3528;
    if (at + w > m) at = m > w ? m - w : 0;
    /* a second pitch an octave down (an operator at half the frequency)? */
    if (t->nh > 1 && w >= (int)(t->period * 4)) {
        int nh2 = t->nh * 2 > MAXH ? MAXH : t->nh * 2;
        harmonics(x, t->chan, t->t0 + (uint32_t)at, w, t->t0, t->f0 / 2, nh2, a2, p2);
        for (h = 1; h <= nh2; h++) { odd = h & 1; if (odd) e1 += a2[h] * a2[h]; else e2 += a2[h] * a2[h]; }
        if (e1 > e2 * .12) { t->f0 /= 2; t->period *= 2; t->ratio /= 2; t->nh = nh2; w *= 2; if (w > m) w = m; if (at + w > m) at = m > w ? m - w : 0; }
    }
    harmonics(x, t->chan, t->t0 + (uint32_t)at, w, t->t0, t->f0, t->nh, t->amp, t->ph);
    /* the attack: until a two-cycle window has nearly the steady spectrum */
    t->attack = at;
    w = (int)(t->period * 2);
    if (w < 441) w = (int)(t->period * (1 + (int)(441 / t->period)));
    for (k = 0; k < at; k += 441) {
        double a[MAXH + 1], p[MAXH + 1], ab = 0, aa = 1e-9, bb = 1e-9;
        harmonics(x, t->chan, t->t0 + (uint32_t)k, w, t->t0, t->f0, t->nh, a, p);
        for (h = 1; h <= t->nh; h++) { ab += a[h] * t->amp[h]; aa += a[h] * a[h]; bb += t->amp[h] * t->amp[h]; }
        if (ab / dsqrt(aa * bb) > .95) { t->attack = k + 441; break; }
    }
}

/* ------------------------------------------------------------------ */
/* samples                                                              */
/* ------------------------------------------------------------------ */
/* n frames at fs from the stem, from frame t: a windowed average over the step (enough against aliasing here) */
static void take(const Rx *x, int c, uint32_t t, double fs, double *y, int n)
{
    double step = RATE / fs, cut = step > 1 ? 1 / step : 1, wd = 8 / cut;
    int i, k;
    for (i = 0; i < n; i++) {
        double p = i * step, a = 0, sw = 0;
        int k0 = (int)ila_floor(p - wd) + 1, k1 = (int)ila_floor(p + wd);
        for (k = k0; k <= k1; k++) {
            double d = (p - k) * cut, f;
            double win = .5 + .5 * cs((p - k) / wd / 2);
            f = (d < 1e-9 && d > -1e-9 ? 1 : sn(d / 2) / (PI2 / 2 * d)) * win;
            sw += f;
            if (k >= -(int)t && t + (uint32_t)k < x->len) a += x->st[c][(int32_t)t + k] * f;
        }
        y[i] = a / (sw > .1 ? sw : 1);
    }
}

static void to8(const double *y, int n, int8_t *d, double *scale)
{
    double pk = 1;
    int i;
    for (i = 0; i < n; i++) if (ila_fabs(y[i]) > pk) pk = ila_fabs(y[i]);
    for (i = 0; i < n; i++) d[i] = (int8_t)iround(y[i] * 127 / pk);
    if (scale) *scale = 127 / pk;
}

static double rms8(const int8_t *d, int n)
{
    double s = 0;
    int i;
    for (i = 0; i < n; i++) s += (double)d[i] * d[i];
    return n ? dsqrt(s / n) : 1;
}

/* ---- moving waves --------------------------------------------------------------------------------- */
/* The chip's spectrum at frame "at" of the model note: the harmonics of a window of four cycles (1024 frames at least)
 * around it. Returns the window's level */
static double spectrum(const Rx *x, const Tone *t, double at, double *amp, double *ph)
{
    int w = (int)(t->period * 4), a;
    if (w < 1024) w = (int)(t->period * ila_floor(1024 / t->period + 1));
    if (w > (int)t->len) w = (int)t->len;
    a = (int)at - w / 2;
    if (a > (int)t->len - w) a = (int)t->len - w;
    if (a < 0) a = 0;
    harmonics(x, t->chan, t->t0 + (uint32_t)a, w, t->t0, t->f0, t->nh, amp, ph);
    return rms(x, t->chan, t->t0 + (uint32_t)a, w);
}
static double likeness(const double *a, const double *b, int nh)
{
    double ab = 0, aa = 1e-9, bb = 1e-9;
    int h;
    for (h = 1; h <= nh; h++) { ab += a[h] * b[h]; aa += a[h] * a[h]; bb += b[h] * b[h]; }
    return ab / dsqrt(aa * bb);
}

#define MAXWIN 24
typedef struct { int n, wait; double change, amp[MAXWIN][MAXH + 1], ph[MAXWIN][MAXH + 1]; } Move;

/* How the model note's timbre goes on: how long until it stays as it is, and a spectrum for each window up to there.
 * n = 0: it does not move */
static void follow_timbre(const Rx *x, const Tone *t, int maxwin, Move *m)
{
    double tick = x->row / x->tpl, last[MAXH + 1], a[MAXH + 1], p[MAXH + 1], len, peak = 0, until = 0;
    int k, n;
    m->n = 0; m->change = 1;
    len = heard(x, t, t->len);
    if (len > 2.0 * RATE) len = 2.0 * RATE;
    n = (int)(len / (2 * tick));
    if (n < 3 || maxwin < 2) return;
    /* from the end: the last window that is loud enough to count */
    for (k = 0; k < n; k++) { double v = spectrum(x, t, (2 * k + 1) * tick, a, p); if (v > peak) peak = v; }
    while (n > 2 && spectrum(x, t, (2 * n - 1) * tick, last, p) < peak * .15) n--;
    for (k = 0; k < n - 1; k++) {
        double l;
        spectrum(x, t, (2 * k + 1) * tick, a, p);
        l = likeness(a, last, t->nh);
        if (l < m->change) m->change = l;
        if (l < .97) until = (2 * k + 2) * tick;
    }
    if (m->change >= .95) return;
    m->wait = 2;
    while (m->wait < 255 && until > (maxwin - 1) * m->wait * tick) m->wait++;
    m->n = (int)(until / (m->wait * tick) + .999) + 1;
    if (m->n > maxwin) m->n = maxwin;
    if (m->n < 2) { m->n = 0; return; }
    for (k = 0; k < m->n; k++) spectrum(x, t, (k + .5) * m->wait * tick, m->amp[k], m->ph[k]);
}

/* shift window k in time so that it goes on where the window "to" is: the loop jumps between them */
static void align(Move *m, int k, int to, int nh)
{
    double best = -1e30, bd = 0;
    int i, h;
    for (i = 0; i < 256; i++) {
        double s = 0;
        for (h = 1; h <= nh; h++) s += m->amp[k][h] * m->amp[to][h] * cs(m->ph[k][h] - m->ph[to][h] + (double)h * i / 256);
        if (s > best) { best = s; bd = i / 256.0; }
    }
    for (h = 1; h <= nh; h++) { double q = m->ph[k][h] + h * bd; m->ph[k][h] = q - ila_floor(q); }
}

/* one cycle of N samples from harmonics 1..nh */
static void cycle(double *cyc, int N, const double *amp, const double *ph, int nh)
{
    int h, i;
    for (i = 0; i < N; i++) cyc[i] = 0;
    for (h = 1; h <= nh; h++) for (i = 0; i < N; i++) cyc[i] += amp[h] * cs((double)h * i / N + ph[h]);
}

static int make_wave(Rx *x, Inst *in, const Step *sp)
{
    const Tone *t = &x->t[in->tone];
    double top = pitch_hz(in->topm) * t->ratio, *cyc, *y, *win = NULL, R = 0, pkenv = 0;
    int N, k = 1, i, h, nh, L, A, ipk = 0, hmax, nwin = 1, into = 0;
    Move *m = NULL;
    N = (int)(TOPRATE / top) & ~1;
    if (N > sp->maxn) N = sp->maxn;
    if (N < 4) N = 4;
    while (N * k < sp->minloop) k++;
    L = N * k;
    nh = N / 2 - 1;
    hmax = (int)(13000 / (pitch_hz(in->lo) * t->ratio));
    if (nh > t->nh) nh = t->nh;
    if (nh > hmax && hmax >= 1) nh = hmax;
    cyc = (double *)calloc((size_t)N, sizeof *cyc);
    if (!cyc) return 0;
    for (h = 1; h <= nh; h++) for (i = 0; i < N; i++) cyc[i] += t->amp[h] * cs((double)h * i / N + t->ph[h]);
    for (i = 0; i < N; i++) R += cyc[i] * cyc[i];
    R = dsqrt(R / N);
    A = t->attack < sp->attack_ms * 44 ? t->attack : sp->attack_ms * 44;
    A = (int)(A / t->period * N + .5);    /* in the sample's frames: N a cycle of the model */
    A = (A + N - 1) / N * N;
    A &= ~1;
    in->nwin = 0; in->wait = 0; in->change = 1;
    if (t->move) {
        m = (Move *)calloc(1, sizeof *m);
        if (!m) { free(cyc); return 0; }
        follow_timbre(x, t, sp->maxwin, m);
        in->change = m->change;
        if (m->n) {
            int w;
            nwin = m->n;
            /* the window the attack leads into: the one playing when it ends */
            into = (int)(A * t->period / N / (m->wait * x->row / x->tpl));
            if (into > nwin - 1) into = nwin - 1;
            for (w = into - 1; w >= 0; w--) align(m, w, w + 1, nh);
            for (w = into + 1; w < nwin; w++) align(m, w, w - 1, nh);
        }
    }
    win = (double *)calloc((size_t)N * nwin, sizeof *win);
    y = (double *)calloc((size_t)A + (size_t)L * nwin + 2, sizeof *y);
    if (!y || !win) { free(cyc); free(win); free(y); free(m); return 0; }
    if (nwin > 1) {           /* every window at the same level: the volume column follows the chip's */
        int w;
        for (w = 0; w < nwin; w++) {
            double e = 0, *q = win + (size_t)w * N;
            cycle(q, N, m->amp[w], m->ph[w], nh);
            for (i = 0; i < N; i++) e += q[i] * q[i];
            e = dsqrt(e / N);
            for (i = 0; i < N; i++) q[i] *= R / (e + 1e-9);
        }
        memcpy(cyc, win + (size_t)into * N, (size_t)N * sizeof *cyc);
    } else memcpy(win, cyc, (size_t)N * sizeof *win);
    if (A) {
        double *a = (double *)malloc((size_t)A * sizeof *a), *env = (double *)malloc((size_t)A * sizeof *env), *sq = (double *)malloc(((size_t)A + 1) * sizeof *sq);
        int hw = N / 2 + 1, f;
        if (!a || !env || !sq) { free(a); free(env); free(sq); free(y); free(cyc); free(win); free(m); return 0; }
        take(x, t->chan, t->t0, N * t->f0, a, A);
        sq[0] = 0;
        for (i = 0; i < A; i++) sq[i + 1] = sq[i] + a[i] * a[i];
        for (i = 0; i < A; i++) {
            int b0 = i - hw > 0 ? i - hw : 0, b1 = i + hw < A ? i + hw : A;
            env[i] = dsqrt((sq[b1] - sq[b0]) / (b1 - b0));
            if (env[i] > pkenv) { pkenv = env[i]; ipk = i; }
        }
        /* the fall is the volume column's work, the rise stays */
        for (i = 0; i < A; i++) { double e = i < ipk ? pkenv : env[i] > pkenv * .1 ? env[i] : pkenv * .1; y[i] = a[i] * R / (e + 1e-9); }
        f = A / 3 < N * 4 ? A / 3 : N * 4;
        for (i = 0; i < f; i++) { double u = (double)(i + 1) / f; int j = A - f + i; y[j] = y[j] * (1 - u) + cyc[j % N] * u; }
        free(a); free(env); free(sq);
    }
    for (h = 0; h < nwin; h++) for (i = 0; i < L; i++) y[A + h * L + i] = win[(size_t)h * N + i % N];
    free(in->d);
    in->len = A + L * nwin; in->loop = A; in->llen = L; in->n = N;
    if (nwin > 1) { in->nwin = nwin; in->wait = m->wait; }
    in->d = (int8_t *)malloc((size_t)in->len + 2);
    if (in->d) { to8(y, in->len, in->d, NULL); in->rms = rms8(in->d + A + L * (nwin - 1), L); }
    in->rate = N * pitch_hz(48) * t->ratio;
    free(y); free(cyc); free(win); free(m);
    return in->d != NULL;
}

/* how long an excerpt is heard, frames */
static uint32_t heard(const Rx *x, const Tone *t, uint32_t cap)
{
    double pk = 0;
    uint32_t i, last = 441, l = t->len < cap ? t->len : cap;
    for (i = 0; i < l; i += 441) { double v = rms(x, t->chan, t->t0 + i, 441); if (v > pk) pk = v; }
    for (i = 0; i < l; i += 441) if (rms(x, t->chan, t->t0 + i, 441) > pk * .03) last = i + 441;
    return last < l ? last : l;
}

static int cmp_d(const void *a, const void *b) { double p = *(const double *)a, q = *(const double *)b; return p < q ? -1 : p > q; }

/* A sampled drum has single peaks far over its body, and Paula's volume stops at 64: the highest 1 sample in 200 is
 * clipped (by 4 dB at most), and the body comes up by as much */
static void body(double *y, int n)
{
    double *a = (double *)malloc((size_t)n * sizeof *a), pk;
    int i;
    if (!a) return;
    for (i = 0; i < n; i++) a[i] = ila_fabs(y[i]);
    qsort(a, (size_t)n, sizeof *a, cmp_d);
    pk = a[n - 1 - n / 200];
    if (pk < a[n - 1] * .63) pk = a[n - 1] * .63;
    for (i = 0; i < n; i++) y[i] = y[i] > pk ? pk : y[i] < -pk ? -pk : y[i];
    free(a);
}

static int make_excerpt(Rx *x, Inst *in, const Step *sp)
{
    const Tone *t = &x->t[in->tone];
    int whole = x->c->whole[t->chan], n, i, f, loop = 0, ll = 0;      /* (excerpts have no loop) */
    double rate = whole ? sp->whole_rate : sp->drum_rate, secs = whole ? sp->whole_s : sp->drum_s, *y;
    uint32_t l, all;
    if (!whole && t->len > RATE * 6 / 10 && heard(x, t, RATE * 2) > RATE / 2) { secs = sp->whole_s * .6; rate = sp->whole_rate; }   /* long: a voice, an effect */
    all = heard(x, t, t->len);
    if (in->need > 0 && in->need * RATE < all) all = (uint32_t)(in->need * RATE);      /* no more than is ever played */
    l = all < (uint32_t)(secs * RATE) ? all : (uint32_t)(secs * RATE);
    n = (int)(l * rate / RATE) & ~1;
    if (n < 4) n = 4;
    y = (double *)malloc((size_t)n * sizeof *y);
    if (!y) return 0;
    take(x, t->chan, t->t0, rate, y, n);
    if (in->mtone >= 0) {                 /* two samples of the chip that start together: one excerpt of their sum */
        const Tone *u = &x->t[in->mtone];
        double sp2 = ila_pow2_semis(in->mrel * .5), g = ila_exp2(in->mgain * 3 / 6.0206), *z;
        uint32_t lm = heard(x, u, u->len);
        int n1 = n, n2 = (int)(lm / sp2 * rate / RATE), most = (int)(secs * rate);
        if (n2 > most) n2 = most;
        if (n2 > n) n = n2 & ~1;
        z = (double *)realloc(y, (size_t)n * sizeof *y);
        if (!z) { free(y); return 0; }
        y = z;
        for (i = n1; i < n; i++) y[i] = 0;
        z = (double *)malloc((size_t)n * sizeof *z);
        if (!z) { free(y); return 0; }
        take(x, u->chan, u->t0, rate / sp2, z, n);
        for (i = 0; i < n && i < n2; i++) y[i] += z[i] * g;
        free(z);
    }
    /* cut while still sounding: it fades out. (A quarter second looped there pulsed: a noisy sample does not go round.) */
    f = n / 4;
    for (i = 0; i < f; i++) y[n - f + i] *= 1 - (double)(i + 1) / f;
    if (t->pcm) body(y, n);
    free(in->d);
    in->len = n; in->loop = loop; in->llen = ll;
    in->d = (int8_t *)malloc((size_t)n + 2);
    if (in->d) { to8(y, n, in->d, NULL); { int m = n < (int)(rate * .5) ? n : (int)(rate * .5); in->rms = rms8(in->d, m); in->span = m / rate; } in->lrms = ll ? rms8(in->d + loop, ll) : in->rms; }
    in->rate = rate;                      /* played as note 13 */
    free(y);
    return in->d != NULL;
}

/* ------------------------------------------------------------------ */
/* the channels' roles                                                  */
/* ------------------------------------------------------------------ */
static double real_pitch(const Rx *x, const RNote *n, double nominal)
{
    const Tone *t = &x->t[n->snd];
    return t->pitched ? nominal + 12 * ila_log2(t->ratio) : nominal;
}

static void propose(Rx *x, const V2SReport *r)
{
    double dur[V2S_MAX_CHAN], mean[V2S_MAX_CHAN], lev[V2S_MAX_CHAN], plo[V2S_MAX_CHAN], phi[V2S_MAX_CHAN], mx = 0, best, mxl = 1;
    int cnt[V2S_MAX_CHAN], drums[V2S_MAX_CHAN], c, d, i, j, bass = -1, mel = -1, big = -1, used3 = 0, pcm[V2S_MAX_CHAN] = { 0 };
    for (c = 0; c < x->nch; c++) { dur[c] = mean[c] = lev[c] = 0; plo[c] = 1e9; phi[c] = -1e9; cnt[c] = drums[c] = 0; x->c->col[c] = V2R_OUT; x->rr->twin[c] = -1; }
    for (i = 0; i < x->nn; i++) {
        const RNote *n = &x->n[i];
        const Tone *t = &x->t[n->snd];
        double s = (n->t1 - n->t0) / (double)RATE;
        double l = rms(x, n->chan, n->t0, 4410);
        cnt[n->chan]++; dur[n->chan] += s; lev[n->chan] += l * l;
        if (n->pitch < plo[n->chan]) plo[n->chan] = n->pitch;
        if (n->pitch > phi[n->chan]) phi[n->chan] = n->pitch;
        mean[n->chan] += real_pitch(x, n, n->pitch) * s;
        if (!t->pitched) drums[n->chan]++;
        if (t->pcm) pcm[n->chan] = 1;
    }
    for (c = 0; c < x->nch; c++) if (cnt[c]) {
        mean[c] /= dur[c] + 1e-9;
        lev[c] = dsqrt(lev[c] / cnt[c]);
        if (lev[c] > mxl) mxl = lev[c];
        /* noises and hits; long sounds at several pitches with no plain period (samples of chords, of whole sections) are music */
    }
    for (c = 0; c < x->nch; c++) if (cnt[c])        /* a loud long one is music too, whatever it is */
        x->rr->drum[c] = drums[c] * 10 >= cnt[c] * 6 && !(dur[c] / cnt[c] > .5 && (phi[c] - plo[c] >= 2 || lev[c] > mxl * .4));
    /* doubles: nearly every note starts with one of another channel, the same pitch class */
    for (c = 0; c < x->nch; c++) {
        if (cnt[c] < 8 || x->rr->drum[c]) continue;        /* a few notes in common prove nothing */
        for (d = 0; d < x->nch; d++) {
            int hit = 0;
            if (d == c || !cnt[d] || x->rr->drum[d] || x->rr->twin[d] >= 0 || r->chan[d].chip != r->chan[c].chip || lev[c] > lev[d] * 1.4 || cnt[d] < cnt[c] || (cnt[d] == cnt[c] && d > c)) continue;
            for (i = j = 0; i < x->nn; i++) {
                const RNote *a = &x->n[i];
                int k;
                if (a->chan != c) continue;
                while (j < x->nn && x->n[j].t0 + RATE / 33 < a->t0) j++;
                for (k = j; k < x->nn && x->n[k].t0 < a->t0 + RATE / 33; k++)
                    if (x->n[k].chan == d && (iround(real_pitch(x, &x->n[k], x->n[k].pitch) - real_pitch(x, a, a->pitch)) % 12) == 0) { hit++; break; }
            }
            if (hit * 100 >= cnt[c] * 85) { x->rr->twin[c] = (int8_t)d; break; }
        }
    }
    for (c = 0; c < x->nch; c++) if (cnt[c] && !x->rr->drum[c] && x->rr->twin[c] < 0 && dur[c] > mx) mx = dur[c];
    /* a loud part of samples with no plain period (a sampled section): a column to itself; the bass then goes with the tune */
    for (c = 0; c < x->nch; c++) if (cnt[c] && !x->rr->drum[c] && drums[c] * 2 > cnt[c] && cnt[c] >= 4 && lev[c] > mxl * .4 && (big < 0 || rms(x, c, 0, (int)x->len) > rms(x, big, 0, (int)x->len))) big = c;
    best = 1e9;
    for (c = 0; c < x->nch; c++) if (cnt[c] && !x->rr->drum[c] && x->rr->twin[c] < 0 && c != big && dur[c] >= mx * .15 && mean[c] - 6 * ila_log2(lev[c] / mxl + 1e-3) < best) { best = mean[c] - 6 * ila_log2(lev[c] / mxl + 1e-3); bass = c; }   /* 1 dB a semitone */
    best = -1e9;
    for (c = 0; c < x->nch; c++) if (cnt[c] && c != bass && c != big && !x->rr->drum[c] && x->rr->twin[c] < 0 && dur[c] >= mx * .1) {
        double s = mean[c] + 4 * ila_log2(1 + cnt[c]) + 9 * ila_log2(lev[c] / mxl + 1e-3);     /* 1.5 a dB */
        int mates = 0, used[128] = { 0 }, nd = 0;
        for (i = 0; i < x->nn; i++) if (x->n[i].chan == c) { int p = iround(x->n[i].pitch) & 127; nd += !used[p]; used[p] = 1; }
        s += 10 * ila_log2(nd);           /* a tune moves: a part that repeats one pitch is rhythm */
        for (d = 0; d < x->nch; d++) {    /* a note of a chord, not the tune: two more channels start with it nearly always */
            int hit = 0;
            if (d == c || !cnt[d] || x->rr->drum[d] || x->rr->twin[d] == c) continue;
            for (i = 0; i < x->nn; i++) if (x->n[i].chan == c)
                for (j = 0; j < x->nn; j++) if (x->n[j].chan == d && x->n[j].t0 + RATE / 33 > x->n[i].t0 && x->n[j].t0 < x->n[i].t0 + RATE / 33) { hit++; break; }
            if (hit * 100 >= cnt[c] * 80) mates++;
        }
        if (mates >= 2) s -= 45;
        if (s > best) { best = s; mel = c; }
    }
    for (c = 0; c < x->nch; c++) if (cnt[c]) {
        if (x->rr->drum[c]) { x->c->col[c] = V2R_SFX; used3 = 1; }
        else if (c == big) x->c->col[c] = 0;
        else if (c == bass) x->c->col[c] = big >= 0 ? 2 : 0;
        else if (c == mel) x->c->col[c] = 1;
        else if (pcm[c]) { x->c->col[c] = V2R_SFX; used3 = 1; }      /* a sample: no wave can play it, a mix of it costs dear */
        else if (x->rr->twin[c] < 0) x->c->col[c] = 2;
    }
    if (!used3) for (c = 0; c < x->nch; c++) if (cnt[c] && x->rr->twin[c] >= 0) x->c->col[c] = V2R_SFX;     /* nothing to lose: the doubles */
}

/* ------------------------------------------------------------------ */
/* rows                                                                 */
/* ------------------------------------------------------------------ */
static void fit_row(Rx *x, uint32_t u)
{
    double best = 1e30, r, br = u, bo = 0, w;
    int i, pass;
    uint32_t f = x->n[0].t0;
    if (u < 2000) u *= (2000 + u - 1) / u;       /* at least 45 ms: a delay gives the ticks between */
    while (u > 6200) u /= 2;
    w = u * .002;
    for (r = u - w; r <= u + w; r += w / 100) {
        double off = 0, sum = 0;
        for (pass = 0; pass < 4; pass++) {
            double d = 0;
            sum = 0;
            for (i = 0; i < x->nn; i++) {
                double t = (double)(x->n[i].t0 - f) - off, e = t - ila_floor(t / r + .5) * r;
                d += e; sum += ila_fabs(e);
            }
            if (pass < 3) off += d / x->nn;
        }
        if (sum < best) { best = sum; br = r; bo = off; }
    }
    if (x->again) br = (x->len - x->back) / (double)iround((x->len - x->back) / br);
    x->row = br;
    x->s0 = f + bo;
    while (x->s0 > br * .5) x->s0 -= br;
    while (x->s0 < -br * .5) x->s0 += br;
    x->tpl = iround(br / 882);
    if (x->tpl < 3) x->tpl = 3;           /* ticks for a note late on its row */
    while (x->tpl < 31 && 2.5 * RATE * x->tpl / br < 33) x->tpl++;
    while (x->tpl > 3 && 2.5 * RATE * x->tpl / br > 240) x->tpl--;
    x->rows = x->again ? iround((x->back - x->s0) / br) + iround((x->len - x->back) / br) : iround((x->len - x->s0) / br) + 1;
    if (x->rows < 1) x->rows = 1;
    /* The chip's notes of one moment are written one after the other, over some 15 ms: rounded each on its own, two
     * tracks could start a tick apart, a knock and then the rest. What starts together there does so here */
    for (i = 0; i < x->nn; ) {
        double sum = 0;
        int j, k, tk;
        for (j = i; j < x->nn && x->n[j].t0 - x->n[i].t0 < RATE * 16 / 1000; j++) sum += x->n[j].t0;
        tk = iround((sum / (j - i) - x->s0) / (br / x->tpl));
        if (tk < 0) tk = 0;
        for (k = i; k < j; k++) { x->n[k].row = tk / x->tpl; x->n[k].dly = tk % x->tpl; }
        i = j;
    }
}

static double pitch_at(const Rx *x, int i, double t)
{
    double p = x->n[i].pitch;
    int j;
    for (j = x->pof[i]; j >= 0 && x->p[j].t <= t; j = x->pnext[j]) p = x->p[j].pitch;
    return p;
}

/* ------------------------------------------------------------------ */
/* each column a track                                                  */
/* ------------------------------------------------------------------ */
static void follow(Rx *x)
{
    int col, r, i;
    for (i = 0; i < x->rows * 4; i++) { memset(&x->ref[i], 0, sizeof x->ref[i]); x->ref[i].tone = -1; x->ref[i].lead = -1; }
    for (col = 0; col < 4; col++) {
        int act[64], na = 0, lead = -1, next = 0;
        double top = 0;                   /* the loudest the lead has been */
        if (x->mix[col]) continue;
        for (r = 0; r < x->rows; r++) {
            Ref *f = &x->ref[r * 4 + col];
            double t = x->s0 + r * x->row, from, base;
            int on = -1, k, q, came[16], nc = 0;
            f->row = r; f->mate = -1;
            for (k = q = 0; k < na; k++) if (x->n[act[k]].t1 > t + x->row * .3) act[q++] = act[k];
            na = q;
            for (; next < x->nn && x->n[next].row <= r; next++) {
                const RNote *n = &x->n[next];
                if (x->c->col[n->chan] != col || n->row != r) continue;
                /* on the stealable track a sample far quieter than the one sounding does not cut it */
                if (col == V2R_SFX && x->t[n->snd].pcm && lead >= 0 && x->t[x->n[lead].snd].pcm && x->n[lead].row < r && x->n[lead].chan != n->chan &&
                    x->n[lead].t1 > n->t0 && n->t0 - x->n[lead].t0 < RATE / 8 && rms(x, n->chan, n->t0, 2205) < .2 * rms(x, x->n[lead].chan, n->t0, 2205)) continue;
                if (nc < 16) came[nc++] = next;
                for (k = q = 0; k < na; k++) if (x->n[act[k]].chan != n->chan) act[q++] = act[k];
                na = q;
                if (na < 64) act[na++] = next;
                if (on < 0) on = next;
                else {                    /* the channel listed first, then the louder; a drum before the others */
                    if (rms(x, n->chan, n->t0, 2205) > rms(x, x->n[on].chan, x->n[on].t0, 2205)) on = next;
                }
            }
            if (on >= 0) { lead = on; top = 0; }
            else {
                for (k = 0; k < na && act[k] != lead; k++) ;
                if (k == na && na) { lead = act[na - 1]; f->resume = 1; top = 0; }
                else if (k == na && lead >= 0) {          /* let go: its release, as long as it is heard */
                    double v = rms(x, x->n[lead].chan, (uint32_t)t, (int)x->row);
                    if (v > top * .03) {       /* (an excerpt goes on by itself) */ f->lead = lead; f->level = v; f->tone = x->n[lead].snd; f->pitch = pitch_at(x, lead, x->n[lead].t1); }
                    else lead = -1;
                    continue;
                }
            }
            if (lead < 0) continue;
            f->lead = lead; f->tone = x->n[lead].snd;
            f->note = on >= 0;
            base = pitch_at(x, lead, on >= 0 ? x->n[lead].t0 + 441 : t + x->row * .5);
            from = on >= 0 ? (double)x->n[lead].t0 : t;
            f->pitch = base;
            if (on >= 0 && col == V2R_SFX && x->t[x->n[on].snd].pcm) {       /* the loudest other sample that starts here */
                double best = .35 * rms(x, x->n[on].chan, x->n[on].t0, 2205);
                for (k = 0; k < nc; k++) {
                    const RNote *m = &x->n[came[k]];
                    double l = rms(x, m->chan, m->t0, 2205);
                    if (m->chan != x->n[on].chan && x->t[m->snd].pcm && l > best) { best = l; f->mate = came[k]; }
                }
            }
            if (f->mate >= 0) {
                const RNote *a = &x->n[on], *b = &x->n[f->mate];
                const Tone *ta = &x->t[a->snd], *tb = &x->t[b->snd];
                double rel = (pitch_at(x, f->mate, b->t0 + 441) - tb->at) - (base - ta->at);
                double g = (rms(x, b->chan, b->t0, 2205) / (rms(x, tb->chan, tb->t0, 2205) + 1)) / (rms(x, a->chan, a->t0, 2205) / (rms(x, ta->chan, ta->t0, 2205) + 1) + 1e-3);
                f->mrel = 2 * iround(rel);
                f->mgain = iround(ila_log2(g + 1e-3) * 2);              /* 3 dB a step */
                f->mgain = f->mgain > 4 ? 4 : f->mgain < -4 ? -4 : f->mgain;
                if (tb->same == ta->same && !f->mrel) f->mate = -1;      /* the same sample twice */
            }
            f->level = rms(x, x->n[lead].chan, (uint32_t)from, on >= 0 ? (int)(x->row < 2205 ? 2205 : x->row) : (int)x->row);
            if (f->level > top) top = f->level;
        }
    }
}

/* No real chord fits: the music tracks play, where their own part is silent or only dying away, the notes of the
 * channels left out. A whole note at a time, never over the own part's notes, and not a pitch already sounding. */
static void borrow(Rx *x, const uint8_t *from)
{
    int i, col, r;
    for (i = 0; i < x->nn; i++) {
        const RNote *n = &x->n[i];
        const Tone *t = &x->t[n->snd];
        int len, best = -1, room = 0, dbl = 0;
        double p = real_pitch(x, n, n->pitch);
        if (!from[n->chan] || x->c->col[n->chan] != V2R_OUT || !t->pitched || t->pcm || n->row >= x->rows) continue;
        len = iround((n->t1 - n->t0) / x->row);
        if (len < 1) len = 1;
        if (n->row + len > x->rows) len = x->rows - n->row;
        for (col = 0; col < 3; col++) {
            const Ref *f = &x->ref[n->row * 4 + col];
            if (f->tone >= 0 && x->t[f->tone].pitched) {
                double q = f->pitch + real_pitch(x, &x->n[f->lead], 0), d = p - q - 12 * ila_floor((p - q) / 12 + .5);
                if (ila_fabs(d) < .6 && x->n[f->lead].t1 > n->t0 + RATE / 20) dbl = 1;
            }
        }
        if (dbl) continue;
        for (col = 2; col >= 0; col--) {
            for (r = 0; r < len; r++) {
                const Ref *f = &x->ref[(n->row + r) * 4 + col];
                double when = x->s0 + (n->row + r) * x->row;
                if (f->tone >= 0 && (f->note || x->n[f->lead].t1 > when + x->row * .3)) break;
            }
            if (r > room) { room = r; best = col; }
        }
        if (best < 0 || (room < len && room < 2)) continue;
        for (r = 0; r < len; r++) {
            Ref *f = &x->ref[(n->row + r) * 4 + best];
            double when = x->s0 + (n->row + r) * x->row;
            if (r >= room) break;
            f->row = n->row + r; f->lead = i; f->tone = n->snd; f->note = !r; f->resume = 0; f->mate = -1;
            f->pitch = pitch_at(x, i, r ? when + x->row * .5 : n->t0 + 441.0);
            f->level = rms(x, n->chan, r ? (uint32_t)when : n->t0, (int)(x->row < 2205 && !r ? 2205 : x->row));
        }
        for (r = room < len ? room : len; n->row + r < x->rows; r++) {    /* what was dying there is over */
            Ref *f = &x->ref[(n->row + r) * 4 + best];
            if (f->tone < 0 || f->note || f->resume || x->n[f->lead].t1 > x->s0 + f->row * x->row + x->row * .3) break;
            f->tone = -1; f->lead = -1;
        }
    }
}

/* the sounds' instruments, one for each octave of the pitches played */
static int make_insts(Rx *x, const Step *sp)
{
    int r, i, k;
    for (i = 0; i < x->ni; i++) free(x->in[i].d);
    x->ni = x->nlay = 0;
    for (i = 0; i < x->nt; i++) { x->t[i].lo = 1e9; x->t[i].same = i; }
    for (r = 0; r < x->rows * 4; r++) if (x->ref[r].tone >= 0 && x->ref[r].pitch < x->t[x->ref[r].tone].lo) x->t[x->ref[r].tone].lo = x->ref[r].pitch;
    /* sounds that are the same: the same harmonics, or the same excerpt */
    for (i = 0; i < x->nt; i++) for (k = 0; k < i; k++) {
        const Tone *a = &x->t[i], *b = &x->t[k];
        double ab = 0, aa = 1e-9, bb = 1e-9;
        int h, n;
        if (b->same != k || a->pitched != b->pitched || a->pcm != b->pcm) continue;
        if (a->pitched) {
            if (ila_fabs(ila_log2(a->ratio / b->ratio)) > .03) continue;
            for (h = 1; h <= (a->nh > b->nh ? a->nh : b->nh); h++) {
                double p = h <= a->nh ? a->amp[h] : 0, q = h <= b->nh ? b->amp[h] : 0;
                ab += p * q; aa += p * p; bb += q * q;
            }
            if (ab / dsqrt(aa * bb) > .985 && ila_fabs(a->attack - b->attack) < 900) {
                if (a->move || b->move) {     /* ... and go on alike */
                    double am[MAXH + 1], bm[MAXH + 1], ph[MAXH + 1];
                    double l = heard(x, a, a->len) < heard(x, b, b->len) ? heard(x, a, a->len) : heard(x, b, b->len);
                    for (n = 1; n <= 3; n++) {
                        spectrum(x, a, l * n * .25, am, ph);
                        spectrum(x, b, l * n * .25, bm, ph);
                        if (likeness(am, bm, a->nh < b->nh ? a->nh : b->nh) < .97) break;
                    }
                    if (n <= 3 || a->move != b->move) continue;
                }
                x->t[i].same = k; break;
            }
        } else {
            uint32_t la = heard(x, a, RATE / 2), lb = heard(x, b, RATE / 2);
            if (la > lb + 2205 || lb > la + 2205) continue;
            for (n = 0; n < (int)(la < lb ? la : lb); n++) {
                double p = x->st[a->chan][a->t0 + (uint32_t)n], q = x->st[b->chan][b->t0 + (uint32_t)n];
                ab += p * q; aa += p * p; bb += q * q;
            }
            if (ab / dsqrt(aa * bb) > .9) { x->t[i].same = k; break; }
        }
    }
    for (i = 0; i < x->nt; i++) { int s = x->t[i].same; if (x->t[i].lo < x->t[s].lo) x->t[s].lo = x->t[i].lo; }
    for (r = 0; r < x->rows * 4; r++) {
        Ref *f = &x->ref[r];
        int s, win, mt = -1;
        double hi;
        Inst *in;
        if (f->tone < 0) continue;
        s = x->t[f->tone].same;
        win = x->t[s].pitched ? (int)((f->pitch - x->t[s].lo + .5) / 17) : 0;
        hi = f->pitch;
        if (f->note && f->mate >= 0 && !x->t[s].pitched) {      /* only a pair that comes back often enough is worth its bytes */
            int q, uses = 0;
            mt = x->t[x->n[f->mate].snd].same;
            for (q = 0; q < x->rows * 4; q++) {
                const Ref *o = &x->ref[q];
                uses += o->tone >= 0 && o->note && o->mate >= 0 && o->mrel == f->mrel && x->t[o->tone].same == s && x->t[x->n[o->mate].snd].same == mt;
            }
            if (uses < x->lay) mt = -1; else x->nlay++;
        }
        for (i = 0; i < x->ni && !(x->in[i].tone == s && x->in[i].win == win && x->in[i].mtone == mt && (mt < 0 || x->in[i].mrel == f->mrel)); i++) ;
        if (i == x->ni) {
            if (x->ni >= 250) return 0;
            in = (Inst *)realloc(x->in, ((size_t)x->ni + 1) * sizeof *in);
            if (!in) return 0;
            x->in = in; in = &x->in[x->ni++];
            memset(in, 0, sizeof *in);
            in->tone = s; in->win = win; in->lo = f->pitch; in->topm = hi;
            in->mtone = mt;
            if (mt >= 0) { in->mrel = f->mrel; in->mgain = f->mgain; }
        }
        in = &x->in[i];
        if (f->pitch < in->lo) in->lo = f->pitch;
        if (hi > in->topm) in->topm = hi;
        f->win = i;
    }
    for (r = 0; r < x->rows * 4; r++) {
        const Ref *f = &x->ref[r];
        int k2;
        if (f->tone < 0 || !f->note || x->t[f->tone].pitched) continue;
        k2 = r + 4;
        while (k2 < x->rows * 4 && x->ref[k2].tone == f->tone && !x->ref[k2].note) k2 += 4;
        {
            double need = ((k2 - r) / 4 + 1) * x->row / RATE * ila_pow2_semis(f->pitch - x->t[f->tone].at);
            if (need > x->in[f->win].need) x->in[f->win].need = need;
        }
    }
    for (i = 0; i < x->ni; i++) for (x->in[i].up = 0; x->t[x->in[i].tone].pitched && x->in[i].lo + x->in[i].up < 36; ) x->in[i].up += 12;
    /* an excerpt no note starts (only rows where it would be dying) takes no bytes */
    for (i = 0; i < x->ni; i++) {
        if (!x->t[x->in[i].tone].pitched) {
            for (r = 0; r < x->rows * 4 && !(x->ref[r].tone >= 0 && x->ref[r].note && x->ref[r].win == i); r++) ;
            if (r == x->rows * 4) { x->in[i].rms = x->in[i].lrms = 1; x->in[i].rate = 8287; continue; }
        }
        if (!(x->t[x->in[i].tone].pitched ? make_wave(x, &x->in[i], sp) : make_excerpt(x, &x->in[i], sp))) return 0;
    }
    return 1;
}

/* the chip's level that goes with an instrument's: a wave is level all along, so the row's; a struck excerpt has its
 * own fall, so the hit's over the same stretch as the sample's */
static double hit(const Rx *x, const Ref *f, const Inst *s)
{
    const Tone *t = &x->t[s->tone];
    {
        int n = (int)(s->span * ila_pow2_semis(t->at - f->pitch) * RATE);
        double a, b;
        if (t->pitched || !f->note || f->lead < 0) return f->level;
        a = rms(x, x->n[f->lead].chan, x->n[f->lead].t0, n);
        if (s->mtone < 0 || f->mate < 0) return a;
        b = rms(x, x->n[f->mate].chan, x->n[f->mate].t0, n);
        return dsqrt(a * a + b * b);
    }
}

/* the cell of a row whose second effect is free, for a command of the song (else the second track's gives way) */
static Cell *free_fx(Block *b, int row)
{
    int i;
    for (i = 3; i >= 0; i--) { Cell *q = block_cell(b, row, i); if (!q->cmd2) return q; }
    return block_cell(b, row, 1);
}

/* the tick for a note of compact's at time T: that of the channels' note it stands for (compact has it to about a tick) */
static int mix_tick(const Rx *x, int col, double T, double tc, double tr)
{
    int i, best = -1, j;
    double d = tc * 1.6;
    for (i = 0; i < x->nn; i++) {
        const RNote *n = &x->n[i];
        if (x->c->col[n->chan] != col || ila_fabs(n->t0 - T) >= d) continue;
        d = ila_fabs(n->t0 - T); best = i;
    }
    j = best >= 0 ? x->n[best].row * x->tpl + x->n[best].dly : iround((T - x->s0) / tr);
    return j < 0 ? 0 : j;
}

/* The mixed columns, taken over from the module compact made of their channels: its samples (chords as the chip plays
 * them) and, on this song's rows, its notes (late by ticks: 1Fx0) and its volume, tick by tick */
static int put_mix(Rx *x, Song *song, Out *out, const int *track, double G, int ni)
{
    const Song *cs = x->cm;
    double tc = x->cmr.row / cs->tpl, tr = x->row / x->tpl, sc = G / (127 * x->cmr.gain);
    int col, i, p, r, num[MAX_INSTR + 1] = { 0 }, cap = 0, ok = 0;
    int rows = 0;
    for (p = 0; p < cs->seq_len; p++) rows += cs->blocks[cs->seq[p]]->rows;
    cap = rows * 32 + 1;
    for (col = 0; col < 4; col++) {
        uint8_t *V, *en, *ei;
        uint16_t *W;                      /* tick by tick: compact's vibrato, command and argument */
        int *J;                           /* where each of compact's notes goes, in this song's ticks */
        int n = 0, sp = cs->tpl, v = 0, stop = 0, cur = 0, k, vib = 0;
        if (!x->mix[col]) continue;
        V = (uint8_t *)calloc((size_t)cap, 1); en = (uint8_t *)calloc((size_t)cap, 1); ei = (uint8_t *)calloc((size_t)cap, 1);
        W = (uint16_t *)calloc((size_t)cap, sizeof *W);
        J = (int *)calloc((size_t)cap, sizeof *J);
        if (!V || !en || !ei || !W || !J) { free(V); free(en); free(ei); free(W); free(J); return 0; }
        for (p = 0; p < cs->seq_len && !stop; p++) {           /* compact's track, tick by tick */
            Block *b = cs->blocks[cs->seq[p]];
            for (r = 0; r < b->rows; r++) {
                const Cell *c = block_cell(b, r, col);
                int brk = 0;
                for (i = 0; i < 4; i++) {
                    const Cell *q = block_cell(b, r, i);
                    if (q->cmd2 == 0x09) sp = q->arg2;
                    if (q->cmd2 == 0x0F && !q->arg2) brk = 1;
                    if (q->cmd2 == 0x0B) stop = 1;
                }
                for (k = 0; k < sp && n < cap; k++, n++) {
                    if (!k) { if (c->note) { en[n] = c->note; ei[n] = c->instr; } if (c->vol) v = c->vol - 1; }
                    else if (c->cmd == 0x0D || c->cmd == 0x06) { v -= c->arg & 15; if (v < 0) v = 0; }
                    V[n] = (uint8_t)v;
                    if (!k) vib = c->cmd == 0x04 || c->cmd == 0x14 ? c->cmd << 8 | c->arg : c->cmd == 0x06 ? vib : 0;
                    W[n] = (uint16_t)vib;
                }
                if (brk || stop) break;
            }
        }
        for (i = 0; i < n; i++) if (en[i]) J[i] = mix_tick(x, col, x->cmr.s0 + i * tc, tc, tr);
        /* two notes a whole row or more apart that the rounding puts on one row: the first goes a row earlier */
        for (i = n - 1, r = -1; i >= 0; i--) if (en[i]) {
            if (r >= 0 && r - i >= x->tpl && J[i] / x->tpl == J[r] / x->tpl && J[r] >= x->tpl) J[i] = J[r] / x->tpl * x->tpl - 1;
            r = i;
        }
#define AT(T) ((k = (int)ila_floor(((T) - x->cmr.s0) / tc + .5)) < 0 ? 0 : k >= n ? 0 : V[k])
#define SC(v) iround((v) * sc)
/* the vibrato goes on where no slide needs the cell; its speed is by the tick, and the ticks here may differ */
#define VIB(I) do { if (W[I] && !c->cmd) { int ps = iround((W[I] >> 4 & 15) * tr / tc); \
        c->cmd = (uint8_t)(W[I] >> 8); c->arg = (uint8_t)((ps < 1 ? 1 : ps > 15 ? 15 : ps) << 4 | (W[I] & 15)); } } while (0)
        for (r = 0, k = 0, i = 0; r < x->rows && n; r++) {
            Out *c = &out[r * 4 + track[col]];
            double start = x->s0 + r * x->row;
            int note = -1, dly = 0, e, vol;
            for (; i < n; i++) {          /* the notes that fall on this row */
                int j;
                if (!en[i]) continue;
                j = J[i];
                if (j / x->tpl > r) break;
                if (note >= 0) x->rr->mix_lost++;
                note = i; dly = j / x->tpl == r ? j % x->tpl : 0;
            }
            if (note >= 0) {
                int ci = ei[note];
                if (!num[ci]) {
                    const Instrument *src = &cs->instr[ci];
                    Instrument *in;
                    if (ni >= MAX_INSTR || !src->smp.data) goto next;
                    num[ci] = ++ni;
                    in = &song->instr[ni];
                    instr_clear(in);
                    *in = *src;
                    in->synth = NULL;
                    in->smp.data = (int16_t *)malloc(((size_t)src->smp.length + 1) * 2);
                    if (!in->smp.data) goto next;
                    memcpy(in->smp.data, src->smp.data, (size_t)src->smp.length * 2);
                }
                vol = SC(V[note]);
                c->note = en[note]; c->ins = (uint8_t)num[ci]; c->vol = vol > 64 ? 64 : vol; cur = c->vol;
                VIB(note);
                if (dly) { c->cmd2 = 0x1F; c->arg2 = (uint8_t)(dly << 4); }
                else {
                    e = SC(AT(start + (x->tpl - 1) * tr));
                    if (x->tpl > 1 && cur - e >= x->tpl - 1) {
                        int sl = (cur - e) / (x->tpl - 1);
                        if (sl > 15) sl = 15;
                        c->cmd = 0x0D; c->arg = (uint8_t)sl; cur -= sl * (x->tpl - 1);
                    }
                }
                continue;
            }
            vol = SC(AT(start));
            if (vol > 64) vol = 64;
            if (vol != cur) { c->vol = vol; cur = vol; }
            e = SC(AT(start + (x->tpl - 1) * tr));
            if (x->tpl > 1 && cur - e >= x->tpl - 1) {
                int sl = (cur - e) / (x->tpl - 1);
                if (sl > 15) sl = 15;
                c->cmd = 0x0D; c->arg = (uint8_t)sl; cur -= sl * (x->tpl - 1);
                if (cur < 0) cur = 0;
            }
            if ((k = (int)ila_floor((start + x->row * .5 - x->cmr.s0) / tc)) >= 0 && k < n) VIB(k);
        }
#undef AT
#undef SC
#undef VIB
        free(V); free(en); free(ei); free(W); free(J);
        continue;
next:
        free(V); free(en); free(ei); free(W); free(J);
        return ok;
    }
    return 1;
}

static int write_song(Rx *x, Song *song, const VgmFile *v)
{
    int r, col, i, lr = x->again && x->back ? iround((x->back - x->s0) / x->row) : 0, ok = 0, ni = 0;
    int *resume = (int *)calloc((size_t)x->ni + 1, sizeof *resume), *num = (int *)calloc((size_t)x->ni + 1, sizeof *num);
    double *g = (double *)malloc(((size_t)x->rows * 4 + 1) * sizeof *g), G, bpm;
    Out *out = (Out *)calloc((size_t)x->rows * 4, sizeof *out);
    int ng = 0, track[4], rest[3], nr = 0;
    double pw[4] = { 0, 0, 0, 0 };
    if (!resume || !num || !g || !out) goto done;
    /* the Paula channels: the stealable column where asked, the loudest of the others on its side (it stays there) */
    for (i = 0; i < x->nch; i++) if (x->c->col[i] < 4 && x->st[i]) { double l = rms(x, i, 0, (int)x->len); pw[x->c->col[i]] += l * l; }
    track[V2R_SFX] = x->c->sfx;
    rest[nr++] = x->c->sfx ^ 3;
    for (i = 0; i < 4; i++) if (i != x->c->sfx && i != (x->c->sfx ^ 3)) rest[nr++] = i;
    for (i = 0; i < 3; i++) {
        int b = -1;
        for (col = 0; col < 3; col++) if (pw[col] >= 0 && (b < 0 || pw[col] > pw[b])) b = col;
        track[b] = rest[i]; pw[b] = -1;
    }
    for (r = 0; r < x->rows * 4; r++) {
        const Ref *f = &x->ref[r];
        if (f->tone >= 0 && (x->t[x->in[f->win].tone].pitched || f->note)) g[ng++] = hit(x, f, &x->in[f->win]) / x->in[f->win].rms;
    }
    qsort(g, (size_t)ng, sizeof *g, cmp_d);
    G = ng ? 64 / (g[(int)(ng * .995)] + 1e-9) : 1e9;
    if (x->cm && G > 127 * x->cmr.gain) G = 127 * x->cmr.gain;       /* the mix's volumes must fit in 64 as well */
    if (G > 1e8) goto done;
    song_clear(song);
    snprintf(song->name, sizeof song->name, "%s", v->title[0] ? v->title : "VGM remix");
    snprintf(song->author, sizeof song->author, "%s", v->author);
    if (!song_set_tracks(song, 4)) goto done;
    bpm = 2.5 * RATE * x->tpl / x->row + .005;
    song->bpm = (int)bpm; song->bpm_frac = (int)((bpm - song->bpm) * 100);
    song->tpl = x->tpl;
    for (i = 0; i < x->ni; i++) if (x->in[i].len) num[i] = ++ni;
    for (r = 0; r < x->rows * 4; r++) if (x->ref[r].tone >= 0 && x->ref[r].resume && x->in[x->ref[r].win].llen && (x->in[x->ref[r].win].loop || x->in[x->ref[r].win].nwin) && !resume[x->ref[r].win]) resume[x->ref[r].win] = ++ni;
    if (ni > MAX_INSTR) goto done;
    for (i = 0; i < x->ni * 2; i++) {
        const Inst *s = &x->in[i % x->ni];
        int rest = s->loop + (s->nwin ? (s->nwin - 1) * s->llen : 0);
        int no = i < x->ni ? num[i] : resume[i - x->ni], from = i < x->ni ? 0 : rest, k, n = s->len - from;
        Instrument *in;
        if (!no) continue;
        in = &song->instr[no];
        instr_clear(in);
        in->type = INST_SAMPLE; in->volume = 64;
        snprintf(in->name, sizeof in->name, "%s %d%s", !x->t[s->tone].pitched ? "excerpt" : s->loop ? "attack+wave" : "wave", s->n, from ? " (loop)" : "");
        in->smp.data = (int16_t *)malloc(((size_t)n + 1) * 2);
        if (!in->smp.data) goto done;
        for (k = 0; k < n; k++) in->smp.data[k] = (int16_t)(s->d[from + k] * 256);
        in->smp.length = (uint32_t)n; in->smp.bits = 8;
        in->smp.loop_start = (uint32_t)(s->llen ? rest - from : 0); in->smp.loop_len = (uint32_t)s->llen;
        if (s->nwin && !from) {
            in->wave_first = (uint32_t)s->loop; in->wave_step = (uint16_t)s->llen; in->wave_wait = (uint8_t)s->wait;
            snprintf(in->name, sizeof in->name, "moving wave %d x%d", s->n, s->nwin);
        }
        in->smp.base_rate = (uint32_t)iround(s->rate * ila_pow2_semis(-s->up));
    }
    for (i = 0; i < x->rows * 4; i++) out[i].vol = -1;
    for (col = 0; col < 4; col++) {
        int cur = 0, sounding = 0, curnote = -1, curft = 0, curinst = -1;
        double age = 0;
        for (r = 0; r < x->rows; r++) {
            const Ref *f = &x->ref[r * 4 + col];
            Out *c = &out[r * 4 + track[col]];
            const Tone *t;
            const Inst *s;
            int vol, note, ft = 0, start;
            double m;
            if (f->tone < 0) {
                if (sounding) { c->vol = 0; sounding = 0; cur = 0; }
                continue;
            }
            s = &x->in[f->win]; t = &x->t[s->tone];
            vol = iround(hit(x, f, s) * G / s->rms);
            if (vol > 64) vol = 64;
            start = f->note || f->resume || !sounding || (curinst != f->win && !f->note && x->t[f->tone].pitched);
            if (!t->pitched) {            /* an excerpt has its own fall; once in its loop the column gives it */
                int en = 13 + iround(f->pitch - t->at);
                while (en < 1) en += 12;
                while (en > 96) en -= 12;
                if (f->note) {
                    c->note = (uint8_t)en; c->ins = (uint8_t)num[f->win]; c->vol = vol < 1 ? 1 : vol; sounding = 1; cur = c->vol; curinst = f->win; age = 0;
                    if (x->n[f->lead].dly) { c->cmd2 = 0x1F; c->arg2 = (uint8_t)(x->n[f->lead].dly << 4); }
                    continue;
                }
                age += x->row / RATE;
                vol = iround(f->level * G / s->lrms);
                if (vol > 64) vol = 64;
                if (f->resume || curinst < 0 || x->in[curinst].tone != s->tone) {      /* another note was in between: its loop, or silence */
                    if (resume[f->win]) { c->note = (uint8_t)en; c->ins = (uint8_t)resume[f->win]; c->vol = vol; cur = vol; sounding = 1; age = 1e9; }
                    else { c->vol = 0; cur = 0; sounding = 0; }
                    curinst = f->win;
                } else if (sounding && s->llen && age >= s->loop / (s->rate * ila_pow2_semis(en - 13)) && ila_fabs(vol - cur) > (cur * .15 > 1.5 ? cur * .15 : 1.5)) { c->vol = vol; cur = vol; }
                continue;
            }
            m = f->pitch;
            note = iround(m) + s->up - 35;
            if (ila_fabs(m - iround(m)) > .12) { ft = iround((m - iround(m)) * 8); }
            while (note < 1) note += 12;
            while (note > 96) note -= 12;
            c->cmd = 0; c->arg = 0;
            if (start) {
                c->note = (uint8_t)note;
                c->ins = (uint8_t)(!f->note && resume[f->win] ? resume[f->win] : num[f->win]);
                c->vol = vol; cur = vol;
                if (ft) { c->cmd = 0x15; c->arg = (uint8_t)ft; }
                if (f->note && x->n[f->lead].dly) { c->cmd2 = 0x1F; c->arg2 = (uint8_t)(x->n[f->lead].dly << 4); }
                sounding = 1; curinst = f->win;
            } else {
                if (note != curnote || ft != curft) {      /* the pitch moved: no new attack */
                    c->note = (uint8_t)note;
                    c->cmd = 0x0F; c->arg = 0xFD; c->cmd2 = 0x15; c->arg2 = (uint8_t)ft;
                }
                if (ila_fabs(vol - cur) > (cur * .12 > 1.5 ? cur * .12 : 1.5) || (!vol && cur)) { c->vol = vol; cur = vol; }
            }
            curnote = note; curft = ft;
            /* a fall inside the row: a slide */
            if (r + 1 < x->rows && !c->cmd2) {
                const Ref *nx = &x->ref[(r + 1) * 4 + col];
                if (nx->tone >= 0 && !nx->note && !nx->resume) {
                    int to = iround(nx->level * G / x->in[nx->win].rms), d = cur - to, sl = d / (x->tpl - 1);
                    if (sl > 0 && d > cur / 4) { if (sl > 15) sl = 15; c->cmd2 = 0x0D; c->arg2 = (uint8_t)sl; cur -= sl * (x->tpl - 1); if (cur < 0) cur = 0; }
                }
            }
        }
    }
    if (x->cm && !put_mix(x, song, out, track, G, ni)) goto done;
    {
        int n = 0, b, lb = 0;
        for (r = 0; r < x->rows; r++) {
            if (r && r == lr) {
                if (n & 63) { Cell *q = free_fx(song->blocks[(n - 1) / 64], (n - 1) & 63); q->cmd2 = 0x0F; q->arg2 = 0; n = (n + 63) & ~63; }
                lb = n / 64;
            }
            b = n / 64;
            if (b >= MAX_BLOCKS) goto done;
            while (b >= song->num_blocks) if (song_add_block(song, 64) < 0) goto done;
            song->seq[b] = (uint16_t)b; song->seq_len = b + 1;
            for (i = 0; i < 4; i++) {
                const Out *c = &out[r * 4 + i];
                Cell *q = block_cell(song->blocks[b], n & 63, i);
                q->note = c->note; q->instr = c->ins; q->vol = (uint8_t)(c->vol + 1); q->cmd = c->cmd; q->arg = c->arg; q->cmd2 = c->cmd2; q->arg2 = c->arg2;
            }
            n++;
        }
        if ((n & 63) || lb) {             /* the last row: stop the pattern, or back to the loop's block */
            Cell *q = free_fx(song->blocks[(n - 1) / 64], (n - 1) & 63);
            q->cmd2 = lb ? 0x0B : 0x0F; q->arg2 = (uint8_t)lb;
        }
    }
    for (i = 0; i < x->nch; i++) x->rr->track[i] = x->c->col[i] < 4 ? (uint8_t)track[x->c->col[i]] : V2R_OUT;
    ok = 1;
done:
    free(resume); free(num); free(g); free(out);
    return ok;
}

/* the notes of each channel that the module plays: on their row the column has a note or a chord member of their pitch
 * class (a drum: its column starts a sound there) */
static void coverage(Rx *x)
{
    int i;
    memset(x->rr->notes, 0, sizeof x->rr->notes); memset(x->rr->heard, 0, sizeof x->rr->heard); memset(x->rr->lead, 0, sizeof x->rr->lead);
    for (i = 0; i < x->nn; i++) {
        const RNote *n = &x->n[i];
        int col, hit = 0;
        x->rr->notes[n->chan]++;
        for (col = 0; col < 4 && !hit; col++) {
            const Ref *f;
            if (n->row >= x->rows) break;
            f = &x->ref[n->row * 4 + col];
            if (f->tone < 0) continue;
            if (!x->t[n->snd].pitched) { hit = f->note && x->c->col[n->chan] == col && !x->t[f->tone].pitched; continue; }
            if (!x->t[f->tone].pitched) continue;
            {
                double p = f->pitch + real_pitch(x, &x->n[f->lead], 0), q = real_pitch(x, n, n->pitch), d = p - q - 12 * ila_floor((p - q) / 12 + .5);
                if (ila_fabs(d) < .6) hit = 1;
            }
        }
        if (x->c->col[n->chan] < 4 && x->mix[x->c->col[n->chan]]) hit = 1;
        x->rr->heard[n->chan] += hit;
        for (col = 0; col < 4; col++) if (n->row < x->rows && x->ref[n->row * 4 + col].lead == i) { x->rr->lead[n->chan]++; break; }
    }
}

static void rx_free(Rx *x)
{
    int i;
    for (i = 0; i < V2S_MAX_CHAN; i++) free(x->st[i]);
    for (i = 0; i < x->ni; i++) free(x->in[i].d);
    if (x->cm) song_free(x->cm);
    free(x->n); free(x->p); free(x->pof); free(x->pnext); free(x->t); free(x->in); free(x->ref);
    free(x);
}

static int cmp_note(const void *a, const void *b)
{
    const RNote *p = (const RNote *)a, *q = (const RNote *)b;
    return p->t0 != q->t0 ? (p->t0 < q->t0 ? -1 : 1) : p->chan - q->chan;
}

/* how much a channel tells: its loudness over the song, more if its notes are not those the other columns play */
static double worth(const Rx *x, int ch)
{
    int i, j = 0, n = 0, new_ = 0;
    for (i = 0; i < x->nn; i++) {
        const RNote *a = &x->n[i];
        int same = 0;
        if (a->chan != ch) continue;
        n++;
        while (j < x->nn && x->n[j].t1 + RATE < a->t0) j++;
        for (int k = j; k < x->nn && x->n[k].t0 <= a->t0 + RATE / 33; k++) {
            const RNote *b = &x->n[k];
            if (b->chan == ch || x->c->col[b->chan] >= 2 || b->t1 <= a->t0) continue;
            if (iround(real_pitch(x, b, b->pitch) - real_pitch(x, a, a->pitch)) % 12 == 0) same = 1;
        }
        new_ += !same;
    }
    return rms(x, ch, 0, (int)x->len) * (.3 + (n ? (double)new_ / n : 0));
}

static int baked(Song *song, uint32_t *size)
{
    uint8_t *d = NULL;
    char rep[2048];
    if (!bake_project(song, &d, size, rep, sizeof rep)) return 0;
    free(d);
    return 1;
}

/* the mixed columns made by compact with the channels of set, in at most room bytes (0 = any). 0: it does not fit, or
 * only with its samples reduced too far */
static int mix_try(Rx *x, const VgmFile *v, const V2SOptions *o, const int *set, long room)
{
    V2COptions cc;
    V2SOptions oo = *o;
    V2SReport *r2 = (V2SReport *)malloc(sizeof *r2);
    int i, made = 0;
    memset(&cc, 0, sizeof cc); memset(cc.col, V2C_OUT, sizeof cc.col);
    cc.keep_order = 1; cc.max_bytes = (int)room;
    for (i = 0; i < x->nch; i++) if (set[i]) { cc.col[i] = x->c->col[i]; cc.db[i] = x->c->db[i]; cc.whole[i] = x->c->whole[i]; }
    oo.row_samples = (uint32_t)iround(x->row); oo.progress = NULL;
    if (x->cm) song_free(x->cm);
    x->cm = song_new();
    if (r2 && x->cm) made = v2s_compact(v, &oo, &cc, x->cm, r2, &x->cmr);
    free(r2);
    return made && x->cmr.fits && x->cmr.step <= 5;
}

static long room_for(const V2ROptions *c, uint32_t base, int over)
{
    long room = c->max_bytes > 0 ? (long)c->max_bytes - (long)base + 1200 - over : 0;
    return c->max_bytes > 0 && room < 1 ? 1 : room;
}

/* the share of a channel's notes whose pitch class no channel of set sounds at that moment */
static double fresh(const Rx *x, int ch, const int *set)
{
    int i, j = 0, k, n = 0, new_ = 0;
    for (i = 0; i < x->nn; i++) {
        const RNote *a = &x->n[i];
        int same = 0;
        if (a->chan != ch) continue;
        n++;
        while (j < x->nn && x->n[j].t1 + RATE < a->t0) j++;
        for (k = j; k < x->nn && x->n[k].t0 <= a->t0 + RATE / 33 && !same; k++) {
            const RNote *b = &x->n[k];
            if (b->chan != ch && set[b->chan] && b->t1 > a->t0 && iround(real_pitch(x, b, b->pitch) - real_pitch(x, a, a->pitch)) % 12 == 0) same = 1;
        }
        new_ += !same;
    }
    return n ? (double)new_ / n : 0;
}

/* Which of the candidates go into the mix: the pair that costs least for what it tells (voices that move together make
 * few different chords), then one channel at a time the same way, while the mix fits with its samples not reduced too
 * far. A single candidate is taken alone. Returns how many; 0 also when not even two fit */
static int pick_mix(Rx *x, const VgmFile *v, const V2SOptions *o, const uint8_t *cand, long room, int *set)
{
    int m[V2S_MAX_CHAN], nm = 0, ns = 0, a, b, i;
    double have = 0;
    for (i = 0; i < x->nch; i++) if (cand[i]) m[nm++] = i;
    memset(set, 0, V2S_MAX_CHAN * sizeof *set);
    if (nm == 1) { set[m[0]] = 1; if (mix_try(x, v, o, set, room)) return 1; set[m[0]] = 0; return 0; }
    while (ns < nm) {
        int ba = -1, bb = -1;
        double best = 1e30, size_ = 0;
        for (a = 0; a < nm; a++) {
            if (set[m[a]]) continue;
            for (b = ns ? nm - 1 : a + 1; b < nm; b++) {
                double sc;
                set[m[a]] = 1; if (!ns) set[m[b]] = 1;
                if (mix_try(x, v, o, set, room)) {
                    double wa, wb = 0, cost;
                    /* a note the mix has already, octaves apart, adds little: a fifth of a chord is not the chord */
                    set[m[a]] = 0; if (!ns) set[m[b]] = 0;
                    wa = worth(x, m[a]) * (.2 + fresh(x, m[a], set));
                    if (!ns) { set[m[a]] = 1; wb = worth(x, m[b]) * (.2 + fresh(x, m[b], set)); set[m[b]] = 1; }
                    set[m[a]] = 1;
                    /* samples reduced to make room are part of the price: a voice that fits only so is dear */
                    cost = x->cmr.size * (1 + .25 * x->cmr.step);
                    sc = (cost - have) / (wa + wb + 1);
                    if (sc < best) { best = sc; ba = m[a]; bb = ns ? -1 : m[b]; size_ = cost; }
                }
                set[m[a]] = 0; if (!ns) set[m[b]] = 0;
                if (ns) break;
            }
        }
        if (ba < 0) break;
        set[ba] = 1; ns++;
        if (bb >= 0) { set[bb] = 1; ns++; }
        have = size_;
    }
    return ns;
}

/* the column of the harmony without a mix: its most telling channel alone */
static void one_voice(Rx *x)
{
    int i, best = -1;
    for (i = 0; i < x->nch; i++) if (x->c->col[i] == 2 && (best < 0 || worth(x, i) > worth(x, best))) best = i;
    for (i = 0; i < x->nch; i++) if (x->c->col[i] == 2 && i != best) x->c->col[i] = V2R_OUT;
}

static int remix_view(const VgmFile *v, const V2SOptions *o, V2ROptions *c, Song *song, V2SReport *r, V2RReport *rr)
{
    V2SNotes q;
    Rx *x;
    int i, j, k = 0, k0, ok = 0, *keyn = NULL;
    uint8_t harm[V2S_MAX_CHAN] = { 0 };      /* the channels proposed for the harmony */
    uint32_t *score = NULL;
    uint8_t cand[V2S_MAX_CHAN] = { 0 };      /* the channels of mixed columns: column + 1 */
    memset(rr, 0, sizeof *rr);
    if (!v2s_notes(v, o, r, &q)) return 0;
    x = (Rx *)calloc(1, sizeof *x);
    if (!x) { v2s_notes_free(&q); return 0; }
    sin_init();
    x->o = o; x->c = c; x->rr = rr; x->nch = r->nchan; x->len = q.end;
    x->again = v->loop_ev >= 0 && v->loop_samples && v->loop_samples <= v->total_samples && x->len == v->total_samples;
    x->back = x->again ? v->total_samples - v->loop_samples : 0;
    snprintf(r->msg, sizeof r->msg, "Out of memory");
    x->n = (RNote *)calloc((size_t)q.nn + 1, sizeof *x->n);
    x->p = (V2SPitch *)calloc((size_t)q.np + 1, sizeof *x->p);
    x->pof = (int *)malloc(((size_t)q.nn + 1) * sizeof *x->pof);
    x->pnext = (int *)malloc(((size_t)q.np + 1) * sizeof *x->pnext);
    x->t = (Tone *)calloc((size_t)q.nn + 1, sizeof *x->t);
    keyn = (int *)calloc((size_t)q.nn + 1, sizeof *keyn);
    score = (uint32_t *)calloc((size_t)q.nn + 1, sizeof *score);
    if (!score || !x->n || !x->p || !x->pof || !x->pnext || !x->t || !keyn) goto done;
    for (i = 0; i < q.nn; i++) if (q.n[i].t1 > q.n[i].t0) {
        RNote *n = &x->n[x->nn++];
        n->t0 = q.n[i].t0; n->t1 = q.n[i].t1; n->pitch = q.n[i].pitch; n->chan = q.n[i].chan; n->snd = q.n[i].ins; n->vol = q.n[i].vol;
        n->first = i;
        n->dly = q.n[i].half;             /* kept here until the sounds are measured */
    }
    if (!x->nn) { snprintf(r->msg, sizeof r->msg, "No notes"); goto done; }
    qsort(x->n, (size_t)x->nn, sizeof *x->n, cmp_note);
    /* pitch moves, by note */
    {
        int *at = (int *)malloc(((size_t)q.nn + 1) * sizeof *at);
        if (!at) goto done;
        for (i = 0; i < q.nn; i++) at[i] = -1;
        for (i = 0; i < x->nn; i++) { at[x->n[i].first] = i; x->pof[i] = -1; }
        memcpy(x->p, q.p, (size_t)q.np * sizeof *x->p);
        for (i = q.np - 1; i >= 0; i--) if (at[x->p[i].note] >= 0) { int k2 = at[x->p[i].note]; x->pnext[i] = x->pof[k2]; x->pof[k2] = i; }
        free(at);
    }
    if (!make_stems(x, v, r)) goto done;
    /* the sounds: V2SNote.ins becomes a Tone's index; each measured on its longest note */
    for (i = 0; i < x->nn; i++) {
        RNote *n = &x->n[i];
        uint32_t end = x->len, l;
        for (k = 0; k < x->nt && x->t[k].key != n->snd; k++) ;
        if (k == x->nt) { x->t[k].key = n->snd; x->t[k].pcm = n->snd < 0; x->nt++; }
        {
            int j;
            for (j = i + 1; j < x->nn; j++) if (x->n[j].chan == n->chan && x->n[j].t0 > n->t0) { end = x->n[j].t0; break; }
        }
        l = x->t[k].pcm ? end - n->t0 : n->t1 - n->t0;      /* a sample goes on after its "key off" */
        if (l > end - n->t0) l = end - n->t0;
        if (n->t0 + l > x->len) l = x->len - n->t0;
        {
            uint32_t sc = x->pof[i] >= 0 ? l / 4 : l;       /* rather one whose pitch stays */
            if (sc > score[k] && rms(x, n->chan, n->t0, 2205) > 20) { score[k] = sc; x->t[k].len = l; x->t[k].t0 = n->t0; x->t[k].chan = n->chan; keyn[k] = i; }
        }
        n->snd = k;
    }
    for (k = 0; k < x->nt; k++) {
        Tone *t = &x->t[k];
        const RNote *n = &x->n[keyn[k]];
        if (!t->len) { t->len = 441; t->t0 = n->t0; t->chan = n->chan; }
        if (t->t0 + t->len > x->len) t->len = x->len - t->t0;
        t->at = pitch_at(x, keyn[k], t->t0 + 2205);
        analyse_tone(x, t, t->at, x->n[keyn[k]].dly);
        if (c->whole[t->chan]) t->pitched = 0;
        {   /* the mark is the sound's: whichever channel the model note is on */
            int q;
            for (q = 0; q < x->nn; q++) if (x->n[q].snd == k && c->move[x->n[q].chan]) t->move = 1;
        }
        if (t->pcm && heard(x, t, t->len) < RATE / 2) t->pitched = 0;           /* a short sample that dies by itself: a hit,
                                                                                * however periodic (kicks and toms are) */
        if (t->pitched) model_tone(x, t);
    }
    if (!c->given) propose(x, r);
    else for (i = 0; i < x->nch; i++) {
        int cnt = 0, d = 0;
        for (k = 0; k < x->nn; k++) if (x->n[k].chan == i) { cnt++; d += !x->t[x->n[k].snd].pitched; }
        rr->twin[i] = -1; rr->drum[i] = cnt && d * 10 >= cnt * 6;
    }
    /* a music column of several channels is mixed from the chip when asked ('+'); proposed without, one voice only */
    for (i = 0; i < 4; i++) x->mix[i] = 0;
    for (i = 0; i < x->nch; i++) if (c->col[i] < 3 && c->chords[c->col[i]]) x->mix[c->col[i]] = 1;
    if (!c->given) for (i = 0; i < x->nch; i++) if (c->col[i] == 2) harm[i] = 1;
    if (!c->given && !x->mix[2]) one_voice(x);
    for (i = 0; i < x->nch; i++) cand[i] = c->col[i] < 3 && x->mix[c->col[i]] ? (uint8_t)(c->col[i] + 1) : 0;
    fit_row(x, o->row_samples ? o->row_samples : q.row);
    x->ref = (Ref *)calloc((size_t)x->rows * 4, sizeof *x->ref);
    if (!x->ref) goto done;
    follow(x);
    /* Proposed columns with the harmony mixed. Where the excerpts take much of the file, shorter ones may buy more voices:
     * the steps are tried, and the first that brings (nearly) the most is taken. Where not even two voices fit at any of
     * them, there is no mix: real chords cannot be had, and the left-out channels fill the tracks' silences instead. */
    k0 = 0;
    if (!c->given && x->mix[2]) {
        double cover[4] = { 0, 0, 0, 0 }, most = 0;
        for (k = 0; k < 4; k++) {
            uint32_t base = 0, ex = 0;
            int set[V2S_MAX_CHAN], ns;
            if (!make_insts(x, &steps[k]) || !write_song(x, song, v) || !baked(song, &base)) { snprintf(r->msg, sizeof r->msg, "The song does not fit in a module"); goto done; }
            for (i = 0; i < x->ni; i++) if (!x->t[x->in[i].tone].pitched) ex += (uint32_t)x->in[i].len;
            ns = pick_mix(x, v, o, cand, room_for(c, base, 0), set);
            if (ns >= 2) for (i = 0; i < x->nch; i++) if (set[i]) cover[k] += worth(x, i);
            if (cover[k] > most) most = cover[k];
            if (!k && ns >= 2 && (c->max_bytes <= 0 || ex <= (uint32_t)c->max_bytes / 2)) break;
        }
        if (most > 0) while (cover[k0] < most * .87) k0++;
        else {
            x->mix[2] = 0;
            c->chords[2] = 0;
            for (i = 0; i < x->nch; i++) cand[i] = 0;
            one_voice(x);
            follow(x);
            borrow(x, harm);
        }
    }
    /* the single voices first, then the mix in the bytes left; a mix too big loses its least telling channel, then the
     * voices' samples give way */
    /* at each step: every pair of samples that start together as one excerpt, then only the frequent pairs, then none */
    for (j = k0 * 3; j < NSTEP * 3; j++) {
        uint32_t size = 0, base = 0;
        int mixed = x->mix[0] || x->mix[1] || x->mix[2];
        k = j / 3;
        x->lay = j % 3 == 0 ? 2 : j % 3 == 1 ? 8 : 1 << 30;
        if (j % 3 && !x->nlay) continue;      /* no pair last time: the same file again */
        if (!make_insts(x, &steps[k])) { snprintf(r->msg, sizeof r->msg, "Too many sounds, or out of memory"); goto done; }
        if (x->cm) { song_free(x->cm); x->cm = NULL; }
        if (!mixed) {
            if (!write_song(x, song, v) || !baked(song, &size)) { snprintf(r->msg, sizeof r->msg, "The song does not fit in a module"); goto done; }
        } else {
            int set[V2S_MAX_CHAN], over = 0, ns;
            if (!write_song(x, song, v) || !baked(song, &base)) { snprintf(r->msg, sizeof r->msg, "The song does not fit in a module"); goto done; }
again:
            ns = pick_mix(x, v, o, cand, room_for(c, base, over), set);
            if (!ns || !mix_try(x, v, o, set, room_for(c, base, over))) {
                for (i = 0; i < x->nch; i++) if (cand[i]) c->col[i] = cand[i] - 1;
                if (j + 1 < NSTEP * 3) continue;
                snprintf(r->msg, sizeof r->msg, "The mix does not fit in the limit"); goto done;
            }
            for (i = 0; i < x->nch; i++) c->col[i] = cand[i] ? set[i] ? cand[i] - 1 : V2R_OUT : c->col[i];
            if (!write_song(x, song, v) || !baked(song, &size)) { snprintf(r->msg, sizeof r->msg, "The song does not fit in a module"); goto done; }
            if (c->max_bytes > 0 && (long)size > c->max_bytes && over < 12000) {
                for (i = 0; i < x->nch; i++) if (cand[i]) c->col[i] = cand[i] - 1;
                over += (int)(size - (uint32_t)c->max_bytes) + 200; goto again;
            }
            if (c->max_bytes > 0 && (long)size > c->max_bytes && j + 1 < NSTEP * 3) {
                for (i = 0; i < x->nch; i++) if (cand[i]) c->col[i] = cand[i] - 1;
                continue;
            }
        }
        rr->size = size; rr->step = k; rr->fits = c->max_bytes <= 0 || (long)size <= c->max_bytes;
        if (rr->fits) break;
    }
    {
        uint32_t sm = 0;
        for (i = 1; i <= MAX_INSTR; i++) if (song->instr[i].type == INST_SAMPLE) { sm += (song->instr[i].smp.length + 1) & ~1u; rr->instruments++; }
        rr->samples = sm;
    }
    rr->mix_step = x->cm ? x->cmr.step : -1;
    for (i = 0; i < x->nch; i++) {
        rr->mixed[i] = (uint8_t)(c->col[i] < 4 && x->mix[c->col[i]]);
        if (c->col[i] >= 4) rr->track[i] = V2R_OUT;
    }
    rr->sounds = x->nt;
    for (i = 0; i < x->ni && rr->nex < V2R_EXCERPTS; i++) if (x->in[i].len && (!x->t[x->in[i].tone].pitched || x->t[x->in[i].tone].pcm)) {
        V2RExcerpt *e = &rr->ex[rr->nex++];
        const Inst *in = &x->in[i];
        const Tone *t = &x->t[in->tone];
        e->chan = t->chan;
        e->at = t->t0 / (double)RATE;
        e->chip = heard(x, t, t->len) / (double)RATE;
        e->asked = in->need > 0 && in->need < e->chip ? in->need : e->chip;
        e->kept = t->pitched ? 0 : in->len / in->rate;
        e->rate = t->pitched ? 0 : (int)in->rate;
        e->looped = in->llen > 0;
    }
    for (i = 0; i < x->ni && rr->nmv < V2R_MOVING; i++) if (x->t[x->in[i].tone].pitched && x->in[i].nwin) {
        V2RMoving *m = &rr->mv[rr->nmv++];
        const Inst *in = &x->in[i];
        const Tone *t = &x->t[in->tone];
        int q;
        m->chan = t->chan; m->windows = in->nwin; m->wait = in->wait; m->bytes = (in->nwin - 1) * in->llen;
        m->at = t->t0 / (double)RATE; m->change = in->change; m->first = -1;
        for (q = 0; q < x->rows * 4; q++) if (x->ref[q].tone >= 0 && x->ref[q].win == i && x->ref[q].note) {
            if (!m->notes++) m->first = (x->s0 + q / 4 * x->row) / RATE;
        }
    }
    coverage(x);
    r->bpm = song->bpm + song->bpm_frac / 100.0; r->tpl = x->tpl; r->rows = x->rows; r->row_samples = (uint32_t)iround(x->row);
    snprintf(r->msg, sizeof r->msg, "%d sounds, %d instruments, ILBK %u bytes (samples %u)%s", rr->sounds, rr->instruments, (unsigned)rr->size, (unsigned)rr->samples, rr->fits ? "" : ": over the limit");
    ok = 1;
done:
    free(keyn); free(score);
    rx_free(x);
    v2s_notes_free(&q);
    return ok;
}

int v2s_remix(const VgmFile *v, const V2SOptions *o, V2ROptions *c, Song *song, V2SReport *r, V2RReport *rr)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = remix_view(w, o, c, song, r, rr);
    vgm_opl_view_free(w, &opl);
    return ok;
}
