/* IlaMED - software mixer. License: GPL-2.0-or-later */
#include "mixer.h"
#include <stdlib.h>
#include <string.h>

int mixer_init(Mixer *m, uint32_t rate, uint32_t max_frames)
{
    memset(m, 0, sizeof(*m));
    m->rate = rate;
    m->master = 64;
    m->gain = 100;
    m->stereo_sep = 12;
    m->acc = (int32_t *)malloc(max_frames * 2 * sizeof(int32_t));
    m->acc_frames = max_frames;
    /* echo delay line: allocated once, never in the audio path (optional) */
    m->echo_buf = (int32_t *)calloc((size_t)rate * MIX_ECHO_MAX_MS / 1000 * 2, sizeof(int32_t));
    return m->acc != NULL;
}

void mixer_free(Mixer *m) { free(m->acc); m->acc = NULL; free(m->echo_buf); m->echo_buf = NULL; }

void mixer_set_echo(Mixer *m, int type, int depth, int ms)
{
    uint32_t len;
    if (!m->echo_buf || type < 1 || type > 2) { m->echo_type = 0; return; }
    if (depth < 1) depth = 1;
    if (depth > 9) depth = 9;
    if (ms < 1) ms = 1;
    if (ms > MIX_ECHO_MAX_MS) ms = MIX_ECHO_MAX_MS;
    len = (uint32_t)((uint64_t)m->rate * (uint32_t)ms / 1000);
    if (!len) len = 1;
    if (type != m->echo_type || len != m->echo_len || depth != m->echo_depth) {
        m->echo_type = 0;                     /* off while the line is cleared */
        memset(m->echo_buf, 0, (size_t)len * 2 * sizeof(int32_t));
        m->echo_len = len; m->echo_pos = 0; m->echo_depth = depth;
    }
    m->echo_type = type;
}

void mixer_set_echo_depth(Mixer *m, int depth)
{
    m->echo_depth = depth < 1 ? 1 : depth > 9 ? 9 : depth;
}

void mixer_seek_rel(Mixer *m, int voice, int32_t delta)
{
    MixVoice *v;
    int64_t np;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    if (!v->active) return;
    np = (int64_t)v->pos + (v->rev ? -(int64_t)delta : delta);
    if (np < 0) {
        if (v->rev) { v->active = 0; return; }
        np = 0;
    }
    if (np >= (int64_t)v->length) {
        /* past the end: a looping sample continues in its loop (as 19 / PT 9xx) */
        if (!v->loop_len) { v->active = 0; return; }
        np = v->loop_start + (np - v->loop_start) % v->loop_len;
    }
    v->pos = (uint32_t)np;
}

/* y[n] = x[n] + y[n - D] / 2^depth (cross: the delayed sides are swapped) */
static void apply_echo(Mixer *m, int32_t *acc, uint32_t n)
{
    int32_t *buf = m->echo_buf;
    uint32_t pos = m->echo_pos, len = m->echo_len, i;
    int sh = m->echo_depth, cross = m->echo_type == 2;
    for (i = 0; i < n; i++, acc += 2) {
        int32_t *e = buf + pos * 2;
        int32_t dl = cross ? e[1] : e[0], dr = cross ? e[0] : e[1];
        int32_t yl = acc[0] + (dl >> sh), yr = acc[1] + (dr >> sh);
        if (yl > 0x3fffffff) yl = 0x3fffffff; else if (yl < -0x3fffffff) yl = -0x3fffffff;
        if (yr > 0x3fffffff) yr = 0x3fffffff; else if (yr < -0x3fffffff) yr = -0x3fffffff;
        e[0] = yl; e[1] = yr;
        acc[0] = yl; acc[1] = yr;
        if (++pos >= len) pos = 0;
    }
    m->echo_pos = pos;
}

static void voice_calc_pan(Mixer *m, MixVoice *v)
{
    int p = v->pan * m->stereo_sep / 16;          /* -16..16 */
    /* linear pan law, 1024 = unity at centre */
    v->lvol = v->vol * (16 - p) ;                 /* 0..64*32 */
    v->rvol = v->vol * (16 + p);
}

void mixer_play(Mixer *m, int voice, const int16_t *data, uint32_t len,
                uint32_t loop_start, uint32_t loop_len, uint32_t offset)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    v->active = 0;
    if (!data || !len || offset >= len) return;
    if (loop_len && loop_start + loop_len > len) loop_len = len > loop_start ? len - loop_start : 0;
    v->data = data;
    v->length = loop_len ? loop_start + loop_len : len;
    v->loop_start = loop_start;
    v->loop_len = loop_len;
    v->pos = offset;
    v->frac = 0;
    v->rev = 0;
    v->active = 1;
}

void mixer_set_reverse(Mixer *m, int voice, int on)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    if (on && !v->rev && v->active && v->pos == 0 && v->frac == 0) v->pos = v->length - 1;
    v->rev = on;
}

void mixer_swap(Mixer *m, int voice, const int16_t *data, uint32_t len, uint32_t loop_start, uint32_t loop_len)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES || !data || !len) return;
    v = &m->v[voice];
    if (!v->active) return;
    v->data = data;
    v->length = len;
    v->loop_start = loop_start;
    v->loop_len = loop_len;
    if (v->pos >= len) { v->pos = 0; v->frac = 0; }
}

void mixer_stop(Mixer *m, int voice) { if (voice >= 0 && voice < MIX_VOICES) m->v[voice].active = 0; }

void mixer_set_rate(Mixer *m, int voice, uint64_t hz)
{
    if (voice < 0 || voice >= MIX_VOICES) return;
    /* step = hz / rate in 16.16 ; hz is 16.16 -> divide */
    {
        uint64_t st = hz / m->rate;
        m->v[voice].step = st > 0x7fffffffu ? 0x7fffffffu : (uint32_t)st;
    }
}

void mixer_set_vol(Mixer *m, int voice, int vol, int pan)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    v->vol = vol < 0 ? 0 : vol > 64 ? 64 : vol;
    v->pan = pan < -16 ? -16 : pan > 16 ? 16 : pan;
    voice_calc_pan(m, v);
}

int mixer_add_stream(Mixer *m, MixStreamFn fn, void *ud)
{
    int i;
    for (i = 0; i < MIX_STREAMS; i++)
        if (!m->stream_fn[i]) { m->stream_ud[i] = ud; m->stream_fn[i] = fn; return i; }
    return -1;
}

void mixer_remove_stream(Mixer *m, MixStreamFn fn, void *ud)
{
    int i;
    for (i = 0; i < MIX_STREAMS; i++)
        if (m->stream_fn[i] == fn && m->stream_ud[i] == ud) { m->stream_fn[i] = NULL; m->stream_ud[i] = NULL; }
}

/* Linear interpolating resampler, 16.16 position */
/* volume 0: the voice still runs (as Paula's DMA does), only position */
static void skip_voice(MixVoice *v, uint32_t frames)
{
    uint64_t adv = (uint64_t)v->step * frames + v->frac;
    uint64_t pos = v->pos + (adv >> 16);
    v->frac = (uint32_t)(adv & 0xffff);
    if (pos >= v->length) {
        if (v->loop_len) pos = v->loop_start + (pos - v->loop_start) % v->loop_len;
        else { v->active = 0; pos = 0; }
    }
    v->pos = (uint32_t)pos;
}

/* backwards: below the loop start a looping voice wraps to the loop end */
static int back_step(MixVoice *v, uint32_t *pos, uint32_t back)
{
    uint32_t lo = v->loop_len ? v->loop_start : 0;
    if (*pos >= lo + back) { *pos -= back; return 1; }
    if (!v->loop_len) { v->active = 0; return 0; }
    {
        uint64_t under = (uint64_t)lo + back - *pos;           /* how far below lo */
        uint32_t k = (uint32_t)((under - 1) % v->loop_len);
        *pos = v->loop_start + v->loop_len - 1 - k;
    }
    return 1;
}

static void skip_voice_rev(MixVoice *v, uint32_t frames)
{
    uint64_t adv = (uint64_t)v->step * frames + v->frac;
    uint32_t pos = v->pos;
    v->frac = (uint32_t)(adv & 0xffff);
    adv >>= 16;
    if (adv > 0x7fffffffu) adv = 0x7fffffffu;
    if (back_step(v, &pos, (uint32_t)adv)) v->pos = pos;
}

static void mix_voice_rev(Mixer *m, MixVoice *v, int32_t *acc, uint32_t frames, int idx)
{
    const int16_t *d = v->data;
    uint32_t pos = v->pos, frac = v->frac, step = v->step;
    int32_t lv = v->lvol, rv = v->rvol;
    int peak = m->peak[idx];
    if (pos >= v->length) pos = v->length - 1;
    while (frames--) {
        int32_t s0 = d[pos], s1, s;
        uint32_t nx = pos ? pos - 1 : 0;
        if (v->loop_len && pos == v->loop_start) nx = v->loop_start + v->loop_len - 1;
        s1 = d[nx];
        s = s0 + (((s1 - s0) * (int32_t)(frac >> 1)) >> 15);
        if (s > peak) peak = s; else if (-s > peak) peak = -s;
        acc[0] += (s * lv) >> 11;
        acc[1] += (s * rv) >> 11;
        acc += 2;
        frac += step;
        if (frac >> 16) {
            uint32_t back = frac >> 16;
            frac &= 0xffff;
            if (!back_step(v, &pos, back)) break;
        }
    }
    v->pos = pos; v->frac = frac;
    m->peak[idx] = peak;
}

static void mix_voice(Mixer *m, MixVoice *v, int32_t *acc, uint32_t frames, int idx)
{
    const int16_t *d = v->data;
    uint32_t pos = v->pos, frac = v->frac, step = v->step, end = v->length;
    int32_t lv = v->lvol, rv = v->rvol;
    int peak = m->peak[idx];
    while (frames--) {
        int32_t s0 = d[pos], s1, s;
        uint32_t nx = pos + 1;
        if (nx >= end) nx = v->loop_len ? v->loop_start : pos;
        s1 = d[nx];
        s = s0 + (((s1 - s0) * (int32_t)(frac >> 1)) >> 15);
        if (s > peak) peak = s; else if (-s > peak) peak = -s;
        acc[0] += (s * lv) >> 11;     /* 64*32 = 2048 -> unity */
        acc[1] += (s * rv) >> 11;
        acc += 2;
        frac += step;
        pos += frac >> 16;
        frac &= 0xffff;
        if (pos >= end) {
            if (v->loop_len) {
                while (pos >= end) pos -= v->loop_len;
            } else { v->active = 0; break; }
        }
    }
    v->pos = pos; v->frac = frac;
    m->peak[idx] = peak;
}

void mixer_render(Mixer *m, int16_t *out, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames > m->acc_frames ? m->acc_frames : frames, i;
        int32_t *acc = m->acc;
        /* out = acc * master/128 * gain/100, in 32 bits: k <= 2048, |acc >> 2| < 2^20 */
        int32_t k = m->master * (m->gain > 0 ? m->gain : 100) * 4 / 100;
        memset(acc, 0, n * 2 * sizeof(int32_t));
        for (i = 0; i < MIX_VOICES; i++)
            if (m->v[i].active && m->v[i].step) {
                if (m->v[i].rev) {
                    if (m->v[i].vol) mix_voice_rev(m, &m->v[i], acc, n, (int)i);
                    else skip_voice_rev(&m->v[i], n);
                } else if (m->v[i].vol) mix_voice(m, &m->v[i], acc, n, (int)i);
                else skip_voice(&m->v[i], n);
            }
        if (m->echo_type) apply_echo(m, acc, n);
        for (i = 0; i < MIX_STREAMS; i++)
            if (m->stream_fn[i]) m->stream_fn[i](m->stream_ud[i], acc, n);
        for (i = 0; i < n * 2; i++) out[i] = clip16(((acc[i] >> 2) * k) >> 7);   /* master 64, gain 100: /2 */
        out += n * 2;
        frames -= n;
    }
}
