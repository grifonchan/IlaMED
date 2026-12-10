/*
 * IlaMED - block (pattern) editor window, custom drawn in OctaMED style:
 *
 *   000 C-2 01 0C40 | --- 00 0000 | ...
 *
 * The cursor line stays in the middle of the window; while playing the
 * view follows the play position.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <string.h>

static int first_track;      /* horizontal scroll */

static const UBYTE col_x_compact[7] = { 0, 4, 5, 7, 8, 9, 10 };
static const UBYTE col_x_ext[13]    = { 0, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 17, 18 };

int tracker_ncols(void) { return app.prefs.show_ext_cols ? 13 : 7; }
static int track_chars(void) { return app.prefs.show_ext_cols ? 19 : 11; }
static int col_x(int c) { return app.prefs.show_ext_cols ? col_x_ext[c] : col_x_compact[c]; }
static int col_w(int c) { return c == 0 ? 3 : 1; }

#define GUTTER 4     /* "000 " */

typedef struct { WORD x0, y0, x1, y1; int rows_vis, tracks_vis, header_h; } Geo;

static void geometry(struct Window *w, Geo *g)
{
    int tw;
    g->x0 = w->BorderLeft + 2;
    g->y0 = w->BorderTop + 1;
    g->x1 = w->Width - w->BorderRight - 3;
    g->y1 = w->Height - w->BorderBottom - 2;
    g->header_h = app.fh + 4;
    g->rows_vis = (g->y1 - g->y0 - g->header_h) / app.fh;
    if (g->rows_vis < 1) g->rows_vis = 1;
    tw = (track_chars() + 1) * app.fw;
    g->tracks_vis = (g->x1 - g->x0 - GUTTER * app.fw) / tw;
    if (g->tracks_vis < 1) g->tracks_vis = 1;
}

static void fmt_cell(const Cell *c, char *out)
{
    static const char hx[] = "0123456789ABCDEF";
    note_name(c->note, out);
    out[3] = ' ';
    out[4] = c->instr ? hx[c->instr >> 4] : '0';
    out[5] = c->instr ? hx[c->instr & 15] : '0';
    out[6] = ' ';
    out[7] = hx[(c->cmd >> 4) & 15]; out[8] = hx[c->cmd & 15];
    out[9] = hx[c->arg >> 4]; out[10] = hx[c->arg & 15];
    if (app.prefs.show_ext_cols) {
        out[11] = ' ';
        out[12] = hx[(c->cmd2 >> 4) & 15]; out[13] = hx[c->cmd2 & 15];
        out[14] = hx[c->arg2 >> 4]; out[15] = hx[c->arg2 & 15];
        out[16] = ' ';
        if (c->vol) { out[17] = hx[(c->vol - 1) >> 4]; out[18] = hx[(c->vol - 1) & 15]; }
        else { out[17] = '-'; out[18] = '-'; }
        out[19] = 0;
    } else out[11] = 0;
}

static void draw_header(struct Window *w, const Geo *g)
{
    struct RastPort *rp = w->RPort;
    Song *s = app.song;
    int t, tw = (track_chars() + 1) * app.fw;
    char buf[40];
    SetAPen(rp, PEN_BG);
    RectFill(rp, g->x0, g->y0, g->x1, g->y0 + g->header_h - 1);
    sprintf(buf, "%03d", app.cur_block);
    draw_text(rp, g->x0, g->y0 + 2, PEN_BLACK, PEN_BG, buf, 3);
    for (t = 0; t < g->tracks_vis && first_track + t < block_width(app_block()); t++) {
        int tr = first_track + t;
        WORD x = g->x0 + GUTTER * app.fw + t * tw;
        int pk = app.mix.peak[tr] >> 9;   /* 0..63 */
        int mw = (track_chars() * app.fw - 8 * app.fw);
        draw_bevel(rp, x, g->y0, track_chars() * app.fw, g->header_h, s->track[tr].mute);
        sprintf(buf, "Trk %d", tr + 1);
        draw_text(rp, x + 3, g->y0 + 2, s->track[tr].mute ? PEN_DARK : PEN_BLACK, PEN_BG, buf, -1);
        /* VU meter */
        if (mw > 8) {
            WORD mx = x + 7 * app.fw, my = g->y0 + 3, mh = g->header_h - 6;
            int fill = pk * mw / 64;
            SetAPen(rp, PEN_DARK); RectFill(rp, mx, my, mx + mw - 1, my + mh - 1);
            if (fill > 0) { SetAPen(rp, fill > mw * 7 / 8 ? PEN_RED : PEN_GREEN); RectFill(rp, mx, my, mx + fill - 1, my + mh - 1); }
        }
    }
}

static void draw_rows(struct Window *w)
{
    struct RastPort *rp = w->RPort;
    Song *s = app.song;
    Block *b;
    Geo g;
    int i, t, center, tw;
    BOOL playing = app.player.mode != PLAY_STOP;
    int play_row = -1;
    char buf[24];

    if (!w) return;
    geometry(w, &g);
    b = app_block();
    tw = (track_chars() + 1) * app.fw;
    /* keep cursor track visible */
    if (app.cur_track < first_track) first_track = app.cur_track;
    if (app.cur_track >= first_track + g.tracks_vis) first_track = app.cur_track - g.tracks_vis + 1;
    if (app.cur_track >= block_width(b)) app.cur_track = block_width(b) - 1;     /* the block's own tracks */
    if (app.cur_track < first_track) first_track = app.cur_track;
    if (first_track > block_width(b) - 1) first_track = 0;

    if (playing && app.player.vis_block == app.cur_block) play_row = app.player.vis_row;
    draw_header(w, &g);
    center = g.rows_vis / 2;
    for (i = 0; i < g.rows_vis; i++) {
        int row = app.cur_row - center + i;
        WORD y = g.y0 + g.header_h + i * app.fh;
        UBYTE bg = PEN_ED_BG;
        if (row < 0 || row >= b->rows) {
            SetAPen(rp, PEN_ED_BG);
            RectFill(rp, g.x0, y, g.x1, y + app.fh - 1);
            continue;
        }
        if (row == app.cur_row) bg = PEN_ACCENT;
        else if (row == play_row) bg = PEN_ED_PLAY;
        else if (s->lpb > 0 && row % s->lpb == 0) bg = PEN_ED_BEAT;
        SetAPen(rp, bg);
        RectFill(rp, g.x0, y, g.x1, y + app.fh - 1);
        sprintf(buf, "%03d", row);
        draw_text(rp, g.x0, y, PEN_ED_TEXT, bg, buf, 3);
        for (t = 0; t < g.tracks_vis && first_track + t < block_width(b); t++) {
            int tr = first_track + t;
            Cell *c = block_cell(b, row, tr);
            WORD x = g.x0 + GUTTER * app.fw + t * tw;
            BOOL muted = s->track[tr].mute;
            fmt_cell(c, buf);
            draw_text(rp, x, y, muted ? PEN_ED_MUTED : (c->note ? PEN_ED_NOTE : PEN_ED_TEXT), bg, buf, 3);
            draw_text(rp, x + 4 * app.fw, y, muted ? PEN_ED_MUTED : (c->instr ? PEN_ED_INSTR : PEN_ED_TEXT), bg, buf + 4, 2);
            draw_text(rp, x + 7 * app.fw, y, muted ? PEN_ED_MUTED : ((c->cmd || c->arg) ? PEN_ED_CMD : PEN_ED_TEXT), bg, buf + 7, 4);
            if (app.prefs.show_ext_cols) {
                draw_text(rp, x + 12 * app.fw, y, muted ? PEN_ED_MUTED : ((c->cmd2 || c->arg2) ? PEN_ED_CMD : PEN_ED_TEXT), bg, buf + 12, 4);
                draw_text(rp, x + 17 * app.fw, y, muted ? PEN_ED_MUTED : (c->vol ? PEN_ED_INSTR : PEN_ED_TEXT), bg, buf + 17, 2);
            }
            /* separator */
            SetAPen(rp, PEN_DARK);
            Move(rp, x + track_chars() * app.fw + app.fw / 2, y);
            Draw(rp, x + track_chars() * app.fw + app.fw / 2, y + app.fh - 1);
            /* cursor */
            if (row == app.cur_row && tr == app.cur_track) {
                int cx = col_x(app.cur_col), cw = col_w(app.cur_col);
                draw_text(rp, x + cx * app.fw, y, PEN_BLACK, app.edit_mode ? PEN_RED : PEN_CURSOR, buf + cx, cw);
            }
        }
    }
}

void tracker_redraw_rows(void)
{
    if (win_tracker.win) draw_rows(win_tracker.win);
}

static void render(IlaWin *w)
{
    struct Window *win = w->win;
    SetAPen(win->RPort, PEN_BG);
    RectFill(win->RPort, win->BorderLeft, win->BorderTop, win->Width - win->BorderRight - 1, win->Height - win->BorderBottom - 1);
    draw_rows(win);
}

static void click(IlaWin *w, WORD mx, WORD my)
{
    Geo g;
    Song *s = app.song;
    int tw, t, row, cx, c;
    geometry(w->win, &g);
    tw = (track_chars() + 1) * app.fw;
    if (mx < g.x0 + GUTTER * app.fw) return;
    t = (mx - g.x0 - GUTTER * app.fw) / tw;
    if (t >= g.tracks_vis || first_track + t >= block_width(app_block())) return;
    if (my < g.y0 + g.header_h) {          /* header: toggle mute */
        s->track[first_track + t].mute = !s->track[first_track + t].mute;
        draw_rows(w->win);
        return;
    }
    row = app.cur_row - g.rows_vis / 2 + (my - g.y0 - g.header_h) / app.fh;
    if (row < 0 || row >= app_block()->rows) return;
    cx = ((mx - g.x0 - GUTTER * app.fw) % tw) / app.fw;
    app.cur_track = first_track + t;
    app.cur_row = row;
    app.cur_col = 0;
    for (c = 0; c < tracker_ncols(); c++) if (cx >= col_x(c)) app.cur_col = c;
    draw_rows(w->win);
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    switch (m->Class) {
    case IDCMP_RAWKEY: app_handle_key(m); break;
    case IDCMP_MOUSEBUTTONS:
        if (m->Code == SELECTDOWN) click(w, m->MouseX, m->MouseY);
        break;
    case IDCMP_NEWSIZE: render(w); break;
    }
}

static void update(IlaWin *w) { draw_rows(w->win); }

IlaWin win_tracker = {
    "tracker", "IlaMED - Block Editor",
    0, 140, 640, 300, 300, 120, TRUE,
    IDCMP_MOUSEBUTTONS,
    NULL, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
