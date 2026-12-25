/*
 * IlaMED - Sample Editor window (current instrument)
 *
 * Waveform with zoom and scroll; drag with the mouse to select a range
 * (Shift-click extends it). Edit operations work on the range, or on the
 * whole sample when nothing is selected. One level of undo (Undo again =
 * redo). Editing a chip instrument turns it into a plain sample.
 * Loop play: Play goes on over and over (its loop, or the whole sample), as
 * Audacity; the loop's markers drag on the wave, and Find loop / the loop
 * fields move it, the sound playing following them. Ctrl + click sets the
 * loop start, the right button its end; Cursor Left / Right move the start,
 * with Shift the end, with Ctrl to the next zero crossing. Zoom with the
 * buttons or the wheel, the scroller moves the view. Space plays / stops.
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "sampleops.h"
#include "wave.h"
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
    E_LOOPSET, E_LOOPOFF, E_RATEV, E_RESAMPLE, E_TO8, E_INFO,
    E_LOOPPLAY, E_FINDLOOP, E_LOOPS, E_LOOPL, E_COUNT
};

static struct Gadget *gad[E_COUNT];
static AWave wv;                          /* the waveform: its rect and the frames shown */
static int loop_play;                     /* Play goes on over and over */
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

static void view_all(void) { wave_all(&wv, smp()); }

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
    WORD y, x, bw, zh = app.fh + 4;
    memset(gad, 0, sizeof(gad));
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    wv.x = x0; wv.y = y0; wv.w = right - x0;
    wv.h = bottom - y0 - 4 - (zh + 2) - 6 * (gh + 3);
    if (wv.h < 32) wv.h = 32;
    y = wv.y + wv.h + 4;
    g = mk(g, SCROLLER_KIND, wv.x, y + 2, wv.w - fw * 30 - 12, zh - 4, NULL, E_SCROLL, 0,
           GTSC_Top, 0, GTSC_Total, 1, GTSC_Visible, 1, GTSC_Arrows, 10, GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);
    x = right - fw * 30 - 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 8, zh, "Zoom +", E_ZIN, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 8 + 2, y, fw * 8, zh, "Zoom -", E_ZOUT, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 16 + 4, y, fw * 6, zh, "All", E_ZALL, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 22 + 6, y, fw * 8, zh, "Range", E_ZRANGE, PLACETEXT_IN, TAG_END);
    y += zh + 2;
    g = mk(g, TEXT_KIND, wv.x, y, wv.w, gh, NULL, E_INFO, 0, GTTX_Text, (ULONG)info, GTTX_Border, TRUE, TAG_END);
    y += gh + 3;
    bw = (wv.w - 7 * 4) / 8;
    x = wv.x;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Play", E_PLAY, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Play rng", E_PLAYR, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Stop", E_STOP, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Cut", E_CUT, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Copy", E_COPY, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Paste", E_PASTE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Delete", E_DELETE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Crop", E_CROP, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = wv.x;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Reverse", E_REVERSE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Normalize", E_NORM, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Fade in", E_FADEIN, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Fade out", E_FADEOUT, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Silence", E_SILENCE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "DC fix", E_DC, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw * 2 + 4, gh, "Undo / Redo", E_UNDO, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = wv.x;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Loop=rng", E_LOOPSET, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Loop off", E_LOOPOFF, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, INTEGER_KIND, x + fw * 2, y, bw - fw * 2, gh, "%", E_GAINV, PLACETEXT_LEFT, GTIN_MaxChars, 3, GTIN_Number, gain_pc, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Gain", E_GAIN, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, INTEGER_KIND, x + fw * 3, y, bw - fw * 3, gh, "Hz", E_RATEV, PLACETEXT_LEFT, GTIN_MaxChars, 6, GTIN_Number, new_rate, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Resample", E_RESAMPLE, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "To 8-bit", E_TO8, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = wv.x;
    g = mk(g, CHECKBOX_KIND, x, y, 26, gh, "Loop play", E_LOOPPLAY, PLACETEXT_RIGHT, GTCB_Checked, loop_play, GTCB_Scaled, TRUE, TAG_END);
    x += 2 * (bw + 4);
    g = mk(g, BUTTON_KIND, x, y, bw, gh, "Find loop", E_FINDLOOP, PLACETEXT_IN, TAG_END); x += bw + 4;
    g = mk(g, INTEGER_KIND, x + fw * 5, y, 2 * bw + 4 - fw * 5, gh, "Loop", E_LOOPS, PLACETEXT_LEFT, GTIN_MaxChars, 9, TAG_END); x += 2 * (bw + 4);
    g = mk(g, INTEGER_KIND, x + fw * 2, y, 2 * bw + 4 - fw * 2, gh, "+", E_LOOPL, PLACETEXT_LEFT, GTIN_MaxChars, 9, TAG_END);
    return g != NULL;
}

/* ---------------- drawing ---------------- */
static uint32_t x2fr(WORD x) { return wave_frame(&wv, smp(), x); }

static void draw_wave(IlaWin *w)
{
    wave_draw(w->win->RPort, &wv, smp(), sa, sb);
    wave_cursor(w->win->RPort, &wv, wave_play_pos(smp()));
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
    GT_SetGadgetAttrs(gad[E_LOOPS], w->win, NULL, GTIN_Number, (long)s->loop_start, TAG_END);
    GT_SetGadgetAttrs(gad[E_LOOPL], w->win, NULL, GTIN_Number, (long)s->loop_len, TAG_END);
}

static void refresh(IlaWin *w)
{
    Sample *s = smp();
    if (!w->win) return;
    if (wv.vlen == 0 || wv.vs + wv.vlen > (s->length ? s->length : 1)) view_all();
    wave_scroller(w->win, gad[E_SCROLL], &wv, s);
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

/* the loop changed: the sound playing over and over follows it (only if it is this sample's) */
static void loop_moved(IlaWin *w)
{
    app_lock();
    if (app.mix.v[PLAYER_AUDITION_VOICE].data == smp()->data) player_audition_loop(&app.player, cur(), loop_play);
    app_unlock();
    app_set_modified(TRUE);
    refresh(w);
}

/* the loop as typed in its fields, also without Return */
static void read_loop(IlaWin *w)
{
    Sample *s = smp();
    long ls = ((struct StringInfo *)gad[E_LOOPS]->SpecialInfo)->LongInt, ll = ((struct StringInfo *)gad[E_LOOPL]->SpecialInfo)->LongInt;
    if (ls < 0) ls = 0;
    if (ll < 0) ll = 0;
    if ((uint32_t)ls >= s->length) ls = s->length ? (long)s->length - 1 : 0;
    if ((uint32_t)ls + (uint32_t)ll > s->length) ll = (long)(s->length - (uint32_t)ls);
    if ((uint32_t)ls == s->loop_start && (uint32_t)ll == s->loop_len) return;
    app_lock(); s->loop_start = (uint32_t)ls; s->loop_len = (uint32_t)ll; app_unlock();
    loop_moved(w);
}

static void quiet(void)
{
    app_lock();
    mixer_stop(&app.mix, MIX_JAM);
    player_audition_off(&app.player);
    app_unlock();
}

static void preview(BOOL range)
{
    Sample *s = smp();
    uint32_t a, b;
    if (!s->data || !s->length) return;
    if (!range) {                         /* the whole sample: as it plays in the song, or over and over */
        app_lock();
        mixer_stop(&app.mix, MIX_JAM);
        player_audition(&app.player, cur(), 0, loop_play);
        app_unlock();
        app_status(loop_play ? "Playing over and over: move the loop, the sound follows" : "Playing");
        return;
    }
    sel_range(&a, &b);
    app_lock();
    mixer_play(&app.mix, MIX_JAM, s->data + a, b - a, 0, 0, 0);
    mixer_set_rate(&app.mix, MIX_JAM, (uint64_t)s->base_rate << 16);
    mixer_set_vol(&app.mix, MIX_JAM, 64, 0);
    app_unlock();
}

/* the fields as typed, also without Return */
static void read_ints(void)
{
    gain_pc = ((struct StringInfo *)gad[E_GAINV]->SpecialInfo)->LongInt;
    if (gain_pc < 0) gain_pc = 0;
    if (gain_pc > 400) gain_pc = 400;
    new_rate = ((struct StringInfo *)gad[E_RATEV]->SpecialInfo)->LongInt;
    if (new_rate < 1000) new_rate = 1000;
    if (new_rate > 192000) new_rate = 192000;
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    Sample *s = smp();
    uint32_t a, b;
    BOOL ok;
    int k;
    switch (m->Class) {
    case IDCMP_NEWSIZE: read_ints(); winmgr_rebuild(w); return;
    case IDCMP_INACTIVEWINDOW: wv.drag = 0; wave_rmb(w->win, &wv, -1, -1); return;    /* the menus back on the right button */
    case IDCMP_RAWKEY:
        if (m->Code == 0x40) {                          /* Space: Play / Stop */
            if (wave_play_pos(s) < 0) { read_loop(w); preview(FALSE); }
            else { quiet(); wave_cursor(w->win->RPort, &wv, -1); }
            return;
        }
        if (m->Code == 0xC0 || m->Code == 0xCE || m->Code == 0xCF || m->Code == 0xFA || m->Code == 0xFB) return;
        if (wave_wheel(&wv, s, m->Code, m->MouseX)) { refresh(w); return; }
        if ((k = wave_key(cur(), m->Code, m->Qualifier, loop_play)) >= 0) { if (k) { app_set_modified(TRUE); refresh(w); } return; }
        app_handle_key(m);
        return;
    case IDCMP_MOUSEBUTTONS:
        if (m->Code == SELECTDOWN && wave_grab(&wv, s, m->MouseX, m->MouseY)) return;     /* a loop marker taken */
        if ((m->Code == SELECTUP || m->Code == MENUUP) && wv.drag) { wv.drag = 0; refresh(w); return; }
        if (m->Code == MENUDOWN && wave_inside(&wv, m->MouseX, m->MouseY)) {            /* right button: the loop end */
            if (wave_click(&wv, cur(), 1, m->MouseX, loop_play)) { app_set_modified(TRUE); refresh(w); }
            return;
        }
        if (m->Code == SELECTDOWN && wave_inside(&wv, m->MouseX, m->MouseY)) {
            uint32_t f = x2fr(m->MouseX);
            if (m->Qualifier & IEQUALIFIER_CONTROL) {                                   /* Ctrl: the loop start */
                if (wave_click(&wv, cur(), 0, m->MouseX, loop_play)) { app_set_modified(TRUE); refresh(w); }
                return;
            }
            if (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) { drag_anchor = sa; sb = f; }
            else { drag_anchor = f; sa = sb = f; }
            dragging = 1;
            refresh(w);
        } else if (m->Code == SELECTUP) dragging = 0;
        return;
    case IDCMP_INTUITICKS:
        wave_rmb(w->win, &wv, m->MouseX, m->MouseY);
        wave_cursor(w->win->RPort, &wv, wave_play_pos(s));
        return;
    case IDCMP_MOUSEMOVE:
        if (g == gad[E_SCROLL]) { wave_scrolled(&wv, s, m->Code); draw_wave(w); return; }
        wave_rmb(w->win, &wv, m->MouseX, m->MouseY);
        if (wv.drag) {
            if (wave_drag(&wv, cur(), m->MouseX, loop_play)) { app_set_modified(TRUE); draw_wave(w); set_info(w); }
            return;
        }
        if (dragging) {
            sa = drag_anchor; sb = x2fr(m->MouseX);
            draw_wave(w); set_info(w);
        }
        return;
    case IDCMP_GADGETDOWN:
        if (g == gad[E_SCROLL]) { wave_scrolled(&wv, s, m->Code); draw_wave(w); }
        return;
    case IDCMP_GADGETUP: break;
    default: return;
    }
    sel_range(&a, &b);
    switch (g->GadgetID) {
    case E_SCROLL: wave_scrolled(&wv, s, m->Code); draw_wave(w); return;
    case E_ZIN: case E_ZOUT: wave_zoom(&wv, s, g->GadgetID == E_ZIN ? 1 : -1, -1); refresh(w); return;
    case E_ZALL: view_all(); refresh(w); return;
    case E_ZRANGE: if (sa != sb) { wv.vs = a; wv.vlen = b - a; } refresh(w); return;
    case E_PLAY: read_loop(w); preview(FALSE); return;
    case E_PLAYR: preview(TRUE); app_status(sa != sb ? "Playing the range" : "Playing the sample (no range)"); return;
    case E_STOP: quiet(); wave_cursor(w->win->RPort, &wv, -1); app_status("Stopped"); return;
    case E_LOOPPLAY:
        loop_play = (g->Flags & GFLG_SELECTED) != 0;
        app_lock();
        if (app.mix.v[PLAYER_AUDITION_VOICE].data == s->data) player_audition_loop(&app.player, cur(), loop_play);
        app_unlock();
        return;
    case E_LOOPS: case E_LOOPL: read_loop(w); return;
    case E_FINDLOOP: {
        uint32_t ls, ll;
        if (!smp_find_loop(s, &ls, &ll)) { app_status("No loop found (too short or silent)"); return; }
        app_lock(); s->loop_start = ls; s->loop_len = ll; app_unlock();
        loop_moved(w);
        app_status("Loop found: %lu + %lu", (unsigned long)ls, (unsigned long)ll);
        return;
    }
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
    case E_GAINV: read_ints(); return;
    case E_GAIN: read_ints(); if (!begin_edit()) return; end_edit(w, smp_gain(smp(), a, b, (int)gain_pc), "Gain"); return;
    case E_RATEV: read_ints(); return;
    case E_RESAMPLE: read_ints(); if (!begin_edit()) return; ok = smp_resample(smp(), (uint32_t)new_rate); sa = sb = 0; view_all(); end_edit(w, ok, "Resample"); return;
    case E_TO8: if (!begin_edit()) return; end_edit(w, smp_to_8bit(smp(), 1), "Reduced to 8 bits (dithered)"); return;
    case E_LOOPSET:
        if (sa == sb) { app_status("Select the loop range first"); return; }
        app_lock(); s->loop_start = a; s->loop_len = b - a; app_unlock();
        loop_moved(w);
        app_status("Loop: %lu + %lu", (unsigned long)a, (unsigned long)(b - a));
        return;
    case E_LOOPOFF: app_lock(); s->loop_len = 0; app_unlock(); loop_moved(w); app_status("Loop off"); return;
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
    40, 100, 640, 340, 560, 260, TRUE,
    IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN | IDCMP_INTUITICKS | IDCMP_INACTIVEWINDOW,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
