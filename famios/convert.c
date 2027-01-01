/* IlaMED for FamiOS - songs made from other things: SNES music (.spc), and VGM or VGZ turned into a module, whole or
 * "assisted" (IlaMED says what it would use, the limits are set in the parameters panel, the module is written as a
 * ProTracker .mod). The conversions take long and use deep stacks: they run in a process of their own (core_worker)
 * while the program waits, with the progress window for VGM. License: GPL-2.0-or-later */
#include <exec/types.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "core/core.h"
#include "core/core_params.h"
#include "core/core_progress.h"
#include "core/core_save.h"
#include "core/core_saveas.h"
#include "core/core_worker.h"
#include "ilamed.h"
#include "ila_libc.h"
#include "fmt_mod.h"
#include "spc/spc.h"
#include "vgm/v2s_assist.h"
#include "vgm/v2s_compact.h"
#include "vgm/vgm2song.h"

#define CONVERT_STACK (4 * WORKER_STACK)

struct Library *SocketBase;     /* core_worker.c names it; IlaMED opens no network */

static void tell_text(const char *title, const char *words)
{
    static char text[1400];
    copy_text(text, words, sizeof text);
    text_wrap(text, 64);
    ask_yes(asking(), title, text, "OK");
}

/* ---------------------------------------------------------------- SNES music */
struct SpcJob { Song *song; const UBYTE *data; ULONG size; char msg[256]; };

static LONG show_spc_percent(void *data)
{
    progress_work_step((ULONG)*(int *)data, 100);
    return 0;
}

static void spc_percent(void *ud, int percent)
{
    static int now;
    (void)ud;
    now = percent;
    worker_call_main(show_spc_percent, &now);
}

static LONG spc_job(void *data)
{
    struct SpcJob *const j = data;
    return spc_import_mem_progress(j->song, j->data, j->size, j->msg, sizeof j->msg, spc_percent, NULL);
}

Song *convert_spc(const UBYTE *d, ULONG size)
{
    static struct SpcJob j;
    LONG ok;
    j.song = song_new(), j.data = d, j.size = size, j.msg[0] = 0;
    if (!j.song) { say("There is not enough memory to convert."); return NULL; }
    say("Converting the SNES music: this takes a while...");
    progress_work_begin(app.screen, app.info, "Converting the SNES music");
    ok = worker_run(spc_job, &j, CONVERT_STACK, 0);
    if (progress_work_stopped()) ok = 0, copy_text(j.msg, "Stopped: the conversion was not kept.", sizeof j.msg);
    progress_work_end();
    if (ok != 1) {
        song_free(j.song);
        tell_text("IlaMED - SNES music", ok < 0 || !j.msg[0] ? "The conversion could not run: memory may be short." : j.msg);
        say("Nothing was opened.");
        return NULL;
    }
    say(j.msg);
    return j.song;
}

/* ---------------------------------------------------------------- VGM */
static const VgmFile *vgm;
static V2SOptions options;
static V2SReport report;
static V2SPlan plan, want;
static ModWarnings warnings;
static IlaBuf module;
static Song *song;
static char message[512];

static LONG show_percent(void *data)
{
    progress_work_step((ULONG)*(int *)data, 100);
    return 0;
}

static void percent_made(void *ud, int percent)
{
    static int now;
    (void)ud;
    now = percent;
    worker_call_main(show_percent, &now);
}

static LONG plain_job(void *data) { (void)data; return vgm_to_song(vgm, &options, song, &report); }
static const V2COptions *columns;
static V2CReport compacted;
static LONG compact_job(void *data) { (void)data; return v2s_compact(vgm, &options, columns, song, &report, &compacted); }
static LONG propose_job(void *data) { (void)data; return v2s_assist_propose(vgm, &options, song, &plan, message, sizeof message); }
static LONG apply_job(void *data)
{
    (void)data;
    return v2s_assist_apply(vgm, &options, &plan, &want, song, &module, &warnings, message, sizeof message);
}

/* Stop (or Esc) cannot break into the conversion, which goes on to its end: what it made is then thrown away */
static int stopped;
static int run(WorkerJob *job, const char *title)
{
    LONG ok;
    progress_work_begin(app.screen, app.info, title);
    ok = worker_run(job, NULL, CONVERT_STACK, 0);
    stopped = progress_work_stopped();
    progress_work_end();
    return ok == 1 && !stopped;
}

/* The VGM stays in the project, as in the other versions. */
static void keep_vgm(void)
{
    IlaBuf b;
    buf_init(&b);
    if (!vgm_write(vgm, &b) || b.error) { buf_free(&b); return; }
    ila_free(song->vgm_data);
    song->vgm_data = b.data, song->vgm_size = b.size;      /* the song owns it now */
}

static void field(struct ParamField *f, const char *name, const char *unit, const char *help, LONG least, LONG most,
                  LONG proposed, LONG value)
{
    f->name = name, f->unit = unit, f->help = help;
    f->least = least, f->most = most;
    f->first = proposed < least ? least : proposed > most ? most : proposed;     /* Reset: what IlaMED would use */
    f->value = value < least ? least : value > most ? most : value;
    f->log = 0;
}

/* The proposal in the panel; true when the person accepted values that were then converted. */
static int assisted(void)
{
    static struct ParamPanel panel;
    static char intro[200];
    char *const end = intro + sizeof intro;
    char *p;
    int refitted = 0;
    if (!run(propose_job, "Looking at the VGM")) {
        if (stopped) return 0;
        tell_text("IlaMED - Assisted conversion", message[0] ? message : "The conversion could not run: memory may be short.");
        return 0;
    }
    want = plan;
    if (want.channels > 4) want.channels = 4;             /* a ProTracker MOD */
    if (want.patterns > V2S_MOD_MAX_PATTERNS) {           /* a MOD holds 100: the tempo is lowered, in sight */
        want.patterns = V2S_MOD_MAX_PATTERNS;
        v2s_assist_fit(&plan, &want);
    }
    for (;;) {
        p = add_number(add_text_room(intro, end, "I would use BPM "), (ULONG)plan.bpm);
        p = add_number(add_text_room(p, end, ", speed "), (ULONG)plan.tpl);
        p = add_number(add_text_room(p, end, ", "), (ULONG)plan.patterns);
        p = add_number(add_text_room(p, end, " patterns, "), (ULONG)plan.channels);
        p = add_number(add_text_room(p, end, " channels, "), (ULONG)plan.max_kb);
        p = add_text_room(p, end, " KB.");
        if (refitted || ((want.bpm != plan.bpm || want.tpl != plan.tpl) && plan.patterns > V2S_MOD_MAX_PATTERNS))
            add_text_room(p, end, " Tempo set for the pattern limit.");
        bytes_fill(&panel, 0, sizeof panel);
        panel.title = "Assisted conversion";
        panel.intro = intro;
        panel.button = "Convert";
        field(&panel.fields[0], "Tempo", "BPM", "Lower than proposed: a slower grid, fewer patterns, less timing detail", 32, 255, plan.bpm, want.bpm);
        field(&panel.fields[1], "Speed", "TPL", "Ticks per row", 1, 31, plan.tpl, want.tpl);
        field(&panel.fields[2], "Max patterns", NULL, "A MOD holds at most 100", 1, V2S_MOD_MAX_PATTERNS, plan.patterns, want.patterns);
        field(&panel.fields[3], "Max size", "KB", "Of the .mod file; 0 for any size", 0, 65535, plan.max_kb, want.max_kb);
        field(&panel.fields[4], "Channels", NULL, "4 = a ProTracker M.K.; fewer than the song's voices: they share channels", 1, MODEXP_MAX_CH, plan.channels, want.channels);
        panel.count = 5;
        if (!params_ask(app.screen, app.info, &panel)) return 0;
        want.bpm = (int)panel.fields[0].value, want.tpl = (int)panel.fields[1].value;
        want.patterns = (int)panel.fields[2].value, want.max_kb = (int)panel.fields[3].value;
        want.channels = (int)panel.fields[4].value;
        if (want.channels < plan.channels) {                /* said before converting */
            static char warn[300];
            char *q = add_number(add_text_room(warn, warn + sizeof warn, "The song has "), (ULONG)plan.channels);
            q = add_number(add_text_room(q, warn + sizeof warn, " voices: on "), (ULONG)want.channels);
            add_text_room(q, warn + sizeof warn, " channels they share them. A later note cuts the one before, chords become one sound, "
                                                  "and notes that do not fit are lost.");
            text_wrap(warn, 64);
            if (ask_yes(asking(), "IlaMED - Assisted conversion", warn, "Convert|Back") != 1) continue;
        }
        /* too many patterns at this tempo: lower it, in sight, as the other versions do when the limit is set */
        refitted = 0;
        if (v2s_assist_patterns(&plan, want.bpm, want.tpl) > want.patterns && v2s_assist_fit(&plan, &want)) {
            refitted = 1;
            continue;
        }
        bytes_fill(&warnings, 0, sizeof warnings);
        buf_free(&module);
        message[0] = 0;
        if (run(apply_job, "Converting the VGM")) return 1;
        if (stopped) return 0;
        tell_text("IlaMED - Assisted conversion", message[0] ? message : "The conversion could not run: memory may be short.");
        /* back to the panel: v2s_assist_apply has converted into the song, which it clears again each time */
    }
}

static int write_module(const char *path, void *data)
{
    (void)data;
    return save_whole(path, module.data, module.size, NULL);
}

static void save_module(const char *drawer)
{
    static struct SaveAsKind kind = {"Save the converted module", "#?.mod", ".mod", NULL, NULL, 1};
    static char path[PATH_BYTES], report_text[MODEXP_MAX_WARN * 100 + 600];
    char *p, *const end = report_text + sizeof report_text;
    int done, i;
    kind.untitled = "converted.mod";
    kind.drawer = drawer;
    path[0] = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_module, NULL);
    p = add_text_room(report_text, end, done == SAVEAS_SAVED ? "The module is saved.\n" :
                      done == SAVEAS_FAILED ? "The module could NOT be saved.\n" : "The module was not saved.\n");
    p = add_text_room(add_text_room(p, end, message), end, "\n");
    for (i = 0; i < warnings.count && i < MODEXP_MAX_WARN; ++i)
        p = add_text_room(add_text_room(add_text_room(p, end, "- "), end, warnings.msg[i]), end, "\n");
    text_wrap(report_text, 70);
    ask_yes(asking(), "IlaMED - Assisted conversion", report_text, "OK");
}

/* The VGM the view holds, converted with the options the view set, plainly or assisted: the song given back (NULL:
 * nothing was made). The assisted way also saves the .mod, in drawer, once the song is in the window
 * (convert_vgm_save). */
static int mod_waiting;

Song *convert_vgm(const VgmFile *file, const V2SOptions *given, int assisted_way)
{
    int ok;
    mod_waiting = 0;
    vgm = file;
    options = *given;
    options.progress = percent_made;
    song = song_new();
    if (!song) { say("There is not enough memory to convert."); return NULL; }
    message[0] = 0;
    if (!assisted_way) {
        report.msg[0] = 0;
        ok = run(plain_job, "Converting the VGM");
        if (!ok) tell_text("IlaMED - VGM", stopped ? "Stopped: the conversion was not kept." : report.msg[0] ? report.msg : "The conversion could not run: memory may be short.");
        else say(report.msg);
    } else {
        ok = assisted();
        mod_waiting = ok;
    }
    if (ok) keep_vgm();
    if (ok) return song;
    song_free(song);
    buf_free(&module);
    say("Nothing was converted.");
    return NULL;
}

/* The compact module: the same, with the columns the view chose. */
Song *convert_vgm_compact(const VgmFile *file, const V2SOptions *given, const V2COptions *c, char *msg, int size)
{
    int ok;
    mod_waiting = 0;
    vgm = file, columns = c;
    options = *given;
    options.progress = percent_made;
    song = song_new();
    if (!song) { say("There is not enough memory to convert."); return NULL; }
    report.msg[0] = 0;
    ok = run(compact_job, "Making the compact module");
    copy_text(msg, stopped ? "Stopped: the compact module was not kept." : report.msg[0] ? report.msg : "The conversion could not run: memory may be short.", (ULONG)size);
    if (ok) { keep_vgm(); say(msg); return song; }
    tell_text("IlaMED - Compact module", msg);
    song_free(song);
    say("Nothing was converted.");
    return NULL;
}

void convert_vgm_save(const char *drawer)
{
    if (!mod_waiting) return;
    mod_waiting = 0;
    save_module(drawer);
    buf_free(&module);
}

/* ---------------------------------------------------------------- several VGM files, a song each
 * Each file is read and converted in the worker (the long part, with the progress window); the converted song is
 * added to the project on the main process, under the sound's lock with the player stopped, because a shared
 * instrument may be rendered again there (core/vgm/v2s_batch.c). */
static char *add_dec(char *to, ULONG v)
{
    char d[12];
    int n = 0;
    do d[n++] = (char)('0' + v % 10), v /= 10; while (v);
    while (n) *to++ = d[--n];
    *to = 0;
    return to;
}
static char *add_words(char *to, const char *w) { while (*w) *to++ = *w++; *to = 0; return to; }

struct BatchJob {
    char (*paths)[PATH_BYTES];
    int n, k, done, failed, shared, first;
    Song *one;                  /* the file being added */
    V2SReport rep;
    char text[1400];
    LONG len;
};

static void batch_append(struct BatchJob *j, const char *a, const char *b)
{
    while (*a && j->len + 2 < (LONG)sizeof j->text) j->text[j->len++] = *a++;
    while (b && *b && j->len + 2 < (LONG)sizeof j->text) j->text[j->len++] = *b++;
    j->text[j->len] = 0;
}

static LONG batch_add_main(void *data)          /* on the main process */
{
    struct BatchJob *const j = data;
    LONG v;
    int sh = 0, at;
    audio_lock();
    player_stop(&app.player);
    for (v = 0; v < MIX_VOICES; ++v) mixer_stop(&app.mix, (int)v);
    at = v2s_add_to_project(app.song, j->one, options.render_rate, &sh);
    audio_unlock();
    if (at < 0) { j->failed++; batch_append(j, "FAILED (the project is full): ", (const char *)FilePart((STRPTR)j->paths[j->k])), batch_append(j, "\n", NULL); }
    else { if (j->first < 0) j->first = at; j->done++; j->shared += sh; }
    return at >= 0;
}

static LONG show_batch_step(void *data)
{
    const ULONG *const at = data;
    progress_work_step(at[0], at[1]);
    return 0;
}

static struct BatchJob *g_batch;
static void batch_percent(void *ud, int percent)
{
    static ULONG now[2];
    (void)ud;
    now[0] = (ULONG)(g_batch->k * 100 + percent), now[1] = (ULONG)g_batch->n * 100;
    worker_call_main(show_batch_step, now);
}

/* the file is read by the program's own process, as for the other conversions: the worker only converts */
static struct { const char *path; uint8_t *data; uint32_t size; } reading;
static LONG read_main(void *data)
{
    (void)data;
    reading.data = ila_load_file(reading.path, &reading.size);
    return reading.data != NULL;
}

/* the file linked to the project (on the main process: the project is the sound's too) */
static struct { const char *path; const uint8_t *d; uint32_t size; } linking;
static LONG link_main(void *data)
{
    (void)data;
    return v2s_source_add(app.song, linking.path, linking.d, linking.size, (int)vgm_conv_keep);
}

static LONG batch_job(void *data)
{
    struct BatchJob *const j = data;
    for (j->k = 0; j->k < j->n; j->k++) {
        const char *const path = j->paths[j->k];
        uint32_t size;
        uint8_t *d;
        reading.path = path, reading.data = NULL, reading.size = 0;
        worker_call_main(read_main, NULL);
        d = reading.data, size = reading.size;
        static VgmFile v;
        static char err[96];
        if (!d) { j->failed++; batch_append(j, "FAILED (cannot read): ", (const char *)FilePart((STRPTR)path)), batch_append(j, "\n", NULL); continue; }
        if (!vgm_parse(&v, d, size, err, sizeof err)) {
            ila_free(d);
            j->failed++; batch_append(j, "FAILED (not a VGM): ", (const char *)FilePart((STRPTR)path)), batch_append(j, "\n", NULL);
            continue;
        }
        linking.path = path, linking.d = d, linking.size = size;
        options.src_vgm = (int)worker_call_main(link_main, NULL);
        ila_free(d);
        j->one = song_new();
        if (!j->one) { vgm_free(&v); j->failed++; batch_append(j, "FAILED (memory): ", (const char *)FilePart((STRPTR)path)), batch_append(j, "\n", NULL); continue; }
        if (!vgm_to_song(&v, &options, j->one, &j->rep)) {
            j->failed++; batch_append(j, "FAILED: ", (const char *)FilePart((STRPTR)path)), batch_append(j, " - ", j->rep.msg), batch_append(j, "\n", NULL);
        } else {
            if (!v.title[0]) {          /* no GD3 title: the file name without its extension */
                char *dot;
                copy_text(j->one->name, (const char *)FilePart((STRPTR)path), sizeof j->one->name);
                dot = j->one->name;
                while (*dot) ++dot;
                while (dot > j->one->name && *dot != '.') --dot;
                if (dot > j->one->name) *dot = 0;
            }
            worker_call_main(batch_add_main, j);
        }
        song_free(j->one);
        j->one = NULL;
        vgm_free(&v);
    }
    return 1;
}

void convert_vgm_batch(char (*paths)[PATH_BYTES], int n)
{
    static struct BatchJob j;
    static char line[160];
    int i, instruments = 0;
    if (n <= 0) return;
    bytes_fill(&j, 0, sizeof j);
    j.paths = paths, j.n = n, j.first = -1;
    g_batch = &j;
    v2s_defaults(&options);
    options.quality = (int)vgm_conv_quality;
    options.keep_vgm = (int)vgm_conv_keep;
    options.short_pcm = (int)vgm_conv_short;
    options.progress = batch_percent;
    audio_select_song(app.song->cur_song);      /* the player stops (and starts again on the same song) */
    progress_work_begin(app.screen, app.info, "Converting the VGM files");
    worker_run(batch_job, &j, CONVERT_STACK, 0);
    progress_work_end();
    for (i = 1; i <= MAX_INSTR; i++) instruments += app.song->instr[i].type != INST_EMPTY || app.song->instr[i].smp.length;
    {
        char *p = line;
        p = add_dec(p, (ULONG)j.done), p = add_words(p, " of "), p = add_dec(p, (ULONG)n);
        p = add_words(p, " files converted into songs ("), p = add_dec(p, (ULONG)song_count(app.song));
        p = add_words(p, " songs in the project). "), p = add_dec(p, (ULONG)j.shared);
        p = add_words(p, " instruments shared between songs, "), p = add_dec(p, (ULONG)instruments);
        add_words(p, " in the project.");
    }
    batch_append(&j, line, NULL);
    if (j.done) song_imported(j.first);
    tell_text("IlaMED - VGM files to songs", j.text);
}
