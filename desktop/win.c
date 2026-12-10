/*
 * IlaMED desktop - internal windows: drag by the title bar, close box on
 * the left (as on the Amiga), size box bottom right, click to bring to
 * front. Positions and sizes are saved with the settings.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define MAX_WINS 16
static DWin *order[MAX_WINS];      /* back .. front */
static int   nwin;
static DWin *all[MAX_WINS];
static int   nall;

static DWin *drag_w; static int drag_dx, drag_dy, drag_mode;   /* 1 move, 2 size */

static int title_h(void) { return ui_fh() + 4; }
static int size_box(void) { return ui_fh(); }

void win_register(DWin *w) { if (nall < MAX_WINS) all[nall++] = w; }

static void clamp(DWin *w)
{
    int minw = w->min_w * ui_fw(), minh = w->min_h * ui_fh() + title_h(), top = menu_bar_h();
    if (w->w < minw) w->w = minw;
    if (w->h < minh) w->h = minh;
    if (w->w > ui_w()) w->w = ui_w();
    if (w->h > ui_h() - top) w->h = ui_h() - top;
    if (w->x + w->w > ui_w()) w->x = ui_w() - w->w;
    if (w->y + w->h > ui_h()) w->y = ui_h() - w->h;
    if (w->x < 0) w->x = 0;
    if (w->y < top) w->y = top;      /* below the menu bar */
}

static void remove_order(DWin *w)
{
    int i, j;
    for (i = j = 0; i < nwin; i++) if (order[i] != w) order[j++] = order[i];
    nwin = j;
}

void win_front(DWin *w)
{
    if (!w->open) return;
    remove_order(w);
    if (nwin < MAX_WINS) order[nwin++] = w;
}

void win_open(DWin *w)
{
    if (w->w <= 0 || w->h <= 0) {
        w->x = w->def_x * ui_fw(); w->y = w->def_y * ui_fh();
        w->w = w->def_w * ui_fw(); w->h = w->def_h * ui_fh() + title_h();
    }
    clamp(w);
    w->open = 1;
    win_front(w);
}

void win_close(DWin *w) { if (w->open && w->on_close) w->on_close(w); w->open = 0; remove_order(w); }
void win_toggle(DWin *w) { if (w->open && nwin && order[nwin - 1] == w) win_close(w); else win_open(w); }
DWin *win_active(void) { return nwin ? order[nwin - 1] : NULL; }

void win_reset_layout(void)
{
    int i;
    for (i = 0; i < nall; i++) {
        int was = all[i]->open;
        all[i]->w = all[i]->h = 0;
        if (was) { win_close(all[i]); win_open(all[i]); }
    }
}

static void draw_frame(DWin *w, int active)
{
    int th = title_h(), fw = ui_fw();
    Rect tb = { w->x, w->y, w->w, th };
    ui_noclip();
    ui_fill(w->x, w->y, w->w, w->h, PEN_BG);
    ui_bevel(w->x, w->y, w->w, w->h, 0);
    ui_fill(tb.x + 1, tb.y + 1, tb.w - 2, tb.h - 2, active ? PEN_TITLE : PEN_TITLE_OFF);
    /* close box */
    ui_bevel(tb.x + 2, tb.y + 2, th - 4, th - 4, 0);
    ui_fill(tb.x + th / 2 - 2, tb.y + th / 2 - 2, 4, 4, PEN_BLACK);
    ui_clip((Rect){ tb.x + th, tb.y, tb.w - th - 2, th });
    ui_text(tb.x + th + fw / 2, tb.y + 2, active ? PEN_WHITE : PEN_BLACK, -1, w->title);
    ui_noclip();
    if (w->resizable) {
        int s = size_box();
        int x = w->x + w->w - s - 1, y = w->y + w->h - s - 1;
        ui_bevel(x, y, s, s, 0);
        ui_hline(x + 3, y + s - 4, s - 6, PEN_BLACK);
        ui_vline(x + s - 4, y + 3, s - 6, PEN_BLACK);
    }
}

static Rect inner(DWin *w)
{
    Rect r = { w->x + 2, w->y + title_h() + 1, w->w - 4, w->h - title_h() - 3 };
    if (w->resizable) r.h -= 0;
    return r;
}

/* frame interactions; must run before the windows draw their contents */
int win_mouse(void)
{
    int i, th = title_h();
    if (drag_w) {
        if (!ui_in.down) { drag_w = NULL; return 1; }
        if (drag_mode == 1) { drag_w->x = ui_in.mx - drag_dx; drag_w->y = ui_in.my - drag_dy; }
        else { drag_w->w = ui_in.mx - drag_w->x + drag_dx; drag_w->h = ui_in.my - drag_w->y + drag_dy; }
        clamp(drag_w);
        ui_in.consumed = 1;
        return 1;
    }
    if (!ui_in.pressed && !ui_in.rpressed && !ui_in.wheel) return 0;
    for (i = nwin - 1; i >= 0; i--) {
        DWin *w = order[i];
        if (ui_in.mx < w->x || ui_in.mx >= w->x + w->w || ui_in.my < w->y || ui_in.my >= w->y + w->h) continue;
        if (ui_in.pressed) {
            win_front(w);
            if (ui_in.my < w->y + th) {
                ui_in.consumed = 1;
                if (ui_in.mx < w->x + th) { win_close(w); return 1; }
                drag_w = w; drag_mode = 1; drag_dx = ui_in.mx - w->x; drag_dy = ui_in.my - w->y;
                return 1;
            }
            if (w->resizable && ui_in.mx >= w->x + w->w - size_box() - 1 && ui_in.my >= w->y + w->h - size_box() - 1) {
                ui_in.consumed = 1;
                drag_w = w; drag_mode = 2; drag_dx = w->x + w->w - ui_in.mx; drag_dy = w->y + w->h - ui_in.my;
                return 1;
            }
        }
        return 0;   /* the click belongs to this window's contents */
    }
    return 0;
}

void win_draw_all(void)
{
    int i;
    for (i = 0; i < nwin; i++) {
        DWin *w = order[i];
        UiInput saved = ui_in;
        int top = i == nwin - 1, covered = 0, j;
        /* mouse events only go to the topmost window under the pointer */
        for (j = i + 1; j < nwin; j++) {
            DWin *o = order[j];
            if (ui_in.mx >= o->x && ui_in.mx < o->x + o->w && ui_in.my >= o->y && ui_in.my < o->y + o->h) covered = 1;
        }
        if (covered) { ui_in.pressed = ui_in.released = ui_in.rpressed = 0; ui_in.wheel = 0; ui_in.mx = ui_in.my = -10000; }
        clamp(w);
        draw_frame(w, top);
        {
            Rect r = inner(w);
            ui_clip(r);
            if (w->draw) w->draw(w, r);
            ui_noclip();
        }
        if (w->resizable) {   /* the size box stays on top of the contents */
            int s = size_box(), x = w->x + w->w - s - 1, y = w->y + w->h - s - 1;
            ui_fill(x, y, s, s, PEN_BG);
            ui_bevel(x, y, s, s, 0);
            ui_hline(x + 3, y + s - 4, s - 6, PEN_BLACK);
            ui_vline(x + s - 4, y + 3, s - 6, PEN_BLACK);
        }
        if (covered) { int c = ui_in.consumed; ui_in = saved; ui_in.consumed = c; }
    }
}

void win_load_layout(const char *line)
{
    /* "win.<id>=x,y,w,h,open" */
    char id[32];
    int x, y, w, h, o, i;
    const char *eq = strchr(line, '=');
    if (strncmp(line, "win.", 4) || !eq || eq - line - 4 >= (int)sizeof(id)) return;
    memcpy(id, line + 4, eq - line - 4); id[eq - line - 4] = 0;
    if (sscanf(eq + 1, "%d,%d,%d,%d,%d", &x, &y, &w, &h, &o) != 5) return;
    for (i = 0; i < nall; i++)
        if (!strcmp(all[i]->id, id)) {
            all[i]->x = x; all[i]->y = y; all[i]->w = w; all[i]->h = h;
            if (o) win_open(all[i]); else all[i]->open = 0;
        }
}

void win_save_layout(FILE *f)
{
    int i;
    for (i = 0; i < nall; i++)
        if (all[i]->w > 0)
            fprintf(f, "win.%s=%d,%d,%d,%d,%d\n", all[i]->id, all[i]->x, all[i]->y, all[i]->w, all[i]->h, all[i]->open);
}
