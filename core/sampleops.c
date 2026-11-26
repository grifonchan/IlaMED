/*
 * IlaMED - sample editing operations (see sampleops.h)
 * License: GPL-2.0-or-later
 */
#include "sampleops.h"
#include <stdlib.h>
#include <string.h>

static void clamp_range(const Sample *s, uint32_t *a, uint32_t *b)
{
    if (*a > s->length) *a = s->length;
    if (*b > s->length) *b = s->length;
    if (*b < *a) { uint32_t t = *a; *a = *b; *b = t; }
}

void smp_clip_free(SmpClip *c)
{
    free(c->data);
    c->data = NULL;
    c->len = 0;
}

int smp_copy(const Sample *s, uint32_t a, uint32_t b, SmpClip *clip)
{
    int16_t *d;
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    d = (int16_t *)malloc((b - a) * sizeof(int16_t));
    if (!d) return 0;
    memcpy(d, s->data + a, (b - a) * sizeof(int16_t));
    smp_clip_free(clip);
    clip->data = d;
    clip->len = b - a;
    return 1;
}

/* loop maintenance when [a,b) is removed */
static void loop_after_delete(Sample *s, uint32_t a, uint32_t b)
{
    uint32_t n = b - a, ls = s->loop_start, le = s->loop_start + s->loop_len;
    if (!s->loop_len) return;
    if (ls >= b) ls -= n; else if (ls > a) ls = a;
    if (le >= b) le -= n; else if (le > a) le = a;
    s->loop_start = ls;
    s->loop_len = le > ls + 1 ? le - ls : 0;
}

int smp_delete(Sample *s, uint32_t a, uint32_t b)
{
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    memmove(s->data + a, s->data + b, (s->length - b) * sizeof(int16_t));
    s->length -= b - a;
    loop_after_delete(s, a, b);
    return 1;
}

int smp_cut(Sample *s, uint32_t a, uint32_t b, SmpClip *clip)
{
    return smp_copy(s, a, b, clip) && smp_delete(s, a, b);
}

int smp_insert(Sample *s, uint32_t at, const int16_t *d, uint32_t n)
{
    int16_t *nd;
    if (!n) return 0;
    if (at > s->length) at = s->length;
    nd = (int16_t *)realloc(s->data, (s->length + n) * sizeof(int16_t));
    if (!nd) return 0;
    s->data = nd;
    memmove(s->data + at + n, s->data + at, (s->length - at) * sizeof(int16_t));
    memcpy(s->data + at, d, n * sizeof(int16_t));
    s->length += n;
    if (s->loop_len) {
        if (s->loop_start >= at) s->loop_start += n;
        else if (s->loop_start + s->loop_len > at) s->loop_len += n;
    }
    if (!s->bits) s->bits = 16;
    return 1;
}

int smp_crop(Sample *s, uint32_t a, uint32_t b)
{
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    if (b < s->length) smp_delete(s, b, s->length);
    if (a > 0) smp_delete(s, 0, a);
    return 1;
}

int smp_reverse(Sample *s, uint32_t a, uint32_t b)
{
    clamp_range(s, &a, &b);
    if (b - a < 2) return 0;
    for (b--; a < b; a++, b--) { int16_t t = s->data[a]; s->data[a] = s->data[b]; s->data[b] = t; }
    return 1;
}

int smp_silence(Sample *s, uint32_t a, uint32_t b)
{
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    memset(s->data + a, 0, (b - a) * sizeof(int16_t));
    return 1;
}

static int16_t sat(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

int smp_gain(Sample *s, uint32_t a, uint32_t b, int percent)
{
    uint32_t i;
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    if (percent < 0) percent = 0;
    if (percent > 400) percent = 400;
    for (i = a; i < b; i++) s->data[i] = sat((int32_t)s->data[i] * percent / 100);
    return 1;
}

int smp_normalize(Sample *s, uint32_t a, uint32_t b)
{
    uint32_t i;
    int32_t peak = 0;
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    for (i = a; i < b; i++) { int32_t v = s->data[i] < 0 ? -(int32_t)s->data[i] : s->data[i]; if (v > peak) peak = v; }
    if (!peak) return 0;
    for (i = a; i < b; i++) s->data[i] = sat((int32_t)((int64_t)s->data[i] * 32767 / peak));
    return 1;
}

int smp_fade(Sample *s, uint32_t a, uint32_t b, int fade_in)
{
    uint32_t i, n;
    clamp_range(s, &a, &b);
    n = b - a;
    if (n < 2) return 0;
    for (i = 0; i < n; i++) {
        uint32_t k = fade_in ? i : n - 1 - i;
        s->data[a + i] = (int16_t)((int64_t)s->data[a + i] * k / (n - 1));
    }
    return 1;
}

int smp_dc_remove(Sample *s, uint32_t a, uint32_t b)
{
    uint32_t i;
    int64_t sum = 0;
    int32_t m;
    clamp_range(s, &a, &b);
    if (b == a) return 0;
    for (i = a; i < b; i++) sum += s->data[i];
    m = (int32_t)(sum / (int64_t)(b - a));
    for (i = a; i < b; i++) s->data[i] = sat(s->data[i] - m);
    return 1;
}

int smp_resample(Sample *s, uint32_t new_rate)
{
    uint64_t step;
    uint32_t nlen, i;
    int16_t *nd;
    if (!s->length || !s->base_rate || new_rate < 1000 || new_rate > 192000) return 0;
    nlen = (uint32_t)((uint64_t)s->length * new_rate / s->base_rate);
    if (!nlen) return 0;
    nd = (int16_t *)malloc(nlen * sizeof(int16_t));
    if (!nd) return 0;
    step = ((uint64_t)s->base_rate << 16) / new_rate;
    for (i = 0; i < nlen; i++) {
        uint64_t p = (uint64_t)i * step;
        uint32_t ip = (uint32_t)(p >> 16), fr = (uint32_t)(p & 0xffff);
        int32_t x0 = ip < s->length ? s->data[ip] : 0, x1 = ip + 1 < s->length ? s->data[ip + 1] : x0;
        if (new_rate < s->base_rate) {      /* downsampling: average the source span */
            uint32_t span = (uint32_t)(step >> 16), k;
            int32_t acc = 0;
            if (span > 1) {
                for (k = 0; k < span; k++) acc += ip + k < s->length ? s->data[ip + k] : 0;
                nd[i] = (int16_t)(acc / (int32_t)span);
                continue;
            }
        }
        nd[i] = (int16_t)(x0 + (((x1 - x0) * (int32_t)(fr >> 1)) >> 15));
    }
    s->loop_start = (uint32_t)((uint64_t)s->loop_start * new_rate / s->base_rate);
    s->loop_len = (uint32_t)((uint64_t)s->loop_len * new_rate / s->base_rate);
    if (s->loop_start + s->loop_len > nlen) s->loop_len = nlen > s->loop_start ? nlen - s->loop_start : 0;
    free(s->data);
    s->data = nd;
    s->length = nlen;
    s->base_rate = new_rate;
    return 1;
}

int smp_to_8bit(Sample *s, int dither)
{
    uint32_t i, seed = 0x2468ace;
    for (i = 0; i < s->length; i++) {
        int32_t v = s->data[i];
        if (dither) {
            int32_t r1, r2;
            seed = seed * 1103515245u + 12345u; r1 = (int32_t)((seed >> 16) & 255);
            seed = seed * 1103515245u + 12345u; r2 = (int32_t)((seed >> 16) & 255);
            v += r1 - r2;
        }
        v = (v + 128) >> 8;
        if (v > 127) v = 127;
        if (v < -128) v = -128;
        s->data[i] = (int16_t)(v << 8);
    }
    s->bits = 8;
    return 1;
}

int smp_undo_save(SmpUndo *u, const Sample *s)
{
    int16_t *d = NULL;
    if (s->length) {
        d = (int16_t *)malloc(s->length * sizeof(int16_t));
        if (!d) return 0;
        memcpy(d, s->data, s->length * sizeof(int16_t));
    }
    free(u->data);
    u->data = d; u->len = s->length; u->loop_start = s->loop_start; u->loop_len = s->loop_len;
    u->base_rate = s->base_rate; u->bits = s->bits; u->valid = 1;
    return 1;
}

int smp_undo_restore(SmpUndo *u, Sample *s)
{
    Sample cur = *s;
    if (!u->valid) return 0;
    s->data = u->data; s->length = u->len; s->loop_start = u->loop_start; s->loop_len = u->loop_len;
    s->base_rate = u->base_rate; s->bits = u->bits;
    u->data = cur.data; u->len = cur.length; u->loop_start = cur.loop_start; u->loop_len = cur.loop_len;
    u->base_rate = cur.base_rate; u->bits = cur.bits;
    return 1;
}

void smp_undo_free(SmpUndo *u)
{
    free(u->data);
    memset(u, 0, sizeof(*u));
}
