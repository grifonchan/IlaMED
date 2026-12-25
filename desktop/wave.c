/*
 * IlaMED desktop - a sample's wave on screen, shared by the Sample Editor and the Instrument fine tune window:
 * drawing (with the range, the loop and where the sound is playing), zoom with the wheel, and the loop's two
 * markers dragged with the mouse, as in Audacity: while the sample plays over and over the sound follows them.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "wave.h"
#include "sampleops.h"
#include <stdio.h>

static uint32_t x2fr(Rect wr, const Sample *s, const WaveView *v, int x)
{
    int64_t f;
    if (x < wr.x) x = wr.x;
    if (x > wr.x + wr.w) x = wr.x + wr.w;
    f = v->vs + (int64_t)(x - wr.x) * v->vlen / (wr.w ? wr.w : 1);
    if (f > (int64_t)s->length) f = s->length;
    return (uint32_t)f;
}

static int fr2x(Rect wr, const WaveView *v, uint32_t f) { return wr.x + (int)(((int64_t)f - v->vs) * wr.w / (v->vlen ? v->vlen : 1)); }

uint32_t wave_frame_at(Rect wr, const Sample *s, const WaveView *v, int x) { return x2fr(wr, s, v, x); }
int wave_x_of(Rect wr, const WaveView *v, uint32_t f) { return fr2x(wr, v, f); }

void wave_all(WaveView *v, const Sample *s) { v->vs = 0; v->vlen = s->length ? s->length : 1; }

void wave_draw(Rect wr, const Sample *s, WaveView *v, uint32_t a, uint32_t b, long play)
{
    int i, mid = wr.y + wr.h / 2, prev_y = 0;
    if (v->vlen == 0 || v->vs + v->vlen > (s->length ? s->length : 1)) wave_all(v, s);
    ui_fill(wr.x, wr.y, wr.w, wr.h, PEN_ED_BG);
    ui_bevel(wr.x - 1, wr.y - 1, wr.w + 2, wr.h + 2, 1);
    if (a > b) { uint32_t t = a; a = b; b = t; }
    if (a != b) {
        int x0 = fr2x(wr, v, a), x1 = fr2x(wr, v, b);
        if (x0 < wr.x) x0 = wr.x;
        if (x1 > wr.x + wr.w) x1 = wr.x + wr.w;
        if (x1 > x0) ui_fill(x0, wr.y, x1 - x0, wr.h, PEN_ED_PLAY);
    }
    if (s->loop_len && s->data) {             /* the loop shaded, so it reads at a glance */
        int x0 = fr2x(wr, v, s->loop_start), x1 = fr2x(wr, v, s->loop_start + s->loop_len);
        if (x0 < wr.x) x0 = wr.x;
        if (x1 > wr.x + wr.w) x1 = wr.x + wr.w;
        for (i = x0; i < x1; i += 2) ui_vline(i, wr.y, 2, PEN_ED_BEAT);
    }
    ui_hline(wr.x, mid, wr.w, PEN_DARK);
    if (!s->data || !s->length) { ui_text(wr.x + 8, wr.y + 8, PEN_ED_TEXT, -1, "(no sample)"); return; }
    for (i = 0; i < wr.w; i++) {
        uint32_t f0 = v->vs + (uint32_t)((uint64_t)v->vlen * i / wr.w), f1 = v->vs + (uint32_t)((uint64_t)v->vlen * (i + 1) / wr.w), k, st;
        int mn = 32767, mx = -32768, y0, y1, s_last;
        if (f1 <= f0) f1 = f0 + 1;
        if (f0 >= s->length) break;
        if (f1 > s->length) f1 = s->length;
        st = f1 - f0 > 256 ? (f1 - f0) / 256 : 1;
        for (k = f0; k < f1; k += st) { int x = s->data[k]; if (x < mn) mn = x; if (x > mx) mx = x; }
        s_last = s->data[f1 - 1];
        y0 = mid - mx * (wr.h / 2 - 1) / 32768;
        y1 = mid - mn * (wr.h / 2 - 1) / 32768;
        if (i > 0) { if (prev_y < y0) y0 = prev_y; if (prev_y > y1) y1 = prev_y; }   /* steep edges without gaps */
        prev_y = mid - s_last * (wr.h / 2 - 1) / 32768;
        ui_vline(wr.x + i, y0, y1 - y0 + 1, PEN_GREEN);
    }
    if (s->loop_len) {
        int lx = fr2x(wr, v, s->loop_start), rx = fr2x(wr, v, s->loop_start + s->loop_len) - 1;
        if (lx >= wr.x && lx < wr.x + wr.w) { ui_vline(lx, wr.y, wr.h, PEN_CURSOR); ui_fill(lx, wr.y, 5, 5, PEN_CURSOR); }
        if (rx >= wr.x && rx < wr.x + wr.w) { ui_vline(rx, wr.y, wr.h, PEN_CURSOR); ui_fill(rx - 4, wr.y, 5, 5, PEN_CURSOR); }
    }
    if (play >= 0) {
        int px = fr2x(wr, v, (uint32_t)play);
        if (px >= wr.x && px < wr.x + wr.w) ui_vline(px, wr.y, wr.h, PEN_RED);
    }
}

int wave_zoom(Rect wr, const Sample *s, WaveView *v)
{
    uint32_t f;
    uint64_t nl;
    if (!ui_hit(wr) || !ui_in.wheel || !s->length) return 0;
    f = x2fr(wr, s, v, ui_in.mx);
    nl = ui_in.wheel > 0 ? v->vlen / 2 : (uint64_t)v->vlen * 2;
    if (nl < 32) nl = 32;
    if (nl > s->length) nl = s->length;
    v->vs = f > nl * (uint64_t)(ui_in.mx - wr.x) / wr.w ? f - (uint32_t)(nl * (uint64_t)(ui_in.mx - wr.x) / wr.w) : 0;
    v->vlen = (uint32_t)nl;
    if (v->vs + v->vlen > s->length) v->vs = s->length - v->vlen;
    ui_in.wheel = 0;
    return 1;
}

int wave_loop_mouse(Rect wr, Sample *s, WaveView *v, int *changed)
{
    *changed = 0;
    if (v->drag) {
        uint32_t f, end = s->loop_start + s->loop_len;
        if (!ui_in.down) { v->drag = 0; return 1; }
        f = x2fr(wr, s, v, ui_in.mx);
        if (v->drag == 1) {                   /* the start: the end stays */
            if (f + 2 > end) f = end - 2;
            if (f != s->loop_start) { s->loop_len = end - f; s->loop_start = f; *changed = 1; }
        } else {                              /* the end */
            if (f < s->loop_start + 2) f = s->loop_start + 2;
            if (f > s->length) f = s->length;
            if (f - s->loop_start != s->loop_len) { s->loop_len = f - s->loop_start; *changed = 1; }
        }
        ui_in.consumed = 1;
        return 1;
    }
    if (s->loop_len && ui_hit(wr) && ui_in.pressed && !ui_in.consumed) {
        const int lx = fr2x(wr, v, s->loop_start), rx = fr2x(wr, v, s->loop_start + s->loop_len) - 1;
        const int dl = ui_in.mx > lx ? ui_in.mx - lx : lx - ui_in.mx, dr = ui_in.mx > rx ? ui_in.mx - rx : rx - ui_in.mx;
        if (dl <= 4 || dr <= 4) {
            v->drag = dr < dl ? 2 : 1;
            ui_in.consumed = 1;
            return 1;
        }
    }
    return 0;
}

void wave_zoom_by(WaveView *v, const Sample *s, int in)
{
    uint64_t nl = in ? v->vlen / 2 : (uint64_t)v->vlen * 2;
    uint32_t mid = v->vs + v->vlen / 2;
    if (!s->length) return;
    if (nl < 32) nl = 32;
    if (nl > s->length) nl = s->length;
    v->vs = mid > nl / 2 ? mid - (uint32_t)(nl / 2) : 0;
    v->vlen = (uint32_t)nl;
    if (v->vs + v->vlen > s->length) v->vs = s->length - v->vlen;
}

void wave_scroll(Rect sc, const Sample *s, WaveView *v)
{
    ui_fill(sc.x, sc.y, sc.w, sc.h, PEN_DARK);
    if (!s->length) return;
    {
        int kx = sc.x + (int)((uint64_t)v->vs * sc.w / s->length), kw = (int)((uint64_t)v->vlen * sc.w / s->length);
        if (kw < 8) kw = 8;
        ui_fill(kx, sc.y, kw, sc.h, PEN_BG);
        ui_bevel(kx, sc.y, kw, sc.h, 0);
    }
    if (ui_in.down && ui_hit(sc) && !v->drag) {
        int64_t c = (int64_t)(ui_in.mx - sc.x) * s->length / sc.w - v->vlen / 2;
        if (c < 0) c = 0;
        if (c + v->vlen > s->length) c = s->length - v->vlen;
        v->vs = (uint32_t)c;
        ui_in.consumed = 1;
    }
}

int wave_loop_click(Rect wr, Sample *s, WaveView *v, int left_too)
{
    if (!s->data || !s->length || !ui_hit(wr) || ui_in.consumed) return 0;
    if (ui_in.rpressed) { ui_in.consumed = 1; return smp_loop_set(s, 1, x2fr(wr, s, v, ui_in.mx)); }
    if (left_too && ui_in.pressed) { ui_in.consumed = 1; return smp_loop_set(s, 0, x2fr(wr, s, v, ui_in.mx)); }
    return 0;
}

int wave_loop_key(Sample *s, const SDL_KeyboardEvent *e)
{
    const SDL_Keymod m = e->mod;
    const int end = (m & SDL_KMOD_SHIFT) != 0, zero = (m & SDL_KMOD_CTRL) != 0;
    int dir;
    uint32_t at, to;
    if (e->key == SDLK_LEFT) dir = -1;
    else if (e->key == SDLK_RIGHT) dir = 1;
    else return 0;
    if (!s->data || s->length < 4) return 1;
    at = s->loop_len ? (end ? s->loop_start + s->loop_len : s->loop_start) : (end ? s->length : 0);
    if (zero) to = smp_zero_cross(s, at, dir);
    else to = dir < 0 ? (at ? at - 1 : 0) : at + 1;
    smp_loop_set(s, end, to);
    return 2;
}
