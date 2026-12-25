/*
 * IlaMED - Chip Sample Lab window
 *
 * Top: chip, patch name, clock, render settings and actions (GadTools).
 * Below, custom drawn: global parameter cells, the operator table for FM
 * chips, the 32-step waveform for Namco WSG / Konami SCC, and the per-tick
 * volume and arpeggio macros for PSG/wavetable chips.
 *
 * Editing: click a cell and drag up/down, or use the cursor keys
 * (Shift = x8). Waveform and macros are drawn with the mouse. The piano
 * keys play the patch live (polyphonic) through the mixer.
 * "Render > Instr" freezes the patch into the current instrument.
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "chiplab.h"
#include "chips/patchfile.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <strings.h>

enum {
    L_CHIP = 1, L_NAME, L_CLOCK, L_NOTEDN, L_NOTE, L_NOTEUP, L_HOLD, L_REL, L_RATE,
    L_GET, L_DEFAULT, L_RENDER, L_CODEC, L_LOAD, L_SAVE, L_WSGROM, L_COUNT
};

static struct Gadget *gad[L_COUNT];
static STRPTR chip_labels[CHIP_COUNT + 1];
static char note_txt[8];
static WORD note_lx, note_ly;    /* "Note" label position */

static ChipLab lab;
static BOOL lab_on;
static int last_instr = -1;
static int r_note = 25;            /* tracker note to render (C-3) */
static long r_hold = 800, r_rel = 400, r_rate = 22050;

/* custom area */
static WORD ax, ay, aw, ah;        /* area rect */
typedef struct { WORD x, y, w; const LabParam *p; int op; } LabCell;
#define MAX_CELLS 80
static LabCell cells[MAX_CELLS];
static int ncells, sel = -1;
typedef struct { WORD x, y, w, h; } Rect;
static Rect r_wave, r_mvol, r_marp;
static int drag;                   /* 0 none, 1 cell, 2 wave, 3 vol macro, 4 arp macro */
static WORD drag_y0;
static int drag_v0;
static int held_key[0x40];         /* rawkey -> MIDI note playing, 0 = none */

static const signed char piano[0x40] = {
    /* 0x00 */ -1, -1, 13, 15, -1, 18, 20, 22, -1, 25, 27, -1, 30, -1, -1, -1,
    /* 0x10 */ 12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, -1, -1, -1, -1,
    /* 0x20 */ -1,  1,  3, -1,  6,  8, 10, -1, 13, 15, -1, -1, -1, -1, -1, -1,
    /* 0x30 */ -1,  0,  2,  4,  5,  7,  9, 11, 12, 14, 16, -1, -1, -1, -1, -1
};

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
    if (g && id < L_COUNT) gad[id] = g;
    return g;
}

static ChipFamily fam(void) { return chip_info(lab.patch.chip)->family; }

/* ---------------- engine lifecycle ---------------- */
static void lab_start(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    ChipPatch p;
    if (lab_on) return;
    if (in->type == INST_CHIP) {
        p = in->patch;
        if (in->chip_note) r_note = in->chip_note - 35;
        if (in->chip_hold_ms) r_hold = in->chip_hold_ms;
        if (in->chip_rate) r_rate = (long)in->chip_rate;
        r_rel = in->chip_rel_ms;
    } else {
        chippatch_default(&p, CHIP_YM2612);
    }
    app_lock();
    lab_on = chiplab_open(&lab, &app.mix, &p) != 0 || lab.patch.chip >= CHIP_OKIM6295;
    app_unlock();
    last_instr = app.cur_instr;
    sel = -1;
}

static void lab_stop(void)
{
    if (!lab_on) return;
    app_lock();
    chiplab_close(&lab);
    app_unlock();
    lab_on = FALSE;
    memset(held_key, 0, sizeof(held_key));
}

/* load the patch of the current instrument (if it is a chip one) */
static void get_from_instr(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    if (in->type != INST_CHIP) return;
    app_lock();
    chiplab_all_off(&lab);
    lab.patch = in->patch;
    chiplab_update(&lab);
    app_unlock();
    if (in->chip_note) r_note = in->chip_note - 35;
    if (in->chip_hold_ms) r_hold = in->chip_hold_ms;
    if (in->chip_rate) r_rate = (long)in->chip_rate;
    r_rel = in->chip_rel_ms;
    sel = -1;
}

/* ---------------- gadgets ---------------- */
static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4, x;
    int i;
    memset(gad, 0, sizeof(gad));
    for (i = 0; i < CHIP_COUNT; i++) chip_labels[i] = (STRPTR)chip_info((ChipType)i)->name;
    chip_labels[CHIP_COUNT] = NULL;
    lab_start();
    note_name(r_note, note_txt);

    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    x = x0 + fw * 5;
    g = mk(g, CYCLE_KIND, x, y, fw * 14, gh, "Chip", L_CHIP, PLACETEXT_LEFT,
           GTCY_Labels, (ULONG)chip_labels, GTCY_Active, lab.patch.chip, TAG_END);
    x += fw * 14 + fw * 6;
    g = mk(g, STRING_KIND, x, y, fw * 24, gh, "Name", L_NAME, PLACETEXT_LEFT,
           GTST_MaxChars, (ULONG)(sizeof(lab.patch.name) - 1), GTST_String, (ULONG)lab.patch.name, TAG_END);
    x += fw * 24 + fw * 7;
    g = mk(g, INTEGER_KIND, x, y, fw * 10, gh, "Clock", L_CLOCK, PLACETEXT_LEFT,
           GTIN_MaxChars, 9, GTIN_Number, lab.patch.clock ? lab.patch.clock : chip_info(lab.patch.chip)->def_clock, TAG_END);
    y += gh + 3;
    x = x0 + fw * 5;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, "<", L_NOTEDN, PLACETEXT_IN, TAG_END);
    note_lx = x - fw * 5; note_ly = y + 3;
    g = mk(g, TEXT_KIND, x + fw * 3 + 2, y, fw * 5, gh, NULL, L_NOTE, 0, GTTX_Text, (ULONG)note_txt, GTTX_Border, TRUE, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 8 + 4, y, fw * 3, gh, ">", L_NOTEUP, PLACETEXT_IN, TAG_END);
    x += fw * 11 + fw * 10;
    g = mk(g, INTEGER_KIND, x, y, fw * 7, gh, "Hold ms", L_HOLD, PLACETEXT_LEFT, GTIN_MaxChars, 5, GTIN_Number, r_hold, TAG_END);
    x += fw * 7 + fw * 9;
    g = mk(g, INTEGER_KIND, x, y, fw * 7, gh, "Rel ms", L_REL, PLACETEXT_LEFT, GTIN_MaxChars, 5, GTIN_Number, r_rel, TAG_END);
    x += fw * 7 + fw * 6;
    g = mk(g, INTEGER_KIND, x, y, fw * 7, gh, "Rate", L_RATE, PLACETEXT_LEFT, GTIN_MaxChars, 6, GTIN_Number, r_rate, TAG_END);
    y += gh + 3;
    x = x0;
    g = mk(g, BUTTON_KIND, x, y, fw * 10, gh, "Get instr", L_GET, PLACETEXT_IN, TAG_END); x += fw * 10 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Default", L_DEFAULT, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 15, gh, "Render > Instr", L_RENDER, PLACETEXT_IN, TAG_END); x += fw * 15 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 7, gh, "Codec", L_CODEC, PLACETEXT_IN, TAG_END); x += fw * 7 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Load...", L_LOAD, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Save...", L_SAVE, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 13, gh, "ROM waves...", L_WSGROM, PLACETEXT_IN, TAG_END);
    y += gh + 6;
    ax = x0; ay = y;
    aw = w->win->Width - w->win->BorderRight - 6 - ax;
    ah = w->win->Height - w->win->BorderBottom - 4 - ay;
    return g != NULL;
}

static void destroy(IlaWin *w)
{
    if (!w->win) lab_stop();     /* window closed (not just a gadget rebuild) */
}

/* ---------------- custom area ---------------- */
static void cell_draw(struct RastPort *rp, int i)
{
    LabCell *c = &cells[i];
    char buf[24];
    int v = chiplab_get(&lab.patch, c->p, c->op);
    BOOL s = i == sel;
    if (c->op < 0) snprintf(buf, sizeof(buf), "%-6s%5d", c->p->name, v);
    else snprintf(buf, sizeof(buf), "%4d", v);
    draw_text(rp, c->x, c->y, s ? PEN_WHITE : PEN_ED_NOTE, s ? PEN_ACCENT : PEN_ED_BG, buf, (int)strlen(buf));
}

static void bars_draw(struct RastPort *rp, const Rect *r, int n, int len, int loop, int (*val)(int), int lo, int hi)
{
    int i;
    WORD bw = r->w / n, zero;
    SetAPen(rp, PEN_ED_BG);
    RectFill(rp, r->x, r->y, r->x + r->w - 1, r->y + r->h - 1);
    draw_bevel(rp, r->x - 1, r->y - 1, r->w + 2, r->h + 2, TRUE);
    zero = (WORD)(r->y + r->h - 1 - (long)(0 - lo) * (r->h - 1) / (hi - lo));
    SetAPen(rp, PEN_DARK);
    Move(rp, r->x, zero); Draw(rp, r->x + r->w - 1, zero);
    for (i = 0; i < n; i++) {
        int v = val(i);
        WORD y = (WORD)(r->y + r->h - 1 - (long)(v - lo) * (r->h - 1) / (hi - lo));
        WORD x = r->x + i * bw;
        SetAPen(rp, len < 0 || i < len ? PEN_GREEN : PEN_ED_MUTED);
        if (bw > 2) RectFill(rp, x, y < zero ? y : zero, x + bw - 2, y < zero ? zero : y);
        else { Move(rp, x, zero); Draw(rp, x, y); }
        if (i == loop && len > 0) {
            SetAPen(rp, PEN_CURSOR);
            Move(rp, x, r->y); Draw(rp, x, r->y + 2);
        }
    }
}

static int wave_val(int i) { return lab.patch.u.wave.wave[i]; }
static int mvol_val(int i) { return lab.patch.macro.vol[i]; }
static int marp_val(int i) { return lab.patch.macro.arp[i]; }

static void label(struct RastPort *rp, WORD x, WORD y, const char *s)
{
    draw_text(rp, x, y, PEN_BLACK, PEN_BG, s, (int)strlen(s));
}

static void area_draw(IlaWin *w)
{
    struct RastPort *rp;
    const LabParam *gp, *op;
    int ng, no, ops, i, k;
    WORD fw = app.fw, fh = app.fh, x, y, colw = fw * 12;
    if (!w->win || aw < 64 || ah < 32) return;
    rp = w->win->RPort;
    SetAPen(rp, PEN_BG);
    RectFill(rp, ax, ay, ax + aw - 1, ay + ah - 1);
    ncells = 0;
    r_wave.w = r_mvol.w = r_marp.w = 0;

    if (fam() == CHIPFAM_PCM) {
        label(rp, ax, ay, "PCM/ADPCM chip: no synthesis.");
        label(rp, ax, ay + fh + 2, "'Codec' passes the current instrument's sample");
        label(rp, ax, ay + 2 * (fh + 2), "through this chip's codec (OKI ADPCM, 8-bit PCM).");
        return;
    }
    /* globals: grid of cells */
    ng = chiplab_global_params(lab.patch.chip, &gp);
    x = ax; y = ay;
    SetAPen(rp, PEN_ED_BG);
    for (i = 0; i < ng && ncells < MAX_CELLS; i++) {
        if (x + colw > ax + aw) { x = ax; y += fh + 2; }
        cells[ncells].x = x; cells[ncells].y = y; cells[ncells].w = fw * 11;
        cells[ncells].p = &gp[i]; cells[ncells].op = -1;
        ncells++;
        x += colw;
    }
    y += fh + 6;
    /* operator table */
    no = chiplab_op_params(lab.patch.chip, &op, &ops);
    ops = chiplab_operators(&lab.patch, ops);
    if (no) {
        WORD lx = ax, cx = ax + fw * 5;
        char t[8];
        for (k = 0; k < ops; k++) {
            snprintf(t, sizeof(t), " OP%d", k + 1);
            label(rp, cx + k * fw * 5, y, t);
        }
        if (ops == 4 && lab.patch.chip != CHIP_YM3812) {                      /* algorithm hint (OPM/OPN) */
            static const char *alg[8] = {
                "1>2>3>4", "(1+2)>3>4", "(1+(2>3))>4", "((1>2)+3)>4",
                "(1>2)+(3>4)", "1>(2+3+4)", "(1>2)+3+4", "1+2+3+4" };
            char b[40];
            snprintf(b, sizeof(b), "Alg %d: %-12s", lab.patch.u.fm.alg & 7, alg[lab.patch.u.fm.alg & 7]);
            label(rp, cx + 4 * fw * 5 + fw * 2, y, b);
        }
        y += fh + 2;
        for (i = 0; i < no; i++) {
            if (y + fh > ay + ah) break;
            label(rp, lx, y, op[i].name);
            for (k = 0; k < ops && ncells < MAX_CELLS; k++) {
                cells[ncells].x = cx + k * fw * 5; cells[ncells].y = y; cells[ncells].w = fw * 4;
                cells[ncells].p = &op[i]; cells[ncells].op = k;
                ncells++;
            }
            y += fh + 1;
        }
    }
    for (i = 0; i < ncells; i++) cell_draw(rp, i);

    /* waveform + macros */
    if (fam() == CHIPFAM_WAVE) {
        label(rp, ax, y, "Waveform (32 steps)");
        y += fh + 2;
        r_wave.x = ax + 1; r_wave.y = y; r_wave.w = 32 * ((aw - 2) / 32 > 12 ? 12 : (aw - 2) / 32); r_wave.h = 64;
        bars_draw(rp, &r_wave, 32, -1, -1, wave_val, -128, 127);
        y += r_wave.h + 6;
    }
    if (fam() == CHIPFAM_PSG || fam() == CHIPFAM_WAVE) {
        WORD bw = (aw - 2) / MACRO_LEN > 8 ? 8 : (aw - 2) / MACRO_LEN;
        WORD mh = (WORD)((ay + ah - y - 2 * (fh + 2) - 12) / 2);
        if (mh > 48) mh = 48;
        if (bw >= 2 && mh >= 12) {
            label(rp, ax, y, "Volume macro (60 Hz ticks, MacLen/MacLp)");
            y += fh + 2;
            r_mvol.x = ax + 1; r_mvol.y = y; r_mvol.w = bw * MACRO_LEN; r_mvol.h = mh;
            bars_draw(rp, &r_mvol, MACRO_LEN, lab.patch.macro.len, lab.patch.macro.loop, mvol_val, 0, 15);
            y += mh + 4;
            label(rp, ax, y, "Arpeggio macro (semitones -12..+12)");
            y += fh + 2;
            r_marp.x = ax + 1; r_marp.y = y; r_marp.w = bw * MACRO_LEN; r_marp.h = mh;
            bars_draw(rp, &r_marp, MACRO_LEN, lab.patch.macro.len, lab.patch.macro.loop, marp_val, -12, 12);
        }
    }
}

static void update(IlaWin *w)
{
    struct Window *win = w->win;
    if (!win) return;
    if (app.cur_instr != last_instr) {
        last_instr = app.cur_instr;
        get_from_instr();
    }
    note_name(r_note, note_txt);
    GT_SetGadgetAttrs(gad[L_CHIP], win, NULL, GTCY_Active, lab.patch.chip, TAG_END);
    GT_SetGadgetAttrs(gad[L_NAME], win, NULL, GTST_String, (ULONG)lab.patch.name, TAG_END);
    GT_SetGadgetAttrs(gad[L_CLOCK], win, NULL, GTIN_Number,
                      lab.patch.clock ? lab.patch.clock : chip_info(lab.patch.chip)->def_clock, TAG_END);
    GT_SetGadgetAttrs(gad[L_NOTE], win, NULL, GTTX_Text, (ULONG)note_txt, TAG_END);
    draw_text(win->RPort, note_lx, note_ly, PEN_BLACK, PEN_BG, "Note", 4);
    GT_SetGadgetAttrs(gad[L_HOLD], win, NULL, GTIN_Number, r_hold, TAG_END);
    GT_SetGadgetAttrs(gad[L_REL], win, NULL, GTIN_Number, r_rel, TAG_END);
    GT_SetGadgetAttrs(gad[L_RATE], win, NULL, GTIN_Number, r_rate, TAG_END);
    GT_SetGadgetAttrs(gad[L_CODEC], win, NULL, GA_Disabled, fam() != CHIPFAM_PCM, TAG_END);
    GT_SetGadgetAttrs(gad[L_RENDER], win, NULL, GA_Disabled, fam() == CHIPFAM_PCM, TAG_END);
    area_draw(w);
}

/* ---------------- editing ---------------- */
static void set_cell(IlaWin *w, int i, int v)
{
    LabCell *c = &cells[i];
    BOOL relayout = c->p->off == offsetof(ChipPatch, u.fm.alg) && c->op < 0;
    if (chiplab_get(&lab.patch, c->p, c->op) == v) return;
    app_lock();
    chiplab_set(&lab.patch, c->p, c->op, v);
    chiplab_update(&lab);
    app_unlock();
    if (relayout || !strncmp(c->p->name, "Mac", 3)) area_draw(w);
    else cell_draw(w->win->RPort, i);
}

static void bars_set(IlaWin *w, int which, WORD mx, WORD my)
{
    Rect *r = which == 2 ? &r_wave : which == 3 ? &r_mvol : &r_marp;
    int n = which == 2 ? 32 : MACRO_LEN, i, lo, hi, v;
    if (!r->w) return;
    i = (mx - r->x) * n / r->w;
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    lo = which == 2 ? -128 : which == 3 ? 0 : -12;
    hi = which == 2 ? 127 : which == 3 ? 15 : 12;
    v = lo + (int)((long)(r->y + r->h - 1 - my) * (hi - lo) / (r->h - 1));
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    app_lock();
    if (which == 2) lab.patch.u.wave.wave[i] = (int8_t)v;
    else {
        if (which == 3) lab.patch.macro.vol[i] = (uint8_t)v; else lab.patch.macro.arp[i] = (int8_t)v;
        if (i >= lab.patch.macro.len) {          /* drawing past the end extends the macro */
            int k;
            for (k = lab.patch.macro.len; k < i; k++) {
                lab.patch.macro.vol[k] = lab.patch.macro.len ? lab.patch.macro.vol[lab.patch.macro.len - 1] : 15;
                lab.patch.macro.arp[k] = 0;
            }
            if (which == 4) lab.patch.macro.vol[i] = lab.patch.macro.len ? lab.patch.macro.vol[lab.patch.macro.len - 1] : 15;
            if (!lab.patch.macro.len) lab.patch.macro.loop = 0xff;
            lab.patch.macro.len = (uint8_t)(i + 1);
        }
    }
    chiplab_update(&lab);
    app_unlock();
    area_draw(w);
}

static BOOL in_rect(const Rect *r, WORD x, WORD y)
{
    return r->w && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static void mouse(IlaWin *w, struct IntuiMessage *m)
{
    WORD x = m->MouseX, y = m->MouseY;
    int i;
    if (m->Class == IDCMP_MOUSEBUTTONS) {
        if (m->Code == SELECTUP) { drag = 0; return; }
        if (m->Code != SELECTDOWN) return;
        for (i = 0; i < ncells; i++)
            if (x >= cells[i].x && x < cells[i].x + cells[i].w && y >= cells[i].y && y < cells[i].y + app.fh) {
                int old = sel;
                sel = i;
                if (old >= 0 && old < ncells) cell_draw(w->win->RPort, old);
                cell_draw(w->win->RPort, i);
                drag = 1; drag_y0 = y; drag_v0 = chiplab_get(&lab.patch, cells[i].p, cells[i].op);
                return;
            }
        if (in_rect(&r_wave, x, y)) { drag = 2; bars_set(w, 2, x, y); }
        else if (in_rect(&r_mvol, x, y)) { drag = 3; bars_set(w, 3, x, y); }
        else if (in_rect(&r_marp, x, y)) { drag = 4; bars_set(w, 4, x, y); }
        return;
    }
    if (m->Class == IDCMP_MOUSEMOVE && drag) {
        if (drag == 1 && sel >= 0) {
            const LabParam *p = cells[sel].p;
            int range = p->max - p->min, scale = range > 64 ? range / 64 + 1 : 1;
            set_cell(w, sel, drag_v0 + (drag_y0 - y) / 3 * scale);
        } else if (drag >= 2) {
            Rect *r = drag == 2 ? &r_wave : drag == 3 ? &r_mvol : &r_marp;
            if (x < r->x) x = r->x;
            if (x >= r->x + r->w) x = r->x + r->w - 1;
            if (y < r->y) y = r->y;
            if (y >= r->y + r->h) y = r->y + r->h - 1;
            bars_set(w, drag, x, y);
        }
    }
}

static void render_to_instr(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    int ok;
    app_stop();
    app_status("Rendering %s...", chip_info(lab.patch.chip)->name);
    app_lock();
    if (in->type != INST_CHIP) {
        instr_clear(in);
        in->volume = 64;
        in->name[0] = 0;
    }
    in->type = INST_CHIP;
    in->patch = lab.patch;
    if (!in->name[0])
        snprintf(in->name, sizeof(in->name), "%s", lab.patch.name[0] ? lab.patch.name : chip_info(lab.patch.chip)->name);
    in->chip_note = (uint8_t)(r_note + 35);
    in->chip_hold_ms = (uint16_t)r_hold;
    in->chip_rel_ms = (uint16_t)r_rel;
    in->chip_dirty = 1;
    in->chip_rate = (uint32_t)r_rate;
    ok = instr_render_chip(in, (uint32_t)r_rate, 1);
    app_unlock();
    app_set_modified(TRUE);
    if (ok) app_status("Instrument %02X: %lu frames at %ld Hz%s", app.cur_instr, (unsigned long)in->smp.length, r_rate,
                       in->smp.loop_len ? ", looped" : "");
    else app_status("Render failed (out of memory?)");
}

static void codec_on_sample(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    if (!in->smp.data || !in->smp.length) { app_status("Instrument %02X has no sample", app.cur_instr); return; }
    app_stop();
    app_lock();
    chiplab_pcm_color(lab.patch.chip, in->smp.data, in->smp.length);
    app_unlock();
    app_set_modified(TRUE);
    app_status("%s codec applied to instrument %02X", chip_info(lab.patch.chip)->name, app.cur_instr);
}

static void patch_load(void)
{
    char path[512] = "", err[80];
    uint32_t n;
    uint8_t *d;
    ChipPatch p;
    if (!req_file("Load chip patch (.ilpatch, .tfi)", path, sizeof(path), "#?.(ilpatch|tfi)", FALSE, app.prefs.sample_dir)) return;
    d = ila_load_file(path, &n);
    if (!d) { req_message("IlaMED", "Cannot read\n%s", path); return; }
    if (patchfile_load(&p, d, n, lab.patch.chip, err, sizeof(err))) {
        app_lock();
        chiplab_all_off(&lab);
        lab.patch = p;
        chiplab_update(&lab);
        app_unlock();
        sel = -1;
        app_status("Patch loaded: %s (%s)", p.name, chip_info(p.chip)->name);
    } else req_message("IlaMED", "Cannot load patch:\n%s", err);
    free(d);
}

/* "ROM waves...": the 8 Namco WSG waves of a game's sound PROM (MAME's zip) become chip instruments in the empty
 * slots from the current one on; the first goes into the lab */
static void wsg_rom(void)
{
    char path[512] = "", msg[96], found[80], label[16], *dot;
    const char *b;
    uint32_t n;
    uint8_t *d;
    ChipPatch *p;
    int slots[8], k;
    if (!req_file("Namco WSG waves: MAME ROM zip or sound PROM", path, sizeof(path), "#?", FALSE, app.prefs.sample_dir)) return;
    d = ila_load_file(path, &n);
    if (!d) { req_message("IlaMED", "Cannot read\n%s", path); return; }
    b = strrchr(path, '/');
    if (!b) b = strrchr(path, ':');
    snprintf(label, sizeof(label), "%s", b ? b + 1 : path);
    if ((dot = strchr(label, '.')) != NULL) *dot = 0;
    p = (ChipPatch *)malloc(8 * sizeof(ChipPatch));
    k = p ? chiplab_wsg_rom(d, n, label, p, found, sizeof(found), msg, sizeof(msg)) : 0;
    free(d);
    if (!k) { if (p) req_message("IlaMED", "ROM waves:\n%s", msg); free(p); return; }
    app_stop();
    app_status("Rendering the ROM waves...");
    app_lock();
    k = chiplab_to_song(app.song, app.cur_instr, p, 8, r_note, (int)r_hold, (int)r_rel, (uint32_t)r_rate, slots);
    chiplab_all_off(&lab);
    lab.patch = p[0];
    chiplab_update(&lab);
    if (k) { app.cur_instr = slots[0]; last_instr = app.cur_instr; }
    app_unlock();
    free(p);
    sel = -1;
    if (!k) { req_message("IlaMED", "ROM waves (%s):\nno empty instrument slot from %02X on", found, app.cur_instr); return; }
    app_set_modified(TRUE);
    app_status("ROM waves from %s: %d WSG instruments, %02X-%02X", found, k, slots[0], slots[k - 1]);
}

static void patch_save(void)
{
    char path[512];
    size_t l;
    snprintf(path, sizeof(path), "%s.ilpatch", lab.patch.name[0] ? lab.patch.name : "patch");
    if (!req_file("Save chip patch (name.tfi = TFI)", path, sizeof(path), "#?.(ilpatch|tfi)", TRUE, app.prefs.sample_dir)) return;
    l = strlen(path);
    if (l > 4 && !strcasecmp(path + l - 4, ".tfi")) {
        uint8_t t[TFI_SIZE];
        if (!patchfile_tfi(&lab.patch, t)) { req_message("IlaMED", "TFI holds 4-operator FM patches only\n(YM2151, YM2612, YM2203, YM2610)."); return; }
        if (!ila_save_file(path, t, TFI_SIZE)) { req_message("IlaMED", "Cannot write\n%s", path); return; }
    } else {
        uint8_t b[ILPT_SIZE];
        patchfile_native(&lab.patch, b);
        if (!ila_save_file(path, b, ILPT_SIZE)) { req_message("IlaMED", "Cannot write\n%s", path); return; }
    }
    app_status("Patch saved: %s", path);
}

static long get_int(int id) { return ((struct StringInfo *)gad[id]->SpecialInfo)->LongInt; }

static BOOL key(IlaWin *w, struct IntuiMessage *m)
{
    UWORD code = m->Code & 0x7f;
    BOOL up = (m->Code & IECODE_UP_PREFIX) != 0;
    if (m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND | IEQUALIFIER_CONTROL)) return FALSE;
    if (code < 0x40 && piano[code] >= 0) {
        if (m->Qualifier & IEQUALIFIER_REPEAT) return TRUE;
        app_lock();
        if (up) {
            if (held_key[code]) chiplab_note_off(&lab, held_key[code]);
            held_key[code] = 0;
            ila_log("lab: %s note off, peak %ld", chip_info(lab.patch.chip)->name, (long)lab.peak);
            lab.peak = 0;
        } else {
            int note = (app.octave - 1) * 12 + piano[code] + 1 + 35;   /* tracker note -> MIDI */
            if (note > 0 && note < 128) {
                if (held_key[code]) chiplab_note_off(&lab, held_key[code]);
                chiplab_note_on(&lab, note);
                held_key[code] = note;
            }
        }
        app_unlock();
        return TRUE;
    }
    if (up) return FALSE;
    if (sel >= 0 && sel < ncells && code >= 0x4C && code <= 0x4F) {
        int d = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) ? 8 : 1, old = sel;
        switch (code) {
        case 0x4C: set_cell(w, sel, chiplab_get(&lab.patch, cells[sel].p, cells[sel].op) + d); break;
        case 0x4D: set_cell(w, sel, chiplab_get(&lab.patch, cells[sel].p, cells[sel].op) - d); break;
        case 0x4E: if (sel + 1 < ncells) sel++; break;
        case 0x4F: if (sel > 0) sel--; break;
        }
        if (old != sel && old < ncells) { cell_draw(w->win->RPort, old); cell_draw(w->win->RPort, sel); }
        return TRUE;
    }
    return FALSE;
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    if (m->Class == IDCMP_RAWKEY) {
        if (!key(w, m)) app_handle_key(m);
        return;
    }
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); update(w); return; }
    if (m->Class == IDCMP_MOUSEBUTTONS || m->Class == IDCMP_MOUSEMOVE) { mouse(w, m); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case L_CHIP:
        app_lock();
        chiplab_set_chip(&lab, (ChipType)m->Code);
        app_unlock();
        sel = -1;
        break;
    case L_NAME:
        strncpy(lab.patch.name, (char *)((struct StringInfo *)g->SpecialInfo)->Buffer, sizeof(lab.patch.name) - 1);
        break;
    case L_CLOCK: {
        long v = get_int(L_CLOCK);
        if (v >= 100000 && v <= 60000000) {
            app_lock();
            chiplab_all_off(&lab);
            lab.patch.clock = (uint32_t)v == chip_info(lab.patch.chip)->def_clock ? 0 : (uint32_t)v;
            chiplab_update(&lab);
            app_unlock();
        }
        break;
    }
    case L_NOTEDN: if (r_note > 1) r_note--; break;
    case L_NOTEUP: if (r_note < 84) r_note++; break;
    case L_HOLD: r_hold = get_int(L_HOLD); if (r_hold < 10) r_hold = 10; if (r_hold > 10000) r_hold = 10000; break;
    case L_REL: r_rel = get_int(L_REL); if (r_rel < 0) r_rel = 0; if (r_rel > 10000) r_rel = 10000; break;
    case L_RATE: r_rate = get_int(L_RATE); if (r_rate < 4000) r_rate = 4000; if (r_rate > 48000) r_rate = 48000; break;
    case L_GET: get_from_instr(); break;
    case L_DEFAULT:
        app_lock();
        chiplab_set_chip(&lab, lab.patch.chip);
        app_unlock();
        sel = -1;
        break;
    case L_RENDER: render_to_instr(); winmgr_update_all(); return;
    case L_CODEC: codec_on_sample(); winmgr_update_all(); return;
    case L_LOAD: patch_load(); break;
    case L_SAVE: patch_save(); break;
    case L_WSGROM: wsg_rom(); winmgr_update_all(); return;
    }
    update(w);
}

static void render(IlaWin *w) { update(w); }

IlaWin win_chiplab = {
    "chiplab", "IlaMED - Chip Sample Lab",
    60, 40, 640, 400, 640, 260, TRUE,      /* 640: the third row holds ROM waves... */
    IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE,
    create, destroy, render, handle, update,
    NULL, NULL, NULL, NULL
};
