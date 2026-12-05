/*
 * IlaMED - "VGM to module" dialog (opened from the VGM Editor)
 *
 * Lists the channels found in the VGM with their note count; click a line
 * to include/exclude it (up to 64 tracks). The row length is detected
 * (editable, in milliseconds). "Convert" replaces the current song with
 * the converted one; the VGM stays embedded in the project.
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "vgm/vgm2song.h"

const VgmFile *vgmed_file(void);       /* gui/win_vgm.c */
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <exec/lists.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

enum { C_LIST = 1, C_ROWMS, C_DETECT, C_AB, C_RATE, C_INFO, C_CONVERT, C_CLOSE, C_COUNT };

static struct Gadget *gad[C_COUNT];
static struct List clist;
static struct Node cnodes[V2S_MAX_CHAN];
static char clabels[V2S_MAX_CHAN][48];
static V2SReport rep;
static uint8_t pick[V2S_MAX_CHAN];
static long row_ms10;           /* row length in 1/10 ms */
static long auto_ms10;          /* the detected row as shown, and its exact length */
static uint32_t auto_rows;
/* the field only has tenths of ms: an untouched detected row keeps its exact length */
static uint32_t row_of_field(void)
{
    return row_ms10 == auto_ms10 && auto_rows ? auto_rows : (uint32_t)(row_ms10 * 441 / 100);
}
static long rate = 22050;
static BOOL ab_only;
static char info[128];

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
    if (g && id < C_COUNT) gad[id] = g;
    return g;
}

static void range(uint32_t *s, uint32_t *e)
{
    *s = *e = 0;
    if (ab_only) vgmed_marks(s, e);
}

static void build_labels(void)
{
    int i;
    NewList(&clist);
    for (i = 0; i < rep.nchan; i++) {
        snprintf(clabels[i], sizeof(clabels[i]), "%s %-18s %5d notes", pick[i] ? "[x]" : "[ ]", rep.chan[i].name, rep.chan[i].notes);
        cnodes[i].ln_Name = clabels[i];
        AddTail(&clist, &cnodes[i]);
    }
}

static int picked(void)
{
    int i, n = 0;
    for (i = 0; i < rep.nchan; i++) n += pick[i];
    return n;
}

/* analyse the VGM and preselect the busiest channels */
static void analyse(BOOL keep_grid)
{
    const VgmFile *v = vgmed_file();
    V2SOptions o;
    int i, k;
    if (!v) { rep.nchan = 0; strcpy(info, "No VGM loaded"); return; }
    v2s_defaults(&o);
    range(&o.start, &o.end);
    if (keep_grid && row_ms10 > 0) o.row_samples = row_of_field();
    else auto_rows = 0;
    app_status("Analysing VGM...");
    vgm_analyse(v, &o, &rep);
    row_ms10 = (long)((uint64_t)rep.row_samples * 10000 / 44100);
    if (!o.row_samples) { auto_rows = rep.row_samples; auto_ms10 = row_ms10; }
    memset(pick, 0, sizeof(pick));
    for (k = 0; k < MAX_TRACKS; k++) {
        int best = -1;
        for (i = 0; i < rep.nchan; i++)
            if (!pick[i] && rep.chan[i].notes && (best < 0 || rep.chan[i].notes > rep.chan[best].notes)) best = i;
        if (best < 0) break;
        pick[best] = 1;
    }
    snprintf(info, sizeof(info), "%d channels, %d notes, %d PCM samples. Click lines to choose (max %d).",
             rep.nchan, rep.notes, rep.samples, MAX_TRACKS);
    app_status("VGM analysed");
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD lh = w->win->Height - w->win->BorderBottom - 4 - y - 3 * (gh + 4);
    memset(gad, 0, sizeof(gad));
    if (!rep.nchan) analyse(FALSE);
    ila_log("v2s: create, %ld channels", (long)rep.nchan);
    build_labels();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    g = mk(g, LISTVIEW_KIND, x0, y, right - x0, lh, NULL, C_LIST, 0, GTLV_Labels, (ULONG)&clist, TAG_END);
    y += lh + 4;
    g = mk(g, INTEGER_KIND, x0 + fw * 12, y, fw * 8, gh, "Row (0.1ms)", C_ROWMS, PLACETEXT_LEFT, GTIN_MaxChars, 6, GTIN_Number, row_ms10, TAG_END);
    g = mk(g, BUTTON_KIND, x0 + fw * 21, y, fw * 8, gh, "Detect", C_DETECT, PLACETEXT_IN, TAG_END);
    g = mk(g, CHECKBOX_KIND, x0 + fw * 31, y, 26, gh, "A-B only", C_AB, PLACETEXT_RIGHT, GTCB_Checked, ab_only, GTCB_Scaled, TRUE, TAG_END);
    g = mk(g, INTEGER_KIND, right - fw * 8, y, fw * 8, gh, "Sample Hz", C_RATE, PLACETEXT_LEFT, GTIN_MaxChars, 5, GTIN_Number, rate, TAG_END);
    y += gh + 4;
    g = mk(g, TEXT_KIND, x0, y, right - x0, gh, NULL, C_INFO, 0, GTTX_Text, (ULONG)info, GTTX_Border, TRUE, TAG_END);
    y += gh + 4;
    g = mk(g, BUTTON_KIND, x0, y, fw * 14, gh, "Convert", C_CONVERT, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, right - fw * 10, y, fw * 10, gh, "Close", C_CLOSE, PLACETEXT_IN, TAG_END);
    ila_log("v2s: gadgets %s", g ? "ok" : "FAILED");
    return g != NULL;
}

static void update(IlaWin *w)
{
    if (!w->win) return;
    GT_SetGadgetAttrs(gad[C_LIST], w->win, NULL, GTLV_Labels, ~0, TAG_END);
    build_labels();
    GT_SetGadgetAttrs(gad[C_LIST], w->win, NULL, GTLV_Labels, (ULONG)&clist, TAG_END);
    GT_SetGadgetAttrs(gad[C_ROWMS], w->win, NULL, GTIN_Number, row_ms10, TAG_END);
    GT_SetGadgetAttrs(gad[C_INFO], w->win, NULL, GTTX_Text, (ULONG)info, TAG_END);
}

/* progress bar, drawn over the info line while the conversion runs */
static void progress(void *ud, int percent)
{
    IlaWin *w = (IlaWin *)ud;
    struct Gadget *g = gad[C_INFO];
    struct RastPort *rp;
    char txt[8];
    WORD x, y, wd, h, fill, n;
    if (!w->win || !g) return;
    rp = w->win->RPort;
    x = g->LeftEdge + 2; y = g->TopEdge + 1; wd = g->Width - 4; h = g->Height - 2;
    fill = (WORD)((LONG)wd * percent / 100);
    SetFont(rp, app.scr->RastPort.Font);
    SetDrMd(rp, JAM1);
    if (fill > 0) { SetAPen(rp, PEN_ACCENT); RectFill(rp, x, y, x + fill - 1, y + h - 1); }
    if (fill < wd) { SetAPen(rp, PEN_BG); RectFill(rp, x + fill, y, x + wd - 1, y + h - 1); }
    sprintf(txt, "%d%%", percent);
    n = (WORD)strlen(txt);
    SetAPen(rp, PEN_BLACK);
    Move(rp, x + (wd - TextLength(rp, (CONST_STRPTR)txt, n)) / 2, y + (h - rp->TxHeight) / 2 + rp->TxBaseline);
    Text(rp, (CONST_STRPTR)txt, n);
}

static void convert(IlaWin *w)
{
    const VgmFile *v = vgmed_file();
    V2SOptions o;
    V2SReport r;
    Song *n;
    int i;
    if (!v) return;
    if (!picked()) { req_message("IlaMED", "Choose at least one channel."); return; }
    if (app.modified && !req_confirm("IlaMED", "Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    v2s_defaults(&o);
    range(&o.start, &o.end);
    o.row_samples = row_of_field();
    o.render_rate = (uint32_t)rate;
    o.use_pick = 1;
    for (i = 0; i < rep.nchan; i++) o.pick[i] = pick[i];
    n = song_new();
    if (!n) return;
    app_status("Converting VGM...");
    o.progress = progress;
    o.progress_ud = w;
    SetWindowPointer(w->win, WA_BusyPointer, TRUE, TAG_END);
    i = vgm_to_song(v, &o, n, &r);
    SetWindowPointer(w->win, TAG_END);
    if (!i) { song_free(n); update(w); req_message("IlaMED", "Conversion failed:\n%s", r.msg); return; }
    app_replace_song(n);
    snprintf(info, sizeof(info), "%s", r.msg);
    app_status("Converted: %s", r.msg);
    update(w);
    req_message("IlaMED - VGM conversion", "%s\n\nThe conversion is lossy: hardware envelopes\nof the PSG chips are not converted.", r.msg);
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); return; }
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case C_LIST:
        if (m->Code < (UWORD)rep.nchan) {
            int i = m->Code;
            if (pick[i]) pick[i] = 0;
            else if (picked() < MAX_TRACKS) pick[i] = 1;
            else app_status("At most %d tracks: deselect a channel first", MAX_TRACKS);
            update(w);
        }
        break;
    case C_ROWMS: row_ms10 = ((struct StringInfo *)g->SpecialInfo)->LongInt; if (row_ms10 < 20) row_ms10 = 20; break;
    case C_DETECT: row_ms10 = 0; analyse(FALSE); update(w); break;
    case C_AB: ab_only = (g->Flags & GFLG_SELECTED) != 0; analyse(FALSE); update(w); break;
    case C_RATE: rate = ((struct StringInfo *)g->SpecialInfo)->LongInt; if (rate < 4000) rate = 4000; if (rate > 48000) rate = 48000; break;
    case C_CONVERT: convert(w); break;
    case C_CLOSE: winmgr_close(w); break;
    }
}

static void render(IlaWin *w) { update(w); }

/* called by the VGM editor when another VGM is loaded */
void v2s_reset(void) { rep.nchan = 0; row_ms10 = 0; }

IlaWin win_v2s = {
    "vgmconv", "IlaMED - VGM to module",
    120, 80, 520, 300, 460, 220, TRUE,
    0,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
