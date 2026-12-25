/*
 * IlaMED desktop (Linux / Windows) - main loop, audio (SDL3), settings,
 * file dialogs, main panel and mixer windows.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include <SDL3/SDL_main.h>     /* WinMain on Windows */
#include "fmt_ilamed.h"
#include "fmt_mod.h"
#include "fmt_med.h"
#include "fmt_medexp.h"
#include "fmt_bake.h"
#include "fmt_stream.h"
#include "spc/spc.h"
#include "fmt_sample.h"
#include "vgm/vgmplay.h"
#include "vgm/vgm2song.h"

void export_get_opts(ModExportOpts *o);                       /* win_export.c */
void export_set_result(const char *msg, const ModWarnings *w);
void export_use_tick(void);
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>


App app;
static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static int tex_w, tex_h;
static char pending_report[1200];

/* ---------------- locking / status ---------------- */
void app_lock(void) { SDL_LockMutex(app.lock); }
void app_unlock(void) { SDL_UnlockMutex(app.lock); }

void app_status(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(app.status, sizeof(app.status), fmt, ap);
    va_end(ap);
}

static void update_title(void)
{
    char t[1200];
    const char *f = app.filename[0] ? app.filename : "(untitled)";
    const char *slash = strrchr(f, '/'), *bs = strrchr(f, '\\');
    if (bs > slash) slash = bs;
    snprintf(t, sizeof(t), "IlaMED %s - %s%s", ILA_DESKTOP_VERSION, slash ? slash + 1 : f, app.modified ? " *" : "");
    if (window) SDL_SetWindowTitle(window, t);
}

void app_set_modified(int m) { if (app.modified != m) { app.modified = m; update_title(); } }

/* ---------------- audio ---------------- */
static int dev_frames = 1024;     /* the audio device's buffer, in frames */

static void SDLCALL audio_cb(void *ud, SDL_AudioStream *st, int additional, int total)
{
    static int16_t buf[1024 * 2];
    (void)ud; (void)total;
    while (additional > 0) {
        int frames = additional / 4, q = SDL_GetAudioStreamQueued(st);
        if (frames > 1024) frames = 1024;
        if (frames <= 0) frames = 1;
        SDL_LockMutex(app.lock);
        /* MIDI: this buffer is heard after what is queued and the device's own buffer */
        midi_render_begin((uint32_t)(q > 0 ? q / 4 : 0) + (uint32_t)dev_frames);
        player_render(&app.player, buf, (uint32_t)frames);
        midi_render_end();
        SDL_UnlockMutex(app.lock);
        SDL_PutAudioStreamData(st, buf, frames * 4);
        additional -= frames * 4;
    }
}

static void audio_open(void)
{
    SDL_AudioSpec spec;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = (int)app.rate;
    app.audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_cb, NULL);
    if (!app.audio) { app_status("No audio: %s", SDL_GetError()); return; }
    {
        SDL_AudioSpec ds;
        int sf = 0;
        if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(app.audio), &ds, &sf) && sf > 0) dev_frames = sf;
    }
    SDL_ResumeAudioStreamDevice(app.audio);
    app.audio_ok = 1;
}

/* ---------------- transport ---------------- */
void app_play(PlayMode mode)
{
    app_lock();
    if (mode == PLAY_SONG) player_start(&app.player, PLAY_SONG, 0, 0, 0);   /* always from the start; Cont resumes */
    else player_start(&app.player, PLAY_BLOCK, 0, app.cur_block, 0);
    app_unlock();
    app_status(mode == PLAY_SONG ? "Playing song" : "Playing block");
}

/* from where Stop left off, keeping the tempo; from the cursor if nothing was stopped */
void app_continue(void)
{
    if (app.player.mode != PLAY_STOP) return;
    app_lock();
    if (!player_continue(&app.player)) player_start(&app.player, PLAY_SONG, app.cur_seq, 0, app.cur_row);
    app_unlock();
    app_status("Continuing");
}

/* the current block in a loop, from the cursor's row (OctaMED's Cont Block) */
void app_continue_block(void)
{
    app_lock();
    player_start(&app.player, PLAY_BLOCK, 0, app.cur_block, app.cur_row);
    app_unlock();
    app_status("Playing block from row %d", app.cur_row);
}

void app_stop(void)
{
    app_lock();
    player_stop(&app.player);        /* MIDI messages not sent yet: dropped (their note offs sent) */
    player_jam_silence(&app.player);     /* the notes of the keys and a loop play: an edit may free their frames */
    app_unlock();
    midi_stop_notes();
    app_status("Stopped");
}

static void swap_song(Song *n)
{
    Song *old;
    app_lock();
    player_stop(&app.player);
    player_jam_silence(&app.player);     /* they may play the old song's frames */
    old = app.song;
    app.song = n;
    player_init(&app.player, app.song, &app.mix);
    app_unlock();
    plugins_attach();
    midi_sync(0);                    /* the MIDI clock no longer points into the old song */
    song_free(old);
    app.cur_block = app.cur_seq = app.cur_row = app.cur_track = app.cur_col = 0;
    app.cur_instr = 1;
}

/* The project's songs: the other one is brought in, the player starts again on it, the cursor goes home. */
void app_select_song(int idx)
{
    app_lock();
    player_stop(&app.player);
    if (!song_select(app.song, idx)) { app_unlock(); return; }
    player_init(&app.player, app.song, &app.mix);
    app_unlock();
    plugins_attach();
    midi_sync(0);
    app.cur_block = app.cur_seq = app.cur_row = app.cur_track = app.cur_col = 0;
    app_status("Song %d of %d: %s", app.song->cur_song + 1, song_count(app.song), app.song->name);
}

void app_add_song(void)
{
    int n = song_new_song(app.song);
    if (n < 0) { app_status("No room for another song (%d at most)", MAX_SONGS); return; }
    app_set_modified(1);
    app_select_song(n);
}

void app_remove_song(void)
{
    app_lock();
    player_stop(&app.player);
    if (!song_remove_song(app.song, app.song->cur_song)) { app_unlock(); app_status("The only song cannot be removed"); return; }
    player_init(&app.player, app.song, &app.mix);
    app_unlock();
    plugins_attach();
    midi_sync(0);
    app.cur_block = app.cur_seq = app.cur_row = app.cur_track = app.cur_col = 0;
    app_set_modified(1);
    app_status("Song removed: now song %d of %d", app.song->cur_song + 1, song_count(app.song));
}

void app_new_song(void)
{
    Song *n = song_new();
    if (!n) return;
    swap_song(n);
    vgmed_song_changed();
    app.filename[0] = 0;
    app_set_modified(0);
    update_title();
    app_status("New song");
}

/* a converted song replaces the current one (the VGM stays in the project) */
void app_replace_song(Song *n)
{
    swap_song(n);
    vgmed_song_changed();
    app.filename[0] = 0;
    app_set_modified(1);
    update_title();
}

/* the progress bar while SNES music is played through */
static void spc_progress(void *ud, int percent)
{
    (void)ud;
    app_progress("Converting SNES music...", percent);
}

int app_load_song(const char *path)
{
    uint32_t size;
    uint8_t *d = ila_load_file(path, &size);
    Song *n;
    char err[160] = "";
    int ok = 0;
    if (!d) { app_status("Cannot read %s", path); return 0; }
    if ((size >= 4 && (!memcmp(d, "Vgm ", 4) || (d[0] == 0x1f && d[1] == 0x8b))) || vgm_is_sid(d, size)) {
        /* VGM / VGZ / SID music: open it in the VGM editor */
        const char *base = strrchr(path, '/'), *bs = strrchr(path, '\\');
        int r;
        if (bs > base) base = bs;
        r = vgmed_load_mem(d, size, base ? base + 1 : path);
        if (r) vgmed_set_source(path, d, size);       /* the converted samples stay linked to it */
        free(d);
        return r;
    }
    n = song_new();
    if (!n) { free(d); return 0; }
    if (ilmd_probe(d, size)) ok = ilmd_load_mem(n, d, size, err, sizeof err);
    else if (mod_probe(d, size)) ok = mod_import_mem(n, d, size, err, sizeof err);
    else if (spc_probe(d, size)) {
        char msg[256];
        ok = spc_import_mem_progress(n, d, size, msg, sizeof msg, spc_progress, NULL);
        snprintf(ok ? pending_report : err, ok ? sizeof pending_report : sizeof err, "%.150s", msg);
    }
    else if (med_probe(d, size)) {
        static MedReport rep;
        ok = med_import_mem(n, d, size, &rep, err, sizeof err);
        if (ok) med_report_text(&rep, pending_report, sizeof pending_report);
    } else snprintf(err, sizeof err, "unknown format");
    free(d);
    if (!ok) { song_free(n); app_status("Load failed: %s", err); return 0; }
    swap_song(n);
    vgmed_song_changed();
    snprintf(app.filename, sizeof(app.filename), "%s", path);
    app_set_modified(0);
    update_title();
    app_status("Loaded %s", path);
    return 1;
}

int app_save_song(const char *path)
{
    int ok;
    char p[1024];
    size_t n = strlen(path);
    snprintf(p, sizeof(p), "%s%s", path, (n < 5 || SDL_strcasecmp(path + n - 5, ".ilmd")) ? ".ilmd" : "");
    vgmed_store_to_song();
    app_lock();
    ok = ilmd_save(app.song, p);
    app_unlock();
    if (!ok) { app_status("Cannot save %s", p); return 0; }
    snprintf(app.filename, sizeof(app.filename), "%s", p);
    app_set_modified(0);
    update_title();
    app_status("Saved %s", p);
    return 1;
}

/* ---------------- file dialogs (callbacks may run on another thread) ---------------- */
enum { REQ_NONE, REQ_LOAD, REQ_SAVE, REQ_EXPORT, REQ_SAMPLE, REQ_SAMPLE_SAVE, REQ_PATCH_LOAD, REQ_PATCH_SAVE, REQ_VGM_SAVE,
       REQ_MIDIMSG_LOAD, REQ_MIDIMSG_SAVE, REQ_ASSIST, REQ_EXPORT_MED, REQ_VGM_BATCH, REQ_VGM_LOCATE, REQ_EXPORT_ILB, REQ_EXPORT_STREAM, REQ_EXPORT_WAV, REQ_VGM_EXPORT,
       REQ_SPEECH_IN, REQ_SPEECH_OUT, REQ_WSG_ROM };
static int med_export_version = 3;
static SDL_Mutex *req_lock;
static int  req_kind;
static char req_path[1024];

static void SDLCALL dialog_cb(void *ud, const char *const *list, int filter)
{
    (void)filter;
    if (!list || !list[0]) return;
    SDL_LockMutex(req_lock);
    req_kind = (int)(intptr_t)ud;
    snprintf(req_path, sizeof(req_path), "%s", list[0]);
    SDL_UnlockMutex(req_lock);
}

/* Resample: a chip instrument from its patch, a sample converted from a VGM from that VGM (found at its path,
 * beside the project, or where the user shows it), else from the sample it has */
static int rs_instr;
static uint32_t rs_rate;
static const SDL_DialogFileFilter vgm_locate_filters[] = { { "VGM music (VGM, VGZ)", "vgm;vgz" }, { "All files", "*" } };

static void resample_with(const uint8_t *v, uint32_t n)
{
    char msg[200];
    int ok;
    app_stop();
    app_lock();
    player_stop_instr(&app.player, rs_instr);
    {
        int k;
        for (k = 0; k < 4; k++) mixer_stop(&app.mix, MIX_JAM + k);
    }
    ok = v2s_resample(app.song, rs_instr, rs_rate, v, n, msg, sizeof msg);
    app_unlock();
    if (ok) app_set_modified(1);
    app_status("%s", msg);
}

void app_resample_instr(int ix, uint32_t rate)
{
    Instrument *in = &app.song->instr[ix];
    uint8_t *v = NULL;
    uint32_t n = 0;
    rs_instr = ix; rs_rate = rate;
    if (in->type == INST_SAMPLE && in->src.vgm) {
        v = v2s_source_load(app.song, in->src.vgm, app.filename, &n);
        if (!v) {
            char q[400];
            snprintf(q, sizeof q, "The VGM this sample came from was not found:\n%s\n\nShow where it is? (No: resample the sample it has)",
                     app.song->vsrc[in->src.vgm - 1].path);
            if (ui_confirm(q)) {
                SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_VGM_LOCATE, window, vgm_locate_filters, 2, NULL, false);
                return;
            }
        }
    }
    resample_with(v, n);
    free(v);
}

static void vgm_located(const char *p)
{
    int src = app.song->instr[rs_instr].src.vgm;
    uint8_t *v;
    uint32_t n = 0;
    if (!v2s_source_relink(app.song, src, p)) { app_status("That is not the same VGM file (size or CRC differ)"); return; }
    app_set_modified(1);
    v = v2s_source_load(app.song, src, app.filename, &n);
    resample_with(v, n);
    free(v);
}

/* several VGM files at once: the whole list is kept */
#define BATCH_MAX 256
static char *batch_list[BATCH_MAX];
static int   batch_n;

static void SDLCALL batch_cb(void *ud, const char *const *list, int filter)
{
    int i;
    (void)ud; (void)filter;
    if (!list || !list[0]) return;
    SDL_LockMutex(req_lock);
    for (i = 0; i < batch_n; i++) SDL_free(batch_list[i]);
    for (batch_n = 0; list[batch_n] && batch_n < BATCH_MAX; batch_n++) batch_list[batch_n] = SDL_strdup(list[batch_n]);
    req_kind = REQ_VGM_BATCH;
    SDL_UnlockMutex(req_lock);
}

static const SDL_DialogFileFilter vgm_batch_filters[] = { { "VGM music (VGM, VGZ)", "vgm;vgz" }, { "All files", "*" } };
void app_request_vgm_batch(void) { SDL_ShowOpenFileDialog(batch_cb, NULL, window, vgm_batch_filters, 2, NULL, true); }

typedef struct { int k, n; const char *name; } BatchProgress;
static void batch_progress(void *ud, int percent)
{
    const BatchProgress *b = (const BatchProgress *)ud;
    char what[160];
    snprintf(what, sizeof what, "Converting %d of %d: %.100s", b->k + 1, b->n, b->name);
    app_progress(what, (b->k * 100 + percent) / b->n);
}

static int count_instruments(const Song *s)
{
    int c = 0, i;
    for (i = 1; i <= MAX_INSTR; i++) c += s->instr[i].type != INST_EMPTY || s->instr[i].smp.length;
    return c;
}

static int cmp_path(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* each file becomes a song of the project; instruments that sound the same are shared (core/vgm/v2s_batch.c) */
void app_import_vgm_files(char **paths, int n)
{
    V2SOptions o;
    BatchProgress bp;
    int k, first = -1, done = 0, shared = 0, failed = 0;
    size_t len = 0;
    if (n <= 0) return;
    qsort(paths, (size_t)n, sizeof *paths, cmp_path);       /* the dialog's order is not the folder's */
    v2s_defaults(&o);
    {
        static const char *const q[4] = { "Faithful", "Balanced", "Compact", "Cancel" };
        int c = ui_choice("Conversion quality of the chip instruments:\n\nFaithful: all at the Sample Hz rate, one sample per octave.\nBalanced: each at the lowest rate that holds its sound\n(8000 to 22050 Hz), one sample per octave.\nCompact: the same up to 16000 Hz, one sample per two octaves.", q, 4);
        if (c < 0) return;
        o.quality = c;
        o.keep_vgm = ui_confirm("Keep a copy of the VGM files in the project?\n\nYes: the project is larger, but Resample always finds them.\n"
                                "No: they are linked by their path (and found beside the project).");
    }
    app_stop();
    vgmed_store_to_song();
    o.progress = batch_progress;
    o.progress_ud = &bp;
    pending_report[0] = 0;
    for (k = 0; k < n; k++) {
        V2SReport r;
        char msg[400];
        const char *base = strrchr(paths[k], '/'), *bs = strrchr(paths[k], '\\');
        int sh = 0, at;
        if (bs > base) base = bs;
        bp.k = k; bp.n = n; bp.name = base ? base + 1 : paths[k];
        app_lock();
        player_stop(&app.player);
        {   /* keyboard notes too: a shared instrument may be rendered again (its sample freed) */
            int v;
            for (v = 0; v < 4; v++) mixer_stop(&app.mix, MIX_JAM + v);
        }
        at = v2s_add_file(app.song, paths[k], &o, &r, &sh, msg, sizeof msg);
        app_unlock();
        if (at < 0) {
            failed++;
            if (len < sizeof pending_report - 1) len += (size_t)snprintf(pending_report + len, sizeof pending_report - len, "FAILED %.120s\n", msg);
            if (len >= sizeof pending_report) len = sizeof pending_report - 1;
            continue;
        }
        if (first < 0) first = at;
        done++;
        shared += sh;
    }
    if (len < sizeof pending_report - 1)
        snprintf(pending_report + len, sizeof pending_report - len,
                 "%d of %d files converted into songs (%d songs in the project).\n"
                 "%d instruments shared between songs, %d in the project.",
                 done, n, song_count(app.song), shared, count_instruments(app.song));
    if (done) {
        app_set_modified(1);
        app_select_song(first);
    }
    app_status("VGM import: %d songs added%s", done, failed ? ", some files failed" : "");
}

static const SDL_DialogFileFilter song_filters[] = {
    { "Songs (IlaMED, MOD, MED, VGM, SPC, SID)", "ilmd;mod;med;mmd0;mmd1;mmd2;mmd3;vgm;vgz;spc;sid" }, { "All files", "*" } };
static const SDL_DialogFileFilter ilmd_filter[] = { { "IlaMED song", "ilmd" } };
static const SDL_DialogFileFilter mod_filter[] = { { "ProTracker MOD", "mod" } };
static const SDL_DialogFileFilter smp_filters[] = { { "Samples (WAV, IFF, RAW)", "wav;iff;8svx;raw;smp" }, { "All files", "*" } };

static int after_save;                  /* DISCARD_*: what to do once the save dialog has saved the song */
void app_request_load(void) { if (!app_ask_discard(DISCARD_LOAD, NULL)) return; SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_LOAD, window, song_filters, 2, NULL, false); }
void app_request_save(int ask)
{
    after_save = 0;                     /* a save of its own: nothing waits for it (a cancelled question's is forgotten) */
    if (!ask && app.filename[0]) {
        size_t n = strlen(app.filename);
        if (n > 5 && !SDL_strcasecmp(app.filename + n - 5, ".ilmd")) { app_save_song(app.filename); return; }
    }
    SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_SAVE, window, ilmd_filter, 1, NULL);
}
void app_request_export(void)
{
    ModExportOpts o;
    char q[200];
    int n;
    app_stop();
    app_lock();
    export_get_opts(&o);
    n = modexp_lost(app.song, &o, q, sizeof q);
    app_unlock();
    if (n) {
        static const char *const lab[] = { "One row per tick", "Leave them out", "Cancel" };
        int r;
        r = ui_choice(q, lab, 3);
        if (r < 0) return;
        if (r == 0) export_use_tick();
    }
    SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_EXPORT, window, mod_filter, 1, NULL);
}
static const SDL_DialogFileFilter med_filter[] = { { "OctaMED", "med;mmd1;mmd2;mmd3" } };
void app_request_export_med(int version) { med_export_version = version; SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_EXPORT_MED, window, med_filter, 1, NULL); }
static const SDL_DialogFileFilter ilb_filter[] = { { "Game music (ILBK)", "ilb" } };
void app_request_export_ilb(void) { SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_EXPORT_ILB, window, ilb_filter, 1, NULL); }
static int stream_bits4 = 1;
static const SDL_DialogFileFilter stream_filter[] = { { "Game stream (ILST)", "ilastream" } };
void app_request_export_stream(int bits4)
{
    stream_bits4 = bits4;
    SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_EXPORT_STREAM, window, stream_filter, 1, NULL);
}
static int vgm_export_what;
static const SDL_DialogFileFilter wav_filter[] = { { "WAV", "wav" } };
void app_request_export_wav(void) { SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_EXPORT_WAV, window, wav_filter, 1, NULL); }
/* Export > Speech: a WAV (a voice) made a mono .ilastream for the free channels (player/README.md); asks the WAV, then 4 or 8
 * bits, then where */
static char speech_in[1024];
static int  speech_bits4 = 1;
void app_request_speech(void) { SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_SPEECH_IN, window, wav_filter, 1, NULL, false); }
static void speech_chosen(const char *path)
{
    static const char *const lab[] = { "4 bits (smaller)", "8 bits", "Cancel" };
    int r = ui_choice("Speech stream: 4 bits takes about half the disk and memory of 8 bits.", lab, 3);
    if (r < 0 || r > 1) return;
    speech_bits4 = r == 0;
    snprintf(speech_in, sizeof speech_in, "%s", path);
    SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_SPEECH_OUT, window, stream_filter, 1, NULL);
}
static void speech_export(const char *path)
{
    char p[1040];
    size_t n = strlen(path);
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < 10 || SDL_strcasecmp(path + n - 10, ".ilastream")) ? ".ilastream" : "");
    snprintf(pending_report, sizeof pending_report, "Exported %s\n", p);
    n = strlen(pending_report);
    ok = stream_speech_file(speech_in, p, speech_bits4, 0, 0, pending_report + n, (int)(sizeof pending_report - n));
    if (!ok) memmove(pending_report, pending_report + n, strlen(pending_report + n) + 1);
    app_status(ok ? "Exported %s (speech)" : "%s", ok ? p : pending_report);
}
void app_request_vgm_export(int what)
{
    vgm_export_what = what;
    SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_VGM_EXPORT, window, what ? stream_filter : wav_filter, 1, NULL);
}
void app_request_assist_save(void) { SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_ASSIST, window, mod_filter, 1, NULL); }
static const SDL_DialogFileFilter smp_save_filters[] = { { "WAV", "wav" }, { "IFF 8SVX", "iff;8svx" } };
void app_request_sample_save(void) { SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_SAMPLE_SAVE, window, smp_save_filters, 2, NULL); }
static const SDL_DialogFileFilter patch_filters[] = { { "Chip patches (IlaMED, TFI)", "ilpatch;tfi" }, { "All files", "*" } };
void app_request_patch(int save)
{
    if (save) SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_PATCH_SAVE, window, patch_filters, 1, NULL);
    else SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_PATCH_LOAD, window, patch_filters, 2, NULL, false);
}
static const SDL_DialogFileFilter wsg_filters[] = { { "MAME ROM zip, sound PROM", "zip;bin;1m;1d;3m;3l;7n" }, { "All files", "*" } };
void app_request_wsg_rom(void) { SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_WSG_ROM, window, wsg_filters, 2, NULL, false); }
static const SDL_DialogFileFilter vgm_filter[] = { { "VGM", "vgm" } };
void app_request_vgm_save(void) { SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_VGM_SAVE, window, vgm_filter, 1, NULL); }
void app_request_sample(void) { SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_SAMPLE, window, smp_filters, 2, NULL, false); }
static const SDL_DialogFileFilter syx_filters[] = { { "MIDI messages (SysEx)", "syx;mid;bin" }, { "All files", "*" } };
void app_request_midimsg(int save)
{
    if (save) SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_MIDIMSG_SAVE, window, syx_filters, 1, NULL);
    else SDL_ShowOpenFileDialog(dialog_cb, (void *)(intptr_t)REQ_MIDIMSG_LOAD, window, syx_filters, 2, NULL, false);
}

static void export_mod(const char *path)
{
    ModExportOpts o;
    ModWarnings w;
    char p[1024];
    size_t n = strlen(path);
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < 4 || SDL_strcasecmp(path + n - 4, ".mod")) ? ".mod" : "");
    char msg[1100];
    app_stop();
    app_lock();
    export_get_opts(&o);
    memset(&w, 0, sizeof(w));
    ok = mod_export(app.song, &o, p, &w);
    app_unlock();
    if (!ok) snprintf(msg, sizeof(msg), "Export failed: %s", p);
    else snprintf(msg, sizeof(msg), "Exported %s (%s)", p, modexp_tag(app.song, &o));
    export_set_result(msg, &w);
    app_status("%s", msg);
    win_open(&win_export);
}

static void export_med(const char *path)
{
    MedExportReport rep;
    char err[128] = "", p[1024];
    size_t n = strlen(path);
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < 4 || SDL_strcasecmp(path + n - 4, ".med")) ? ".med" : "");
    app_stop();
    app_lock();
    ok = med_export(app.song, med_export_version, p, &rep, err, sizeof err);
    app_unlock();
    if (!ok) { snprintf(pending_report, sizeof pending_report, "OctaMED export failed: %.200s", err); app_status("OctaMED export failed"); return; }
    med_export_report_text(&rep, pending_report, sizeof pending_report);
    app_status("Exported %s (MMD%d)", p, med_export_version & 0xFF);
}

static void export_ilb(const char *path)
{
    char p[1024];
    size_t n = strlen(path);
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < 4 || SDL_strcasecmp(path + n - 4, ".ilb")) ? ".ilb" : "");
    app_stop();
    app_lock();
    bake_set_a500_rate(0);
    ok = bake_save(app.song, p, pending_report, sizeof pending_report);
    app_unlock();
    app_status(ok ? "Exported %s (ILBK)" : "ILBK export failed: %s", p);
}

/* .ilastream: the current song rendered, already mixed into two channels for the game player (player/ils.c) */
static void export_stream(const char *path)
{
    char p[1024], err[160] = "";
    size_t n = strlen(path);
    uint8_t *d = NULL;
    uint32_t size = 0;
    StreamReport rep;
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < 10 || SDL_strcasecmp(path + n - 10, ".ilastream")) ? ".ilastream" : "");
    app_stop();
    app_lock();
    ok = stream_from_song(app.song, stream_bits4, &d, &size, &rep, err, sizeof err);
    app_unlock();
    if (ok && !ila_save_file(p, d, size)) { ok = 0; snprintf(err, sizeof err, "cannot write the file"); }
    free(d);
    if (ok) { snprintf(pending_report, sizeof pending_report, "Exported %s\n", p); stream_report_text(&rep, pending_report + strlen(pending_report), (int)(sizeof pending_report - strlen(pending_report))); }
    else snprintf(pending_report, sizeof pending_report, "Stream export failed: %.200s", err);
    app_status(ok ? "Exported %s (stream)" : "Stream export failed: %s", ok ? p : err);
}

/* the current song as the editor plays it, once (to where it goes back or stops), as a 16-bit WAV at 44100 Hz */
static void export_wav(const char *path)
{
    char p[1024], err[160] = "", note[200] = "";
    size_t n = strlen(path);
    uint8_t *d = NULL;
    uint32_t size = 0;
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < 4 || SDL_strcasecmp(path + n - 4, ".wav")) ? ".wav" : "");
    app_stop();
    app_lock();
    ok = wav_from_song(app.song, &d, &size, note, sizeof note, err, sizeof err);
    app_unlock();
    if (ok && !ila_save_file(p, d, size)) { ok = 0; snprintf(err, sizeof err, "cannot write the file"); }
    free(d);
    if (ok) snprintf(pending_report, sizeof pending_report, "Exported %s\n%.1f s, 16 bits stereo at 44100 Hz\n%s", p, (size - 44) / 4 / 44100.0, note);
    else snprintf(pending_report, sizeof pending_report, "WAV export failed: %.200s", err);
    app_status(ok ? "Exported %s (WAV)" : "WAV export failed: %s", ok ? p : err);
}

static void vgm_export(const char *path)
{
    char p[1024];
    const char *ext = vgm_export_what ? ".ilastream" : ".wav";
    size_t n = strlen(path), e = strlen(ext);
    int ok;
    snprintf(p, sizeof(p), "%s%s", path, (n < e || SDL_strcasecmp(path + n - e, ext)) ? ext : "");
    app_stop();
    ok = vgmed_export(p, vgm_export_what, pending_report, sizeof pending_report);
    app_status(ok ? "Exported %s" : "Export failed: %s", ok ? p : pending_report);
}

static void load_sample(const char *path)
{
    char err[128] = "";
    Instrument tmp;
    int ok, i = app.cur_instr;
    memset(&tmp, 0, sizeof(tmp));
    instr_clear(&tmp);
    ok = sample_load(&tmp, path, err, sizeof err);
    if (!ok) { app_status("Sample: %s", err); return; }
    app_lock();
    player_stop(&app.player);
    instr_clear(&app.song->instr[i]);
    app.song->instr[i] = tmp;
    app_unlock();
    app_set_modified(1);
    app_status("Instrument %02X: %s", i, tmp.name);
}

static void save_sample(const char *path)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    size_t n = strlen(path);
    int ok, iff = n > 4 && (!SDL_strcasecmp(path + n - 4, ".iff") || (n > 5 && !SDL_strcasecmp(path + n - 5, ".8svx")));
    char p[1040];
    snprintf(p, sizeof(p), "%s%s", path, (iff || (n > 4 && !SDL_strcasecmp(path + n - 4, ".wav"))) ? "" : ".wav");
    app_lock();
    ok = iff ? sample_save_8svx(in, p) : sample_save_wav(in, p, in->smp.base_rate);
    app_unlock();
    app_status(ok ? "Saved sample %s" : "Cannot save %s", p);
}

static void go_on_after_save(int saved);

static void handle_requests(void)
{
    int k;
    char p[1024];
    SDL_LockMutex(req_lock);
    k = req_kind; req_kind = REQ_NONE;
    snprintf(p, sizeof(p), "%s", req_path);
    SDL_UnlockMutex(req_lock);
    if (k == REQ_VGM_BATCH) {
        int i;
        app_import_vgm_files(batch_list, batch_n);
        SDL_LockMutex(req_lock);
        for (i = 0; i < batch_n; i++) SDL_free(batch_list[i]);
        batch_n = 0;
        SDL_UnlockMutex(req_lock);
        return;
    }
    switch (k) {
    case REQ_LOAD: app_load_song(p); break;
    case REQ_SAVE: go_on_after_save(app_save_song(p)); break;
    case REQ_EXPORT: export_mod(p); break;
    case REQ_SAMPLE: load_sample(p); break;
    case REQ_SAMPLE_SAVE: save_sample(p); break;
    case REQ_PATCH_LOAD: chiplab_load_patch(p); break;
    case REQ_PATCH_SAVE: chiplab_save_patch(p); break;
    case REQ_WSG_ROM: chiplab_wsg_import(p); break;
    case REQ_VGM_SAVE: vgmed_save_file(p); break;
    case REQ_VGM_LOCATE: vgm_located(p); break;
    case REQ_ASSIST: assist_save_mod(p); break;
    case REQ_EXPORT_MED: export_med(p); break;
    case REQ_EXPORT_ILB: export_ilb(p); break;
    case REQ_EXPORT_STREAM: export_stream(p); break;
    case REQ_EXPORT_WAV: export_wav(p); break;
    case REQ_VGM_EXPORT: vgm_export(p); break;
    case REQ_SPEECH_IN: speech_chosen(p); break;
    case REQ_SPEECH_OUT: speech_export(p); break;
    case REQ_MIDIMSG_LOAD: midiwin_load_msg(p); break;
    case REQ_MIDIMSG_SAVE: midiwin_save_msg(p); break;
    }
}

void app_text_focus(int on)
{
    if (on) SDL_StartTextInput(window); else SDL_StopTextInput(window);
}

int ui_confirm(const char *msg)
{
    const SDL_MessageBoxButtonData bt[2] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes" }, { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No" } };
    SDL_MessageBoxData d;
    int id = 0;
    memset(&d, 0, sizeof(d));
    d.flags = SDL_MESSAGEBOX_WARNING; d.window = window; d.title = "IlaMED"; d.message = msg;
    d.numbuttons = 2; d.buttons = bt;
    if (!SDL_ShowMessageBox(&d, &id)) return 0;
    return id == 1;
}

/* a box with up to 4 buttons: the index of the one chosen, -1 = closed or the last (cancel) */
int ui_choice(const char *msg, const char *const *labels, int n)
{
    SDL_MessageBoxButtonData bt[4];
    SDL_MessageBoxData d;
    int id = -1, i;
    if (n > 4) n = 4;
    for (i = 0; i < n; i++) {
        bt[i].flags = i == 0 ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : i == n - 1 ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT : 0;
        bt[i].buttonID = i; bt[i].text = labels[i];
    }
    memset(&d, 0, sizeof(d));
    d.flags = SDL_MESSAGEBOX_INFORMATION; d.window = window; d.title = "IlaMED"; d.message = msg;
    d.numbuttons = n; d.buttons = bt;
    if (!SDL_ShowMessageBox(&d, &id)) return -1;
    return id == n - 1 ? -1 : id;
}

/* New, Load and Quit: a modified song is not lost without asking (as on the Amiga) */
static char after_path[1024];

int app_ask_discard(int then, const char *path)
{
    static const char *const b[4] = { "Save", "Save as...", "Don't save", "Cancel" };
    int c;
    if (!app.modified || getenv("ILA_SNAPSHOT")) return 1;
    c = ui_choice("This song has been modified and has not been saved since.\nDo you want to save it?", b, 4);
    if (c == 2) return 1;
    if (c < 0) return 0;
    if (c == 0 && app.filename[0]) {
        size_t n = strlen(app.filename);
        if (n > 5 && !SDL_strcasecmp(app.filename + n - 5, ".ilmd")) return app_save_song(app.filename);
    }
    after_save = then;                  /* a name is needed: the dialog saves, then it goes on */
    snprintf(after_path, sizeof after_path, "%s", path ? path : "");
    SDL_ShowSaveFileDialog(dialog_cb, (void *)(intptr_t)REQ_SAVE, window, ilmd_filter, 1, NULL);
    return 0;
}

/* the song saved from that question: what it was asked for */
static void go_on_after_save(int saved)
{
    int then = after_save;
    after_save = 0;
    if (!saved) return;
    switch (then) {
    case DISCARD_NEW: app_new_song(); break;
    case DISCARD_QUIT: app.quit = 1; break;
    case DISCARD_LOAD: app_request_load(); break;
    case DISCARD_DROP: app_load_song(after_path); break;
    default: break;
    }
}

/* ---------------- settings ---------------- */
static void prefs_path(void)
{
    char *base = SDL_GetPrefPath("IlaMED", "IlaMED");
    snprintf(app.pref_path, sizeof(app.pref_path), "%silamed.ini", base ? base : "");
    SDL_free(base);
}

static void prefs_load(void)
{
    FILE *f;
    char line[512];
    app.interp = MIX_INTERP_SINC;
    app.midi_in_active = 1;
    f = fopen(app.pref_path, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!strncmp(line, "font=", 5)) app.font = atoi(line + 5);
        else if (!strncmp(line, "zoom=", 5)) app.zoom = atoi(line + 5);
        else if (!strncmp(line, "window=", 7)) {
            int x, y, w, h, st;
            if (sscanf(line + 7, "%d,%d,%d,%d,%d", &x, &y, &w, &h, &st) == 5 && w >= 320 && h >= 200 && w <= 16384 && h <= 16384) {
                app.win_x = x; app.win_y = y; app.win_w = w; app.win_h = h; app.win_state = st >= 0 && st <= 2 ? st : 0;
            }
        }
        else if (!strncmp(line, "ext_columns=", 12)) app.ext_cols = atoi(line + 12);
        else if (!strncmp(line, "follow=", 7)) app.follow = atoi(line + 7);
        else if (!strncmp(line, "keys_synth=", 11)) app.player.keys_synth = (uint8_t)(atoi(line + 11) != 0);
        else if (!strncmp(line, "interp=", 7)) app.interp = atoi(line + 7);
        else if (!strncmp(line, "midi_in=", 8)) app.midi_in_active = atoi(line + 8);
        else if (!strncmp(line, "midi_read_volume=", 17)) app.midi_read_vol = atoi(line + 17);
        else if (!strncmp(line, "midi_read_keyups=", 17)) app.midi_read_keyups = atoi(line + 17);
        else if (!strncmp(line, "midi_thru=", 10)) app.midi_thru = atoi(line + 10);
        else if (!strncmp(line, "midi_kill_cc=", 13)) app.midi_kill_cc = atoi(line + 13);
        else if (!strncmp(line, "midi_in_channel=", 16)) { app.midi_in_ch = atoi(line + 16); if (app.midi_in_ch < 0 || app.midi_in_ch > 16) app.midi_in_ch = 0; }
    }
    fclose(f);
    if (app.font < 0 || app.font >= ila_num_fonts) app.font = 1;
    if (app.zoom < 1 || app.zoom > 4) app.zoom = 1;
    if (app.interp < MIX_INTERP_NEAREST || app.interp > MIX_INTERP_SINC) app.interp = MIX_INTERP_SINC;
}

/* window layout lines need the font set first: read them after ui setup */
static void prefs_load_layout(void)
{
    FILE *f = fopen(app.pref_path, "r");
    char line[512];
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!strncmp(line, "win.", 4)) win_load_layout(line);
    }
    fclose(f);
}

static void prefs_save(void)
{
    FILE *f = fopen(app.pref_path, "w");
    if (!f) return;
    fprintf(f, "# IlaMED desktop settings\nfont=%d\nzoom=%d\next_columns=%d\nfollow=%d\ninterp=%d\n",
            app.font, app.zoom, app.ext_cols, app.follow, app.interp);
    fprintf(f, "keys_synth=%d\n", app.player.keys_synth);
    fprintf(f, "midi_in=%d\nmidi_read_volume=%d\nmidi_read_keyups=%d\nmidi_thru=%d\nmidi_kill_cc=%d\nmidi_in_channel=%d\n",
            app.midi_in_active, app.midi_read_vol, app.midi_read_keyups, app.midi_thru, app.midi_kill_cc, app.midi_in_ch);
    if (window) {           /* the program's own window: where it is, its size (the one it has when not maximized) */
        SDL_WindowFlags fl = SDL_GetWindowFlags(window);
        int x = app.win_x, y = app.win_y, w = app.win_w, h = app.win_h, st = fl & SDL_WINDOW_FULLSCREEN ? 2 : fl & SDL_WINDOW_MAXIMIZED ? 1 : 0;
        if (!st && !(fl & SDL_WINDOW_MINIMIZED)) { SDL_GetWindowPosition(window, &x, &y); SDL_GetWindowSize(window, &w, &h); app.win_x = x; app.win_y = y; app.win_w = w; app.win_h = h; }
        if (w < 320 || h < 200) { SDL_GetWindowSize(window, &w, &h); if (st) { x = SDL_WINDOWPOS_CENTERED; y = SDL_WINDOWPOS_CENTERED; } }
        if (w >= 320 && h >= 200) fprintf(f, "window=%d,%d,%d,%d,%d\n", x, y, w, h, st);
    }
    win_save_layout(f);
    fclose(f);
}

void app_set_font(int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= ila_num_fonts) idx = ila_num_fonts - 1;
    app.font = idx;
    ui_set_font(idx);
    win_reset_layout();      /* window sizes are in font cells */
}

void app_set_zoom(int z)
{
    if (z < 1) z = 1;
    if (z > 4) z = 4;
    app.zoom = z;
}

/* ---------------- main panel ---------------- */
static void main_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x, y, v;
    char buf[200];
    Block *b = app_block();
    (void)w;
#define BTN(cw) ((Rect){ x, y, (cw) * fw + 8, bh })
#define NEXT(cw) x += (cw) * fw + 8 + gap

    x = r.x + 4; y = r.y + 4;
    if (ui_button(BTN(6), "New") && app_ask_discard(DISCARD_NEW, NULL)) app_new_song();
    NEXT(6);
    if (ui_button(BTN(6), "Load")) app_request_load();
    NEXT(6);
    if (ui_button(BTN(6), "Save")) app_request_save(0);
    NEXT(6);
    if (ui_button(BTN(8), "Save As")) app_request_save(1);
    NEXT(8);
    if (ui_button(BTN(10), "Export MOD")) win_open(&win_export);
    NEXT(10);
    if (ui_button(BTN(8), "Sample..")) app_request_sample();
    NEXT(8);

    x = r.x + 4; y += bh + gap;
    {   /* the transport, a quarter larger than the other buttons: seen at once */
        int tb = bh * 5 / 4, ty = y;
#define TBTN(cw) ((Rect){ x, ty, ((cw) * fw + 8) * 5 / 4, tb })
#define TNEXT(cw) x += ((cw) * fw + 8) * 5 / 4 + gap
        if (ui_button(TBTN(9), "Play Song")) app_play(PLAY_SONG);
        TNEXT(9);
        if (ui_button(TBTN(9), "Cont Song")) app_continue();
        TNEXT(9);
        if (ui_button(TBTN(5), "Stop")) app_stop();
        TNEXT(5);
        if (ui_button(TBTN(10), "Play Block")) app_play(PLAY_BLOCK);
        TNEXT(10);
        if (ui_button(TBTN(10), "Cont Block")) app_continue_block();
        TNEXT(10);
#undef TBTN
#undef TNEXT
        y += (tb - bh) / 2;
        app.edit_mode = ui_toggle(BTN(5), "Edit", app.edit_mode);
        NEXT(5);
        app.follow = ui_toggle(BTN(7), "Follow", app.follow);
        NEXT(7);
        app.ext_cols = ui_toggle(BTN(9), "Ext cols", app.ext_cols);
        if (app.cur_col >= tracker_ncols()) app.cur_col = 0;
        NEXT(9);
        y = ty + tb - bh;
    }

    /* song / block parameters */
    x = r.x + 4; y += bh + gap * 2;
    v = s->tracks;
    if (ui_spin(x, y, "Trks", 5, &v, 1, MAX_TRACKS, NULL)) {
        app_lock(); song_set_tracks(s, v); app_unlock();
        if (app.cur_track >= s->tracks) app.cur_track = s->tracks - 1;
        app_set_modified(1);
    }
    v = s->bpm;
    if (ui_spin(x + 22 * fw, y, "BPM", 4, &v, BPM_MIN, BPM_MAX, NULL)) {
        app_lock(); s->bpm = v; s->bpm_frac = 0; app.player.bpm = v; app.player.bpm_frac = 0; app_unlock(); app_set_modified(1);
    }
    v = s->tpl;
    if (ui_spin(x + 43 * fw, y, "TPL", 4, &v, 1, 32, NULL)) { app_lock(); s->tpl = v; app.player.tpl = v; app_unlock(); app_set_modified(1); }
    v = s->lpb;
    if (ui_spin(x + 64 * fw, y, "LPB", 4, &v, 1, 32, NULL)) { s->lpb = v; app_set_modified(1); }

    y += bh + gap;
    v = s->cur_song + 1;
    if (ui_spin(x, y, "Song", 5, &v, 1, song_count(s), NULL)) app_select_song(v - 1);
    if (ui_button((Rect){ x + 22 * fw, y, 9 * fw + 8, bh }, "Add song")) app_add_song();
    if (ui_button((Rect){ x + 33 * fw, y, 12 * fw + 8, bh }, "Remove song")) app_remove_song();
    {   /* the open song's name, edited in place */
        static char song_name_id;
        int nx = x + 47 * fw, nw = r.x + r.w - 6 - nx;
        if (nw >= 12 * fw && ui_text_field((Rect){ nx, y, nw, bh }, &song_name_id, s->name, 63)) app_set_modified(1);
    }

    y += bh + gap;
    v = app.cur_block;
    if (ui_spin(x, y, "Blk", 5, &v, 0, s->num_blocks - 1, "%02X")) { app.cur_block = v; app.cur_row = 0; }
    b = app_block();                 /* the song or the block just changed above: the pointer taken at the top may be freed */
    v = b->rows;
    if (ui_spin(x + 22 * fw, y, "Len", 4, &v, 1, MAX_ROWS, NULL)) {
        app_lock(); block_resize(b, v); app_unlock();
        if (app.cur_row >= b->rows) app.cur_row = b->rows - 1;
        app_set_modified(1);
    }
    v = app.cur_seq;
    if (ui_spin(x + 43 * fw, y, "Seq", 4, &v, 0, s->seq_len > 0 ? s->seq_len - 1 : 0, NULL)) app.cur_seq = v;
    v = block_width(b);              /* the block's own tracks (OctaMED's tracks of a block) */
    if (ui_spin(x + 75 * fw, y, "BTrk", 4, &v, 1, s->tracks, NULL)) {
        app_lock(); block_set_width(b, v); app_unlock();
        if (app.cur_track >= block_width(b)) app.cur_track = block_width(b) - 1;
        app_set_modified(1);
    }
    {
        Rect nb = { x + 64 * fw, y, 9 * fw + 8, bh };
        if (ui_button(nb, "New Blk")) {
            int idx;
            app_lock(); idx = song_add_block(s, 64); app_unlock();
            if (idx >= 0) { app.cur_block = idx; app.cur_row = 0; app_set_modified(1); }
        }
    }

    y += bh + gap;
    v = app.octave;
    if (ui_spin(x, y, "Oct", 5, &v, 1, 8, NULL)) app.octave = v;
    v = app.step;
    if (ui_spin(x + 22 * fw, y, "Step", 4, &v, 0, 64, NULL)) app.step = v;
    v = app.cur_instr;
    if (ui_spin(x + 43 * fw, y, "Ins", 4, &v, 1, MAX_INSTR, "%02X")) app.cur_instr = v;
    {
        Instrument *in = &s->instr[app.cur_instr];
        snprintf(buf, sizeof(buf), "%s", in->type == INST_EMPTY ? "(empty)" : (in->name[0] ? in->name : "(no name)"));
        ui_text(x + 64 * fw, y + 3, PEN_BLACK, -1, buf);
    }

    /* settings: font and zoom */
    y += bh + gap * 2;
    v = app.font;
    if (ui_spin(x, y, "Font", 5, &v, 0, ila_num_fonts - 1, NULL)) app_set_font(v);
    snprintf(buf, sizeof(buf), "%dx%d", ila_fonts[app.font].w, ila_fonts[app.font].h);
    ui_text(x + 22 * fw, y + 3, PEN_BLACK, -1, buf);
    v = app.zoom;
    if (ui_spin(x + 30 * fw, y, "Zoom", 5, &v, 1, 4, "%dx")) app_set_zoom(v);
    {
        Rect lr = { x + 52 * fw, y, 12 * fw + 8, bh };
        if (ui_button(lr, "Reset layout")) win_reset_layout();
    }
    /* windows: one button each, wrapping at the panel edge */
    y += bh + gap;
    {
        static const struct { const char *label; DWin *w; } wb[] = {
            { "Editor", &win_tracker }, { "Instr", &win_instr }, { "Chip Lab", &win_chiplab }, { "VGM", &win_vgm },
            { "Seq", &win_seq }, { "Mixer", &win_mixer }, { "Sample", &win_sample }, { "Synth", &win_synth }, { "Export", &win_export },
            { "MIDI", &win_midi }, { "Plugins", &win_plugins } };
        int i, bx = x;
        for (i = 0; i < (int)(sizeof(wb) / sizeof(wb[0])); i++) {
            Rect b = { bx, y, (int)strlen(wb[i].label) * fw + 10, bh };
            if (b.x + b.w > r.x + r.w - 4 && bx > x) { bx = x; y += bh + gap; b.x = bx; }
            if (ui_button(b, wb[i].label)) win_toggle(wb[i].w);
            bx += b.w + gap;
        }
    }

    /* status */
    y += bh + gap * 2;
    ui_fill(r.x + 2, y, r.w - 4, fh + 4, PEN_ED_BG);
    ui_bevel(r.x + 2, y, r.w - 4, fh + 4, 1);
    snprintf(buf, sizeof(buf), "%.90s  |  %s  |  Song \"%.40s\"  Seq %d/%d", app.status, app.audio_ok ? "audio ok" : "no audio",
             s->name, app.cur_seq, s->seq_len);
    ui_text(r.x + 6, y + 2, PEN_ED_TEXT, -1, buf);
#undef BTN
#undef NEXT
}

DWin win_main = { "main", "IlaMED", 0, 0, 0, 0, 1, 1, 98, 18, 60, 6, 0, 1, main_draw, NULL, NULL, NULL };

/* ---------------- mixer ---------------- */
static int mixer_first;
static uint64_t solo_mask;

static void mixer_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    int fw = ui_fw(), fh = ui_fh(), colw = fw * 7, bh = fh + 4;
    int ncols = (r.w - 8) / colw, c, x, top = r.y + 4;
    /* column: name, VU/volume, value, M S, pan; then three rows (quality, halve; echo; pages, master, gain) */
    int vu_h = r.h - 8 - (2 * fh + 2 * bh + 11) - 3 * (bh + 4);
    char buf[32];
    (void)w;
    if (ncols < 1) ncols = 1;
    if (ncols > s->tracks) ncols = s->tracks;
    if (mixer_first > s->tracks - ncols) mixer_first = s->tracks - ncols;
    if (mixer_first < 0) mixer_first = 0;
    if (vu_h < fh * 2) vu_h = fh * 2;
    for (c = 0; c < ncols; c++) {
        int t = mixer_first + c, pk, h;
        TrackSettings *ts = &s->track[t];
        Rect bar, m, so;
        x = r.x + 4 + c * colw;
        snprintf(buf, sizeof(buf), "Trk%d", t + 1);
        ui_text(x, top, PEN_BLACK, -1, buf);
        /* volume bar: click / drag sets the volume */
        bar.x = x + fw * 2; bar.y = top + fh + 2; bar.w = fw * 2; bar.h = vu_h;
        ui_fill(bar.x, bar.y, bar.w, bar.h, PEN_ED_BG);
        ui_bevel(bar.x - 1, bar.y - 1, bar.w + 2, bar.h + 2, 1);
        h = ts->volume * (bar.h - 2) / 64;
        ui_fill(bar.x + 1, bar.y + bar.h - 1 - h, bar.w - 2, h, PEN_ACCENT);
        if (ui_in.down && ui_hit(bar)) {
            int v = (bar.y + bar.h - ui_in.my) * 64 / bar.h;
            if (v < 0) v = 0;
            if (v > 64) v = 64;
            if (v != ts->volume) { ts->volume = (int8_t)v; app_set_modified(1); }
            ui_in.consumed = 1;
        }
        if (ui_hit(bar) && ui_in.wheel) { int v = ts->volume + ui_in.wheel * 2; ts->volume = (int8_t)(v < 0 ? 0 : v > 64 ? 64 : v); ui_in.wheel = 0; app_set_modified(1); }
        /* VU meter */
        pk = app.mix.peak[t];
        app.mix.peak[t] = pk * 7 / 8;
        h = pk * (vu_h - 2) / 32768;
        if (h > vu_h - 2) h = vu_h - 2;
        ui_fill(x, bar.y, fw, vu_h, PEN_ED_BG);
        if (h > 0) ui_fill(x, bar.y + vu_h - 1 - h, fw, h, h > vu_h * 7 / 8 ? PEN_RED : PEN_GREEN);
        snprintf(buf, sizeof(buf), "%d", ts->volume);
        ui_text(x, bar.y + vu_h + 3, PEN_BLACK, -1, buf);
        m.x = x; m.y = bar.y + vu_h + fh + 6; m.w = fw * 2; m.h = bh;
        so = m; so.x += m.w + 1;
        {
            int muted = ts->mute, sol = (solo_mask >> t) & 1;
            int nm = ui_toggle(m, "M", muted), ns = ui_toggle(so, "S", sol);
            if (ns != sol) {
                int k;
                if (ns) solo_mask |= (uint64_t)1 << t; else solo_mask &= ~((uint64_t)1 << t);
                app_lock();
                for (k = 0; k < MAX_TRACKS; k++) s->track[k].mute = solo_mask ? !((solo_mask >> k) & 1) : 0;
                app_unlock();
            } else if (nm != muted) { app_lock(); ts->mute = (uint8_t)nm; app_unlock(); }
        }
        {   /* E lit: the track goes to the song echo */
            Rect ec = so;
            int on = !ts->no_echo, now;
            ec.x += so.w + 1;
            now = ui_toggle(ec, "E", on);
            if (now != on) { app_lock(); ts->no_echo = (uint8_t)!now; app.mix.v[t].dry = ts->no_echo; app_unlock(); app_set_modified(1); }
        }
        /* pan */
        {
            Rect pr = { x, m.y + bh + 3, colw - fw, bh };
            int p = ts->pan;
            ui_fill(pr.x, pr.y, pr.w, pr.h, PEN_ED_BG);
            ui_bevel(pr.x, pr.y, pr.w, pr.h, 1);
            ui_vline(pr.x + pr.w / 2, pr.y + 1, pr.h - 2, PEN_DARK);
            ui_fill(pr.x + (p + 16) * (pr.w - 4) / 32, pr.y + 2, 4, pr.h - 4, PEN_CURSOR);
            if (ui_in.down && ui_hit(pr)) {
                p = (ui_in.mx - pr.x) * 32 / pr.w - 16;
                if (p < -16) p = -16;
                if (p > 16) p = 16;
                if (p != ts->pan) { ts->pan = (int8_t)p; app_set_modified(1); }
                ui_in.consumed = 1;
            }
        }
    }
    /* quality row: interpolation (program setting), OctaMED 5-8 channel halving (song) */
    {
        static const char *qn[] = { "Quality: Nearest", "Quality: Linear", "Quality: Cubic", "Quality: Sinc" };
        int y = r.y + r.h - 3 * (bh + 4), on;
        Rect qb = { r.x + 4, y, 18 * fw, bh }, hb = { qb.x + qb.w + fw, y, 14 * fw, bh }, ob = { hb.x + hb.w + fw, y, 13 * fw, bh };
        if (ui_button(qb, qn[app.interp & 3])) {
            app.interp = (app.interp + 1) % 4;
            app_lock(); app.mix.interp = app.interp; app_unlock();
            prefs_save();
        }
        on = ui_toggle(hb, "Halve 5-8ch", (s->flags & SONGF_MED_HALVE) != 0);
        if (on != ((s->flags & SONGF_MED_HALVE) != 0)) {
            app_lock(); if (on) s->flags |= SONGF_MED_HALVE; else s->flags &= ~SONGF_MED_HALVE; app_unlock();
            app_set_modified(1);
        }
        on = ui_toggle(ob, "OctaMED mix", (s->flags & SONGF_MED_MIX) != 0);
        if (on != ((s->flags & SONGF_MED_MIX) != 0)) {
            app_lock(); if (on) s->flags |= SONGF_MED_MIX; else s->flags &= ~SONGF_MED_MIX; app_unlock();
            app_set_modified(1);
        }
    }
    /* echo row (OctaMED SoundStudio mix echo, saved with the song) */
    {
        static const char *et[] = { "Echo: Off", "Echo: Normal", "Echo: Cross", "Echo: SNES" };
        static char ms_id;
        int y = r.y + r.h - 2 * (bh + 4), v;
        long ms = s->echo_ms;
        int ch = 0, dx = s->echo_type == 3 ? 9 : 0;    /* room for Fb */
        Rect eb = { r.x + 4, y, 14 * fw, bh };
        if (ui_button(eb, et[s->echo_type % 4])) { s->echo_type = (uint8_t)((s->echo_type + 1) % 4); ch = 1; }
        if (s->echo_type == 3) {           /* the SNES echo: volume and feedback instead of depth */
            v = s->echo_level;
            if (ui_spin(eb.x + eb.w + fw, y, "Level", 6, &v, 0, 255, NULL)) { s->echo_level = (uint8_t)v; ch = 1; }
            v = s->echo_fb;
            if (ui_spin(eb.x + eb.w + 20 * fw, y, "Fb", 3, &v, -120, 120, NULL)) { s->echo_fb = (int8_t)v; ch = 1; }
        } else {
            v = s->echo_depth;
            if (ui_spin(eb.x + eb.w + fw, y, "Depth", 6, &v, 1, 6, NULL)) { s->echo_depth = (uint8_t)v; ch = 1; }
        }
        ui_text(eb.x + eb.w + (24 + dx) * fw, y + 3, PEN_BLACK, -1, "ms");
        if (ui_int_field((Rect){ eb.x + eb.w + (27 + dx) * fw, y, 6 * fw, bh }, &ms_id, &ms, 1, MIX_ECHO_MAX_MS)) { s->echo_ms = (uint16_t)ms; ch = 1; }
        v = s->med_sep;
        if (ui_spin(eb.x + eb.w + (35 + dx) * fw, y, "Sep", 4, &v, -4, 4, "%+d")) {
            s->med_sep = (int8_t)v;
            app_lock(); mixer_set_med_sep(&app.mix, v); app_unlock();
            app_set_modified(1);
        }
        if (ch) {
            app_lock(); mixer_set_echo_levels(&app.mix, s->echo_level, s->echo_fb, s->echo_fir);
            mixer_set_echo(&app.mix, s->echo_type, s->echo_depth, s->echo_ms); app_unlock();
            app_set_modified(1);
        }
    }
    /* bottom row: pages, master, gain */
    {
        int y = r.y + r.h - bh - 4, v;
        x = r.x + 4;
        if (s->tracks > ncols) {
            Rect pb = { x, y, fw * 3 + 4, bh };
            if (ui_button(pb, "<")) mixer_first -= ncols;
            pb.x += pb.w + 2;
            if (ui_button(pb, ">")) mixer_first += ncols;
            x = pb.x + pb.w + fw;
        }
        v = s->master_vol;
        if (ui_spin(x, y, "Master", 7, &v, 0, 64, NULL)) { s->master_vol = v; app_lock(); app.mix.master = v; app_unlock(); app_set_modified(1); }
        v = s->mix_gain;
        if (ui_spin(x + 25 * fw, y, "Gain%", 6, &v, 1, 800, NULL)) { s->mix_gain = (uint16_t)v; app_lock(); app.mix.gain = v; app_unlock(); app_set_modified(1); }
        v = app.mix.stereo_sep;
        if (ui_spin(x + 45 * fw, y, "Stereo", 7, &v, 0, 16, NULL)) { app_lock(); app.mix.stereo_sep = v; app_unlock(); }
    }
}

DWin win_mixer = { "mixer", "Mixer", 0, 0, 0, 0, 30, 54, 70, 24, 56, 15, 0, 1, mixer_draw, NULL, NULL, NULL };

/* ---------------- for the menus ---------------- */
int app_fullscreen(void) { return window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0; }
void app_toggle_fullscreen(void) { if (window) SDL_SetWindowFullscreen(window, !app_fullscreen()); }
void app_save_prefs(void) { prefs_save(); }

void app_about(void)
{
    snprintf(pending_report, sizeof(pending_report),
             "IlaMED %s\nOctaMED-style tracker for Linux and Windows\n"
             "with arcade sound chip sample creation.\n\n"
             "FM cores: ymfm (BSD-3, Aaron Giles)\n"
             "PSG cores: emu2149, emu76489 (MIT, M. Okazaki)\n"
             "SNES: snes_spc (LGPL, Shay Green)\n"
             "License: GPL-2.0-or-later\n\nAudio: %s",
             ILA_DESKTOP_VERSION, app.audio_ok ? "ok" : "not available");
}

/* ---------------- main loop ---------------- */
static int global_key(const SDL_KeyboardEvent *e)
{
    int ctrl = (e->mod & SDL_KMOD_CTRL) != 0, shift = (e->mod & SDL_KMOD_SHIFT) != 0;
    if (e->scancode == SDL_SCANCODE_F11) { app_toggle_fullscreen(); return 1; }
    if (!ctrl) return 0;
    switch (e->scancode) {
    case SDL_SCANCODE_O: app_request_load(); return 1;
    case SDL_SCANCODE_S: app_request_save(shift); return 1;
    case SDL_SCANCODE_N: if (app_ask_discard(DISCARD_NEW, NULL)) app_new_song(); return 1;
    case SDL_SCANCODE_E: win_open(&win_export); return 1;
    case SDL_SCANCODE_Q: if (app_ask_discard(DISCARD_QUIT, NULL)) app.quit = 1; return 1;
    case SDL_SCANCODE_1: win_toggle(&win_main); return 1;
    case SDL_SCANCODE_2: win_toggle(&win_tracker); return 1;
    case SDL_SCANCODE_3: win_toggle(&win_instr); return 1;
    case SDL_SCANCODE_4: win_toggle(&win_chiplab); return 1;
    case SDL_SCANCODE_5: win_toggle(&win_vgm); return 1;
    case SDL_SCANCODE_6: win_toggle(&win_seq); return 1;
    case SDL_SCANCODE_7: win_toggle(&win_mixer); return 1;
    case SDL_SCANCODE_8: win_toggle(&win_sample); return 1;
    case SDL_SCANCODE_9: win_toggle(&win_synth); return 1;
    case SDL_SCANCODE_0: win_toggle(&win_midi); return 1;
    case SDL_SCANCODE_EQUALS: app_set_zoom(app.zoom + 1); return 1;
    case SDL_SCANCODE_MINUS: app_set_zoom(app.zoom - 1); return 1;
    default: return 0;
    }
}

static void present(void)
{
    SDL_UpdateTexture(texture, NULL, ui_pixels(), tex_w * 4);
    SDL_RenderClear(renderer);
    {
        SDL_FRect dst = { 0, 0, (float)(tex_w * app.zoom), (float)(tex_h * app.zoom) };
        SDL_RenderTexture(renderer, texture, NULL, &dst);
    }
    SDL_RenderPresent(renderer);
}

/* drawn over whatever the screen shows: the caller is busy and no frame runs */
void app_progress(const char *what, int percent)
{
    int fw = ui_fw(), fh = ui_fh(), w = 40 * fw, h = 3 * fh + 20, x, y, bar;
    char txt[8];
    if (!texture) return;
    ui_noclip();
    x = (tex_w - w) / 2; y = (tex_h - h) / 2;
    ui_fill(x, y, w, h, PEN_BG);
    ui_bevel(x, y, w, h, 0);
    ui_text(x + 8, y + 6, PEN_BLACK, -1, what);
    bar = (w - 18) * percent / 100;
    ui_bevel(x + 8, y + fh + 12, w - 16, fh + 4, 1);
    if (bar > 0) ui_fill(x + 9, y + fh + 13, bar, fh + 2, PEN_ACCENT);
    snprintf(txt, sizeof(txt), "%d%%", percent);
    ui_text(x + w / 2 - 2 * fw, y + 2 * fh + 20, PEN_BLACK, -1, txt);
    SDL_PumpEvents();
    present();
    if (getenv("ILA_PROGRESS_SNAPSHOT") && percent >= 50) {          /* automated tests */
        static int done;
        FILE *f = done ? NULL : fopen(getenv("ILA_PROGRESS_SNAPSHOT"), "wb");
        if (f) {
            int k, n = ui_w() * ui_h();
            const uint32_t *px = ui_pixels();
            fprintf(f, "P6\n%d %d\n255\n", ui_w(), ui_h());
            for (k = 0; k < n; k++) { unsigned char rgb[3] = { (unsigned char)(px[k] >> 16), (unsigned char)(px[k] >> 8), (unsigned char)px[k] }; fwrite(rgb, 1, 3, f); }
            fclose(f);
            done = 1;
        }
    }
}

static void frame(void)
{
    int ww, wh, w, h;
    SDL_GetWindowSizeInPixels(window, &ww, &wh);
    w = ww / app.zoom; h = wh / app.zoom;
    ui_init(w, h);
    if (!texture || tex_w != w || tex_h != h) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        tex_w = w; tex_h = h;
    }
    ui_noclip();
    ui_fill(0, 0, w, h, PEN_DARK);           /* screen backdrop */
    menu_mouse();            /* the menus take the mouse before the windows see it */
    win_mouse();
    win_draw_all();
    /* a right click nobody took stops the notes of the keys and the audition (the song plays on: Stop for it) */
    if (ui_in.rpressed && !ui_in.consumed) { app_lock(); player_jam_silence(&app.player); app_unlock(); }
    menu_draw();
    present();
    ui_in.pressed = ui_in.released = ui_in.rpressed = 0;
    ui_in.wheel = 0;
    ui_in.consumed = 0;
}

static Uint64 playstop_end;

int main(int argc, char **argv)
{
    int i, snap_frames = 0;
    const char *song_arg = NULL;
    memset(&app, 0, sizeof(app));
    app.octave = 2; app.step = 1; app.cur_instr = 1; app.follow = 1; app.font = 1; app.zoom = 1;
    app.rate = 44100;
    for (i = 1; i < argc; i++) song_arg = argv[i];

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    prefs_path();
    prefs_load();
    ui_set_font(app.font);
    app.lock = SDL_CreateMutex();
    req_lock = SDL_CreateMutex();
    app.song = song_new();
    if (!app.song || !mixer_init(&app.mix, app.rate, 1024)) { fprintf(stderr, "out of memory\n"); return 1; }
    app.mix.interp = app.interp;
    player_init(&app.player, app.song, &app.mix);

    if (!SDL_CreateWindowAndRenderer("IlaMED", app.win_w ? app.win_w : 1280, app.win_h ? app.win_h : 800,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (app.win_state == 1 ? SDL_WINDOW_MAXIMIZED : 0),
                                     &window, &renderer)) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    if (app.win_w) {        /* where it was at the last exit, if that place is still on a screen */
        SDL_Point c = { app.win_x + app.win_w / 2, app.win_y + 20 };
        if (SDL_GetDisplayForPoint(&c)) SDL_SetWindowPosition(window, app.win_x, app.win_y);
        if (app.win_state == 2) SDL_SetWindowFullscreen(window, 1);
        SDL_SyncWindow(window);     /* the size it really has, before the windows inside are placed */
    }
    SDL_SetRenderVSync(renderer, 1);
    {
        int ww, wh;
        SDL_GetWindowSizeInPixels(window, &ww, &wh);
        ui_init(ww / app.zoom, wh / app.zoom);
    }
    win_register(&win_main);
    win_register(&win_tracker);
    win_register(&win_mixer);
    win_register(&win_instr);
    win_register(&win_seq);
    win_register(&win_sample);
    win_register(&win_synth);
    win_register(&win_midi);
    win_register(&win_export);
    win_register(&win_chiplab);
    win_register(&win_vgm);
    win_register(&win_v2s);
    win_register(&win_assist);
    win_register(&win_compact);
    win_register(&win_finetune);
    win_register(&win_plugins);
    prefs_load_layout();
    if (!win_main.open) win_open(&win_main);
    if (!win_tracker.open) win_open(&win_tracker);
    menu_test_open(getenv("ILA_MENU"));

    {
        static const char *names[] = { "roms/qsound.zip", "roms/dl-1425.bin", "qsound.zip", "dl-1425.bin", NULL };
        const char *dirs[2];
        char *pref = SDL_GetPrefPath("IlaMED", "IlaMED");
        int d, k, found = 0;
        dirs[0] = SDL_GetBasePath(); dirs[1] = pref;
        for (d = 0; d < 2 && !found; d++)
            for (k = 0; names[k] && dirs[d] && !found; k++) {
                char p[1200];
                FILE *f;
                snprintf(p, sizeof(p), "%s%s", dirs[d], names[k]);
                if ((f = fopen(p, "rb")) != NULL) { fclose(f); found = vgmplay_load_qsound_rom(p); }
            }
        SDL_free(pref);
    }
    plugins_load();
    midi_init();
    audio_open();
    app_status("Ready");
    if (song_arg) app_load_song(song_arg);
    if (getenv("ILA_VGM_BATCH")) {          /* automated tests: "a.vgz;b.vgz" as if picked in the dialog */
        static char lst[4096];
        char *paths[64], *t;
        int n = 0;
        snprintf(lst, sizeof lst, "%s", getenv("ILA_VGM_BATCH"));
        for (t = strtok(lst, ";"); t && n < 64; t = strtok(NULL, ";")) paths[n++] = t;
        app_import_vgm_files(paths, n);
        if (getenv("ILA_REPORT_OUT")) { FILE *f = fopen(getenv("ILA_REPORT_OUT"), "w"); if (f) { fputs(pending_report, f); fclose(f); } }
    }
    update_title();
    /* automated tests: ILA_PLAYSTOP=seconds plays the song, stops, quits a second later */
    if (getenv("ILA_PLAYSTOP")) { playstop_end = SDL_GetTicks() + (Uint64)(atof(getenv("ILA_PLAYSTOP")) * 1000); app_play(PLAY_SONG); }

    while (!app.quit) {
        SDL_Event ev;
        int got = SDL_WaitEventTimeout(&ev, 15);
        while (got) {
            switch (ev.type) {
            case SDL_EVENT_QUIT: if (app_ask_discard(DISCARD_QUIT, NULL)) app.quit = 1; break;
            case SDL_EVENT_WINDOW_MOVED: case SDL_EVENT_WINDOW_RESIZED:
                /* the place and size it has when neither maximized nor full screen: the ones saved */
                if (!(SDL_GetWindowFlags(window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED))) {
                    SDL_GetWindowPosition(window, &app.win_x, &app.win_y);
                    SDL_GetWindowSize(window, &app.win_w, &app.win_h);
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                ui_in.mx = (int)(ev.motion.x * SDL_GetWindowPixelDensity(window) / app.zoom);
                ui_in.my = (int)(ev.motion.y * SDL_GetWindowPixelDensity(window) / app.zoom);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                ui_in.mx = (int)(ev.button.x * SDL_GetWindowPixelDensity(window) / app.zoom);
                ui_in.my = (int)(ev.button.y * SDL_GetWindowPixelDensity(window) / app.zoom);
                if (ev.button.button == SDL_BUTTON_LEFT) { ui_in.down = 1; ui_in.pressed = 1; }
                else if (ev.button.button == SDL_BUTTON_RIGHT) ui_in.rpressed = 1;
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (ev.button.button == SDL_BUTTON_LEFT) { ui_in.down = 0; ui_in.released = 1; }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                ui_in.wheel += ev.wheel.y > 0 ? 1 : ev.wheel.y < 0 ? -1 : 0;
                break;
            case SDL_EVENT_KEY_DOWN:
                if ((menu_is_open() || !ui_text_focused() || ev.key.scancode == SDL_SCANCODE_F10) && menu_key(&ev.key)) ;
                else if (ui_text_focused()) ui_text_key(&ev.key);
                else if (!global_key(&ev.key)) {
                    DWin *a = win_active();
                    if (!(a && a->key && a->key(a, &ev.key))) editor_key(&ev.key);
                }
                break;
            case SDL_EVENT_TEXT_INPUT:
                ui_text_input(ev.text.text);
                break;
            case SDL_EVENT_KEY_UP:
                /* the Chip Lab hears every release: the active window may have changed meanwhile */
                if (win_chiplab.keyup) win_chiplab.keyup(&win_chiplab, &ev.key);
                editor_key_up(&ev.key);
                break;
            case SDL_EVENT_DROP_FILE:
                if (ev.drop.data) {     /* a VGM or SID opens in the VGM editor: the song stays */
                    size_t n = strlen(ev.drop.data);
                    int vgm = n > 4 && (!SDL_strcasecmp(ev.drop.data + n - 4, ".vgm") || !SDL_strcasecmp(ev.drop.data + n - 4, ".vgz") ||
                                        !SDL_strcasecmp(ev.drop.data + n - 4, ".sid"));
                    if (vgm || app_ask_discard(DISCARD_DROP, ev.drop.data)) app_load_song(ev.drop.data);
                }
                break;
            }
            /* a click is handled in the frame it happened */
            if (ui_in.pressed || ui_in.released) break;
            got = SDL_PollEvent(&ev);
        }
        handle_requests();
        midi_in_handle();
        if (playstop_end && SDL_GetTicks() >= playstop_end) {
            if (app.player.mode != PLAY_STOP) { app_stop(); playstop_end += 1000; }
            else app.quit = 1;
        }
        frame();
        if (getenv("ILA_SNAPSHOT") && ++snap_frames == 20) {
            /* automated tests: dump our own framebuffer (PPM) and quit */
            FILE *f = fopen(getenv("ILA_SNAPSHOT"), "wb");
            if (f) {
                int k, n = ui_w() * ui_h();
                const uint32_t *px = ui_pixels();
                fprintf(f, "P6\n%d %d\n255\n", ui_w(), ui_h());
                for (k = 0; k < n; k++) { unsigned char rgb[3] = { (unsigned char)(px[k] >> 16), (unsigned char)(px[k] >> 8), (unsigned char)px[k] }; fwrite(rgb, 1, 3, f); }
                fclose(f);
            }
            app.quit = 1;
        }
        if (pending_report[0] && !getenv("ILA_SNAPSHOT")) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "IlaMED", pending_report, window);
            pending_report[0] = 0;
        }
    }

    if (app.audio) SDL_DestroyAudioStream(app.audio);
    midi_shutdown();
    plugins_unload();
    vgmed_shutdown();
    prefs_save();
    SDL_DestroyWindow(window);
    SDL_Quit();
    song_free(app.song);
    mixer_free(&app.mix);
    return 0;
}
