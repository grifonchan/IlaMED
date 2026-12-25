/* IlaMED for FamiOS - a sample's wave on screen, shared by the Sample Editor and the Instrument fine tune view: the
 * drawing (with the range, the loop and its two markers), zoom and the scroll bar, the loop's points set by the mouse
 * (markers dragged, clicks) and the cursor keys (a frame, or the next rising zero crossing with Ctrl), and the line of
 * the frame playing, as in Audacity: while the sample plays over and over the sound follows the loop as it moves.
 *
 * The sound is the player's audition voice (core player_audition): the loop is given to it only when it plays the
 * frames of the instrument being edited, so that one view does not take over what the other plays.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_offscreen.h"
#include "core/core_params.h"
#include "core/core_keys.h"
#include <devices/inputevent.h>
#include "sampleops.h"
#include "ilamed.h"

int audition_plays(const Instrument *in)
{
    const MixVoice *const v = &app.mix.v[PLAYER_AUDITION_VOICE];
    return in && in->smp.data && v->active && v->data == in->smp.data;
}

void audition_loop(const Instrument *in, int continuous)
{
    if (audition_plays(in)) player_audition_loop(&app.player, in, continuous);
}

void wave_all(struct WaveView *v, const Sample *s)
{
    v->vs = 0;
    v->vlen = s->length ? s->length : 1;
}

static LONG column_of(const struct WaveView *v, ULONG frame)
{
    const LONG wide = v->right - v->left + 1;
    if (frame <= v->vs) return 0;
    return (LONG)((unsigned long long)(frame - v->vs) * wide / (v->vlen ? v->vlen : 1));
}

ULONG wave_frame(const struct WaveView *v, const Sample *s, LONG x)
{
    const LONG wide = v->right - v->left + 1;
    long long f;
    if (x < v->left) x = v->left;
    if (x > v->right) x = v->right;
    f = (long long)v->vs + (long long)(x - v->left) * v->vlen / (wide ? wide : 1);
    if (f > (long long)s->length) f = s->length;
    return (ULONG)f;
}

/* the line of the frame playing, drawn and taken away by complementing (nothing else is drawn again) */
static void cursor_flip(const struct WaveView *v, LONG x)
{
    struct RastPort *const rp = app.rp;
    SetDrMd(rp, COMPLEMENT);
    Move(rp, x, v->top);
    Draw(rp, x, v->bottom);
    SetDrMd(rp, JAM1);
}

void wave_cursor(struct WaveView *v, const Instrument *in)
{
    LONG x = -1;
    if (!app.window || v->right - v->left < 16 || v->bottom - v->top < 16) return;
    if (audition_plays(in)) {
        long pos;
        audio_lock();
        pos = player_audition_pos(&app.player);
        audio_unlock();
        if (pos >= (long)v->vs && pos < (long)(v->vs + v->vlen)) x = v->left + column_of(v, (ULONG)pos);
    }
    if (x == v->cursor) return;
    if (v->cursor >= 0) cursor_flip(v, v->cursor);
    if (x >= 0) cursor_flip(v, x);
    v->cursor = x;
}

void wave_draw(struct WaveView *v, struct Offscreen *back, const Instrument *in, ULONG a, ULONG b, const char *empty)
{
    const Sample *const s = &in->smp;
    const LONG left = v->left, right = v->right, top = v->top, bottom = v->bottom;
    const LONG wide = right - left + 1, mid = (top + bottom) / 2, half = (bottom - top) / 2 - 1;
    int off;
    struct RastPort *rp;
    LONG i, prev = mid;
    v->cursor = -1;
    if (bottom - top < 16 || wide < 16) return;
    if (v->vlen == 0 || v->vs + v->vlen > (s->length ? s->length : 1)) wave_all(v, s);
    off = offscreen_fit(back, app.window, right + 1, bottom + 1);
    rp = off ? offscreen_port(back) : app.rp;
    if (a > b) { const ULONG t = a; a = b; b = t; }
    draw_fill(rp, left, top, right, bottom, pen_shade);
    if (a != b) {
        LONG x0 = left + column_of(v, a), x1 = left + column_of(v, b);
        if (x1 > right) x1 = right;
        if (x1 >= x0) draw_fill(rp, x0, top, x1, bottom, pen_line);
    }
    draw_rule(rp, left, mid, right, mid, pen_dim);
    if (s->data && s->length) {
        for (i = 0; i < wide; ++i) {
            ULONG f0 = v->vs + (ULONG)((unsigned long long)v->vlen * i / wide), f1 = v->vs + (ULONG)((unsigned long long)v->vlen * (i + 1) / wide), k, step;
            LONG low = 32767, high = -32768, y0, y1;
            if (f1 <= f0) f1 = f0 + 1;
            if (f0 >= s->length) break;
            if (f1 > s->length) f1 = s->length;
            step = f1 - f0 > 256 ? (f1 - f0) / 256 : 1;
            for (k = f0; k < f1; k += step) {
                const LONG x = s->data[k];
                if (x < low) low = x;
                if (x > high) high = x;
            }
            y0 = mid - high * half / 32768, y1 = mid - low * half / 32768;
            if (i) { if (prev < y0) y0 = prev; if (prev > y1) y1 = prev; }
            prev = mid - s->data[f1 - 1] * half / 32768;
            draw_rule(rp, left + i, y0, left + i, y1, pen_text);      /* the text pen: it stands out on the shade in every look (accent may be the shade itself) */
        }
        if (s->loop_len) {          /* the markers, with a handle at the top to take them by */
            const LONG lx = left + column_of(v, s->loop_start), rx = left + column_of(v, s->loop_start + s->loop_len) - 1;
            const ULONG pen = theme_warning();
            if (lx >= left && lx <= right) {
                draw_rule(rp, lx, top, lx, bottom, pen);
                draw_fill(rp, lx, top, lx + 4 < right ? lx + 4 : right, top + 4, pen);
            }
            if (rx >= left && rx <= right) {
                draw_rule(rp, rx, top, rx, bottom, pen);
                draw_fill(rp, rx - 4 > left ? rx - 4 : left, top, rx, top + 4, pen);
            }
        }
    } else if (empty) {
        if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
        SetDrMd(rp, JAM1);
        draw_text(rp, empty, left + ui_gap(8), top, bottom - top + 1, wide - ui_gap(16), pen_text);
    }
    if (off) offscreen_show(back, app.window, left, top, right, bottom);
    wave_cursor(v, in);
}

int wave_grab(struct WaveView *v, const Sample *s, LONG x, LONG y)
{
    LONG lx, rx, dl, dr;
    v->drag = 0;
    if (!s->loop_len || !s->length || x < v->left || x > v->right || y < v->top || y > v->bottom) return 0;
    lx = v->left + column_of(v, s->loop_start), rx = v->left + column_of(v, s->loop_start + s->loop_len) - 1;
    dl = x > lx ? x - lx : lx - x, dr = x > rx ? x - rx : rx - x;
    if (dl > ui_gap(4) && dr > ui_gap(4)) return 0;
    v->drag = dr < dl ? 2 : 1;
    return 1;
}

int wave_drag(struct WaveView *v, Sample *s, LONG x)
{
    if (!v->drag) return 0;
    return smp_loop_set(s, v->drag - 1, x >= v->right ? v->vs + v->vlen : wave_frame(v, s, x));
}

int wave_loop_point(Instrument *in, int which, ULONG frame, int continuous)
{
    int changed;
    audio_lock();
    changed = smp_loop_set(&in->smp, which, frame);
    if (changed) audition_loop(in, continuous);
    audio_unlock();
    return changed;
}

int wave_loop_key(Instrument *in, UWORD code, UWORD qualifier, int continuous)
{
    const Sample *const s = &in->smp;
    const int dir = code == RAW_RIGHT ? 1 : -1, end = (qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    ULONG at;
    if (code != RAW_LEFT && code != RAW_RIGHT) return 0;
    if (!s->data || s->length < 2) return 1;
    at = s->loop_len ? (end ? s->loop_start + s->loop_len : s->loop_start) : (end ? s->length : 0);
    if (qualifier & IEQUALIFIER_CONTROL) at = smp_zero_cross(s, at, dir);
    else if (dir > 0) ++at;
    else if (at) --at;
    return wave_loop_point(in, end, at, continuous) ? 2 : 1;
}

void wave_zoom(struct WaveView *v, const Sample *s, int in, LONG x)
{
    const LONG wide = v->right - v->left + 1;
    ULONG nl, f, before;
    if (!s->length || wide < 1) return;
    if (x < v->left || x > v->right) x = v->left + wide / 2;      /* not over the wave: at its middle */
    f = wave_frame(v, s, x);
    nl = in ? v->vlen / 2 : (v->vlen > s->length / 2 ? s->length : v->vlen * 2);
    if (nl < 32) nl = 32;
    if (nl > s->length) nl = s->length;
    before = (ULONG)((unsigned long long)nl * (x - v->left) / wide);   /* the frame under the pointer stays there */
    v->vs = f > before ? f - before : 0;
    v->vlen = nl;
    if (v->vs + v->vlen > s->length) v->vs = s->length - v->vlen;
}

void wave_bar_draw(struct WaveView *v, const Sample *s, LONG top, LONG bottom)
{
    struct ScrollBar *const bar = &v->bar;
    bar->left = v->left, bar->right = v->right, bar->top = top, bar->bottom = bottom, bar->down = 0;
    bar->total = s->length ? s->length : 1, bar->shown = v->vlen > bar->total ? bar->total : v->vlen, bar->first = v->vs;
    draw_fill(app.rp, bar->left, bar->top, bar->right, bar->bottom, pen_back);
    scrollbar_draw(app.rp, bar);
}

static int bar_moved(struct WaveView *v, const Sample *s)
{
    v->vs = v->bar.first;
    if (v->vs + v->vlen > s->length) v->vs = s->length > v->vlen ? s->length - v->vlen : 0;
    return 1;
}
int wave_bar_press(struct WaveView *v, const Sample *s, LONG x, LONG y)
{
    return scrollbar_hit(&v->bar, x, y) && scrollbar_press(&v->bar, x, y) && bar_moved(v, s);
}
int wave_bar_drag(struct WaveView *v, const Sample *s, LONG x, LONG y)
{
    return v->bar.dragging && scrollbar_drag(&v->bar, x, y) && bar_moved(v, s);
}

int loop_values_asked(const Sample *s, ULONG *start, ULONG *len)
{
    static struct ParamPanel panel;
    if (!s->length) return 0;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Loop";
    panel.intro = "Where the loop starts, and how long it is (0: no loop), in frames.";
    panel.button = "Set";
    panel.fields[0].name = "Start", panel.fields[0].help = "The first frame of the loop";
    panel.fields[0].least = 0, panel.fields[0].most = (LONG)s->length - 1, panel.fields[0].first = (LONG)s->loop_start;
    panel.fields[0].value = (LONG)s->loop_start;
    panel.fields[1].name = "Length", panel.fields[1].help = "Frames in the loop; 0 for none";
    panel.fields[1].least = 0, panel.fields[1].most = (LONG)s->length, panel.fields[1].first = (LONG)s->loop_len;
    panel.fields[1].value = (LONG)s->loop_len;
    panel.count = 2;
    if (!params_ask(app.screen, app.info, &panel)) return 0;
    *start = (ULONG)panel.fields[0].value, *len = (ULONG)panel.fields[1].value;
    return 1;
}
