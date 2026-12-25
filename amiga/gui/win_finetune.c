/*
 * IlaMED - Instrument fine tune: the instruments a VGM conversion decided to make, one at a time, before they go
 * into the song. Each with its wave, its loop (found by itself, or its markers dragged while it plays over and
 * over), its rate (resampled from the VGM), and Delete / Previous / Next. Commit puts the instruments only into
 * the empty slots of the song open, or the whole module in its place. Opened by the "VGM to module" window
 * (win_v2s.c); never reopened at start, and closing it drops the conversion.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "wave.h"
#include "sampleops.h"
#include "vgm/vgm2song.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

enum {
    F_HEAD = 1, F_PLAY, F_STOP, F_OVER, F_FIND, F_NOLOOP, F_LS, F_LL,
    F_RATE, F_RESAMPLE, F_DELETE, F_PREV, F_NEXT, F_ONLY, F_COMMIT, F_CANCEL, F_NOTE,
    F_SCROLL, F_ZIN, F_ZOUT, F_ZALL, F_COUNT
};
#define F_ROW 0xFF                     /* in the layout: a new row */

static struct Gadget *gad[F_COUNT];
static Song    *pend;                  /* the conversion waiting (its VGM in it, a copy for now) */
static int      must_keep;             /* the copy stays in the project at Commit (Keep VGM, SID, an edited VGM) */
static int      cur, instr_only, looping = 1;
static long     rate_f;
static AWave    wv;
static char     head[160], note[160];

/* the rows of gadgets under the wave: kind, id, width and label width (characters), text */
static const struct { UBYTE kind, id, w, lab; const char *text; } lay_tab[] = {
    { BUTTON_KIND, F_PLAY, 6, 0, "Play" }, { BUTTON_KIND, F_STOP, 6, 0, "Stop" },
    { CHECKBOX_KIND, F_OVER, 10, 0, "Over again" },
    { BUTTON_KIND, F_FIND, 11, 0, "Find loop" }, { BUTTON_KIND, F_NOLOOP, 9, 0, "No loop" },
    { INTEGER_KIND, F_LS, 9, 5, "Loop" }, { INTEGER_KIND, F_LL, 9, 2, "+" },
    { F_ROW, 0, 0, 0, NULL },
    { INTEGER_KIND, F_RATE, 8, 8, "Rate Hz" }, { BUTTON_KIND, F_RESAMPLE, 10, 0, "Resample" },
    { BUTTON_KIND, F_DELETE, 8, 0, "Delete" },
    { BUTTON_KIND, F_PREV, 12, 0, "< Previous" }, { BUTTON_KIND, F_NEXT, 8, 0, "Next >" },
    { F_ROW, 0, 0, 0, NULL },
    { CHECKBOX_KIND, F_ONLY, 23, 0, "Import instruments only" },
    { BUTTON_KIND, F_COMMIT, 10, 0, "Commit" }, { BUTTON_KIND, F_CANCEL, 10, 0, "Cancel" },
};

static struct Gadget *mk(struct Gadget *prev, ULONG kind, WORD x, WORD y, WORD w, WORD h,
                         const char *label, UWORD id, ULONG flags, ULONG tag1, ...)
{
    struct NewGadget ng;
    struct Gadget *g;
    va_list ap;
    ULONG tags[16];
    int n = 0;
    memset(&ng, 0, sizeof(ng));
    ng.ng_LeftEdge = x; ng.ng_TopEdge = y; ng.ng_Width = w; ng.ng_Height = h;
    ng.ng_GadgetText = (UBYTE *)label; ng.ng_TextAttr = &app.ta;
    ng.ng_GadgetID = id; ng.ng_Flags = flags; ng.ng_VisualInfo = app.vi;
    va_start(ap, tag1);
    tags[n++] = tag1;
    while (tags[n - 1] != TAG_END && n < 15) { tags[n++] = va_arg(ap, ULONG); tags[n++] = va_arg(ap, ULONG); }
    va_end(ap);
    tags[n] = TAG_END;
    g = CreateGadgetA(kind, prev, &ng, (struct TagItem *)tags);
    if (g && id < F_COUNT) gad[id] = g;
    return g;
}

/* ---------------- the pending conversion ---------------- */
static Instrument *in_cur(void) { return pend && cur ? &pend->instr[cur] : NULL; }

static int count(void)
{
    int i, n = 0;
    for (i = 1; i <= MAX_INSTR; i++) n += pend && pend->instr[i].type != INST_EMPTY;
    return n;
}
static int nth_of(int ix)
{
    int i, n = 0;
    for (i = 1; i <= ix; i++) n += pend->instr[i].type != INST_EMPTY;
    return n;
}
static int step_from(int ix, int dir)        /* the next instrument there is, that way; 0 = none */
{
    int i;
    for (i = ix + dir; i >= 1 && i <= MAX_INSTR; i += dir) if (pend->instr[i].type != INST_EMPTY) return i;
    return 0;
}

/* the audition voice off: nothing of the pending song is played after this (before freeing or changing it) */
static void silence(void) { app_lock(); player_audition_off(&app.player); app_unlock(); }

static void go_to(int ix)
{
    silence();
    cur = ix;
    if (cur) { wave_all(&wv, &pend->instr[cur].smp); rate_f = (long)pend->instr[cur].smp.base_rate; }
    wv.drag = 0;
    note[0] = 0;
}

static void drop(void)
{
    silence();
    if (pend) song_free(pend);
    pend = NULL;
    cur = 0;
}

/* the loop changed: the sound playing over and over follows it (only if it is this sample's) */
static void loop_moved(void)
{
    Instrument *in = in_cur();
    if (!in) return;
    app_lock();
    if (app.mix.v[PLAYER_AUDITION_VOICE].data == in->smp.data) player_audition_loop(&app.player, in, looping);
    app_unlock();
}

/* ---------------- layout ---------------- */
static WORD item_w(int i) { return (WORD)(lay_tab[i].lab * app.fw + lay_tab[i].w * app.fw + (lay_tab[i].kind == CHECKBOX_KIND ? 30 : 0)); }

/* the rows from y; g NULL = only measured. Returns the y under the last row */
static WORD lay(IlaWin *w, WORD y, struct Gadget **g)
{
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, right = w->win->Width - w->win->BorderRight - 6, x = x0;
    int i;
    for (i = 0; i < (int)(sizeof lay_tab / sizeof lay_tab[0]); i++) {
        WORD iw = item_w(i);
        if (lay_tab[i].kind == F_ROW) { x = x0; y += gh + 4; continue; }
        if (x > x0 && x + iw > right) { x = x0; y += gh + 4; }      /* too narrow: on the next row */
        if (g && *g) {
            const char *t = lay_tab[i].text;
            UWORD id = lay_tab[i].id;
            switch (lay_tab[i].kind) {
            case BUTTON_KIND: *g = mk(*g, BUTTON_KIND, x, y, iw, gh, t, id, PLACETEXT_IN, TAG_END); break;
            case CHECKBOX_KIND:
                *g = mk(*g, CHECKBOX_KIND, x, y, 26, gh, t, id, PLACETEXT_RIGHT,
                        GTCB_Checked, id == F_OVER ? looping : instr_only, GTCB_Scaled, TRUE, TAG_END);
                break;
            case INTEGER_KIND:
                *g = mk(*g, INTEGER_KIND, x + lay_tab[i].lab * fw, y, lay_tab[i].w * fw, gh, t, id, PLACETEXT_LEFT,
                        GTIN_MaxChars, 9, TAG_END);
                break;
            }
        }
        x += iw + 6;
    }
    return y + gh + 4;
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD bottom = w->win->Height - w->win->BorderBottom - 4;
    WORD rows = lay(w, 0, NULL);
    memset(gad, 0, sizeof(gad));
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    g = mk(g, TEXT_KIND, x0, y, right - x0, gh, NULL, F_HEAD, 0, GTTX_Text, (ULONG)head, GTTX_Border, TRUE, TAG_END);
    wv.x = x0; wv.y = y + gh + 5; wv.w = right - x0;
    wv.h = bottom - gh - 4 - rows - (gh + 4) - 3 - wv.y;
    if (wv.h < 16) wv.h = 16;
    y = wv.y + wv.h + 4;                /* the view: scroller and zoom */
    {
        WORD fw = app.fw, zx = right - fw * 30 - 12;
        g = mk(g, SCROLLER_KIND, x0, y + 2, zx - x0 - 6, gh - 4, NULL, F_SCROLL, 0, GTSC_Total, 1, GTSC_Visible, 1,
               GTSC_Arrows, 10, GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);
        g = mk(g, BUTTON_KIND, zx, y, fw * 9, gh, "Zoom +", F_ZIN, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, zx + fw * 9 + 6, y, fw * 9, gh, "Zoom -", F_ZOUT, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, zx + fw * 18 + 12, y, fw * 12, gh, "Zoom all", F_ZALL, PLACETEXT_IN, TAG_END);
    }
    lay(w, y + gh + 4, &g);
    if (g) g = mk(g, TEXT_KIND, x0, bottom - gh, right - x0, gh, NULL, F_NOTE, 0, GTTX_Text, (ULONG)note, GTTX_Border, TRUE, TAG_END);
    return g != NULL;
}

/* the fields as typed, also without Return: the loop is set from them if they changed */
static void read_fields(void)
{
    Instrument *in = in_cur();
    long ls, ll;
    if (!gad[F_RATE] || !gad[F_LS] || !gad[F_LL]) return;
    rate_f = ((struct StringInfo *)gad[F_RATE]->SpecialInfo)->LongInt;
    if (rate_f < 1000) rate_f = 1000;
    if (rate_f > 96000) rate_f = 96000;
    if (!in) return;
    ls = ((struct StringInfo *)gad[F_LS]->SpecialInfo)->LongInt;
    ll = ((struct StringInfo *)gad[F_LL]->SpecialInfo)->LongInt;
    if (ls < 0) ls = 0;
    if (ll < 0) ll = 0;
    if ((uint32_t)ls >= in->smp.length) ls = in->smp.length ? (long)in->smp.length - 1 : 0;
    if ((uint32_t)ls + (uint32_t)ll > in->smp.length) ll = (long)(in->smp.length - (uint32_t)ls);
    if ((uint32_t)ls == in->smp.loop_start && (uint32_t)ll == in->smp.loop_len) return;
    app_lock();
    in->smp.loop_start = (uint32_t)ls;
    in->smp.loop_len = (uint32_t)ll;
    app_unlock();
    loop_moved();
}

static const Sample none;

/* the wave only (the scroller moving it) */
static void paint(IlaWin *w)
{
    Instrument *in = in_cur();
    wave_draw(w->win->RPort, &wv, in ? &in->smp : &none, 0, 0);
    if (in) wave_cursor(w->win->RPort, &wv, wave_play_pos(&in->smp));
}

static void draw(IlaWin *w)
{
    Instrument *in = in_cur();
    wave_scroller(w->win, gad[F_SCROLL], &wv, in ? &in->smp : &none);
    paint(w);
}

/* the texts and fields as the instrument is now (no wave) */
static void fields(IlaWin *w)
{
    Instrument *in = in_cur();
    if (!in) snprintf(head, sizeof head, "%s", pend ? "No instruments left: Commit puts only the blocks (or Cancel)." : "");
    else snprintf(head, sizeof head, "%d of %d  %02X %.24s  %lu frames, %lu Hz%s  loop %lu + %lu", nth_of(cur), count(), cur,
                  in->name[0] ? in->name : "(no name)", (unsigned long)in->smp.length, (unsigned long)in->smp.base_rate,
                  in->type == INST_CHIP ? ", chip" : "", (unsigned long)in->smp.loop_start, (unsigned long)in->smp.loop_len);
    GT_SetGadgetAttrs(gad[F_HEAD], w->win, NULL, GTTX_Text, (ULONG)head, TAG_END);
    GT_SetGadgetAttrs(gad[F_NOTE], w->win, NULL, GTTX_Text, (ULONG)note, TAG_END);
    GT_SetGadgetAttrs(gad[F_LS], w->win, NULL, GTIN_Number, in ? (long)in->smp.loop_start : 0, TAG_END);
    GT_SetGadgetAttrs(gad[F_LL], w->win, NULL, GTIN_Number, in ? (long)in->smp.loop_len : 0, TAG_END);
    GT_SetGadgetAttrs(gad[F_RATE], w->win, NULL, GTIN_Number, rate_f, TAG_END);
}

static void refresh(IlaWin *w)
{
    if (!w->win || !gad[F_NOTE]) return;
    if (pend && cur && pend->instr[cur].type == INST_EMPTY) go_to(step_from(cur, 1) ? step_from(cur, 1) : step_from(cur, -1));
    fields(w);
    draw(w);
}

void finetune_begin(Song *pending, int keep)
{
    drop();
    pend = pending;
    must_keep = keep;
    go_to(step_from(0, 1));
    snprintf(note, sizeof note, "%d instruments to look at. Nothing goes into the song until Commit.", count());
    if (win_finetune.win) { refresh(&win_finetune); WindowToFront(win_finetune.win); ActivateWindow(win_finetune.win); }
    else winmgr_open(&win_finetune);
}

/* ---------------- the actions ---------------- */
static void commit(IlaWin *w)
{
    int i;
    if (!pend) return;
    read_fields();
    silence();
    if (instr_only) {
        int got, left;
        app_lock();
        got = v2s_take_instruments(app.song, pend, must_keep, app.filename, &left);
        app_unlock();
        drop();
        if (got) app_set_modified(TRUE);
        winmgr_close(w);
        winmgr_update_all();
        if (left) req_message("IlaMED - Instrument fine tune", "%d instruments added to the song.\n%d found no empty slot.", got, left);
        else app_status("Instruments: %d added to the song", got);
        return;
    }
    if (app.modified && !req_confirm("IlaMED", "Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    if (!must_keep) for (i = 1; i <= pend->nvsrc; i++) v2s_source_keep(pend, i, 0, NULL);   /* back to a link */
    song_check_sources(pend);
    {
        Song *n = pend;
        pend = NULL;                    /* app_replace_song updates the windows: this one has nothing left */
        cur = 0;
        app_replace_song(n);
    }
    winmgr_close(w);
    app_status("Converted: the module replaced the song");
}

static void resample(void)
{
    Instrument *in = in_cur();
    uint8_t *v = NULL;
    uint32_t size = 0, ls, ll, old;
    char msg[160];
    int ok;
    if (!in) return;
    ls = in->smp.loop_start; ll = in->smp.loop_len; old = in->smp.base_rate;
    silence();
    if (in->src.vgm) v = v2s_source_load(pend, in->src.vgm, NULL, &size);
    ok = v2s_resample(pend, cur, (uint32_t)rate_f, v, size, msg, sizeof msg);
    free(v);
    if (ok && ll && old && in->smp.loop_len == 0) {        /* the loop it had, at the new rate */
        in->smp.loop_start = (uint32_t)((uint64_t)ls * in->smp.base_rate / old);
        in->smp.loop_len = (uint32_t)((uint64_t)ll * in->smp.base_rate / old);
        if (in->smp.loop_start + in->smp.loop_len > in->smp.length) in->smp.loop_len = 0;
    }
    wave_all(&wv, &in->smp);
    rate_f = (long)in->smp.base_rate;
    snprintf(note, sizeof note, "%s", msg);
}

static int sounding;                      /* Play started a sound that the ticks have not yet seen end */

static void play(Instrument *in)
{
    if (!in) return;
    sounding = 1;
    read_fields();
    app_lock(); player_audition(&app.player, in, 0, looping); app_unlock();
    snprintf(note, sizeof note, looping ? "Playing over and over: move the loop, the sound follows. Stop or Space ends it." : "Playing once.");
}

static void step(IlaWin *w, int dir)
{
    read_fields();
    if (cur && step_from(cur, dir)) go_to(step_from(cur, dir));
    else snprintf(note, sizeof note, dir < 0 ? "This is the first instrument." : "This is the last instrument.");
    refresh(w);
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    Instrument *in = in_cur();
    int k;
    switch (m->Class) {
    case IDCMP_NEWSIZE: read_fields(); winmgr_rebuild(w); return;
    case IDCMP_INACTIVEWINDOW: wv.drag = 0; wave_rmb(w->win, &wv, -1, -1); return;    /* the menus back on the right button */
    case IDCMP_INTUITICKS: {
        const long pos = in ? wave_play_pos(&in->smp) : -1;
        wave_rmb(w->win, &wv, m->MouseX, m->MouseY);
        if (in) wave_cursor(w->win->RPort, &wv, pos);
        if (sounding && pos < 0) {                      /* it ended, or Esc / Stop / Space stopped it: the line says so */
            sounding = 0;
            snprintf(note, sizeof note, "Stopped.");
            fields(w);
        }
        return;
    }
    case IDCMP_RAWKEY:
        if (m->Code == 0x40) {                          /* Space: Play / Stop */
            if (in && wave_play_pos(&in->smp) < 0) { play(in); fields(w); }
            else { silence(); wave_cursor(w->win->RPort, &wv, -1); }
            return;
        }
        if (m->Code == 0x4C || m->Code == 0x4D) { step(w, m->Code == 0x4C ? -1 : 1); return; }   /* Up / Down */
        if (m->Code == 0xC0 || m->Code == 0xCC || m->Code == 0xCD || m->Code == 0xCE || m->Code == 0xCF || m->Code == 0xFA || m->Code == 0xFB) return;
        if (in && wave_wheel(&wv, &in->smp, m->Code, m->MouseX)) { draw(w); return; }
        if (in && (k = wave_key(in, m->Code, m->Qualifier, looping)) >= 0) { if (k) { fields(w); draw(w); } return; }
        app_handle_key(m);
        return;
    case IDCMP_MOUSEBUTTONS:
        if (!in) return;
        if (m->Code == SELECTDOWN && wave_inside(&wv, m->MouseX, m->MouseY)) {
            if (!wave_grab(&wv, &in->smp, m->MouseX, m->MouseY) && wave_click(&wv, in, 0, m->MouseX, looping)) { fields(w); draw(w); }
        } else if (m->Code == MENUDOWN && wave_inside(&wv, m->MouseX, m->MouseY)) {
            if (wave_click(&wv, in, 1, m->MouseX, looping)) { fields(w); draw(w); }
        } else if ((m->Code == SELECTUP || m->Code == MENUUP) && wv.drag) { wv.drag = 0; fields(w); }
        return;
    case IDCMP_MOUSEMOVE:
        if (in && g == gad[F_SCROLL]) { wave_scrolled(&wv, &in->smp, m->Code); paint(w); return; }
        wave_rmb(w->win, &wv, m->MouseX, m->MouseY);
        if (in && wave_drag(&wv, in, m->MouseX, looping)) { fields(w); draw(w); }
        return;
    case IDCMP_GADGETDOWN:
        if (in && g == gad[F_SCROLL]) { wave_scrolled(&wv, &in->smp, m->Code); paint(w); }
        return;
    case IDCMP_GADGETUP: break;
    default: return;
    }
    switch (g->GadgetID) {
    case F_SCROLL: if (in) { wave_scrolled(&wv, &in->smp, m->Code); paint(w); } return;
    case F_ZIN: case F_ZOUT: if (in) { wave_zoom(&wv, &in->smp, g->GadgetID == F_ZIN ? 1 : -1, -1); draw(w); } return;
    case F_ZALL: if (in) { wave_all(&wv, &in->smp); draw(w); } return;
    case F_PLAY: play(in); fields(w); return;
    case F_STOP: silence(); wave_cursor(w->win->RPort, &wv, -1); snprintf(note, sizeof note, "Stopped."); fields(w); return;
    case F_OVER: looping = (g->Flags & GFLG_SELECTED) != 0; loop_moved(); return;
    case F_ONLY:
        instr_only = (g->Flags & GFLG_SELECTED) != 0;
        snprintf(note, sizeof note, instr_only ? "Commit puts only the instruments into the empty slots of the song open."
                                               : "Commit replaces the song with the whole module.");
        fields(w);
        return;
    case F_LS: case F_LL: read_fields(); refresh(w); return;
    case F_RATE: read_fields(); return;
    case F_FIND:
        if (in) {
            uint32_t ls, ll;
            if (!smp_find_loop(&in->smp, &ls, &ll)) snprintf(note, sizeof note, "No loop found: the sound is too short or silent.");
            else {
                app_lock(); in->smp.loop_start = ls; in->smp.loop_len = ll; app_unlock();
                loop_moved();
                snprintf(note, sizeof note, "Loop found: from %lu, %lu frames long.", (unsigned long)ls, (unsigned long)ll);
            }
            refresh(w);
        }
        return;
    case F_NOLOOP:
        if (in) { app_lock(); in->smp.loop_len = 0; app_unlock(); loop_moved(); snprintf(note, sizeof note, "No loop: it plays once."); refresh(w); }
        return;
    case F_RESAMPLE: read_fields(); resample(); refresh(w); return;
    case F_DELETE:
        if (in) {
            const int next = step_from(cur, 1) ? step_from(cur, 1) : step_from(cur, -1);
            silence();
            instr_clear(in);
            go_to(next);
            snprintf(note, sizeof note, "Deleted: it will not be imported.");
            refresh(w);
        }
        return;
    case F_PREV: step(w, -1); return;
    case F_NEXT: step(w, 1); return;
    case F_COMMIT: commit(w); return;
    case F_CANCEL: winmgr_close(w); app_status("Fine tune cancelled: nothing went into the song"); return;   /* destroy() drops it */
    }
}

/* closed (w->win already NULL), not only rebuilt after a resize: the conversion goes */
static void destroy(IlaWin *w) { if (!w->win) drop(); }

IlaWin win_finetune = {
    "finetune", "IlaMED - Instrument fine tune",
    100, 60, 640, 340, 480, 260, TRUE,
    IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_INTUITICKS | IDCMP_GADGETDOWN | IDCMP_INACTIVEWINDOW,
    create, destroy, refresh, handle, refresh,
    NULL, NULL, NULL, NULL
};
