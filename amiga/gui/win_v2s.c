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
#include "vgm/v2s_assist.h"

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

enum { C_LIST = 1, C_ROWMS, C_DETECT, C_AB, C_RATE, C_INFO, C_CONVERT, C_CLOSE, C_ASSIST, C_QUALITY, C_KEEP, C_COUNT };

static struct Gadget *gad[C_COUNT];
static void assist_drop(void);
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
static long quality;
static BOOL keep_vgm;                  /* a copy of the VGM in the project */                   /* V2SOptions.quality: 0 faithful, 1 balanced, 2 compact */
static STRPTR quality_labels[] = { (STRPTR)"Faithful", (STRPTR)"Balanced", (STRPTR)"Compact", NULL };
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
    g = mk(g, TEXT_KIND, x0, y, right - x0 - fw * 13, gh, NULL, C_INFO, 0, GTTX_Text, (ULONG)info, GTTX_Border, TRUE, TAG_END);
    g = mk(g, CHECKBOX_KIND, right - fw * 12, y, 26, gh, "Keep VGM", C_KEEP, PLACETEXT_RIGHT, GTCB_Checked, keep_vgm, GTCB_Scaled, TRUE, TAG_END);
    y += gh + 4;
    g = mk(g, BUTTON_KIND, x0, y, fw * 14, gh, "Convert", C_CONVERT, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x0 + fw * 15, y, fw * 10, gh, "Assisted", C_ASSIST, PLACETEXT_IN, TAG_END);
    g = mk(g, CYCLE_KIND, x0 + fw * 26, y, fw * 14, gh, NULL, C_QUALITY, 0, GTCY_Labels, (ULONG)quality_labels, GTCY_Active, quality, TAG_END);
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
    o.quality = (int)quality;
    o.src_vgm = 1;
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
    vgmed_link_source(n, keep_vgm);
    app_replace_song(n);
    snprintf(info, sizeof(info), "%s", r.msg);
    app_status("Converted: %s", r.msg);
    update(w);
    req_message("IlaMED - VGM conversion", "%s\n\nThe conversion is lossy: compare it with\nthe original in the VGM Editor.", r.msg);
}

/* ---------------- assisted conversion: propose, let the user limit, convert and save a MOD ---------------- */
enum { A_PROP = 1, A_BPM, A_TPL, A_PAT, A_KB, A_NEED, A_MSG1, A_MSG2, A_GO, A_CANCEL, A_COUNT };

static struct Gadget *agad[A_COUNT];
static Song      *as_song;            /* the proposed (later the limited) conversion */
static V2SOptions as_opts;
static V2SPlan    as_plan;
static long       as_bpm, as_tpl, as_pat, as_kb;
static char       as_prop[128], as_need[80], as_msg1[128], as_msg2[128];

static void set_msg(const char *m)
{
    const char *nl = strchr(m, '\n');
    snprintf(as_msg1, sizeof(as_msg1), "%.*s", nl ? (int)(nl - m) : (int)strlen(m), m);
    snprintf(as_msg2, sizeof(as_msg2), "%s", nl ? nl + 1 : "");
    for (nl = as_msg2; *nl; nl++) if (*nl == '\n') as_msg2[nl - as_msg2] = ' ';
}

static void need_line(void)
{
    long cs = as_bpm > 0 ? 64L * 250 * as_tpl / as_bpm : 0;       /* hundredths of a second */
    int need = as_bpm > 0 && as_tpl > 0 ? v2s_assist_patterns(&as_plan, (int)as_bpm, (int)as_tpl) : 0;
    snprintf(as_need, sizeof(as_need), "With these: %d patterns, %ld.%02ld s each%s", need, cs / 100, cs % 100,
             need > as_pat ? " - TOO MANY" : "");
}

static struct Gadget *amk(struct Gadget *prev, ULONG kind, WORD x, WORD y, WORD w, const char *label, UWORD id, ULONG t1, ULONG v1)
{
    struct NewGadget ng;
    struct Gadget *g;
    memset(&ng, 0, sizeof(ng));
    ng.ng_LeftEdge = x; ng.ng_TopEdge = y; ng.ng_Width = w; ng.ng_Height = app.fh + 6;
    ng.ng_GadgetText = (UBYTE *)label; ng.ng_TextAttr = &app.ta; ng.ng_VisualInfo = app.vi;
    ng.ng_GadgetID = id; ng.ng_Flags = kind == INTEGER_KIND ? PLACETEXT_LEFT : kind == BUTTON_KIND ? PLACETEXT_IN : 0;
    g = CreateGadget(kind, prev, &ng, t1, v1, kind == TEXT_KIND ? GTTX_CopyText : TAG_IGNORE, TRUE, TAG_END);
    if (g) agad[id] = g;
    return g;
}

static BOOL a_create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4;
    WORD wd = w->win->Width - w->win->BorderRight - 6 - x0, xf = x0 + fw * 21;
    memset(agad, 0, sizeof(agad));
    need_line();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    g = amk(g, TEXT_KIND, x0, y, wd, NULL, A_PROP, GTTX_Text, (ULONG)as_prop); y += gh + 4;
    g = amk(g, INTEGER_KIND, xf, y, fw * 10, "BPM (32-255)", A_BPM, GTIN_Number, as_bpm); y += gh + 3;
    g = amk(g, INTEGER_KIND, xf, y, fw * 10, "Speed (1-31)", A_TPL, GTIN_Number, as_tpl); y += gh + 3;
    g = amk(g, INTEGER_KIND, xf, y, fw * 10, "Max patterns", A_PAT, GTIN_Number, as_pat); y += gh + 3;
    g = amk(g, INTEGER_KIND, xf, y, fw * 10, "Max KB (0=any)", A_KB, GTIN_Number, as_kb); y += gh + 4;
    g = amk(g, TEXT_KIND, x0, y, wd, NULL, A_NEED, GTTX_Text, (ULONG)as_need); y += gh + 4;
    g = amk(g, BUTTON_KIND, x0, y, fw * 22, "Convert + save MOD", A_GO, TAG_IGNORE, 0);
    g = amk(g, BUTTON_KIND, x0 + fw * 24, y, fw * 10, "Cancel", A_CANCEL, TAG_IGNORE, 0); y += gh + 4;
    g = amk(g, TEXT_KIND, x0, y, wd, NULL, A_MSG1, GTTX_Text, (ULONG)as_msg1); y += gh + 2;
    g = amk(g, TEXT_KIND, x0, y, wd, NULL, A_MSG2, GTTX_Text, (ULONG)as_msg2);
    return g != NULL;
}

static void a_update(IlaWin *w)
{
    if (!w->win || !agad[A_NEED]) return;
    need_line();
    GT_SetGadgetAttrs(agad[A_BPM], w->win, NULL, GTIN_Number, as_bpm, TAG_END);
    GT_SetGadgetAttrs(agad[A_TPL], w->win, NULL, GTIN_Number, as_tpl, TAG_END);
    GT_SetGadgetAttrs(agad[A_NEED], w->win, NULL, GTTX_Text, (ULONG)as_need, TAG_END);
    GT_SetGadgetAttrs(agad[A_MSG1], w->win, NULL, GTTX_Text, (ULONG)as_msg1, TAG_END);
    GT_SetGadgetAttrs(agad[A_MSG2], w->win, NULL, GTTX_Text, (ULONG)as_msg2, TAG_END);
}

/* the fields as typed, also without Return */
static void a_read(void)
{
    as_bpm = ((struct StringInfo *)agad[A_BPM]->SpecialInfo)->LongInt;
    as_tpl = ((struct StringInfo *)agad[A_TPL]->SpecialInfo)->LongInt;
    as_pat = ((struct StringInfo *)agad[A_PAT]->SpecialInfo)->LongInt;
    as_kb = ((struct StringInfo *)agad[A_KB]->SpecialInfo)->LongInt;
    if (as_kb < 0) as_kb = 0;
    if (as_kb > 65535) as_kb = 65535;
}

static void assist_drop(void)
{
    if (win_assist.win) winmgr_close(&win_assist);
    if (as_song) { song_free(as_song); as_song = NULL; }
}

static void assist_open(IlaWin *w)
{
    const VgmFile *v = vgmed_file();
    int i, ok;
    if (!v) return;
    if (!picked()) { req_message("IlaMED", "Choose at least one channel."); return; }
    assist_drop();
    as_song = song_new();
    if (!as_song) return;
    v2s_defaults(&as_opts);
    range(&as_opts.start, &as_opts.end);
    as_opts.row_samples = row_of_field();
    as_opts.render_rate = (uint32_t)rate;
    as_opts.quality = (int)quality;
    as_opts.src_vgm = 1;
    as_opts.use_pick = 1;
    for (i = 0; i < rep.nchan; i++) as_opts.pick[i] = pick[i];
    as_opts.progress = progress;
    as_opts.progress_ud = w;
    app_status("Preparing the proposal...");
    SetWindowPointer(w->win, WA_BusyPointer, TRUE, TAG_END);
    ok = v2s_assist_propose(v, &as_opts, as_song, &as_plan, as_msg1, sizeof(as_msg1));
    SetWindowPointer(w->win, TAG_END);
    update(w);
    if (!ok) { req_message("IlaMED", "Conversion failed:\n%s", as_msg1); assist_drop(); return; }
    as_bpm = as_plan.bpm; as_tpl = as_plan.tpl; as_kb = as_plan.max_kb; as_pat = as_plan.patterns;
    set_msg("");
    if (as_pat > V2S_MOD_MAX_PATTERNS) {
        V2SPlan want = as_plan;
        want.patterns = V2S_MOD_MAX_PATTERNS;
        v2s_assist_fit(&as_plan, &want);
        as_bpm = want.bpm; as_tpl = want.tpl; as_pat = V2S_MOD_MAX_PATTERNS;
        set_msg("A MOD holds 100 patterns: tempo already lowered.");
    }
    snprintf(as_prop, sizeof(as_prop), "I would use: BPM %d, speed %d, %d patterns, %d KB",
             as_plan.bpm, as_plan.tpl, as_plan.patterns, as_plan.max_kb);
    app_status("Proposal ready");
    winmgr_open(&win_assist);
}

static void assist_go(IlaWin *w)
{
    const VgmFile *v = vgmed_file();
    static ModWarnings mw;
    static char body[1400], path[256];
    IlaBuf mod;
    V2SPlan want;
    char msg[256];
    int i, ok;
    if (!as_song || !v) return;
    a_read();
    if (app.modified && !req_confirm("IlaMED", "Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    want = as_plan;
    want.bpm = (int)as_bpm; want.tpl = (int)as_tpl; want.patterns = (int)as_pat; want.max_kb = (int)as_kb;
    memset(&mw, 0, sizeof(mw));
    as_opts.progress_ud = &win_v2s;
    SetWindowPointer(w->win, WA_BusyPointer, TRUE, TAG_END);
    ok = v2s_assist_apply(v, &as_opts, &as_plan, &want, as_song, &mod, &mw, msg, sizeof(msg));
    SetWindowPointer(w->win, TAG_END);
    if (!ok) { set_msg(msg); a_update(w); return; }
    snprintf(path, sizeof(path), "mod.%s", as_song->name);
    snprintf(body, sizeof(body), "%s\n", msg);
    vgmed_link_source(as_song, keep_vgm);
    app_replace_song(as_song);
    as_song = NULL;
    winmgr_close(&win_assist);
    if (req_file("Save the MOD as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) {
        size_t n = strlen(body);
        snprintf(body + n, sizeof(body) - n, ila_save_file(path, mod.data, mod.size) ? "Saved to %s\n" : "Cannot save %s\n", path);
    } else strcat(body, "MOD not saved.\n");
    buf_free(&mod);
    for (i = 0; i < mw.count && strlen(body) < sizeof(body) - 100; i++) {
        strcat(body, " - "); strcat(body, mw.msg[i]); strcat(body, "\n");
    }
    req_message("IlaMED - assisted conversion", "%s", body);
}

static void a_handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    if (m->Class == IDCMP_NEWSIZE) { a_read(); winmgr_rebuild(w); return; }
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case A_BPM: case A_TPL: case A_KB: a_read(); a_update(w); break;
    case A_PAT: {                       /* a new pattern limit moves the tempo, in sight */
        V2SPlan want = as_plan;
        a_read();
        want.bpm = (int)as_bpm; want.tpl = (int)as_tpl; want.patterns = (int)as_pat;
        if (v2s_assist_fit(&as_plan, &want)) { as_bpm = want.bpm; as_tpl = want.tpl; }
        a_update(w);
        break;
    }
    case A_GO: assist_go(w); break;
    case A_CANCEL: assist_drop(); break;
    }
}

static void a_render(IlaWin *w) { a_update(w); }

IlaWin win_assist = {
    "vgmassist", "IlaMED - Assisted conversion",
    140, 100, 460, 290, 400, 265, TRUE,
    0,
    a_create, NULL, a_render, a_handle, a_update,
    NULL, NULL, NULL, NULL
};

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
    case C_QUALITY: quality = m->Code; break;
    case C_KEEP: keep_vgm = (g->Flags & GFLG_SELECTED) != 0; break;
    case C_CONVERT: convert(w); break;
    case C_ASSIST: assist_open(w); break;
    case C_CLOSE: winmgr_close(w); break;
    }
}

static void render(IlaWin *w) { update(w); }

/* called by the VGM editor when another VGM is loaded */
void v2s_reset(void) { rep.nchan = 0; row_ms10 = 0; assist_drop(); }

IlaWin win_v2s = {
    "vgmconv", "IlaMED - VGM to module",
    120, 80, 520, 300, 460, 220, TRUE,
    0,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
