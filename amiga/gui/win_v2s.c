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
#include "vgm/v2s_compact.h"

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

enum { C_LIST = 1, C_ROWMS, C_DETECT, C_AB, C_RATE, C_INFO, C_CONVERT, C_CLOSE, C_ASSIST, C_QUALITY, C_KEEP, C_COMPACT, C_FINETUNE, C_SHORT, C_COUNT };

static struct Gadget *gad[C_COUNT];
static void assist_drop(void);
static void compact_drop(void);
static void compact_open(void);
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
static BOOL short_pcm;                 /* OKIM6295 phrases as samples of at most 10 s (else 30 s) */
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

/* A number typed in a field sends no message until Return: read the fields before using them */
static void read_fields(void)
{
    if (gad[C_ROWMS]) { row_ms10 = ((struct StringInfo *)gad[C_ROWMS]->SpecialInfo)->LongInt; if (row_ms10 < 20) row_ms10 = 20; }
    if (gad[C_RATE]) { rate = ((struct StringInfo *)gad[C_RATE]->SpecialInfo)->LongInt; if (rate < 4000) rate = 4000; if (rate > 48000) rate = 48000; }
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD lh = w->win->Height - w->win->BorderBottom - 4 - y - 4 * (gh + 4);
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
    g = mk(g, BUTTON_KIND, x0 + fw * 26, y, fw * 10, gh, "Compact...", C_COMPACT, PLACETEXT_IN, TAG_END);
    g = mk(g, CYCLE_KIND, x0 + fw * 37, y, fw * 14, gh, NULL, C_QUALITY, 0, GTCY_Labels, (ULONG)quality_labels, GTCY_Active, quality, TAG_END);
    g = mk(g, BUTTON_KIND, right - fw * 10, y, fw * 10, gh, "Close", C_CLOSE, PLACETEXT_IN, TAG_END);
    y += gh + 4;
    g = mk(g, BUTTON_KIND, x0, y, fw * 22, gh, "Instrument fine tune", C_FINETUNE, PLACETEXT_IN, TAG_END);
    g = mk(g, CHECKBOX_KIND, x0 + fw * 24, y, 26, gh, "OKI 10 s", C_SHORT, PLACETEXT_RIGHT, GTCB_Checked, short_pcm, GTCB_Scaled, TRUE, TAG_END);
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

/* progress bar, drawn over an info line while a long job runs (also the VGM editor's export) */
void gui_bar(IlaWin *w, struct Gadget *g, int percent)
{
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

static void progress(void *ud, int percent) { gui_bar((IlaWin *)ud, gad[C_INFO], percent); }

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
    o.short_pcm = short_pcm;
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

/* Instrument fine tune: the conversion made as Convert does, its VGM copied in it for now, and its instruments shown
 * one by one (win_finetune.c) before anything goes into the song */
static void finetune_open(IlaWin *w)
{
    const VgmFile *v = vgmed_file();
    V2SOptions o;
    V2SReport r;
    Song *n;
    int i;
    if (!v) return;
    if (!picked()) { req_message("IlaMED", "Choose at least one channel."); return; }
    v2s_defaults(&o);
    range(&o.start, &o.end);
    o.row_samples = row_of_field();
    o.render_rate = (uint32_t)rate;
    o.quality = (int)quality;
    o.short_pcm = short_pcm;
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
    update(w);
    if (!i) { song_free(n); req_message("IlaMED", "Conversion failed:\n%s", r.msg); return; }
    app_status("Converted: look at the instruments, then Commit");
    finetune_begin(n, vgmed_link_copy(n, keep_vgm));
}

/* ---------------- assisted conversion: propose, let the user limit, convert and save a MOD ---------------- */
enum { A_PROP = 1, A_BPM, A_TPL, A_PAT, A_KB, A_CH, A_NEED, A_WARN, A_MSG1, A_MSG2, A_GO, A_CANCEL, A_COUNT };

static struct Gadget *agad[A_COUNT];
static Song      *as_song;            /* the proposed (later the limited) conversion */
static V2SOptions as_opts;
static V2SPlan    as_plan;
static long       as_bpm, as_tpl, as_pat, as_kb, as_ch;
static char       as_prop[128], as_need[80], as_warn[128], as_msg1[128], as_msg2[128];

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
    /* fewer channels than the song's voices: said before converting */
    if (as_ch < as_plan.channels)
        snprintf(as_warn, sizeof(as_warn), "%d voices on %ld channels: they share them, notes can be lost", as_plan.channels, as_ch);
    else as_warn[0] = 0;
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
    g = amk(g, INTEGER_KIND, xf, y, fw * 10, "Max KB (0=any)", A_KB, GTIN_Number, as_kb); y += gh + 3;
    g = amk(g, INTEGER_KIND, xf, y, fw * 10, "Channels (4=M.K.)", A_CH, GTIN_Number, as_ch); y += gh + 4;
    g = amk(g, TEXT_KIND, x0, y, wd, NULL, A_NEED, GTTX_Text, (ULONG)as_need); y += gh + 2;
    g = amk(g, TEXT_KIND, x0, y, wd, NULL, A_WARN, GTTX_Text, (ULONG)as_warn); y += gh + 4;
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
    GT_SetGadgetAttrs(agad[A_WARN], w->win, NULL, GTTX_Text, (ULONG)as_warn, TAG_END);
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
    as_ch = ((struct StringInfo *)agad[A_CH]->SpecialInfo)->LongInt;
    if (as_ch < 1) as_ch = 1;
    if (as_ch > MODEXP_MAX_CH) as_ch = MODEXP_MAX_CH;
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
    as_ch = as_plan.channels > 4 ? 4 : as_plan.channels;          /* a ProTracker MOD: 4 */
    set_msg("");
    if (as_pat > V2S_MOD_MAX_PATTERNS) {
        V2SPlan want = as_plan;
        want.patterns = V2S_MOD_MAX_PATTERNS;
        v2s_assist_fit(&as_plan, &want);
        as_bpm = want.bpm; as_tpl = want.tpl; as_pat = V2S_MOD_MAX_PATTERNS;
        set_msg("A MOD holds 100 patterns: tempo already lowered.");
    }
    snprintf(as_prop, sizeof(as_prop), "I would use: BPM %d, speed %d, %d patterns, %d channels, %d KB",
             as_plan.bpm, as_plan.tpl, as_plan.patterns, as_plan.channels, as_plan.max_kb);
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
    want.channels = (int)as_ch;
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
    case A_BPM: case A_TPL: case A_KB: case A_CH: a_read(); a_update(w); break;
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
    140, 100, 460, 335, 400, 310, TRUE,
    0,
    a_create, NULL, a_render, a_handle, a_update,
    NULL, NULL, NULL, NULL
};

/* ---------------- compact module: the chip's channels on four, whole chords as samples (core/vgm/v2s_compact.c) ---------------- */
enum { K_LIST = 1, K_COL, K_DB, K_WHOLE, K_KB, K_ORDER, K_MSG, K_PROPOSE, K_GO, K_COUNT };

static struct Gadget *kgad[K_COUNT];
static struct List    klist;
static struct Node    knodes[V2S_MAX_CHAN];
static char           klabels[V2S_MAX_CHAN][64], co_msg[160];
static STRPTR         col_labels[] = { (STRPTR)"Paula 1", (STRPTR)"Paula 2", (STRPTR)"Paula 3", (STRPTR)"Paula 4", (STRPTR)"Out", NULL };
static V2SReport      co_rep;
static V2COptions     co;
static long           co_kb;
static int            co_sel;

static void compact_labels(void)
{
    int i;
    NewList(&klist);
    for (i = 0; i < co_rep.nchan; i++) {
        v2s_compact_label(&co_rep, &co, i, klabels[i], sizeof klabels[i]);
        knodes[i].ln_Name = klabels[i];
        AddTail(&klist, &knodes[i]);
    }
}

static struct Gadget *kmk(struct Gadget *prev, ULONG kind, WORD x, WORD y, WORD w, WORD h, const char *label, UWORD id, ULONG place,
                          ULONG t1, ULONG v1, ULONG t2, ULONG v2)
{
    struct NewGadget ng;
    struct Gadget *g;
    memset(&ng, 0, sizeof(ng));
    ng.ng_LeftEdge = x; ng.ng_TopEdge = y; ng.ng_Width = w; ng.ng_Height = h;
    ng.ng_GadgetText = (UBYTE *)label; ng.ng_TextAttr = &app.ta; ng.ng_VisualInfo = app.vi;
    ng.ng_GadgetID = id; ng.ng_Flags = place;
    g = CreateGadget(kind, prev, &ng, t1, v1, t2, v2, TAG_END);
    if (g) kgad[id] = g;
    return g;
}

static BOOL k_create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD lh = w->win->Height - w->win->BorderBottom - 4 - y - 4 * (gh + 4);
    memset(kgad, 0, sizeof(kgad));
    compact_labels();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    g = kmk(g, LISTVIEW_KIND, x0, y, right - x0, lh, NULL, K_LIST, 0, GTLV_Labels, (ULONG)&klist, GTLV_ShowSelected, 0);
    y += lh + 4;
    g = kmk(g, CYCLE_KIND, x0, y, fw * 14, gh, NULL, K_COL, 0, GTCY_Labels, (ULONG)col_labels, TAG_IGNORE, 0);
    g = kmk(g, INTEGER_KIND, x0 + fw * 19, y, fw * 7, gh, "dB", K_DB, PLACETEXT_LEFT, GTIN_MaxChars, 4, TAG_IGNORE, 0);
    g = kmk(g, CHECKBOX_KIND, x0 + fw * 28, y, 26, gh, "Whole", K_WHOLE, PLACETEXT_RIGHT, GTCB_Scaled, TRUE, TAG_IGNORE, 0);
    y += gh + 4;
    g = kmk(g, INTEGER_KIND, x0 + fw * 16, y, fw * 8, gh, "Max KB (0=any)", K_KB, PLACETEXT_LEFT, GTIN_Number, co_kb, GTIN_MaxChars, 5);
    g = kmk(g, CHECKBOX_KIND, x0 + fw * 28, y, 26, gh, "Keep order", K_ORDER, PLACETEXT_RIGHT, GTCB_Checked, co.keep_order, GTCB_Scaled, TRUE);
    y += gh + 4;
    g = kmk(g, TEXT_KIND, x0, y, right - x0, gh, NULL, K_MSG, 0, GTTX_Text, (ULONG)co_msg, GTTX_Border, TRUE);
    y += gh + 4;
    g = kmk(g, BUTTON_KIND, x0, y, fw * 10, gh, "Propose", K_PROPOSE, PLACETEXT_IN, TAG_IGNORE, 0, TAG_IGNORE, 0);
    g = kmk(g, BUTTON_KIND, x0 + fw * 12, y, fw * 22, gh, "Make compact module", K_GO, PLACETEXT_IN, TAG_IGNORE, 0, TAG_IGNORE, 0);
    return g != NULL;
}

static void k_update(IlaWin *w)
{
    int ok = co_sel >= 0 && co_sel < co_rep.nchan;
    if (!w->win || !kgad[K_GO]) return;
    GT_SetGadgetAttrs(kgad[K_LIST], w->win, NULL, GTLV_Labels, ~0, TAG_END);
    compact_labels();
    GT_SetGadgetAttrs(kgad[K_LIST], w->win, NULL, GTLV_Labels, (ULONG)&klist, GTLV_Selected, ok ? co_sel : ~0, TAG_END);
    GT_SetGadgetAttrs(kgad[K_COL], w->win, NULL, GTCY_Active, ok && co.col[co_sel] < 4 ? co.col[co_sel] : 4, GA_Disabled, !ok, TAG_END);
    GT_SetGadgetAttrs(kgad[K_DB], w->win, NULL, GTIN_Number, ok ? co.db[co_sel] : 0, GA_Disabled, !ok, TAG_END);
    GT_SetGadgetAttrs(kgad[K_WHOLE], w->win, NULL, GTCB_Checked, ok && co.whole[co_sel], GA_Disabled, !ok, TAG_END);
    GT_SetGadgetAttrs(kgad[K_MSG], w->win, NULL, GTTX_Text, (ULONG)co_msg, TAG_END);
}

static void k_read(void)                /* the fields as typed, also without Return */
{
    long v;
    if (!kgad[K_KB] || !kgad[K_DB]) return;
    co_kb = ((struct StringInfo *)kgad[K_KB]->SpecialInfo)->LongInt;
    if (co_kb < 0) co_kb = 0;
    if (co_kb > 2000) co_kb = 2000;
    v = ((struct StringInfo *)kgad[K_DB]->SpecialInfo)->LongInt;
    if (co_sel >= 0 && co_sel < co_rep.nchan) co.db[co_sel] = (int8_t)(v < -24 ? -24 : v > 12 ? 12 : v);
}

static void compact_drop(void)
{
    if (win_compact.win) winmgr_close(&win_compact);
    co_rep.nchan = 0; co_sel = -1; co_msg[0] = 0;
}

static void k_progress(void *ud, int percent) { (void)ud; gui_bar(&win_compact, kgad[K_MSG], percent); }

static void compact_options(V2SOptions *o)
{
    v2s_defaults(o);
    range(&o->start, &o->end);
    if (row_ms10 != auto_ms10) o->row_samples = row_of_field();      /* else a row of its own choice */
    o->progress = k_progress;
}

static void compact_propose(IlaWin *w)
{
    const VgmFile *v = vgmed_file();
    V2SOptions o;
    int ok;
    if (!v) return;
    compact_options(&o);
    memset(&co, 0, sizeof co);
    co_sel = -1;
    app_status("Preparing the proposal...");
    if (w->win) SetWindowPointer(w->win, WA_BusyPointer, TRUE, TAG_END);
    ok = v2s_compact_propose(v, &o, &co_rep, &co);
    if (w->win) SetWindowPointer(w->win, TAG_END);
    snprintf(co_msg, sizeof co_msg, "%s", ok ? "A proposal: the fewest chords. Change it by ear." : co_rep.msg);
    app_status("Proposal ready");
}

static void compact_open(void)
{
    if (!vgmed_file()) return;
    if (!co_rep.nchan) compact_propose(&win_v2s);
    winmgr_open(&win_compact);
}

static void compact_go(IlaWin *w)
{
    const VgmFile *v = vgmed_file();
    static V2SReport r;
    V2SOptions o;
    V2CReport cr;
    Song *n;
    int ok;
    if (!v) return;
    k_read();
    if (app.modified && !req_confirm("IlaMED", "Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    n = song_new();
    if (!n) return;
    compact_options(&o);
    co.max_bytes = (int)co_kb * 1000;
    app_status("Making the compact module...");
    SetWindowPointer(w->win, WA_BusyPointer, TRUE, TAG_END);
    ok = v2s_compact(v, &o, &co, n, &r, &cr);
    SetWindowPointer(w->win, TAG_END);
    snprintf(co_msg, sizeof co_msg, "%s", r.msg);
    if (!ok) { song_free(n); k_update(w); app_status("Conversion failed"); req_message("IlaMED", "Conversion failed:\n%s", r.msg); return; }
    app_replace_song(n);
    app_status("Compact module: %s", r.msg);
    k_update(w);
}

static void k_handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    int ok = co_sel >= 0 && co_sel < co_rep.nchan;
    if (m->Class == IDCMP_NEWSIZE) { k_read(); winmgr_rebuild(w); return; }
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case K_LIST: k_read(); if (m->Code < (UWORD)co_rep.nchan) co_sel = m->Code; k_update(w); break;
    case K_COL: if (ok) co.col[co_sel] = (uint8_t)(m->Code < 4 ? m->Code : V2C_OUT); k_read(); k_update(w); break;
    case K_DB: case K_KB: k_read(); k_update(w); break;
    case K_WHOLE: if (ok) co.whole[co_sel] = (g->Flags & GFLG_SELECTED) != 0; k_read(); k_update(w); break;
    case K_ORDER: co.keep_order = (g->Flags & GFLG_SELECTED) != 0; break;
    case K_PROPOSE: k_read(); compact_propose(w); k_update(w); break;
    case K_GO: compact_go(w); break;
    }
}

static void k_render(IlaWin *w) { k_update(w); }

IlaWin win_compact = {
    "vgmcompact", "IlaMED - Compact module",
    150, 90, 520, 300, 440, 220, TRUE,
    0,
    k_create, NULL, k_render, k_handle, k_update,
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
    case C_SHORT: short_pcm = (g->Flags & GFLG_SELECTED) != 0; break;
    case C_CONVERT: read_fields(); convert(w); break;
    case C_ASSIST: read_fields(); assist_open(w); break;
    case C_COMPACT: read_fields(); compact_open(); break;
    case C_FINETUNE: read_fields(); finetune_open(w); break;
    case C_CLOSE: winmgr_close(w); break;
    }
}

static void render(IlaWin *w) { update(w); }

/* called by the VGM editor when another VGM is loaded */
void v2s_reset(void) { rep.nchan = 0; row_ms10 = 0; assist_drop(); compact_drop(); }

IlaWin win_v2s = {
    "vgmconv", "IlaMED - VGM to module",
    120, 80, 560, 320, 520, 240, TRUE,
    0,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
