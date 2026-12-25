/*
 * IlaMED - AmigaOS 3.x front end: startup, menus, event loop.
 *
 * Shell arguments (all optional):
 *   IlaMED [song] [SNAPSHOT=file.ppm] [QUIT] [ASKMODE]
 *     SNAPSHOT  write a PPM screenshot of the screen once the GUI is up
 *     QUIT      quit right after start-up (used by automated tests)
 *     ASKMODE   show the screen mode requester
 *     SWITCHTEST  (tests) with PLAYSTOP: switch AHI/Paula and play again, twice, logging each result
 *     PLAYSTOP=n  (tests) play the song for n seconds, then stop it as the Stop button does
 *
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include "vgm/vgmplay.h"
#include "vgm/vgm2song.h"
#include "fmt_ilamed.h"
#include "fmt_mod.h"
#include "fmt_med.h"
#include "spc/spc.h"
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/keymap.h>
#include <proto/utility.h>
#include <exec/memory.h>
#include <dos/dosextens.h>
#include <graphics/modeid.h>
#include <hardware/cia.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase *GfxBase = NULL;
struct Library *LayersBase = NULL;           /* win_tracker.c: what is in front of the block editor */
struct Library *GadToolsBase = NULL, *AslBase = NULL, *KeymapBase = NULL, *UtilityBase = NULL, *DiskfontBase = NULL;

App app;

static const char version[] = "$VER: IlaMED " ILA_VERSION_AMIGA " (25.12.2026)";

static const char *log_path;
static struct SignalSemaphore log_sem;

/* main task only: libnix (vsnprintf, stdio, malloc) is NOT safe to call from the audio processes */
int ila_log_enabled(void) { return log_path != NULL; }

void ila_log(const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    BPTR fh;
    int n;
    if (!log_path) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\n';
    ObtainSemaphore(&log_sem);
    fh = Open((CONST_STRPTR)log_path, MODE_READWRITE);
    if (fh) {
        Seek(fh, 0, OFFSET_END);
        Write(fh, buf, n);
        Close(fh);
    }
    ReleaseSemaphore(&log_sem);
}

/* ------------------------------------------------------------------ */
void app_lock(void) { ObtainSemaphore(&app.lock); }
void app_unlock(void) { ReleaseSemaphore(&app.lock); }

void app_status(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(app.status, sizeof(app.status), fmt, ap);
    va_end(ap);
    ila_log("status: %s", app.status);
    if (win_main.win && win_main.update) win_main.update(&win_main);
}

void app_title_update(void)
{
    static char title[128];
    snprintf(title, sizeof(title), "IlaMED %s - %s%s", ILA_VERSION_STR, app.song->name, app.modified ? " *" : "");
    if (win_main.win) SetWindowTitles(win_main.win, (UBYTE *)~0, (UBYTE *)title);
}

void app_set_modified(BOOL m)
{
    if (app.modified != m) { app.modified = m; app_title_update(); }
}

static void freeze_chip_instruments(void)
{
    int i;
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *in = &app.song->instr[i];
        if (in->type == INST_CHIP && (in->chip_dirty || !in->smp.data)) instr_render_chip(in, app.mix.rate, 1);
    }
}

static void song_filter_back(void);
void app_play(PlayMode mode)
{
    freeze_chip_instruments();
    app_lock();
    song_filter_back();
    if (mode == PLAY_SONG) player_start(&app.player, PLAY_SONG, 0, 0, 0);   /* always from the start; Cont resumes */
    else player_start(&app.player, PLAY_BLOCK, 0, app.cur_block, 0);
    app_unlock();
    app_status(mode == PLAY_SONG ? "Playing song" : "Playing block");
}

/* from where Stop left off, keeping the tempo; from the cursor if nothing was stopped */
void app_continue(void)
{
    if (app.player.mode != PLAY_STOP) return;
    freeze_chip_instruments();
    app_lock();
    if (!player_continue(&app.player)) player_start(&app.player, PLAY_SONG, app.cur_seq, 0, app.cur_row);
    app_unlock();
    app_status("Continuing");
}

/* the current block in a loop, from the cursor's row (OctaMED's Cont Block) */
void app_continue_block(void)
{
    freeze_chip_instruments();
    app_lock();
    song_filter_back();
    player_start(&app.player, PLAY_BLOCK, 0, app.cur_block, app.cur_row);
    app_unlock();
    app_status("Playing block from row %d", app.cur_row);
}

/* The other audio output at once (prefs.audio_paula): playing stops, the output and the mixer start again (the rate is
 * not the same), the song's mixer settings and the filter are given back. */
void app_audio_switch(void)
{
    Song *const s = app.song;
    app_stop();
    audio_stop();
    midi_shutdown();
    app_lock();
    mixer_free(&app.mix);
    mixer_init(&app.mix, app.prefs.mix_rate, app.prefs.buffer_frames);     /* Paula's start sets its own rate */
    if (app.mix.interp == MIX_INTERP_SINC || app.prefs.mix_interp != MIX_INTERP_SINC) app.mix.interp = app.prefs.mix_interp;
    player_init(&app.player, s, &app.mix);
    app_unlock();
    plugins_attach();
    midi_init();
    if (!audio_start()) app_status("No audio device (AHI or Paula) available");
    else app_status("Audio: %s", app.audio_name);
    app_lock();
    app.mix.master = s->master_vol;
    app.mix.gain = s->mix_gain ? s->mix_gain : 100;
    mixer_set_echo_levels(&app.mix, s->echo_level, s->echo_fb, s->echo_fir);
    mixer_set_echo(&app.mix, s->echo_type, s->echo_depth, s->echo_ms);
    mixer_set_med_sep(&app.mix, s->med_sep);
    app_unlock();
    if (app.prefs.audio_filter >= 0) app_filter_set(app.prefs.audio_filter);
    winmgr_update_all();
}

void app_stop(void)
{
    app_lock();
    player_stop(&app.player);        /* MIDI messages not sent yet: dropped (their note offs sent) */
    player_jam_silence(&app.player);     /* the notes of the keys and the audition too: an edit after Stop may free their sample */
    song_filter_back();
    app_unlock();
    midi_stop_notes();
    app_status("Stopped");
    winmgr_update_all();
}

static void reset_editor(void)
{
    app.cur_block = app.cur_seq = app.cur_row = app.cur_track = app.cur_col = 0;
    app.cur_instr = 1;
}

static void swap_song(Song *n)
{
    Song *old;
    app_lock();
    player_stop(&app.player);
    player_jam_silence(&app.player);     /* they may be playing a sample of the song freed below */
    song_filter_back();
    old = app.song;
    app.song = n;
    player_init(&app.player, app.song, &app.mix);
    plugins_attach();
    app_unlock();
    midi_sync(0);                    /* the MIDI clock no longer points into the old song */
    song_free(old);
    reset_editor();
}

void app_replace_song(Song *n)
{
    uint32_t len = 0;
    uint8_t *vgm = vgmed_serialise(&len);
    if (vgm) { free(n->vgm_data); n->vgm_data = vgm; n->vgm_size = len; }
    swap_song(n);
    vgmed_song_changed();
    app.filename[0] = 0;
    app_set_modified(TRUE);
    winmgr_update_all();
    app_title_update();
}

/* The project's songs: the other one is brought in, the player starts again on it, the cursor goes home. */
void app_select_song(int idx)
{
    app_lock();
    player_stop(&app.player);
    song_filter_back();
    if (!song_select(app.song, idx)) { app_unlock(); return; }
    player_init(&app.player, app.song, &app.mix);
    plugins_attach();
    app_unlock();
    midi_sync(0);
    reset_editor();
    app_status("Song %d of %d: %s", app.song->cur_song + 1, song_count(app.song), app.song->name);
    winmgr_update_all();
    app_title_update();
}

void app_add_song(void)
{
    int n = song_new_song(app.song);
    if (n < 0) { app_status("No room for another song (%d at most)", MAX_SONGS); return; }
    app_set_modified(TRUE);
    app_select_song(n);
}

void app_remove_song(void)
{
    app_lock();
    player_stop(&app.player);
    song_filter_back();
    if (!song_remove_song(app.song, app.song->cur_song)) { app_unlock(); app_status("The only song cannot be removed"); return; }
    player_init(&app.player, app.song, &app.mix);
    plugins_attach();
    app_unlock();
    midi_sync(0);
    reset_editor();
    app_set_modified(TRUE);
    app_status("Song removed: now song %d of %d", app.song->cur_song + 1, song_count(app.song));
    winmgr_update_all();
    app_title_update();
}

void app_new_song(void)
{
    Song *n = song_new();
    if (!n) return;
    swap_song(n);
    vgmed_song_changed();
    app.filename[0] = 0;
    app_set_modified(FALSE);
    app_status("New song");
    winmgr_update_all();
    app_title_update();
}

static const char *pending_report;   /* import report waiting for the GUI */

/* ---- several VGM files: one song each (core/vgm/v2s_batch.c) ---- */
typedef struct { int k, n; const char *name; } BatchProgress;
static void batch_progress(void *ud, int percent)
{
    const BatchProgress *b = (const BatchProgress *)ud;
    app_status("Converting %d of %d: %.60s  %d%%", b->k + 1, b->n, b->name, percent);
}

static int cmp_path(const void *a, const void *b)       /* AmigaDOS names: case does not count */
{
    const unsigned char *x = *(const unsigned char *const *)a, *y = *(const unsigned char *const *)b;
    for (;; x++, y++) {
        int cx = *x >= 'A' && *x <= 'Z' ? *x + 32 : *x, cy = *y >= 'A' && *y <= 'Z' ? *y + 32 : *y;
        if (cx != cy || !cx) return cx - cy;
    }
}

void app_import_vgm_files(char **paths, int n)
{
    static char report[1200];
    V2SOptions o;
    BatchProgress bp;
    int k, first = -1, done = 0, shared = 0, failed = 0, ninstr = 0, i;
    size_t len = 0;
    if (n <= 0) return;
    qsort(paths, (size_t)n, sizeof *paths, cmp_path);
    v2s_defaults(&o);
    {
        LONG c = req_choice("Import VGM files", "Faithful|Balanced|Compact|Cancel", "Conversion quality of the chip instruments:\n\nFaithful: all at the Sample Hz rate, one sample per octave.\nBalanced: each at the lowest rate that holds its sound\n(8000 to 22050 Hz), one sample per octave.\nCompact: the same up to 16000 Hz, one sample per two octaves.");
        if (c == 0) return;
        o.quality = (int)c - 1;
        o.keep_vgm = req_confirm("Import VGM files", "Keep a copy of the VGM files in the project?\n\nYes: the project is larger, but Resample\nalways finds them.\nNo: linked by their path (and found\nbeside the project).");
    }
    app_stop();
    vgmed_store_to_song();
    o.progress = batch_progress;
    o.progress_ud = &bp;
    report[0] = 0;
    for (k = 0; k < n; k++) {
        V2SReport r;
        char msg[300];
        int sh = 0, at;
        bp.k = k; bp.n = n; bp.name = (const char *)FilePart((STRPTR)paths[k]);
        app_lock();
        player_stop(&app.player);
    song_filter_back();
        {   /* keyboard notes too: a shared instrument may be rendered again (its sample freed) */
            int v;
            for (v = 0; v < 4; v++) mixer_stop(&app.mix, MIX_JAM + v);
        }
        at = v2s_add_file(app.song, paths[k], &o, &r, &sh, msg, sizeof msg);
        app_unlock();
        if (at < 0) {
            failed++;
            if (len < sizeof report - 1) len += (size_t)snprintf(report + len, sizeof report - len, "FAILED %.100s\n", msg);
            if (len >= sizeof report) len = sizeof report - 1;
            continue;
        }
        if (first < 0) first = at;
        done++;
        shared += sh;
    }
    for (i = 1; i <= MAX_INSTR; i++) ninstr += app.song->instr[i].type != INST_EMPTY || app.song->instr[i].smp.length;
    if (len < sizeof report - 1)
        snprintf(report + len, sizeof report - len,
                 "%d of %d files converted into songs\n(%d songs in the project).\n"
                 "%d instruments shared between songs,\n%d in the project.",
                 done, n, song_count(app.song), shared, ninstr);
    if (done) {
        app_set_modified(TRUE);
        app_select_song(first);
    }
    app_status("VGM import: %d songs added%s", done, failed ? ", some files failed" : "");
    req_message("Import VGM files", "%s", report);
}

/* the status line shows how far the SNES music has been played through */
static void spc_progress(void *ud, int percent)
{
    (void)ud;
    app_status("Converting SNES music... %d%%", percent);
}

BOOL app_load_song(const char *path)
{
    Song *n = song_new();
    uint32_t size;
    uint8_t *d;
    char err[128] = "";
    const char *med_txt = NULL;
    BOOL ok = FALSE;
    if (!n) return FALSE;
    d = ila_load_file(path, &size);
    if (d && ((size >= 4 && (!memcmp(d, "Vgm ", 4) || (d[0] == 0x1f && d[1] == 0x8b))) || vgm_is_sid(d, size))) {
        /* VGM / VGZ / SID music: open it in the VGM editor */
        BOOL r;
        song_free(n);
        r = vgmed_load_mem(d, size, (const char *)FilePart((STRPTR)path));
        if (r) vgmed_set_source(path, d, size);
        free(d);
        return r;
    }
    if (!d) strcpy(err, "Cannot read file");
    else if (ilmd_probe(d, size)) ok = ilmd_load_mem(n, d, size, err, sizeof(err));
    else if (mod_probe(d, size)) ok = mod_import_mem(n, d, size, err, sizeof(err));
    else if (spc_probe(d, size)) {
        static char spc_txt[256];
        app_status("Converting SNES music...");
        ok = spc_import_mem_progress(n, d, size, spc_txt, sizeof(spc_txt), spc_progress, NULL);
        if (ok) med_txt = spc_txt; else snprintf(err, sizeof(err), "%.120s", spc_txt);
    }
    else if (med_probe(d, size)) {
        static MedReport rep;
        static char txt[1024];
        ok = med_import_mem(n, d, size, &rep, err, sizeof(err));
        if (ok) { med_report_text(&rep, txt, sizeof(txt)); med_txt = txt; }
    }
    else strcpy(err, "Unknown file format");
    free(d);
    if (!ok) {
        song_free(n);
        req_message("IlaMED", "Cannot load %s\n%s", path, err);
        return FALSE;
    }
    swap_song(n);
    vgmed_song_changed();
    strncpy(app.filename, path, sizeof(app.filename) - 1);
    app_set_modified(FALSE);
    app_status("Loaded %s", FilePart((STRPTR)path));
    winmgr_update_all();
    app_title_update();
    if (med_txt) {
        /* loaded from the command line: the windows are not open yet, show it later */
        if (win_main.win) req_message("IlaMED - Import", "%s", med_txt);
        else pending_report = med_txt;
    }
    return TRUE;
}

BOOL app_save_song(const char *path)
{
    BOOL ok;
    vgmed_store_to_song();
    app_lock();
    ok = ilmd_save(app.song, path);
    app_unlock();
    if (!ok) { req_message("IlaMED", "Cannot save %s", path); return FALSE; }
    strncpy(app.filename, path, sizeof(app.filename) - 1);
    app_set_modified(FALSE);
    app_status("Saved %s", FilePart((STRPTR)path));
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Menus                                                               */
/* ------------------------------------------------------------------ */
enum {
    M_NEW = 1, M_VGM_BATCH, M_LOAD, M_SAVE, M_SAVEAS, M_EXPORT, M_EXPORT_MED, M_EXPORT_ILB, M_SCREEN, M_ABOUT, M_QUIT,
    M_WMAIN, M_WTRACKER, M_WINSTR, M_WCHIPLAB, M_WVGM, M_WSEQ, M_WMIXER, M_WSAMPLE, M_WSYNTH,
    M_EXTCOLS, M_PAULA, M_FONT, M_SAVEPREFS, M_SONG_NEXT, M_SONG_PREV, M_SONG_ADD, M_SONG_DEL,
    M_MIDI_IN, M_MIDI_VOL, M_MIDI_KEYUP, M_MIDI_THRU, M_MIDI_KILLCC, M_MIDI_RESET, M_MIDI_FULLRESET, M_WMIDI, M_EXPORT_STREAM, M_EXPORT_STREAM8, M_EXPORT_WAV, M_EXPORT_SPEECH,
    M_FIT_ONE, M_FIT_ALL, M_KEYSYNTH,
    M_MIDI_CH = 100,        /* + channel 0-16 */
    M_PLUGIN = 200          /* + index */
};

static struct NewMenu newmenu[] = {
    { NM_TITLE, (STRPTR)"Project", NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"New", (STRPTR)"N", 0, 0, (APTR)M_NEW },
    { NM_ITEM, (STRPTR)"Load...", (STRPTR)"O", 0, 0, (APTR)M_LOAD },
    { NM_ITEM, (STRPTR)"Save", (STRPTR)"S", 0, 0, (APTR)M_SAVE },
    { NM_ITEM, (STRPTR)"Save As...", (STRPTR)"A", 0, 0, (APTR)M_SAVEAS },
    { NM_ITEM, (STRPTR)"Export", NULL, 0, 0, NULL },
    { NM_SUB, (STRPTR)"WAV...", NULL, 0, 0, (APTR)M_EXPORT_WAV },
    { NM_SUB, (STRPTR)"Stream, 4 bits...", NULL, 0, 0, (APTR)M_EXPORT_STREAM },
    { NM_SUB, (STRPTR)"Stream, 8 bits...", NULL, 0, 0, (APTR)M_EXPORT_STREAM8 },
    { NM_SUB, (STRPTR)"Speech from a WAV...", NULL, 0, 0, (APTR)M_EXPORT_SPEECH },
    { NM_SUB, (STRPTR)"ProTracker MOD...", (STRPTR)"E", 0, 0, (APTR)M_EXPORT },
    { NM_SUB, (STRPTR)"OctaMED module...", NULL, 0, 0, (APTR)M_EXPORT_MED },
    { NM_SUB, (STRPTR)"ILBK for games...", NULL, 0, 0, (APTR)M_EXPORT_ILB },
    { NM_ITEM, (STRPTR)"Import VGM files as songs...", NULL, 0, 0, (APTR)M_VGM_BATCH },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Next song", NULL, 0, 0, (APTR)M_SONG_NEXT },
    { NM_ITEM, (STRPTR)"Previous song", NULL, 0, 0, (APTR)M_SONG_PREV },
    { NM_ITEM, (STRPTR)"Add a song", NULL, 0, 0, (APTR)M_SONG_ADD },
    { NM_ITEM, (STRPTR)"Remove this song", NULL, 0, 0, (APTR)M_SONG_DEL },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Screen mode...", NULL, 0, 0, (APTR)M_SCREEN },
    { NM_ITEM, (STRPTR)"About...", NULL, 0, 0, (APTR)M_ABOUT },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Quit", (STRPTR)"Q", 0, 0, (APTR)M_QUIT },
    { NM_TITLE, (STRPTR)"Windows", NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Main panel", (STRPTR)"1", 0, 0, (APTR)M_WMAIN },
    { NM_ITEM, (STRPTR)"Block editor", (STRPTR)"2", 0, 0, (APTR)M_WTRACKER },
    { NM_ITEM, (STRPTR)"Instruments", (STRPTR)"3", 0, 0, (APTR)M_WINSTR },
    { NM_ITEM, (STRPTR)"Chip Sample Lab", (STRPTR)"4", 0, 0, (APTR)M_WCHIPLAB },
    { NM_ITEM, (STRPTR)"VGM Editor", (STRPTR)"5", 0, 0, (APTR)M_WVGM },
    { NM_ITEM, (STRPTR)"Sequence & Blocks", (STRPTR)"6", 0, 0, (APTR)M_WSEQ },
    { NM_ITEM, (STRPTR)"Mixer", (STRPTR)"7", 0, 0, (APTR)M_WMIXER },
    { NM_ITEM, (STRPTR)"Sample Editor", (STRPTR)"8", 0, 0, (APTR)M_WSAMPLE },
    { NM_ITEM, (STRPTR)"Synth Editor", (STRPTR)"9", 0, 0, (APTR)M_WSYNTH },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Fit to screen", NULL, 0, 0, NULL },
    { NM_SUB, (STRPTR)"This window", NULL, 0, 0, (APTR)M_FIT_ONE },
    { NM_SUB, (STRPTR)"All windows", NULL, 0, 0, (APTR)M_FIT_ALL },
    { NM_TITLE, (STRPTR)"Settings", NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Show 2nd effect + volume columns", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_EXTCOLS },
    { NM_ITEM, (STRPTR)"Use Paula instead of AHI", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_PAULA },
    { NM_ITEM, (STRPTR)"Keys play like a synth", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_KEYSYNTH },
    { NM_ITEM, (STRPTR)"Screen font...", NULL, 0, 0, (APTR)M_FONT },
    { NM_ITEM, (STRPTR)"Save settings", NULL, 0, 0, (APTR)M_SAVEPREFS },
    { NM_TITLE, (STRPTR)"MIDI", NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Input Active", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_MIDI_IN },
    { NM_ITEM, (STRPTR)"Input Channel", NULL, 0, 0, NULL },
    { NM_SUB, (STRPTR)"All", NULL, CHECKIT, ~1L, (APTR)(M_MIDI_CH + 0) },
    { NM_SUB, (STRPTR)"1", NULL, CHECKIT, ~(1L << 1), (APTR)(M_MIDI_CH + 1) },
    { NM_SUB, (STRPTR)"2", NULL, CHECKIT, ~(1L << 2), (APTR)(M_MIDI_CH + 2) },
    { NM_SUB, (STRPTR)"3", NULL, CHECKIT, ~(1L << 3), (APTR)(M_MIDI_CH + 3) },
    { NM_SUB, (STRPTR)"4", NULL, CHECKIT, ~(1L << 4), (APTR)(M_MIDI_CH + 4) },
    { NM_SUB, (STRPTR)"5", NULL, CHECKIT, ~(1L << 5), (APTR)(M_MIDI_CH + 5) },
    { NM_SUB, (STRPTR)"6", NULL, CHECKIT, ~(1L << 6), (APTR)(M_MIDI_CH + 6) },
    { NM_SUB, (STRPTR)"7", NULL, CHECKIT, ~(1L << 7), (APTR)(M_MIDI_CH + 7) },
    { NM_SUB, (STRPTR)"8", NULL, CHECKIT, ~(1L << 8), (APTR)(M_MIDI_CH + 8) },
    { NM_SUB, (STRPTR)"9", NULL, CHECKIT, ~(1L << 9), (APTR)(M_MIDI_CH + 9) },
    { NM_SUB, (STRPTR)"10", NULL, CHECKIT, ~(1L << 10), (APTR)(M_MIDI_CH + 10) },
    { NM_SUB, (STRPTR)"11", NULL, CHECKIT, ~(1L << 11), (APTR)(M_MIDI_CH + 11) },
    { NM_SUB, (STRPTR)"12", NULL, CHECKIT, ~(1L << 12), (APTR)(M_MIDI_CH + 12) },
    { NM_SUB, (STRPTR)"13", NULL, CHECKIT, ~(1L << 13), (APTR)(M_MIDI_CH + 13) },
    { NM_SUB, (STRPTR)"14", NULL, CHECKIT, ~(1L << 14), (APTR)(M_MIDI_CH + 14) },
    { NM_SUB, (STRPTR)"15", NULL, CHECKIT, ~(1L << 15), (APTR)(M_MIDI_CH + 15) },
    { NM_SUB, (STRPTR)"16", NULL, CHECKIT, ~(1L << 16), (APTR)(M_MIDI_CH + 16) },
    { NM_ITEM, (STRPTR)"Read Volume", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_MIDI_VOL },
    { NM_ITEM, (STRPTR)"Read Key-Up's", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_MIDI_KEYUP },
    { NM_ITEM, (STRPTR)"Send Out Input", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_MIDI_THRU },
    { NM_ITEM, (STRPTR)"Note Killing: also $Bx 7B 00", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_MIDI_KILLCC },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, (STRPTR)"Reset Pitch/Presets", NULL, 0, 0, (APTR)M_MIDI_RESET },
    { NM_ITEM, (STRPTR)"Send MIDI Reset", NULL, 0, 0, (APTR)M_MIDI_FULLRESET },
    { NM_ITEM, (STRPTR)"Controllers & Messages...", (STRPTR)"0", 0, 0, (APTR)M_WMIDI },
    { NM_END, NULL, NULL, 0, 0, NULL }
};

/* The Amiga's low-pass filter is switched by the power LED bit of CIA-A (0 = LED
 * bright = filter on). It sits after Paula, whichever driver feeds it. */
#define CIAA_PRA (*(volatile UBYTE *)0xbfe001)

BOOL app_filter_get(void) { return (CIAA_PRA & CIAF_LED) == 0; }

void app_filter_set(BOOL on)
{
    Disable();
    if (on) CIAA_PRA &= (UBYTE)~CIAF_LED;
    else CIAA_PRA |= CIAF_LED;
    Enable();
}

/* 0FF8 / 0FF9 in the song: the real filter, for as long as it plays. What it was before comes back at Stop (the user's own
 * switch, prefs.audio_filter, is not touched) */
static volatile BYTE filter_before = -1;

static void song_filter(int on)
{
    if (filter_before < 0) filter_before = app_filter_get();
    app_filter_set(on ? TRUE : FALSE);
}

void app_filter_attach(void) { app.player.filter_out = song_filter; }

static void song_filter_back(void)
{
    if (filter_before >= 0) app_filter_set(filter_before);
    filter_before = -1;
}

/* the user's switch: it holds also when the song ends */
void app_filter_user(BOOL on)
{
    filter_before = -1;
    app_filter_set(on);
    app.prefs.audio_filter = app_filter_get();
}

/* Optional QSound DSP ROM (Capcom, not distributable): MAME's qsound.zip or
 * dl-1425.bin, in PROGDIR:roms/ or next to the program. */
static const char *qsound_rom_src;
static void load_qsound_rom(void)
{
    static const char *const paths[] = {
        "PROGDIR:roms/qsound.zip", "PROGDIR:roms/dl-1425.bin",
        "PROGDIR:qsound.zip", "PROGDIR:dl-1425.bin", NULL
    };
    int i;
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1;
    for (i = 0; paths[i]; i++) {
        BPTR l = Lock((CONST_STRPTR)paths[i], ACCESS_READ);
        if (!l) continue;
        UnLock(l);
        if (vgmplay_load_qsound_rom(paths[i])) { qsound_rom_src = paths[i]; break; }
    }
    me->pr_WindowPtr = old;
    ila_log("QSound DSP ROM: %s", qsound_rom_src ? qsound_rom_src : "not found (approximation)");
}

/* Save (as_new: Save as): asks the name when it has none, or as_new. TRUE = saved */
static BOOL save_song_asked(BOOL as_new)
{
    char path[512];
    strcpy(path, app.filename);
    if (as_new || !path[0] || !strstr(path, ".ilmd")) {
        if (!path[0]) snprintf(path, sizeof(path), "%s.ilmd", app.song->name);
        if (!req_file("Save song as", path, sizeof(path), "#?.ilmd", TRUE, app.prefs.song_dir)) return FALSE;
        if (!strstr(path, ".ilmd") && strlen(path) < sizeof(path) - 6) strcat(path, ".ilmd");
    }
    return app_save_song(path);
}

/* a modified song: Save, Save as, Don't save or Cancel. TRUE = go on */
static BOOL confirm_discard(void)
{
    LONG c;
    if (!app.modified) return TRUE;
    c = req_choice("IlaMED", "Save|Save as...|Don't save|Cancel",
                   "This song has been modified and has not been saved since.\nDo you want to save it?");
    if (c == 1 || c == 2) return save_song_asked(c == 2);
    return c == 3;
}

static void reopen_screen(void);

void app_handle_menu(UWORD code)
{
    while (code != MENUNULL) {
        struct MenuItem *it = ItemAddress(app_menu, code);
        ULONG id;
        if (!it) break;
        id = (ULONG)GTMENUITEM_USERDATA(it);
        switch (id) {
        case M_NEW: if (confirm_discard()) app_new_song(); break;
        case M_SONG_NEXT: app_select_song((app.song->cur_song + 1) % song_count(app.song)); break;
        case M_SONG_PREV: app_select_song((app.song->cur_song + song_count(app.song) - 1) % song_count(app.song)); break;
        case M_SONG_ADD: app_add_song(); break;
        case M_SONG_DEL: app_remove_song(); break;
        case M_LOAD: {
            char path[512];
            strcpy(path, app.filename);
            if (confirm_discard() && req_file("Load song (IlaMED, MOD, MED, VGM, SPC, SID)", path, sizeof(path), "#?", FALSE, app.prefs.song_dir))
                app_load_song(path);
            break;
        }
        case M_SAVE: case M_SAVEAS: save_song_asked(id == M_SAVEAS); break;
        case M_VGM_BATCH: {
            static char *files[64];
            int nf = req_files("Import VGM files as songs (Shift-click: several)", files, 64, "#?.(vgm|vgz)", app.prefs.song_dir), q;
            if (nf > 0) app_import_vgm_files(files, nf);
            for (q = 0; q < nf; q++) { free(files[q]); files[q] = NULL; }
            break;
        }
        case M_EXPORT: { extern void export_mod_dialog(void); export_mod_dialog(); break; }
        case M_EXPORT_MED: { extern void export_med_dialog(void); export_med_dialog(); break; }
        case M_EXPORT_ILB: { extern void export_ilb_dialog(void); export_ilb_dialog(); break; }
        case M_EXPORT_STREAM: case M_EXPORT_STREAM8: { extern void export_stream_dialog(int); export_stream_dialog(id == M_EXPORT_STREAM); break; }
        case M_EXPORT_WAV: { extern void export_wav_dialog(void); export_wav_dialog(); break; }
        case M_EXPORT_SPEECH: { extern void export_speech_dialog(void); export_speech_dialog(); break; }
        case M_SCREEN: if (screen_ask_mode()) { reopen_screen(); return; } break;
        case M_FONT:
            if (screen_ask_font()) {
                int k;
                winmgr_close_all(TRUE);
                /* window sizes were for the old font: go back to the defaults */
                for (k = 0; k < app.prefs.nwin; k++) { app.prefs.win[k].w = 0; app.prefs.win[k].h = 0; }
                reopen_screen();
                prefs_save(&app.prefs);
                return;
            }
            break;
        case M_ABOUT:
            req_message("About IlaMED",
                        "IlaMED %s\nOctaMED-style tracker for AmigaOS 3.x RTG\n"
                        "with arcade sound chip sample creation.\n\n"
                        "FM cores: ymfm (BSD-3, Aaron Giles)\n"
                        "PSG cores: emu2149, emu76489 (MIT, M. Okazaki)\n"
                        "License: GPL-2.0-or-later\n\nAudio: %s\nQSound DSP ROM: %s",
                        ILA_VERSION_STR, app.audio_name,
                        qsound_rom_src ? qsound_rom_src : "not found - approximated\n(put MAME's qsound.zip in PROGDIR:roms/)");
            break;
        case M_QUIT: if (confirm_discard()) app.quit = TRUE; break;
        case M_WMAIN: winmgr_toggle(&win_main); break;
        case M_WTRACKER: winmgr_toggle(&win_tracker); break;
        case M_WINSTR: winmgr_toggle(&win_instr); break;
        case M_WCHIPLAB: winmgr_toggle(&win_chiplab); break;
        case M_WVGM: winmgr_toggle(&win_vgm); break;
        case M_WSEQ: winmgr_toggle(&win_seq); break;
        case M_WMIXER: winmgr_toggle(&win_mixer); break;
        case M_WSAMPLE: winmgr_toggle(&win_sample); break;
        case M_WSYNTH: winmgr_toggle(&win_synth); break;
        case M_FIT_ONE: winmgr_fit(winmgr_find(IntuitionBase->ActiveWindow)); break;   /* the window whose menu it was */
        case M_FIT_ALL: winmgr_fit_all(); break;
        case M_EXTCOLS:
            app.prefs.show_ext_cols = (it->Flags & CHECKED) ? 1 : 0;
            if (app.cur_col >= (app.prefs.show_ext_cols ? 13 : 7)) app.cur_col = 0;
            if (win_tracker.win) win_tracker.render(&win_tracker);
            break;
        case M_MIDI_IN: app.prefs.midi_in_active = (it->Flags & CHECKED) ? 1 : 0; break;
        case M_MIDI_VOL: app.prefs.midi_read_vol = (it->Flags & CHECKED) ? 1 : 0; break;
        case M_MIDI_KEYUP: app.prefs.midi_read_keyups = (it->Flags & CHECKED) ? 1 : 0; break;
        case M_MIDI_THRU: app.prefs.midi_thru = (it->Flags & CHECKED) ? 1 : 0; break;
        case M_MIDI_KILLCC: app.prefs.midi_kill_cc = (it->Flags & CHECKED) ? 1 : 0; break;
        case M_MIDI_RESET: midi_reset(FALSE); app_status("MIDI: pitchbenders centred, presets sent again"); break;
        case M_MIDI_FULLRESET: midi_reset(TRUE); app_status("MIDI: reset ($FF) sent"); break;
        case M_WMIDI: winmgr_toggle(&win_midi); break;
        case M_KEYSYNTH:                  /* off: a note key let go plays on to its end (or in its loop) until Stop / Esc */
            app.prefs.keys_synth = (it->Flags & CHECKED) ? 1 : 0;
            app.player.keys_synth = (uint8_t)app.prefs.keys_synth;
            break;
        case M_PAULA:
            app.prefs.audio_paula = (it->Flags & CHECKED) ? 1 : 0;
            app_audio_switch();
            break;
        default:
            if (id >= M_PLUGIN && id < M_PLUGIN + 16) plugins_activate((int)(id - M_PLUGIN));
            else if (id >= M_MIDI_CH && id <= M_MIDI_CH + 16) app.prefs.midi_in_ch = (BYTE)(id - M_MIDI_CH);
            break;
        case M_SAVEPREFS:
            winmgr_store(&win_main); winmgr_store(&win_tracker); winmgr_store(&win_instr); winmgr_store(&win_chiplab); winmgr_store(&win_vgm); winmgr_store(&win_seq); winmgr_store(&win_mixer); winmgr_store(&win_sample); winmgr_store(&win_synth); winmgr_store(&win_midi);
            winmgr_check_out(NULL);
            prefs_save(&app.prefs);
            app_status("Settings saved");
            break;
        }
        code = it->NextSelect;
    }
}

static BOOL menus_create(void)
{
    static struct NewMenu all[128];
    int i, n = 0, k;
    for (i = 0; newmenu[i].nm_Type != NM_END && n < 100; i++) {
        if ((ULONG)newmenu[i].nm_UserData == M_EXTCOLS && app.prefs.show_ext_cols) newmenu[i].nm_Flags |= CHECKED;
        {
            ULONG u = (ULONG)newmenu[i].nm_UserData;
            BOOL on = (u == M_PAULA && app.prefs.audio_paula) || (u == M_KEYSYNTH && app.prefs.keys_synth) || (u == M_MIDI_IN && app.prefs.midi_in_active) ||
                      (u == M_MIDI_VOL && app.prefs.midi_read_vol) || (u == M_MIDI_KEYUP && app.prefs.midi_read_keyups) ||
                      (u == M_MIDI_THRU && app.prefs.midi_thru) || (u == M_MIDI_KILLCC && app.prefs.midi_kill_cc) ||
                      (u == (ULONG)(M_MIDI_CH + app.prefs.midi_in_ch));
            if (u >= M_MIDI_CH && u <= M_MIDI_CH + 16) newmenu[i].nm_Flags &= ~CHECKED;
            if (on) newmenu[i].nm_Flags |= CHECKED;
        }
        all[n++] = newmenu[i];
    }
    /* Plugins menu, built from what was loaded */
    memset(&all[n], 0, sizeof(all[0]));
    all[n].nm_Type = NM_TITLE; all[n].nm_Label = (STRPTR)"Plugins"; n++;
    if (!plugins_count()) {
        memset(&all[n], 0, sizeof(all[0]));
        all[n].nm_Type = NM_ITEM; all[n].nm_Label = (STRPTR)"(no plugins in PROGDIR:plugins)"; all[n].nm_Flags = NM_ITEMDISABLED; n++;
    }
    for (k = 0; k < plugins_count() && n < 126; k++) {
        memset(&all[n], 0, sizeof(all[0]));
        all[n].nm_Type = NM_ITEM; all[n].nm_Label = (STRPTR)plugins_name(k); all[n].nm_UserData = (APTR)(ULONG)(M_PLUGIN + k);
        n++;
    }
    memset(&all[n], 0, sizeof(all[0]));
    all[n].nm_Type = NM_END;
    app_menu = CreateMenus(all, GTMN_FrontPen, PEN_BLACK, TAG_END);
    if (!app_menu) return FALSE;
    return LayoutMenus(app_menu, app.vi, GTMN_NewLookMenus, TRUE, TAG_END);
}

/* first-run layout: main panel on top, block editor below at full width,
 * instruments to the right of the panel when the screen is wide enough */
static void default_layout(void)
{
    WORD top = app.scr->BarHeight + 1, sw = app.scr->Width, sh = app.scr->Height;
    WORD mh = win_main.def_h;
    win_main.def_l = 0; win_main.def_t = top;
    win_tracker.def_l = 0; win_tracker.def_t = top + mh;
    win_tracker.def_w = sw; win_tracker.def_h = sh - top - mh;
    if (sw - win_main.def_w >= win_instr.min_w) {
        win_instr.def_l = win_main.def_w; win_instr.def_t = top;
        win_instr.def_w = sw - win_main.def_w; win_instr.def_h = mh;
        if (win_instr.def_h < win_instr.min_h) win_instr.def_h = win_instr.min_h;
    } else {
        win_instr.def_l = sw / 4; win_instr.def_t = top + mh;
        win_instr.def_w = win_instr.min_w; win_instr.def_h = win_instr.min_h + 60;
    }
}

/* open windows that were open last time (main + editor by default) */
static void open_windows(void)
{
    IlaWin *ws[] = { &win_main, &win_tracker, &win_instr, &win_chiplab, &win_vgm, &win_seq, &win_mixer, &win_sample, &win_synth, &win_midi, NULL };
    int i;
    default_layout();
    for (i = 0; ws[i]; i++) {
        WinPref *p = prefs_win(&app.prefs, ws[i]->id);
        BOOL def = ws[i] == &win_main || ws[i] == &win_tracker;
        if ((p && p->valid) ? p->open : def) winmgr_open(ws[i]);
    }
    if (!win_main.win) winmgr_open(&win_main);
}

static void reopen_screen(void)
{
    winmgr_close_all(TRUE);
    if (app_menu) { FreeMenus(app_menu); app_menu = NULL; }
    screen_close();
    if (!screen_open()) { app.quit = TRUE; return; }
    menus_create();
    open_windows();
    winmgr_update_all();
}

/* ------------------------------------------------------------------ */
/* Snapshot (automated GUI tests): PPM of the whole screen              */
/* ------------------------------------------------------------------ */
static void snapshot(const char *path)
{
    struct Screen *s = app.scr;
    ULONG cols[256 * 3 + 2];
    FILE *f;
    int x, y, w = s->Width, h = s->Height, ncol = 1 << (s->RastPort.BitMap->Depth > 8 ? 8 : s->RastPort.BitMap->Depth);
    unsigned char *line;
    if (!(f = fopen(path, "wb"))) return;
    GetRGB32(s->ViewPort.ColorMap, 0, (ULONG)ncol, cols);
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    line = (unsigned char *)malloc((size_t)w * 3);
    if (line) {
        for (y = 0; y < h; y++) {
            for (x = 0; x < w; x++) {
                LONG pen = ReadPixel(&s->RastPort, x, y);
                if (pen < 0 || pen >= ncol) pen = 0;
                line[x * 3 + 0] = (unsigned char)(cols[pen * 3 + 0] >> 24);
                line[x * 3 + 1] = (unsigned char)(cols[pen * 3 + 1] >> 24);
                line[x * 3 + 2] = (unsigned char)(cols[pen * 3 + 2] >> 24);
            }
            fwrite(line, 1, (size_t)w * 3, f);
        }
        free(line);
    }
    fclose(f);
}

/* ------------------------------------------------------------------ */
/* Event loop                                                          */
/* ------------------------------------------------------------------ */
static void follow_play(void)
{
    vgmed_follow();
    if (app.player.mode == PLAY_STOP) return;
    if (app.player.vis_block != app.cur_block || app.player.vis_seq != app.cur_seq) {
        app.cur_block = app.player.vis_block;
        app.cur_seq = app.player.vis_seq;
        app.cur_row = app.player.vis_row;
        winmgr_update_all();
    } else {
        app.cur_row = app.player.vis_row;
        tracker_follow();
    }
    {
        int i;
        mixer_win_vu();
        for (i = 0; i < MIX_VOICES; i++) app.mix.peak[i] = app.mix.peak[i] * 3 / 4;
    }
}

static void event_loop(void)
{
    ULONG portsig = 1UL << app.port->mp_SigBit, possig = 1UL << app.sig_pos;
    while (!app.quit) {
        ULONG plsig = plugins_signals(), misig = midi_in_signal();
        ULONG sigs = Wait(portsig | possig | plsig | misig | SIGBREAKF_CTRL_C);
        if (sigs & plsig) plugins_signal(sigs & plsig);
        if (sigs & misig) midi_in_handle();
        struct IntuiMessage *im;
        if (sigs & SIGBREAKF_CTRL_C) app.quit = TRUE;
        if (sigs & possig) { follow_play(); audio_diag_flush(); }
        while (!app.quit && (im = GT_GetIMsg(app.port))) {
            struct IntuiMessage m = *im;
            IlaWin *w = winmgr_find(im->IDCMPWindow);
            if (m.Class == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(im->IDCMPWindow);
                if (w && w->render) w->render(w);
                GT_EndRefresh(im->IDCMPWindow, TRUE);
                GT_ReplyIMsg(im);
                continue;
            }
            GT_ReplyIMsg(im);
            if (!w) continue;
            switch (m.Class) {
            case IDCMP_CLOSEWINDOW:
                if (w == &win_main) { if (confirm_discard()) app.quit = TRUE; }
                else { winmgr_check_out(w); winmgr_close(w); }
                break;
            case IDCMP_CHANGEWINDOW:          /* moved or resized: snapped to the others (not with Shift) */
                winmgr_snap(w, m.Qualifier);
                break;
            case IDCMP_MENUPICK:
                app_handle_menu(m.Code);
                break;
            default:
                if (w->handle) w->handle(w, &m);
                break;
            }
            if (app.quit) break;
            /* window may have been closed or the screen reopened */
            if (!app.port) break;
        }
    }
}

/* ------------------------------------------------------------------ */
static int real_main(int argc, char **argv)
{
    const char *song_arg = NULL, *snap = NULL;
    BOOL switchtest = FALSE, quit_after = FALSE, ask_mode = FALSE, no_audio = FALSE, force_paula = FALSE;
    int i, rc = 0, playstop = 0;
    int filter_found = -1;           /* filter state to give back at exit */
    char wbargs[160], *wbv[12];

    /* started from Workbench (argc 0): the variable IlaMED_test can carry the same options, for
     * automated tests of the Workbench start-up (e.g. SetEnv IlaMED_test "PLAYSTOP=5 QUIT") */
    if (argc == 0 && GetVar((CONST_STRPTR)"IlaMED_test", (STRPTR)wbargs, sizeof(wbargs), 0) > 0) {
        char *p = wbargs;
        argc = 1; wbv[0] = (char *)"IlaMED";
        while (*p && argc < 12) {
            while (*p == ' ') *p++ = 0;
            if (!*p) break;
            wbv[argc++] = p;
            while (*p && *p != ' ') p++;
        }
        argv = wbv;
    }
    for (i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "SNAPSHOT=", 9)) snap = argv[i] + 9;
        else if (!strcmp(argv[i], "QUIT")) quit_after = TRUE;
        else if (!strncmp(argv[i], "PLAYSTOP=", 9)) playstop = atoi(argv[i] + 9);
        else if (!strcmp(argv[i], "SWITCHTEST")) switchtest = TRUE;
        else if (!strcmp(argv[i], "ASKMODE")) ask_mode = TRUE;
        else if (!strcmp(argv[i], "NOAUDIO")) no_audio = TRUE;
        else if (!strcmp(argv[i], "PAULA")) force_paula = TRUE;
        else if (!strncmp(argv[i], "LOG=", 4)) { log_path = argv[i] + 4; InitSemaphore(&log_sem); }
        else song_arg = argv[i];
    }

    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    GadToolsBase = OpenLibrary((CONST_STRPTR)"gadtools.library", 39);
    {
        struct Process *pr = (struct Process *)FindTask(NULL);
        APTR oldwin = pr->pr_WindowPtr;
        pr->pr_WindowPtr = (APTR)-1;     /* asl.library is optional: no requester */
        AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38);
        DiskfontBase = OpenLibrary((CONST_STRPTR)"diskfont.library", 36);
        pr->pr_WindowPtr = oldwin;
    }
    KeymapBase = OpenLibrary((CONST_STRPTR)"keymap.library", 37);
    UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    LayersBase = OpenLibrary((CONST_STRPTR)"layers.library", 39);
    if (!IntuitionBase || !GfxBase || !GadToolsBase || !KeymapBase || !UtilityBase || !LayersBase) {
        printf("IlaMED needs AmigaOS 3.0+ (intuition/graphics/gadtools 39)\n");
        rc = 20;
        goto out;
    }

    {
        struct Task *me = FindTask(NULL);
        ila_log("libs ok, stack %ld bytes", (long)((ULONG)me->tc_SPUpper - (ULONG)me->tc_SPLower));
    }
    memset(&app, 0, sizeof(app));
    InitSemaphore(&app.lock);
    prefs_load(&app.prefs);
    app.player.keys_synth = (uint8_t)app.prefs.keys_synth;   /* kept by player_init */
    winmgr_keep_start();
    filter_found = app_filter_get();
    ila_log("audio filter found %s", filter_found ? "on" : "off");
    app.octave = 2; app.step = 1; app.cur_instr = 1;
    strcpy(app.audio_name, "no audio");
    load_qsound_rom();
    app.song = song_new();
    if (!app.song || !mixer_init(&app.mix, app.prefs.mix_rate, app.prefs.buffer_frames)) { rc = 20; goto out; }
    if (app.mix.interp == MIX_INTERP_SINC || app.prefs.mix_interp != MIX_INTERP_SINC) app.mix.interp = app.prefs.mix_interp;
    player_init(&app.player, app.song, &app.mix);
    plugins_attach();
    app.sig_pos = AllocSignal(-1);
    app.port = CreateMsgPort();
    if (app.sig_pos < 0 || !app.port) { rc = 20; goto out; }

    if (AslBase && (ask_mode || app.prefs.display_id == INVALID_ID) && !snap) screen_ask_mode();
    ila_log("opening screen");
    if (!screen_open()) { printf("IlaMED: cannot open screen\n"); rc = 20; goto out; }
    ila_log("screen %ldx%ld depth %ld", (long)app.scr->Width, (long)app.scr->Height, (long)app.scr->RastPort.BitMap->Depth);
    plugins_load();
    midi_init();
    menus_create();
    ila_log("menus ok");

    if (force_paula) app.prefs.audio_paula = 1;
    if (no_audio) app_status("Audio disabled");
    else if (!audio_start()) app_status("No audio device (AHI or Paula) available");
    else app_status("Ready");

    ila_log("audio: %s", app.audio_name);
    /* after the audio driver: AHI's Paula drivers set the filter their own way when they start */
    ila_log("audio filter after audio start: %s", app_filter_get() ? "on" : "off");
    if (app.prefs.audio_filter >= 0) app_filter_set(app.prefs.audio_filter);   /* else as the driver left it */
    ila_log("audio filter set: %s", app_filter_get() ? "on" : "off");
    if (song_arg) app_load_song(song_arg);
    ila_log("song loaded");
    open_windows();
    ila_log("windows open: main=%ld tracker=%ld", (long)(win_main.win != NULL), (long)(win_tracker.win != NULL));
    winmgr_update_all();
    app_title_update();
    ila_log("gui up");
    if (pending_report) { req_message("IlaMED - Import", "%s", pending_report); pending_report = NULL; }

    if (snap) {
        /* let Intuition finish drawing */
        Delay(25);
        if (win_tracker.win) win_tracker.render(&win_tracker);
        Delay(10);
        ila_log("snapshot start");
        snapshot(snap);
        ila_log("snapshot done");
    }
    if (playstop > 0) {
        ila_log("test: play");
        app_play(PLAY_SONG);
        Delay(playstop * 50);
        ila_log("test: audio filter while playing: %s", app_filter_get() ? "on" : "off");
        ila_log("test: stop");
        app_stop();
        ila_log("test: stopped");
        Delay(100);
        ila_log("test: 2 s after stop");
        for (i = 0; switchtest && i < 2; i++) {
            app.prefs.audio_paula = !app.prefs.audio_paula;
            app_audio_switch();
            ila_log("test: switched, audio is now: %s", app.audio_name);
            app_play(PLAY_SONG);
            Delay(playstop * 50);
            ila_log("test: playing, mixer rate %lu", (unsigned long)app.mix.rate);
            app_stop();
        }
        ila_log("test: audio filter after stop: %s", app_filter_get() ? "on" : "off");
    }
    if (!quit_after) event_loop();

    ila_log("quitting");
    audio_stop();
    midi_shutdown();                 /* note offs, then the clock process ends (it calls the plugins) */
    plugins_unload();
    ila_log("exit: audio stopped");
    vgmed_shutdown();
    if (app.scr) winmgr_check_out(NULL);      /* size gadgets off the screen: save those places or not */
    winmgr_close_all(TRUE);
    ila_log("exit: windows closed");
    prefs_save(&app.prefs);
    ila_log("exit: prefs saved");
out:
    if (filter_found >= 0) {
        app_filter_set(filter_found);
        ila_log("exit: audio filter %s", app_filter_get() ? "on" : "off");
    }
    if (app_menu) { FreeMenus(app_menu); app_menu = NULL; }
    ila_log("exit: menus freed");
    if (app.scr) screen_close();
    ila_log("exit: screen closed");
    if (app.port) DeleteMsgPort(app.port);
    if (app.sig_pos >= 0 && app.port) FreeSignal(app.sig_pos);
    mixer_free(&app.mix);
    song_free(app.song);
    ila_log("exit: song freed");
    if (UtilityBase) CloseLibrary(UtilityBase);
    if (KeymapBase) CloseLibrary(KeymapBase);
    if (LayersBase) CloseLibrary(LayersBase);
    if (AslBase) CloseLibrary(AslBase);
    if (DiskfontBase) CloseLibrary(DiskfontBase);
    if (GadToolsBase) CloseLibrary(GadToolsBase);
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    ila_log("exit: libraries closed");
    (void)version;
    return rc;
}

/* 128 KB stack: Workbench/Shell give only 4 KB by default. libnix's
 * swapstack.o (linked with -u ___stkswap) swaps to this size at startup. */
unsigned long __stack = 128 * 1024;

/* No stdio console window when started from Workbench. libnix's start-up opens
 * __stdiowin ("CON:..."), makes it the process's input and output with
 * SelectInput()/SelectOutput() without keeping the old handles, and at exit
 * Close()s it but leaves pr_CIS/pr_COS pointing at it: when Workbench started
 * the program asking DOS to close its streams (AmigaOS 3.2.3), DOS closes the
 * same handle again -> alert 8700000E (AN_FileReclosed) at every exit.
 * With a NULL __stdiowin libnix leaves the process's streams alone. */
char *__stdiowin = NULL;

int main(int argc, char **argv)
{
    return real_main(argc, argv);
}
