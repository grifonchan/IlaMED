/*
 * IlaMED - ProTracker export: format choice (M.K. 4ch with track mapping,
 * or multichannel 6CHN..32CH), then a report of every lossy conversion.
 * Implemented with requesters to keep it modal and simple.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "fmt_mod.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <string.h>

static LONG choose(const char *title, const char *gadgets, const char *body)
{
    struct EasyStruct es;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)title;
    es.es_TextFormat = (UBYTE *)"%s";
    es.es_GadgetFormat = (UBYTE *)gadgets;
    return EasyRequest(win_main.win, &es, NULL, (ULONG)body);
}

void export_mod_dialog(void)
{
    Song *s = app.song;
    ModExportOpts o;
    ModWarnings w;
    char path[512], body[1400];
    LONG r;
    int i, ok;

    modexp_default_opts(&o, s);
    r = choose("Export ProTracker MOD",
               "M.K. 4 channels|Multichannel|Cancel",
               "Choose the MOD flavour.\n\n"
               "M.K.: loads in every ProTracker; with more than\n"
               "4 tracks you choose which 4 tracks to keep.\n"
               "Multichannel (6CHN, 8CHN ... 32CH): keeps up to\n"
               "32 tracks, loads in OctaMED, FastTracker, OpenMPT,\n"
               "but not in ProTracker.");
    if (r == 0) return;
    o.format = r == 1 ? MODEXP_MK4 : MODEXP_8CHN;

    if (o.format == MODEXP_MK4 && s->tracks > 4) {
        /* pick tracks: first 4, last 4, or the current track group */
        int first = app.cur_track;
        LONG t;
        if (first > s->tracks - 4) first = s->tracks - 4;
        if (first < 0) first = 0;
        char q[160];
        snprintf(q, sizeof(q), "The song has %d tracks.\nWhich tracks go into the 4 MOD channels?\n"
                 "From cursor: tracks %d-%d.", s->tracks, first + 1, first + 4);
        t = choose("Export ProTracker MOD", "Tracks 1-4|From cursor|Cancel", q);
        if (t == 0) return;
        if (t == 1) first = 0;
        for (i = 0; i < 4; i++) o.track_map[i] = first + i < s->tracks ? first + i : -1;
    }

    snprintf(path, sizeof(path), "mod.%s", s->name);
    if (!req_file("Export MOD as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) return;

    app_stop();
    app_lock();
    ok = mod_export(s, &o, path, &w);
    app_unlock();
    if (!ok) {
        snprintf(body, sizeof(body), "Export failed.\n");
    } else {
        snprintf(body, sizeof(body), "Exported to %s\n", path);
    }
    if (w.count) {
        strcat(body, "\nConversion notes:\n");
        for (i = 0; i < w.count && strlen(body) < sizeof(body) - 100; i++) {
            strcat(body, " - ");
            strcat(body, w.msg[i]);
            strcat(body, "\n");
        }
    }
    req_message("Export ProTracker MOD", "%s", body);
    app_status(ok ? "MOD exported" : "MOD export failed");
}
