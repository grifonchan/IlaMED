/*
 * IlaMED - Mixer window: per track volume (vertical slider), pan, mute,
 * solo and a VU meter; master volume and stereo separation.
 * Solo is a listening aid (not saved); mute is part of the song.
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

enum { X_MASTER = 1, X_SEP, X_VOL = 10, X_PAN = 20, X_MUTE = 30, X_SOLO = 40, X_COUNT = 50 };

static struct Gadget *gad[X_COUNT];
static uint8_t solo_mask, user_mute[MAX_TRACKS];
static WORD vu_x[MAX_TRACKS], vu_y, vu_h, hdr_y;
static int vu_last[MAX_TRACKS];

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
        app.song->track[t].mute = solo_mask ? !((solo_mask >> t) & 1) : user_mute[t];
    app_unlock();
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD colw = (right - x0) / MAX_TRACKS, y, bottom = w->win->Height - w->win->BorderBottom - 4;
    int t;
    memset(gad, 0, sizeof(gad));
    if (!solo_mask) for (t = 0; t < MAX_TRACKS; t++) user_mute[t] = app.song->track[t].mute;
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    hdr_y = y0;
    y = y0 + app.fh + 4;
    vu_y = y;
    vu_h = bottom - y - 4 * (gh + 3) - 4;
    if (vu_h < 24) vu_h = 24;
    for (t = 0; t < MAX_TRACKS; t++) {
        WORD x = x0 + t * colw;
        TrackSettings *ts = &app.song->track[t];
        vu_x[t] = x;
        g = mk(g, SLIDER_KIND, x + 10, y, 14, vu_h, NULL, (UWORD)(X_VOL + t), 0,
               GTSL_Min, 0, GTSL_Max, 64, GTSL_Level, 64 - ts->volume, PGA_Freedom, LORIENT_VERT,
               GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);
        g = mk(g, SLIDER_KIND, x, y + vu_h + 4, colw - 6, gh - 2, NULL, (UWORD)(X_PAN + t), 0,
               GTSL_Min, -16, GTSL_Max, 16, GTSL_Level, ts->pan, GA_RelVerify, TRUE, TAG_END);
        g = mk(g, CHECKBOX_KIND, x, y + vu_h + 4 + gh + 2, 26, gh, "M", (UWORD)(X_MUTE + t), PLACETEXT_RIGHT,
               GTCB_Checked, user_mute[t], GTCB_Scaled, TRUE, TAG_END);
        g = mk(g, CHECKBOX_KIND, x, y + vu_h + 4 + 2 * (gh + 2), 26, gh, "S", (UWORD)(X_SOLO + t), PLACETEXT_RIGHT,
               GTCB_Checked, (solo_mask >> t) & 1, GTCB_Scaled, TRUE, TAG_END);
    }
    y = bottom - gh;
    g = mk(g, SLIDER_KIND, x0 + fw * 7, y, fw * 16, gh, "Master", X_MASTER, PLACETEXT_LEFT,
           GTSL_Min, 0, GTSL_Max, 64, GTSL_Level, app.song->master_vol, GTSL_LevelFormat, (ULONG)"%2ld",
           GTSL_MaxLevelLen, 2, GTSL_LevelPlace, PLACETEXT_RIGHT, GA_RelVerify, TRUE, TAG_END);
    g = mk(g, SLIDER_KIND, x0 + fw * 35, y, fw * 16, gh, "Stereo", X_SEP, PLACETEXT_LEFT,
           GTSL_Min, 0, GTSL_Max, 16, GTSL_Level, app.mix.stereo_sep, GTSL_LevelFormat, (ULONG)"%2ld",
           GTSL_MaxLevelLen, 2, GTSL_LevelPlace, PLACETEXT_RIGHT, GA_RelVerify, TRUE, TAG_END);
    return g != NULL;
}

static void draw_headers(IlaWin *w)
{
    int t;
    for (t = 0; t < MAX_TRACKS; t++) {
        char s[8];
        BOOL active = t < app.song->tracks;
        snprintf(s, sizeof(s), "Trk %d", t + 1);
        draw_text(w->win->RPort, vu_x[t], hdr_y, active ? PEN_BLACK : PEN_DARK, PEN_BG, s, (int)strlen(s));
        vu_last[t] = -1;
    }
}

/* VU meters (called on every play-position signal) */
void mixer_win_vu(void)
{
    struct RastPort *rp;
    int t;
    if (!win_mixer.win) return;
    rp = win_mixer.win->RPort;
    for (t = 0; t < MAX_TRACKS; t++) {
        int h = app.mix.peak[t] * (vu_h - 2) / 32768;
        if (h > vu_h - 2) h = vu_h - 2;
        if (h == vu_last[t]) continue;
        vu_last[t] = h;
        SetAPen(rp, PEN_ED_BG);
        RectFill(rp, vu_x[t], vu_y, vu_x[t] + 7, vu_y + vu_h - 1);
        if (h > 0) {
            SetAPen(rp, h > (vu_h * 7) / 8 ? PEN_RED : PEN_GREEN);
            RectFill(rp, vu_x[t] + 1, vu_y + vu_h - 1 - h, vu_x[t] + 6, vu_y + vu_h - 2);
        }
    }
}

static void update(IlaWin *w)
{
    int t;
    if (!w->win) return;
    for (t = 0; t < MAX_TRACKS; t++) {
        TrackSettings *ts = &app.song->track[t];
        if (!solo_mask) user_mute[t] = ts->mute;
        GT_SetGadgetAttrs(gad[X_VOL + t], w->win, NULL, GTSL_Level, 64 - ts->volume, TAG_END);
        GT_SetGadgetAttrs(gad[X_PAN + t], w->win, NULL, GTSL_Level, ts->pan, TAG_END);
        GT_SetGadgetAttrs(gad[X_MUTE + t], w->win, NULL, GTCB_Checked, user_mute[t], TAG_END);
        GT_SetGadgetAttrs(gad[X_SOLO + t], w->win, NULL, GTCB_Checked, (solo_mask >> t) & 1, TAG_END);
    }
    GT_SetGadgetAttrs(gad[X_MASTER], w->win, NULL, GTSL_Level, app.song->master_vol, TAG_END);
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
    if (id >= X_VOL && id < X_VOL + MAX_TRACKS) {
        t = id - X_VOL;
        app.song->track[t].volume = (int8_t)(64 - (WORD)m->Code);
        app_set_modified(TRUE);
    } else if (id >= X_PAN && id < X_PAN + MAX_TRACKS) {
        t = id - X_PAN;
        app.song->track[t].pan = (int8_t)(WORD)m->Code;
        app_set_modified(TRUE);
    } else if (id >= X_MUTE && id < X_MUTE + MAX_TRACKS) {
        t = id - X_MUTE;
        user_mute[t] = (g->Flags & GFLG_SELECTED) != 0;
        apply_mutes();
        if (win_tracker.win) win_tracker.render(&win_tracker);
    } else if (id >= X_SOLO && id < X_SOLO + MAX_TRACKS) {
        t = id - X_SOLO;
        if (g->Flags & GFLG_SELECTED) solo_mask |= (uint8_t)(1 << t); else solo_mask &= (uint8_t)~(1 << t);
        apply_mutes();
        if (win_tracker.win) win_tracker.render(&win_tracker);
    } else if (id == X_MASTER) {
        app.song->master_vol = m->Code;
        app_lock(); app.mix.master = m->Code; app_unlock();
        app_set_modified(TRUE);
    } else if (id == X_SEP) {
        app_lock(); app.mix.stereo_sep = m->Code; app_unlock();
    }
}

static void render(IlaWin *w) { draw_headers(w); mixer_win_vu(); }

IlaWin win_mixer = {
    "mixer", "IlaMED - Mixer",
    100, 80, 560, 260, 480, 200, TRUE,
    IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
