/*
 * IlaMED - window manager: all windows share one IDCMP port, positions
 * and sizes are remembered in the prefs and restored on the next run.
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <string.h>
#include <stdio.h>
#include "winsnap.h"

static IlaWin *all_wins[] = { &win_main, &win_tracker, &win_instr, &win_chiplab, &win_vgm, &win_v2s, &win_assist, &win_compact, &win_seq, &win_mixer, &win_sample, &win_synth, &win_midi, &win_finetune, NULL };
struct Menu *app_menu;

IlaWin *winmgr_find(struct Window *win)
{
    int i;
    for (i = 0; all_wins[i]; i++) if (all_wins[i]->win == win) return all_wins[i];
    return NULL;
}

void winmgr_store(IlaWin *w)
{
    WinPref *p = prefs_win(&app.prefs, w->id);
    if (!p) return;
    if (w->win) {
        p->l = w->win->LeftEdge; p->t = w->win->TopEdge;
        p->w = w->win->Width;    p->h = w->win->Height;
        p->valid = 1;
    }
}

BOOL winmgr_open(IlaWin *w)
{
    WinPref *p;
    /* sizes in the window tables are for topaz 8: scale them to the font */
    WORD fw = app.fw > 0 ? app.fw : 8, fh = app.fh > 0 ? app.fh : 8;
    WORD l = w->def_l, t = w->def_t, ww = (WORD)(w->def_w * fw / 8), hh = (WORD)(w->def_h * fh / 8);
    WORD minw = (WORD)(w->min_w * fw / 8), minh = (WORD)(w->min_h * fh / 8);
    WORD sw = app.scr->Width, sh = app.scr->Height;
    if (w->win) { WindowToFront(w->win); ActivateWindow(w->win); return TRUE; }

    p = prefs_win(&app.prefs, w->id);
    if (p && p->valid) { l = p->l; t = p->t; if (w->sizeable && p->w > 0 && p->h > 0) { ww = p->w; hh = p->h; } }
    /* clamp to the current screen (mode may have changed) */
    if (ww > sw) ww = sw;
    if (hh > sh - app.scr->BarHeight - 1) hh = sh - app.scr->BarHeight - 1;
    if (minw > sw) minw = sw;
    if (minh > sh - app.scr->BarHeight - 1) minh = sh - app.scr->BarHeight - 1;
    if (ww < minw) ww = minw;
    if (hh < minh) hh = minh;
    if (l + ww > sw) l = sw - ww;
    if (t + hh > sh) t = sh - hh;
    if (l < 0) l = 0;
    if (t < app.scr->BarHeight + 1) t = app.scr->BarHeight + 1;

    w->glist = NULL;
    w->menu = NULL;
    /* open first, then build gadgets relative to the real borders */
    w->win = OpenWindowTags(NULL,
            WA_Left, l, WA_Top, t, WA_Width, ww, WA_Height, hh,
            WA_Title, (ULONG)w->title,
            WA_CustomScreen, (ULONG)app.scr,
            WA_IDCMP, 0,
            WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
            WA_SizeGadget, w->sizeable, WA_SizeBBottom, w->sizeable,
            WA_MinWidth, minw, WA_MinHeight, minh,
            WA_MaxWidth, ~0, WA_MaxHeight, ~0,
            WA_SimpleRefresh, TRUE,
            WA_Activate, TRUE,
            WA_NewLookMenus, TRUE,
            WA_ReportMouse, TRUE,
            WA_RMBTrap, FALSE,
            TAG_END);
    if (!w->win) return FALSE;
    SetFont(w->win->RPort, app.font);
    w->win->UserPort = app.port;
    ModifyIDCMP(w->win, w->idcmp | IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE |
                IDCMP_RAWKEY | IDCMP_MENUPICK | IDCMP_CHANGEWINDOW | BUTTONIDCMP | SLIDERIDCMP |
                STRINGIDCMP | CYCLEIDCMP | LISTVIEWIDCMP | INTEGERIDCMP);
    if (w->create && !w->create(w)) { winmgr_close(w); return FALSE; }
    if (w->glist) { AddGList(w->win, w->glist, (UWORD)~0, -1, NULL); RefreshGList(w->glist, w->win, NULL, -1); GT_RefreshWindow(w->win, NULL); }
    if (app_menu) SetMenuStrip(w->win, app_menu);
    if (w->render) w->render(w);
    if (p) { p->open = 1; }
    winmgr_store(w);
    return TRUE;
}

/* remove pending messages for this window from the shared port */
static void strip_msgs(struct Window *win)
{
    struct IntuiMessage *msg, *succ;
    Forbid();
    msg = (struct IntuiMessage *)win->UserPort->mp_MsgList.lh_Head;
    while ((succ = (struct IntuiMessage *)msg->ExecMessage.mn_Node.ln_Succ)) {
        if (msg->IDCMPWindow == win) {
            Remove((struct Node *)msg);
            ReplyMsg((struct Message *)msg);
        }
        msg = succ;
    }
    win->UserPort = NULL;
    ModifyIDCMP(win, 0);
    Permit();
}

static void close_internal(IlaWin *w, BOOL remember_open)
{
    WinPref *p;
    if (!w->win) return;
    if (!w->forget) winmgr_store(w);
    w->forget = 0;
    p = prefs_win(&app.prefs, w->id);
    if (p) p->open = remember_open ? 1 : 0;
    if (app_menu) ClearMenuStrip(w->win);
    strip_msgs(w->win);
    if (w->glist) RemoveGList(w->win, w->glist, -1);
    CloseWindow(w->win);
    w->win = NULL;
    if (w->destroy) w->destroy(w);
    if (w->glist) { FreeGadgets(w->glist); w->glist = NULL; }
}

void winmgr_close(IlaWin *w) { close_internal(w, FALSE); }

void winmgr_close_all(BOOL remember_open)
{
    int i;
    for (i = 0; all_wins[i]; i++) close_internal(all_wins[i], remember_open);
}

void winmgr_toggle(IlaWin *w)
{
    if (w->win) winmgr_close(w); else winmgr_open(w);
}

void winmgr_rebuild(IlaWin *w)
{
    if (!w->win) return;
    if (w->glist) { RemoveGList(w->win, w->glist, -1); }
    if (w->destroy) w->destroy(w);
    if (w->glist) { FreeGadgets(w->glist); w->glist = NULL; }
    /* clear inner area */
    SetAPen(w->win->RPort, PEN_BG);
    RectFill(w->win->RPort, w->win->BorderLeft, w->win->BorderTop,
             w->win->Width - w->win->BorderRight - 1, w->win->Height - w->win->BorderBottom - 1);
    if (w->create) w->create(w);
    if (w->glist) { AddGList(w->win, w->glist, (UWORD)~0, -1, NULL); RefreshGList(w->glist, w->win, NULL, -1); GT_RefreshWindow(w->win, NULL); }
    RefreshWindowFrame(w->win);
    if (w->render) w->render(w);
}

void winmgr_update_all(void)
{
    int i;
    for (i = 0; all_wins[i]; i++) if (all_wins[i]->win && all_wins[i]->update) all_wins[i]->update(all_wins[i]);
}

/* ---------------------------------------------------------------- snapping and fitting */
static SnapBox box_of(const struct Window *win) { SnapBox b = { win->LeftEdge, win->TopEdge, win->Width, win->Height }; return b; }
static SnapBox screen_room(void)
{
    SnapBox a = { 0, app.scr->BarHeight + 1, app.scr->Width, app.scr->Height - app.scr->BarHeight - 1 };
    return a;
}
static int other_boxes(const IlaWin *w, SnapBox *o)
{
    int i, n = 0;
    for (i = 0; all_wins[i]; i++) if (all_wins[i] != w && all_wins[i]->win) o[n++] = box_of(all_wins[i]->win);
    return n;
}

void winmgr_snap(IlaWin *w, UWORD qualifier)
{
    WinPref *p;
    SnapBox o[16], r, old;
    IlaWin *ow[16];
    int n = 0, i, d, resized;
    if (!w->win) return;
    w->forget = 0;                          /* placed again: its place is saved again */
    p = prefs_win(&app.prefs, w->id);
    r = box_of(w->win);
    if (!p || !p->valid) { winmgr_store(w); return; }
    old.x = p->l; old.y = p->t; old.w = p->w; old.h = p->h;
    resized = (old.w != r.w || old.h != r.h) && old.x == r.x && old.y == r.y;
    for (i = 0; all_wins[i] && n < 16; i++) if (all_wins[i] != w && all_wins[i]->win) { ow[n] = all_wins[i]; o[n] = box_of(all_wins[i]->win); n++; }
    if (!(qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))) {
        d = (app.fw > 0 ? app.fw : 8) * 3 / 2;
        if (resized) {
            /* the windows glued to its right or bottom side follow that side; the snapping goes to the others */
            SnapBox f[16];
            int minw[16], minh[16], m = 0, k;
            for (k = 0; k < n; k++) {
                int glued = (o[k].x == old.x + old.w && o[k].y < old.y + old.h && old.y < o[k].y + o[k].h) ||
                            (o[k].y == old.y + old.h && o[k].x < old.x + old.w && old.x < o[k].x + o[k].w);
                if (!glued) f[m++] = o[k];
            }
            winsnap_size(&r, f, m, screen_room(), d, w->win->MinWidth, w->win->MinHeight);
            for (k = 0; k < n; k++) { minw[k] = ow[k]->win->MinWidth; minh[k] = ow[k]->win->MinHeight; }
            {
                SnapBox before[16];
                memcpy(before, o, sizeof(SnapBox) * n);
                if (winsnap_glue(old, &r, o, minw, minh, n))
                    for (k = 0; k < n; k++)
                        if (memcmp(&before[k], &o[k], sizeof(SnapBox))) {
                            WinPref *q = prefs_win(&app.prefs, ow[k]->id);
                            ChangeWindowBox(ow[k]->win, o[k].x, o[k].y, o[k].w, o[k].h);
                            if (q) { q->l = o[k].x; q->t = o[k].y; q->w = o[k].w; q->h = o[k].h; q->valid = 1; }
                        }
            }
        } else {
            winsnap_move(&r, o, n, screen_room(), d);
            if (r.x + r.w > app.scr->Width) r.x = app.scr->Width - r.w;      /* never pushed out of the screen */
            if (r.y + r.h > app.scr->Height) r.y = app.scr->Height - r.h;
            if (r.x < 0) r.x = 0;
            if (r.y < 0) r.y = 0;
        }
        if (r.x != w->win->LeftEdge || r.y != w->win->TopEdge || r.w != w->win->Width || r.h != w->win->Height) {
            ChangeWindowBox(w->win, r.x, r.y, r.w, r.h);        /* comes back as another IDCMP_CHANGEWINDOW, already in place */
            p->l = r.x; p->t = r.y; p->w = r.w; p->h = r.h; p->valid = 1;
            return;
        }
    }
    winmgr_store(w);
}

static void fit_box(IlaWin *w, SnapBox *r, const SnapBox *o, int n)
{
    winsnap_fit(r, o, n, screen_room());
    if (r->w < w->win->MinWidth) r->w = w->win->MinWidth;
    if (r->h < w->win->MinHeight) r->h = w->win->MinHeight;
}

void winmgr_fit(IlaWin *w)
{
    SnapBox o[16], r;
    if (!w || !w->win || !w->sizeable) return;
    r = box_of(w->win);
    fit_box(w, &r, o, other_boxes(w, o));
    ChangeWindowBox(w->win, r.x, r.y, r.w, r.h);
}

/* all of them, from the top left one on; each against where the others will be */
void winmgr_fit_all(void)
{
    IlaWin *l[16];
    SnapBox b[16], o[16];
    int i, j, k, n = 0;
    for (i = 0; all_wins[i] && n < 16; i++) if (all_wins[i]->win) { l[n] = all_wins[i]; b[n] = box_of(all_wins[i]->win); n++; }
    for (i = 1; i < n; i++) {
        IlaWin *v = l[i]; SnapBox vb = b[i];
        for (j = i - 1; j >= 0 && (b[j].y > vb.y || (b[j].y == vb.y && b[j].x > vb.x)); j--) { l[j + 1] = l[j]; b[j + 1] = b[j]; }
        l[j + 1] = v; b[j + 1] = vb;
    }
    for (i = 0; i < n; i++) {
        int m = 0;
        if (!l[i]->sizeable) continue;
        for (k = 0; k < n; k++) if (k != i) o[m++] = b[k];
        fit_box(l[i], &b[i], o, m);
    }
    for (i = 0; i < n; i++) ChangeWindowBox(l[i]->win, b[i].x, b[i].y, b[i].w, b[i].h);
}

/* ---------------------------------------------------------------- size gadgets outside the screen */
static WinPref start_win[MAX_WINPREFS];
static int start_n;

void winmgr_keep_start(void)
{
    memcpy(start_win, app.prefs.win, sizeof start_win);
    start_n = app.prefs.nwin;
}

BOOL winmgr_check_out(IlaWin *only)
{
    int i, k;
    SnapBox scr = { 0, 0, app.scr->Width, app.scr->Height };
    for (i = 0; all_wins[i]; i++) {
        IlaWin *w = all_wins[i];
        WinPref *p;
        LONG c;
        if ((only && w != only) || !w->win || !w->sizeable) continue;
        if (!winsnap_size_box_out(box_of(w->win), scr, w->win->BorderBottom > 4 ? w->win->BorderBottom : 10)) continue;
        {
            char body[200];
            snprintf(body, sizeof body, "The size gadget of the window\n\"%s\"\nis outside the screen.\n\nSave its place and size anyway?",
                     w->title && w->title[0] ? w->title : w->id);
            c = req_choice("IlaMED", "Save it|Don't save it", body);
        }
        if (c == 1) continue;
        /* not saved: the place it had when the program started, or the default one */
        winmgr_store(w);
        p = prefs_win(&app.prefs, w->id);
        if (!p) continue;
        for (k = 0; k < start_n; k++) if (!strcmp(start_win[k].id, w->id)) break;
        if (k < start_n && start_win[k].valid) { p->l = start_win[k].l; p->t = start_win[k].t; p->w = start_win[k].w; p->h = start_win[k].h; }
        else { p->w = p->h = 0; p->l = w->def_l; p->t = w->def_t; }
        w->forget = 1;          /* closing it must not store its place again */
    }
    return TRUE;
}
