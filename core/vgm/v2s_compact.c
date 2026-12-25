/*
 * IlaMED - compact module: see v2s_compact.h
 *
 * 1. every chip channel is rendered alone (its "stem"), the source of every sound and every level here;
 * 2. the notes go on rows and, column by column, become events: the notes that start together and those still held;
 * 3. events with the same notes (transposed up to an octave) share one sample;
 * 4. a sample is its attack and a loop. Single notes loop one cycle. A chord is mixed from its notes' single sounds,
 *    each looped on its own, so that its loop holds only the notes that go on, and whole cycles of every one of them;
 * 5. the volume column gives each row the level the stems have there, down to silence when the notes are let go.
 *
 * License: GPL-2.0-or-later
 */
#include "v2s_compact.h"
#include "vgmplay.h"
#include "../fmt_bake.h"
#include "../ila_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define RATE 44100
#define MAXV 18                           /* voices in one event */
#define ROOT 14                           /* the highest pattern note a sample's own pitch gets, as a base */

typedef struct { uint32_t t0, t1, on; double hz; int semi, chan, ins, vol; uint8_t leg, half; } CNote;
typedef struct {
    int col, row, root, nv, snd, cut, rows, stop;       /* cut: the row it is let go at; stop: frames from t, a rest shorter than a row */
    uint32_t t, te;
    int v[MAXV];                          /* notes, in the order of their pitch */
    uint8_t held[MAXV];                   /* 1: it was sounding already, or goes on with a new pitch */
    double w;
    double *lev;                          /* the volume of each row */
    uint8_t gated;                        /* let go well before the next, its harmonics gone: 1 + how many rows it was held */
} Ev;
typedef struct {
    int first, uses, ex, best, hi, root, loop, llen, len, note;
    double *y, fs, amp, top, sc;
} Snd;
/* a stretch where a driver swings a channel's pitch to and fro (a vibrato): peak depth in semitones, period in samples.
 * From hold to t1 the stems keep the chip at the centre, and an effect swings the module's note */
typedef struct { uint32_t t0, t1, hold, per; int chan; double depth; } Vb;
typedef struct { uint32_t t; double p; } Pt;              /* a note's pitch from t on */
/* a note's sound alone: the attack and one cycle, and the level it falls with */
typedef struct { int ins, win, semi, len, att, per, lp, ne; float *z, *e; double fs; } One;

/* what a sample may take. Each step down gives bytes back, the least heard first */
typedef struct { double fmin, fmax, fmix, att1, attn, lmin, amax; } Lim;
static const Lim lims[] = {
    { 12000, 14500, 14000, .150, .0825, .030, .120 },
    { 12000, 14000, 13500, .100, .0800, .030, .100 },
    { 11000, 13000, 12500, .080, .0750, .025, .090 },
    { 10000, 12000, 11500, .080, .0700, .020, .080 },
    {  9000, 10500, 10000, .080, .0640, .020, .080 },
    {  8500,  9900,  9500, .075, .0600, .018, .075 },
    {  8000,  9300,  9000, .070, .0560, .015, .070 },
    {  7000,  8000,  8000, .060, .0480, .015, .060 } };
#define NLIM ((int)(sizeof lims / sizeof lims[0]))
#define TOP_RATE 16800.0
#define SRC_RATE 24000.0
#define OVERLAP 882                       /* 20 ms: a note that goes on no longer than this into another one's time is over */
#define LOOPMIX 256                       /* the shortest loop of a mixed track, samples */

typedef struct {
    const V2SOptions *o;
    const V2COptions *c;
    int nch, nn, ne, ns, no, col[V2S_MAX_CHAN], rows, tpl, nc;      /* nc: the columns, the song's tracks */
    int16_t *st[V2S_MAX_CHAN];            /* the stems */
    uint8_t psg[V2S_MAX_CHAN];            /* a PSG voice: see psg_centre(); silence may not be 0, so only changes count, sounding() */
    uint8_t opm[V2S_MAX_CHAN];            /* a YM2151 voice */
    double *cs[V2S_MAX_CHAN];             /* running sum of their weighted energy */
    uint32_t len, back;                   /* back: where the music goes back to, 0 = the start */
    int again;                            /* it goes round */
    CNote *n;
    Vb *vib;
    int nvib, capvib;
    Ev *ev;
    Snd *snd;
    One *one;
    double row, s0, ref;
    int percent;
    double gain;                          /* set by write_song() */
    const V2CSource *src;                 /* not a VGM: where the stems come from */
    const char *title, *author;
    double keep;                          /* a source: the most seconds of a sound that does not loop */
} Cx;

static double dsqrt(double x)
{
    double y;
    int i;
    if (x <= 0) return 0;
    y = ila_exp2(0.5 * ila_log2(x));
    for (i = 0; i < 4; i++) y = 0.5 * (y + x / y);       /* to the last bit: the FFT's angles are made of roots of roots */
    return y;
}

#define CHIP_LEVEL (1.4142135623730951 / 254)

static double db_gain(double db) { return ila_exp2(db / 6.0205999132796); }
static int iround(double x) { return (int)ila_floor(x + 0.5); }
static double rms_d(const double *x, int n) { double s = 0; int i; for (i = 0; i < n; i++) s += x[i] * x[i]; return n > 0 ? dsqrt(s / n) : 0; }

static void report(Cx *x, int p)
{
    if (p > x->percent && x->o->progress) x->o->progress(x->o->progress_ud, p);
    if (p > x->percent) x->percent = p;
}

/* sin and cos of 2 pi k / 2^m, from half angles: a table of sines */
#define SINN 4096
static double *sint;
static int sin_init(void)
{
    double c[13], s[13], cc = -1, ss = 0;
    int i, k;
    if (sint) return 1;
    sint = (double *)malloc((SINN + 1) * sizeof *sint);
    if (!sint) return 0;
    for (k = 11; k >= 0; k--) {           /* the angle 2 pi 2^k / SINN */
        if (k == 11) { c[k] = -1; s[k] = 0; } else { double nc = dsqrt((1 + cc) / 2); ss = k == 10 ? 1 : dsqrt((1 - cc) / 2); if (k == 10) nc = 0; cc = nc; c[k] = cc; s[k] = ss; }
    }
    for (i = 0; i <= SINN; i++) {
        double a = 1, b = 0, t;
        for (k = 0; k < 12; k++) if (i >> k & 1) { t = a * c[k] - b * s[k]; b = a * s[k] + b * c[k]; a = t; }
        sint[i] = b;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* resampling: a windowed sinc, ten zero crossings a side               */
/* ------------------------------------------------------------------ */
#define SZ 10
#define SS 256
static float *sinc;
static int sinc_init(void)
{
    int i;
    double i0b = 0;
    if (sinc) return 1;
    if (!sin_init()) return 0;
    sinc = (float *)malloc((SZ * SS + 2) * sizeof *sinc);
    if (!sinc) return 0;
    for (i = -1; i <= SZ * SS; i++) {     /* Kaiser window, beta 5 */
        double u = i < 0 ? 0 : (double)i / (SZ * SS), q = 25.0 * (1 - u * u) / 4, t = 1, sum = 1, f;
        int k;
        for (k = 1; k < 30; k++) { t *= q / ((double)k * k); sum += t; }
        if (i < 0) { i0b = sum; continue; }
        f = i ? sint[(i * (SINN / 2 / SS)) & (SINN - 1)] / (3.14159265358979 * i / SS) : 1;
        sinc[i] = (float)(f * sum / i0b);
    }
    sinc[SZ * SS + 1] = 0;
    return 1;
}

/* n frames at fs_out from in (at fs_in, nin frames, silence outside) */
static double *resample(const double *in, int nin, double fs_in, double fs_out, int n)
{
    double *y = (double *)calloc((size_t)(n > 0 ? n : 0) + 8, sizeof *y), step = fs_in / fs_out, cut = step > 1 ? 1 / step : 1, w = SZ / cut;
    int i, k;
    if (!y) return NULL;
    for (i = 0; i < n; i++) {
        double p = i * step, a = 0;
        int k0 = (int)ila_floor(p - w) + 1, k1 = (int)ila_floor(p + w);
        if (k0 < 0) k0 = 0;
        if (k1 >= nin) k1 = nin - 1;
        for (k = k0; k <= k1; k++) {
            double d = (p - k) * cut * SS, f;
            int j;
            if (d < 0) d = -d;
            j = (int)d; f = d - j;
            if (j >= SZ * SS) continue;
            a += in[k] * (sinc[j] + (sinc[j + 1] - sinc[j]) * f);
        }
        y[i] = a * cut;
    }
    return y;
}

static void still_stems(const Cx *x, VgmFile *q, const V2SReport *r);

/* A PSG voice swings from 0 up to its volume, not around 0: a sample carries that level, and each start, cut or loop of it
 * is a thump. A filter or a mean follows a drop of the volume late, and a loop taken there holds the error for as long as
 * the note lasts. So half the volume is taken off, half wave by half wave, and where the chip stands still for 20 ms the
 * stem is exactly 0. A stretch of 20 ms that moves and stays above 0 loses the mean of the 25 ms around it. A voice that
 * does go below 0 (a wave chip) has no such level to know: high-pass at 20 Hz, run both ways, no delay */
static void psg_centre(int16_t *s, uint32_t len)
{
    enum { H = RATE / 80, STILL = RATE / 50 };
    uint32_t i, e, k;
    int half = 0, pass;
    int16_t was[H];                       /* the values before the changes, H frames back */
    int32_t sum = 0;                      /* of the 2 H + 1 frames around k */
    for (i = 0; i < len && s[i] >= 0; i++) ;
    if (i < len) {
        const double g = .99716;          /* exp(-2 pi 20 / 44100) */
        for (pass = 0; pass < 2; pass++) {
            double in = 0, out = 0;
            for (i = 0; i < len; i++) {
                uint32_t at = pass ? len - 1 - i : i;
                double v = s[at];
                int z;
                out = g * (out + v - in); in = v;
                z = iround(out);
                s[at] = (int16_t)(z < -32767 ? -32767 : z > 32767 ? 32767 : z);
            }
        }
        return;
    }
    for (i = 0; i <= H && i < len; i++) sum += s[i];
    for (i = 0; i < len; i = e) {
        int on = s[i] > 0, top = s[i], flat = 1;
        for (e = i + 1; e < len && (s[e] > 0) == on; e++) { if (s[e] > top) top = s[e]; if (s[e] != s[i]) flat = 0; }
        if (on) half = top / 2;
        for (k = i; k < e; k++) {
            int v = s[k], n = (int)((k + H + 1 < len ? k + H + 1 : len) - (k > H ? k - H : 0)), z;
            z = e - i < STILL ? v - half : flat ? 0 : iround(v - (double)sum / n);
            if (k + H + 1 < len) sum += s[k + H + 1];
            if (k >= H) sum -= was[k % H];
            was[k % H] = (int16_t)v;
            s[k] = (int16_t)(z < -32767 ? -32767 : z > 32767 ? 32767 : z);
        }
    }
}

/* ------------------------------------------------------------------ */
/* the stems                                                            */
/* ------------------------------------------------------------------ */
/* the running sum of a stem's weighted energy: a rough ear, more weight to the highs */
static void stem_energy(Cx *x, int c)
{
    double a = 0, prev = 0;
    uint32_t i;
    for (i = 0; i < x->len; i++) {
        double s = x->st[c][i], d = (s - prev) * 2 + s * .6;
        if (!(i & 63)) x->cs[c][i >> 6] = a;
        a += d * d; prev = s;
    }
    x->cs[c][(x->len + 63) >> 6] = a;
}

/* stems from a source that is not a VGM */
static int source_stems(Cx *x)
{
    V2CHold *h = (V2CHold *)malloc(((size_t)x->nvib + 1) * sizeof *h);
    int c, i, done = 0, all = 0;
    if (!h) return 0;
    for (c = 0; c < x->nch; c++) all += x->col[c] != V2C_OUT;
    for (c = 0; c < x->nch; c++) {
        double g = db_gain(x->c->db[c]);
        uint32_t k;
        int nh = 0;
        if (x->col[c] == V2C_OUT) continue;
        for (i = 0; i < x->nvib; i++) if (x->vib[i].chan == c) { h[nh].chan = c; h[nh].from = x->vib[i].hold; h[nh].to = x->vib[i].t1; nh++; }
        x->st[c] = (int16_t *)calloc(x->len + 4096, sizeof(int16_t));
        x->cs[c] = (double *)malloc((x->len / 64 + 2) * sizeof(double));
        if (!x->st[c] || !x->cs[c] || !x->src->stem(x->src->ud, c, x->st[c], x->len, h, nh)) { free(h); return 0; }
        if (x->c->db[c]) for (k = 0; k < x->len; k++) { int q = iround(x->st[c][k] * g); x->st[c][k] = (int16_t)(q < -32767 ? -32767 : q > 32767 ? 32767 : q); }
        stem_energy(x, c);
        report(x, 5 + 45 * ++done / (all ? all : 1));
    }
    free(h);
    return 1;
}

static int make_stems(Cx *x, const VgmFile *v, const V2SReport *r)
{
    VgmFile q = *v;
    uint32_t i;
    int c, k, done = 0, all = 0;
    q.ev = (VgmEvent *)malloc((size_t)v->nev * sizeof *q.ev + 1);
    if (!q.ev) return 0;
    memcpy(q.ev, v->ev, (size_t)v->nev * sizeof *q.ev);
    for (i = 0; i < q.nev; i++)           /* the OPL's own vibrato and tremolo would be frozen in the samples */
        if (q.ev[i].kind == VE_WRITE && (q.ev[i].chip == VC_YM3812 || q.ev[i].chip == VC_YM3526) && (q.ev[i].reg & 0xFF) >= 0x20 && (q.ev[i].reg & 0xFF) <= 0x35) q.ev[i].val &= 0x3F;
    still_stems(x, &q, r);
    for (c = 0; c < x->nch; c++) all += x->col[c] != V2C_OUT;
    for (c = 0; c < x->nch; c++) {
        enum { B = 4096 };
        VgmPlayer p;
        int16_t *buf;
        int chip = r->chan[c].chip, j;
        uint32_t pos;
        double g = db_gain(x->c->db[c]);
        if (x->col[c] == V2C_OUT) continue;
        x->psg[c] = chip == VC_SN76489 || chip == VC_AY8910 || chip == VC_K051649 || chip == VC_NAMCOWSG || chip == VC_GAMEBOY || chip == VC_NES || ((chip == VC_YM2203 || chip == VC_YM2608 || chip == VC_YM2610) && r->chan[c].ch >= 6 && r->chan[c].ch < 9);
        x->opm[c] = chip == VC_YM2151;
        x->st[c] = (int16_t *)calloc(x->len + B, sizeof(int16_t));
        x->cs[c] = (double *)malloc((x->len / 64 + 2) * sizeof(double));
        buf = (int16_t *)malloc(B * 2 * sizeof *buf);
        if (!buf || !x->st[c] || !x->cs[c] || !vgmplay_open(&p, &q, RATE)) { free(buf); free(q.ev); return 0; }
        vgmplay_start(&p, 0, 0);
        for (k = 0; k < VC_COUNT; k++) for (j = 0; j < 2; j++) {
            int ch = r->chan[c].ch;
            uint32_t keep = k == chip && j == r->chan[c].inst ? 1u << (k == VC_YM2612 && ch == 6 ? 5 : ch) : 0;
            vgmplay_set_mute(&p, (VgmChip)k, j, 0x3FFFF & ~keep);
        }
        for (pos = 0; pos < x->len; pos += B) {
            vgmplay_render(&p, buf, B);
            for (j = 0; j < B; j++) {
                int q = (buf[j * 2] + buf[j * 2 + 1]) / 2;
                if (x->c->db[c]) { q = iround(q * g); q = q < -32767 ? -32767 : q > 32767 ? 32767 : q; }
                x->st[c][pos + (uint32_t)j] = (int16_t)q;
            }
        }
        vgmplay_close(&p); free(buf);
        if (x->psg[c]) psg_centre(x->st[c], x->len);   /* only these: on the OPL it moved where releases seem to end */
        stem_energy(x, c);
        report(x, 5 + 45 * ++done / (all ? all : 1));
    }
    free(q.ev);
    return 1;
}

static double level(const Cx *x, int c, uint32_t a, uint32_t b)          /* weighted, to 64 frames */
{
    uint32_t m = x->len >> 6;
    if (!x->cs[c]) return 1;              /* no stems yet: v2s_compact_propose() */
    a >>= 6; b = (b + 63) >> 6;
    if (a > m) a = m;
    if (b > m) b = m;
    return b > a ? dsqrt((x->cs[c][b] - x->cs[c][a]) / ((b - a) * 64.0)) : 0;
}

static double *mix_of(const Cx *x, const Ev *e, uint32_t t, int n)       /* the stems of an event's channels */
{
    double *y = (double *)calloc((size_t)(n > 0 ? n : 0) + 8, sizeof *y);
    int k, i;
    if (!y) return NULL;
    for (k = 0; k < e->nv; k++) {
        const int16_t *s = x->st[x->n[e->v[k]].chan];
        for (i = 0; i < n && t + (uint32_t)i < x->len; i++) y[i] += s[t + (uint32_t)i];
    }
    return y;
}

/* ------------------------------------------------------------------ */
/* notes, rows, events                                                  */
/* ------------------------------------------------------------------ */
static int cmp_note(const void *a, const void *b)
{
    const CNote *p = (const CNote *)a, *q = (const CNote *)b;
    return p->t0 != q->t0 ? (p->t0 < q->t0 ? -1 : 1) : p->chan - q->chan;
}

static void put_note(Cx *x, const V2SNote *s, uint32_t t0, uint32_t t1, double pitch, int leg)
{
    CNote *n = &x->n[x->nn++];
    n->t0 = t0; n->t1 = t1; n->on = s->t0; n->hz = 440.0 * ila_pow2_semis(pitch - 69); n->semi = iround(pitch); n->chan = s->chan; n->ins = s->ins; n->vol = s->vol;
    if (n->semi < 0) n->semi = 0;
    if (n->semi > 127) n->semi = 127;
    n->leg = (uint8_t)leg; n->half = s->half;
}

/* The vibratos in one note's pitch points (the note ends at `end`). A stretch whose points stay within 0.6 semitones of
 * its middle and turn back at least twice at a steady 2 to 16 Hz swings; slides and trills do not. 0 = out of memory */
static int find_vib(Cx *x, const Pt *pt, int n, uint32_t end, int chan)
{
    enum { MAXT = 512 };
    static const uint32_t lo_half = RATE / 32, hi_half = RATE / 4;
    int i, j;
    for (i = 0; i < n; i = j) {
        double lo = pt[i].p, hi = pt[i].p, th, best, tp[MAXT];
        uint32_t tt[MAXT], bt, be;
        int k, nt = 0, dir = 0, a, b;
        for (j = i + 1; j < n && ila_fabs(pt[j].p - (lo + hi) / 2) <= .6; j++) { if (pt[j].p < lo) lo = pt[j].p; if (pt[j].p > hi) hi = pt[j].p; }
        if (j - i < 4 || hi - lo < .08) continue;
        th = .4 * (hi - lo);
        best = pt[i].p; bt = be = pt[i].t;
        for (k = i + 1; k < j && nt < MAXT; k++) {       /* the turning points, each in the middle of its stay */
            double p = pt[k].p, away = (p - best) * dir;
            if (be == bt) be = pt[k].t;
            if (!dir) { if (ila_fabs(p - best) > th) { dir = p > best ? 1 : -1; best = p; bt = be = pt[k].t; } }
            else if (away > 0) { best = p; bt = be = pt[k].t; }
            else if (away < -th) { tp[nt] = best; tt[nt++] = bt + (be - bt) / 2; dir = -dir; best = p; bt = be = pt[k].t; }
        }
        for (a = 0; a + 1 < nt; a = b + 1) {             /* runs of half waves that are alike */
            double amp = 0, mid = 0, half = 0, near;
            uint32_t from, to, hold;
            int c, m, f, l, h;
            for (b = a; b + 1 < nt; b++) {
                double am = ila_fabs(tp[b + 1] - tp[b]) / 2, hf = (double)(tt[b + 1] - tt[b]);
                if (hf < lo_half || hf > hi_half || am < .04 || am > .6) break;
                if (b > a && (am < amp / (b - a) * .5 || am > amp / (b - a) * 1.7 || hf < half / (b - a) * .6 || hf > half / (b - a) * 1.6)) break;
                amp += am; half += hf; mid += (tp[b + 1] + tp[b]) / 2;
            }
            if (b == a) continue;
            amp /= b - a; half /= b - a; mid /= b - a;
            for (f = i; f < j && pt[f].t < tt[a]; f++) ;                 /* a driver's vibrato is many writes, not two */
            for (l = f; l < j && pt[l].t <= tt[b]; l++) ;
            if (l - f < 3 * (b - a)) continue;
            /* and out from there, as long as the pitch goes on moving about that middle */
            while (f > i && pt[f].t - pt[f - 1].t < half * .6 && ila_fabs(pt[f - 1].p - mid) <= amp * 1.3 + .03) f--;
            while (l < j && pt[l].t - pt[l - 1].t < half * .6 && ila_fabs(pt[l].p - mid) <= amp * 1.3 + .03) l++;
            from = pt[f].t;
            to = pt[l - 1].t + (uint32_t)(half / 2);
            if (l < n && to > pt[l].t) to = pt[l].t;
            if (to > end) to = end;
            if (x->nvib && x->vib[x->nvib - 1].chan == chan && from < x->vib[x->nvib - 1].t1 && to > x->vib[x->nvib - 1].t0) from = x->vib[x->nvib - 1].t1;
            if (to <= from) continue;
            for (near = 1e9, h = m = f; m < l; m++) {          /* where the chip is at the middle: the stems stay there */
                double d = ila_fabs(pt[m].p - mid);
                if (d < near - .001) { near = d; h = m; }
                if (d < .04) break;
            }
            hold = pt[h].t;
            if (x->nvib == x->capvib) {
                Vb *nv = (Vb *)realloc(x->vib, (size_t)(c = x->capvib ? x->capvib * 2 : 64) * sizeof *nv);
                if (!nv) return 0;
                x->vib = nv; x->capvib = c;
            }
            x->vib[x->nvib].t0 = from; x->vib[x->nvib].t1 = to; x->vib[x->nvib].hold = hold; x->vib[x->nvib].per = (uint32_t)(2 * half);
            x->vib[x->nvib].chan = chan; x->vib[x->nvib].depth = amp;
            x->nvib++;
        }
    }
    return 1;
}

/* A note let go before its vibrato has turned twice (it starts late), while the driver goes on swinging through the
 * release: a run of writes to the key-off, about the depth of the channel's last vibrato, is the same one. 0 = memory */
static int tail_vib(Cx *x, const Pt *pt, int n, uint32_t end, int chan)
{
    const Vb *prev = NULL;
    double dev = 0;
    int i, f;
    for (i = x->nvib - 1; i >= 0 && !prev; i--) if (x->vib[i].chan == chan) prev = &x->vib[i];
    if (!prev || n < 4 || pt[n - 1].t + RATE / 25 < end) return 1;
    for (f = n - 1; f > 0 && pt[f].t - pt[f - 1].t < RATE / 33 && ila_fabs(pt[f - 1].p - pt[n - 1].p) <= .9; f--) ;
    for (i = f; i < n; i++) if (ila_fabs(pt[i].p - pt[f].p) > dev) dev = ila_fabs(pt[i].p - pt[f].p);
    if (n - f < 4 || dev < .5 * prev->depth || dev > 1.3 * prev->depth) return 1;
    {
        Vb v = *prev;
        v.t0 = pt[f + 1].t; v.hold = pt[f].t; v.t1 = end;
        if (x->nvib == x->capvib) {
            Vb *nv = (Vb *)realloc(x->vib, (size_t)x->capvib * 2 * sizeof *nv);
            if (!nv) return 0;
            x->vib = nv; x->capvib *= 2;
        }
        x->vib[x->nvib++] = v;
    }
    return 1;
}

/* the pitch the chip swings around in a vibrato: the middle of its highest and lowest points */
static double vib_centre(const Pt *pt, int n, const Vb *v)
{
    double lo = 1e9, hi = -1e9;
    int i;
    for (i = 0; i < n; i++) if (pt[i].t >= v->t0 && pt[i].t < v->t1) { if (pt[i].p < lo) lo = pt[i].p; if (pt[i].p > hi) hi = pt[i].p; }
    return hi >= lo ? (lo + hi) / 2 : pt[0].p;
}

/* A pitch that moves and then stays (45 ms, over 0.4 semitones) is the same note going on at another pitch. A driver's
 * vibrato never stays: it is found first and counts as one stay at its centre, so that the pitches under it are seen. On a
 * channel that has vibratos, a pitch that only stays within 0.6 semitones counts too (a short note, too short to show
 * its own swing) */
static int make_notes(Cx *x, const V2SNotes *q)
{
    int i, j, k, m, v0, *first = (int *)malloc(((size_t)q->nn + 1) * sizeof *first), *next = (int *)malloc(((size_t)q->np + 1) * sizeof *next);
    int *vat = (int *)malloc(((size_t)q->nn + 1) * sizeof *vat), *vn = (int *)calloc((size_t)q->nn + 1, sizeof *vn);
    uint8_t swings[V2S_MAX_CHAN];
    Pt *pt = NULL;
    int ok = 0;
    x->n = (CNote *)calloc((size_t)q->nn + (size_t)q->np + 1, sizeof *x->n);
    pt = (Pt *)malloc(((size_t)q->np + 2) * sizeof *pt);
    if (!x->n || !first || !next || !vat || !vn || !pt) goto done;
    memset(swings, 0, sizeof swings);
    x->nvib = 0;
    for (i = 0; i < q->nn; i++) first[i] = -1;
    for (i = q->np - 1; i >= 0; i--) { next[i] = first[q->p[i].note]; first[q->p[i].note] = i; }
    for (k = 0; k < 2; k++) for (i = 0; i < q->nn; i++) {       /* first the vibratos of every note, then the notes */
        const V2SNote *s = &q->n[i];
        uint32_t from = s->t0;
        double cur = s->pitch;
        int leg = 0, np = 1, at;
        if (x->col[s->chan] == V2C_OUT || s->t1 <= s->t0) continue;
        pt[0].t = s->t0; pt[0].p = s->pitch;
        for (j = first[i]; j >= 0; j = next[j]) {
            pt[np].t = q->p[j].t; pt[np].p = q->p[j].pitch; np++;
        }
        if (!k) {
            vat[i] = v0 = x->nvib;
            if (!find_vib(x, pt, np, s->t1, s->chan)) goto done;
            vn[i] = x->nvib - v0;
            if (vn[i]) swings[s->chan] = 1;
            if (!vn[i] || x->vib[x->nvib - 1].t1 + x->vib[x->nvib - 1].per / 4 < s->t1) {
                if (!tail_vib(x, pt, np, s->t1, s->chan)) goto done;
            }
            /* still swinging when the note is let go: the driver goes on through the release (no pitch is reported there),
             * up to the channel's next note */
            if (x->nvib > v0 && x->vib[x->nvib - 1].t1 + x->vib[x->nvib - 1].per / 4 >= s->t1) {
                uint32_t to = q->end;
                for (j = 0; j < q->nn; j++) if (q->n[j].chan == s->chan && q->n[j].t0 >= s->t1 && q->n[j].t0 < to) to = q->n[j].t0;
                if (to > x->vib[x->nvib - 1].t1) x->vib[x->nvib - 1].t1 = to;
            }
            continue;
        }
        at = vat[i];
        for (j = 0; j < np; j++) {
            const Vb *v = NULL;
            uint32_t t = pt[j].t, e;
            double p = pt[j].p;
            int moved;
            while (at < vat[i] + vn[i] && x->vib[at].t1 <= t) at++;
            if (at < vat[i] + vn[i] && x->vib[at].t0 <= t) v = &x->vib[at];
            if (v) {                                             /* the whole vibrato is one point */
                p = vib_centre(pt, np, v);
                while (j + 1 < np && pt[j + 1].t < v->t1) j++;
                e = v->t1;
                if (t <= s->t0) { cur = p; continue; }
                moved = ila_fabs(p - cur) > .4;
                if (!moved && t - from < v->per) cur = p;        /* it had only just started there: its centre is the note */
            } else {
                if (!j) continue;
                e = j + 1 < np ? pt[j + 1].t : s->t1;
                moved = e > t + (uint32_t)(.045 * RATE) && ila_fabs(p - cur) > .4;
                if (!moved && swings[s->chan] && ila_fabs(p - cur) > .6 && s->t1 > t + (uint32_t)(.045 * RATE)) {
                    for (m = j + 1; m < np && pt[m].t <= t + (uint32_t)(.045 * RATE) && ila_fabs(pt[m].p - p) <= .6; m++) ;
                    moved = m >= np || pt[m].t > t + (uint32_t)(.045 * RATE);
                }
            }
            if (moved) {
                if (t > from) { put_note(x, s, from, t, cur, leg); leg = 1; from = t; }
                cur = p;
            }
        }
        put_note(x, s, from, s->t1, cur, leg);
    }
    qsort(x->n, (size_t)x->nn, sizeof *x->n, cmp_note);
    ok = x->nn > 0;
done:
    free(first); free(next); free(vat); free(vn); free(pt);
    return ok;
}

/* the vibrato of a chip channel at t, NULL = none */
static const Vb *vib_at(const Cx *x, int chan, uint32_t t)
{
    int i;
    for (i = 0; i < x->nvib; i++) if (x->vib[i].chan == chan && t >= x->vib[i].t0 && t < x->vib[i].t1) return &x->vib[i];
    return NULL;
}

/* The writes that set the pitch of a chip channel are left out while it swings, so that the stems (and the samples from
 * them) hold the centre; the swing is played by an effect. Chips not known here keep it in their stems */
static void still_stems(const Cx *x, VgmFile *q, const V2SReport *r)
{
    int c, i;
    for (c = 0; c < x->nch; c++) {
        int chip = r->chan[c].chip, ch = r->chan[c].ch, inst = r->chan[c].inst, latch = -1;
        uint32_t k = 0;
        if (x->col[c] == V2C_OUT) continue;
        for (i = 0; i < x->nvib && x->vib[i].chan != c; i++) ;
        if (i == x->nvib) continue;
        for (k = 0; k < q->nev; k++) {
            VgmEvent *e = &q->ev[k];
            int freq = 0, reg = e->reg;
            if (e->kind != VE_WRITE || e->chip != chip || e->inst != inst) continue;
            switch (chip) {
            case VC_YM2203: case VC_YM2608: case VC_YM2610: case VC_YM2612:
                if (chip != VC_YM2612 && ch >= 6 && ch < 9 && !(chip == VC_YM2610 && e->port)) freq = !e->port && (reg == 2 * (ch - 6) || reg == 2 * (ch - 6) + 1);
                else if (ch < (chip == VC_YM2203 ? 3 : 6)) freq = e->port == ch / 3 && (reg == 0xA0 + ch % 3 || reg == 0xA4 + ch % 3);
                break;
            case VC_AY8910: freq = reg == 2 * ch || reg == 2 * ch + 1; break;
            case VC_YM2151: freq = reg == 0x28 + ch || reg == 0x30 + ch; break;
            case VC_YM3812: case VC_YM3526: freq = (reg & 0xFF) == 0xA0 + ch || ((reg & 0xFF) == 0xB0 + ch && (e->val & 0x20)); break;
            case VC_GAMEBOY:                                  /* NRx3, and NRx4 when it does not trigger */
                freq = ch < 3 && (reg == ch * 5 + 3 || (reg == ch * 5 + 4 && !(e->val & 0x80)));
                break;
            case VC_SN76489:
                if (e->port) break;                           /* the stereo register */
                if (e->val & 0x80) latch = (e->val >> 4) & 7;
                freq = latch == 2 * ch;
                break;
            }
            if (!freq) continue;
            for (i = 0; i < x->nvib; i++) if (x->vib[i].chan == c && e->time > x->vib[i].hold && e->time < x->vib[i].t1) { e->flags |= VEF_MUTED; break; }
        }
    }
}

/* the row to a fraction of a frame, and where the first one is */
static void fit_row(Cx *x, uint32_t u)
{
    double best = 1e30, r, br = u, bo = 0, w = u * .0005;
    int i, pass;
    uint32_t f = x->n[0].t0;
    if (w < 1) w = 1;
    for (r = u - w; r <= u + w; r += w / 40) {
        double off = 0, sum = 0;
        for (pass = 0; pass < 4; pass++) {
            double d = 0;
            int m = pass ? x->nn : x->nn < 64 ? x->nn : 64;
            sum = 0;
            for (i = 0; i < m; i++) {
                double t = (double)(x->n[i].t0 - f) - off, e = t - ila_floor(t / r + .5) * r;
                d += e; sum += ila_fabs(e);
            }
            if (pass < 3) off += d / m;
        }
        if (sum < best) { best = sum; br = r; bo = off; }
    }
    x->row = br;
    x->s0 = f + bo;
    while (x->s0 > f + br * .3) x->s0 -= br;
    while (x->s0 + br < f + br * .3) x->s0 += br;
    x->rows = x->again ? iround((x->len - (x->back ? x->back : 0)) / br) + (x->back ? iround((x->back - x->s0) / br) : 0) : (int)((x->len - x->s0) / br) + 1;
    if (x->rows < 1) x->rows = 1;
    x->tpl = iround(br / 810);
    if (x->tpl < 1) x->tpl = 1;
    while (x->tpl < 31 && 2.5 * RATE * x->tpl / br < 33) x->tpl++;
    while (x->tpl > 1 && 2.5 * RATE * x->tpl / br > 254) x->tpl--;
    /* short rows (40 ms at most) would have 1 to 3 ticks, and slides and vibrato hardly work: as many as 400 BPM gives. The
     * game players and the editor take any tempo; only a MOD stops at 255 */
    if (br <= RATE / 25) while (x->tpl < 31 && 2.5 * RATE * (x->tpl + 1) / br <= 400) x->tpl++;
}

static int row_of(const Cx *x, const CNote *n);

static int row_of(const Cx *x, const CNote *n);

/* how far the notes are from the rows, 1 = as far as notes put anywhere; *lost: notes on the same row as another of their channel */
static double off_row(const Cx *x, int *lost)
{
    int32_t last[V2S_MAX_CHAN];
    double sum = 0;
    int i;
    for (i = 0; i < V2S_MAX_CHAN; i++) last[i] = -1;
    for (i = *lost = 0; i < x->nn; i++) {
        int q = row_of(x, &x->n[i]);
        if (last[x->n[i].chan] == q) (*lost)++;
        last[x->n[i].chan] = q;
        sum += ila_fabs(x->n[i].t0 - x->s0 - q * x->row);
    }
    return sum / x->nn / (x->row / 4);
}

/* The beat's row may be another part of the beat than the notes' (triplets, 5 for 6): when the notes are not on it, the
 * ratio that fits far better. Then two notes of a channel on one row: a row half as long, as long as that saves notes */
static void choose_row(Cx *x, uint32_t u, int fixed)
{
    static const uint8_t ratio[10][2] = { { 5, 6 }, { 4, 5 }, { 3, 4 }, { 2, 3 }, { 5, 8 }, { 3, 5 }, { 1, 2 }, { 2, 5 }, { 3, 8 }, { 1, 3 } };
    int i, lost, best = -1;
    uint32_t bu = u;
    double d, d0;
    fit_row(x, u);
    d0 = d = off_row(x, &lost);
    if (!fixed && d > .5) {
        for (i = 0; i < 10; i++) {
            uint32_t w = (uint32_t)((double)u * ratio[i][0] / ratio[i][1] + .5);
            double q;
            if (w < 900) continue;
            fit_row(x, w);
            q = off_row(x, &lost);
            if (q < d && q < d0 * .65) { d = q; bu = w; }
        }
        u = bu;
    }
    for (;; u /= 2) {
        fit_row(x, u);
        off_row(x, &lost);
        if (best < 0 || lost < best) { best = lost; bu = u; }
        if (!lost || fixed || u / 2 < 900) break;
    }
    if (bu != u) fit_row(x, bu);
}

static int row_of(const Cx *x, const CNote *n) { int r = iround((n->t0 - x->s0) / x->row); return r < 0 ? 0 : r; }

static int lev_step(const Cx *x, const Ev *e, int k)                      /* how far under the event's loudest voice, 6 dB steps */
{
    int i, top = 1, v = x->n[e->v[k]].vol, s;
    for (i = 0; i < e->nv; i++) if (x->n[e->v[i]].vol > top) top = x->n[e->v[i]].vol;
    if (v < 1) v = 1;
    s = iround(ila_log2((double)top / v));
    return s > 9 ? 9 : s;
}

/* n frames from a: the harmonics alone, above about 500 Hz (four one-pole high-passes, run in from 2000 frames before;
 * fewer let the low tone of a voice let go through) */
static double harmonics(const double *m, int a, int n)
{
    const double k = .931;                /* exp(-2 pi 500 / 44100) */
    double in[4] = { 0, 0, 0, 0 }, out[4] = { 0, 0, 0, 0 }, s = 0;
    int i, j, from = a > 2000 ? a - 2000 : 0;
    for (i = from; i < a + n; i++) {
        double v = m[i];
        for (j = 0; j < 4; j++) { double w = k * (out[j] + v - in[j]); in[j] = v; out[j] = v = w; }
        if (i >= a) s += v * v;
    }
    return n > 0 ? dsqrt(s / n) : 0;
}

/* A YM2151 voice let go can keep its low tone while the harmonics are gone. A sample made from a held note, looped or
 * not, played them all through the gaps: an organ under the music (Chequered Flag, ch 7 and 8), and no volume can take
 * the harmonics away alone. Such events share samples only with those held about as long, taken as the chip plays them.
 * Only this chip: the modules of the others stay as they were. 0 = not such an event */
static int gated(const Cx *x, const Ev *e)
{
    int k, off = 0, n = (int)(e->te - e->t), r;
    double *m;
    for (k = 0; k < e->nv; k++) {
        const CNote *p = &x->n[e->v[k]];
        if (!x->opm[p->chan] || !x->st[p->chan]) return 0;
        if ((int)(p->t1 - e->t) > off) off = (int)(p->t1 - e->t);
    }
    if (n > off + 22050) n = off + 22050;
    if (off <= 1800 || off > RATE / 2 || n - off < 2000) return 0;      /* short notes: a long chord taken whole costs too much */
    m = mix_of(x, e, e->t, n);
    if (!m) return 0;
    r = harmonics(m, off + 900, n - off - 1100) < harmonics(m, off - 1800, 1800) * .2;
    free(m);
    if (!r) return 0;
    r = 1 + iround(off / x->row);
    return r > 255 ? 255 : r;
}

static int make_events(Cx *x, int *lost)
{
    int g, i, k, j;
    int *ix = (int *)malloc(((size_t)x->nn + 1) * sizeof *ix);
    free(x->ev); x->ne = 0;
    x->ev = (Ev *)calloc((size_t)x->nn + 1, sizeof *x->ev);
    if (!ix || !x->ev) { free(ix); return 0; }
    for (g = 0; g < x->nc; g++) {
        int m = 0, held[V2S_MAX_CHAN];
        for (i = 0; i < x->nn; i++) if (x->col[x->n[i].chan] == g) ix[m++] = i;
        for (i = 0; i < V2S_MAX_CHAN; i++) held[i] = -1;
        for (i = 0; i < m; i = j) {
            Ev *e = &x->ev[x->ne];
            int r = row_of(x, &x->n[ix[i]]), now[V2S_MAX_CHAN], c, dropped = 0;
            for (c = 0; c < x->nch; c++) now[c] = -1;
            e->col = g; e->row = r; e->snd = -1; e->cut = -1;
            for (j = i; j < m && row_of(x, &x->n[ix[j]]) == r; j++) {
                if (now[x->n[ix[j]].chan] >= 0) (*lost)++;
                now[x->n[ix[j]].chan] = ix[j];
            }
            /* a scrap that ends a few ms into the next note of the column: it is not a chord, the next one takes over
             * (a chord of the two played the next note from the scrap's start, far too loud) */
            for (c = 0; c < x->nch; c++) {
                const CNote *p;
                int d;
                if (now[c] < 0) continue;
                p = &x->n[now[c]];
                if (p->t1 - p->t0 > OVERLAP * 2 + 220) continue;
                for (d = 0; d < x->nch; d++) if (d != c && now[d] >= 0 && x->n[now[d]].t0 > p->t0 && p->t1 > x->n[now[d]].t0 && p->t1 - x->n[now[d]].t0 <= OVERLAP
                                               && x->n[now[d]].t1 > p->t1 + OVERLAP) break;
                if (d < x->nch) { now[c] = -1; held[c] = -1; (*lost)++; dropped = 1; }
            }
            e->t = dropped ? 0xFFFFFFFFu : x->n[ix[i]].t0;
            for (c = 0; c < x->nch; c++) if (now[c] >= 0 && x->n[now[c]].t0 < e->t) e->t = x->n[now[c]].t0;
            e->te = j < m ? x->n[ix[j]].t0 : x->len;
            for (c = 0; c < x->nch; c++) {
                const CNote *n;
                int q = now[c], old = q < 0;
                if (old) q = held[c];
                if (q < 0) continue;
                n = &x->n[q];
                if (old && !(n->t1 > e->t + (x->row * .25 > OVERLAP ? x->row * .25 : OVERLAP) && level(x, c, e->t, e->t + 1764) > .1 * level(x, c, n->t0, n->t0 + 2205))) continue;
                if (e->nv == MAXV) { (*lost)++; continue; }
                e->v[e->nv] = q; e->held[e->nv] = (uint8_t)(old || n->leg); e->nv++;
            }
            for (c = 0; c < x->nch; c++) if (now[c] >= 0) held[c] = now[c];
            /* in the order of pitch, sound, end: the same place is the same voice in every event of a sound */
            for (k = 1; k < e->nv; k++) {
                int a = e->v[k], b = e->held[k], q = k;
                const CNote *n = &x->n[a];
                while (q > 0) {
                    const CNote *p = &x->n[e->v[q - 1]];
                    if (p->semi < n->semi || (p->semi == n->semi && (p->ins < n->ins || (p->ins == n->ins && p->t1 <= n->t1)))) break;
                    e->v[q] = e->v[q - 1]; e->held[q] = e->held[q - 1]; q--;
                }
                e->v[q] = a; e->held[q] = (uint8_t)b;
            }
            e->root = x->n[e->v[0]].semi;
            e->gated = (uint8_t)gated(x, e);
            e->w = 1e-6;                  /* never nothing: make_sounds() serves what weighs */
            for (k = 0; k < e->nv; k++) {
                int d = (int)(e->te - e->t);
                double l = level(x, x->n[e->v[k]].chan, e->t, e->t + (uint32_t)(d < 4410 ? d : 4410)) / x->ref;
                e->w += dsqrt(l) * ((d < 11025 ? d : 11025) / 44100.0 + .15) * (e->held[k] ? .35 : 1);
            }
            x->ne++;
        }
    }
    free(ix);
    return x->ne > 0;
}

static uint32_t sounds_for(const Cx *x, const Ev *e);

static int zoned(const Cx *x, int col) { return !x->c->zone_cols || (x->c->zone_cols >> col & 1); }

static int length_of(const Cx *x, const Ev *e)        /* V2COptions.by_length: under 0.15 s, under 0.4 s, longer */
{
    const uint32_t l = sounds_for(x, e);
    return !x->c->by_length || !zoned(x, e->col) ? 0 : l < RATE * 3 / 20 ? 0 : l < RATE * 2 / 5 ? 1 : 2;
}

static int same_key(const Cx *x, const Ev *a, const Ev *b)
{
    int k;
    if (a->col != b->col || a->nv != b->nv || a->gated != b->gated || length_of(x, a) != length_of(x, b)) return 0;
    for (k = 0; k < a->nv; k++) {
        const CNote *p = &x->n[a->v[k]], *q = &x->n[b->v[k]];
        if (p->semi - a->root != q->semi - b->root || p->ins != q->ins || a->held[k] != b->held[k] || lev_step(x, a, k) != lev_step(x, b, k)) return 0;
    }
    return 1;
}

/* events with the same notes share a sample, over 14 semitones (a chord: 12). The range that serves most first */
/* for how long, past the attack, voice k of an event goes on, or is silent while others do */
static void voice_goes(const Cx *x, const Ev *e, int k, double mn, double *good, double *bad, double *end)
{
    uint32_t top = 0;
    double tp, en;
    int i;
    for (i = 0; i < e->nv; i++) if (x->n[e->v[i]].t1 > top) top = x->n[e->v[i]].t1;
    if (e->te < top) top = e->te;
    tp = (top - e->t) / 44100.0; en = ((double)x->n[e->v[k]].t1 - e->t) / 44100.0;
    if (en > tp) en = tp;
    *good = en - mn - .03 > 0 ? en - mn - .03 : 0;
    en = en > mn + .03 ? en : mn + .03;
    *bad = tp - en > 0 ? tp - en : 0;
    if (end) { en = ((double)x->n[e->v[k]].t1 - e->t) / 44100.0; *end = en > tp ? tp : en; }
}

static const One *one_of(Cx *x, const CNote *n);

/* the same chord, but a voice that goes on here is short there: one sample cannot serve both. The events it goes on in get their own */
static int split_sounds(Cx *x)
{
    int s, k, j, ns = x->ns;
    for (s = 0; s < ns; s++) {
        const Ev *f = &x->ev[x->snd[s].first];
        int whole = 0;
        if (x->ns >= MAX_INSTR) break;
        for (k = 0; k < f->nv; k++) whole |= x->c->whole[x->n[f->v[k]].chan];
        if (f->nv < 2 || whole || f->gated) continue;
        for (k = 0; k < f->nv; k++) {
            double g, b, sg = 0, sb = 0;
            const One *o;
            for (j = x->snd[s].first; j < x->ne; j++) if (x->ev[j].snd == s) { voice_goes(x, &x->ev[j], k, .0825, &g, &b, NULL); if (g > b && g > sg) sg = g; if (b > g && b > sb) sb = b; }
            if (sg < .1 || sb < .1) continue;      /* not heard */
            o = one_of(x, &x->n[f->v[k]]);
            if (!o) return 0;
            if (!o->lp) continue;
            x->snd[x->ns].first = -1;
            for (j = x->snd[s].first; j < x->ne; j++) if (x->ev[j].snd == s) { voice_goes(x, &x->ev[j], k, .0825, &g, &b, NULL); if (g > b) x->ev[j].snd = x->ns; }
            x->ns++;
            for (j = 0; j < 2; j++) { Snd *q = &x->snd[j ? x->ns - 1 : s]; q->uses = 0; q->hi = -999; q->root = 999; }
            for (j = 0; j < x->ne; j++) if (x->ev[j].snd == s || x->ev[j].snd == x->ns - 1) {
                Snd *q = &x->snd[x->ev[j].snd];
                if (!q->uses++) q->first = j;
                if (x->ev[j].root > q->hi) q->hi = x->ev[j].root;
                if (x->ev[j].root < q->root) q->root = x->ev[j].root;
            }
            break;
        }
    }
    return 1;
}

static uint32_t sounds_for(const Cx *x, const Ev *e)
{
    uint32_t l = e->te - e->t, m = 0;
    int k;
    for (k = 0; k < e->nv; k++) if (x->n[e->v[k]].t1 - e->t > m) m = x->n[e->v[k]].t1 - e->t;
    if (l > m) l = m;
    return l > RATE * 3 / 2 ? RATE * 3 / 2 : l;
}

static int make_sounds(Cx *x, int split)
{
    enum { HB = 1024 };
    float *by;
    int i, j, k, *next = (int *)malloc(((size_t)x->ne + 1) * sizeof *next), *last = (int *)malloc(((size_t)x->ne + 1) * sizeof *last), *hn = (int *)malloc(((size_t)x->ne + 1) * sizeof *hn), *head = (int *)malloc(HB * sizeof *head);
    free(x->snd); x->ns = 0;
    x->snd = (Snd *)calloc((size_t)x->ne + 1, sizeof *x->snd);
    if (!next || !last || !hn || !head || !x->snd) { free(next); free(last); free(hn); free(head); return 0; }
    for (i = 0; i < HB; i++) head[i] = -1;
    for (i = 0; i < x->ne; i++) {         /* events with the same key: a list, its first event in the hash table */
        const Ev *e = &x->ev[i];
        uint32_t h = (uint32_t)e->col + e->gated * 61u;
        for (k = 0; k < e->nv; k++) h = h * 31 + (uint32_t)(x->n[e->v[k]].semi - e->root) * 257 + (uint32_t)(x->n[e->v[k]].ins + 300) * 7 + e->held[k];
        h = (h ^ h >> 13) % HB;
        next[i] = -1; x->ev[i].snd = -1;
        for (j = head[h]; j >= 0; j = hn[j]) if (same_key(x, &x->ev[j], e)) break;
        if (j >= 0) { next[last[j]] = i; last[j] = i; last[i] = -1; }
        else { hn[i] = head[h]; head[h] = i; last[i] = i; }
    }
    for (i = 0; i < x->ne; i++) {
        if (last[i] < 0) continue;        /* not the first of its key */
        for (;;) {
            int span = x->ev[i].nv == 1 ? 14 : 12, best = 0, any = 0;
            double bw = -1, w[256];
            if (x->c->zone > 0 && zoned(x, x->ev[i].col) && x->c->zone - 1 < span) span = x->c->zone - 1;
            for (k = 0; k < 256; k++) w[k] = 0;
            for (j = i; j >= 0; j = next[j]) if (x->ev[j].snd < 0) { any = 1; w[(x->ev[j].root + 64) & 255] += x->ev[j].w; }
            if (!any) break;
            for (k = 0; k < 256; k++) if (w[k] > 0) {
                double a = 0;
                int q;
                for (q = k > span ? k - span : 0; q <= k; q++) a += w[q];
                if (a > bw * (1 + 1e-9) + 1e-12) { bw = a; best = k - 64; }
            }
            for (j = i; j >= 0; j = next[j]) if (x->ev[j].snd < 0 && x->ev[j].root <= best && x->ev[j].root >= best - span) {
                Snd *s = &x->snd[x->ns];
                if (!s->uses++) { s->first = j; s->hi = -999; s->root = 999; }
                x->ev[j].snd = x->ns;
                if (x->ev[j].root > s->hi) s->hi = x->ev[j].root;
                if (x->ev[j].root < s->root) s->root = x->ev[j].root;
            }
            x->ns++;
        }
    }
    free(next); free(last); free(hn); free(head);
    if (split && !split_sounds(x)) return 0;
    for (i = 0; i < x->ns; i++) x->snd[i].ex = -1;
    by = (float *)calloc((size_t)x->ns * 128 + 1, sizeof *by);
    if (!by) return 0;
    for (j = 0; j < x->ne; j++) by[x->ev[j].snd * 128 + (x->ev[j].root & 127)] += 1;
    for (j = 0; j < x->ne; j++) {         /* where it is taken from: the note that sounds longest, not the one with a silence after it.
                                           * Of short single ones, the pitch that is heard far more, if near: an FM cymbal has another sound at another pitch */
        const Ev *e = &x->ev[j];
        Snd *s = &x->snd[e->snd];
        uint32_t l = sounds_for(x, e);
        int same = s->ex >= 0 && l + 220 >= sounds_for(x, &x->ev[s->ex]) && e->te - e->t + 220 >= x->ev[s->ex].te - x->ev[s->ex].t;      /* as long, with its tail */
        l /= 2000;
        if (s->ex >= 0 && (int)l == s->best) {
            int a = e->root & 127, b = x->ev[s->ex].root & 127;
            const float *w = &by[e->snd * 128];
            int few = l <= 5 && e->nv == 1 && a - b <= 4 && b - a <= 4, more = few && w[a] >= 16 && w[a] > w[b] * 4, less = few && w[b] >= 16 && w[b] > w[a] * 4;
            if (more ? same : a > b && !less) s->ex = j;
        } else if (s->ex < 0 || (int)l > s->best) { s->best = (int)l; s->ex = j; }
    }
    free(by);
    return 1;
}

/* ------------------------------------------------------------------ */
/* samples                                                              */
/* ------------------------------------------------------------------ */
/* the frequency under which 98% of the sound is */
static double bandwidth(const double *in, int n)
{
    enum { N = 32768 };
    double *re = (double *)calloc(N, sizeof *re), *im = (double *)calloc(N, sizeof *im), tot = 0, a = 0, f = RATE / 2;
    int i, j, k, len;
    if (n > 22050) n = 22050;
    if (re && im && n > 8) {
        for (i = 0; i < n; i++) re[i] = in[i] * (.5 - .5 * sint[((int)((double)i * SINN / n) + SINN / 4) & (SINN - 1)]);
        for (i = 1, j = 0; i < N; i++) {
            int bit = N >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; }
        }
        for (len = 2; len <= N; len <<= 1) {
            double c = -1, s = 0;
            for (k = 2; k < len; k <<= 1) { double nc = k == 2 ? 0 : dsqrt((1 + c) / 2); s = k == 2 ? -1 : -dsqrt((1 - c) / 2); c = nc; }
            for (i = 0; i < N; i += len) {
                double wr = 1, wi = 0;
                for (k = 0; k < len / 2; k++) {
                    int p = i + k, q = p + len / 2;
                    double tr = re[q] * wr - im[q] * wi, ti = re[q] * wi + im[q] * wr, t;
                    re[q] = re[p] - tr; im[q] = im[p] - ti; re[p] += tr; im[p] += ti;
                    t = wr * c - wi * s; wi = wr * s + wi * c; wr = t;
                }
            }
        }
        for (i = 0; i < N / 2; i++) { double h = (double)i * RATE / N; re[i] = (re[i] * re[i] + im[i] * im[i]) * (h < 300 ? h / 300 : 1); tot += re[i]; }
        for (i = 0; i < N / 2; i++) { a += re[i]; if (a >= .98 * tot) { f = (double)i * RATE / N; break; } }
    }
    free(re); free(im);
    return f;
}

/* level every h frames over win: the last one above the peak less db; returns the frames to keep (n at most) */
static int heard_len(const double *y, int n, double fs, int win, double db, int extra, double *pk)
{
    int h = (int)(fs / 100) + 1, i, k = 0, last = 0;
    double *cs = (double *)malloc(((size_t)n + 1) * sizeof *cs), top = 0, lim;
    if (!cs) return n;
    cs[0] = 0;
    for (i = 0; i < n; i++) cs[i + 1] = cs[i] + y[i] * y[i];
    for (i = 0; i < n; i += h) { int b = i + win < n ? i + win : n; double l = (cs[b] - cs[i]) / (b - i); if (l > top) top = l; }
    lim = top * ila_exp2(-db / 3.0103);
    for (i = 0, k = 0; i < n; i += h, k++) { int b = i + win < n ? i + win : n; if ((cs[b] - cs[i]) / (b - i) > lim) last = k; }
    free(cs);
    if (pk) *pk = dsqrt(top);
    last = (last + extra) * h;
    return last < n ? last : n;
}

static double corr(const double *a, const double *b, int n)
{
    double ab = 0, aa = 0, bb = 0;
    int i;
    for (i = 0; i < n; i++) { ab += a[i] * b[i]; aa += a[i] * a[i]; bb += b[i] * b[i]; }
    return ab / (dsqrt(aa) * dsqrt(bb) + 1e-9);
}

/* a note's sound alone, near 44100 Hz with a whole number of frames per cycle */
static const One *one_of(Cx *x, const CNote *n)
{
    int i, top = -999, hi = -999, win, best = -1, bl = -1, m, per, h, k, att, dead = 0, ne;
    uint32_t nx;
    double *a, *y, hz, pk = 0;
    One *o;
    const CNote *q;
    for (i = 0; i < x->nn; i++) if (x->n[i].ins == n->ins && x->n[i].semi > top) top = x->n[i].semi;
    win = (top - n->semi) / 14;
    for (i = 0; i < x->no; i++) if (x->one[i].ins == n->ins && x->one[i].win == win) return &x->one[i];
    for (i = 0; i < x->nn; i++) if (x->n[i].ins == n->ins && (top - x->n[i].semi) / 14 == win && x->n[i].semi > hi) hi = x->n[i].semi;
    for (k = 0; k < 2 && best < 0; k++)
        for (i = 0; i < x->nn; i++) if (x->n[i].ins == n->ins && (!x->n[i].leg || k) && (top - x->n[i].semi) / 14 == win) {
            int l = (int)(x->n[i].t1 - x->n[i].t0);
            l = (l < 13000 ? l : 13000) / 2000;
            if (l > bl || (l == bl && x->n[i].semi > x->n[best].semi)) { bl = l; best = i; }
        }
    q = &x->n[best];
    nx = x->len;
    for (i = best + 1; i < x->nn; i++) if (x->n[i].chan == q->chan && x->n[i].t0 > q->t0) { nx = x->n[i].t0; break; }
    m = (int)((nx < q->t0 + 26000 ? nx : q->t0 + 26000) - q->t0);
    hz = q->hz * (q->half ? .5 : 1);
    per = iround(RATE / hz / 2) * 2;
    if (per < 8) per = 8;
    o = (One *)realloc(x->one, ((size_t)x->no + 1) * sizeof *o);
    if (!o) return NULL;
    x->one = o; o = &x->one[x->no]; memset(o, 0, sizeof *o);
    o->fs = per * hz; o->ins = n->ins; o->win = win; o->semi = q->semi; o->per = per;
    a = (double *)malloc(((size_t)m + 1) * sizeof *a);
    if (!a) return NULL;
    for (i = 0; i < m; i++) a[i] = x->st[q->chan][q->t0 + (uint32_t)i];
    m = (int)(m * o->fs / RATE);
    y = resample(a, (int)(m * RATE / o->fs), RATE, o->fs, m);
    free(a);
    if (!y) return NULL;
    h = (int)(o->fs / 100);
    ne = m > h ? (m - h + h - 1) / h : 1;
    o->e = (float *)malloc(((size_t)ne + 1) * sizeof *o->e);
    if (!o->e) { free(y); return NULL; }
    for (k = 0; k < ne; k++) {
        int w = h > per ? h : per;
        if (k * h + w > m) w = m - k * h;
        o->e[k] = (float)(rms_d(y + k * h, w) + 1e-6);
        if (o->e[k] > pk) pk = o->e[k];
    }
    for (k = 0; k < ne; k++) if (o->e[k] > pk * .05) dead = k + 1;
    o->ne = ne;
    att = (int)(.1 * o->fs);
    o->att = att;
    for (k = 1, i = per; k <= 4 && !o->lp; k++) {           /* a voice may sound under its pitch: then the cycle is longer */
        per = i * k;
        o->lp = dead * h > att + per * 2 && att + per + 8 < m && n->ins >= 0 && corr(y + att, y + att + per, per < m - att - per ? per : m - att - per) > .3;
    }
    if (!o->lp) per = i;
    o->per = per;
    if (o->lp) {                          /* the fall taken out of the cycle, its end faded into its start */
        int f = per / 2;
        double la = 0;
        for (i = att; i < att + per; i++) {
            double p = (double)i / h - .5, l;
            k = (int)p;
            if (k >= ne - 1) l = o->e[ne - 1]; else l = o->e[k] + (o->e[k + 1] - o->e[k]) * (p - k);
            if (i == att) la = l;
            y[i] *= la / l;
        }
        for (i = 0; i < f; i++) { double r = (double)i / f; y[att + per - f + i] = y[att + per - f + i] * (1 - r) + y[att - f + i] * r; }
        o->len = att + per;
        k = att / h < ne ? att / h : ne - 1;
        for (la = o->e[k], i = 0; i < ne; i++) o->e[i] = (float)(o->e[i] / la);
    } else o->len = dead * h < m ? dead * h : m;
    o->z = (float *)malloc(((size_t)o->len + 2) * sizeof *o->z);
    if (!o->z) { free(y); return NULL; }
    for (i = 0; i < o->len; i++) o->z[i] = (float)y[i];
    free(y);
    x->no++;
    return o;
}

static double at_pos(const One *s, double pos)
{
    int i = (int)pos, j = i + 1;
    double f = pos - i;
    if (s->lp) {
        if (i >= s->len) i = s->att + (i - s->att) % s->per;
        j = i + 1 < s->len ? i + 1 : s->att;
    } else if (i >= s->len - 1) return 0;
    return s->z[i] + (s->z[j] - s->z[i]) * f;
}

static double stem_rms(const Cx *x, int c, uint32_t t, int n)
{
    double s = 0;
    int i;
    for (i = 0; i < n && t + (uint32_t)i < x->len; i++) { double v = x->st[c][t + (uint32_t)i]; s += v * v; }
    return i ? dsqrt(s / i) : 0;
}

/* how voice k of a sound dies away when it is let go, in steps of 10 ms from there: heard where the rest after it is longest */
enum { NREL = 40 };
static void release_of(const Cx *x, int snd, int k, double *g)
{
    int i, best = -1, c;
    uint32_t room = 0, t;
    double a, l = 1;
    for (i = 0; i < NREL; i++) g[i] = 0;
    for (i = 0; i < x->ne; i++) if (x->ev[i].snd == snd) {
        const CNote *n = &x->n[x->ev[i].v[k]];
        if (x->ev[i].te > n->t1 && x->ev[i].te - n->t1 > room && n->t1 > n->t0 + 882) { room = x->ev[i].te - n->t1; best = i; }
    }
    if (best < 0) return;
    t = x->n[x->ev[best].v[k]].t1; c = x->n[x->ev[best].v[k]].chan;
    a = stem_rms(x, c, t - 882, 882) + 1e-9;
    for (i = 0; i < NREL && (uint32_t)(i + 1) * 441 <= room; i++) {
        double v = stem_rms(x, c, t + (uint32_t)i * 441, 441) / a;
        if (v < l) l = v;
        if (l < .03) break;
        g[i] = l;
    }
}

/* a chord from its notes' sounds. The loop holds the notes that go on; the others, and the drums, end in the attack */
static double *mix_loop(Cx *x, Snd *s, double fs, double need, const Lim *lm, int *att, int *ll)
{
    const Ev *ex = &x->ev[s->ex];
    double ends[MAXV], cyc[MAXV], mn = lm->attn, dur = 0, A, F = fs * 4, *y, *z, *r;
    int held[MAXV], k, i, j, m, nh = 0, looped, a, l = 0;
    for (j = 0; j < x->ne; j++) if (x->ev[j].snd == (int)(s - x->snd)) {
        const Ev *e = &x->ev[j];
        uint32_t top = 0;
        for (k = 0; k < e->nv; k++) if (x->n[e->v[k]].t1 > top) top = x->n[e->v[k]].t1;
        if (e->te < top) top = e->te;
        if ((top - e->t) / 44100.0 > dur) dur = (top - e->t) / 44100.0;
    }
    for (k = 0; k < ex->nv; k++) {        /* one sample plays many chords: a note goes on in the loop when that is right for longer than it is wrong */
        const One *o = one_of(x, &x->n[ex->v[k]]);
        double good = 0, bad = 0;
        if (!o) return NULL;
        ends[k] = 0;
        for (j = 0; j < x->ne; j++) if (x->ev[j].snd == (int)(s - x->snd)) {
            double g, b, en;
            voice_goes(x, &x->ev[j], k, mn, &g, &b, &en);
            good += g; bad += b;
            if (en > ends[k]) ends[k] = en;
        }
        held[k] = good > bad && o->lp;
        cyc[k] = o->fs * ila_pow2_semis(x->n[ex->v[k]].semi - o->semi) / o->per;       /* its own cycle: longer than the pitch says, for some */
        nh += held[k];
    }
    A = mn;
    {
        double *q = mix_of(x, ex, ex->t, 4410), lim;
        if (!q) return NULL;
        lim = rms_d(q, 4410) * db_gain(-24);
        free(q);
        for (k = 0; k < ex->nv; k++) if (!held[k]) {
            int c = x->n[ex->v[k]].chan, last = -1;
            double en;
            for (i = 0; i < 29; i++) if (stem_rms(x, c, ex->t + (uint32_t)(i * 441), 441) > lim) last = i;
            en = (last + 1) * .01;
            if (en > ends[k] + .01) en = ends[k] + .01;
            if (en > A) A = en;
        }
    }
    if (A > lm->amax) A = lm->amax;
    looped = nh > 0 && dur > A + .08;
    for (k = 0; k < ex->nv; k++)           /* a loop ends everything else at the attack: not a sample that goes on (drum loops, voices) */
        if (x->n[ex->v[k]].ins < 0 && ends[k] > A + .15) looped = 0;
    if (looped) {                         /* the length that every held note closes best in. Over 5 cents off, longer is worth its bytes: a short loop
                                           * put the notes of a chord up to 60 cents apart. So this has the same limit at every step down */
        double best = 1e30;
        int q, q0 = (int)(lm->lmin * fs) / 2 * 2, q1 = (int)(.15 * fs) / 2 * 2;
        for (q = q0; q <= q1; q += 2) {
            double c = 0, v;
            for (k = 0; k < ex->nv; k++) if (held[k]) {
                double cy = cyc[k] * q / fs, w = iround(cy);
                if (w < 1) w = 1;
                v = 1200 * ila_fabs(ila_log2(w / cy));
                if (v > c) c = v;
            }
            c = (c > 5 ? (c - 5) * 2 : 0) + 100 * q / fs;
            if (c < best) { best = c; l = q; }
        }
    }
    a = (int)(A * fs) / 2 * 2;
    /* a sampled source's long hits and pads that cannot loop are heard out */
    if (need > (x->src ? x->keep : 1.5)) need = x->src ? x->keep : 1.5;
    m = looped ? a + l : (int)(need * fs);
    y = (double *)calloc((size_t)m * 4 + (size_t)l * 24 + 16, sizeof *y);
    z = (double *)calloc((size_t)m * 4 + 16, sizeof *z);
    if (!y || !z) { free(y); free(z); return NULL; }
    for (k = 0; k < ex->nv; k++) {
        const CNote *n = &x->n[ex->v[k]];
        const One *o = one_of(x, n);
        double t0 = ex->t > n->on ? (ex->t - n->on) / 44100.0 : 0, rt = o->fs * ila_pow2_semis(n->semi - o->semi), g = 0, hz2, pa, ea = 1;
        int w = (int)(.06 * F);
        double rel[NREL + 1];
        if (w > m * 4) w = m * 4;
        if (n->ins < 0) {
            /* a sample chip's voice is what the chip plays from this moment: it may be far into a long sample, and no
             * cycle of it could be looped. So it is taken as it is, not built again from the start of its note */
            const int16_t *st = x->st[n->chan];
            double end = (double)(ex->te - ex->t) / 44100.0;
            for (i = 0; i < m * 4; i++) {
                double t = i / F, p = (double)ex->t + t * 44100.0, u;
                uint32_t a0 = (uint32_t)p;
                if (t >= end || a0 + 1 >= x->len) break;
                u = looped ? ((double)a / fs - t) / .012 : 1;
                if (u <= 0) break;
                y[i] += (st[a0] + (st[a0 + 1] - st[a0]) * (p - a0)) * (u < 1 ? u : 1);
            }
            continue;
        }
        if (!looped) release_of(x, (int)(s - x->snd), k, rel);
        rel[NREL] = 0;
#define ENV(t) (!o->lp || (t) * rt < o->att ? 1.0 : o->e[(int)((t) * 100) < o->ne ? (int)((t) * 100) : o->ne - 1])
        for (i = 0; i < w; i++) { double t = t0 + i / F, v = at_pos(o, t * rt) * ENV(t); g += v * v; }
        g = stem_rms(x, n->chan, ex->t, 2646) / (dsqrt(g / (w > 0 ? w : 1)) + 1e-9);
        for (i = 0; i < m * 4; i++) {
            double t = i / F, v = 1 - (t - ends[k]) / .015;
            if (!looped && t > ends[k]) {
                double p = (t - ends[k]) * 100;
                int b = (int)p;
                if (b >= NREL) break;
                p -= b; p = (b ? rel[b - 1] : 1) * (1 - p) + rel[b] * p;
                if (p > v) v = p;
            }
            if (v <= 0) break;
            if (v > 1) v = 1;
            if (looped && !held[k]) { double u = ((double)a / fs - t) / .012; if (u <= 0) break; if (u < 1) v *= u; }
            y[i] += at_pos(o, (t0 + t) * rt) * ENV(t0 + t) * g * v;
        }
        if (looped && held[k]) {
            double hz = rt / o->per, w2 = iround(hz * l / fs);
            if (w2 < 1) w2 = 1;
            hz2 = w2 / (l / fs);
            pa = (t0 + (double)a / fs) * rt;
            ea = ENV(t0 + (a * 4 < m * 4 ? a * 4 : m * 4 - 1) / F) * g;
            for (i = 0; i < m * 4; i++) {
                double p = pa - o->att + (i / F - (double)a / fs) * hz2 * o->per;
                p -= ila_floor(p / o->per) * o->per;
                z[i] += at_pos(o, o->att + p) * ea;
            }
        }
#undef ENV
    }
    if (looped) {
        int w = (int)(.015 * F), n4 = m * 4;
        for (i = 0; i < n4; i++) {
            double q = (double)(i - (a * 4 - w)) / w;
            q = q < 0 ? 0 : q > 1 ? 1 : q;
            y[i] = y[i] * (1 - q) + z[i] * q;
        }
        for (i = 0; i < l * 24; i++) y[n4 + i] = y[a * 4 + i % (l * 4)];       /* the filter hears the loop go round */
        r = resample(y, n4 + l * 24, F, fs, m + l * 4);
        if (r) for (i = 0; i < l; i++) r[a + i] = r[a + l * 3 + i];
    } else r = resample(y, m * 4, F, fs, m);
    free(y); free(z);
    *att = looped ? a : 0; *ll = looped ? l : 0; s->len = m;
    return r;
}

static int sample_at(Cx *x, Snd *s, const Lim *lm, double fmax, double *more)
{
    const Ev *ex = &x->ev[s->ex];
    uint32_t need = 0;
    int i, k, n = (int)(ex->te - ex->t), P = 0, A, L, single = ex->nv == 1, whole = ex->gated != 0, w;
    double *m, *y, up = ila_pow2_semis(s->hi - ex->root), bw, fs, pk = 0;
    free(s->y); s->y = NULL; s->loop = s->llen = 0;
    for (i = 0; i < x->ne; i++) if (x->ev[i].snd == (int)(s - x->snd) && x->ev[i].te - x->ev[i].t > need) need = x->ev[i].te - x->ev[i].t;
    for (k = 0; k < ex->nv; k++) whole |= x->c->whole[x->n[ex->v[k]].chan];
    /* with zones a sound is often its one event: the next note starts on a tick, up to 20 ms after the event's end, and
     * the sample's fade left a hole there. It goes on a little */
    if (x->src && x->c->zone) n += RATE * 45 / 1000;
    if (n > 4 * RATE) n = 4 * RATE;
    if (x->src && ex->nv == 1 && x->n[ex->v[0]].ins < 0 && n > (int)(x->keep * RATE)) n = need = (uint32_t)(x->keep * RATE);
    m = mix_of(x, ex, ex->t, n);
    if (!m) return 0;
    for (k = 0; k < ex->nv && x->n[ex->v[k]].ins < 0; k++) ;
    /* (a source too: the sound's longest event may outlast its exemplar by far, and fell silent half way) */
    if (((whole && k == ex->nv) || (x->src && (int)need > n + RATE / 50)) && (int)need > n && n < 4 * RATE) {
        /* a sample chip's voices, whole: where another of the sound's events lasts longer than the one chosen, its end
         * is taken from there, or that event would end in silence */
        int l = need > 4 * RATE ? 4 * RATE : (int)need;
        /* with zones, only a tail at the exemplar's own pitch */
        for (i = 0; i < x->ne; i++) if (x->ev[i].snd == (int)(s - x->snd) && x->ev[i].te - x->ev[i].t == need && (!x->c->zone || x->ev[i].root == ex->root)) break;
        if (i < x->ne) {
            double *tail = mix_of(x, &x->ev[i], x->ev[i].t + (uint32_t)n, l - n), *all = (double *)realloc(m, ((size_t)l + 8) * sizeof *all);
            if (all) m = all;
            if (tail && all) { memcpy(m + n, tail, (size_t)(l - n) * sizeof *m); n = l; }
            free(tail);
        }
    }
    bw = bandwidth(m, n);
    fs = bw * 2.3;
    if (fs < lm->fmin / up) fs = lm->fmin / up;
    *more = fs < TOP_RATE / up ? fs : TOP_RATE / up;
    if (fs > fmax / up) fs = fmax / up;
    *more /= fs;
    if (single) {
        const CNote *q = &x->n[ex->v[0]];
        double hz = q->hz * (q->half ? .5 : 1);
        if (q->ins >= 0) {
            P = iround(fs / hz / 2) * 2;
            if (P < 8) P = 8;
            if (P * hz * up > 28000) P = (int)(28000 / up / hz) / 2 * 2;       /* what Paula can fetch */
            if (P < 4) P = 4;
            fs = P * hz;
        }
    }
    if (!single && !whole) {
        int a = 0, l = 0;
        if (fs > lm->fmix && fmax <= lm->fmax) fs = lm->fmix;
        y = mix_loop(x, s, fs, need / 44100.0, lm, &a, &l);
        if (!y) { free(m); return 0; }
        if (l) { s->loop = a; s->llen = l; }
        else s->len = heard_len(y, s->len, fs, (int)(fs / 50), 36, 3, NULL);
    } else {
        if (n > (int)(need + 4410)) n = (int)need + 4410;
        L = (int)(n * fs / RATE);
        y = resample(m, n, RATE, fs, L);
        if (!y) { free(m); return 0; }
        k = P > (int)(fs / 25) ? P : (int)(fs / 25);
        if (fs / 50 > k) k = (int)(fs / 50);
        s->len = L;
        L = heard_len(y, L, fs, k, 36, 3, &pk);
        A = (int)(lm->att1 * fs) & ~1;
        if (!whole && !(x->src && x->n[ex->v[0]].ins < 0) && L > A + fs * .1) {   /* a source's unlooped sample: all of it */
            int h, ok = 0, P1 = P, mul;
            for (mul = 1; mul <= 4 && !ok; mul++) {    /* a voice may sound under its pitch: then the cycle is longer */
            P = P1 * mul;
            h = P > (int)(fs / 40) ? P : (int)(fs / 40);
            w = P / 2 > 16 ? P / 2 : 16;
            if (P && A + P + w < s->len && A >= w && h < s->len) {     /* the fall is the volume's work: out of the loop */
                double la = 0, *cs = (double *)malloc(((size_t)s->len + 1) * sizeof *cs), *q = (double *)malloc((size_t)(P + w * 2) * sizeof *q);
                if (cs && q) {
                    cs[0] = 0;
                    for (i = 0; i < s->len; i++) cs[i + 1] = cs[i] + y[i] * y[i];
                    for (i = A - w; i < A + P + w; i++) {
                        int b0 = i - h / 2 > 0 ? i - h / 2 : 0, b1 = i + h / 2 < s->len ? i + h / 2 : s->len;
                        double lv = dsqrt((cs[b1] - cs[b0]) / h) + pk * 1e-3;
                        if (i <= A) la = lv;
                        q[i - (A - w)] = i < A ? y[i] : y[i] * la / lv;
                    }
                    if (corr(q, q + P, 2 * w) - .1 > .5) {
                        for (i = A; i < A + P; i++) y[i] = q[i - (A - w)];
                        if (w > P) w = P;
                        for (i = 0; i < w; i++) { double r = (double)i / w; y[A + P - w + i] = y[A + P - w + i] * (1 - r) + y[A - w + i] * r; }
                        s->loop = A; s->llen = P; s->len = A + P; ok = 1;
                    }
                }
                free(cs); free(q);
            }
            }
            if (!ok) s->len = L < (int)(.5 * fs) ? L : (int)(.5 * fs);
        } else s->len = L;
    }
    free(m);
    for (i = 0, pk = 0; i < s->len; i++) if (ila_fabs(y[i]) > pk) pk = ila_fabs(y[i]);
    if (s->llen) {                        /* a loop lost in the rounding to 8 bits is noise, not a held note */
        double top, lv = rms_d(y + s->loop, s->llen);
        int l = heard_len(y, s->len, fs, (int)(fs / 50), 30, 2, &top);
        if (lv < top * db_gain(-22) && lv < pk * 3 / 127) { s->loop = s->llen = 0; s->len = l; }
    }
    if (!s->llen) {
        s->len &= ~1;
        k = (int)(fs * .02) < s->len / 4 ? (int)(fs * .02) : s->len / 4;
        for (i = 0; i < k; i++) y[s->len - k + i] *= 1 - (double)i / (k > 1 ? k - 1 : 1);
    }
    if (s->len < 4) { for (i = s->len > 0 ? s->len : 0; i < 4; i++) y[i] = 0; s->len = 4; }
    s->y = y; s->fs = fs; s->amp = pk + 1e-9;
    return 1;
}

/* a cymbal that loses its highs is a knock, plain to hear where it is alone: a short sound that comes back often gets them, for few bytes */
static int make_sample(Cx *x, Snd *s, const Lim *lm)
{
    double more, r;
    int i, uses = 0;
    if (!sample_at(x, s, lm, lm->fmax, &more)) return 0;
    for (i = 0; i < x->ne; i++) uses += x->ev[i].snd == (int)(s - x->snd);
    if (s->llen || more < 1.3 || s->len * (more - 1) > 12.0 * uses) return 1;
    return sample_at(x, s, lm, TOP_RATE, &r);
}

/* ------------------------------------------------------------------ */
/* volumes                                                              */
/* ------------------------------------------------------------------ */
/* n frames from a: their level, or for PSG voices that of their changes */
static double sounding(const double *a, int n, int psg)
{
    double s = 0;
    int i;
    if (!psg) return rms_d(a, n);
    for (i = 1; i < n; i++) { double d = a[i] - a[i - 1]; s += d * d; }
    return n > 1 ? dsqrt(s / (n - 1)) : 0;
}

static int make_levels(Cx *x)
{
    int i, j, k, win = (int)(x->row < RATE * .045 ? x->row : RATE * .045);
    for (i = 0; i < x->ne; i++) {
        Ev *e = &x->ev[i];
        Snd *s = &x->snd[e->snd];
        int r2 = x->rows, n = (int)(e->te - e->t), off = 0, psg;
        double fp = s->fs * ila_pow2_semis(e->root - x->ev[s->ex].root), *m, *t, top = 1e-9, *cy;
        for (j = i + 1; j < x->ne && x->ev[j].col == e->col; j++) { r2 = x->ev[j].row; break; }
        e->rows = r2 > e->row ? r2 - e->row : 1;
        e->cut = -1;
        free(e->lev);
        e->lev = (double *)calloc((size_t)e->rows + 2, sizeof(double));
        t = (double *)calloc((size_t)e->rows + 2, sizeof(double));
        cy = (double *)malloc(((size_t)s->len + s->llen + 1) * sizeof *cy);
        if (n > 20 * RATE) n = 20 * RATE;
        m = mix_of(x, e, e->t, n);
        if (!e->lev || !t || !m || !cy) { free(t); free(m); free(cy); return 0; }
        cy[0] = 0;
        for (k = 0; k < s->len; k++) { double v = s->y[k] / s->amp; cy[k + 1] = cy[k] + v * v; }
        for (k = 0; k < e->nv; k++) if ((int)(x->n[e->v[k]].t1 - e->t) > off) off = (int)(x->n[e->v[k]].t1 - e->t);
        for (k = 0; k < e->rows; k++) {
            int p = (int)(k * x->row), u = (int)(p / 44100.0 * fp), q = (int)(win / 44100.0 * fp) + 1, w = p + win < n ? win : n - p;
            double sy = 0;
            t[k] = p < n ? rms_d(m + p, w) : 0;
            if (t[k] > top) top = t[k];
            if (s->llen) {                /* energy of q frames from u, round the loop */
                double lp = cy[s->len] - cy[s->loop], e0, e1;
#define CUM(u) ((u) <= s->len ? cy[u] : cy[s->loop] + ((u) - s->loop) / s->llen * lp + cy[s->loop + ((u) - s->loop) % s->llen] - cy[s->loop])
                e0 = CUM(u); e1 = CUM(u + q);
#undef CUM
                sy = dsqrt((e1 - e0) / q);
            } else if (u < s->len) sy = dsqrt((cy[u + q < s->len ? u + q : s->len] - cy[u]) / q);
            e->lev[k] = sy > .03 ? t[k] / sy : k && t[k] > .03 ? e->lev[k - 1] : 0;
        }
        /* a scrap of a note (the next one starts at once, or the song ends): too short to measure, its level came out many
         * times the real one, and the whole song was turned down for it */
        if (n < RATE / 100 && e->lev[0] > s->amp) e->lev[0] = s->amp;
        for (psg = 1, k = 0; k < e->nv; k++) psg &= x->psg[x->n[e->v[k]].chan];
        for (k = 1; k < e->rows; k++) if (k * x->row >= off - x->row * .3) {           /* its notes are let go */
            double a = sounding(m + (off > 1800 ? off - 1800 : 0), off > n ? 0 : off > 1800 ? 1800 : off, psg), z;
            z = off + 3600 <= n ? sounding(m + off + 1800, 1800, psg) : off + 2300 < n ? sounding(m + off + 1800, n - off - 1800, psg)
              : off + 800 < n ? sounding(m + off + 300, n - off - 300, psg) : a;      /* too little left to tell: it goes on */
            if (z < a * .2) {             /* the sound ends there: it does not trail */
                e->cut = k; e->lev[k] = e->lev[k - 1] * .07;
                for (j = k + 1; j < e->rows; j++) e->lev[j] = 0;
            }
            for (j = k; j < e->rows; j++) {      /* from there on it only falls, down to nothing */
                if (e->lev[j] > e->lev[j - 1]) e->lev[j] = e->lev[j - 1];
                if (t[j] < top * .0316) { for (; j < e->rows; j++) e->lev[j] = 0; }
            }
            break;
        }
        e->stop = 0;
        if (e->cut < 0 && n - off >= RATE / 50 && n - off < x->row) {
            int q = off > 1800 ? 1800 : off;
            if (sounding(m + off + 300, n - off - 300, psg) < sounding(m + off - q, q, psg) * .25) e->stop = off;
        }
        free(t); free(m); free(cy);
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* the song                                                             */
/* ------------------------------------------------------------------ */
typedef struct { uint8_t note, ins, cmd, arg, dly, stop; int8_t vol; } Out;     /* vol -1: none; dly: ticks after the row; stop: silent from this tick, 0 = not */

/* 1 if the row before event i is free in its column, for a start that comes before its own row */
static int early_ok(const Cx *x, int i)
{
    const Ev *e = &x->ev[i];
    return e->row > 0 && (i == 0 || x->ev[i - 1].col != e->col || x->ev[i - 1].row < e->row - 1);
}

/* the tick each event starts on. The chip's notes of one moment are written one after the other, over some 15 ms: rounded each
 * on its own, two columns could start a tick apart, a knock and then the rest. What starts together there does so here */
static int *start_ticks(const Cx *x)
{
    int i, n = x->ne, c, *tk = (int *)malloc(((size_t)n + 1) * sizeof *tk), at[V2C_COLS], end[V2C_COLS];
    double tick = x->row / x->tpl;
    if (!tk) return NULL;
    for (i = 0; i < n; i++) tk[i] = iround((x->ev[i].t - x->s0) / tick);
    for (c = 0; c < x->nc; c++) at[c] = end[c] = 0;           /* each column's events, in order of time */
    for (i = 0; i < n; i++) { if (!end[x->ev[i].col]) at[x->ev[i].col] = i; end[x->ev[i].col] = i + 1; }
    for (;;) {
        uint32_t t0 = 0xFFFFFFFFu;
        int in[V2C_COLS], lo = 0x7FFFFFFF, hi = -1, m = 0, T;
        double sum = 0;
        for (c = 0; c < x->nc; c++) if (at[c] < end[c] && x->ev[at[c]].t < t0) t0 = x->ev[at[c]].t;
        if (t0 == 0xFFFFFFFFu) break;
        for (c = 0; c < x->nc; c++) {
            in[c] = at[c] < end[c] && x->ev[at[c]].t - t0 < RATE * 16 / 1000;
            if (!in[c]) continue;
            i = x->ev[at[c]].row; sum += x->ev[at[c]].t; m++;
            if (i < lo) lo = i;
            if (i > hi) hi = i;
        }
        T = iround((sum / m - x->s0) / tick);
        for (c = 0; c < x->nc; c++) if (in[c] && T < x->ev[at[c]].row * x->tpl && !early_ok(x, at[c])) T = x->ev[at[c]].row * x->tpl;
        if (T > lo * x->tpl + x->tpl - 1) T = lo * x->tpl + x->tpl - 1;       /* on a row all of them can reach */
        if (hi > 0 && T < (hi - 1) * x->tpl) T = (hi - 1) * x->tpl;
        for (c = 0; c < x->nc; c++) if (in[c]) { if (hi != lo || m > 1) tk[at[c]] = T; at[c]++; }
    }
    return tk;
}

/* Paula puts each track on one side (1 and 4 left, 2 and 3 right). The chips these modules come from are mono or near it:
 * a voice that plays while the whole other side is silent is heard on one ear alone. When asked (V2COptions.both_sides)
 * such a note is played on a free track of the other side too, each at half volume; no sample is added. Only whole notes,
 * on a track that has nothing at all to do while they last: a copy cut in the middle, or over another track's next note
 * or tail, was heard as knocks, level jumps and missing notes. Off by default: by ear the modules without it are the
 * approved ones */
static void both_sides(const Cx *x, Out *out, uint8_t *on, const float *lv, int nc)
{
    static const int side[4] = { 0, 1, 1, 0 };
    int i, j, k, c;
    uint8_t *mute;
    if (nc != 4) return;                      /* more columns: the player mixes them, both sides are fed */
    /* the stretches in which one side plays and the other is silent, however many short notes fill them */
    mute = (uint8_t *)calloc((size_t)x->rows * 2, 1);
    if (!mute) return;
    for (k = 0; k < 2; k++) {
        int r, from = -1, last = -1;
        for (r = 0; r <= x->rows; r++) {
            int me = 0, other = 0;
            float here = 0, there = 0;
            if (r < x->rows) for (c = 0; c < nc; c++) {
                if (side[c] == k) { me |= on[r * nc + c]; here += lv[r * nc + c]; }
                else { other |= on[r * nc + c]; there += lv[r * nc + c]; }
            }
            /* a source: a side 10 dB under the other one is silent too (the chip's voices are mostly in the middle) */
            if (x->src && other && there < here * .3f) other = 0;
            if (me && !other) { if (from < 0) from = r; last = r; }
            else if (from >= 0 && (other || r == x->rows || r - last > 3)) {   /* a breath on both sides does not end it */
                if ((last + 1 - from) * x->row >= RATE * .2) for (; from <= last; from++) mute[from * 2 + k] = 1;
                from = -1;
            }
        }
    }
    for (i = 0; i < x->ne; i++) {
        const Ev *e = &x->ev[i];
        int start = e->row, end = e->row + e->rows, to = -1, alone = 0, full = 0, half[2] = { 0, 0 };
        if (end > x->rows) end = x->rows;
        if (e->row >= end) continue;
        if (!out[start * nc + e->col].note && start && out[(start - 1) * nc + e->col].note) start--;    /* it starts early */
        if (!out[start * nc + e->col].note) continue;
        for (k = start + 1; k < end && !out[k * nc + e->col].note; k++) ;      /* up to the track's next note */
        end = k;
        for (k = e->row; k < end; k++) if (on[k * nc + e->col]) alone += mute[k * 2 + side[e->col]];
        if (!alone) continue;
        for (c = 0; c < nc && to < 0; c++) if (side[c] != side[e->col]) {
            for (k = start; k < end; k++) if (on[k * nc + c] || out[k * nc + c].note || out[k * nc + c].vol > 0 || out[k * nc + c].cmd) break;
            if (k == end) to = c;
        }
        if (to < 0) continue;
        for (k = start; k < end; k++) {        /* half each, the odd step to the note's own track: the two add up to */
            Out *a = &out[k * nc + e->col], *b = &out[k * nc + to], w = *a;      /* the whole, slides included */
            int slide = w.cmd == 0x0D || w.cmd == 0x06 ? w.arg & 15 : 0;
            if (w.vol >= 0) full = w.vol;
            for (j = 0; j < 2; j++) {
                Out *o = j ? b : a;
                int want = (full + !j) / 2, sl = (slide + !j) / 2;
                *o = w;
                if (w.vol >= 0 || (w.vol < 0 && ila_fabs(half[j] - want) >= 2)) o->vol = (int8_t)(half[j] = want);
                if (slide) {
                    o->arg = (uint8_t)sl;
                    if (!sl && o->cmd == 0x0D) o->cmd = 0;
                }
                half[j] -= sl * (x->tpl - 1);
                if (half[j] < 0) half[j] = 0;
            }
            full -= slide * (x->tpl - 1);
            if (full < 0) full = 0;
            on[k * nc + to] = on[k * nc + e->col];                /* taken: another copy goes elsewhere */
        }
        /* the copy ends with the note, at the same tick */
        if (end < x->rows && !out[end * nc + to].note) {
            const Out *a = &out[end * nc + e->col];
            if (a->note && a->dly) out[end * nc + to].stop = a->dly; else out[end * nc + to].vol = 0;
        }
    }
    free(mute);
}

/* a sound's sample pushed `b` times into a soft knee: under 0.6 of full scale as it is times b, above bent towards 1 */
static double knee(double v)
{
    double a = ila_fabs(v), t = (a - .6) / .4;
    if (a > .6) a = .6 + .4 * t / (1 + t);
    return v < 0 ? -a : a;
}

/* the push that makes a sample `need` times as loud (at most: four times into the knee), and what it really gives */
static double push_for(const Snd *s, double need, double *got)
{
    double lo = 1, hi = 4, e0 = 0;
    int i, n;
    for (i = 0; i < s->len; i++) e0 += (s->y[i] / s->amp) * (s->y[i] / s->amp);
    for (n = 0; n < 20; n++) {
        double b = (lo + hi) / 2, e = 0;
        for (i = 0; i < s->len; i++) { double v = knee(b * s->y[i] / s->amp); e += v * v; }
        if (e < need * need * e0) lo = b; else hi = b;
        *got = e0 > 0 ? dsqrt(e / e0) : 1;
    }
    return lo;
}

static int cmp_level(const void *a, const void *b)
{
    float d = *(const float *)a - *(const float *)b;
    return d > 0 ? 1 : d < 0 ? -1 : 0;
}

static int write_song(Cx *x, Song *song)
{
    double top = 1e-9, G, bpm;
    int again[V2C_COLS] = { 0 }, nc = x->nc;        /* the note just before the row the song comes back to belongs to the last row too */
    Out *out = (Out *)calloc((size_t)x->rows * (size_t)nc, sizeof *out);
    int *tk = start_ticks(x), i, k, r, g, more, n = 0, sp, ok = 0, lr = x->again && x->back ? iround((x->back - x->s0) / x->row) : 0, lb = 0;
    uint8_t *on = (uint8_t *)calloc((size_t)x->rows * (size_t)nc, 1);      /* what each track is heard playing, row by row */
    float *lv = (float *)calloc((size_t)x->rows * (size_t)nc, sizeof *lv);    /* and how loud */
    if (!out || !tk || !on || !lv) { free(out); free(tk); free(on); free(lv); return 0; }
    for (i = 0; i < x->rows * nc; i++) out[i].vol = -1;
    for (i = 0; i < x->ns; i++) x->snd[i].top = 0;
    for (i = 0; i < x->ne; i++) { Snd *s = &x->snd[x->ev[i].snd]; if (x->ev[i].lev[0] > s->top) s->top = x->ev[i].lev[0]; }
    for (i = 0; i < x->ns; i++) if (x->snd[i].top > top) top = x->snd[i].top;
    /* the loudest note is at volume 64 -- unless that leaves the whole tune under the chip's own level (a chord or a drum far
     * above the rest: half volume on loud tunes). A level here is the chip's RMS over the sample's, and a note comes out of
     * Paula at 254 * G times the chip: with the columns on one side each, the tune is as loud as the chip at G = 1.414 / 254.
     * The sounds that would need more than 64 then get their sample louder, its peaks bent (push_for: 6 dB at most), so that
     * the balance stays: no further than 98 notes in 100 allow */
    G = 64 / top;
    if (!x->src && G < CHIP_LEVEL && x->ne) {
        float *l = (float *)malloc((size_t)x->ne * sizeof *l);
        if (l) {
            double most, g;
            for (i = 0; i < x->ne; i++) l[i] = (float)x->ev[i].lev[0];
            qsort(l, (size_t)x->ne, sizeof *l, cmp_level);
            most = l[(x->ne - 1) * 98 / 100];
            free(l);
            g = most > 1e-9 ? 2 * 64 / most : G;
            if (g > CHIP_LEVEL) g = CHIP_LEVEL;
            if (g > G) G = g;
        }
    }
    x->gain = G;
    song_clear(song);
    snprintf(song->name, sizeof song->name, "%s", x->title[0] ? x->title : x->src ? "Conversion" : "VGM conversion");
    snprintf(song->author, sizeof song->author, "%s", x->author);
    if (!song_set_tracks(song, nc)) goto done;
    bpm = 2.5 * RATE * x->tpl / x->row + .005;
    song->bpm = (int)bpm; song->bpm_frac = (int)((bpm - song->bpm) * 100);
    song->tpl = x->tpl;
    for (i = 0; i < x->ns; i++) {
        Snd *s = &x->snd[i];
        Instrument *in = &song->instr[i + 1];
        double need = s->top * G / 64, push = 1, got = 1;
        if (!x->src && need > 1.03) push = push_for(s, need < 2 ? need : 2, &got);
        s->sc = need / got;               /* quiet sounds lower in the sample, so that the volume keeps its steps */
        s->sc = s->sc < .5 ? .5 : s->sc > 1 ? 1 : s->sc;
        s->note = ROOT + x->ev[s->ex].root - s->root;
        if (s->note < 25) s->note = 25;
        instr_clear(in);
        in->type = INST_SAMPLE; in->volume = 64;
        snprintf(in->name, sizeof in->name, "ch%d %d voice%s x%d", x->ev[s->ex].col + 1, x->ev[s->ex].nv, x->ev[s->ex].nv > 1 ? "s" : "", s->uses);
        /* a track the player mixes: going round a loop of a few samples costs it more than the samples. The cycle is
         * written out until it is LOOPMIX long */
        more = 0; k = x->ev[s->ex].col;
        if (s->llen && s->llen < LOOPMIX && (k + 4 < nc || k >= 4)) more = (LOOPMIX - 1) / s->llen * s->llen;
        in->smp.data = (int16_t *)malloc(((size_t)s->len + (size_t)more + 1) * 2);
        if (!in->smp.data) goto done;
        for (k = 0; k < s->len; k++) { int q = iround((push > 1 ? knee(push * s->y[k] / s->amp) : s->y[k] / s->amp) * 127 * s->sc); in->smp.data[k] = (int16_t)((q < -128 ? -128 : q > 127 ? 127 : q) * 256); }
        for (k = s->len; k < s->len + more; k++) in->smp.data[k] = in->smp.data[k - s->llen];
        in->smp.length = (uint32_t)(s->len + more); in->smp.bits = 8;
        in->smp.loop_start = (uint32_t)s->loop; in->smp.loop_len = (uint32_t)(s->llen + more);
        in->smp.base_rate = (uint32_t)iround(s->fs * ila_pow2_semis(-(s->note - 13)));
        s->sc *= got;                     /* from here: what a volume of 64 gives, over the sample as it was */
    }
    for (i = 0; i < x->ne; i++) {
        Ev *e = &x->ev[i];
        Snd *s = &x->snd[e->snd];
        double q = G / s->sc;
        int cur, t1 = x->tpl - 1, swung = 0;            /* swung: 04 set the track's vibrato for this note */
        if (e->row >= x->rows) again[e->col] = 1;
#define LV(k) (e->lev[k] * q > 64 ? 64 : e->lev[k] * q)
        cur = iround(LV(0));
        for (k = 0; k < e->rows && e->row + k < x->rows; k++) {
            double tv = LV(k), nx = k + 1 < e->rows ? LV(k + 1) : tv * .8, d;
            on[(e->row + k) * nc + e->col] = tv >= 6;            /* a tail 20 dB down does not fill an ear */
            lv[(e->row + k) * nc + e->col] = (float)tv;
            int vol = -1, cmd = 0, arg = 0, next;
            Out *c = &out[(e->row + k) * nc + e->col];
            if (e->cut == k + 1) nx = tv;                                  /* no slide towards the cut */
            if (e->cut == k) vol = cur = iround(tv);
            if (k && ila_fabs(cur - tv) > (tv * .15 > 1.5 ? tv * .15 : 1.5)) vol = cur = iround(tv);
            if (k && tv < .5 && cur > 0) vol = cur = 0;                    /* all the way to silence */
            if (!k) vol = cur;
            d = cur - nx; next = cur;
            if (x->tpl > 1 && d >= t1 * .6 && cur > 0) {
                int sl = iround(d / t1);
                if (sl > 15) sl = 15;
                cmd = 0x0D; arg = sl; next = cur - sl * t1 > 0 ? cur - sl * t1 : 0;
            }
            if (e->cut == k && cur && t1) { cmd = 0x0D; arg = cur < 2 ? 2 : cur > 15 ? 15 : cur; next = 0; }
            if (!k) {                     /* off its row: later by ticks, from the row before if it comes early */
                int dl = tk[i] - e->row * x->tpl;
                if (dl < 0) {
                    if (early_ok(x, i)) { Out *p = c - nc; memset(p, 0, sizeof *p); dl += x->tpl; if (dl < 0) dl = 0;
                        p->note = (uint8_t)(s->note + e->root - x->ev[s->ex].root); p->ins = (uint8_t)(e->snd + 1); p->vol = (int8_t)vol; p->dly = (uint8_t)dl;
                        if (e->row == lr) again[e->col] = 1;
                        continue; }       /* no slide on that row: the volume stays where it is */
                    dl = 0;
                }
                c->note = (uint8_t)(s->note + e->root - x->ev[s->ex].root); c->ins = (uint8_t)(e->snd + 1); c->dly = (uint8_t)(dl < x->tpl ? dl : x->tpl - 1);
            }
            if (x->tpl > 1) {             /* the driver's vibrato, of the loudest voice: 04, 06 with the volume's slide, 14 if small */
                uint32_t mid = (uint32_t)(x->s0 + (e->row + k + .5) * x->row);
                const Vb *vb = NULL;
                int j, loud = 0;
                for (j = 0; j < e->nv; j++) if (x->n[e->v[j]].vol > loud) loud = x->n[e->v[j]].vol;
                for (j = 0; j < e->nv && !vb; j++) if (x->n[e->v[j]].vol == loud) vb = vib_at(x, x->n[e->v[j]].chan, mid);
                if (vb) {
                    double per = 3546895.0 / (song->instr[e->snd + 1].smp.base_rate * ila_pow2_semis(s->note + e->root - x->ev[s->ex].root - 13));
                    double y = per * (ila_pow2_semis(vb->depth) - 1);                  /* the peak, in periods: 04 gives 2 a step, 14 half of one */
                    int fine = y < 3, dp = iround(fine ? y * 2 : y / 2), ps = iround(64.0 * x->row / ((double)vb->per * t1));
                    dp = dp > 15 ? 15 : dp;
                    ps = ps < 1 ? 1 : ps > 15 ? 15 : ps;
                    if (dp > 0) {
                        if (cmd == 0x0D && swung && !fine) cmd = 0x06;
                        else if (cmd != 0x0D || (!swung && cur > 8 && e->cut != k)) {
                            if (cmd) next = cur;                                   /* the slide gives way: the volume stays */
                            cmd = fine ? 0x14 : 0x04; arg = ps << 4 | dp; swung = !fine;
                        }
                    }
                }
            }
            c->vol = (int8_t)vol; c->cmd = (uint8_t)cmd; c->arg = (uint8_t)arg;
            cur = next;
        }
        if (e->stop) {
            int at = iround((e->t + (double)e->stop - x->s0) / (x->row / x->tpl)), q2 = at / x->tpl;
            if (q2 == e->row + e->rows - 1 && q2 < x->rows && at % x->tpl > out[q2 * nc + e->col].dly) out[q2 * nc + e->col].stop = (uint8_t)(at % x->tpl);
        }
#undef LV
    }
    if (x->c->both_sides || x->src) both_sides(x, out, on, lv, nc);
    for (k = 0; k < nc && lr && x->rows > lr + 1; k++) {
        const Out *p = &out[(lr - 1) * nc + k];
        if (!again[k] || !p->note || !p->dly || out[(x->rows - 1) * nc + k].note) continue;
        out[(x->rows - 1) * nc + k] = *p;
        for (g = 0; g < nc && x->c->both_sides; g++) {       /* and its double on the other side */
            const Out *q = &out[(lr - 1) * nc + g];
            if (g != k && q->note == p->note && q->ins == p->ins && q->dly == p->dly && !out[(x->rows - 1) * nc + g].note) out[(x->rows - 1) * nc + g] = *q;
        }
    }
    /* a note off its row cuts the row in two, with the speed (09) changed on the way: the game players have no note delay */
    for (r = 0, sp = 0; r < x->rows; r++) {                /* sp 0: the speed is written, for who comes back here */
        Out *c = &out[r * nc];
        int t, a = 0;
        if (r && r == lr) {
            if (n & 63) { Cell *q = block_cell(song->blocks[(n - 1) / 64], (n - 1) & 63, 1); q->cmd2 = 0x0F; q->arg2 = 0; n = (n + 63) & ~63; }
            if (n / 64 < 256) lb = n / 64;
            sp = 0;
        }
        while (a < x->tpl) {
            int b = x->tpl, blk = n / 64, ln;
            Cell *q;
            for (g = 0; g < nc; g++) {
                if (c[g].note && c[g].dly > a && c[g].dly < b) b = c[g].dly;
                if (c[g].stop > a && c[g].stop < b) b = c[g].stop;
            }
            ln = b - a;
            if (blk >= MAX_BLOCKS || blk >= MAX_SEQ) goto done;
            if (blk >= song->num_blocks && song_add_block(song, 64) < 0) goto done;
            if (song->blocks[blk]->rows != 64) goto done;
            song->seq[blk] = (uint16_t)blk; song->seq_len = blk + 1;
            for (t = 0; t < nc; t++) {
                q = block_cell(song->blocks[blk], n & 63, t);
                if ((c[t].note ? c[t].dly : 0) == a) {
                    q->note = c[t].note; q->instr = c[t].ins; q->vol = (uint8_t)(c[t].vol + 1); q->cmd = c[t].cmd; q->arg = c[t].arg;
                } else if (c[t].stop && a >= c[t].stop) { if (a == c[t].stop) q->vol = 1; }
                else if ((c[t].note ? c[t].dly : 0) < a && (c[t].cmd == 0x0D || c[t].cmd == 0x04 || c[t].cmd == 0x06 || c[t].cmd == 0x14)) { q->cmd = c[t].cmd; q->arg = c[t].arg; }
            }
            if (ln != sp) { q = block_cell(song->blocks[blk], n & 63, 0); q->cmd2 = 0x09; q->arg2 = (uint8_t)ln; sp = ln; }
            n++; a = b;
        }
    }
    if ((n & 63) || lb) { Cell *q = block_cell(song->blocks[(n - 1) / 64], (n - 1) & 63, 1); q->cmd2 = lb ? 0x0B : 0x0F; q->arg2 = (uint8_t)lb; }
    ok = 1;
done:
    free(tk); free(out); free(on); free(lv);
    return ok;
}

static void cx_free(Cx *x)
{
    int i;
    for (i = 0; i < V2S_MAX_CHAN; i++) { free(x->st[i]); free(x->cs[i]); }
    for (i = 0; i < x->ne; i++) free(x->ev[i].lev);
    for (i = 0; i < x->ns; i++) free(x->snd[i].y);
    for (i = 0; i < x->no; i++) { free(x->one[i].z); free(x->one[i].e); }
    free(x->vib); free(x->n); free(x->ev); free(x->snd); free(x->one);
    free(x);
    free(sinc); sinc = NULL;
    free(sint); sint = NULL;
}

/* left is channels 1 and 4: of the first three columns, the one that balances the fourth goes to channel 1 */
static void arrange(Cx *x)
{
    double p[4] = { 0, 0, 0, 0 }, best = 1e30;
    int c, k, b = 0, to[4];
    for (k = 0; k < 4; k++) {
        double s = 0;
        uint32_t i;
        for (i = 0; i < x->len; i += 8) {
            double v = 0;
            for (c = 0; c < x->nch; c++) if (x->col[c] == k) v += x->st[c][i];
            s += v * v;
        }
        p[k] = s;
    }
    for (k = 0; k < 3; k++) { double d = ila_fabs(p[k] + p[3] - (p[0] + p[1] + p[2] - p[k])); if (d < best) { best = d; b = k; } }
    to[3] = 3; to[b] = 0;
    for (k = 0, c = 1; k < 3; k++) if (k != b) to[k] = c++;
    for (c = 0; c < x->nch; c++) if (x->col[c] != V2C_OUT) x->col[c] = to[x->col[c]];
}

static void set_loop(Cx *x, const VgmFile *v)
{
    if (x->src) {
        x->again = x->src->loop && x->src->loop <= x->len;
        x->back = x->again ? x->len - x->src->loop : 0;
        return;
    }
    x->again = v->loop_ev >= 0 && v->loop_samples && v->loop_samples <= v->total_samples && x->len == v->total_samples;
    x->back = x->again ? v->total_samples - v->loop_samples : 0;
}

/* the bytes a set of channels takes as one column, about: its different sounds */
static double column_cost(Cx *x, const uint8_t *in)
{
    int c, i, lost = 0;
    double a = 0;
    for (c = 0; c < x->nch; c++) x->col[c] = in[c] ? 0 : V2C_OUT;
    if (!make_events(x, &lost)) return 0;
    if (!make_sounds(x, 0)) return 1e9;
    for (i = 0; i < x->ns; i++) {
        const Ev *e = &x->ev[x->snd[i].ex];
        uint32_t t = e->te - e->t, m = 0;
        int k;
        double sec;
        for (k = 0; k < e->nv; k++) if (x->n[e->v[k]].t1 - e->t > m) m = x->n[e->v[k]].t1 - e->t;
        sec = (t < m ? t : m) / 44100.0;
        a += e->nv == 1 ? (sec < .15 ? sec : .16) * 13500 : (sec < .16 ? sec : .16) * 13500 + 300;
    }
    return a + x->ne * 4 + lost * 3000.0;
}

static int propose(const VgmFile *v, const V2CSource *src, const V2SOptions *o, V2SReport *r, V2COptions *c)
{
    static uint8_t set[V2S_MAX_CHAN][V2S_MAX_CHAN];
    static double own[V2S_MAX_CHAN], pair[V2S_MAX_CHAN][V2S_MAX_CHAN];
    V2SNotes q;
    Cx *x;
    int i, j, k, n = 0, ok = 0, last = -1, at = 0, cnt[V2S_MAX_CHAN];
    double bg = 1e30;
    memset(c->col, V2C_OUT, sizeof c->col);
    if (src) q = src->notes;
    else if (!v2s_notes(v, o, r, &q)) return 0;
    x = (Cx *)calloc(1, sizeof *x);
    if (!x) { if (!src) v2s_notes_free(&q); return 0; }
    x->o = o; x->c = c; x->nc = 4; x->nch = r->nchan; x->len = q.end; x->percent = 100; x->ref = 1; x->src = src;
    set_loop(x, v);
    if (!make_notes(x, &q)) goto done;
    choose_row(x, q.row, o->row_samples != 0);
    memset(set, 0, sizeof set);
    for (i = 0; i < r->nchan; i++) if (r->chan[i].notes) set[n++][i] = 1;
    for (i = 0; i < n; i++) own[i] = column_cost(x, set[i]);
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++) pair[i][j] = -1;
    while (n > 4) {                       /* the two columns that cost least together go together */
        double best = 1e30;
        int bi = 0, bj = 1;
        for (i = 0; i < n; i++) for (j = i + 1; j < n; j++) {
            if (pair[i][j] < 0) {
                uint8_t u[V2S_MAX_CHAN];
                for (k = 0; k < V2S_MAX_CHAN; k++) u[k] = set[i][k] | set[j][k];
                pair[i][j] = column_cost(x, u);
            }
            if (pair[i][j] - own[i] - own[j] < best) { best = pair[i][j] - own[i] - own[j]; bi = i; bj = j; }
        }
        own[bi] = pair[bi][bj];
        for (k = 0; k < V2S_MAX_CHAN; k++) set[bi][k] |= set[bj][k];
        n--;
        for (k = 0; k < V2S_MAX_CHAN; k++) set[bj][k] = set[n][k];
        own[bj] = own[n];
        for (i = 0; i < n; i++) if (i != bj) { int a = i < n ? i : n; pair[a < bj ? a : bj][a < bj ? bj : a] = a < n ? pair[a][n] : -1; }
        for (i = 0; i < n; i++) if (i != bi) pair[i < bi ? i : bi][i < bi ? bi : i] = -1;
    }
    for (i = 0; i < n; i++) { own[i] = column_cost(x, set[i]); cnt[i] = x->ns; }
    for (j = 0; j < 4 && n > 1; j++) {    /* then a channel at a time to another column, while that helps; a module holds MAX_INSTR sounds */
        int moved = 0, ch;
        for (ch = 0; ch < x->nch; ch++) {
            int from = -1, to, bt = -1, tot = 0, left = 0, n0, b0 = 0, b1 = 0;
            double c0, c1, best = -1, bc0 = 0, bc1 = 0;
            for (i = 0; i < n; i++) { tot += cnt[i]; if (set[i][ch]) from = i; }
            if (from < 0) continue;
            for (k = 0; k < x->nch; k++) left += set[from][k];
            if (left < 2) continue;       /* alone: its column would be empty */
            set[from][ch] = 0; c0 = column_cost(x, set[from]); n0 = x->ns;
            for (to = 0; to < n; to++) if (to != from) {
                int t2, over, over2;
                double d;
                set[to][ch] = 1; c1 = column_cost(x, set[to]); set[to][ch] = 0;
                t2 = tot - cnt[from] - cnt[to] + n0 + x->ns;
                over = tot > MAX_INSTR ? tot - MAX_INSTR : 0; over2 = t2 > MAX_INSTR ? t2 - MAX_INSTR : 0;
                d = c0 + c1 - own[from] - own[to] + 20000.0 * (over2 - over);
                if (d < best) { best = d; bt = to; bc0 = c0; bc1 = c1; b0 = n0; b1 = x->ns; }
            }
            if (bt < 0) { set[from][ch] = 1; continue; }
            set[bt][ch] = 1; own[from] = bc0; own[bt] = bc1; cnt[from] = b0; cnt[bt] = b1; moved = 1;
        }
        if (!moved) break;
    }
    for (i = 0; i < n; i++) {             /* channel 4 is lent to the effects: the column that comes back soonest after one */
        int lost = 0, e;
        double g = 0;
        uint32_t pt = 0;
        for (k = 0; k < x->nch; k++) x->col[k] = set[i][k] ? 0 : V2C_OUT;
        if (!make_events(x, &lost)) continue;
        for (e = 0; e <= x->ne; e++) { double d = ((e < x->ne ? x->ev[e].t : x->len) - pt) / 44100.0; g += d * d; if (e < x->ne) pt = x->ev[e].t; }
        if (g < bg) { bg = g; last = i; }
    }
    for (i = 0; i < n; i++) {
        int col = i == last ? 3 : at++;
        for (k = 0; k < x->nch; k++) if (set[i][k]) c->col[k] = (uint8_t)col;
    }
    ok = n > 0;
done:
    cx_free(x);
    if (!src) v2s_notes_free(&q);
    return ok;
}

static int propose_view(const VgmFile *v, const V2SOptions *o, V2SReport *r, V2COptions *c)
{
    return propose(v, NULL, o, r, c);
}

int v2s_compact_propose(const VgmFile *v, const V2SOptions *o, V2SReport *r, V2COptions *c)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = propose_view(w, o, r, c);
    vgm_opl_view_free(w, &opl);
    return ok;
}

int v2s_compact_propose_src(const V2CSource *src, const V2SOptions *o, V2SReport *r, V2COptions *c)
{
    return propose(NULL, src, o, r, c);
}

static int compact(const VgmFile *v, const V2CSource *src, const V2SOptions *o, const V2COptions *c, Song *song, V2SReport *r, V2CReport *cr)
{
    V2SNotes q;
    Cx *x;
    int i, k, ok = 0, left = 0;
    char rep[2048];
    memset(cr, 0, sizeof *cr);
    if (src) q = src->notes;
    else if (!v2s_notes(v, o, r, &q)) return 0;
    x = (Cx *)calloc(1, sizeof *x);
    if (!x) { if (!src) v2s_notes_free(&q); return 0; }
    x->keep = 3.5; x->src = src; x->title = src ? src->title : v->title; x->author = src ? src->author : v->author;
    x->o = o; x->c = c; x->nc = c->ncol > 4 ? c->ncol < V2C_COLS ? c->ncol : V2C_COLS : 4; x->nch = r->nchan; x->len = q.end; x->percent = -1;
    set_loop(x, v);
    for (i = 0; i < x->nch; i++) { x->col[i] = c->col[i] < x->nc && r->chan[i].notes ? c->col[i] : V2C_OUT; r->chan[i].track = -1; }
    snprintf(r->msg, sizeof r->msg, "Out of memory");
    report(x, 2);
    if (!sinc_init()) goto done;
    if (!make_notes(x, &q)) { snprintf(r->msg, sizeof r->msg, "No notes in the chosen channels"); goto done; }
    if (src ? !source_stems(x) : !make_stems(x, v, r)) goto done;
    if (!c->keep_order && x->nc == 4) arrange(x);
    for (i = 0; i < x->nch; i++) if (x->col[i] != V2C_OUT) { double l = level(x, i, 0, x->len); r->chan[i].track = x->col[i]; if (l > x->ref) x->ref = l; }
    x->ref += 1e-9;
    choose_row(x, q.row, o->row_samples != 0);
    if (!make_events(x, &left) || !make_sounds(x, 1)) goto done;
    if (x->ns > MAX_INSTR) { snprintf(r->msg, sizeof r->msg, "Too many different chords (%d, %d at most): leave a channel out, or share them out in another way", x->ns, MAX_INSTR); goto done; }
    for (k = 0; k < NLIM; k++) {
        uint8_t *d = NULL;
        uint32_t size = 0;
        x->keep = k < 3 ? 3.5 : k < 6 ? 2.0 : 1.2;
        if (c->keep_ms > 0) x->keep = c->keep_ms / 1000.0;
        Lim tl = lims[k];
        /* a source with no size limit: its sounds at 24 kHz. At the usual 12 kHz Paula's images, from 6 kHz up, were
         * the brightest thing over a chip that has nothing there */
        if (src && c->max_bytes <= 0) tl.fmin = tl.fmax = tl.fmix = SRC_RATE;
        if (c->rate > 0) tl.fmin = tl.fmax = tl.fmix = c->rate;
        if (c->attack_ms > 0) {           /* the attack kept before the loop: a single note's, the mixes' with it */
            tl.att1 = c->attack_ms / 1000.0; tl.attn = tl.att1 * .55; tl.amax = tl.att1 * .8;
            if (tl.lmin > tl.att1 * .2) tl.lmin = tl.att1 * .2;
        }
        for (i = 0; i < x->ns; i++) { if (!make_sample(x, &x->snd[i], &tl)) goto done; report(x, 50 + 40 * (i + 1) / x->ns); }
        if (!make_levels(x)) goto done;
        if (!write_song(x, song)) { snprintf(r->msg, sizeof r->msg, "The song does not fit in a module"); goto done; }
        if (!bake_project(song, &d, &size, rep, sizeof rep)) { snprintf(r->msg, sizeof r->msg, "ILBK: %.200s", rep); goto done; }
        free(d);
        cr->size = size; cr->step = k; cr->fits = c->max_bytes <= 0 || (long)size <= c->max_bytes;
        if (cr->fits) break;
    }
    for (i = 0; i < x->nn; i++) cr->notes += !x->n[i].leg;
    cr->lost = left; cr->sounds = x->ns;
    cr->row = x->row; cr->s0 = x->s0; cr->gain = x->gain;
    for (i = 0; i < x->ns; i++) cr->mixes += x->ev[x->snd[i].ex].nv > 1;
    r->bpm = song->bpm + song->bpm_frac / 100.0; r->tpl = x->tpl; r->rows = x->rows; r->instruments = x->ns; r->row_samples = (uint32_t)iround(x->row);
    snprintf(r->msg, sizeof r->msg, "%d notes%s, %d sounds (%d chords), ILBK %u bytes%s", cr->notes, left ? " (some lost)" : "", cr->sounds, cr->mixes, (unsigned)cr->size, cr->fits ? "" : ": over the limit");
    report(x, 100);
    ok = 1;
done:
    cx_free(x);
    if (!src) v2s_notes_free(&q);
    return ok;
}

static int compact_view(const VgmFile *v, const V2SOptions *o, const V2COptions *c, Song *song, V2SReport *r, V2CReport *cr)
{
    return compact(v, NULL, o, c, song, r, cr);
}

int v2s_compact(const VgmFile *v, const V2SOptions *o, const V2COptions *c, Song *song, V2SReport *r, V2CReport *cr)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = compact_view(w, o, c, song, r, cr);
    vgm_opl_view_free(w, &opl);
    return ok;
}

int v2s_compact_src(const V2CSource *src, const V2SOptions *o, const V2COptions *c, Song *song, V2SReport *r, V2CReport *cr)
{
    return compact(NULL, src, o, c, song, r, cr);
}

void v2s_compact_label(const V2SReport *r, const V2COptions *c, int i, char *buf, int n)
{
    char db[12] = "";
    if (c->db[i]) snprintf(db, sizeof db, "%+d dB", c->db[i]);
    snprintf(buf, (size_t)n, "[%c] %-18s %5d notes  %-6s %s", c->col[i] < V2C_COLS ? '1' + c->col[i] : ' ', r->chan[i].name, r->chan[i].notes, db, c->whole[i] ? "whole" : "");
}
