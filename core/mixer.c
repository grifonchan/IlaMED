/* IlaMED - software mixer. License: GPL-2.0-or-later */
#include "mixer.h"
#include <stdlib.h>
#include <string.h>

int mixer_init(Mixer *m, uint32_t rate, uint32_t max_frames)
{
    memset(m, 0, sizeof(*m));
    m->rate = rate;
    m->master = 64;
    m->stereo_sep = 12;
    m->acc = (int32_t *)malloc(max_frames * 2 * sizeof(int32_t));
    m->acc_frames = max_frames;
    return m->acc != NULL;
}

void mixer_free(Mixer *m) { free(m->acc); m->acc = NULL; }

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
    v->active = 1;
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
        int mv = m->master;
        memset(acc, 0, n * 2 * sizeof(int32_t));
        for (i = 0; i < MIX_VOICES; i++)
            if (m->v[i].active && m->v[i].step) {
                if (m->v[i].vol) mix_voice(m, &m->v[i], acc, n, (int)i);
                else skip_voice(&m->v[i], n);
            }
        for (i = 0; i < MIX_STREAMS; i++)
            if (m->stream_fn[i]) m->stream_fn[i](m->stream_ud[i], acc, n);
        for (i = 0; i < n * 2; i++) out[i] = clip16((acc[i] * mv) >> 7);   /* 8 voices headroom: /2 */
        out += n * 2;
        frames -= n;
    }
}
