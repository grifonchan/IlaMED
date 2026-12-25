/*
 * IlaMED - instrument parameters window: instrument list, name, volume,
 * transpose, finetune, base rate, loop, MIDI channel / preset / suppress note off,
 * sample load/save, waveform view.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "fmt_sample.h"
#include "vgm/vgm2song.h"
#include <stdlib.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <exec/lists.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

enum {
    I_LIST = 1, I_NAME, I_VOL, I_TRANS, I_FINE, I_RATE, I_LSTART, I_LLEN,
    I_LOAD, I_SAVE, I_CLEAR, I_TYPE, I_EDIT, I_SYNTH, I_MIDICH, I_PRESET, I_NOOFF, I_EXTPR, I_RESAMPLE, I_RSHZ, I_COUNT
};

static struct Gadget *gad[I_COUNT];
static struct List ilist;
static struct Node inodes[MAX_INSTR];
static char ilabels[MAX_INSTR][48];
static char type_txt[48];
static long rs_hz = 22050;            /* Resample: the rate asked */
static int rs_for = -1;               /* the instrument it was set for */
static WORD wave_x, wave_y, wave_w, wave_h;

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
    if (g && id < I_COUNT) gad[id] = g;
    return g;
}

/* list label: OctaMED shows MIDI instruments as "M Cxx" (their channel) */
static void label(int i)
{
    Instrument *in = &app.song->instr[i + 1];
    if (in->midi_ch) snprintf(ilabels[i], sizeof(ilabels[i]), "%02X M C%02d %s", i + 1, in->midi_ch, in->name);
    else snprintf(ilabels[i], sizeof(ilabels[i]), "%02X %s %s", i + 1,
                  in->type == INST_CHIP ? "C" : in->type == INST_SAMPLE ? "S" : " ", in->name);
}

static void build_list(void)
{
    int i;
    NewList(&ilist);
    for (i = 0; i < MAX_INSTR; i++) {
        label(i);
        inodes[i].ln_Name = ilabels[i];
        AddTail(&ilist, &inodes[i]);
    }
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4, x, y;
    WORD lw = fw * 30;
    WORD lh = w->win->Height - w->win->BorderBottom - y0 - 4;
    memset(gad, 0, sizeof(gad));
    build_list();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    g = mk(g, LISTVIEW_KIND, x0, y0, lw, lh, NULL, I_LIST, 0,
           GTLV_Labels, (ULONG)&ilist, GTLV_ShowSelected, 0, GTLV_Selected, app.cur_instr - 1,
           GTLV_MakeVisible, app.cur_instr - 1, TAG_END);
    x = x0 + lw + fw * 10; y = y0;
    g = mk(g, STRING_KIND, x, y, fw * 24, gh, "Name", I_NAME, PLACETEXT_LEFT, GTST_MaxChars, 39, TAG_END); y += gh + 3;
    g = mk(g, TEXT_KIND, x, y, fw * 24, gh, "Type", I_TYPE, PLACETEXT_LEFT, GTTX_Text, (ULONG)type_txt, GTTX_Border, TRUE, TAG_END); y += gh + 3;
    g = mk(g, SLIDER_KIND, x, y, fw * 18, gh, "Volume", I_VOL, PLACETEXT_LEFT, GTSL_Min, 0, GTSL_Max, 64,
           GTSL_LevelFormat, (ULONG)"%2ld", GTSL_MaxLevelLen, 2, GTSL_LevelPlace, PLACETEXT_RIGHT, GA_RelVerify, TRUE, TAG_END); y += gh + 3;
    g = mk(g, INTEGER_KIND, x, y, fw * 6, gh, "Transp", I_TRANS, PLACETEXT_LEFT, GTIN_MaxChars, 3, TAG_END);
    g = mk(g, SLIDER_KIND, x + fw * 16, y, fw * 8, gh, "Fine", I_FINE, PLACETEXT_LEFT, GTSL_Min, -8, GTSL_Max, 7,
           GTSL_LevelFormat, (ULONG)"%2ld", GTSL_MaxLevelLen, 2, GTSL_LevelPlace, PLACETEXT_RIGHT, GA_RelVerify, TRUE, TAG_END); y += gh + 3;
    g = mk(g, INTEGER_KIND, x, y, fw * 8, gh, "C-2 Hz", I_RATE, PLACETEXT_LEFT, GTIN_MaxChars, 7, TAG_END); y += gh + 3;
    g = mk(g, INTEGER_KIND, x, y, fw * 9, gh, "Loop", I_LSTART, PLACETEXT_LEFT, GTIN_MaxChars, 8, TAG_END);
    g = mk(g, INTEGER_KIND, x + fw * 15, y, fw * 9, gh, "Len", I_LLEN, PLACETEXT_LEFT, GTIN_MaxChars, 8, TAG_END); y += gh + 3;
    g = mk(g, INTEGER_KIND, x, y, fw * 5, gh, "MIDICh", I_MIDICH, PLACETEXT_LEFT, GTIN_MaxChars, 2, TAG_END);
    g = mk(g, INTEGER_KIND, x + fw * 13, y, fw * 6, gh, "Preset", I_PRESET, PLACETEXT_LEFT, GTIN_MaxChars, 4, TAG_END);
    g = mk(g, CHECKBOX_KIND, x + fw * 20, y, gh, gh, "NoOff", I_NOOFF, PLACETEXT_RIGHT, TAG_END);
    g = mk(g, CHECKBOX_KIND, x + fw * 30, y, gh, gh, "Ext", I_EXTPR, PLACETEXT_RIGHT, TAG_END); y += gh + 6;
    x = x0 + lw + 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 11, gh, "Load...", I_LOAD, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 11 + 4, y, fw * 11, gh, "Save...", I_SAVE, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 22 + 8, y, fw * 8, gh, "Clear", I_CLEAR, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 30 + 12, y, fw * 8, gh, "Edit...", I_EDIT, PLACETEXT_IN, TAG_END);
    g = mk(g, BUTTON_KIND, x + fw * 38 + 16, y, fw * 9, gh, "Synth...", I_SYNTH, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    g = mk(g, BUTTON_KIND, x, y, fw * 11, gh, "Resample", I_RESAMPLE, PLACETEXT_IN, TAG_END);
    g = mk(g, INTEGER_KIND, x + fw * 11 + 4, y, fw * 8, gh, "Hz", I_RSHZ, PLACETEXT_RIGHT, GTIN_MaxChars, 5, GTIN_Number, rs_hz, TAG_END);
    y += gh + 6;
    wave_x = x; wave_y = y;
    wave_w = w->win->Width - w->win->BorderRight - 6 - x;
    wave_h = w->win->Height - w->win->BorderBottom - 4 - y;
    return g != NULL;
}

static void draw_wave(IlaWin *w)
{
    struct RastPort *rp;
    Instrument *in = &app.song->instr[app.cur_instr];
    WORD i, mid;
    if (!w->win || wave_w < 16 || wave_h < 16) return;
    rp = w->win->RPort;
    SetAPen(rp, PEN_ED_BG);
    RectFill(rp, wave_x, wave_y, wave_x + wave_w - 1, wave_y + wave_h - 1);
    draw_bevel(rp, wave_x - 1, wave_y - 1, wave_w + 2, wave_h + 2, TRUE);
    mid = wave_y + wave_h / 2;
    SetAPen(rp, PEN_DARK);
    Move(rp, wave_x, mid); Draw(rp, wave_x + wave_w - 1, mid);
    if (!in->smp.data || !in->smp.length) return;
    SetAPen(rp, PEN_GREEN);
    for (i = 0; i < wave_w; i++) {
        uint32_t a = (uint32_t)((uint64_t)in->smp.length * i / wave_w);
        uint32_t b = (uint32_t)((uint64_t)in->smp.length * (i + 1) / wave_w), k;
        int mn = 32767, mx = -32768;
        if (b <= a) b = a + 1;
        if (b > in->smp.length) b = in->smp.length;
        for (k = a; k < b; k += (b - a > 64 ? (b - a) / 64 : 1)) {
            int v = in->smp.data[k];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
        Move(rp, wave_x + i, mid - mx * (wave_h / 2 - 1) / 32768);
        Draw(rp, wave_x + i, mid - mn * (wave_h / 2 - 1) / 32768);
    }
    if (in->smp.loop_len) {
        WORD lx = (WORD)(wave_x + (uint64_t)in->smp.loop_start * wave_w / in->smp.length);
        WORD rx = (WORD)(wave_x + (uint64_t)(in->smp.loop_start + in->smp.loop_len) * wave_w / in->smp.length) - 1;
        SetAPen(rp, PEN_CURSOR);
        Move(rp, lx, wave_y); Draw(rp, lx, wave_y + wave_h - 1);
        Move(rp, rx, wave_y); Draw(rp, rx, wave_y + wave_h - 1);
    }
}

/* Resample: a chip instrument from its patch, a sample converted from a VGM from that VGM (at its path,
 * beside the project, or where the user shows it), else from the sample it has */
static void resample(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    uint8_t *v = NULL;
    uint32_t n = 0;
    char msg[200];
    BOOL ok;
    if (in->type != INST_CHIP && !in->smp.length) return;
    if (in->type == INST_SAMPLE && in->src.vgm) {
        v = v2s_source_load(app.song, in->src.vgm, app.filename, &n);
        if (!v && req_confirm("IlaMED", "The VGM this sample came from was not found:\n%s\n\nShow where it is?\n(No: resample the sample it has)",
                              app.song->vsrc[in->src.vgm - 1].path)) {
            char path[512] = "";
            if (req_file("Where is the VGM?", path, sizeof(path), "#?.(vgm|vgz)", FALSE, NULL)) {
                if (v2s_source_relink(app.song, in->src.vgm, path)) { app_set_modified(TRUE); v = v2s_source_load(app.song, in->src.vgm, app.filename, &n); }
                else req_message("IlaMED", "That is not the same VGM file\n(size or CRC differ).");
            }
        }
    }
    app_stop();
    app_lock();
    ok = v2s_resample(app.song, app.cur_instr, (uint32_t)rs_hz, v, n, msg, sizeof msg);
    app_unlock();
    free(v);
    if (ok) app_set_modified(TRUE);
    app_status("%s", msg);
}

static void update(IlaWin *w)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    struct Window *win = w->win;
    int i;
    if (!win) return;
    /* refresh labels */
    GT_SetGadgetAttrs(gad[I_LIST], win, NULL, GTLV_Labels, ~0, TAG_END);
    for (i = 0; i < MAX_INSTR; i++) label(i);
    GT_SetGadgetAttrs(gad[I_LIST], win, NULL, GTLV_Labels, (ULONG)&ilist, GTLV_Selected, app.cur_instr - 1,
                      GTLV_MakeVisible, app.cur_instr - 1, TAG_END);
    if (in->midi_ch) snprintf(type_txt, sizeof(type_txt), "MIDI, channel %d", in->midi_ch);
    else if (in->type == INST_CHIP) { char cb[24]; snprintf(type_txt, sizeof(type_txt), "Chip: %s", chippatch_label(&in->patch, cb, sizeof cb)); }
    else if (in->synth) snprintf(type_txt, sizeof(type_txt), "MED %s, %d waves", in->synth->hybrid ? "hybrid" : "synth", in->synth->nwaves);
    else if (in->type == INST_SAMPLE) snprintf(type_txt, sizeof(type_txt), "Sample %lu fr, %d bit", (unsigned long)in->smp.length, in->smp.bits);
    else strcpy(type_txt, "Empty");
    GT_SetGadgetAttrs(gad[I_NAME], win, NULL, GTST_String, (ULONG)in->name, TAG_END);
    GT_SetGadgetAttrs(gad[I_TYPE], win, NULL, GTTX_Text, (ULONG)type_txt, TAG_END);
    GT_SetGadgetAttrs(gad[I_VOL], win, NULL, GTSL_Level, in->volume, TAG_END);
    GT_SetGadgetAttrs(gad[I_TRANS], win, NULL, GTIN_Number, in->transpose, TAG_END);
    GT_SetGadgetAttrs(gad[I_FINE], win, NULL, GTSL_Level, in->finetune, TAG_END);
    GT_SetGadgetAttrs(gad[I_RATE], win, NULL, GTIN_Number, in->smp.base_rate, TAG_END);
    GT_SetGadgetAttrs(gad[I_LSTART], win, NULL, GTIN_Number, in->smp.loop_start, TAG_END);
    GT_SetGadgetAttrs(gad[I_LLEN], win, NULL, GTIN_Number, in->smp.loop_len, TAG_END);
    GT_SetGadgetAttrs(gad[I_MIDICH], win, NULL, GTIN_Number, in->midi_ch, TAG_END);
    GT_SetGadgetAttrs(gad[I_PRESET], win, NULL, GTIN_Number, in->midi_preset, TAG_END);
    GT_SetGadgetAttrs(gad[I_NOOFF], win, NULL, GTCB_Checked, (in->midi_flags & MIDIF_NO_NOTEOFF) != 0, TAG_END);
    GT_SetGadgetAttrs(gad[I_EXTPR], win, NULL, GTCB_Checked, (in->midi_flags & MIDIF_EXT_PRESET) != 0, TAG_END);
    if (rs_for != app.cur_instr) {                 /* the rate Resample offers: the instrument's own */
        rs_for = app.cur_instr;
        rs_hz = in->type == INST_CHIP ? (in->chip_rate ? (long)in->chip_rate : 22050) :
                in->src.vgm && in->src.cur_rate ? (long)in->src.cur_rate : (long)in->smp.base_rate;
        if (rs_hz < 4000) rs_hz = 4000;
        if (rs_hz > 96000) rs_hz = 96000;
    }
    GT_SetGadgetAttrs(gad[I_RSHZ], win, NULL, GTIN_Number, rs_hz, TAG_END);
    draw_wave(w);
}

static long get_int(int id) { return ((struct StringInfo *)gad[id]->SpecialInfo)->LongInt; }

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    struct Gadget *g = (struct Gadget *)m->IAddress;
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); update(w); return; }
    if (m->Class != IDCMP_GADGETUP && m->Class != IDCMP_MOUSEMOVE) return;
    if (m->Class == IDCMP_MOUSEMOVE) return;
    switch (g->GadgetID) {
    case I_LIST: app.cur_instr = m->Code + 1; break;
    case I_NAME: strncpy(in->name, (char *)((struct StringInfo *)g->SpecialInfo)->Buffer, 39); app_set_modified(TRUE); break;
    case I_VOL: in->volume = (uint8_t)m->Code; app_set_modified(TRUE); break;
    case I_FINE: in->finetune = (int8_t)(WORD)m->Code; app_set_modified(TRUE); break;
    case I_TRANS: { long v = get_int(I_TRANS); if (v < -48) v = -48; if (v > 48) v = 48; in->transpose = (int8_t)v; app_set_modified(TRUE); break; }
    case I_RATE: { long v = get_int(I_RATE); if (v > 1000 && v < 1000000) in->smp.base_rate = (uint32_t)v; app_set_modified(TRUE); break; }
    case I_LSTART: case I_LLEN: {
        long ls = get_int(I_LSTART), ll = get_int(I_LLEN);
        app_lock();
        if (ls < 0) ls = 0;
        if (ll < 0) ll = 0;
        if ((uint32_t)ls >= in->smp.length) ls = 0;
        if ((uint32_t)(ls + ll) > in->smp.length) ll = (long)in->smp.length - ls;
        if (ll < 2) ll = 0;
        in->smp.loop_start = (uint32_t)ls; in->smp.loop_len = (uint32_t)ll;
        app_unlock();
        app_set_modified(TRUE);
        break;
    }
    case I_LOAD: {
        char path[512] = "", err[96];
        if (req_file("Load sample (WAV, 8SVX, RAW)", path, sizeof(path), "#?", FALSE, app.prefs.sample_dir)) {
            app_stop();
            app_lock();
            in->name[0] = 0;
            if (sample_load(in, path, err, sizeof(err))) app_status("Sample loaded: %s", in->name);
            else req_message("IlaMED", "Cannot load sample:\n%s", err);
            app_unlock();
            app_set_modified(TRUE);
        }
        break;
    }
    case I_SAVE: {
        char path[512];
        if (!in->smp.length) break;
        snprintf(path, sizeof(path), "%s", in->name);
        if (req_file("Save sample (IFF 8SVX)", path, sizeof(path), NULL, TRUE, app.prefs.sample_dir)) {
            if (!sample_save_8svx(in, path)) req_message("IlaMED", "Cannot save sample");
        }
        break;
    }
    case I_MIDICH: {                             /* 0 = not MIDI; 1-16 */
        long v = get_int(I_MIDICH);
        v = v < 0 ? 0 : v > 16 ? 16 : v;
        app_lock(); player_stop_instr(&app.player, app.cur_instr); in->midi_ch = (uint8_t)v; app_unlock();
        app_set_modified(TRUE);
        break;
    }
    case I_PRESET: {                             /* 0 = the device's default; 1-128, 2800 with Ext */
        long v = get_int(I_PRESET), mx = (in->midi_flags & MIDIF_EXT_PRESET) ? 2800 : 128;
        in->midi_preset = (uint16_t)(v < 0 ? 0 : v > mx ? mx : v);
        app_lock(); app.player.midi_preset[app.cur_instr] = in->midi_preset; app_unlock();
        app_set_modified(TRUE);
        break;
    }
    case I_NOOFF: case I_EXTPR: {
        uint8_t f = g->GadgetID == I_NOOFF ? MIDIF_NO_NOTEOFF : MIDIF_EXT_PRESET;
        if (g->Flags & GFLG_SELECTED) in->midi_flags |= f; else in->midi_flags &= (uint8_t)~f;
        if (!(in->midi_flags & MIDIF_EXT_PRESET) && in->midi_preset > 128) in->midi_preset = 128;
        app_set_modified(TRUE);
        break;
    }
    case I_EDIT: winmgr_open(&win_sample); return;
    case I_RSHZ: { long v = get_int(I_RSHZ); rs_hz = v < 4000 ? 4000 : v > 96000 ? 96000 : v; break; }
    case I_RESAMPLE: {                              /* the number typed, even without Return */
        long v = get_int(I_RSHZ);
        rs_hz = v < 4000 ? 4000 : v > 96000 ? 96000 : v;
        resample();
        break;
    }
    case I_SYNTH: winmgr_open(&win_synth); return;
    case I_CLEAR:
        if (req_confirm("IlaMED", "Clear instrument %02X?", app.cur_instr)) {
            app_stop();
            app_lock(); player_stop_instr(&app.player, app.cur_instr); instr_clear(in); app_unlock();
            app_set_modified(TRUE);
        }
        break;
    }
    winmgr_update_all();
}

static void render(IlaWin *w) { update(w); }

IlaWin win_instr = {
    "instr", "IlaMED - Instruments",
    40, 160, 660, 262, 560, 220, TRUE,
    IDCMP_MOUSEBUTTONS,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
