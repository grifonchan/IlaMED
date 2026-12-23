/*
 * IlaMED - ProTracker export: format choice (M.K. 4ch with track mapping,
 * multichannel 6CHN..32CH, or one row per tick), then a report of every lossy conversion.
 * Implemented with requesters to keep it modal and simple.
 * License: GPL-2.0-or-later
 */
#include "../ila_amiga.h"
#include "fmt_mod.h"
#include "fmt_medexp.h"
#include "fmt_bake.h"
#include "fmt_stream.h"
#include <stdlib.h>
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
               s->tracks <= 4 ? "M.K. 4 channels|Multichannel|One row per tick|Cancel" : "M.K. 4 channels|Multichannel|Cancel",
               "Choose the MOD flavour.\n\n"
               "M.K.: loads in every ProTracker; with more than\n"
               "4 tracks you choose which 4 tracks to keep.\n"
               "Multichannel (6CHN, 8CHN ... 32CH): keeps up to\n"
               "32 tracks, loads in OctaMED, FastTracker, OpenMPT,\n"
               "but not in ProTracker.\n"
               "One row per tick (4 tracks or fewer): an M.K. that\n"
               "keeps every sound and volume of a compact module.\n"
               "For listening and games: the rows go by fast, the\n"
               "file is bigger, about 2 minutes at most.");
    if (r == 0) return;
    o.format = r == 1 ? MODEXP_MK4 : r == 2 ? MODEXP_8CHN : MODEXP_TICK;
    if (s->tracks <= 4) {
        char q[200];
        int n;
        app_stop();
        app_lock();
        n = modexp_lost(s, &o, q, sizeof(q));
        app_unlock();
        if (n) {
            r = choose("Export ProTracker MOD", "One row per tick|Leave them out|Cancel", q);
            if (r == 0) return;
            if (r == 1) o.format = MODEXP_TICK;
        }
    }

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

/* An OctaMED module (MMD3 SoundStudio, MMD2 OctaMED 5, MMD1 OctaMED 4): every song of the project, one module each */
void export_med_dialog(void)
{
    static MedExportReport rep;
    static char text[2048], err[96];
    char path[256];
    Song *s = app.song;
    LONG r;
    int ver, ok;
    r = choose("Export OctaMED module",
               "MMD3|MMD2|MMD1|Cancel",
               "MMD3: OctaMED SoundStudio (Mix mode, 64 tracks,\n"
               "pan, echo). MMD2: OctaMED 5. MMD1: OctaMED 4\n"
               "(hardware mode, no echo or pan).\n"
               "Every song of the project becomes a module.");
    if (r == 0) return;
    ver = r == 1 ? 3 : r == 2 ? 2 : 1;
    if (ver >= 2 && med_export_has_hw58(s)) {
        r = choose("Export OctaMED module", "Mix|Hardware 8 channels|Cancel",
               "Some songs are in hardware mode with 5-8 tracks.\n"
               "Mix: exact tempo (slides on the frequency, mixed\n"
               "in software). Hardware 8 channels: Paula sound,\n"
               "but only ten tempos (98-178 BPM).");
        if (r == 0) return;
        if (r == 2) ver |= MEDEXP_HW8;
    }
    snprintf(path, sizeof(path), "%s.med", s->name[0] ? s->name : "song");
    if (!req_file("Export OctaMED module as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) return;
    app_stop();
    app_lock();
    ok = med_export(s, ver, path, &rep, err, sizeof err);
    app_unlock();
    if (!ok) snprintf(text, sizeof text, "Export failed: %s", err);
    else { snprintf(text, sizeof text, "Exported to %s\n\n", path); med_export_report_text(&rep, text + strlen(text), (int)sizeof text - (int)strlen(text)); }
    req_message("Export OctaMED module", "%s", text);
    app_status(ok ? "OctaMED module exported" : "OctaMED export failed");
}

/* ILBK, the file the game player (player/) reads: every song of the project */
void export_ilb_dialog(void)
{
    static char rep[1200], text[1600];
    char path[256];
    const char *c;
    char *o = text, *space = NULL;
    Song *s = app.song;
    int ok, col = 0;
    snprintf(path, sizeof(path), "%s.ilb", s->name[0] ? s->name : "song");
    if (!req_file("Export ILBK for games as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) return;
    app_stop();
    app_lock();
    bake_set_a500_rate(0);
    ok = bake_save(s, path, rep, sizeof rep);
    app_unlock();
    for (c = rep; *c && o < text + sizeof text - 1; c++) {         /* lines of 60 at most: a requester does not wrap */
        *o = *c;
        if (*c == '\n') { col = 0; space = NULL; }
        else { if (*c == ' ') space = o; if (++col > 60 && space) { *space = '\n'; col = (int)(o - space); space = NULL; } }
        o++;
    }
    *o = 0;
    choose("Export ILBK for games", "OK", text);
    app_status(ok ? "ILBK exported" : "ILBK export failed");
}

/* .ilastream: the current song already mixed into two channels, for the game player player/ils.c */
void export_stream_dialog(int bits4)
{
    static char text[1000];
    char path[256], err[160] = "";
    Song *s = app.song;
    uint8_t *d = NULL;
    uint32_t size = 0;
    StreamReport rep;
    int ok;
    snprintf(path, sizeof(path), "%s.ilastream", s->name[0] ? s->name : "song");
    if (!req_file(bits4 ? "Export stream (4 bits) as" : "Export stream (8 bits) as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) return;
    app_stop();
    app_status("Rendering the stream...");
    app_lock();
    ok = stream_from_song(s, bits4, &d, &size, &rep, err, sizeof err);
    app_unlock();
    if (ok && !ila_save_file(path, d, size)) { ok = 0; snprintf(err, sizeof err, "cannot write %s", path); }
    free(d);
    if (ok) { snprintf(text, sizeof text, "Exported to %s\n\n", path); stream_report_text(&rep, text + strlen(text), (int)(sizeof text - strlen(text))); }
    else snprintf(text, sizeof text, "Export failed: %s", err);
    choose("Export stream for games", "OK", text);
    app_status(ok ? "Stream exported" : "Stream export failed");
}

/* the current song as the editor plays it, once, as a 16-bit WAV at 44100 Hz */
void export_wav_dialog(void)
{
    static char text[600];
    char path[256], err[160] = "", note[200] = "";
    Song *s = app.song;
    uint8_t *d = NULL;
    uint32_t size = 0;
    int ok;
    snprintf(path, sizeof(path), "%s.wav", s->name[0] ? s->name : "song");
    if (!req_file("Export WAV as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) return;
    app_stop();
    app_status("Rendering the WAV...");
    app_lock();
    ok = wav_from_song(s, &d, &size, note, sizeof note, err, sizeof err);
    app_unlock();
    if (ok && !ila_save_file(path, d, size)) { ok = 0; snprintf(err, sizeof err, "cannot write %s", path); }
    free(d);
    if (ok) {
        unsigned long t = ((size - 44) / 4 + 2205) / 4410;     /* tenths of a second, rounded (no %f here) */
        snprintf(text, sizeof text, "Exported to %s\n\n%lu.%lu s, 16 bits stereo at 44100 Hz\n%s", path, t / 10, t % 10, note);
    }
    else snprintf(text, sizeof text, "Export failed: %s", err);
    choose("Export WAV", "OK", text);
    app_status(ok ? "WAV exported" : "WAV export failed");
}

/* Export > Speech: a WAV (a voice) made a mono .ilastream for the free channels of the game player (player/README.md) */
void export_speech_dialog(void)
{
    static char text[800], in[256], out[256];
    int bits, ok, n;
    if (!req_file("Speech: the WAV to convert", in, sizeof(in), NULL, FALSE, app.prefs.song_dir)) return;
    bits = req_choice("Speech stream", "4 bits|8 bits|Cancel", "4 bits takes about half the disk and memory of 8 bits.");
    if (bits != 1 && bits != 2) return;
    snprintf(out, sizeof(out), "%s", in);
    n = (int)strlen(out);
    if (n > 4 && out[n - 4] == '.' && (out[n - 3] | 32) == 'w' && (out[n - 2] | 32) == 'a' && (out[n - 1] | 32) == 'v') out[n - 4] = 0;
    strncat(out, ".ilastream", sizeof(out) - strlen(out) - 1);
    if (!req_file("Save the speech stream as", out, sizeof(out), NULL, TRUE, app.prefs.song_dir)) return;
    app_status("Making the speech stream...");
    n = snprintf(text, sizeof text, "Exported to %s\n\n", out);
    ok = stream_speech_file(in, out, bits == 1, 0, 0, text + n, (int)sizeof text - n);
    choose("Speech stream for games", "OK", ok ? text : text + n);
    app_status(ok ? "Speech stream exported" : "Speech stream not made");
}
