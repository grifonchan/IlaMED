/*
 * IlaMED - Mixer window: per track volume (vertical slider), pan, mute,
 * solo and a VU meter; master volume and stereo separation.
 * Solo is a listening aid (not saved); mute is part of the song.
 * With many tracks the window shows a page of columns (as many as fit,
 * at most 16); "<" and ">" scroll the page.
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#define MAX_COLS 16
enum { X_MASTER = 1, X_SEP, X_PREV, X_NEXT, X_ECHO, X_EDEPTH, X_EMS, X_GAIN, X_QUAL, X_HALVE, X_MSEP, X_OMIX, X_EFB, X_VOL = 14, X_PAN = X_VOL + MAX_COLS, X_MUTE = X_PAN + MAX_COLS,
       X_SOLO = X_MUTE + MAX_COLS, X_EON = X_SOLO + MAX_COLS, X_COUNT = X_EON + MAX_COLS };

static struct Gadget *gad[X_COUNT];
static uint64_t solo_mask;
static uint8_t user_mute[MAX_TRACKS];
static WORD vu_x[MAX_COLS], vu_y, vu_h, hdr_y;
static int vu_last[MAX_COLS];
static int first_col, ncols;     /* page of tracks shown */
static int built_tracks;         /* song->tracks when the gadgets were built */
#define SOLO(t) ((int)((solo_mask >> (t)) & 1))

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
    if (g && id < X_COUNT) gad[id] = g;
    return g;
}

/* effective mute = solo (if any track is soloed) or the user's mute */
static void apply_mutes(void)
{
    int t;
    app_lock();
    for (t = 0; t < MAX_TRACKS; t++)
        app.song->track[t].mute = solo_mask ? !SOLO(t) : user_mute[t];
    app_unlock();
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD colw, y, bottom = w->win->Height - w->win->BorderBottom - 4;
    int t, c;
    memset(gad, 0, sizeof(gad));
    ncols = (right - x0) / (fw * 7);
    if (ncols > MAX_COLS) ncols = MAX_COLS;
    if (ncols > app.song->tracks) ncols = app.song->tracks;
    if (ncols < 1) ncols = 1;
    colw = (right - x0) / ncols;
    if (first_col > app.song->tracks - ncols) first_col = app.song->tracks - ncols;
    if (first_col < 0) first_col = 0;
    built_tracks = app.song->tracks;
    if (!solo_mask) for (t = 0; t < MAX_TRACKS; t++) user_mute[t] = app.song->track[t].mute;
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    hdr_y = y0;
    y = y0 + app.fh + 4;
    vu_y = y;
    vu_h = bottom - y - 7 * (gh + 3) - 4;
    if (vu_h < 24) vu_h = 24;
    for (c = 0; c < ncols; c++) {
        WORD x = x0 + c * colw;
        TrackSettings *ts;
        t = first_col + c;
        ts = &app.song->track[t];
        vu_x[c] = x;
        g = mk(g, SLIDER_KIND, x + 10, y, 14, vu_h, NULL, (UWORD)(X_VOL + c), 0,
               GTSL_Min, 0, GTSL_Max, 64, GTSL_Level, 64 - ts->volume, PGA_Freedom, LORIENT_VERT,
               GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);
        g = mk(g, SLIDER_KIND, x, y + vu_h + 4, colw - 6, gh - 2, NULL, (UWORD)(X_PAN + c), 0,
               GTSL_Min, -16, GTSL_Max, 16, GTSL_Level, ts->pan, GA_RelVerify, TRUE, TAG_END);
        g = mk(g, CHECKBOX_KIND, x, y + vu_h + 4 + gh + 2, 26, gh, "M", (UWORD)(X_MUTE + c), PLACETEXT_RIGHT,
               GTCB_Checked, user_mute[t], GTCB_Scaled, TRUE, TAG_END);
        g = mk(g, CHECKBOX_KIND, x, y + vu_h + 4 + 2 * (gh + 2), 26, gh, "S", (UWORD)(X_SOLO + c), PLACETEXT_RIGHT,
               GTCB_Checked, SOLO(t), GTCB_Scaled, TRUE, TAG_END);
        g = mk(g, CHECKBOX_KIND, x, y + vu_h + 4 + 3 * (gh + 2), 26, gh, "E", (UWORD)(X_EON + c), PLACETEXT_RIGHT,
               GTCB_Checked, !ts->no_echo, GTCB_Scaled, TRUE, TAG_END);     /* track goes to the echo */
    }
    y = bottom - 3 * gh - 6;
    {
        static const char *q_lab[] = { "Nearest", "Linear", "Cubic", "Sinc", NULL };
        g = mk(g, CYCLE_KIND, x0 + fw * 9, y, fw * 13, gh, "Quality", X_QUAL, PLACETEXT_LEFT,
               GTCY_Labels, (ULONG)q_lab, GTCY_Active, app.mix.interp, TAG_END);
        g = mk(g, CHECKBOX_KIND, x0 + fw * 24, y, 26, gh, "Halve 5-8ch", X_HALVE, PLACETEXT_RIGHT,
               GTCB_Checked, (app.song->flags & SONGF_MED_HALVE) != 0, GTCB_Scaled, TRUE, TAG_END);
        g = mk(g, CHECKBOX_KIND, x0 + fw * 53, y, 26, gh, "OctaMED mix", X_OMIX, PLACETEXT_RIGHT,
               GTCB_Checked, (app.song->flags & SONGF_MED_MIX) != 0, GTCB_Scaled, TRUE, TAG_END);
        g = mk(g, INTEGER_KIND, x0 + fw * 46, y, fw * 5, gh, "Sep", X_MSEP, PLACETEXT_LEFT,
               GTIN_Number, app.song->med_sep, GTIN_MaxChars, 2, TAG_END);
    }
    y = bottom - 2 * gh - 3;
    {
        static const char *echo_lab[] = { "Off", "Normal", "Cross", "SNES", NULL };
        g = mk(g, CYCLE_KIND, x0 + fw * 7, y, fw * 10, gh, "Echo", X_ECHO, PLACETEXT_LEFT,
               GTCY_Labels, (ULONG)echo_lab, GTCY_Active, app.song->echo_type, TAG_END);
        {   /* the SNES echo has a volume and a feedback instead of a depth */
            int snes = app.song->echo_type == 3;
            g = mk(g, INTEGER_KIND, x0 + fw * 24, y, fw * 4, gh, snes ? "Level" : "Depth", X_EDEPTH, PLACETEXT_LEFT,
                   GTIN_Number, snes ? app.song->echo_level : app.song->echo_depth, GTIN_MaxChars, snes ? 3 : 1, TAG_END);
            g = mk(g, INTEGER_KIND, x0 + fw * 57, y, fw * 5, gh, "Fb", X_EFB, PLACETEXT_LEFT,
                   GTIN_Number, app.song->echo_fb, GTIN_MaxChars, 4, GA_Disabled, !snes, TAG_END);
        }
        g = mk(g, INTEGER_KIND, x0 + fw * 32, y, fw * 6, gh, "ms", X_EMS, PLACETEXT_LEFT,
               GTIN_Number, app.song->echo_ms, GTIN_MaxChars, 4, TAG_END);
        g = mk(g, INTEGER_KIND, x0 + fw * 46, y, fw * 5, gh, "Gain %", X_GAIN, PLACETEXT_LEFT,
               GTIN_Number, app.song->mix_gain, GTIN_MaxChars, 3, TAG_END);
    }
    y = bottom - gh;
    g = mk(g, SLIDER_KIND, x0 + fw * 7, y, fw * 16, gh, "Master", X_MASTER, PLACETEXT_LEFT,
           GTSL_Min, 0, GTSL_Max, 64, GTSL_Level, app.song->master_vol, GTSL_LevelFormat, (ULONG)"%2ld",
           GTSL_MaxLevelLen, 2, GTSL_LevelPlace, PLACETEXT_RIGHT, GA_RelVerify, TRUE, TAG_END);
    g = mk(g, SLIDER_KIND, x0 + fw * 35, y, fw * 16, gh, "Stereo", X_SEP, PLACETEXT_LEFT,
           GTSL_Min, 0, GTSL_Max, 16, GTSL_Level, app.mix.stereo_sep, GTSL_LevelFormat, (ULONG)"%2ld",
           GTSL_MaxLevelLen, 2, GTSL_LevelPlace, PLACETEXT_RIGHT, GA_RelVerify, TRUE, TAG_END);
    if (app.song->tracks > ncols) {
        g = mk(g, BUTTON_KIND, right - fw * 8, y, fw * 3 + 4, gh, "<", X_PREV, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, right - fw * 4, y, fw * 3 + 4, gh, ">", X_NEXT, PLACETEXT_IN, TAG_END);
    }
    return g != NULL;
}

static void draw_headers(IlaWin *w)
{
    int c;
    for (c = 0; c < ncols; c++) {
        char s[8];
        int t = first_col + c;
        BOOL active = t < app.song->tracks;
        snprintf(s, sizeof(s), "Trk%-2d", t + 1);
        draw_text(w->win->RPort, vu_x[c], hdr_y, active ? PEN_BLACK : PEN_DARK, PEN_BG, s, (int)strlen(s));
        vu_last[c] = -1;
    }
}

/* VU meters (called on every play-position signal) */
void mixer_win_vu(void)
{
    struct RastPort *rp;
    int c;
    if (!win_mixer.win) return;
    rp = win_mixer.win->RPort;
    for (c = 0; c < ncols; c++) {
        int h = app.mix.peak[first_col + c] * (vu_h - 2) / 32768;
        if (h > vu_h - 2) h = vu_h - 2;
        if (h == vu_last[c]) continue;
        vu_last[c] = h;
        SetAPen(rp, PEN_ED_BG);
        RectFill(rp, vu_x[c], vu_y, vu_x[c] + 7, vu_y + vu_h - 1);
        if (h > 0) {
            SetAPen(rp, h > (vu_h * 7) / 8 ? PEN_RED : PEN_GREEN);
            RectFill(rp, vu_x[c] + 1, vu_y + vu_h - 1 - h, vu_x[c] + 6, vu_y + vu_h - 2);
        }
    }
}

static void update(IlaWin *w)
{
    int t, c;
    if (!w->win) return;
    /* track count changed: the page layout depends on it */
    if (app.song->tracks != built_tracks) {
        winmgr_rebuild(w);
        return;
    }
    if (!solo_mask) for (t = 0; t < MAX_TRACKS; t++) user_mute[t] = app.song->track[t].mute;
    for (c = 0; c < ncols; c++) {
        TrackSettings *ts;
        t = first_col + c;
        ts = &app.song->track[t];
        GT_SetGadgetAttrs(gad[X_VOL + c], w->win, NULL, GTSL_Level, 64 - ts->volume, TAG_END);
        GT_SetGadgetAttrs(gad[X_PAN + c], w->win, NULL, GTSL_Level, ts->pan, TAG_END);
        GT_SetGadgetAttrs(gad[X_MUTE + c], w->win, NULL, GTCB_Checked, user_mute[t], TAG_END);
        GT_SetGadgetAttrs(gad[X_SOLO + c], w->win, NULL, GTCB_Checked, SOLO(t), TAG_END);
        GT_SetGadgetAttrs(gad[X_EON + c], w->win, NULL, GTCB_Checked, !ts->no_echo, TAG_END);
    }
    GT_SetGadgetAttrs(gad[X_MASTER], w->win, NULL, GTSL_Level, app.song->master_vol, TAG_END);
    GT_SetGadgetAttrs(gad[X_ECHO], w->win, NULL, GTCY_Active, app.song->echo_type, TAG_END);
    GT_SetGadgetAttrs(gad[X_EDEPTH], w->win, NULL, GTIN_Number, app.song->echo_type == 3 ? app.song->echo_level : app.song->echo_depth, TAG_END);
    GT_SetGadgetAttrs(gad[X_EFB], w->win, NULL, GTIN_Number, app.song->echo_fb, GA_Disabled, app.song->echo_type != 3, TAG_END);
    GT_SetGadgetAttrs(gad[X_EMS], w->win, NULL, GTIN_Number, app.song->echo_ms, TAG_END);
    GT_SetGadgetAttrs(gad[X_GAIN], w->win, NULL, GTIN_Number, app.song->mix_gain, TAG_END);
    GT_SetGadgetAttrs(gad[X_QUAL], w->win, NULL, GTCY_Active, app.mix.interp, TAG_END);
    GT_SetGadgetAttrs(gad[X_HALVE], w->win, NULL, GTCB_Checked, (app.song->flags & SONGF_MED_HALVE) != 0, TAG_END);
    GT_SetGadgetAttrs(gad[X_MSEP], w->win, NULL, GTIN_Number, app.song->med_sep, TAG_END);
    GT_SetGadgetAttrs(gad[X_OMIX], w->win, NULL, GTCB_Checked, (app.song->flags & SONGF_MED_MIX) != 0, TAG_END);
    draw_headers(w);
    mixer_win_vu();
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    int id, t;
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); return; }
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class != IDCMP_GADGETUP && m->Class != IDCMP_MOUSEMOVE && m->Class != IDCMP_GADGETDOWN) return;
    if (!g || (m->Class == IDCMP_MOUSEMOVE && (APTR)g == (APTR)w->win)) return;
    id = g->GadgetID;
    if (id == X_PREV || id == X_NEXT) {
        first_col += id == X_NEXT ? ncols : -ncols;
        winmgr_rebuild(w);
    } else if (id >= X_VOL && id < X_VOL + MAX_COLS) {
        t = first_col + id - X_VOL;
        app.song->track[t].volume = (int8_t)(64 - (WORD)m->Code);
        app_set_modified(TRUE);
    } else if (id >= X_PAN && id < X_PAN + MAX_COLS) {
        t = first_col + id - X_PAN;
        app.song->track[t].pan = (int8_t)(WORD)m->Code;
        app_set_modified(TRUE);
    } else if (id >= X_MUTE && id < X_MUTE + MAX_COLS) {
        t = first_col + id - X_MUTE;
        user_mute[t] = (g->Flags & GFLG_SELECTED) != 0;
        apply_mutes();
        if (win_tracker.win) win_tracker.render(&win_tracker);
    } else if (id >= X_SOLO && id < X_SOLO + MAX_COLS) {
        t = first_col + id - X_SOLO;
        if (g->Flags & GFLG_SELECTED) solo_mask |= (uint64_t)1 << t; else solo_mask &= ~((uint64_t)1 << t);
        apply_mutes();
        if (win_tracker.win) win_tracker.render(&win_tracker);
    } else if (id >= X_EON && id < X_EON + MAX_COLS) {
        t = first_col + id - X_EON;
        app_lock();
        app.song->track[t].no_echo = !(g->Flags & GFLG_SELECTED);
        app.mix.v[t].dry = app.song->track[t].no_echo;
        app_unlock();
        app_set_modified(TRUE);
    } else if (id == X_MASTER) {
        app.song->master_vol = m->Code;
        app_lock(); app.mix.master = m->Code; app_unlock();
        app_set_modified(TRUE);
    } else if (id == X_SEP) {
        app_lock(); app.mix.stereo_sep = m->Code; app_unlock();
    } else if (id == X_ECHO || id == X_EDEPTH || id == X_EMS || id == X_EFB) {
        Song *s = app.song;
        int rebuild = id == X_ECHO && (s->echo_type == 3) != (m->Code == 3);
        if (id == X_ECHO) s->echo_type = (uint8_t)m->Code;
        else {
            LONG v = ((struct StringInfo *)g->SpecialInfo)->LongInt;
            if (id == X_EFB) s->echo_fb = (int8_t)(v < -120 ? -120 : v > 120 ? 120 : v);
            else if (id == X_EDEPTH && s->echo_type == 3) s->echo_level = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            else if (id == X_EDEPTH) s->echo_depth = (uint8_t)(v < 1 ? 1 : v > 6 ? 6 : v);
            else s->echo_ms = (uint16_t)(v < 1 ? 1 : v > MIX_ECHO_MAX_MS ? MIX_ECHO_MAX_MS : v);
        }
        app_lock(); mixer_set_echo_levels(&app.mix, s->echo_level, s->echo_fb, s->echo_fir);
        mixer_set_echo(&app.mix, s->echo_type, s->echo_depth, s->echo_ms); app_unlock();
        app_set_modified(TRUE);
        if (rebuild) winmgr_rebuild(w);
        else update(w);
    } else if (id == X_QUAL) {
        app_lock(); app.mix.interp = m->Code; app_unlock();
        app.prefs.mix_interp = (BYTE)m->Code;       /* kept by "Save settings" */
    } else if (id == X_HALVE) {
        app_lock();
        if (g->Flags & GFLG_SELECTED) app.song->flags |= SONGF_MED_HALVE; else app.song->flags &= ~SONGF_MED_HALVE;
        app_unlock();
        app_set_modified(TRUE);
    } else if (id == X_OMIX) {
        app_lock();
        if (g->Flags & GFLG_SELECTED) app.song->flags |= SONGF_MED_MIX; else app.song->flags &= ~SONGF_MED_MIX;
        app_unlock();
        app_set_modified(TRUE);
    } else if (id == X_MSEP) {
        LONG v = ((struct StringInfo *)g->SpecialInfo)->LongInt;
        app.song->med_sep = (int8_t)(v < -4 ? -4 : v > 4 ? 4 : v);
        app_lock(); mixer_set_med_sep(&app.mix, app.song->med_sep); app_unlock();
        app_set_modified(TRUE);
        update(w);
    } else if (id == X_GAIN) {
        LONG v = ((struct StringInfo *)g->SpecialInfo)->LongInt;
        app.song->mix_gain = (uint16_t)(v < 1 ? 1 : v > 800 ? 800 : v);
        app_lock(); app.mix.gain = app.song->mix_gain; app_unlock();
        app_set_modified(TRUE);
        update(w);
    }
}

static void render(IlaWin *w) { draw_headers(w); mixer_win_vu(); }

IlaWin win_mixer = {
    "mixer", "IlaMED - Mixer",
    100, 80, 560, 290, 480, 250, TRUE,
    IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
