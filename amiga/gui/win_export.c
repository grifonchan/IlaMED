/*
 * IlaMED - ProTracker export: format choice (M.K. 4ch with track mapping,
 * or 8CHN), then a report of every lossy conversion.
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
               "M.K. 4 channels|8CHN 8 channels|Cancel",
               "Choose the MOD flavour.\n\n"
               "M.K.: loads in every ProTracker; with more than\n"
               "4 tracks you choose which 4 tracks to keep.\n"
               "8CHN: keeps all 8 tracks, loads in OctaMED,\n"
               "FastTracker, OpenMPT, but not in ProTracker.");
    if (r == 0) return;
    o.format = r == 1 ? MODEXP_MK4 : MODEXP_8CHN;

    if (o.format == MODEXP_MK4 && s->tracks > 4) {
        /* pick tracks: first 4, last 4, or the current track group */
        LONG t = choose("Export ProTracker MOD", "Tracks 1-4|Tracks 5-8|Cancel",
                        "The song has more than 4 tracks.\nWhich tracks go into the 4 MOD channels?");
        if (t == 0) return;
        for (i = 0; i < 4; i++) o.track_map[i] = (t == 1 ? i : 4 + i) < s->tracks ? (t == 1 ? i : 4 + i) : -1;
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
