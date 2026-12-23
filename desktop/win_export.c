/*
 * IlaMED desktop - Export ProTracker MOD window: format (M.K. 4 channels
 * with track mapping, multichannel 6CHN..32CH, or one row per tick), dither, and the notes
 * of the last export (every lossy conversion).
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "fmt_medexp.h"
#include "fmt_mod.h"
#include <stdio.h>
#include <string.h>

static int fmt = -1;                 /* a ModExpFormat; -1 = choose from the track count */
static int map[4] = { 1, 2, 3, 4 };  /* 1-based tracks, 0 = silent */
static int dither = 1;
static ModWarnings last_w;
static char last_msg[1100];
static int notes_sel = -1, notes_scroll;

void export_get_opts(ModExportOpts *o)
{
    int i;
    modexp_default_opts(o, app.song);
    if (fmt >= 0) o->format = (ModExpFormat)fmt;
    for (i = 0; i < 4; i++) o->track_map[i] = map[i] > 0 && map[i] <= app.song->tracks ? map[i] - 1 : -1;
    o->dither = dither;
}

void export_use_tick(void) { fmt = MODEXP_TICK; }

void export_set_result(const char *msg, const ModWarnings *w)
{
    snprintf(last_msg, sizeof(last_msg), "%s", msg);
    if (w) last_w = *w; else last_w.count = 0;
    notes_sel = -1; notes_scroll = 0;
}

static void note_label(int i, char *buf, int n) { snprintf(buf, (size_t)n, "%s", last_w.msg[i]); }

static void export_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    ModExportOpts o;
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x = r.x + 6, y = r.y + 6, i;
    char buf[160];
    (void)w;
    if (fmt < 0) fmt = s->tracks <= 4 ? MODEXP_MK4 : MODEXP_8CHN;
    if (fmt == MODEXP_TICK && s->tracks > 4) fmt = MODEXP_8CHN;
    ui_text(x, y + 3, PEN_BLACK, -1, "Format");
    {
        Rect b = { x + 8 * fw, y, 16 * fw, bh };
        int now = fmt;
        if (ui_toggle(b, "M.K. 4 channels", now == MODEXP_MK4) && now != MODEXP_MK4) fmt = MODEXP_MK4;
        b.x += b.w + gap;
        if (ui_toggle(b, "Multichannel", now == MODEXP_8CHN) && now != MODEXP_8CHN) fmt = MODEXP_8CHN;
        b.x += b.w + gap; b.w = 18 * fw;
        if (s->tracks <= 4 && ui_toggle(b, "One row per tick", now == MODEXP_TICK) && now != MODEXP_TICK) fmt = MODEXP_TICK;
    }
    y += bh + gap;
    export_get_opts(&o);
    if (o.format == MODEXP_MK4) {
        ui_text(x, y + 3, PEN_BLACK, -1, "Loads in every ProTracker. Track in each channel (0 = silent):");
        y += bh;
        for (i = 0; i < 4; i++) {
            char l[8];
            snprintf(l, sizeof(l), "Ch%d", i + 1);
            ui_spin(x + i * 20 * fw, y, l, 4, &map[i], 0, s->tracks, NULL);
        }
        y += bh + gap;
        {
            Rect b = { x, y, 12 * fw, bh };
            if (ui_button(b, "Tracks 1-4")) for (i = 0; i < 4; i++) map[i] = i + 1 <= s->tracks ? i + 1 : 0;
            b.x += b.w + gap; b.w = 13 * fw;
            if (ui_button(b, "From cursor")) {
                int f = app.cur_track;
                if (f > s->tracks - 4) f = s->tracks - 4;
                if (f < 0) f = 0;
                for (i = 0; i < 4; i++) map[i] = f + i + 1 <= s->tracks ? f + i + 1 : 0;
            }
        }
    } else if (o.format == MODEXP_TICK) {
        ui_text(x, y + 3, PEN_BLACK, -1, "M.K. that keeps every sound and volume of a compact module: for listening and games.");
        y += bh;
        ui_text(x, y + 3, PEN_BLACK, -1, "Rows go by fast (speed 1), bigger file, about 2 minutes at most, no slides of pitch.");
    } else {
        snprintf(buf, sizeof(buf), "%s: %d channels. Loads in OctaMED, FastTracker, OpenMPT, not in ProTracker.",
                 modexp_tag(s, &o), modexp_channels(s, &o));
        ui_text(x, y + 3, PEN_BLACK, -1, buf);
        if (s->tracks > MODEXP_MAX_CH) {
            y += bh;
            snprintf(buf, sizeof(buf), "Tracks %d-%d are dropped (MOD maximum: %d).", MODEXP_MAX_CH + 1, s->tracks, MODEXP_MAX_CH);
            ui_text(x, y + 3, PEN_RED, -1, buf);
        }
    }
    y += bh + gap;
    {
        Rect b = { x, y, 22 * fw, bh };
        dither = ui_toggle(b, "Dither 16 -> 8 bit", dither);
        b.x += b.w + gap * 3; b.w = 12 * fw;
        if (ui_button(b, "Export...")) app_request_export();
    }
    y += bh + gap;
    {   /* OctaMED modules: every song of the project, MMD3 (SoundStudio), MMD2 (OctaMED 5) or MMD1 (OctaMED 4) */
        Rect b = { x, y, 18 * fw, bh };
        ui_text(x, y + 3, PEN_BLACK, -1, "OctaMED module:");
        b.x = x + 16 * fw; b.w = 9 * fw;
        static int hw8;
        int f = hw8 ? MEDEXP_HW8 : 0;
        if (ui_button(b, "MMD3...")) app_request_export_med(3 | f);
        b.x += b.w + gap; if (ui_button(b, "MMD2...")) app_request_export_med(2 | f);
        b.x += b.w + gap; if (ui_button(b, "MMD1...")) app_request_export_med(1 | f);
        y += bh + gap;
        b.x = x + 16 * fw; b.y = y; b.w = 40 * fw;
        hw8 = ui_toggle(b, "5-8 hw tracks: 8 channels, not Mix", hw8);   /* Mix: exact tempo; 8 channels: Paula, ten tempos */
    }
    y += bh + gap;
    {   /* ILBK: the file the game player reads (player/), every song of the project */
        Rect b = { x + 16 * fw, y, 9 * fw, bh };
        ui_text(x, y + 3, PEN_BLACK, -1, "Game player:");
        if (ui_button(b, "ILBK...")) app_request_export_ilb();
        ui_text(b.x + b.w + gap * 2, y + 3, PEN_BLACK, -1, "every song of the project, without the muted tracks");
    }
    y += bh + gap;
    {   /* .ilastream: the current song already mixed into two channels, played from memory or from the disk (player/ils.c) */
        static int bits4 = 1;
        Rect b = { x + 16 * fw, y, 9 * fw, bh };
        ui_text(x, y + 3, PEN_BLACK, -1, "Game stream:");
        if (ui_button(b, "Stream...")) app_request_export_stream(bits4);
        b.x += b.w + gap * 2; b.w = 30 * fw;
        bits4 = ui_toggle(b, "Compressed (4 bits)", bits4);
    }
    y += bh + gap;
    {   /* the current song as the editor plays it, once */
        Rect b = { x + 16 * fw, y, 9 * fw, bh };
        ui_text(x, y + 3, PEN_BLACK, -1, "Audio:");
        if (ui_button(b, "WAV...")) app_request_export_wav();
        ui_text(b.x + b.w + gap * 2, y + 3, PEN_BLACK, -1, "the current song, 16 bits at 44100 Hz");
    }
    y += bh + gap * 2;
    if (last_msg[0]) {
        ui_text(x, y, PEN_BLACK, -1, last_msg);
        y += fh + 4;
        if (last_w.count) {
            ui_text(x, y, PEN_BLACK, -1, "Conversion notes:");
            y += fh + 4;
            if (r.y + r.h - 6 - y > fh)
                ui_list((Rect){ x, y, r.w - 12, r.y + r.h - 6 - y }, last_w.count, &notes_sel, &notes_scroll, note_label);
        }
    }
}

DWin win_export = { "export", "Export MOD, OctaMED, ILBK, stream, WAV", 0, 0, 0, 0, 16, 14, 90, 24, 60, 14, 0, 1, export_draw, NULL, NULL, NULL };
