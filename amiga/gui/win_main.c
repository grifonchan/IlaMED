/*
 * IlaMED - main control panel (transport, song, block, sequence,
 * instrument, file operations) in the spirit of OctaMED SoundStudio.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "fmt_mod.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

void export_mod_dialog(void);     /* win_export.c */

enum {
    G_PLAYSONG = 1, G_PLAYBLOCK, G_CONT, G_STOP, G_CONTBLOCK, G_EDIT, G_OCT, G_STEP,
    G_SONGNAME, G_TRACKS, G_BPM, G_TPL, G_LPB, G_BLKTRKS,
    G_BLKPREV, G_BLKTXT, G_BLKNEXT, G_BLKNEW, G_BLKDEL, G_BLKROWS, G_BLKNAME,
    G_SEQPREV, G_SEQTXT, G_SEQNEXT, G_SEQBLK, G_SEQINS, G_SEQDEL,
    G_INSPREV, G_INSTXT, G_INSNEXT, G_INSNAME, G_INSWIN, G_LABWIN, G_VGMWIN,
    G_LOAD, G_SAVE, G_SAVEAS, G_EXPORT, G_TRKWIN, G_STATUS, G_FILTER,
    G_COUNT
};

static struct Gadget *gad[G_COUNT];
static char blk_txt[32], seq_txt[32], ins_txt[8], status_txt[160];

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
    ng.ng_GadgetText = (UBYTE *)label;
    ng.ng_TextAttr = &app.ta;
    ng.ng_GadgetID = id;
    ng.ng_Flags = flags;
    ng.ng_VisualInfo = app.vi;
    va_start(ap, tag1);
    tags[n++] = tag1;
    while (tags[n - 1] != TAG_END && n < 23) {
        tags[n++] = va_arg(ap, ULONG);   /* value */
        tags[n++] = va_arg(ap, ULONG);   /* next tag */
    }
    va_end(ap);
    tags[n] = TAG_END;
    g = CreateGadgetA(kind, prev, &ng, (struct TagItem *)tags);
    if (g && id < G_COUNT) gad[id] = g;
    return g;
}

static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, fh = app.fh, gh = fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4, x;
    WORD bw = fw * 11;
    memset(gad, 0, sizeof(gad));
    g = CreateContext(&w->glist);
    if (!g) return FALSE;

    /* row 0: the transport, a quarter larger than the other gadgets: seen at once */
    {
        WORD tw = bw * 5 / 4, th = gh * 5 / 4;
        x = x0;
        g = mk(g, BUTTON_KIND, x, y, tw, th, "Play Song", G_PLAYSONG, PLACETEXT_IN, TAG_END); x += tw + 4;
        g = mk(g, BUTTON_KIND, x, y, tw, th, "Cont Song", G_CONT, PLACETEXT_IN, TAG_END); x += tw + 4;
        g = mk(g, BUTTON_KIND, x, y, fw * 8, th, "Stop", G_STOP, PLACETEXT_IN, TAG_END); x += fw * 8 + 4;
        g = mk(g, BUTTON_KIND, x, y, tw + fw, th, "Play Block", G_PLAYBLOCK, PLACETEXT_IN, TAG_END); x += tw + fw + 4;
        g = mk(g, BUTTON_KIND, x, y, tw + fw, th, "Cont Block", G_CONTBLOCK, PLACETEXT_IN, TAG_END);
        y += th + 4;
    }
    /* row 0b: editing */
    x = x0 + fw * 5;
    g = mk(g, CHECKBOX_KIND, x, y, 26, gh, "Edit", G_EDIT, PLACETEXT_LEFT, GTCB_Checked, app.edit_mode, GTCB_Scaled, TRUE, TAG_END); x += 26 + fw * 7;
    g = mk(g, INTEGER_KIND, x, y, fw * 4, gh, "Oct", G_OCT, PLACETEXT_LEFT, GTIN_Number, app.octave, GTIN_MaxChars, 1, TAG_END); x += fw * 4 + fw * 6;
    g = mk(g, INTEGER_KIND, x, y, fw * 4, gh, "Step", G_STEP, PLACETEXT_LEFT, GTIN_Number, app.step, GTIN_MaxChars, 2, TAG_END); x += fw * 4 + fw * 8;
    g = mk(g, CHECKBOX_KIND, x, y, 26, gh, "Filter", G_FILTER, PLACETEXT_LEFT, GTCB_Checked, app_filter_get(), GTCB_Scaled, TRUE, TAG_END);
    y += gh + 4;

    /* row 1: song */
    x = x0 + fw * 6;
    g = mk(g, STRING_KIND, x, y, fw * 24, gh, "Song", G_SONGNAME, PLACETEXT_LEFT, GTST_String, (ULONG)app.song->name, GTST_MaxChars, 63, TAG_END); x += fw * 24 + fw * 8;
    g = mk(g, INTEGER_KIND, x, y, fw * 4, gh, "Trks", G_TRACKS, PLACETEXT_LEFT, GTIN_Number, app.song->tracks, GTIN_MaxChars, 2, TAG_END); x += fw * 4 + fw * 5;
    g = mk(g, INTEGER_KIND, x, y, fw * 5, gh, "BPM", G_BPM, PLACETEXT_LEFT, GTIN_Number, app.song->bpm, GTIN_MaxChars, 3, TAG_END); x += fw * 5 + fw * 5;
    g = mk(g, INTEGER_KIND, x, y, fw * 4, gh, "TPL", G_TPL, PLACETEXT_LEFT, GTIN_Number, app.song->tpl, GTIN_MaxChars, 2, TAG_END); x += fw * 4 + fw * 5;
    g = mk(g, INTEGER_KIND, x, y, fw * 4, gh, "LPB", G_LPB, PLACETEXT_LEFT, GTIN_Number, app.song->lpb, GTIN_MaxChars, 2, TAG_END);
    y += gh + 4;

    /* row 2: block */
    x = x0 + fw * 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, "<", G_BLKPREV, PLACETEXT_IN, TAG_END);
    {   /* label for the row */
        struct Gadget *lab = g; (void)lab;
    }
    x += fw * 3 + 2;
    g = mk(g, TEXT_KIND, x, y, fw * 10, gh, NULL, G_BLKTXT, 0, GTTX_Text, (ULONG)blk_txt, GTTX_Border, TRUE, TAG_END); x += fw * 10 + 2;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, ">", G_BLKNEXT, PLACETEXT_IN, TAG_END); x += fw * 3 + 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 5, gh, "New", G_BLKNEW, PLACETEXT_IN, TAG_END); x += fw * 5 + 2;
    g = mk(g, BUTTON_KIND, x, y, fw * 5, gh, "Del", G_BLKDEL, PLACETEXT_IN, TAG_END); x += fw * 5 + fw * 6;
    g = mk(g, INTEGER_KIND, x, y, fw * 5, gh, "Rows", G_BLKROWS, PLACETEXT_LEFT, GTIN_Number, app_block()->rows, GTIN_MaxChars, 3, TAG_END); x += fw * 5 + fw * 6;
    g = mk(g, INTEGER_KIND, x, y, fw * 4, gh, "Trks", G_BLKTRKS, PLACETEXT_LEFT, GTIN_Number, block_width(app_block()), GTIN_MaxChars, 2, TAG_END); x += fw * 4 + fw * 6;
    g = mk(g, STRING_KIND, x, y, fw * 10, gh, "Name", G_BLKNAME, PLACETEXT_LEFT, GTST_String, (ULONG)app_block()->name, GTST_MaxChars, 31, TAG_END);
    y += gh + 4;

    /* row 3: sequence */
    x = x0 + fw * 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, "<", G_SEQPREV, PLACETEXT_IN, TAG_END); x += fw * 3 + 2;
    g = mk(g, TEXT_KIND, x, y, fw * 10, gh, NULL, G_SEQTXT, 0, GTTX_Text, (ULONG)seq_txt, GTTX_Border, TRUE, TAG_END); x += fw * 10 + 2;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, ">", G_SEQNEXT, PLACETEXT_IN, TAG_END); x += fw * 3 + fw * 6;
    g = mk(g, INTEGER_KIND, x, y, fw * 5, gh, "Blk", G_SEQBLK, PLACETEXT_LEFT, GTIN_Number, 0, GTIN_MaxChars, 3, TAG_END); x += fw * 5 + 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 5, gh, "Ins", G_SEQINS, PLACETEXT_IN, TAG_END); x += fw * 5 + 2;
    g = mk(g, BUTTON_KIND, x, y, fw * 5, gh, "Del", G_SEQDEL, PLACETEXT_IN, TAG_END);
    y += gh + 4;

    /* row 4: instrument */
    x = x0 + fw * 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, "<", G_INSPREV, PLACETEXT_IN, TAG_END); x += fw * 3 + 2;
    g = mk(g, TEXT_KIND, x, y, fw * 4, gh, NULL, G_INSTXT, 0, GTTX_Text, (ULONG)ins_txt, GTTX_Border, TRUE, TAG_END); x += fw * 4 + 2;
    g = mk(g, BUTTON_KIND, x, y, fw * 3, gh, ">", G_INSNEXT, PLACETEXT_IN, TAG_END); x += fw * 3 + 6;
    g = mk(g, STRING_KIND, x, y, fw * 26, gh, NULL, G_INSNAME, 0, GTST_String, (ULONG)"", GTST_MaxChars, 39, TAG_END); x += fw * 26 + 6;
    g = mk(g, BUTTON_KIND, x, y, fw * 14, gh, "Instruments...", G_INSWIN, PLACETEXT_IN, TAG_END);
    y += gh + 8;

    /* row 5: files */
    x = x0;
    g = mk(g, BUTTON_KIND, x, y, fw * 8, gh, "Load", G_LOAD, PLACETEXT_IN, TAG_END); x += fw * 8 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 8, gh, "Save", G_SAVE, PLACETEXT_IN, TAG_END); x += fw * 8 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Save As", G_SAVEAS, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 12, gh, "Export MOD", G_EXPORT, PLACETEXT_IN, TAG_END); x += fw * 12 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 14, gh, "Block Editor", G_TRKWIN, PLACETEXT_IN, TAG_END); x += fw * 14 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 10, gh, "Chip Lab", G_LABWIN, PLACETEXT_IN, TAG_END); x += fw * 10 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 6, gh, "VGM", G_VGMWIN, PLACETEXT_IN, TAG_END);
    y += gh + 4;
    g = mk(g, TEXT_KIND, x0, y, w->win->Width - w->win->BorderRight - x0 - 6, gh, NULL, G_STATUS, 0, GTTX_Text, (ULONG)status_txt, GTTX_Border, TRUE, TAG_END);
    return g != NULL;
}

static void set_int(int id, int v) { if (gad[id]) GT_SetGadgetAttrs(gad[id], win_main.win, NULL, GTIN_Number, v, TAG_END); }
static void set_str(int id, const char *s) { if (gad[id]) GT_SetGadgetAttrs(gad[id], win_main.win, NULL, GTST_String, (ULONG)s, TAG_END); }
static void set_txt(int id, const char *s) { if (gad[id]) GT_SetGadgetAttrs(gad[id], win_main.win, NULL, GTTX_Text, (ULONG)s, TAG_END); }
static int get_int(int id) { return gad[id] ? (int)((struct StringInfo *)gad[id]->SpecialInfo)->LongInt : 0; }
static const char *get_str(int id) { return gad[id] ? (const char *)((struct StringInfo *)gad[id]->SpecialInfo)->Buffer : ""; }

static void update(IlaWin *w)
{
    Song *s = app.song;
    Instrument *in = &s->instr[app.cur_instr];
    if (!w->win) return;
    if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
    sprintf(blk_txt, "%03d/%03d", app.cur_block, s->num_blocks - 1);
    sprintf(seq_txt, "%03d/%03d", app.cur_seq, s->seq_len - 1);
    sprintf(ins_txt, "%02X", app.cur_instr);
    sprintf(status_txt, "%s  [%s]%s", app.status, app.audio_name, app.modified ? "  *" : "");
    set_txt(G_BLKTXT, blk_txt);
    set_txt(G_SEQTXT, seq_txt);
    set_txt(G_INSTXT, ins_txt);
    set_txt(G_STATUS, status_txt);
    set_str(G_SONGNAME, s->name);
    set_int(G_TRACKS, s->tracks);
    set_int(G_BPM, s->bpm);
    set_int(G_TPL, s->tpl);
    set_int(G_LPB, s->lpb);
    set_int(G_BLKROWS, app_block()->rows);
    set_int(G_BLKTRKS, block_width(app_block()));
    set_str(G_BLKNAME, app_block()->name);
    set_int(G_SEQBLK, s->seq[app.cur_seq]);
    set_str(G_INSNAME, in->name);
    set_int(G_OCT, app.octave);
    set_int(G_STEP, app.step);
    if (gad[G_EDIT]) GT_SetGadgetAttrs(gad[G_EDIT], w->win, NULL, GTCB_Checked, app.edit_mode, TAG_END);
    if (gad[G_FILTER]) GT_SetGadgetAttrs(gad[G_FILTER], w->win, NULL, GTCB_Checked, app_filter_get(), TAG_END);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void file_load(void)
{
    char path[512];
    strcpy(path, app.filename);
    if (app.modified && !req_confirm("IlaMED", "Song modified. Discard changes?")) return;
    if (req_file("Load song (IlaMED, MOD, MED, VGM, SPC, SID)", path, sizeof(path), "#?", FALSE, app.prefs.song_dir))
        app_load_song(path);
}

static void file_save(BOOL as)
{
    char path[512];
    strcpy(path, app.filename);
    if (as || !path[0] || !strstr(path, ".ilmd")) {
        if (!path[0]) sprintf(path, "%s.ilmd", app.song->name);
        if (!req_file("Save song as", path, sizeof(path), "#?.ilmd", TRUE, app.prefs.song_dir)) return;
        if (!strstr(path, ".ilmd") && strlen(path) < sizeof(path) - 6) strcat(path, ".ilmd");
    }
    app_save_song(path);
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    Song *s = app.song;
    struct Gadget *g = (struct Gadget *)m->IAddress;
    if (m->Class == IDCMP_NEWSIZE) { winmgr_rebuild(w); update(w); return; }
    if (m->Class == IDCMP_RAWKEY) { app_handle_key(m); return; }
    if (m->Class != IDCMP_GADGETUP) return;
    switch (g->GadgetID) {
    case G_PLAYSONG: app_play(PLAY_SONG); break;
    case G_PLAYBLOCK: app_play(PLAY_BLOCK); break;
    case G_CONT: app_continue(); break;
    case G_CONTBLOCK: app_continue_block(); break;
    case G_STOP: app_stop(); break;
    case G_EDIT: app.edit_mode = (g->Flags & GFLG_SELECTED) != 0; break;
    case G_FILTER:
        app_filter_user((g->Flags & GFLG_SELECTED) != 0);
        app_status("Amiga audio filter %s", app_filter_get() ? "on" : "off");
        break;
    case G_OCT: app.octave = clampi(get_int(G_OCT), 1, 8); break;
    case G_STEP: app.step = clampi(get_int(G_STEP), 0, 64); break;
    case G_SONGNAME: strncpy(s->name, get_str(G_SONGNAME), 63); app_set_modified(TRUE); app_title_update(); break;
    case G_TRACKS:
        app_lock(); song_set_tracks(s, clampi(get_int(G_TRACKS), 1, MAX_TRACKS)); app_unlock();
        if (app.cur_track >= s->tracks) app.cur_track = s->tracks - 1;
        app_set_modified(TRUE);
        winmgr_update_all();            /* mixer pages, editor width */
        break;
    case G_BPM: app_lock(); s->bpm = clampi(get_int(G_BPM), BPM_MIN, BPM_MAX); s->bpm_frac = 0; app.player.bpm = s->bpm; app.player.bpm_frac = 0; app_unlock(); app_set_modified(TRUE); break;
    case G_TPL: app_lock(); s->tpl = clampi(get_int(G_TPL), 1, 32); app.player.tpl = s->tpl; app_unlock(); app_set_modified(TRUE); break;
    case G_LPB: s->lpb = clampi(get_int(G_LPB), 1, 32); app_set_modified(TRUE); break;
    case G_BLKPREV: if (app.cur_block > 0) { app.cur_block--; app.cur_row = 0; } break;
    case G_BLKNEXT: if (app.cur_block < s->num_blocks - 1) { app.cur_block++; app.cur_row = 0; } break;
    case G_BLKNEW: {
        int n;
        app_lock(); n = song_add_block(s, app_block()->rows); app_unlock();
        if (n >= 0) { app.cur_block = n; app.cur_row = 0; app_set_modified(TRUE); }
        else app_status("Cannot add more blocks");
        break;
    }
    case G_BLKDEL:
        if (s->num_blocks > 1 && req_confirm("IlaMED", "Delete block %d?", app.cur_block)) {
            app_stop();
            app_lock(); song_delete_block(s, app.cur_block); app_unlock();
            if (app.cur_block >= s->num_blocks) app.cur_block = s->num_blocks - 1;
            app.cur_row = 0;
            app_set_modified(TRUE);
        }
        break;
    case G_BLKROWS: {
        int rows = clampi(get_int(G_BLKROWS), 1, MAX_ROWS);
        app_lock(); block_resize(app_block(), rows); app_unlock();
        if (app.cur_row >= rows) app.cur_row = rows - 1;
        app_set_modified(TRUE);
        break;
    }
    case G_BLKTRKS: {       /* the block's own tracks (1 to the song's) */
        int n = clampi(get_int(G_BLKTRKS), 1, s->tracks);
        app_lock(); block_set_width(app_block(), n); app_unlock();
        if (app.cur_track >= block_width(app_block())) app.cur_track = block_width(app_block()) - 1;
        app_set_modified(TRUE);
        break;
    }
    case G_BLKNAME: strncpy(app_block()->name, get_str(G_BLKNAME), 31); app_set_modified(TRUE); break;
    case G_SEQPREV: if (app.cur_seq > 0) app.cur_seq--; app.cur_block = s->seq[app.cur_seq]; app.cur_row = 0; break;
    case G_SEQNEXT: if (app.cur_seq < s->seq_len - 1) app.cur_seq++; app.cur_block = s->seq[app.cur_seq]; app.cur_row = 0; break;
    case G_SEQBLK:
        s->seq[app.cur_seq] = (uint16_t)clampi(get_int(G_SEQBLK), 0, s->num_blocks - 1);
        app.cur_block = s->seq[app.cur_seq];
        app_set_modified(TRUE);
        break;
    case G_SEQINS:
        if (s->seq_len < MAX_SEQ) {
            int i;
            app_lock();
            for (i = s->seq_len; i > app.cur_seq + 1; i--) s->seq[i] = s->seq[i - 1];
            s->seq[app.cur_seq + 1] = (uint16_t)app.cur_block;
            s->seq_len++;
            app_unlock();
            app.cur_seq++;
            app_set_modified(TRUE);
        }
        break;
    case G_SEQDEL:
        if (s->seq_len > 1) {
            int i;
            app_lock();
            for (i = app.cur_seq; i < s->seq_len - 1; i++) s->seq[i] = s->seq[i + 1];
            s->seq_len--;
            app_unlock();
            if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
            app_set_modified(TRUE);
        }
        break;
    case G_INSPREV: if (app.cur_instr > 1) app.cur_instr--; break;
    case G_INSNEXT: if (app.cur_instr < MAX_INSTR) app.cur_instr++; break;
    case G_INSNAME: strncpy(s->instr[app.cur_instr].name, get_str(G_INSNAME), 39); app_set_modified(TRUE); break;
    case G_INSWIN: winmgr_open(&win_instr); break;
    case G_LABWIN: winmgr_open(&win_chiplab); break;
    case G_VGMWIN: winmgr_open(&win_vgm); break;
    case G_LOAD: file_load(); break;
    case G_SAVE: file_save(FALSE); break;
    case G_SAVEAS: file_save(TRUE); break;
    case G_EXPORT: export_mod_dialog(); break;
    case G_TRKWIN: winmgr_open(&win_tracker); break;
    }
    (void)w;
    winmgr_update_all();
}

IlaWin win_main = {
    "main", "IlaMED " ILA_VERSION_STR,
    0, 12, 640, 178, 640, 178, TRUE,     /* every IlaMED window can be resized */
    0,
    create, NULL, NULL, handle, update,
    NULL, NULL, NULL, NULL
};
