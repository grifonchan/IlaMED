/*
 * IlaMED - Sample Editor window (current instrument)
 *
 * Waveform with zoom and scroll; drag with the mouse to select a range
 * (Shift-click extends it). Edit operations work on the range, or on the
 * whole sample when nothing is selected. One level of undo (Undo again =
 * redo). Editing a chip instrument turns it into a plain sample.
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "sampleops.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

enum {
    E_SCROLL = 1, E_ZIN, E_ZOUT, E_ZALL, E_ZRANGE,
    E_PLAY, E_PLAYR, E_STOP, E_CUT, E_COPY, E_PASTE, E_DELETE, E_CROP,
    E_REVERSE, E_NORM, E_FADEIN, E_FADEOUT, E_SILENCE, E_GAINV, E_GAIN, E_DC, E_UNDO,
    E_LOOPSET, E_LOOPOFF, E_RATEV, E_RESAMPLE, E_TO8, E_INFO, E_COUNT
};

static struct Gadget *gad[E_COUNT];
static WORD wx, wy, ww, wh;               /* waveform rect */
static uint32_t vs, vlen;                 /* view start / length (frames) */
static uint32_t sa, sb;                   /* selection [sa, sb), sa == sb: none */
static int dragging;
static uint32_t drag_anchor;
static SmpClip clip;
static SmpUndo undo;
static int undo_instr = -1;
static long gain_pc = 150, new_rate = 22050;
static char info[128];
static int last_instr = -1;

static struct Gadget *mk(struct Gadget *prev, ULONG kind, WORD x, WORD y, WORD w, WORD h,
                         const char *label, UWORD id, ULONG flags, ULONG tag1, ...)
{
    struct NewGadget ng;
    struct Gadget *g;
    va_list ap;
    ULONG tags[24];
    int n = 0;
    memset(&ng, 0, sizeof(ng));
    ng.ng_LeftEdge = x; ng.ng_TopEdge = y; ng.ng_Width = w; ng.ng_Height = h;
    ng.ng_GadgetText = (UBYTE *)label; ng.ng_TextAttr = &app.ta;
    ng.ng_GadgetID = id; ng.ng_Flags = flags; ng.ng_VisualInfo = app.vi;
    va_start(ap, tag1);
    tags[n++] = tag1;
    while (tags[n - 1] != TAG_END && n < 23) { tags[n++] = va_arg(ap, ULONG); tags[n++] = va_arg(ap, ULONG); }
    va_end(ap);
    tags[n] = TAG_END;
    g = CreateGadgetA(kind, prev, &ng, (struct TagItem *)tags);
    if (g && id < E_COUNT) gad[id] = g;
    return g;
}

static Instrument *cur(void) { return &app.song->instr[app.cur_instr]; }
static Sample *smp(void) { return &cur()->smp; }

static void view_all(void)
{
    vs = 0;
    vlen = smp()->length ? smp()->length : 1;
}

static void sel_range(uint32_t *a, uint32_t *b)
{
    if (sa != sb) { *a = sa < sb ? sa : sb; *b = sa < sb ? sb : sa; }
    else { *a = 0; *b = smp()->length; }
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD bottom = w->win->Height - w->win->BorderBottom - 4;
    WORD y, x, bw;
    memset(gad, 0, sizeof(gad));
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    wx = x0; wy = y0; ww = right - x0;
    wh = bottom - y0 - 5 * (gh + 3) - 12 - 4;
    if (wh < 32) wh = 32;
    y = wy + wh + 4;
    g = mk(g, SCROLLER_KIND, wx, y, ww - fw * 24, 10, NULL, E_SCROLL, 0,
           GTSC_Top, 0, GTSC_Total, 1, GTSC_Visible, 1, GTSC_Arrows, 10, GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);
    x = right - fw * 24 + 4;
    g = mk(g, BUTTON_KIND, x, y - 2, fw * 5, 14, "In", E_ZIN, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 5 + 2, y - 2, fw * 5, 14, "Out", E_ZOUT, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 10 + 4, y - 2, fw * 5, 14, "All", E_ZALL, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 15 + 6, y - 2, fw * 7, 14, "Range", E_ZRANGE, PLACETEXT_IN, TAG_END);
    y += 14;
    g = mk(g, TEXT_KIND, wx, y, ww, gh, NULL, E_INFO, 0, GTTX_Text, (ULONG)info, GTTX_Border, TRUE, TAG_END);
    y += gh + 3;
    bw = (ww - 7 * 4) / 8;
    x = wx;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Play", E_PLAY, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Play rng", E_PLAYR, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Stop", E_STOP, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Cut", E_CUT, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Copy", E_COPY, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Paste", E_PASTE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Delete", E_DELETE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Crop", E_CROP, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = wx;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Reverse", E_REVERSE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Normalize", E_NORM, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Fade in", E_FADEIN, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Fade out", E_FADEOUT, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Silence", E_SILENCE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "DC fix", E_DC, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw * 2 + 4, gh, "Undo / Redo", E_UNDO, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = wx;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Loop=rng", E_LOOPSET, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Loop off", E_LOOPOFF, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, INTEGER_KIND, x + fw * 2, y, bw - fw * 2, gh, "%", E_GAINV, PLACETEXT_LEFT, GTIN_MaxChars, 3, GTIN_Number, gain_pc, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Gain", E_GAIN, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, INTEGER_KIND, x + fw * 3, y, bw - fw * 3, gh, "Hz", E_RATEV, PLACETEXT_LEFT, GTIN_MaxChars, 6, GTIN_Number, new_rate, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Resample", E_RESAMPLE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "To 8-bit", E_TO8, PLACETEXT_IN, TAG_END);
    return g != NULL;
}

/* ---------------- drawing ---------------- */
static WORD fr2x(uint32_t f)
{
    if (f <= vs) return wx;
    if (f >= vs + vlen) return wx + ww - 1;
    return (WORD)(wx + (uint64_t)(f - vs) * ww / vlen);
}

static uint32_t x2fr(WORD x)
{
    uint64_t f;
    if (x < wx) x = wx;
    if (x > wx + ww) x = wx + ww;
    f = vs + (uint64_t)(x - wx) * vlen / ww;
    return f > smp()->length ? smp()->length : (uint32_t)f;
}

static void draw_wave(IlaWin *w)
{
    struct RastPort *rp = w->win->RPort;
    Sample *s = smp();
    WORD i, mid = wy + wh / 2;
    uint32_t a, b;
    SetAPen(rp, PEN_ED_BG);
    RectFill(rp, wx, wy, wx + ww - 1, wy + wh - 1);
    if (sa != sb) {
        WORD x1 = fr2x(sa < sb ? sa : sb), x2 = fr2x(sa < sb ? sb : sa);
        SetAPen(rp, PEN_ED_PLAY);
        RectFill(rp, x1, wy, x2 > x1 ? x2 : x1, wy + wh - 1);
    }
    SetAPen(rp, PEN_DARK);
    Move(rp, wx, mid); Draw(rp, wx + ww - 1, mid);
    if (s->data && s->length) {
        SetAPen(rp, PEN_GREEN);
        for (i = 0; i < ww; i++) {
            uint32_t k, step;
            int mn = 32767, mx = -32768;
            a = vs + (uint32_t)((uint64_t)vlen * i / ww);
            b = vs + (uint32_t)((uint64_t)vlen * (i + 1) / ww);
            if (b <= a) b = a + 1;
            if (a >= s->length) break;
            if (b > s->length) b = s->length;
            step = (b - a) > 256 ? (b - a) / 256 : 1;
            for (k = a; k < b; k += step) { int v = s->data[k]; if (v < mn) mn = v; if (v > mx) mx = v; }
            Move(rp, wx + i, mid - mx * (wh / 2 - 1) / 32768);
            Draw(rp, wx + i, mid - mn * (wh / 2 - 1) / 32768);
        }
        if (s->loop_len) {
            SetAPen(rp, PEN_CURSOR);
            if (s->loop_start >= vs && s->loop_start < vs + vlen) { WORD lx = fr2x(s->loop_start); Move(rp, lx, wy); Draw(rp, lx, wy + wh - 1); }
            if (s->loop_start + s->loop_len >= vs && s->loop_start + s->loop_len <= vs + vlen) {
                WORD rx = fr2x(s->loop_start + s->loop_len); Move(rp, rx, wy); Draw(rp, rx, wy + wh - 1);
            }
        }
    } else draw_text(rp, wx + 8, mid - 4, PEN_ED_TEXT, PEN_ED_BG, "(no sample)", 11);
    draw_bevel(rp, wx - 1, wy - 1, ww + 2, wh + 2, TRUE);
}

static void set_info(IlaWin *w)
{
    Sample *s = smp();
    uint32_t a, b;
    sel_range(&a, &b);
    snprintf(info, sizeof(info), "%02X %.20s  %lu fr %lu Hz %d-bit  sel %lu-%lu (%lu)  loop %lu+%lu",
             app.cur_instr, cur()->name, (unsigned long)s->length, (unsigned long)s->base_rate, s->bits ? s->bits : 16,
             (unsigned long)(sa != sb ? a : 0), (unsigned long)(sa != sb ? b : 0), (unsigned long)(sa != sb ? b - a : 0),
             (unsigned long)s->loop_start, (unsigned long)s->loop_len);
    GT_SetGadgetAttrs(gad[E_INFO], w->win, NULL, GTTX_Text, (ULONG)info, TAG_END);
}

static void refresh(IlaWin *w)
{
    Sample *s = smp();
    if (!w->win) return;
    if (vlen == 0 || vs + vlen > (s->length ? s->length : 1)) view_all();
    GT_SetGadgetAttrs(gad[E_SCROLL], w->win, NULL, GTSC_Total, s->length ? s->length : 1, GTSC_Visible, vlen, GTSC_Top, vs, TAG_END);
    draw_wave(w);
    set_info(w);
}

static void update(IlaWin *w)
{
    if (!w->win) return;
    if (app.cur_instr != last_instr) { last_instr = app.cur_instr; sa = sb = 0; view_all(); }
    refresh(w);
}

/* ---------------- editing ---------------- */
static BOOL begin_edit(void)
{
    Instrument *in = cur();
    if (!in->smp.data && !clip.len) return FALSE;
    app_stop();
    app_lock();
    smp_undo_save(&undo, &in->smp);
    undo_instr = app.cur_instr;
    memset(&in->src, 0, sizeof(in->src));       /* edited: no longer the sample its VGM gives (Resample works on it) */
    if (in->type == INST_CHIP) { in->type = INST_SAMPLE; app_status("Chip instrument turned into a sample"); }
    if (in->type == INST_EMPTY) in->type = INST_SAMPLE;
    return TRUE;
}

static void end_edit(IlaWin *w, BOOL ok, const char *what)
{
    app_unlock();
    if (ok) { app_set_modified(TRUE); app_status("%s", what); }
    else app_status("%s: nothing to do", what);
    if (sa > smp()->length) sa = smp()->length;
    if (sb > smp()->length) sb = smp()->length;
    refresh(w);
    if (win_instr.win) win_instr.update(&win_instr);
}

static void preview(BOOL range)
{
    Sample *s = smp();
    uint32_t a, b;
    if (!s->data || !s->length) return;
    sel_range(&a, &b);
    if (!range) { a = 0; b = s->length; }
    app_lock();
    mixer_play(&app.mix, MIX_JAM, s->data + a, b - a, range ? 0 : s->loop_start, range ? 0 : s->loop_len, 0);
    mixer_set_rate(&app.mix, MIX_JAM, (uint64_t)s->base_rate << 16);
    mixer_set_vol(&app.mix, MIX_JAM, 64, 0);
    app_unlock();
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    Sample *s = smp();
    uint32_t a, b;
    BOOL ok;
    switch (m->Class) {
    case IDCMP_NEWSIZE: winmgr_rebuild(w); return;
    case IDCMP_RAWKEY:
        if (m->Code == 0x40) { app_lock(); mixer_stop(&app.mix, MIX_JAM); app_unlock(); return; }
        app_handle_key(m);
        return;
    case IDCMP_MOUSEBUTTONS:
        if (m->Code == SELECTDOWN && m->MouseX >= wx && m->MouseX < wx + ww && m->MouseY >= wy && m->MouseY < wy + wh) {
            uint32_t f = x2fr(m->MouseX);
            if (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) { drag_anchor = sa; sb = f; }
            else { drag_anchor = f; sa = sb = f; }
            dragging = 1;
            refresh(w);
        } else if (m->Code == SELECTUP) dragging = 0;
        return;
    case IDCMP_MOUSEMOVE:
        if (g == gad[E_SCROLL]) { vs = m->Code; draw_wave(w); return; }
        if (dragging) {
            sa = drag_anchor; sb = x2fr(m->MouseX);
            draw_wave(w); set_info(w);
        }
        return;
    case IDCMP_GADGETDOWN:
        if (g == gad[E_SCROLL]) { vs = m->Code; draw_wave(w); }
        return;
    case IDCMP_GADGETUP: break;
    default: return;
    }
    sel_range(&a, &b);
    switch (g->GadgetID) {
    case E_SCROLL: vs = m->Code; draw_wave(w); return;
    case E_ZIN: if (vlen > 64) { vs += vlen / 4; vlen /= 2; } refresh(w); return;
    case E_ZOUT: vlen *= 2; if (vs > vlen / 4) vs -= vlen / 4; else vs = 0;
        if (vlen > s->length) view_all();
        if (vs + vlen > s->length) vs = s->length - vlen;
        refresh(w); return;
    case E_ZALL: view_all(); refresh(w); return;
    case E_ZRANGE: if (sa != sb) { vs = a; vlen = b - a; } refresh(w); return;
    case E_PLAY: preview(FALSE); return;
    case E_PLAYR: preview(TRUE); return;
    case E_STOP: app_lock(); mixer_stop(&app.mix, MIX_JAM); app_unlock(); return;
    case E_COPY: if (smp_copy(s, a, b, &clip)) app_status("Copied %lu frames", (unsigned long)clip.len); return;
    case E_CUT: if (!begin_edit()) return; ok = smp_cut(smp(), a, b, &clip); sa = sb = a; end_edit(w, ok, "Cut"); return;
    case E_DELETE: if (!begin_edit()) return; ok = smp_delete(smp(), a, b); sa = sb = a; end_edit(w, ok, "Delete"); return;
    case E_PASTE:
        if (!clip.len) { app_status("Clipboard empty"); return; }
        if (!begin_edit()) return;
        if (!smp()->base_rate) smp()->base_rate = 22050;
        ok = smp_insert(smp(), sa != sb ? a : sa, clip.data, clip.len);
        sb = (sa != sb ? a : sa) + clip.len; sa = sb - clip.len;
        end_edit(w, ok, "Paste");
        view_all(); refresh(w);
        return;
    case E_CROP: if (!begin_edit()) return; ok = smp_crop(smp(), a, b); sa = sb = 0; view_all(); end_edit(w, ok, "Crop"); return;
    case E_REVERSE: if (!begin_edit()) return; end_edit(w, smp_reverse(smp(), a, b), "Reverse"); return;
    case E_NORM: if (!begin_edit()) return; end_edit(w, smp_normalize(smp(), a, b), "Normalize"); return;
    case E_FADEIN: if (!begin_edit()) return; end_edit(w, smp_fade(smp(), a, b, 1), "Fade in"); return;
    case E_FADEOUT: if (!begin_edit()) return; end_edit(w, smp_fade(smp(), a, b, 0), "Fade out"); return;
    case E_SILENCE: if (!begin_edit()) return; end_edit(w, smp_silence(smp(), a, b), "Silence"); return;
    case E_DC: if (!begin_edit()) return; end_edit(w, smp_dc_remove(smp(), a, b), "DC offset removed"); return;
    case E_GAINV: gain_pc = ((struct StringInfo *)g->SpecialInfo)->LongInt; return;
    case E_GAIN: if (!begin_edit()) return; end_edit(w, smp_gain(smp(), a, b, (int)gain_pc), "Gain"); return;
    case E_RATEV: new_rate = ((struct StringInfo *)g->SpecialInfo)->LongInt; return;
    case E_RESAMPLE: if (!begin_edit()) return; ok = smp_resample(smp(), (uint32_t)new_rate); sa = sb = 0; view_all(); end_edit(w, ok, "Resample"); return;
    case E_TO8: if (!begin_edit()) return; end_edit(w, smp_to_8bit(smp(), 1), "Reduced to 8 bits (dithered)"); return;
    case E_LOOPSET:
        if (sa == sb) { app_status("Select the loop range first"); return; }
        app_lock(); s->loop_start = a; s->loop_len = b - a; app_unlock();
        app_set_modified(TRUE); refresh(w);
        return;
    case E_LOOPOFF: app_lock(); s->loop_len = 0; app_unlock(); app_set_modified(TRUE); refresh(w); return;
    case E_UNDO:
        if (undo_instr != app.cur_instr || !undo.valid) { app_status("Nothing to undo for this instrument"); return; }
        app_stop();
        app_lock(); smp_undo_restore(&undo, smp()); app_unlock();
        sa = sb = 0; view_all();
        app_set_modified(TRUE); app_status("Undo");
        refresh(w);
        return;
    }
}

static void render(IlaWin *w) { refresh(w); }

IlaWin win_sample = {
    "sample", "IlaMED - Sample Editor",
    40, 100, 640, 320, 560, 240, TRUE,
    IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
