/*
 * IlaMED - a sample's wave drawn in a window, shared by the Sample Editor and the Instrument fine tune window:
 * the wave, the range, the loop shaded with its two markers (dragged with the mouse, as in Audacity: while the
 * sample plays over and over the sound follows them), and where the sound is playing (a complemented line, so
 * that it moves without drawing the wave again).
 * License: GPL-2.0-or-later
 */
#include "wave.h"
#include "sampleops.h"
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <devices/inputevent.h>

void wave_all(AWave *v, const Sample *s) { v->vs = 0; v->vlen = s->length ? s->length : 1; }

/* frame f at x; outside the view: off the rect */
static LONG fr2x(const AWave *v, uint32_t f)
{
    return v->x + (LONG)(((int64_t)f - v->vs) * v->w / (v->vlen ? v->vlen : 1));
}

uint32_t wave_frame(const AWave *v, const Sample *s, WORD x)
{
    uint64_t f;
    if (x < v->x) x = v->x;
    if (x > v->x + v->w) x = v->x + v->w;
    f = v->vs + (uint64_t)(x - v->x) * v->vlen / (v->w ? v->w : 1);
    return f > s->length ? s->length : (uint32_t)f;
}

BOOL wave_inside(const AWave *v, WORD mx, WORD my) { return mx >= v->x && mx < v->x + v->w && my >= v->y && my < v->y + v->h; }

static void vline(struct RastPort *rp, LONG x, WORD y, WORD h) { Move(rp, x, y); Draw(rp, x, y + h - 1); }

void wave_draw(struct RastPort *rp, AWave *v, const Sample *s, uint32_t a, uint32_t b)
{
    WORD i, mid = v->y + v->h / 2, half = v->h / 2 - 1;
    LONG x0, x1;
    if (v->w <= 0 || v->h <= 0) return;
    if (v->vlen == 0 || v->vs + v->vlen > (s->length ? s->length : 1)) wave_all(v, s);
    v->cur_x = -1;
    SetDrMd(rp, JAM1);
    SetAPen(rp, PEN_ED_BG);
    RectFill(rp, v->x, v->y, v->x + v->w - 1, v->y + v->h - 1);
    if (a > b) { uint32_t t = a; a = b; b = t; }
    if (a != b) {
        x0 = fr2x(v, a); x1 = fr2x(v, b);
        if (x0 < v->x) x0 = v->x;
        if (x1 > v->x + v->w) x1 = v->x + v->w;
        if (x1 <= x0 && x0 < v->x + v->w) x1 = x0 + 1;          /* a range thinner than a pixel: still seen */
        SetAPen(rp, PEN_ED_PLAY);
        if (x1 > x0) RectFill(rp, x0, v->y, x1 - 1, v->y + v->h - 1);
    }
    if (s->loop_len && s->data) {             /* the loop shaded, so it reads at a glance */
        x0 = fr2x(v, s->loop_start); x1 = fr2x(v, s->loop_start + s->loop_len);
        if (x0 < v->x) x0 = v->x;
        if (x1 > v->x + v->w) x1 = v->x + v->w;
        SetAPen(rp, PEN_ED_BEAT);
        for (; x0 < x1; x0 += 2) vline(rp, x0, v->y, v->h);
    }
    SetAPen(rp, PEN_DARK);
    Move(rp, v->x, mid); Draw(rp, v->x + v->w - 1, mid);
    if (s->data && s->length) {
        SetAPen(rp, PEN_GREEN);
        for (i = 0; i < v->w; i++) {
            uint32_t k, step, f0 = v->vs + (uint32_t)((uint64_t)v->vlen * i / v->w), f1 = v->vs + (uint32_t)((uint64_t)v->vlen * (i + 1) / v->w);
            int mn = 32767, mx = -32768;
            if (f1 <= f0) f1 = f0 + 1;
            if (f0 >= s->length) break;
            if (f1 > s->length) f1 = s->length;
            step = f1 - f0 > 256 ? (f1 - f0) / 256 : 1;
            for (k = f0; k < f1; k += step) { int d = s->data[k]; if (d < mn) mn = d; if (d > mx) mx = d; }
            Move(rp, v->x + i, mid - mx * half / 32768);
            Draw(rp, v->x + i, mid - mn * half / 32768);
        }
        if (s->loop_len) {                    /* the markers, with a handle at the top to take them by */
            x0 = fr2x(v, s->loop_start); x1 = fr2x(v, s->loop_start + s->loop_len) - 1;
            SetAPen(rp, PEN_CURSOR);
            if (x0 >= v->x && x0 < v->x + v->w) { vline(rp, x0, v->y, v->h); RectFill(rp, x0, v->y, x0 + 4 < v->x + v->w ? x0 + 4 : x0, v->y + 4); }
            if (x1 >= v->x && x1 < v->x + v->w) { vline(rp, x1, v->y, v->h); RectFill(rp, x1 - 4 >= v->x ? x1 - 4 : x1, v->y, x1, v->y + 4); }
        }
    } else draw_text(rp, v->x + 8, mid - 4, PEN_ED_TEXT, PEN_ED_BG, "(no sample)", 11);
    draw_bevel(rp, v->x - 1, v->y - 1, v->w + 2, v->h + 2, TRUE);
}

BOOL wave_grab(AWave *v, const Sample *s, WORD mx, WORD my)
{
    LONG lx, rx, dl, dr;
    if (!s->loop_len || !wave_inside(v, mx, my)) return FALSE;
    lx = fr2x(v, s->loop_start); rx = fr2x(v, s->loop_start + s->loop_len) - 1;
    dl = mx > lx ? mx - lx : lx - mx;
    dr = mx > rx ? mx - rx : rx - mx;
    if (lx < v->x || lx >= v->x + v->w) dl = 99;      /* only a marker in sight */
    if (rx < v->x || rx >= v->x + v->w) dr = 99;
    if (dl > 4 && dr > 4) return FALSE;
    v->drag = dr < dl ? 2 : 1;
    return TRUE;
}

/* a loop point moved (0 the start, 1 the end): the sound playing over and over follows it, if it is this sample's */
BOOL wave_set(Instrument *in, int which, uint32_t to, int continuous)
{
    BOOL moved;
    app_lock();
    moved = smp_loop_set(&in->smp, which, to) != 0;
    if (moved && app.mix.v[PLAYER_AUDITION_VOICE].data == in->smp.data) player_audition_loop(&app.player, in, continuous);
    app_unlock();
    return moved;
}

BOOL wave_drag(AWave *v, Instrument *in, WORD mx, int continuous)
{
    if (!v->drag) return FALSE;
    return wave_set(in, v->drag - 1, wave_frame(v, &in->smp, mx), continuous);
}

BOOL wave_click(AWave *v, Instrument *in, int which, WORD mx, int continuous)
{
    v->drag = (BYTE)(which + 1);              /* held, it goes on moving with the pointer */
    return wave_set(in, which, wave_frame(v, &in->smp, mx), continuous);
}

int wave_key(Instrument *in, UWORD code, UWORD qual, int continuous)
{
    const Sample *s = &in->smp;
    int dir, which = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    uint32_t at, to;
    if (code == 0x4F) dir = -1;               /* cursor left */
    else if (code == 0x4E) dir = 1;           /* cursor right */
    else return -1;
    if (!s->data || s->length < 2) return 0;
    at = s->loop_len ? (which ? s->loop_start + s->loop_len : s->loop_start) : (which ? s->length : 0);
    if (qual & IEQUALIFIER_CONTROL) to = smp_zero_cross(s, at, dir);
    else to = dir < 0 ? (at ? at - 1 : 0) : at + 1;
    return wave_set(in, which, to, continuous);
}

/* the zoom: dir > 0 in, < 0 out, about the frame at x (-1 = the middle of the view) */
void wave_zoom(AWave *v, const Sample *s, int dir, LONG x)
{
    uint32_t f, nl;
    uint64_t off;
    if (!s->length) return;
    if (x < v->x || x >= v->x + v->w) x = v->x + v->w / 2;
    f = wave_frame(v, s, (WORD)x);
    nl = dir > 0 ? v->vlen / 2 : v->vlen * 2;
    if (nl < 32) nl = 32;
    if (nl > s->length) nl = s->length;
    off = (uint64_t)nl * (uint32_t)(x - v->x) / (v->w ? v->w : 1);   /* the frame stays under x */
    v->vs = f > off ? f - (uint32_t)off : 0;
    v->vlen = nl;
    if (v->vs + v->vlen > s->length) v->vs = s->length - v->vlen;
}

/* GadTools scrollers count in 16 bits: long samples are scaled down by a shift */
static int scroll_shift(const Sample *s)
{
    int sh = 0;
    while ((s->length >> sh) > 32767) sh++;
    return sh;
}

void wave_scroller(struct Window *win, struct Gadget *g, const AWave *v, const Sample *s)
{
    int sh = scroll_shift(s);
    ULONG tot = s->length >> sh, vis = v->vlen >> sh;
    if (!g) return;
    GT_SetGadgetAttrs(g, win, NULL, GTSC_Total, tot ? tot : 1, GTSC_Visible, vis ? vis : 1, GTSC_Top, v->vs >> sh, TAG_END);
}

void wave_scrolled(AWave *v, const Sample *s, UWORD top)
{
    uint32_t vs = (uint32_t)top << scroll_shift(s);
    if (vs + v->vlen > s->length) vs = s->length > v->vlen ? s->length - v->vlen : 0;
    v->vs = vs;
}

BOOL wave_wheel(AWave *v, const Sample *s, UWORD code, WORD mx)
{
    if (code == 0x7A || code == 0x7B) { wave_zoom(v, s, code == 0x7A ? 1 : -1, mx); return TRUE; }
    return FALSE;
}

void wave_rmb(struct Window *win, const AWave *v, WORD mx, WORD my)
{
    BOOL in = wave_inside(v, mx, my) || v->drag;     /* never changed while a button is held on the wave */
    if (in == ((win->Flags & WFLG_RMBTRAP) != 0)) return;
    Forbid();
    if (in) win->Flags |= WFLG_RMBTRAP; else win->Flags &= ~WFLG_RMBTRAP;
    Permit();
}

long wave_play_pos(const Sample *s)
{
    const MixVoice *mv = &app.mix.v[PLAYER_AUDITION_VOICE];
    long p = -1;
    app_lock();
    if (mv->active && s->data && mv->data == s->data) p = (long)mv->pos;
    app_unlock();
    return p;
}

void wave_cursor(struct RastPort *rp, AWave *v, long play)
{
    LONG px = -1;
    if (play >= 0) { px = fr2x(v, (uint32_t)play); if (px < v->x || px >= v->x + v->w) px = -1; }
    if (px == v->cur_x) return;
    SetDrMd(rp, COMPLEMENT);
    if (v->cur_x >= 0) vline(rp, v->cur_x, v->y, v->h);
    if (px >= 0) vline(rp, px, v->y, v->h);
    SetDrMd(rp, JAM1);
    v->cur_x = (WORD)px;
}
