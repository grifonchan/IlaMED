/*
 * IlaMED - Sequence window: the playing sequence (left) and the block
 * list (right), as in OctaMED's "Playing sequence" / "Block list".
 *
 * Sequence: click = go to that position; Ins puts the selected block
 * after the cursor, Del removes the entry, Up/Down move it, Play starts
 * the song from there. Blocks: click = edit that block; New, Clone, Del,
 * name and length.
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <exec/lists.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

enum {
    S_SEQ = 1, S_SEQINS, S_SEQDEL, S_SEQUP, S_SEQDOWN, S_PLAY,
    S_BLK, S_BLKNEW, S_BLKCLONE, S_BLKDEL, S_BLKNAME, S_BLKROWS, S_COUNT
};

static struct Gadget *gad[S_COUNT];
static struct List seql, blkl;
static struct Node seqn[MAX_SEQ], blkn[MAX_BLOCKS];
static char seqt[MAX_SEQ][40], blkt[MAX_BLOCKS][44];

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
    if (g && id < S_COUNT) gad[id] = g;
    return g;
}

static void build_lists(void)
{
    Song *s = app.song;
    int i;
    NewList(&seql);
    for (i = 0; i < s->seq_len; i++) {
        int b = s->seq[i];
        snprintf(seqt[i], sizeof(seqt[i]), "%03d: %03d %.24s", i, b, b < s->num_blocks ? s->blocks[b]->name : "?");
        seqn[i].ln_Name = seqt[i];
        AddTail(&seql, &seqn[i]);
    }
    NewList(&blkl);
    for (i = 0; i < s->num_blocks; i++) {
        snprintf(blkt[i], sizeof(blkt[i]), "%03d %-24.24s %3d", i, s->blocks[i]->name, s->blocks[i]->rows);
        blkn[i].ln_Name = blkt[i];
        AddTail(&blkl, &blkn[i]);
    }
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD colw = (right - x0 - 8) / 2, x1 = x0 + colw + 8;
    WORD lh = w->win->Height - w->win->BorderBottom - 4 - y0 - 2 * (gh + 4) - app.fh - 4;
    WORD y;
    memset(gad, 0, sizeof(gad));
    build_lists();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    y = y0 + app.fh + 4;
    g = mk(g, LISTVIEW_KIND, x0, y, colw, lh, "Sequence", S_SEQ, PLACETEXT_ABOVE,
           GTLV_Labels, (ULONG)&seql, GTLV_ShowSelected, 0, GTLV_Selected, app.cur_seq, GTLV_MakeVisible, app.cur_seq, TAG_END);
    g = mk(g, LISTVIEW_KIND, x1, y, colw, lh, "Blocks", S_BLK, PLACETEXT_ABOVE,
           GTLV_Labels, (ULONG)&blkl, GTLV_ShowSelected, 0, GTLV_Selected, app.cur_block, GTLV_MakeVisible, app.cur_block, TAG_END);
    y += lh + 4;
    {
        WORD bw = (colw - 4 * 4) / 5;
        g = mk(g, BUTTON_KIND, x0, y, bw, gh, "Ins", S_SEQINS, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, x0 + (bw + 4), y, bw, gh, "Del", S_SEQDEL, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, x0 + (bw + 4) * 2, y, bw, gh, "Up", S_SEQUP, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, x0 + (bw + 4) * 3, y, bw, gh, "Down", S_SEQDOWN, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, x0 + (bw + 4) * 4, y, bw, gh, "Play", S_PLAY, PLACETEXT_IN, TAG_END);
        bw = (colw - 2 * 4) / 3;
        g = mk(g, BUTTON_KIND, x1, y, bw, gh, "New", S_BLKNEW, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, x1 + bw + 4, y, bw, gh, "Clone", S_BLKCLONE, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, x1 + (bw + 4) * 2, y, bw, gh, "Del", S_BLKDEL, PLACETEXT_IN, TAG_END);
    }
    y += gh + 4;
    g = mk(g, STRING_KIND, x1 + fw * 5, y, colw - fw * 15, gh, "Name", S_BLKNAME, PLACETEXT_LEFT,
           GTST_MaxChars, 31, GTST_String, (ULONG)app_block()->name, TAG_END);
    g = mk(g, INTEGER_KIND, right - fw * 5, y, fw * 5, gh, "Rows", S_BLKROWS, PLACETEXT_LEFT,
           GTIN_MaxChars, 3, GTIN_Number, app_block()->rows, TAG_END);
    (void)fw;
    return g != NULL;
}

static void update(IlaWin *w)
{
    if (!w->win) return;
    GT_SetGadgetAttrs(gad[S_SEQ], w->win, NULL, GTLV_Labels, ~0, TAG_END);
    GT_SetGadgetAttrs(gad[S_BLK], w->win, NULL, GTLV_Labels, ~0, TAG_END);
    build_lists();
    GT_SetGadgetAttrs(gad[S_SEQ], w->win, NULL, GTLV_Labels, (ULONG)&seql, GTLV_Selected, app.cur_seq, GTLV_MakeVisible, app.cur_seq, TAG_END);
    GT_SetGadgetAttrs(gad[S_BLK], w->win, NULL, GTLV_Labels, (ULONG)&blkl, GTLV_Selected, app.cur_block, GTLV_MakeVisible, app.cur_block, TAG_END);
    GT_SetGadgetAttrs(gad[S_BLKNAME], w->win, NULL, GTST_String, (ULONG)app_block()->name, TAG_END);
    GT_SetGadgetAttrs(gad[S_BLKROWS], w->win, NULL, GTIN_Number, app_block()->rows, TAG_END);
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    Song *s = app.song;
    struct Gadget *g = (struct Gadget *)m->IAddress;
    int i;
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); return; }
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case S_SEQ:
        app.cur_seq = m->Code;
        app.cur_block = s->seq[app.cur_seq];
        app.cur_row = 0;
        break;
    case S_BLK:
        app.cur_block = m->Code;
        app.cur_row = 0;
        break;
    case S_SEQINS:
        if (s->seq_len >= MAX_SEQ) break;
        app_lock();
        for (i = s->seq_len; i > app.cur_seq + 1; i--) s->seq[i] = s->seq[i - 1];
        s->seq[app.cur_seq + 1] = (uint16_t)app.cur_block;
        s->seq_len++;
        app_unlock();
        app.cur_seq++;
        app_set_modified(TRUE);
        break;
    case S_SEQDEL:
        if (s->seq_len <= 1) break;
        app_lock();
        for (i = app.cur_seq; i < s->seq_len - 1; i++) s->seq[i] = s->seq[i + 1];
        s->seq_len--;
        app_unlock();
        if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
        app_set_modified(TRUE);
        break;
    case S_SEQUP: case S_SEQDOWN: {
        int a = app.cur_seq, b = g->GadgetID == S_SEQUP ? a - 1 : a + 1;
        uint16_t t;
        if (b < 0 || b >= s->seq_len) break;
        app_lock();
        t = s->seq[a]; s->seq[a] = s->seq[b]; s->seq[b] = t;
        app_unlock();
        app.cur_seq = b;
        app_set_modified(TRUE);
        break;
    }
    case S_PLAY:
        app_stop();
        app_lock();
        player_start(&app.player, PLAY_SONG, app.cur_seq, 0, 0);
        app_unlock();
        app_status("Playing from position %d", app.cur_seq);
        break;
    case S_BLKNEW: {
        int n;
        app_lock(); n = song_add_block(s, 64); app_unlock();
        if (n < 0) { app_status("Too many blocks"); break; }
        app.cur_block = n; app.cur_row = 0;
        app_set_modified(TRUE);
        break;
    }
    case S_BLKCLONE: {
        int n;
        app_lock(); n = song_clone_block(s, app.cur_block); app_unlock();
        if (n < 0) { app_status("Too many blocks"); break; }
        app.cur_block = n; app.cur_row = 0;
        app_set_modified(TRUE);
        break;
    }
    case S_BLKDEL:
        if (s->num_blocks <= 1) break;
        if (!req_confirm("IlaMED", "Delete block %03d?\nSequence entries are fixed up.", app.cur_block)) break;
        app_stop();
        app_lock(); song_delete_block(s, app.cur_block); app_unlock();
        if (app.cur_block >= s->num_blocks) app.cur_block = s->num_blocks - 1;
        if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
        app.cur_row = 0;
        app_set_modified(TRUE);
        break;
    case S_BLKNAME:
        strncpy(app_block()->name, (char *)((struct StringInfo *)g->SpecialInfo)->Buffer, 31);
        app_set_modified(TRUE);
        break;
    case S_BLKROWS: {
        long r = ((struct StringInfo *)g->SpecialInfo)->LongInt;
        if (r < 1) r = 1;
        if (r > MAX_ROWS) r = MAX_ROWS;
        app_lock(); block_resize(app_block(), (int)r); app_unlock();
        if (app.cur_row >= r) app.cur_row = (int)r - 1;
        app_set_modified(TRUE);
        break;
    }
    }
    (void)w;
    winmgr_update_all();
}

static void render(IlaWin *w) { update(w); }

IlaWin win_seq = {
    "sequence", "IlaMED - Sequence & Blocks",
    80, 60, 560, 300, 480, 200, TRUE,
    0,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
