/*
 * IlaMED - MIDI window: the MIDI port in use, the controller commands 31-3F
 * (OctaMED's MIDI Controllers window) and the MIDI messages sent by 10xx
 * (OctaMED's MIDI Message Editor: here they are loaded from / saved to raw
 * files, e.g. .syx). Resizable.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <exec/lists.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

enum { G_PORT = 1, G_CTLLIST, G_CTLTYPE, G_CTLNUM, G_MSGLIST, G_MSGNAME, G_LOAD, G_SAVE, G_DEL, G_SEND, G_COUNT };

static struct Gadget *gad[G_COUNT];
static struct List clist, mlist;
static struct Node cnodes[15], mnodes[MIDI_MSG_MAX];
static char clabels[15][40], mlabels[MIDI_MSG_MAX][48], port_txt[64];
static int cur_ctl, cur_msg;
static const char *type_names[] = { "None", "Standard MSB", "Standard LSB", "RPN MSB", "RPN LSB", "NRPN MSB", "NRPN LSB", NULL };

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
    if (g && id < G_COUNT) gad[id] = g;
    return g;
}

static void build_lists(void)
{
    Song *s = app.song;
    int i;
    NewList(&clist);
    for (i = 0; i < 15; i++) {
        const MidiCtlDef *d = &s->midi_ctl[i];
        if (d->type) snprintf(clabels[i], sizeof(clabels[i]), "%02X %-12s %5u", 0x31 + i, type_names[d->type], d->num);
        else snprintf(clabels[i], sizeof(clabels[i]), "%02X -", 0x31 + i);
        cnodes[i].ln_Name = clabels[i];
        AddTail(&clist, &cnodes[i]);
    }
    NewList(&mlist);
    for (i = 0; i < s->midi_nmsg; i++) {
        snprintf(mlabels[i], sizeof(mlabels[i]), "%02X %-20s %7lu", i, s->midi_msg[i].name, (unsigned long)s->midi_msg[i].len);
        mnodes[i].ln_Name = mlabels[i];
        AddTail(&mlist, &mnodes[i]);
    }
    if (cur_msg >= s->midi_nmsg) cur_msg = s->midi_nmsg ? s->midi_nmsg - 1 : 0;
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, gh = app.fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y0 = w->win->BorderTop + 4, y;
    WORD iw = w->win->Width - w->win->BorderLeft - w->win->BorderRight - 12;
    WORD ih = w->win->Height - w->win->BorderTop - w->win->BorderBottom - 8;
    WORD lw = iw / 2 - 6, lh;
    memset(gad, 0, sizeof(gad));
    build_lists();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    {
        const char *p = plugins_midi_port();
        snprintf(port_txt, sizeof(port_txt), "%s", p ? p : "none: put a MIDI plugin in PROGDIR:plugins");
    }
    g = mk(g, TEXT_KIND, x0 + fw * 6, y0, iw - fw * 6, gh, "Port", G_PORT, PLACETEXT_LEFT, GTTX_Text, (ULONG)port_txt, GTTX_Border, TRUE, TAG_END);
    y = y0 + gh + 4 + app.fh + 2;                        /* list titles drawn in render() */
    lh = ih - (y - y0) - 2 * (gh + 3);
    if (lh < app.fh * 4) lh = app.fh * 4;
    g = mk(g, LISTVIEW_KIND, x0, y, lw, lh, NULL, G_CTLLIST, 0, GTLV_Labels, (ULONG)&clist, GTLV_ShowSelected, 0,
           GTLV_Selected, cur_ctl, TAG_END);
    g = mk(g, LISTVIEW_KIND, x0 + lw + 12, y, lw, lh, NULL, G_MSGLIST, 0, GTLV_Labels, (ULONG)&mlist, GTLV_ShowSelected, 0,
           GTLV_Selected, cur_msg, TAG_END);
    y += lh + 3;
    g = mk(g, CYCLE_KIND, x0 + fw * 5, y, lw - fw * 5, gh, "Type", G_CTLTYPE, PLACETEXT_LEFT, GTCY_Labels, (ULONG)type_names,
           GTCY_Active, app.song->midi_ctl[cur_ctl].type, TAG_END);
    g = mk(g, STRING_KIND, x0 + lw + 12 + fw * 5, y, lw - fw * 5, gh, "Name", G_MSGNAME, PLACETEXT_LEFT, GTST_MaxChars, 20, TAG_END);
    y += gh + 3;
    g = mk(g, INTEGER_KIND, x0 + fw * 7, y, fw * 8, gh, "Number", G_CTLNUM, PLACETEXT_LEFT, GTIN_MaxChars, 5,
           GTIN_Number, app.song->midi_ctl[cur_ctl].num, TAG_END);
    {
        WORD bx = x0 + lw + 12, bw = (lw - 9) / 4;
        g = mk(g, BUTTON_KIND, bx, y, bw, gh, "Load...", G_LOAD, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, bx + (bw + 3), y, bw, gh, "Save...", G_SAVE, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, bx + 2 * (bw + 3), y, bw, gh, "Delete", G_DEL, PLACETEXT_IN, TAG_END);
        g = mk(g, BUTTON_KIND, bx + 3 * (bw + 3), y, bw, gh, "Send", G_SEND, PLACETEXT_IN, TAG_END);
    }
    return g != NULL;
}

static void render(IlaWin *w)
{
    struct RastPort *rp;
    WORD x0, y, lw;
    if (!w->win) return;
    rp = w->win->RPort;
    x0 = w->win->BorderLeft + 6;
    y = w->win->BorderTop + 4 + app.fh + 6 + 4;
    lw = (w->win->Width - w->win->BorderLeft - w->win->BorderRight - 12) / 2 - 6;
    SetFont(rp, app.font);
    SetAPen(rp, PEN_BLACK); SetDrMd(rp, JAM1);
    Move(rp, x0, y + rp->TxBaseline); Text(rp, (STRPTR)"Controller commands 31-3F", 25);
    Move(rp, x0 + lw + 12, y + rp->TxBaseline); Text(rp, (STRPTR)"Messages (10xx)", 15);
}

static void update(IlaWin *w)
{
    Song *s = app.song;
    if (!w->win) return;
    GT_SetGadgetAttrs(gad[G_CTLLIST], w->win, NULL, GTLV_Labels, ~0, TAG_END);
    GT_SetGadgetAttrs(gad[G_MSGLIST], w->win, NULL, GTLV_Labels, ~0, TAG_END);
    build_lists();
    GT_SetGadgetAttrs(gad[G_CTLLIST], w->win, NULL, GTLV_Labels, (ULONG)&clist, GTLV_Selected, cur_ctl, TAG_END);
    GT_SetGadgetAttrs(gad[G_MSGLIST], w->win, NULL, GTLV_Labels, (ULONG)&mlist, GTLV_Selected, s->midi_nmsg ? cur_msg : ~0, TAG_END);
    GT_SetGadgetAttrs(gad[G_CTLTYPE], w->win, NULL, GTCY_Active, s->midi_ctl[cur_ctl].type, TAG_END);
    GT_SetGadgetAttrs(gad[G_CTLNUM], w->win, NULL, GTIN_Number, s->midi_ctl[cur_ctl].num, TAG_END);
    GT_SetGadgetAttrs(gad[G_MSGNAME], w->win, NULL, GTST_String, (ULONG)(s->midi_nmsg ? s->midi_msg[cur_msg].name : ""), TAG_END);
}

/* a new message from a file, after the current one (the song's array is swapped under the lock) */
static void load_msg(void)
{
    char path[512] = "";
    uint32_t len;
    uint8_t *d;
    Song *s = app.song;
    MidiMsg *n;
    int i, at;
    if (s->midi_nmsg >= MIDI_MSG_MAX) { req_message("IlaMED", "At most %d MIDI messages.", MIDI_MSG_MAX); return; }
    if (!req_file("Load MIDI message (raw bytes, e.g. .syx)", path, sizeof(path), "#?", FALSE, app.prefs.sample_dir)) return;
    d = ila_load_file(path, &len);
    if (!d || !len || d[0] < 0x80) { free(d); req_message("IlaMED", "Not a MIDI message:\n%s", path); return; }
    n = (MidiMsg *)calloc((size_t)s->midi_nmsg + 1, sizeof(MidiMsg));
    if (!n) { free(d); return; }
    at = s->midi_nmsg ? cur_msg + 1 : 0;
    for (i = 0; i < at; i++) n[i] = s->midi_msg[i];
    n[at].data = d; n[at].len = len;
    snprintf(n[at].name, sizeof(n[at].name), "%.20s", (const char *)FilePart((STRPTR)path));
    for (i = at; i < s->midi_nmsg; i++) n[i + 1] = s->midi_msg[i];
    midi_sync(0);
    app_lock();
    free(s->midi_msg);
    s->midi_msg = n;
    s->midi_nmsg++;
    app_unlock();
    cur_msg = at;
    app_set_modified(TRUE);
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    Song *s = app.song;
    struct Gadget *g = (struct Gadget *)m->IAddress;
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); render(w); update(w); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case G_CTLLIST: cur_ctl = m->Code; break;
    case G_MSGLIST: cur_msg = m->Code; break;
    case G_CTLTYPE: s->midi_ctl[cur_ctl].type = (uint8_t)m->Code; app_set_modified(TRUE); break;
    case G_CTLNUM: {
        long v = ((struct StringInfo *)g->SpecialInfo)->LongInt;
        int mx = s->midi_ctl[cur_ctl].type <= MIDICTL_CC_LSB ? 127 : 16383;
        s->midi_ctl[cur_ctl].num = (uint16_t)(v < 0 ? 0 : v > mx ? mx : v);
        app_set_modified(TRUE);
        break;
    }
    case G_MSGNAME:
        if (s->midi_nmsg) {
            snprintf(s->midi_msg[cur_msg].name, sizeof(s->midi_msg[cur_msg].name), "%s", (char *)((struct StringInfo *)g->SpecialInfo)->Buffer);
            app_set_modified(TRUE);
        }
        break;
    case G_LOAD: load_msg(); break;
    case G_SAVE:
        if (s->midi_nmsg) {
            char path[512];
            snprintf(path, sizeof(path), "%s.syx", s->midi_msg[cur_msg].name);
            if (req_file("Save MIDI message", path, sizeof(path), NULL, TRUE, app.prefs.sample_dir) &&
                !ila_save_file(path, s->midi_msg[cur_msg].data, s->midi_msg[cur_msg].len))
                req_message("IlaMED", "Cannot save:\n%s", path);
        }
        break;
    case G_DEL:
        if (s->midi_nmsg && req_confirm("IlaMED", "Delete MIDI message %02X?\n(later 10xx commands then send the next one)", cur_msg)) {
            uint8_t *d;
            int i;
            midi_sync(1);
            app_lock();
            d = s->midi_msg[cur_msg].data;
            for (i = cur_msg; i + 1 < s->midi_nmsg; i++) s->midi_msg[i] = s->midi_msg[i + 1];
            s->midi_nmsg--;
            app_unlock();
            free(d);
            app_set_modified(TRUE);
        }
        break;
    case G_SEND:
        if (s->midi_nmsg) {
            if (!plugins_midi_count()) { app_status("No MIDI plugin"); break; }
            midi_send_now(s->midi_msg[cur_msg].data, (int)s->midi_msg[cur_msg].len);
            app_status("MIDI message %02X sent", cur_msg);
        }
        break;
    }
    update(w);
}

IlaWin win_midi = {
    "midi", "IlaMED - MIDI",
    80, 120, 600, 260, 420, 180, TRUE,
    IDCMP_MOUSEBUTTONS,
    create, NULL, render, handle, update,
    NULL, NULL, NULL, NULL
};
