/*
 * IlaMED desktop - internal windows: drag by the title bar, close box on
 * the left (as on the Amiga), size box bottom right, click to bring to
 * front. Positions and sizes are saved with the settings.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "winsnap.h"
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

/* the room for the windows: under the menu bar */
static SnapBox area(void) { SnapBox a = { 0, menu_bar_h(), ui_w(), ui_h() - menu_bar_h() }; return a; }
/* the other open windows */
static int others(const DWin *w, SnapBox *o)
{
    int i, n = 0;
    for (i = 0; i < nwin; i++) if (order[i] != w) { o[n].x = order[i]->x; o[n].y = order[i]->y; o[n].w = order[i]->w; o[n].h = order[i]->h; n++; }
    return n;
}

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

/* Fit to screen: the window as large as the free room around it lets it be */
void win_fit(DWin *w)
{
    SnapBox o[MAX_WINS], r;
    int n;
    if (!w || !w->open) return;
    if (!w->resizable) return;
    r.x = w->x; r.y = w->y; r.w = w->w; r.h = w->h;
    n = others(w, o);
    winsnap_fit(&r, o, n, area());
    w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
    clamp(w);
}

/* all of them, from the top left one on */
void win_fit_all(void)
{
    DWin *l[MAX_WINS];
    int i, j, n = 0;
    for (i = 0; i < nwin; i++) l[n++] = order[i];
    for (i = 1; i < n; i++) {
        DWin *v = l[i];
        for (j = i - 1; j >= 0 && (l[j]->y > v->y || (l[j]->y == v->y && l[j]->x > v->x)); j--) l[j + 1] = l[j];
        l[j + 1] = v;
    }
    for (i = 0; i < n; i++) win_fit(l[i]);
}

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

/* the edges of a window under the pointer: 1 left, 2 right, 4 top, 8 bottom (0 none) */
#define E_L 1
#define E_R 2
#define E_T 4
#define E_B 8
static int edge_at(const DWin *w, int mx, int my)
{
    int g = 3, e = 0;
    if (!w->resizable || mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h) return 0;
    if (mx < w->x + g && my >= w->y + title_h()) e |= E_L;
    if (mx >= w->x + w->w - g) e |= E_R;
    if (my < w->y + 2 && mx >= w->x + title_h()) e |= E_T;
    if (my >= w->y + w->h - g) e |= E_B;
    if (mx >= w->x + w->w - size_box() - 1 && my >= w->y + w->h - size_box() - 1) e = E_R | E_B;   /* the size box */
    return e;
}

/* what a resize started with: the window, the others, the pointer */
static SnapBox st_box, st_o[MAX_WINS];
static DWin *st_ow[MAX_WINS];
static int st_n, st_mx, st_my;

static void resize_drag(void)
{
    DWin *w = drag_w;
    SnapBox r = st_box, o[MAX_WINS];
    int dx = ui_in.mx - st_mx, dy = ui_in.my - st_my, i;
    int minw = w->min_w * ui_fw(), minh = w->min_h * ui_fh() + title_h(), free_ = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
    if (drag_mode & E_L) { r.x += dx; r.w -= dx; if (r.w < minw) { r.x -= minw - r.w; r.w = minw; } }
    if (drag_mode & E_R) { r.w += dx; if (r.w < minw) r.w = minw; }
    if (drag_mode & E_T) { r.y += dy; r.h -= dy; if (r.h < minh) { r.y -= minh - r.h; r.h = minh; } }
    if (drag_mode & E_B) { r.h += dy; if (r.h < minh) r.h = minh; }
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < menu_bar_h()) { r.h -= menu_bar_h() - r.y; r.y = menu_bar_h(); }
    memcpy(o, st_o, sizeof(SnapBox) * st_n);
    if (!free_) {
        /* the right and bottom sides snap to the windows not glued to them; the glued ones follow the sides moved */
        int mw[MAX_WINS], mh[MAX_WINS], m = 0;
        SnapBox f[MAX_WINS];
        if (drag_mode & (E_R | E_B)) {
            for (i = 0; i < st_n; i++) {
                int glued = (o[i].x == st_box.x + st_box.w || o[i].y == st_box.y + st_box.h);
                if (!glued) f[m++] = o[i];
            }
            {
                SnapBox s2 = r;
                winsnap_size(&s2, f, m, area(), ui_fw() * 3 / 2, minw, minh);
                if (drag_mode & E_R) r.w = s2.w;
                if (drag_mode & E_B) r.h = s2.h;
            }
        }
        for (i = 0; i < st_n; i++) { mw[i] = st_ow[i]->min_w * ui_fw(); mh[i] = st_ow[i]->min_h * ui_fh() + title_h(); }
        winsnap_glue(st_box, &r, o, mw, mh, st_n);
    }
    for (i = 0; i < st_n; i++) { st_ow[i]->x = o[i].x; st_ow[i]->y = o[i].y; st_ow[i]->w = o[i].w; st_ow[i]->h = o[i].h; }
    w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
    clamp(w);
}

static void start_resize(DWin *w, int edges)
{
    int i;
    drag_w = w; drag_mode = edges | 16;
    st_box.x = w->x; st_box.y = w->y; st_box.w = w->w; st_box.h = w->h;
    st_mx = ui_in.mx; st_my = ui_in.my;
    for (i = st_n = 0; i < nwin; i++) if (order[i] != w) {
        st_ow[st_n] = order[i];
        st_o[st_n].x = order[i]->x; st_o[st_n].y = order[i]->y; st_o[st_n].w = order[i]->w; st_o[st_n].h = order[i]->h;
        st_n++;
    }
}

/* the pointer's shape over a window's edges */
static void edge_cursor(int e)
{
    static SDL_Cursor *cur[5];
    static int now = -1;
    int k = !e ? 0 : e == (E_R | E_B) || e == (E_L | E_T) ? 3 : e == (E_R | E_T) || e == (E_L | E_B) ? 4 : (e & (E_L | E_R)) ? 1 : 2;
    static const SDL_SystemCursor sys[5] = { SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_EW_RESIZE, SDL_SYSTEM_CURSOR_NS_RESIZE,
                                             SDL_SYSTEM_CURSOR_NWSE_RESIZE, SDL_SYSTEM_CURSOR_NESW_RESIZE };
    if (k == now) return;
    if (!cur[k]) cur[k] = SDL_CreateSystemCursor(sys[k]);
    if (cur[k]) SDL_SetCursor(cur[k]);
    now = k;
}

/* frame interactions; must run before the windows draw their contents */
int win_mouse(void)
{
    int i, th = title_h();
    if (drag_w) {
        if (!ui_in.down) { drag_w = NULL; edge_cursor(0); return 1; }
        if (drag_mode & 16) { resize_drag(); ui_in.consumed = 1; return 1; }
        drag_w->x = ui_in.mx - drag_dx; drag_w->y = ui_in.my - drag_dy;
        clamp(drag_w);
        if (!(SDL_GetModState() & SDL_KMOD_SHIFT)) {      /* near the others or the edges: against them (Shift: free) */
            SnapBox o[MAX_WINS], r = { drag_w->x, drag_w->y, drag_w->w, drag_w->h };
            int n = others(drag_w, o);
            winsnap_move(&r, o, n, area(), ui_fw() * 3 / 2);
            drag_w->x = r.x; drag_w->y = r.y;
            clamp(drag_w);
        }
        ui_in.consumed = 1;
        return 1;
    }
    {   /* the pointer over an edge of the window on top there */
        int e = 0;
        for (i = nwin - 1; i >= 0; i--) {
            DWin *w = order[i];
            if (ui_in.mx < w->x || ui_in.mx >= w->x + w->w || ui_in.my < w->y || ui_in.my >= w->y + w->h) continue;
            e = edge_at(w, ui_in.mx, ui_in.my);
            break;
        }
        edge_cursor(e);
    }
    if (!ui_in.pressed && !ui_in.rpressed && !ui_in.wheel) return 0;
    for (i = nwin - 1; i >= 0; i--) {
        DWin *w = order[i];
        int e;
        if (ui_in.mx < w->x || ui_in.mx >= w->x + w->w || ui_in.my < w->y || ui_in.my >= w->y + w->h) continue;
        if (ui_in.pressed) {
            win_front(w);
            if ((e = edge_at(w, ui_in.mx, ui_in.my)) != 0) { ui_in.consumed = 1; start_resize(w, e); return 1; }
            if (ui_in.my < w->y + th) {
                ui_in.consumed = 1;
                if (ui_in.mx < w->x + th) { win_close(w); return 1; }
                drag_w = w; drag_mode = 1; drag_dx = ui_in.mx - w->x; drag_dy = ui_in.my - w->y;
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
