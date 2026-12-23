/*
 * IlaMED - ILST (.ilastream) writer: a song already mixed into two channels at a Paula rate, 8 bits or 4 (fmt_stream.h,
 * the format in player/ils.h). The method comes from the port of Chequered Flag (docs/STREAM_DA_MAME.md), where Griffon
 * approved it by ear (21 and 22-12-2026): resampled with a band limit, the loop's end faded into what comes before its
 * start, stretched to the 8 bits by its peak, the loop brought to whole blocks of 16, then 3 predictors x 16 steps for each
 * block, the best kept. License: GPL-2.0-or-later
 */
#include "fmt_stream.h"
#include "resample.h"
#include "player.h"
#include "mixer.h"
#include "ila_math.h"
#include "../player/ils.h"
#include "vgm/vgmplay.h"
#include "spc/spc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAULA_PAL  3546895.0
#define FADE       200                 /* samples of the loop's end faded into the ones before its start */
#define CB4        910                 /* blocks of a piece: 4 bits 16380 bytes, 8 bits 16384 */
#define CB8        512

static const int STEP[16] = { 1, 2, 3, 4, 5, 6, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40 };

static double even(double x)           /* to the nearest whole number, halves to the even one */
{
    double f = ila_floor(x), d = x - f;
    if (d > 0.5 || (d == 0.5 && ila_floor(f / 2) * 2 != f)) f += 1;
    return f;
}

static int clamp8(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }

static int rdiv(int num, int den)      /* num / den (den > 0) to the nearest, halves to the even one */
{
    int q = num >= 0 ? num / den : -((-num + den - 1) / den), r = num - q * den;
    if (2 * r > den || (2 * r == den && (q & 1))) q++;
    return q;
}

/* one side: n samples (a multiple of 16) -> 9 bytes a block; the decoder's state at block lb */
static void encode4(const int8_t *x, uint32_t n, uint32_t lb, uint8_t *out, int16_t *lp, int16_t *lv)
{
    int p = 0, v = 0;
    uint32_t b;
    *lp = *lv = 0;
    for (b = 0; b < n / 16; b++) {
        const int8_t *blk = x + 16 * b;
        long best = -1;
        int bh = 0, bq[16], bp = 0, bv = 0, f, si, k;
        if (b == lb) { *lp = (int16_t)p; *lv = (int16_t)v; }
        for (f = 0; f < 3; f++)
            for (si = 0; si < 16; si++) {
                int s = STEP[si], pp = p, vv = v, qs[16];
                long e = 0;
                for (k = 0; k < 16; k++) {
                    int pr = f == 0 ? pp : f == 1 ? pp + vv : pp + (vv >> 1), q, y;
                    q = rdiv(blk[k] - pr, s);
                    if (q > 7) q = 7;
                    if (q < -8) q = -8;
                    y = pr + q * s;
                    while (y > 127) { q--; y -= s; }
                    while (y < -128) { q++; y += s; }
                    if (q < -8 || q > 7) { e = -1; break; }     /* a prediction this far out cannot be brought back: not this one
                                                                   (filter 0 always can) */
                    vv = y - pp; pp = y; qs[k] = q & 15;
                    e += (long)(blk[k] - y) * (blk[k] - y);
                    if (best >= 0 && e >= best) break;
                }
                if (k == 16 && e >= 0 && (best < 0 || e < best)) { best = e; bh = f << 4 | si; memcpy(bq, qs, sizeof bq); bp = pp; bv = vv; }
            }
        out[9 * b] = (uint8_t)bh;
        for (k = 0; k < 8; k++) out[9 * b + 1 + k] = (uint8_t)(bq[2 * k] << 4 | bq[2 * k + 1]);
        p = bp; v = bv;
    }
}

/* blocks of one side as the player decodes them; p, v carried. 0 = a sample out of 8 bits (the player does not clamp) */
static int decode4(const uint8_t *z, uint32_t blocks, int8_t *out, int *pp, int *pv)
{
    int p = *pp, v = *pv, ok = 1;
    uint32_t b;
    for (b = 0; b < blocks; b++, z += 9) {
        int f = z[0] >> 4, st = STEP[z[0] & 15], k;
        for (k = 0; k < 16; k++) {
            int q = k & 1 ? z[1 + k / 2] & 15 : z[1 + k / 2] >> 4;
            q = (q > 7 ? q - 16 : q) * st;
            v = f == 0 ? q : f == 1 ? v + q : (v >> 1) + q;
            p += v;
            if (p < -128 || p > 127) ok = 0;
            *out++ = (int8_t)p;
        }
    }
    *pp = p; *pv = v;
    return ok;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static double snr(const int8_t *a, const int8_t *b, uint32_t n)
{
    double s = 0, e = 0;
    uint32_t i;
    for (i = 0; i < n; i++) { s += (double)a[i] * a[i]; e += (double)(a[i] - b[i]) * (a[i] - b[i]); }
    if (e <= 0) return 99;
    if (s <= 0) return 0;
    return 10 * ila_log2(s / e) * 0.30102999566398120;
}

/* ---- progress -------------------------------------------------------------------------------------------------- */
static int (*prog_cb)(void *ud, int percent);
static void *prog_ud;
static int prog_last, prog_stop;

void stream_progress(int (*cb)(void *ud, int percent), void *ud) { prog_cb = cb; prog_ud = ud; prog_last = -1; prog_stop = 0; }

/* percent done; 0 once stopped. Calls cb only when the number moves */
static int step(int percent)
{
    if (prog_stop) return 0;
    if (!prog_cb || percent == prog_last) return 1;
    prog_last = percent;
    if (!prog_cb(prog_ud, percent)) prog_stop = 1;
    return !prog_stop;
}

/* a VGM through its chips into buf, the progress going from lo to hi; 0 = stopped */
static int render_vgm(VgmPlayer *p, int16_t *buf, uint32_t frames, int lo, int hi)
{
    uint32_t pos = 0;
    while (pos < frames) {
        uint32_t k = frames - pos < 22050 ? frames - pos : 22050;
        vgmplay_render(p, buf + 2 * pos, k);
        pos += k;
        if (!step(lo + (int)((uint64_t)(hi - lo) * pos / frames))) return 0;
    }
    return 1;
}

/* the stream's own work, after a render: 75..100 */
int stream_make(const int16_t *lr, uint32_t frames, uint32_t rate, int64_t loop, int bits4,
                uint8_t **out, uint32_t *size, StreamReport *rep)
{
    const double r = PAULA_PAL / STREAM_PER_PAL;
    uint64_t step16 = (uint64_t)(rate / r * 65536.0 + 0.5);
    uint32_t n = (uint32_t)((double)frames * r / rate + 0.5), s = 0, n2, s2 = 0, i, c, nb, lb, cb, np, a, body, hb, pos;
    int16_t *in = NULL, *y[2] = { NULL, NULL };
    int8_t *q[2] = { NULL, NULL };
    uint8_t *enc[2] = { NULL, NULL }, *f = NULL;
    int16_t st[4] = { 0, 0, 0, 0 };
    int pk = 0, ok = 0;
    uint32_t bpb = bits4 ? 9 : 16;
    memset(rep, 0, sizeof *rep);
    *out = NULL; *size = 0;
    if (loop >= (int64_t)frames) loop = -1;
    if (n < 32 || !step16) return 0;
    in = (int16_t *)malloc((size_t)frames * 2);
    for (c = 0; c < 2; c++) y[c] = (int16_t *)malloc((size_t)n * 2);
    if (!in || !y[0] || !y[1]) goto done;
    for (c = 0; c < 2; c++) {                                /* each side at the Paula rate; the filter runs on into the loop */
        for (i = 0; i < frames; i++) in[i] = lr[2 * i + c];
        if (!ila_downsample(in, frames, loop >= 0 ? (uint32_t)loop : 0, loop >= 0 ? frames - (uint32_t)loop : 0, step16, y[c], n)) goto done;
        if (!step(c ? 88 : 82)) goto done;
    }
    free(in); in = NULL;
    if (loop >= 0) {
        s = (uint32_t)((double)loop * r / rate + 0.5);
        if (s + 16 > n) loop = -1;
    }
    if (loop >= 0) {                                         /* the end runs into what comes before the loop's start */
        uint32_t m = s < FADE ? s : FADE;
        for (c = 0; c < 2 && m > 1; c++)
            for (i = 0; i < m; i++) {
                double w = (double)i / (m - 1);
                y[c][n - m + i] = (int16_t)even(y[c][n - m + i] * (1 - w) + y[c][s - m + i] * w);
            }
    }
    for (c = 0; c < 2; c++) for (i = 0; i < n; i++) { int v = y[c][i] < 0 ? -y[c][i] : y[c][i]; if (v > pk) pk = v; }
    if (!pk) goto done;                                      /* silence */
    if (loop >= 0) {                                         /* loop start and length to whole blocks: one period stretched */
        uint32_t P = n - s, L;
        s2 = s / 16 * 16;
        L = (uint32_t)even((double)P / 16) * 16;
        if (L < 16) L = 16;
        n2 = s2 + L;
    } else n2 = (n + 15) / 16 * 16;
    for (c = 0; c < 2; c++) {
        int8_t *t = (int8_t *)calloc(n2 + 16, 1);
        if (!t) goto done;
        q[c] = t;
        for (i = 0; i < n; i++) t[i] = (int8_t)clamp8((int)even(y[c][i] * 127.0 / pk));
        if (loop >= 0) {
            uint32_t P = n - s, L = n2 - s2;
            int8_t *z = (int8_t *)malloc(P + 2), *b = (int8_t *)malloc(L);
            if (!z || !b) { free(z); free(b); goto done; }
            for (i = 0; i <= P; i++) z[i] = t[s2 + i < n ? s2 + i : s + (s2 + i - n)];   /* just before s; past the end, s on */
            for (i = 0; i < L; i++) {
                double x = (double)i * P / L, fr;
                uint32_t k = (uint32_t)x;
                fr = x - k;
                b[i] = (int8_t)clamp8((int)even(z[k] * (1 - fr) + z[k + 1] * fr));
            }
            memcpy(t + s2, b, L);
            free(z); free(b);
        }
        for (i = loop >= 0 ? n2 : n; i < n2; i++) t[i] = 0;
    }
    free(y[0]); free(y[1]); y[0] = y[1] = NULL;
    nb = n2 / 16;
    lb = loop >= 0 ? s2 / 16 : nb;
    for (c = 0; c < 2; c++) {
        enc[c] = (uint8_t *)malloc((size_t)nb * bpb);
        if (!enc[c]) goto done;
        if (bits4) {
            int8_t *d = (int8_t *)malloc(n2);
            int p = 0, v = 0;
            if (!d) goto done;
            encode4(q[c], n2, lb, enc[c], &st[2 * c], &st[2 * c + 1]);
            decode4(enc[c], nb, d, &p, &v);
            if (c) rep->snr_r = snr(q[c], d, n2); else rep->snr_l = snr(q[c], d, n2);
            free(d);
        } else memcpy(enc[c], q[c], n2);
        if (!step(c ? 100 : 94)) goto done;
    }
    /* the pieces: the intro's end at the loop's start */
    cb = bits4 ? CB4 : CB8;
    np = (lb + cb - 1) / cb + (nb - lb + cb - 1) / cb;
    hb = ILS_HEAD + 12 * np;
    hb = (hb + 3) & ~3u;
    body = nb * bpb * 2;
    f = (uint8_t *)calloc(hb + body, 1);
    if (!f) goto done;
    put32(f, ILS_MAGIC); put16(f + 4, 1); put16(f + 6, bits4 ? ILS_F_4BIT : 0);
    put16(f + 8, STREAM_PER_PAL); put16(f + 10, STREAM_PER_NTSC);
    put32(f + 12, n2); put32(f + 16, loop >= 0 ? s2 : 0xFFFFFFFFu); put32(f + 20, (uint32_t)pk * 2);
    for (i = 0; i < 4; i++) put16(f + 24 + 2 * i, (uint16_t)st[i]);
    put16(f + 32, np); put16(f + 34, loop >= 0 ? (lb + cb - 1) / cb : 0xFFFF);
    put32(f + 36, hb); put32(f + 40, body);
    pos = 0; a = 0; i = 0;
    {
        uint32_t big = 0, part;
        for (part = 0; part < 2; part++) {
            uint32_t from = part ? lb : 0, to = part ? nb : lb;
            for (a = from; a < to; a += cb) {
                uint32_t k = to - a < cb ? to - a : cb;
                uint8_t *t = f + ILS_HEAD + 12 * i++;
                put32(t, pos); put32(t + 4, a); put16(t + 8, k);
                memcpy(f + hb + pos, enc[0] + a * bpb, k * bpb);
                memcpy(f + hb + pos + k * bpb, enc[1] + a * bpb, k * bpb);
                pos += 2 * k * bpb;
                if (2 * k * bpb > big) big = 2 * k * bpb;
            }
        }
        put32(f + 44, big);
        rep->slot = big;
    }
    rep->bits4 = bits4;
    rep->samples = n2;
    rep->loop = loop >= 0 ? s2 : 0xFFFFFFFFu;
    rep->bytes = hb + body;
    rep->pieces = np;
    rep->peak = (uint32_t)pk * 2;
    *out = f; *size = hb + body; f = NULL;
    ok = 1;
done:
    free(in); free(y[0]); free(y[1]); free(q[0]); free(q[1]); free(enc[0]); free(enc[1]); free(f);
    return ok;
}

int stream_decode(const uint8_t *f, uint32_t n, int8_t **l, int8_t **r, uint32_t *samples)
{
    uint32_t ns, np, hb, i, bpb;
    int bits4, lp = 0, lv = 0, rp = 0, rv = 0;
    int32_t loop;
    *l = *r = NULL;
    if (n < ILS_HEAD || get32(f) != ILS_MAGIC || get16(f + 4) != 1) return 0;
    bits4 = get16(f + 6) & ILS_F_4BIT;
    bpb = bits4 ? 9 : 16;
    ns = get32(f + 12); loop = (int32_t)get32(f + 16); np = get16(f + 32); hb = get32(f + 36);
    if (ns % 16 || (loop >= 0 && ((uint32_t)loop >= ns || loop % 16)) || ILS_HEAD + 12 * np > n || hb + get32(f + 40) > n) return 0;
    *l = (int8_t *)malloc(ns ? ns : 1); *r = (int8_t *)malloc(ns ? ns : 1);
    if (!*l || !*r) { free(*l); free(*r); *l = *r = NULL; return 0; }
    for (i = 0; i < np; i++) {
        const uint8_t *t = f + ILS_HEAD + 12 * i, *d = f + hb + get32(t);
        uint32_t a = get32(t + 4), k = get16(t + 8);
        if ((a + k) * 16 > ns || d + 2 * k * bpb > f + n) goto bad;
        if (loop >= 0 && a * 16 == (uint32_t)loop &&                 /* the state written for the loop is the one met there */
            (lp != (int16_t)get16(f + 24) || lv != (int16_t)get16(f + 26) || rp != (int16_t)get16(f + 28) || rv != (int16_t)get16(f + 30))) goto bad;
        if (bits4) {
            if (!decode4(d, k, *l + a * 16, &lp, &lv) || !decode4(d + k * 9, k, *r + a * 16, &rp, &rv)) goto bad;
        } else { memcpy(*l + a * 16, d, k * 16); memcpy(*r + a * 16, d + k * 16, k * 16); }
    }
    *samples = ns;
    return 1;
bad:
    free(*l); free(*r); *l = *r = NULL;
    return 0;
}

/* v with dec decimals (0..3) into b, with whole numbers only: FamiOS' snprintf has no %f */
static const char *fx(char *b, double v, int dec)
{
    static const char *const pad[4] = { "", "", "0", "00" };
    static const unsigned long ten[4] = { 1, 10, 100, 1000 };
    double m = (v < 0 ? -v : v) * ten[dec] + 0.5;
    unsigned long n = m < 4e9 ? (unsigned long)m : 4000000000ul, f = n % ten[dec];
    const char *z = f >= 100 ? "" : f >= 10 ? (dec == 3 ? "0" : "") : pad[dec];
    if (dec) snprintf(b, 24, "%s%lu.%s%lu", v < 0 && n ? "-" : "", n / ten[dec], z, f);
    else snprintf(b, 24, "%s%lu", v < 0 && n ? "-" : "", n);
    return b;
}

void stream_report_text(const StreamReport *r, char *out, int len)
{
    const double rate = PAULA_PAL / STREAM_PER_PAL;
    char a[24], b[24];
    int o = snprintf(out, len, "%s, %s s, %u KB in %u pieces of %u bytes at most\n",
                     r->bits4 ? "4 bits" : "8 bits", fx(a, r->samples / rate, 1), (unsigned)((r->bytes + 1023) / 1024), (unsigned)r->pieces, (unsigned)r->slot);
    if (o < 0 || o >= len) return;
    if (r->loop != 0xFFFFFFFFu) o += snprintf(out + o, len - o, "Loop from %s s\n", fx(a, r->loop / rate, 2));
    else o += snprintf(out + o, len - o, "Played once (no loop)\n");
    if (o < len && r->bits4) o += snprintf(out + o, len - o, "4 bits against 8: %s / %s dB (left / right)\n", fx(a, r->snr_l, 1), fx(b, r->snr_r, 1));
    if (o < len) o += snprintf(out + o, len - o, "Peak %s: Paula volume %d gives the level of the source\n",
                               fx(a, r->peak / 65536.0, 3), (int)(64.0 * r->peak / 65536 + 0.5));
    if (o < len && r->note[0]) snprintf(out + o, len - o, "%s\n", r->note);
}

/* ---- a song: where it ends and where it goes back to --------------------------------------------------------------- */
typedef struct {
    Player  *p;
    uint64_t base;
    uint32_t *log, nlog, cap;          /* seq << 16 | row, frame: each row as it starts */
    int      prev, prev_row, found;
    uint64_t from, end;
} Watch;

static void watch_tick(void *ud, int tick, int row)
{
    Watch *w = (Watch *)ud;
    uint64_t at = w->base + w->p->render_pos;
    int seq = w->p->seq_pos;
    uint32_t key = (uint32_t)seq << 16 | (uint16_t)row, i;
    if (tick || w->found) return;
    /* back in the sequence (the end of the song or a jump back), or the same entry again from its first row (a song of one
     * entry starting over; a loop inside a block goes to a later row, or comes back to row 0 from the middle of it) */
    if (w->nlog && (seq < w->prev || (seq == w->prev && row == 0 && w->prev_row > 0)))
        for (i = 0; i < w->nlog; i++)
            if (w->log[2 * i] == key) { w->found = 1; w->from = w->log[2 * i + 1]; w->end = at; return; }
    w->prev = seq;
    w->prev_row = row;
    if (w->nlog == w->cap) {
        uint32_t *t = (uint32_t *)realloc(w->log, (size_t)(w->cap ? 2 * w->cap : 4096) * 8);
        if (!t) return;
        w->log = t; w->cap = w->cap ? 2 * w->cap : 4096;
    }
    w->log[2 * w->nlog] = key; w->log[2 * w->nlog + 1] = (uint32_t)at; w->nlog++;
}

/* the current song by the editor's player at 44100 Hz, to where it goes back (the loop's start in *loop) or stops (its
 * notes ringing on), STREAM_MAX_SEC at most. -> malloc'd stereo, NULL = out of memory or nothing */
static int16_t *render_song(Song *s, uint32_t *frames, int64_t *loop, char *note, int nlen)
{
    const uint32_t rate = 44100, max = STREAM_MAX_SEC * rate, CH = 256, GROW = 30 * 44100;
    Mixer m;
    Player p;
    Watch w;
    int16_t *pcm = NULL;
    uint32_t pos = 0, quiet = 0, cap = 0;
    int i, stopped = 0;
    memset(&w, 0, sizeof w);
    *frames = 0; *loop = -1;
    for (i = 1; i <= MAX_INSTR; i++) if (s->instr[i].type == INST_CHIP) instr_render_chip(&s->instr[i], rate, 0);
    mixer_init(&m, rate, 1024);
    player_init(&p, s, &m);
    w.p = &p;
    p.tick_hook = watch_tick;
    p.tick_ud = &w;
    player_start(&p, PLAY_SONG, 0, 0, 0);
    while (pos < max) {
        uint32_t k = max - pos < CH ? max - pos : CH, j;
        if (pos + k > cap) {                                 /* 30 s more at a time: only what the song takes */
            int16_t *t = (int16_t *)realloc(pcm, (size_t)(cap + GROW) * 4);
            if (!t) { free(pcm); pcm = NULL; break; }
            pcm = t; cap += GROW;
        }
        w.base = pos;
        player_render(&p, pcm + 2 * pos, k);
        if (w.found) { pos = (uint32_t)w.end; break; }
        if (p.mode == PLAY_STOP) {                           /* stopped (FFE): the notes ring on, up to 0.25 s of quiet or 3 s */
            int loud = 0;
            for (j = 0; j < 2 * k; j++) if (pcm[2 * pos + j] > 64 || pcm[2 * pos + j] < -64) loud = 1;
            stopped = 1;
            quiet = loud ? quiet : quiet + k;
            pos += k;
            if (quiet >= rate / 4 || pos >= (uint32_t)w.end + 3 * rate) break;
            continue;
        }
        pos += k;
        w.end = pos;
    }
    player_stop(&p);
    mixer_free(&m);
    free(w.log);
    if (!pcm) return NULL;
    if (w.found && w.end <= w.from) w.found = 0;
    if (w.found) {
        char a[24], b[24];
        snprintf(note, nlen, "The song goes back to %s s at %s s", fx(a, w.from / 44100.0, 2), fx(b, w.end / 44100.0, 2));
    }
    else if (stopped) snprintf(note, nlen, "The song stops: played once");
    else snprintf(note, nlen, "The song neither ends nor goes back within %d s: cut there, played once", STREAM_MAX_SEC);
    *frames = pos;
    *loop = w.found ? (int64_t)w.from : -1;
    return pcm;
}

int stream_from_song(Song *s, int bits4, uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen)
{
    uint32_t frames;
    int64_t loop;
    char note[200];
    int16_t *pcm = render_song(s, &frames, &loop, note, sizeof note);
    int ok;
    *out = NULL; *size = 0;
    if (!pcm) { snprintf(err, elen, "out of memory"); return 0; }
    ok = stream_make(pcm, frames, 44100, loop, bits4, out, size, rep);
    if (ok) snprintf(rep->note, sizeof rep->note, "%s", note);
    else snprintf(err, elen, "%s", frames ? "out of memory, or the song is silent" : "the song is empty");
    free(pcm);
    return ok;
}

/* ---- WAV files: what the song or the VGM sounds like, 16 bits stereo at 44100 Hz ----------------------------------- */
static int wav_bytes(const int16_t *lr, uint32_t frames, uint8_t **out, uint32_t *size)
{
    uint32_t n = 44 + frames * 4, i;
    uint8_t *w = (uint8_t *)malloc(n);
    static const uint8_t fmt[16] = { 1, 0, 2, 0, 0x44, 0xAC, 0, 0, 0x10, 0xB1, 2, 0, 4, 0, 16, 0 };   /* PCM, 2 channels, 44100 Hz */
    if (!w) return 0;
    memcpy(w, "RIFF", 4); w[4] = (uint8_t)(n - 8); w[5] = (uint8_t)((n - 8) >> 8); w[6] = (uint8_t)((n - 8) >> 16); w[7] = (uint8_t)((n - 8) >> 24);
    memcpy(w + 8, "WAVEfmt ", 8); w[16] = 16; w[17] = w[18] = w[19] = 0; memcpy(w + 20, fmt, 16);
    memcpy(w + 36, "data", 4); w[40] = (uint8_t)(n - 44); w[41] = (uint8_t)((n - 44) >> 8); w[42] = (uint8_t)((n - 44) >> 16); w[43] = (uint8_t)((n - 44) >> 24);
    for (i = 0; i < 2 * frames; i++) { w[44 + 2 * i] = (uint8_t)lr[i]; w[45 + 2 * i] = (uint8_t)((uint16_t)lr[i] >> 8); }
    *out = w; *size = n;
    return 1;
}

int wav_from_song(Song *s, uint8_t **out, uint32_t *size, char *note, int nlen, char *err, int elen)
{
    uint32_t frames;
    int64_t loop;
    int16_t *pcm = render_song(s, &frames, &loop, note, nlen);
    int ok;
    *out = NULL; *size = 0;
    if (!pcm) { snprintf(err, elen, "out of memory"); return 0; }
    ok = frames && wav_bytes(pcm, frames, out, size);
    if (!ok) snprintf(err, elen, "%s", frames ? "out of memory" : "the song is empty");
    free(pcm);
    return ok;
}

int wav_from_vgm(const void *vgm, uint8_t **out, uint32_t *size, char *note, int nlen, char *err, int elen)
{
    const VgmFile *v = (const VgmFile *)vgm;
    VgmPlayer p;
    uint32_t frames = v->total_samples > STREAM_MAX_SEC * 44100u ? STREAM_MAX_SEC * 44100u : v->total_samples;
    int16_t *buf;
    int ok;
    *out = NULL; *size = 0;
    if (!frames) { snprintf(err, elen, "the VGM is empty"); return 0; }
    buf = (int16_t *)malloc((size_t)frames * 4);
    if (!buf) { snprintf(err, elen, "out of memory"); return 0; }
    if (!vgmplay_open(&p, v, 44100)) { snprintf(err, elen, "no player for these chips"); free(buf); return 0; }
    vgmplay_start(&p, 0, 0);
    ok = render_vgm(&p, buf, frames, 0, 100);
    vgmplay_close(&p);
    if (!ok) { snprintf(err, elen, "stopped"); free(buf); return 0; }
    ok = wav_bytes(buf, frames, out, size);
    if (!ok) snprintf(err, elen, "out of memory");
    else { char a[24]; snprintf(note, nlen, "%s s, the VGM once to its end", fx(a, frames / 44100.0, 1)); }
    free(buf);
    return ok;
}

/* ---- a WAV --------------------------------------------------------------------------------------------------------- */
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int stream_from_wav(const uint8_t *d, uint32_t n, double start, double loop, double end, int bits4,
                    uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen)
{
    uint32_t o = 12, rate = 0, ch = 0, bits = 0, fmt = 0, frames, a, b, i;
    const uint8_t *pcm = NULL;
    int16_t *lr;
    int64_t lf = -1;
    int ok;
    *out = NULL; *size = 0;
    if (n < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) { snprintf(err, elen, "not a WAV file"); return 0; }
    while (o + 8 <= n) {
        uint32_t len = le32(d + o + 4);
        if (!memcmp(d + o, "fmt ", 4) && len >= 16 && o + 24 <= n) {
            fmt = le16(d + o + 8); ch = le16(d + o + 10); rate = le32(d + o + 12); bits = le16(d + o + 22);
        } else if (!memcmp(d + o, "data", 4)) {
            pcm = d + o + 8;
            if (len > n - o - 8) len = n - o - 8;
            frames = ch ? len / (2 * ch) : 0;
            break;
        }
        o += 8 + len + (len & 1);
    }
    if (!pcm || !rate || (fmt != 1 && fmt != 0xFFFE) || bits != 16 || ch < 1 || ch > 2) {
        snprintf(err, elen, "only 16-bit PCM WAV files, mono or stereo");
        return 0;
    }
    a = start > 0 ? (uint32_t)(start * rate + 0.5) : 0;
    b = end > 0 ? (uint32_t)(end * rate + 0.5) : frames;
    if (b > frames) b = frames;
    if (a + rate / 10 > b) { snprintf(err, elen, "nothing between start and end"); return 0; }
    if (loop >= 0) {
        int64_t l = (int64_t)(loop * rate + 0.5);
        if (l < a || l >= b) { snprintf(err, elen, "the loop is not between start and end"); return 0; }
        lf = l - a;
    }
    lr = (int16_t *)malloc((size_t)(b - a) * 4);
    if (!lr) { snprintf(err, elen, "out of memory"); return 0; }
    for (i = a; i < b; i++) {
        const uint8_t *s = pcm + (size_t)i * 2 * ch;
        lr[2 * (i - a)] = (int16_t)le16(s);
        lr[2 * (i - a) + 1] = (int16_t)le16(s + 2 * (ch - 1));
    }
    ok = stream_make(lr, b - a, rate, lf, bits4, out, size, rep);
    if (!ok) snprintf(err, elen, "out of memory, or the sound is silent");
    else { char x[24], y[24]; snprintf(rep->note, sizeof rep->note, "From %s to %s s of the WAV (%u Hz)", fx(x, a / (double)rate, 3), fx(y, b / (double)rate, 3), (unsigned)rate); }
    free(lr);
    return ok;
}

/* ---- a VGM, an SPC ------------------------------------------------------------------------------------------------- */
int stream_from_vgm(const void *vgm, int bits4, uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen)
{
    const VgmFile *v = (const VgmFile *)vgm;
    VgmPlayer p;
    uint32_t frames = v->total_samples;
    int16_t *buf;
    int ok = 0;
    *out = NULL; *size = 0;
    if (!frames) { snprintf(err, elen, "the VGM is empty"); return 0; }
    if (frames > STREAM_MAX_SEC * 44100u) frames = STREAM_MAX_SEC * 44100u;
    buf = (int16_t *)malloc((size_t)frames * 4);
    if (!buf) { snprintf(err, elen, "out of memory"); return 0; }
    if (!vgmplay_open(&p, v, 44100)) { snprintf(err, elen, "no player for these chips"); free(buf); return 0; }
    vgmplay_start(&p, 0, 0);
    ok = render_vgm(&p, buf, frames, 0, 75);
    vgmplay_close(&p);
    if (!ok) { snprintf(err, elen, "stopped"); free(buf); return 0; }
    ok = stream_make(buf, frames, 44100, v->loop_samples && v->loop_samples < frames && frames == v->total_samples ? (int64_t)(frames - v->loop_samples) : -1,
                     bits4, out, size, rep);
    if (!ok) snprintf(err, elen, prog_stop ? "stopped" : "out of memory, or the VGM is silent");
    else if (v->loop_samples && frames == v->total_samples) { char x[24]; snprintf(rep->note, sizeof rep->note, "The VGM's loop, from %s s", fx(x, (frames - v->loop_samples) / 44100.0, 2)); }
    else snprintf(rep->note, sizeof rep->note, v->loop_samples ? "The VGM is cut at %d s: played once" : "The VGM has no loop: played once", STREAM_MAX_SEC);
    free(buf);
    return ok;
}

int stream_from_spc(const uint8_t *d, uint32_t n, int bits4, uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen)
{
    V2CSource src;
    V2SReport r;
    char msg[200];
    uint32_t end, loop, frames;
    int16_t *buf;
    int ok;
    *out = NULL; *size = 0;
    memset(&src, 0, sizeof src);
    if (!spc_compact_open(d, n, 0, &src, &r, msg, sizeof msg)) { snprintf(err, elen, "%s", msg); return 0; }
    end = src.notes.end;                                     /* 44.1 kHz frames */
    loop = src.loop;
    spc_compact_close(&src);
    frames = (uint32_t)((uint64_t)end * 32000 / 44100);
    if (!frames) { snprintf(err, elen, "the SPC plays nothing"); return 0; }
    buf = (int16_t *)malloc((size_t)frames * 4);
    if (!buf) { snprintf(err, elen, "out of memory"); return 0; }
    if (!spc_render(d, n, buf, frames, 0)) { snprintf(err, elen, "the SPC could not be played"); free(buf); return 0; }
    ok = stream_make(buf, frames, 32000, loop && loop < end ? (int64_t)((uint64_t)(end - loop) * 32000 / 44100) : -1, bits4, out, size, rep);
    if (!ok) snprintf(err, elen, "out of memory, or the SPC is silent");
    else snprintf(rep->note, sizeof rep->note, "%s", msg);
    free(buf);
    return ok;
}

/* ---- speech: one side at its own rate (ILS_F_MONO, version 2) -------------------------------------------------------- */
uint32_t stream_speech_period(uint32_t hz, int ntsc)
{
    uint32_t per;
    if (!hz) hz = STREAM_SPEECH_HZ;
    per = (uint32_t)(PAULA_PAL / hz + 0.5);
    if (per < 124) per = 124;
    if (per > 2000) per = 2000;
    return ntsc ? (uint32_t)(per * 3579545.0 / PAULA_PAL + 0.5) : per;
}

int stream_make_mono(const int16_t *x, uint32_t frames, uint32_t rate, uint32_t hz, uint32_t piece, int bits4,
                     uint8_t **out, uint32_t *size, StreamReport *rep)
{
    uint32_t per = stream_speech_period(hz, 0), bpb = bits4 ? 9 : 16, n, n2, nb, cb, np, hb, body, i, a, pos, big = 0;
    const double r = PAULA_PAL / per;
    uint64_t step16 = (uint64_t)(rate / r * 65536.0 + 0.5);
    int16_t *y = NULL, st0 = 0, st1 = 0;
    int8_t *q = NULL;
    uint8_t *enc = NULL, *f = NULL;
    int pk = 0, ok = 0;
    memset(rep, 0, sizeof *rep);
    *out = NULL; *size = 0;
    if (!piece) piece = STREAM_SPEECH_PIECE;
    if (piece > ILS_PIECE) piece = ILS_PIECE;
    if (piece < 512) piece = 512;
    n = (uint32_t)((double)frames * r / rate + 0.5);
    if (n < 32 || !step16 || !rate) return 0;
    y = (int16_t *)malloc((size_t)n * 2);
    if (!y || !ila_downsample(x, frames, 0, 0, step16, y, n)) goto done;
    for (i = 0; i < n; i++) { int v = y[i] < 0 ? -y[i] : y[i]; if (v > pk) pk = v; }
    if (!pk) goto done;                                      /* silence */
    n2 = (n + 15) / 16 * 16;
    nb = n2 / 16;
    q = (int8_t *)calloc(n2, 1);
    enc = (uint8_t *)malloc((size_t)nb * bpb);
    if (!q || !enc) goto done;
    for (i = 0; i < n; i++) q[i] = (int8_t)clamp8((int)even(y[i] * 127.0 / pk));
    if (bits4) {
        int8_t *d = (int8_t *)malloc(n2);
        int p = 0, v = 0;
        if (!d) goto done;
        encode4(q, n2, nb, enc, &st0, &st1);
        decode4(enc, nb, d, &p, &v);
        rep->snr_l = rep->snr_r = snr(q, d, n2);
        free(d);
    } else memcpy(enc, q, n2);
    cb = piece / bpb;
    np = (nb + cb - 1) / cb;
    hb = (ILS_HEAD + 12 * np + 3) & ~3u;
    body = nb * bpb;
    if (np > 0xFFFF) goto done;
    f = (uint8_t *)calloc(hb + body, 1);
    if (!f) goto done;
    put32(f, ILS_MAGIC); put16(f + 4, 2); put16(f + 6, ILS_F_MONO | (bits4 ? ILS_F_4BIT : 0));
    put16(f + 8, per); put16(f + 10, stream_speech_period(hz, 1));
    put32(f + 12, n2); put32(f + 16, 0xFFFFFFFFu); put32(f + 20, (uint32_t)pk * 2);
    put16(f + 32, np); put16(f + 34, 0xFFFF);
    put32(f + 36, hb); put32(f + 40, body);
    for (a = 0, pos = 0, i = 0; a < nb; a += cb, i++) {
        uint32_t k = nb - a < cb ? nb - a : cb;
        uint8_t *t = f + ILS_HEAD + 12 * i;
        put32(t, pos); put32(t + 4, a); put16(t + 8, k);
        memcpy(f + hb + pos, enc + a * bpb, k * bpb);
        pos += k * bpb;
        if (k * bpb > big) big = k * bpb;
    }
    put32(f + 44, big);
    rep->bits4 = bits4;
    rep->samples = n2;
    rep->loop = 0xFFFFFFFFu;
    rep->bytes = hb + body;
    rep->pieces = np;
    rep->slot = big;
    rep->peak = (uint32_t)pk * 2;
    *out = f; *size = hb + body; f = NULL;
    ok = 1;
done:
    free(y); free(q); free(enc); free(f);
    return ok;
}

int stream_speech_from_wav(const uint8_t *d, uint32_t n, uint32_t hz, uint32_t piece, int bits4,
                           uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen)
{
    uint32_t o = 12, rate = 0, ch = 0, bits = 0, fmt = 0, frames = 0, i;
    const uint8_t *pcm = NULL;
    int16_t *m;
    int ok;
    *out = NULL; *size = 0;
    if (n < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) { snprintf(err, elen, "not a WAV file"); return 0; }
    while (o + 8 <= n) {
        uint32_t len = le32(d + o + 4);
        if (!memcmp(d + o, "fmt ", 4) && len >= 16 && o + 24 <= n) {
            fmt = le16(d + o + 8); ch = le16(d + o + 10); rate = le32(d + o + 12); bits = le16(d + o + 22);
        } else if (!memcmp(d + o, "data", 4)) {
            pcm = d + o + 8;
            if (len > n - o - 8) len = n - o - 8;
            frames = ch ? len / (2 * ch) : 0;
            break;
        }
        o += 8 + len + (len & 1);
    }
    if (!pcm || !rate || (fmt != 1 && fmt != 0xFFFE) || bits != 16 || ch < 1 || ch > 2) {
        snprintf(err, elen, "only 16-bit PCM WAV files, mono or stereo");
        return 0;
    }
    m = (int16_t *)malloc((size_t)frames * 2 + 2);
    if (!m) { snprintf(err, elen, "out of memory"); return 0; }
    for (i = 0; i < frames; i++) {                          /* stereo: the two sides' mean */
        const uint8_t *s = pcm + (size_t)i * 2 * ch;
        m[i] = (int16_t)(((int)(int16_t)le16(s) + (int16_t)le16(s + 2 * (ch - 1))) >> 1);
    }
    ok = stream_make_mono(m, frames, rate, hz, piece, bits4, out, size, rep);
    if (!ok) snprintf(err, elen, "out of memory, too short, or silent");
    else snprintf(rep->note, sizeof rep->note, "From a WAV of %u Hz, %u channel%s", (unsigned)rate, (unsigned)ch, ch > 1 ? "s (mixed)" : "");
    free(m);
    return ok;
}

int stream_decode_mono(const uint8_t *f, uint32_t n, int8_t **m, uint32_t *samples)
{
    uint32_t ns, np, hb, i, bpb;
    int bits4, p = 0, v = 0;
    *m = NULL;
    if (n < ILS_HEAD || get32(f) != ILS_MAGIC || get16(f + 4) != 2 || !(get16(f + 6) & ILS_F_MONO)) return 0;
    bits4 = get16(f + 6) & ILS_F_4BIT;
    bpb = bits4 ? 9 : 16;
    ns = get32(f + 12); np = get16(f + 32); hb = get32(f + 36);
    if (ns % 16 || (int32_t)get32(f + 16) >= 0 || ILS_HEAD + 12 * np > n || hb + get32(f + 40) > n || !get16(f + 8)) return 0;
    *m = (int8_t *)malloc(ns ? ns : 1);
    if (!*m) return 0;
    for (i = 0; i < np; i++) {
        const uint8_t *t = f + ILS_HEAD + 12 * i, *d = f + hb + get32(t);
        uint32_t a = get32(t + 4), k = get16(t + 8);
        if ((a + k) * 16 > ns || d + k * bpb > f + n) goto bad;
        if (bits4) { if (!decode4(d, k, *m + a * 16, &p, &v)) goto bad; }
        else memcpy(*m + a * 16, d, k * 16);
    }
    *samples = ns;
    return 1;
bad:
    free(*m); *m = NULL;
    return 0;
}

void stream_speech_report_text(const StreamReport *r, uint32_t per, char *out, int len)
{
    const double rate = PAULA_PAL / per;
    char a[24], b[24];
    int o = snprintf(out, len, "Speech, mono, %s, %s s at %u Hz (period %u), %u KB in %u pieces of %u bytes at most\n",
                     r->bits4 ? "4 bits" : "8 bits", fx(a, r->samples / rate, 2), (unsigned)(rate + 0.5), (unsigned)per,
                     (unsigned)((r->bytes + 1023) / 1024), (unsigned)r->pieces, (unsigned)r->slot);
    if (o < 0 || o >= len) return;
    o += snprintf(out + o, len - o, "%s bytes a second from the disk\n", fx(b, rate * (r->bits4 ? 9.0 : 16.0) / 16, 0));
    if (o < len && r->bits4) o += snprintf(out + o, len - o, "4 bits against 8: %s dB\n", fx(a, r->snr_l, 1));
    if (o < len) o += snprintf(out + o, len - o, "Peak %s: Paula volume %d gives the level of the source\n",
                               fx(a, r->peak / 65536.0, 3), (int)(64.0 * r->peak / 65536 + 0.5));
    if (o < len && r->note[0]) snprintf(out + o, len - o, "%s\n", r->note);
}

int stream_speech_file(const char *in, const char *out, int bits4, uint32_t hz, uint32_t piece, char *text, int tlen)
{
    uint32_t n, size = 0;
    uint8_t *d = ila_load_file(in, &n), *f = NULL;
    StreamReport rep;
    char err[160] = "";
    int ok;
    if (!d) { snprintf(text, tlen, "Cannot read %s", in); return 0; }
    ok = stream_speech_from_wav(d, n, hz, piece, bits4, &f, &size, &rep, err, sizeof err);
    free(d);
    if (ok && !ila_save_file(out, f, size)) { ok = 0; snprintf(err, sizeof err, "cannot write %s", out); }
    free(f);
    if (!ok) { snprintf(text, tlen, "Speech not made: %s", err); return 0; }
    stream_speech_report_text(&rep, stream_speech_period(hz, 0), text, tlen);
    return 1;
}
