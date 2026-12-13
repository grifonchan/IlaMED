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

static IlaWin *all_wins[] = { &win_main, &win_tracker, &win_instr, &win_chiplab, &win_vgm, &win_v2s, &win_assist, &win_compact, &win_seq, &win_mixer, &win_sample, &win_synth, &win_midi, NULL };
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
    winmgr_store(w);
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
