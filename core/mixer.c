/* IlaMED - software mixer. License: GPL-2.0-or-later */
#include "mixer.h"
#include "sinc_tab.h"
#include <stdlib.h>
#include <string.h>

int mixer_init(Mixer *m, uint32_t rate, uint32_t max_frames)
{
    memset(m, 0, sizeof(*m));
    m->rate = rate;
    m->master = 64;
    m->gain = 100;
    m->stereo_sep = 16;          /* full: pans exactly as set (OctaMED does); the Stereo slider narrows it */
    m->interp = mix_sinc_init() ? MIX_INTERP_SINC : MIX_INTERP_CUBIC;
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
    if (!m->echo_buf || type < 1 || type > 3) { m->echo_type = 0; return; }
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

void mixer_set_med_sep(Mixer *m, int sep)
{
    m->med_sep = sep < -4 ? -4 : sep > 4 ? 4 : sep;
}

static void apply_med_sep(Mixer *m, int32_t *acc, uint32_t n)
{
    int sep = m->med_sep, sh = 5 - (sep > 0 ? sep : -sep);
    uint32_t i;
    for (i = 0; i < n; i++, acc += 2) {
        int32_t l = acc[0], r = acc[1];
        if (sep > 0) { acc[0] = l - (r >> sh); acc[1] = r - (l >> sh); }
        else { acc[0] = l + (r >> sh); acc[1] = r + (l >> sh); }
    }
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
    /* outside the sample the command is ignored (OctaMED's mix player, checked by recording) */
    if (np < 0 || np >= (int64_t)v->length) return;
    v->pos = (uint32_t)np;
}

void mixer_set_echo_levels(Mixer *m, int level, int fb, const int8_t fir[8])
{
    m->echo_level = level < 0 ? 0 : level > 255 ? 255 : level;
    m->echo_fb = fb < -127 ? -127 : fb > 127 ? 127 : fb;
    memcpy(m->echo_fir, fir, 8);
}

static inline int32_t echo_clip(int32_t v) { return v > 0x1fffffff ? 0x1fffffff : v < -0x1fffffff ? -0x1fffffff : v; }

/* e = FIR(line[n - D ..]); y = x + e * level; line[n] = x + e * feedback */
static void apply_echo_snes(Mixer *m, int32_t *acc, uint32_t n)
{
    uint32_t pos = m->echo_pos, len = m->echo_len, i, off[8], frac[8], step;
    int c, k, plain;
    /* where the taps fall at the mixing rate: sample offset and 8 bit fraction */
    step = (uint32_t)(((uint64_t)m->rate << 8) / 32000);
    for (k = 0; k < 8; k++) { off[k] = (k * step) >> 8; frac[k] = (k * step) & 255; }
    plain = off[7] + 2 > len;
    for (k = 1; k < 8; k++) if (m->echo_fir[k]) break;
    if (k == 8) plain = 1;
    for (i = 0; i < n; i++, acc += 2) {
        int32_t *line = m->echo_buf + pos * 2;
        int32_t e[2];
        if (plain) {
            for (c = 0; c < 2; c++) e[c] = (line[c] >> 7) * m->echo_fir[0];
        } else {
            e[0] = e[1] = 0;
            for (k = 0; k < 8; k++) {
                uint32_t a, b;
                if (!m->echo_fir[k]) continue;
                a = pos + off[k]; if (a >= len) a -= len;
                b = a + 1; if (b >= len) b = 0;
                for (c = 0; c < 2; c++) {
                    int32_t s = m->echo_buf[a * 2 + c];
                    s += ((m->echo_buf[b * 2 + c] - s) >> 8) * (int32_t)frac[k];
                    e[c] += (s >> 7) * m->echo_fir[k];
                }
            }
        }
        for (c = 0; c < 2; c++) {
            int32_t x = acc[c], v = echo_clip(e[c]);
            line[c] = echo_clip(x + (v >> 7) * m->echo_fb);
            acc[c] = echo_clip(x + (v >> 7) * m->echo_level);
        }
        if (++pos >= len) pos = 0;
    }
    m->echo_pos = pos;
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
    v->lvol = (v->vol * (16 - p)) >> v->half;     /* 0..64*32 */
    v->rvol = (v->vol * (16 + p)) >> v->half;
}

void mixer_play(Mixer *m, int voice, const int16_t *data, uint32_t len,
                uint32_t loop_start, uint32_t loop_len, uint32_t offset)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    v->active = 0; v->ended = 0; v->nx_on = 0;
    if (!data || !len || offset >= len) return;
    if (loop_len && loop_start + loop_len > len) loop_len = len > loop_start ? len - loop_start : 0;
    v->data = data;
    v->length = loop_len ? loop_start + loop_len : len;
    v->loop_start = loop_start;
    v->loop_len = loop_len;
    v->pos = offset;
    v->frac = 0;
    v->rev = 0;
    v->looped = 0;
    v->steps = 0;
    v->active = 1;
}

void mixer_set_steps(Mixer *m, int voice, int on)
{
    if (voice >= 0 && voice < MIX_VOICES) m->v[voice].steps = on ? 1 : 0;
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

/* a moving loop: the same loop, further on; the sound goes on to its end */
void mixer_window(Mixer *m, int voice, uint32_t loop_start)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    if (!v->active || !v->loop_len || v->nx_on || loop_start < v->loop_start) return;
    v->loop_start = loop_start;
    v->length = loop_start + v->loop_len;
    v->looped = 0;
}

void mixer_stop(Mixer *m, int voice) { if (voice >= 0 && voice < MIX_VOICES) m->v[voice].active = m->v[voice].ended = m->v[voice].nx_on = 0; }

void mixer_next(Mixer *m, int voice, const int16_t *data, uint32_t len, uint32_t loop_start, uint32_t loop_len)
{
    MixVoice *v;
    if (voice < 0 || voice >= MIX_VOICES) return;
    v = &m->v[voice];
    if (!data || loop_start >= len) loop_len = 0;
    else if (loop_len > len - loop_start) loop_len = len - loop_start;
    if (v->active) { v->nx_on = 1; v->nx_data = data; v->nx_start = loop_start; v->nx_len = loop_len; }
    else if (v->ended && loop_len) { mixer_play(m, voice, data, len, loop_start, loop_len, loop_start); v->looped = 1; }
}

/* the voice is 'over' frames past its end: the sound that waited goes on from its loop. Returns 0 when the voice ends */
static int take_next(MixVoice *v, uint64_t over)
{
    v->nx_on = 0;
    if (!v->nx_len) { v->active = 0; v->ended = 1; v->pos = 0; return 0; }
    v->data = v->nx_data;
    v->loop_start = v->nx_start; v->loop_len = v->nx_len;
    v->length = v->loop_start + v->loop_len;
    v->pos = v->loop_start + (uint32_t)(over % v->loop_len);
    v->looped = 1;
    return 1;
}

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

void mixer_set_half(Mixer *m, int voice, int on)
{
    if (voice < 0 || voice >= MIX_VOICES || m->v[voice].half == !!on) return;
    m->v[voice].half = !!on;
    voice_calc_pan(m, &m->v[voice]);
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

/* Resampler: 16.16 position, interpolation chosen by m->interp */
/* volume 0: the voice still runs (as Paula's DMA does), only position */
static void skip_voice(MixVoice *v, uint32_t frames)
{
    uint64_t adv = (uint64_t)v->step * frames + v->frac;
    uint64_t pos = v->pos + (adv >> 16);
    v->frac = (uint32_t)(adv & 0xffff);
    if (pos >= v->length) {
        if (v->nx_on) { take_next(v, pos - v->length); return; }
        if (v->loop_len) { pos = v->loop_start + (pos - v->loop_start) % v->loop_len; v->looped = 1; }
        else { v->active = 0; v->ended = 1; pos = 0; }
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

/* sample i of the voice's timeline: past the end a looping voice wraps into
 * its loop (and, backwards, below the loop start to the loop end); outside
 * the data of a one-shot sample it is silence */
static int32_t smp_at(const MixVoice *v, int64_t i)
{
    if ((v->rev || v->looped) && v->loop_len && i < (int64_t)v->loop_start)
        return v->data[v->loop_start + v->loop_len - 1 - (uint32_t)(((int64_t)v->loop_start - 1 - i) % v->loop_len)];
    if (i >= 0 && i < (int64_t)v->length) return v->data[i];
    if (i >= (int64_t)v->length && v->loop_len)
        return v->data[v->loop_start + (uint32_t)((i - v->loop_start) % v->loop_len)];
    return 0;
}

#if defined(__GNUC__)
#define MIX_INLINE static inline __attribute__((always_inline))
#define MIX_NOINLINE __attribute__((noinline))
#else
#define MIX_INLINE static inline
#define MIX_NOINLINE
#endif

/* value at index ip + f/65536 (f 0..65535). Inlined with a constant mode: each mode has its own mixing loop, with no call
 * and no choice to make at every sample (a call and a switch cost a 68020 more than the sample) */
MIX_INLINE int32_t interp(int mode, const MixVoice *v, uint32_t ip, uint32_t f, int tab)
{
    const int16_t *d = v->data;
    int fast;
    if (mode == MIX_INTERP_NEAREST) return d[ip];
    fast = ip >= MIX_SINC_HALF && ip + MIX_SINC_TAPS - MIX_SINC_HALF < v->length &&
           (!v->looped || ip >= v->loop_start + MIX_SINC_HALF);
    switch (mode) {
    case MIX_INTERP_NEAREST:
        return d[ip];
    case MIX_INTERP_LINEAR: {
        int32_t s0 = d[ip], s1 = fast ? d[ip + 1] : smp_at(v, (int64_t)ip + 1);
        return s0 + (((s1 - s0) * (int32_t)(f >> 1)) >> 15);
    }
    case MIX_INTERP_CUBIC: {                 /* Catmull-Rom, t in 11 bits (no 64-bit maths) */
        int32_t p0, p1 = d[ip], p2, p3, a, b, c, t = (int32_t)(f >> 5);
        if (fast) { p0 = d[ip - 1]; p2 = d[ip + 1]; p3 = d[ip + 2]; }
        else { p0 = smp_at(v, (int64_t)ip - 1); p2 = smp_at(v, (int64_t)ip + 1); p3 = smp_at(v, (int64_t)ip + 2); }
        a = -p0 + 3 * p1 - 3 * p2 + p3;
        b = 2 * p0 - 5 * p1 + 4 * p2 - p3;
        c = p2 - p0;
        return ((((((a * t) >> 11) + b) * t >> 11) + c) * t >> 12) + p1;
    }
    default: {                               /* windowed sinc */
        const int16_t *k = mix_sinc[tab][f >> 6];
        int32_t sum = 0;
        int j;
        if (fast) {
            const int16_t *x = d + ip - MIX_SINC_HALF;
            for (j = 0; j < MIX_SINC_TAPS; j++) sum += x[j] * k[j];
        } else {
            for (j = 0; j < MIX_SINC_TAPS; j++) sum += smp_at(v, (int64_t)ip - MIX_SINC_HALF + j) * k[j];
        }
        return (sum + (1 << (MIX_SINC_SHIFT - 1))) >> MIX_SINC_SHIFT;
    }
    }
}

/* the mode the mixer really plays: sinc without its tables is cubic, an unknown one is sinc */
static int interp_mode(const Mixer *m)
{
    if (m->interp == MIX_INTERP_NEAREST || m->interp == MIX_INTERP_LINEAR || m->interp == MIX_INTERP_CUBIC) return m->interp;
    return m->interp == MIX_INTERP_SINC && !mix_sinc ? MIX_INTERP_CUBIC : MIX_INTERP_SINC;
}

static int sinc_table(uint32_t step)
{
    int k;
    for (k = 0; k < MIX_SINC_TABLES - 1; k++)
        if (step <= mix_sinc_bound[k]) break;
    return k;
}

static void mix_voice_rev(Mixer *m, MixVoice *v, int32_t *acc, uint32_t frames, int idx)
{
    uint32_t pos = v->pos, frac = v->frac, step = v->step;
    int32_t lv = v->lvol, rv = v->rvol;
    int peak = m->peak[idx], tab = sinc_table(step);
    int mode = v->steps ? MIX_INTERP_NEAREST : interp_mode(m);
    if (pos >= v->length) pos = v->length - 1;
    while (frames--) {
        int32_t s;
        /* backwards the position is pos - frac */
        if (!frac || mode == MIX_INTERP_NEAREST) s = interp(mode, v, pos, 0, tab);
        else if (pos) s = interp(mode, v, pos - 1, 0x10000 - frac, tab);
        else { s = smp_at(v, 0); }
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

MIX_INLINE void mix_voice_mode(Mixer *m, MixVoice *v, int32_t *acc, uint32_t frames, int idx, const int mode)
{
    uint32_t pos = v->pos, frac = v->frac, step = v->step, end = v->length;
    int32_t lv = v->lvol, rv = v->rvol;
    int peak = m->peak[idx], tab = sinc_table(step);
    while (frames--) {
        int32_t s = interp(mode, v, pos, frac, tab);
        if (s > peak) peak = s; else if (-s > peak) peak = -s;
        if (mode == MIX_INTERP_NEAREST || mode == MIX_INTERP_LINEAR) {   /* s and the volumes fit 16 bits: the short product */
            acc[0] += ((int16_t)s * (int16_t)lv) >> 11;     /* 64*32 = 2048 -> unity */
            acc[1] += ((int16_t)s * (int16_t)rv) >> 11;
        } else {                      /* cubic and sinc can overshoot */
            acc[0] += (s * lv) >> 11;
            acc[1] += (s * rv) >> 11;
        }
        acc += 2;
        frac += step;
        pos += frac >> 16;
        frac &= 0xffff;
        if (pos >= end) {
            if (v->nx_on) {
                if (!take_next(v, pos - end)) { pos = 0; break; }
                pos = v->pos; end = v->length;
            } else if (v->loop_len) {
                while (pos >= end) pos -= v->loop_len;
                v->looped = 1;
            } else { v->active = 0; v->ended = 1; break; }
        }
    }
    v->pos = pos; v->frac = frac;
    m->peak[idx] = peak;
}

/* one function for each mode, not inlined: gcc would join them again into one loop that chooses at every sample */
#define MIX_LOOP(name, mode) \
    static MIX_NOINLINE void name(Mixer *m, MixVoice *v, int32_t *acc, uint32_t frames, int idx) { mix_voice_mode(m, v, acc, frames, idx, mode); }
MIX_LOOP(mix_nearest, MIX_INTERP_NEAREST)
MIX_LOOP(mix_linear, MIX_INTERP_LINEAR)
MIX_LOOP(mix_cubic, MIX_INTERP_CUBIC)
MIX_LOOP(mix_sinc_voice, MIX_INTERP_SINC)

static void mix_voice(Mixer *m, MixVoice *v, int32_t *acc, uint32_t frames, int idx)
{
    switch (v->steps ? MIX_INTERP_NEAREST : interp_mode(m)) {
    case MIX_INTERP_NEAREST: mix_nearest(m, v, acc, frames, idx); break;
    case MIX_INTERP_LINEAR:  mix_linear(m, v, acc, frames, idx); break;
    case MIX_INTERP_CUBIC:   mix_cubic(m, v, acc, frames, idx); break;
    default:                 mix_sinc_voice(m, v, acc, frames, idx); break;
    }
}

void mixer_render(Mixer *m, int16_t *out, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames > m->acc_frames ? m->acc_frames : frames, i;
        int32_t *acc = m->acc;
        /* out = acc * master/128 * gain/100, in 32 bits: k <= 2048, |acc >> 2| < 2^20 */
        int32_t k = m->master * (m->gain > 0 ? m->gain : 100) * 4 / 100;
        memset(acc, 0, n * 2 * sizeof(int32_t));
        {   /* the voices sent to the echo, the echo, then the dry ones */
            int pass;
            for (pass = 0; pass < 2; pass++) {
                for (i = 0; i < MIX_VOICES; i++)
                    if (m->v[i].active && m->v[i].step && (m->echo_type ? m->v[i].dry : 0) == pass) {
                        if (m->v[i].rev) {
                            if (m->v[i].vol) mix_voice_rev(m, &m->v[i], acc, n, (int)i);
                            else skip_voice_rev(&m->v[i], n);
                        } else if (m->v[i].vol) mix_voice(m, &m->v[i], acc, n, (int)i);
                        else skip_voice(&m->v[i], n);
                    }
                if (pass) break;
                if (m->echo_type == 3) apply_echo_snes(m, acc, n);
                else if (m->echo_type) apply_echo(m, acc, n);
            }
        }
        if (m->med_sep) apply_med_sep(m, acc, n);
        for (i = 0; i < MIX_STREAMS; i++)
            if (m->stream_fn[i]) m->stream_fn[i](m->stream_ud[i], acc, n);
        for (i = 0; i < n * 2; i++) out[i] = clip16(((acc[i] >> 2) * k) >> 7);   /* master 64, gain 100: /2 */
        out += n * 2;
        frames -= n;
    }
}
