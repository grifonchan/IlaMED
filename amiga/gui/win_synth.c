/*
 * IlaMED - Synth Editor window: OctaMED synth / hybrid instruments.
 *
 * Left: the current waveform (draw on it with the mouse), its number and
 * length, presets. Right: the script, volume and waveform sequences side by
 * side, one byte per line as in OctaMED's SynthSound editor. With "Edit" on,
 * keys edit the script: cursor on the command column of a sequence, then on
 * its two hex digits; Return inserts, Del deletes, letters enter commands
 * (Shift for JWS/JVS, EN2, VBS, VWF). With "Edit" off the note keys play
 * the instrument. Same core as the desktop version (core/synthedit.c).
 *
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "synthedit.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/keymap.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

enum {
    S_IPREV = 1, S_INEXT, S_ITEXT, S_TYPE, S_VSPD, S_WSPD, S_EDIT,
    S_WPREV, S_WNEXT, S_WTEXT, S_LEN, S_ADD, S_COPY, S_DEL,
    S_P0, S_P1, S_P2, S_P3, S_P4, S_P5, S_P6, S_SCROLL, S_HELP, S_COUNT
};

static struct Gadget *gad[S_COUNT];
static WORD wx, wy, ww, wh;               /* waveform */
static WORD sx, sy, sw, sh;               /* script */
static int rows;                          /* visible script lines */
static int cur_wave, cur_line, cur_pos, scroll, edit_on, drawing, last_instr = -1;
static int jam_code = -1;
static char itext[48], wtext[24];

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
    if (g && id < S_COUNT) gad[id] = g;
    return g;
}

static Instrument *cur(void) { return &app.song->instr[app.cur_instr]; }

/* structural change: stop the voices that play the instrument, change, retranslate */
static void edit_begin(void) { app_lock(); player_stop_instr(&app.player, app.cur_instr); player_audition_off(&app.player); }
static void edit_end(void) { syned_rebuild(cur()); app_unlock(); app_set_modified(TRUE); }

static BOOL create(IlaWin *w)
{
    static const char *types[] = { "Sample", "Synth", "Hybrid", NULL };
    static const char *pn[7] = { "Sine", "Saw", "Ramp", "Square", "Tri", "Noise", "Clear" };
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    WORD bottom = w->win->Height - w->win->BorderBottom - 4;
    WORD x, y;
    int i;
    memset(gad, 0, sizeof(gad));
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    y = y0;
    g = mk(g, BUTTON_KIND, x0, y, fw * 3, gh, "<", S_IPREV, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x0 + fw * 3 + 2, y, fw * 3, gh, ">", S_INEXT, PLACETEXT_IN, TAG_END);
    g = mk(g, TEXT_KIND, x0 + fw * 6 + 6, y, fw * 22, gh, NULL, S_ITEXT, 0, GTTX_Text, (ULONG)itext, GTTX_Border, TRUE, TAG_END);
    x = x0 + fw * 29 + 6;
    g = mk(g, CYCLE_KIND, x + fw * 5, y, fw * 11, gh, "Type", S_TYPE, PLACETEXT_LEFT,
           GTCY_Labels, (ULONG)types, GTCY_Active, syned_type(cur()), TAG_END);
    x += fw * 17;
    g = mk(g, INTEGER_KIND, x + fw * 8, y, fw * 4, gh, "Vol spd", S_VSPD, PLACETEXT_LEFT, GTIN_MaxChars, 2, TAG_END);
    x += fw * 13;
    g = mk(g, INTEGER_KIND, x + fw * 9, y, fw * 4, gh, "Wave spd", S_WSPD, PLACETEXT_LEFT, GTIN_MaxChars, 2, TAG_END);
    x += fw * 14;
    g = mk(g, CHECKBOX_KIND, x, y, 26, gh, "Edit", S_EDIT, PLACETEXT_RIGHT, GTCB_Checked, edit_on, GTCB_Scaled, TRUE, TAG_END);
    y += gh + 6;

    /* waveform (left) and script (right, 24 columns + scroller) */
    sw = fw * 18 + 8;
    sx = right - sw - 18;
    sy = y; sh = bottom - y;
    wx = x0; wy = y; ww = sx - x0 - 10;
    wh = bottom - y - 2 * (gh + 3) - 8;
    if (ww < 64) ww = 64;
    if (wh < 32) wh = 32;
    rows = (sh - app.fh - 6) / app.fh;
    if (rows < 1) rows = 1;
    g = mk(g, SCROLLER_KIND, right - 16, sy, 16, sh, NULL, S_SCROLL, 0,
           GTSC_Top, scroll, GTSC_Total, 128, GTSC_Visible, rows, PGA_Freedom, LORIENT_VERT,
           GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);

    y = wy + wh + 6;
    x = x0;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, "<", S_WPREV, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 3 + 2, y, fw * 3, gh, ">", S_WNEXT, PLACETEXT_IN, TAG_END);
    g = mk(g, TEXT_KIND, x + fw * 6 + 6, y, fw * 15 + 8, gh, NULL, S_WTEXT, 0, GTTX_Text, (ULONG)wtext, GTTX_Border, TRUE, TAG_END);
    x += fw * 22 + 16;
    g = mk(g, INTEGER_KIND, x + fw * 4, y, fw * 5, gh, "Len", S_LEN, PLACETEXT_LEFT, GTIN_MaxChars, 3, TAG_END);
    x += fw * 10 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 5, gh, "Add", S_ADD, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 5 + 2, y, fw * 6, gh, "Copy", S_COPY, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 11 + 4, y, fw * 5, gh, "Del", S_DEL, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = x0;
    for (i = 0; i < 7; i++) {
        WORD bw = (WORD)(strlen(pn[i]) * fw + 10);
        g = mk(g, BUTTON_KIND, x, y, bw, gh, pn[i], (UWORD)(S_P0 + i), PLACETEXT_IN, TAG_END);
        x += bw + 2;
    }
    return g != NULL;
}

/* ---------------- drawing ---------------- */
static void draw_wave(IlaWin *w)
{
    struct RastPort *rp = w->win->RPort;
    Instrument *in = cur();
    int16_t *d;
    uint32_t len, k;
    WORD i, mid = wy + wh / 2, prev = mid;
    SetAPen(rp, PEN_ED_BG);
    RectFill(rp, wx, wy, wx + ww - 1, wy + wh - 1);
    SetAPen(rp, PEN_DARK);
    Move(rp, wx, mid); Draw(rp, wx + ww - 1, mid);
    if (!in->synth) draw_text(rp, wx + 8, mid - app.fh, PEN_ED_TEXT, PEN_ED_BG, "Sample: choose Synth or Hybrid", -1);
    else if (cur_wave == 0 && in->synth->hybrid) draw_text(rp, wx + 8, mid - app.fh, PEN_ED_TEXT, PEN_ED_BG, "Waveform 0 is the hybrid's sample", -1);
    else if (syned_wave(in, cur_wave, &d, &len) && len) {
        SetAPen(rp, PEN_GREEN);
        for (i = 0; i < ww; i++) {
            WORD y;
            k = (uint32_t)i * len / (uint32_t)ww;
            y = (WORD)(mid - d[k] * (wh / 2 - 1) / 32768);
            if (i) { Move(rp, wx + i - 1, prev); Draw(rp, wx + i, y); }
            prev = y;
        }
    }
    draw_bevel(rp, wx - 1, wy - 1, ww + 2, wh + 2, TRUE);
}

static void cell_text(const MedSynth *m, int seq, int line, const uint8_t *role, int end, char *out)
{
    const uint8_t *t = seq ? m->wf_tbl : m->vol_tbl;
    const char *nm;
    if (line > end) { strcpy(out, "   "); return; }
    if (role[line] == MSR_CMD && (nm = medsynth_cmd_name(t[line], seq == 0)) != NULL) { strcpy(out, nm); return; }
    if (role[line] == MSR_CMD) { snprintf(out, 4, "%02X?", t[line]); return; }
    snprintf(out, 4, " %02X", t[line]);
}

static void draw_script(IlaWin *w)
{
    struct RastPort *rp = w->win->RPort;
    MedSynth *m = cur()->synth;
    WORD fw = app.fw, fh = app.fh;
    uint8_t role[2][128];
    int end[2], i, s;
    char buf[16];
    SetAPen(rp, PEN_ED_BG);
    RectFill(rp, sx, sy, sx + sw - 1, sy + sh - 1);
    draw_bevel(rp, sx - 1, sy - 1, sw + 2, sh + 2, TRUE);
    if (!m) return;
    draw_text(rp, sx + 4, sy + 2, PEN_ED_CMD, PEN_ED_BG, "Line Vol  Wave", -1);
    end[0] = medsynth_roles(m->vol_tbl, m->vol_len, 1, role[0]);
    end[1] = medsynth_roles(m->wf_tbl, m->wf_len, 0, role[1]);
    if (cur_line < scroll) scroll = cur_line;
    if (cur_line >= scroll + rows) scroll = cur_line - rows + 1;
    for (i = 0; i < rows; i++) {
        int line = scroll + i;
        WORD y = sy + fh + 4 + i * fh;
        if (line > 127 || (line > end[0] && line > end[1])) break;
        snprintf(buf, sizeof buf, "%03d", line);
        draw_text(rp, sx + 4, y, line == cur_line ? PEN_ED_CMD : PEN_ED_TEXT, PEN_ED_BG, buf, 3);
        for (s = 0; s < 2; s++) {
            WORD x = sx + 4 + (5 + s * 5) * fw;
            UBYTE fg = line == end[s] ? PEN_ED_CMD : role[s][line] == MSR_CMD ? PEN_ED_INSTR : PEN_ED_NOTE;
            cell_text(m, s, line, role[s], end[s], buf);
            if (line == cur_line && cur_pos / 3 == s) {
                int c = cur_pos % 3;
                if (c) draw_text(rp, x, y, fg, PEN_ED_BG, buf, c);
                draw_text(rp, x + c * fw, y, PEN_ED_BG, edit_on ? PEN_CURSOR : PEN_ED_MUTED, buf + c, 1);
                if (c < 2) draw_text(rp, x + (c + 1) * fw, y, fg, PEN_ED_BG, buf + c + 1, 2 - c);
            } else draw_text(rp, x, y, fg, PEN_ED_BG, buf, 3);
        }
    }
}

static void update(IlaWin *w)
{
    Instrument *in;
    MedSynth *m;
    if (!w->win) return;
    in = cur();
    m = in->synth;
    if (app.cur_instr != last_instr) { last_instr = app.cur_instr; cur_wave = 0; cur_line = 0; scroll = 0; }
    if (m && cur_wave >= m->nwaves) cur_wave = m->nwaves - 1;
    snprintf(itext, sizeof itext, "Ins %02X %.16s", app.cur_instr, in->name);
    GT_SetGadgetAttrs(gad[S_ITEXT], w->win, NULL, GTTX_Text, (ULONG)itext, TAG_END);
    GT_SetGadgetAttrs(gad[S_TYPE], w->win, NULL, GTCY_Active, syned_type(in), TAG_END);
    if (m) {
        int16_t *d; uint32_t len = 0;
        syned_wave(in, cur_wave, &d, &len);
        snprintf(wtext, sizeof wtext, "Wave %02X of %d", cur_wave, m->nwaves);
        GT_SetGadgetAttrs(gad[S_VSPD], w->win, NULL, GTIN_Number, m->vol_speed, GA_Disabled, FALSE, TAG_END);
        GT_SetGadgetAttrs(gad[S_WSPD], w->win, NULL, GTIN_Number, m->wf_speed, GA_Disabled, FALSE, TAG_END);
        GT_SetGadgetAttrs(gad[S_LEN], w->win, NULL, GTIN_Number, len, GA_Disabled, cur_wave == 0 && m->hybrid, TAG_END);
    } else strcpy(wtext, "(sample)");
    GT_SetGadgetAttrs(gad[S_WTEXT], w->win, NULL, GTTX_Text, (ULONG)wtext, TAG_END);
    GT_SetGadgetAttrs(gad[S_SCROLL], w->win, NULL, GTSC_Top, scroll, GTSC_Visible, rows, TAG_END);
    draw_wave(w);
    draw_script(w);
}

static void render(IlaWin *w) { update(w); }

/* ---------------- editing ---------------- */
static void set_type(IlaWin *w, int type)
{
    Instrument *in = cur();
    int old = syned_type(in), ok;
    if (type == old) return;
    if (type == SYNED_SYNTH && in->smp.data && !in->synth &&
        !req_confirm("IlaMED - Synth Editor", "The sample becomes waveform 0 of a new synth: replace it?")) { update(w); return; }
    if (type == SYNED_SAMPLE && !req_confirm("IlaMED - Synth Editor", "Drop the synth tables and waveforms?")) { update(w); return; }
    edit_begin();
    ok = syned_set_type(in, type);
    edit_end();
    if (!ok) app_status(type == SYNED_HYBRID ? "A hybrid needs a sample: load one first" : "Out of memory");
    cur_wave = 0; cur_line = 0;
    update(w);
    if (win_instr.win) win_instr.update(&win_instr);
}

static void wave_draw_at(IlaWin *w, WORD mx, WORD my)
{
    Instrument *in = cur();
    int16_t *d;
    uint32_t len, k;
    int v;
    if (!in->synth || !syned_wave(in, cur_wave, &d, &len) || !len || (cur_wave == 0 && in->synth->hybrid)) return;
    if (mx < wx) mx = wx;
    if (mx >= wx + ww) mx = wx + ww - 1;
    if (my < wy) my = wy;
    if (my >= wy + wh) my = wy + wh - 1;
    k = (uint32_t)(mx - wx) * len / (uint32_t)ww;
    v = 127 - (my - wy) * 255 / (wh - 1);
    app_lock();                            /* in place: the voices keep their buffer */
    d[k] = (int16_t)(v * 256);
    app_unlock();
    app_set_modified(TRUE);
    draw_wave(w);
}

static int map_char(struct IntuiMessage *m)
{
    struct InputEvent ie;
    char buf[4];
    memset(&ie, 0, sizeof(ie));
    ie.ie_Class = IECLASS_RAWKEY;
    ie.ie_Code = m->Code & 0x7f;
    ie.ie_Qualifier = m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT | IEQUALIFIER_CAPSLOCK);
    if (MapRawKey(&ie, (STRPTR)buf, sizeof(buf), NULL) != 1) return -1;
    return (unsigned char)buf[0];
}

static BOOL key(IlaWin *w, struct IntuiMessage *m)
{
    Instrument *in = cur();
    MedSynth *ms = in->synth;
    UWORD code = m->Code & 0x7f;
    BOOL up = (m->Code & IECODE_UP_PREFIX) != 0;
    int seq = cur_pos / 3, c = cur_pos % 3, ch;
    if (m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND | IEQUALIFIER_CONTROL)) return FALSE;
    if (!ms) return FALSE;
    if (!edit_on) {
        if (code < 0x40 && piano[code] >= 0) {
            if (up) {
                if ((int)code == jam_code) { app_lock(); player_jam_release(&app.player, MIX_JAM); app_unlock(); jam_code = -1; }
            } else if (!(m->Qualifier & IEQUALIFIER_REPEAT)) {
                int note = (app.octave - 1) * 12 + piano[code] + 1;
                if (note >= 1 && note <= NOTE_MAX) {
                    app_lock(); player_jam(&app.player, MIX_JAM, app.cur_instr, note); app_unlock();
                    jam_code = code;
                }
            }
            return TRUE;
        }
        return FALSE;
    }
    if (up) return FALSE;
    switch (code) {
    case 0x4C: if (cur_line > 0) cur_line--; draw_script(w); return TRUE;
    case 0x4D: if (cur_line < 127) cur_line++; draw_script(w); return TRUE;
    case 0x4E: if (cur_pos < 5) cur_pos++; draw_script(w); return TRUE;
    case 0x4F: if (cur_pos > 0) cur_pos--; draw_script(w); return TRUE;
    case 0x42: cur_pos = cur_pos < 3 ? 3 : 0; draw_script(w); return TRUE;
    case 0x44: case 0x43:
        edit_begin(); if (!syned_insert(ms, seq, cur_line)) app_status("The sequence is full (127 lines)"); edit_end();
        draw_script(w); return TRUE;
    case 0x46: case 0x41:
        edit_begin(); syned_delete(ms, seq, cur_line); edit_end();
        draw_script(w); return TRUE;
    }
    ch = map_char(m);
    if (c > 0 && ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) {
        const uint8_t *t = syned_table(ms, seq);
        int h = ch <= '9' ? ch - '0' : (ch | 0x20) - 'a' + 10, old = t[cur_line];
        int v = c == 1 ? (h << 4) | (old & 15) : (old & 0xF0) | h;
        edit_begin(); syned_set_value(ms, seq, cur_line, v); edit_end();
        if (c == 1) cur_pos++;
        else if (cur_line < 127) { cur_line++; cur_pos--; }
        draw_script(w);
        return TRUE;
    }
    if (c == 0 && ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) {
        int cmd = syned_key_cmd(ch, seq);
        if (cmd >= 0) { edit_begin(); syned_set_cmd(ms, seq, cur_line, cmd); edit_end(); draw_script(w); }
        return TRUE;
    }
    return FALSE;
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    Instrument *in = cur();
    MedSynth *ms = in->synth;
    switch (m->Class) {
    case IDCMP_NEWSIZE: winmgr_rebuild(w); update(w); return;
    case IDCMP_RAWKEY: if (!key(w, m)) app_handle_key(m); return;
    case IDCMP_MOUSEBUTTONS:
        if (m->Code == SELECTDOWN) {
            if (m->MouseX >= wx && m->MouseX < wx + ww && m->MouseY >= wy && m->MouseY < wy + wh) {
                drawing = 1; wave_draw_at(w, m->MouseX, m->MouseY);
            } else if (ms && m->MouseX >= sx && m->MouseX < sx + sw && m->MouseY >= sy + app.fh + 4 && m->MouseY < sy + sh) {
                int line = scroll + (m->MouseY - sy - app.fh - 4) / app.fh, col = (m->MouseX - sx - 4) / app.fw;
                if (line < 128) cur_line = line;
                if (col >= 10 && col < 13) cur_pos = 3 + (col - 10);
                else if (col >= 5 && col < 8) cur_pos = col - 5;
                draw_script(w);
            }
        } else if (m->Code == SELECTUP) drawing = 0;
        return;
    case IDCMP_MOUSEMOVE:
        if (g == gad[S_SCROLL]) { scroll = m->Code; draw_script(w); return; }
        if (drawing) wave_draw_at(w, m->MouseX, m->MouseY);
        return;
    case IDCMP_GADGETDOWN:
        if (g == gad[S_SCROLL]) { scroll = m->Code; draw_script(w); }
        return;
    case IDCMP_GADGETUP: break;
    default: return;
    }
    switch (g->GadgetID) {
    case S_IPREV: if (app.cur_instr > 1) app.cur_instr--; winmgr_update_all(); return;
    case S_INEXT: if (app.cur_instr < MAX_INSTR) app.cur_instr++; winmgr_update_all(); return;
    case S_TYPE: set_type(w, m->Code); return;
    case S_EDIT: edit_on = (g->Flags & GFLG_SELECTED) != 0; draw_script(w); return;
    case S_SCROLL: scroll = m->Code; draw_script(w); return;
    }
    if (!ms) return;
    switch (g->GadgetID) {
    case S_VSPD: case S_WSPD: {
        LONG v = ((struct StringInfo *)g->SpecialInfo)->LongInt;
        if (v < 1) v = 1;
        if (v > 15) v = 15;
        edit_begin();
        if (g->GadgetID == S_VSPD) ms->vol_speed = (uint8_t)v; else ms->wf_speed = (uint8_t)v;
        edit_end();
        update(w);
        return;
    }
    case S_WPREV: if (cur_wave > 0) cur_wave--; update(w); return;
    case S_WNEXT: if (cur_wave + 1 < ms->nwaves) cur_wave++; update(w); return;
    case S_LEN: {
        LONG v = ((struct StringInfo *)g->SpecialInfo)->LongInt;
        edit_begin(); syned_set_wave_len(in, cur_wave, (uint32_t)(v < 2 ? 2 : v)); edit_end();
        update(w);
        return;
    }
    case S_ADD: case S_COPY: {
        int k;
        edit_begin(); k = syned_add_wave(in, g->GadgetID == S_COPY ? cur_wave : -1); edit_end();
        if (k >= 0) cur_wave = k; else app_status("64 waveforms at most");
        update(w);
        return;
    }
    case S_DEL:
        if (cur_wave == 0) { app_status("Waveform 0 cannot be removed"); return; }
        edit_begin(); syned_del_wave(in, cur_wave); edit_end();
        if (cur_wave >= ms->nwaves) cur_wave = ms->nwaves - 1;
        update(w);
        return;
    default:
        if (g->GadgetID >= S_P0 && g->GadgetID <= S_P6) {
            app_lock(); syned_preset(in, cur_wave, g->GadgetID - S_P0); app_unlock();
            app_set_modified(TRUE);
            draw_wave(w);
        }
        return;
    }
}

IlaWin win_synth = {
    "synth", "IlaMED - Synth Editor",
    60, 80, 680, 340, 560, 260, TRUE,
    IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN | IDCMP_RAWKEY,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
