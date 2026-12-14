/*
 * IlaMED - ProTracker export, one row per tick (MODEXP_TICK)
 *
 * The song is baked (fmt_bake.c) and played tick by tick by the game player (player/ilb.c); what it does with the four
 * channels is written down at speed 1. Delays, slides of volume and cuts need no effect of their own then, and a note
 * starts exactly where it does in a game. More sounds than ProTracker's 31 samples share them: a sample ends with a
 * looped sound, the ones before it are written out for as long as the song needs them, reached with 9xx and stopped
 * with C00. A 9xx leaves no room for the note's volume, so a sound played at volumes far apart is there once for each,
 * the level in its data. See docs/CONVERSIONI.md.
 * License: GPL-2.0-or-later
 */
#include "fmt_mod.h"
#include "fmt_bake.h"
#include "resample.h"
#include "ila_math.h"
#include "../player/ilb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAL        3546895.0
#define MAX_PAT    100                       /* what ProTracker plays */
#define MAX_TICK   (MAX_PAT * 64)
#define MAX_SND    1024
#define FAR_START  0xFF00u                   /* the last start 9xx reaches */
#define MAX_LEN    131070u

static const uint16_t ptab[36] = { 856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
                                   214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113 };

typedef struct { uint32_t off; int t, end, next; uint16_t per; uint8_t ch, ins, vol, semi; int16_t snd; } Hit;   /* next: the channel's next one, -1 */
typedef struct {
    uint32_t off, pmax, need, full, pad;     /* need: bytes the song plays; full: bytes there are (with one round of the loop) */
    int ins, part, lo, hi, k, loop, attack, uses, top, odd, slot;      /* part: quarter of a semitone off the others, and the register */
    uint16_t plo;
    uint8_t v[65];
    uint32_t at;                             /* in its sample */
    double q, gain;                          /* new samples for an old one; level in the data */
    int alone;                               /* nothing after it in its sample: no stop needed */
} Snd;
typedef struct { int tail, first, vol; uint32_t body, len; } Slot;

static int rnd(double x) { return (int)ila_floor(x + 0.5); }
static int up(double x) { return -(int)ila_floor(-x); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t room(const Snd *s) { return (s->need + s->pad + 255) & ~255u; }

static void note(ModWarnings *w, const char *msg) { if (w && w->count < MODEXP_MAX_WARN) snprintf(w->msg[w->count++], sizeof w->msg[0], "%.95s", msg); }

/* the bytes of a sound at its new rate: n of them, from its start */
static int render(const uint8_t *d, const Snd *s, uint32_t n, uint8_t *out)
{
    const uint8_t *in = d + be32(d + be32(d + 12) + 4 * (uint32_t)s->ins);
    const int8_t *smp = (const int8_t *)(d + be32(in));
    uint32_t len = be32(in + 4), ls = be32(in + 8), ll = be32(in + 12), i, a, m, fade = 0;
    int16_t *x, *y;
    int ok;
    if (ll <= 2 || ls + ll > len) ll = 0; else len = ls + ll;
    a = len - s->off; m = ll && s->off > ls ? a + ll : a;             /* started inside its loop: a whole round after what is left of it */
    x = (int16_t *)malloc((size_t)(m + 1) * 2); y = (int16_t *)malloc((size_t)(n + 1) * 2);
    ok = x && y;
    if (ok) {
        for (i = 0; i < a; i++) x[i] = (int16_t)(smp[s->off + i] * 256);
        for (; i < m; i++) x[i] = (int16_t)(smp[ls + i - a] * 256);
        uint32_t step = (uint32_t)(65536.0 / s->q + 0.5), back = m > a ? a : ll ? ls - s->off : 0;
        if (step == 65536) {                 /* already at one of ProTracker's rates: as it is */
            uint32_t at = 0;
            for (i = 0; i < n; i++) { y[i] = at < m ? x[at] : 0; if (++at == m && ll) at = back; }
        } else ok = ila_downsample(x, m, back, ll, step, y, n);
    }
    if (ok) {
        if (n == s->need && (s->loop || n < s->full)) fade = n < 64 ? n : 64;         /* cut short: no click */
        for (i = 0; i < n; i++) {
            double v = y[i] * s->gain;
            int o;
            if (i + fade >= n) v = v * (n - i) / fade;
            o = rnd(v / 256.0);
            out[i] = (uint8_t)(o > 127 ? 127 : o < -128 ? -128 : o);
        }
    }
    free(x); free(y);
    return ok;
}

/* an effect that the song needs on row r, on the channel that loses least; what it had goes one row on. 1 = lost */
static int put(uint8_t *rows, int nrows, int r, int fx, int arg)
{
    int c, best = 0, bs = 99;
    uint8_t *e, *f;
    for (c = 0; c < 4; c++) {
        e = rows + (r * 4 + c) * 4;
        { int busy = e[2] & 15, sc = !(busy || e[3]) ? 0 : busy == 9 ? 3 : busy != 12 ? 4 : (e[0] & 15) || e[1] ? 2 : 1; if (sc < bs) { bs = sc; best = c; } }
    }
    e = rows + (r * 4 + best) * 4; f = e + 16;
    if (bs == 4) return 1;
    c = bs != 0;
    if ((e[2] & 15) == 12 && r + 1 < nrows && !(f[2] & 15) && !f[3]) { f[2] = (uint8_t)((f[2] & 0xF0) | 12); f[3] = e[3]; c = 0; }
    e[2] = (uint8_t)((e[2] & 0xF0) | fx); e[3] = (uint8_t)arg;
    return c;
}

int modtick_export(Song *song, IlaBuf *b, ModWarnings *w)
{
    uint8_t *d = NULL, *vol = NULL, *bpm = NULL, *flt = NULL, *rows = NULL;
    uint32_t dsize = 0;
    int32_t *seen = NULL;
    Ilb *p = NULL;
    Hit *h = NULL;
    Snd *s = NULL;
    Slot sl[31];
    int nh = 0, cap = 0, ns = 0, nsl = 0, total = 0, back = -1, i, j, c, k, ok = 0, moved = 0, last[4], late = 0, worst = 0, lost = 0, over = 0, nb, odd_bpm = 0, nrows, npat, home, minbpm = 255, ended = 0, swaps = 0, inverts = 0, sounding[4] = { 0, 0, 0, 0 };
    double tick;
    char rep[1200], msg[96];
    buf_init(b);
    if (song->tracks > 4) { note(w, "One row per tick is for songs of 4 tracks or fewer: use M.K. or Multichannel"); return 0; }
    if (!bake_project(song, &d, &dsize, rep, sizeof rep)) { note(w, rep); return 0; }
    p = (Ilb *)calloc(1, sizeof *p);
    vol = (uint8_t *)malloc((size_t)(MAX_TICK + 1) * 4); bpm = (uint8_t *)malloc(MAX_TICK + 1); flt = (uint8_t *)calloc(MAX_TICK + 1, 1);
    seen = (int32_t *)calloc(16384 * 2, sizeof *seen);
    s = (Snd *)calloc(MAX_SND, sizeof *s);
    if (!p || !vol || !bpm || !flt || !seen || !s) { note(w, "Not enough memory"); goto done; }
    if (!ilb_open(p, d, dsize) || !ilb_start(p, song->cur_song, 1, 0)) { note(w, "The song is empty"); goto done; }

    p->invtab = NULL;                        /* 23Fy would change the samples written below: left out, and said */

    /* ---- play it: the notes, and the volume at every tick, until it comes back to a row it has played ---- */
    for (c = 0; c < 4; c++) last[c] = -1;
    while (!p->stopped) {
        if (p->tick == 0) {
            uint32_t key = ((uint32_t)p->seq_pos << 13) + p->row + 1, g = key * 2654435761u >> 18;
            while (seen[2 * g] && (uint32_t)seen[2 * g] != key) g = (g + 1) & 16383;
            if (seen[2 * g]) { back = seen[2 * g + 1]; break; }
            seen[2 * g] = (int32_t)key; seen[2 * g + 1] = total;
        }
        if (total >= MAX_TICK - 64) {
            note(w, "Too long: one row per tick needs more than ProTracker's 100 patterns. Use M.K.");
            goto done;
        }
        ilb_tick(p);
        k = (int)((p->bpm100 + 50) / 100);
        if (p->bpm100 % 100) odd_bpm = (int)p->bpm100;
        if (k > 255 || k < 32) { k = k < 32 ? 32 : 255; odd_bpm = (int)p->bpm100; }
        bpm[total] = (uint8_t)k;
        flt[total] = p->filter; p->filter = 0;                 /* (a driver clears it) */
        if (k < minbpm) minbpm = k;
        for (c = 0; c < 4; c++) {
            IlbVoice *v = &p->v[c];
            int vo = c < p->tracks && v->smp ? (v->vout * v->tvol) >> 6 : 0, per = v->period < 113 ? 113 : v->period > 65535 ? 65535 : (int)v->period;
            vol[total * 4 + c] = (uint8_t)(vo > 64 ? 64 : vo);
            if (c >= p->tracks) continue;
            if (v->inv) inverts = 1;
            if (v->swap) { if (v->swap != sounding[c]) swaps++; sounding[c] = v->swap; v->swap = 0; }       /* (a driver takes it) */
            if (v->trig) sounding[c] = v->inst;
            if (v->trig && v->smp) {
                if (nh >= cap) {
                    Hit *n = (Hit *)realloc(h, (size_t)(cap + 2048) * sizeof *h);
                    if (!n) { note(w, "Not enough memory"); goto done; }
                    h = n; cap += 2048;
                }
                memset(&h[nh], 0, sizeof *h);
                h[nh].t = total; h[nh].per = (uint16_t)per; h[nh].ch = (uint8_t)c; h[nh].ins = v->inst; h[nh].off = v->pos; h[nh].vol = vol[total * 4 + c]; h[nh].next = -1;
                if (last[c] >= 0) h[last[c]].next = nh;
                last[c] = nh++;
            } else if (vo && last[c] >= 0 && h[last[c]].per != per) { moved++; h[last[c]].per = (uint16_t)per; }
            v->trig = 0;                     /* only a driver clears it */
        }
        total++;
    }
    if (moved) {
        snprintf(msg, sizeof msg, "The pitch moves during notes %d times (slides, vibrato): use M.K. for this song", moved);
        note(w, msg); goto done;
    }
    if (swaps) { snprintf(msg, sizeof msg, "%d instruments without a note do not change the sound here: M.K. keeps them", swaps); note(w, msg); }
    if (inverts) note(w, "The invert loop commands (23Fx, EFx) are left out here: M.K. keeps them");
    if (!nh) { note(w, "The song has no notes"); goto done; }
    if (back < 0) { back = total; ended = 1; memset(vol + total * 4, 0, 4); bpm[total] = bpm[total - 1]; total++; }        /* it stops: silence, again and again */
    tick = 2.5 / minbpm;

    /* ---- how long each note sounds ---- */
    for (i = 0; i < nh; i++) {
        int e = h[i].next >= 0 ? h[h[i].next].t : total, x = 0;
        while (e > h[i].t + 1 && !vol[(e - 1) * 4 + h[i].ch]) e--;
        if (h[i].next < 0 && e == total && !ended) {                                  /* held over the place it comes back to */
            for (x = back; x < total; x++) if (!vol[x * 4 + h[i].ch]) break;
            for (j = 0; j < nh; j++) if (h[j].ch == h[i].ch && h[j].t >= back) { if (h[j].t < x) x = h[j].t; break; }
            x -= back;
        }
        h[i].end = e + x;
    }

    /* ---- the sounds: an instrument, where it starts, its place between the semitones, three octaves at most ---- */
    for (i = 0; i < nh; i++) {
        for (j = 0; j < ns; j++) if (s[j].ins == h[i].ins && s[j].off == h[i].off) break;
        if (j == ns) { if (ns == MAX_SND) goto many; s[ns].ins = h[i].ins; s[ns].off = h[i].off; s[ns++].pmax = 0; }
        if (h[i].per > s[j].pmax) s[j].pmax = h[i].per;
        h[i].snd = (int16_t)j;
    }
    {
        uint32_t pm[256];                    /* by first sound: the list is made again, finer */
        int nf = ns < 256 ? ns : 256;
        if (ns > 256) goto many;
        for (j = 0; j < nf; j++) pm[j] = s[j].pmax;
        memset(s, 0, MAX_SND * sizeof *s); ns = 0;
        for (i = 0; i < nh; i++) {
            int q4 = rnd(48.0 * ila_log2((double)pm[h[i].snd] / h[i].per)), semi = q4 >> 2, part = (q4 & 3) + 4 * (semi / 36), f = h[i].snd;
            for (j = 0; j < ns; j++) if (s[j].slot == f && s[j].part == part) break;
            if (j == ns) { if (ns == MAX_SND) goto many; s[j].ins = h[i].ins; s[j].off = h[i].off; s[j].slot = f; s[j].part = part; s[j].lo = 999; s[j].hi = -1; ns++; }
            if (semi < s[j].lo) { s[j].lo = semi; s[j].plo = h[i].per; }
            if (semi > s[j].hi) s[j].hi = semi;
            h[i].semi = (uint8_t)semi; h[i].snd = (int16_t)j;
        }
    }
    nb = ns;
    if (nb > 31) {                           /* samples will be shared: volumes far apart become sounds of their own */
        int n0 = ns;
        for (j = 0; j < n0; j++) {
            int cnt[65], first = 1, left = 0, v;
            memset(cnt, 0, sizeof cnt);
            for (i = 0; i < nh; i++) if (h[i].snd == j) { cnt[h[i].vol]++; left++; }
            while (left) {
                int best = 0, bv = -1, to = j;
                for (v = 0; v <= 64; v++) if (cnt[v]) {
                    int sum = 0;
                    for (k = v - 2; k <= v + 2; k++) if (k >= 0 && k <= 64) sum += cnt[k];
                    if (sum > best) { best = sum; bv = v; }
                }
                if (!first) { if (ns == MAX_SND) goto many; to = ns++; s[to] = s[j]; }
                for (i = 0; i < nh; i++) if (h[i].snd == j && h[i].vol >= bv - 2 && h[i].vol <= bv + 2 && cnt[h[i].vol]) h[i].snd = (int16_t)(first ? -1 : to);
                for (v = bv - 2; v <= bv + 2; v++) if (v >= 0 && v <= 64) { left -= cnt[v]; cnt[v] = 0; }
                first = 0;
            }
            for (i = 0; i < nh; i++) if (h[i].snd == -1) h[i].snd = (int16_t)j;
        }
    }
    for (j = 0; j < ns; j++) {
        Snd *x = &s[j];
        const uint8_t *in = d + be32(d + be32(d + 12) + 4 * (uint32_t)x->ins);
        uint32_t len = be32(in + 4), ls = be32(in + 8), ll = be32(in + 12);
        int cnt[65], v;
        double need = 0;
        if (ll <= 2 || ls + ll > len) ll = 0; else len = ls + ll;
        x->lo = 999; x->hi = -1;
        memset(cnt, 0, sizeof cnt);
        for (i = 0; i < nh; i++) if (h[i].snd == j) { if (h[i].semi < x->lo) { x->lo = h[i].semi; x->plo = h[i].per; } if (h[i].semi > x->hi) x->hi = h[i].semi; cnt[h[i].vol]++; x->uses++; }
        x->k = rnd(12 * ila_log2(856.0 / x->plo));
        if (x->k > 35 - (x->hi - x->lo)) x->k = 35 - (x->hi - x->lo);
        if (x->k < 0) x->k = 0;
        x->q = (double)x->plo / ptab[x->k];
        if (ll) {
            x->loop = rnd(ll * x->q / 2) * 2;
            if (x->loop < 2) x->loop = 2;
            x->q = (double)x->loop / ll;
            x->attack = up((x->off > ls ? len - x->off : ls - x->off) * x->q / 2) * 2;
            x->full = (uint32_t)(x->attack + x->loop);
        } else x->full = (uint32_t)((len - x->off) * x->q) & ~1u;
        for (i = 0; i < nh; i++) if (h[i].snd == j) {
            double n = (h[i].end - h[i].t) * tick * PAL / ptab[x->k + h[i].semi - x->lo] + 2;
            if (n > need) need = n;
        }
        if (!ll && need > x->full) need = x->full;
        if (need > MAX_LEN) { need = MAX_LEN; if (!ll) lost++; }
        x->need = (uint32_t)need & ~1u;
        x->pad = (uint32_t)(tick * PAL / ptab[x->k + x->hi - x->lo]) + 64;            /* the stop may come a tick late */
        for (v = 0, k = 0; v <= 64; v++) if (cnt[v] > k) { k = cnt[v]; x->top = v; }
        x->odd = x->uses - k;
        x->slot = -1; x->gain = 1;
    }

    /* ---- the samples: first a place for each looped sound that is dear to write out (and for very long ones) ---- */
    nsl = ns < 31 ? ns : 31;
    for (i = 0; i < nsl; i++) { sl[i].tail = sl[i].first = -1; sl[i].vol = 0; sl[i].body = sl[i].len = 0; }
    for (i = 0; i < nsl; i++) {
        int best = -1; long bs = 0;
        for (j = 0; j < ns; j++) if (s[j].slot < 0) {
            long save = s[j].loop ? (long)s[j].need - (long)s[j].full : s[j].need > 16384 ? (long)s[j].need : 0;
            if (save > bs) { bs = save; best = j; }
        }
        if (best < 0) break;
        sl[i].tail = best; s[best].slot = i;
    }
    for (;;) {                               /* the others, the most played first, with sounds of their own loudness */
        int best = -1, to = -1;
        long bc = 0;
        for (j = 0; j < ns; j++) if (s[j].slot < 0 && (best < 0 || s[j].uses > s[best].uses)) best = j;
        if (best < 0) break;
        for (i = 0; i < nsl; i++) {
            uint32_t t = sl[i].tail < 0 ? 0 : s[sl[i].tail].loop ? s[sl[i].tail].full : s[sl[i].tail].need;
            int near_ = 99;
            long cost;
            if (sl[i].body + room(&s[best]) > FAR_START || sl[i].body + room(&s[best]) + t > MAX_LEN) continue;
            for (j = 0; j < ns; j++) if (s[j].slot == i) { k = s[j].top - s[best].top; if (k < 0) k = -k; if (k < near_) near_ = k; }
            cost = near_ == 99 ? -1 : near_ * 200000L + (long)sl[i].body;
            if (to < 0 || cost < bc) { to = i; bc = cost; }
        }
        if (to < 0) goto many;
        s[best].slot = to; sl[to].body += room(&s[best]);
    }
    for (i = 0; i < nsl; i++) {              /* in each, first the sound with the most volumes: without 9xx its notes can say theirs */
        int n = 0, only = -1;
        uint32_t at = 0;
        for (j = 0; j < ns; j++) if (s[j].slot == i) { n++; only = j; if (j != sl[i].tail && (sl[i].first < 0 || s[j].odd > s[sl[i].first].odd)) sl[i].first = j; }
        if (n == 1) { s[only].alone = 1; s[only].at = 0; sl[i].tail = only; sl[i].vol = s[only].top; sl[i].len = s[only].loop && s[only].need > s[only].full ? s[only].full : s[only].need; if (s[only].need <= s[only].full) s[only].loop = 0; continue; }
        for (j = 0; j < ns; j++) if (s[j].slot == i && j != sl[i].first && s[j].top > sl[i].vol) sl[i].vol = s[j].top;
        at = room(&s[sl[i].first]);
        for (j = 0; j < ns; j++) if (s[j].slot == i && j != sl[i].first) {
            s[j].gain = sl[i].vol ? (double)(s[j].top < 1 ? 1 : s[j].top) / sl[i].vol : 1;
            if (j != sl[i].tail) { s[j].at = at; at += room(&s[j]); }
        }
        sl[i].len = at;
        if (sl[i].tail >= 0) { s[sl[i].tail].at = at; s[sl[i].tail].alone = s[sl[i].tail].loop > 0; sl[i].len += s[sl[i].tail].loop ? s[sl[i].tail].full : s[sl[i].tail].need; }
    }

    /* ---- the rows: an empty one with speed and tempo, then one per tick. The place it comes back to opens a pattern ---- */
    nrows = total + 1;
    rows = (uint8_t *)calloc((size_t)nrows + 64, 16);
    if (!rows) { note(w, "Not enough memory"); goto done; }
    for (c = 0; c < 4; c++) {
        int cur = 0, stop = 0x7FFFFFFF, next = -1;
        const Snd *x = NULL;
        for (i = 0; i < nh; i++) if (h[i].ch == c) { next = i; break; }
        for (i = 0; i < total; i++) {
            uint8_t *e = rows + ((i + 1) * 4 + c) * 4;
            int want = vol[i * 4 + c], hit = 0, per = 0;
            if (next >= 0 && h[next].t == i) {
                x = &s[h[next].snd]; hit = 1;
                per = ptab[x->k + h[next].semi - x->lo];
                stop = x->alone ? 0x7FFFFFFF : i + up(x->need / (PAL / per) / (2.5 / bpm[i]));
                next = h[next].next;
            }
            if (x && x->gain < 1) { want = rnd(want / x->gain); if (want > 64) { if (want > 65) over++; want = 64; } }
            if (i >= stop) want = 0;
            if (hit) {
                int g = x->slot + 1;
                e[0] = (uint8_t)((g & 0xF0) | (per >> 8)); e[1] = (uint8_t)per; e[2] = (uint8_t)(g << 4);
                cur = sl[x->slot].vol;
                if (x->at) {
                    e[2] |= 9; e[3] = (uint8_t)(x->at >> 8);
                    if (cur != want) { late++; k = cur > want ? cur - want : want - cur; if (k > worst) worst = k; }
                    continue;
                }
            }
            if (cur != want || (i == back && !hit)) { e[2] |= 12; e[3] = (uint8_t)want; cur = want; }
        }
    }
    rows[2] = 15; rows[3] = 1; rows[6] = 15; rows[7] = bpm[0];
    for (i = 1; i < total; i++) if (bpm[i] != bpm[i - 1]) lost += put(rows, nrows, i + 1, 15, bpm[i]);
    if (bpm[back] != bpm[total - 1] && (!back || bpm[back] == bpm[back - 1])) lost += put(rows, nrows, back + 1, 15, bpm[back]);
    for (i = 0; i < total; i++) if (flt[i]) lost += put(rows, nrows, i + 1, 14, flt[i] == 1);      /* E01 off, E00 on */
    home = (back + 1 + 63) / 64; npat = home + (total - back + 63) / 64;
    if (npat > MAX_PAT) { note(w, "Too long: one row per tick needs more than ProTracker's 100 patterns. Use M.K."); goto done; }
    if ((back + 1) % 64) lost += put(rows, nrows, back, 13, 0);
    lost += put(rows, nrows, nrows - 1, 11, home);

    /* ---- write ---- */
    {
        char name[20];
        uint8_t ord[128];
        static const uint8_t none[16] = { 0 };
        memset(name, 0, sizeof name); for (i = 0; i < 20 && song->name[i]; i++) name[i] = song->name[i];
        buf_put(b, name, 20);
        for (i = 0; i < 31; i++) {
            uint8_t r[30];
            memset(r, 0, sizeof r); r[29] = 1;
            if (i < nsl) {
                const Snd *t = sl[i].tail >= 0 ? &s[sl[i].tail] : NULL;
                uint32_t ls = t && t->loop ? t->at + (uint32_t)t->attack : 0, ll = t && t->loop ? (uint32_t)t->loop : 2;
                for (j = 0, k = 0; j < ns; j++) k += s[j].slot == i;
                if (k > 1) snprintf((char *)r, 22, "%d sounds", k);
                else { const char *nm = song->instr[t->ins].name; for (j = 0; j < 22 && nm[j]; j++) r[j] = (uint8_t)nm[j]; }
                r[22] = (uint8_t)(sl[i].len >> 9); r[23] = (uint8_t)(sl[i].len >> 1); r[25] = (uint8_t)sl[i].vol;
                r[26] = (uint8_t)(ls >> 9); r[27] = (uint8_t)(ls >> 1); r[28] = (uint8_t)(ll >> 9); r[29] = (uint8_t)(ll >> 1);
            }
            buf_put(b, r, 30);
        }
        for (i = 0; i < 128; i++) ord[i] = (uint8_t)(i < npat ? i : 0);
        buf_u8(b, (uint8_t)npat); buf_u8(b, 127); buf_put(b, ord, 128);
        buf_put(b, npat > 64 ? "M!K!" : "M.K.", 4);
        for (i = 0; i < npat; i++) {
            int a = i < home ? i * 64 : back + 1 + (i - home) * 64, e = i < home ? back + 1 : nrows;
            for (j = a; j < a + 64; j++) buf_put(b, j < e ? rows + j * 16 : none, 16);
        }
        for (i = 0; i < nsl; i++) {
            uint32_t base = b->size;
            if (!buf_reserve(b, sl[i].len)) { note(w, "Not enough memory"); goto done; }
            memset(b->data + base, 0, sl[i].len);
            for (j = 0; j < ns; j++) if (s[j].slot == i)
                if (!render(d, &s[j], j == sl[i].tail && s[j].loop ? s[j].full : s[j].need, b->data + base + s[j].at)) { note(w, "Not enough memory"); goto done; }
            b->size = base + sl[i].len;
            /* Paula goes on with the first word where a sample has no loop: silence */
            if ((sl[i].tail < 0 || !s[sl[i].tail].loop) && sl[i].len >= 2) b->data[base] = b->data[base + 1] = 0;
        }
    }
    ok = !b->error;
    snprintf(msg, sizeof msg, "One row per tick: %d patterns, %d sounds in %d samples, none left out", npat, nb, nsl); note(w, msg);
    if (song_count(song) > 1) note(w, "Only the song being edited is in this file");
    if (odd_bpm) { snprintf(msg, sizeof msg, "Tempo %d.%02d rounded to a whole number", odd_bpm / 100, odd_bpm % 100); note(w, msg); }
    if (late) { snprintf(msg, sizeof msg, "%d notes in shared samples reach their volume a tick late (off by %d at most)", late, worst); note(w, msg); }
    if (over) { snprintf(msg, sizeof msg, "%d volumes of shared samples could not go higher", over); note(w, msg); }
    if (lost) { snprintf(msg, sizeof msg, "%d effects or sample ends gave way to tempo and jumps", lost); note(w, msg); }
    if (strstr(rep, "left out (")) note(w, "Some effects are not in the game player either: see ilarender bake");
    if (song->echo_type) note(w, "No echo in this file");
    goto done;
many:
    note(w, "Too many different sounds for 31 samples");
done:
    if (!ok) buf_free(b);
    free(d); free(p); free(vol); free(bpm); free(flt); free(seen); free(h); free(s); free(rows);
    return ok;
}
