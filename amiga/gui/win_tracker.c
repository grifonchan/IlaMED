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
#include <proto/layers.h>
#include <graphics/layers.h>
#include <graphics/clip.h>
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

/* What is on the screen, row by row, so that while the block plays only what changed is drawn again: the window scrolls
 * with a blit, and a row that is already right is left alone. Exact copies of what a row is drawn from, not a check sum.
 * Larger windows than this are always drawn in full */
#define CACHE_ROWS   128
#define CACHE_TRACKS 24
typedef struct {
    WORD row;                        /* -1: outside the block */
    UBYTE bg, cur_col, cur_track, edit;   /* the cursor, on its row only */
    ULONG muted;
    Cell cell[CACHE_TRACKS];
} RowKey;
static struct {
    struct Window *win;              /* 0: nothing to trust */
    const Block *block;
    WORD x0, y0, x1, y1, fw, fh, chars, first_track, tracks, rows_vis;
    WORD hdr_block;
    ULONG hdr_muted;
    RowKey key[CACHE_ROWS];
} shown;

static void row_key(RowKey *k, const Block *b, int row, int play_row, int ntracks)
{
    const Song *s = app.song;
    int t;
    memset(k, 0, sizeof(*k));
    k->row = -1;
    if (row < 0 || row >= b->rows) return;
    k->row = (WORD)row;
    k->bg = PEN_ED_BG;
    if (row == app.cur_row) { k->bg = PEN_ACCENT; k->cur_col = (UBYTE)app.cur_col; k->cur_track = (UBYTE)app.cur_track; k->edit = app.edit_mode ? 1 : 0; }
    else if (row == play_row) k->bg = PEN_ED_PLAY;
    else if (s->lpb > 0 && row % s->lpb == 0) k->bg = PEN_ED_BEAT;
    for (t = 0; t < ntracks; t++) {
        if (s->track[first_track + t].mute) k->muted |= 1UL << t;
        k->cell[t] = *block_cell((Block *)b, row, first_track + t);
    }
}

static ULONG muted_mask(int ntracks)
{
    ULONG m = 0;
    int t;
    for (t = 0; t < ntracks; t++) if (app.song->track[first_track + t].mute) m |= 1UL << t;
    return m;
}

/* A row is put together off screen and copied onto the window when it is whole: filled and then written in place, the
 * moment in between showed as black lines while the block played */
static struct { struct BitMap *bm; struct RastPort rp; WORD w, h; struct Screen *scr; } rowbuf;

void tracker_release(void)          /* before the screen closes */
{
    if (rowbuf.bm) { WaitBlit(); FreeBitMap(rowbuf.bm); }
    rowbuf.bm = NULL;
    shown.win = NULL;
}

static struct RastPort *row_buffer(struct Window *w, WORD width)
{
    if (rowbuf.bm && (rowbuf.scr != w->WScreen || rowbuf.w < width || rowbuf.h != app.fh)) tracker_release();
    if (!rowbuf.bm) {
        rowbuf.bm = AllocBitMap((ULONG)width, (ULONG)app.fh, GetBitMapAttr(w->RPort->BitMap, BMA_DEPTH), BMF_MINPLANES, w->RPort->BitMap);
        if (!rowbuf.bm) return NULL;
        InitRastPort(&rowbuf.rp);
        rowbuf.rp.BitMap = rowbuf.bm;
        rowbuf.scr = w->WScreen; rowbuf.w = width; rowbuf.h = (WORD)app.fh;
    }
    SetFont(&rowbuf.rp, w->RPort->Font);
    return &rowbuf.rp;
}

static void draw_vu(struct RastPort *rp, const Geo *g, int t, WORD x)
{
    int pk = app.mix.peak[first_track + t] >> 9;   /* 0..63 */
    int mw = (track_chars() * app.fw - 8 * app.fw);
    if (mw > 8) {
        WORD mx = x + 7 * app.fw, my = g->y0 + 3, mh = g->header_h - 6;
        int fill = pk * mw / 64;
        SetAPen(rp, PEN_DARK); RectFill(rp, mx, my, mx + mw - 1, my + mh - 1);
        if (fill > 0) { SetAPen(rp, fill > mw * 7 / 8 ? PEN_RED : PEN_GREEN); RectFill(rp, mx, my, mx + fill - 1, my + mh - 1); }
    }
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
        draw_bevel(rp, x, g->y0, track_chars() * app.fw, g->header_h, s->track[tr].mute);
        sprintf(buf, "Trk %d", tr + 1);
        draw_text(rp, x + 3, g->y0 + 2, s->track[tr].mute ? PEN_DARK : PEN_BLACK, PEN_BG, buf, -1);
        draw_vu(rp, g, t, x);
    }
}

/* screen row i, from its key */
static void draw_row(struct Window *w, const Geo *g, const RowKey *k, int i, int ntracks, BOOL fits)
{
    /* off screen only when every track fits: a bitmap of its own has no layer to clip what reaches past it */
    struct RastPort *off = fits ? row_buffer(w, g->x1 - g->x0 + 1) : NULL, *rp = off ? off : w->RPort;
    int t, row = k->row, tw = (track_chars() + 1) * app.fw;
    WORD sy = g->y0 + g->header_h + i * app.fh;
    const WORD y = off ? 0 : sy, x0 = off ? 0 : g->x0, x1 = off ? g->x1 - g->x0 : g->x1;
    UBYTE bg = k->bg;
    Block *b = app_block();
    char buf[24];
    SetAPen(rp, row < 0 ? PEN_ED_BG : bg);
    RectFill(rp, x0, y, x1, y + app.fh - 1);
    if (row >= 0) { sprintf(buf, "%03d", row); draw_text(rp, x0, y, PEN_ED_TEXT, bg, buf, 3); }
    for (t = 0; row >= 0 && t < ntracks; t++) {
        int tr = first_track + t;
        Cell *c = block_cell(b, row, tr);
        WORD x = x0 + GUTTER * app.fw + t * tw;
        BOOL muted = app.song->track[tr].mute;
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
    if (off) BltBitMapRastPort(rowbuf.bm, 0, 0, w->RPort, g->x0, sy, g->x1 - g->x0 + 1, app.fh, 0xC0);
}

/* is some window in front of this part of ours? A scroll would then bring in pixels that are not there (a simple refresh
 * window keeps none behind the others) and the refresh it asks for costs more than drawing the rows */
static BOOL covered(struct Window *w, WORD x0, WORD y0, WORD x1, WORD y1)
{
    struct Layer *l;
    BOOL yes = FALSE;
    x0 += w->LeftEdge; x1 += w->LeftEdge; y0 += w->TopEdge; y1 += w->TopEdge;
    LockLayerInfo(&w->WScreen->LayerInfo);
    for (l = w->WLayer->front; l && !yes; l = l->front)
        yes = l->bounds.MinX <= x1 && l->bounds.MaxX >= x0 && l->bounds.MinY <= y1 && l->bounds.MaxY >= y0;
    UnlockLayerInfo(&w->WScreen->LayerInfo);
    return yes;
}

/* follow: the play position moved, only what changed is drawn; else everything */
static void draw_rows(struct Window *w, BOOL follow)
{
    struct RastPort *rp;
    Block *b;
    Geo g;
    int i, center, ntracks, hb;
    BOOL playing = app.player.mode != PLAY_STOP, cached;
    int play_row = -1;
    ULONG muted;

    if (!w) return;
    rp = w->RPort;
    geometry(w, &g);
    b = app_block();
    /* keep cursor track visible */
    if (app.cur_track < first_track) first_track = app.cur_track;
    if (app.cur_track >= first_track + g.tracks_vis) first_track = app.cur_track - g.tracks_vis + 1;
    if (app.cur_track >= block_width(b)) app.cur_track = block_width(b) - 1;     /* the block's own tracks */
    if (app.cur_track < first_track) first_track = app.cur_track;
    if (first_track > block_width(b) - 1) first_track = 0;

    if (playing && app.player.vis_block == app.cur_block) play_row = app.player.vis_row;
    ntracks = block_width(b) - first_track;
    if (ntracks > g.tracks_vis) ntracks = g.tracks_vis;
    /* (a track wider than the window would reach past what is scrolled: not cached) */
    cached = g.rows_vis <= CACHE_ROWS && ntracks <= CACHE_TRACKS && (GUTTER + ntracks * (track_chars() + 1)) * app.fw <= g.x1 - g.x0 + 1;
    hb = app.cur_block;
    muted = cached ? muted_mask(ntracks) : 0;
    center = g.rows_vis / 2;
    follow = follow && cached && shown.win == w && shown.block == b && shown.x0 == g.x0 && shown.y0 == g.y0
             && shown.x1 == g.x1 && shown.y1 == g.y1 && shown.fw == app.fw && shown.fh == app.fh && shown.chars == track_chars()
             && shown.first_track == first_track && shown.tracks == ntracks && shown.rows_vis == g.rows_vis;

    if (follow && shown.hdr_block == hb && shown.hdr_muted == muted) {
        for (i = 0; i < ntracks; i++) draw_vu(rp, &g, i, g.x0 + GUTTER * app.fw + i * (track_chars() + 1) * app.fw);
    } else
        draw_header(w, &g);

    if (follow) {
        /* the row that was in the middle is this many rows higher now (or lower) */
        int d = 0, old = -1;
        for (i = 0; i < g.rows_vis; i++) if (shown.key[i].row >= 0) { old = shown.key[i].row - i + center; break; }
        if (old >= 0) d = app.cur_row - old;
        if (d && d < g.rows_vis / 2 && d > -(g.rows_vis / 2)
            && !covered(w, g.x0, g.y0 + g.header_h, g.x1, g.y0 + g.header_h + g.rows_vis * app.fh - 1)) {
            WORD y = g.y0 + g.header_h;
            /* the pixels are only copied: nothing is cleared, the rows that change are copied over afterwards */
            ClipBlit(rp, g.x0, y + (d > 0 ? d * app.fh : 0), rp, g.x0, y + (d < 0 ? -d * app.fh : 0),
                     g.x1 - g.x0 + 1, (g.rows_vis - (d > 0 ? d : -d)) * app.fh, 0xC0);
            if (d > 0) {
                memmove(&shown.key[0], &shown.key[d], (size_t)(g.rows_vis - d) * sizeof(RowKey));
                for (i = g.rows_vis - d; i < g.rows_vis; i++) shown.key[i].row = -2;     /* never equal: drawn */
            } else {
                memmove(&shown.key[-d], &shown.key[0], (size_t)(g.rows_vis + d) * sizeof(RowKey));
                for (i = 0; i < -d; i++) shown.key[i].row = -2;
            }
        }
    }

    for (i = 0; i < g.rows_vis; i++) {
        RowKey k;
        row_key(&k, b, app.cur_row - center + i, play_row, cached ? ntracks : 0);
        if (follow && !memcmp(&k, &shown.key[i], sizeof(k))) continue;
        draw_row(w, &g, &k, i, ntracks, cached || (GUTTER + ntracks * (track_chars() + 1)) * app.fw <= g.x1 - g.x0 + 1);
        if (cached) shown.key[i] = k;
    }

    shown.win = cached ? w : NULL;
    shown.block = b;
    shown.x0 = g.x0; shown.y0 = g.y0; shown.x1 = g.x1; shown.y1 = g.y1;
    shown.fw = app.fw; shown.fh = app.fh; shown.chars = track_chars();
    shown.first_track = first_track; shown.tracks = ntracks; shown.rows_vis = g.rows_vis;
    shown.hdr_block = hb; shown.hdr_muted = muted;
}

void tracker_redraw_rows(void)
{
    if (win_tracker.win) draw_rows(win_tracker.win, FALSE);
}

/* the play position moved (follow_play) */
void tracker_follow(void)
{
    if (win_tracker.win) draw_rows(win_tracker.win, TRUE);
}

static void render(IlaWin *w)
{
    struct Window *win = w->win;
    SetAPen(win->RPort, PEN_BG);
    RectFill(win->RPort, win->BorderLeft, win->BorderTop, win->Width - win->BorderRight - 1, win->Height - win->BorderBottom - 1);
    draw_rows(win, FALSE);
    shown.win = NULL;       /* a refresh paints the damaged parts only: the next play step draws everything */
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
        draw_rows(w->win, FALSE);
        return;
    }
    row = app.cur_row - g.rows_vis / 2 + (my - g.y0 - g.header_h) / app.fh;
    if (row < 0 || row >= app_block()->rows) return;
    cx = ((mx - g.x0 - GUTTER * app.fw) % tw) / app.fw;
    app.cur_track = first_track + t;
    app.cur_row = row;
    app.cur_col = 0;
    for (c = 0; c < tracker_ncols(); c++) if (cx >= col_x(c)) app.cur_col = c;
    draw_rows(w->win, FALSE);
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

static void update(IlaWin *w) { draw_rows(w->win, FALSE); }

IlaWin win_tracker = {
    "tracker", "IlaMED - Block Editor",
    0, 140, 640, 300, 300, 120, TRUE,
    IDCMP_MOUSEBUTTONS,
    NULL, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
