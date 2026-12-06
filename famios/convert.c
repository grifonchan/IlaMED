/* IlaMED for FamiOS - songs made from other things: SNES music (.spc), and VGM or VGZ turned into a module, whole or
 * "assisted" (IlaMED says what it would use, the limits are set in the parameters panel, the module is written as a
 * ProTracker .mod). The conversions take long and use deep stacks: they run in a process of their own (core_worker)
 * while the program waits, with the progress window for VGM. License: GPL-2.0-or-later */
#include <exec/types.h>
#include <proto/exec.h>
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

#define CONVERT_STACK (4 * WORKER_STACK)

struct Library *SocketBase;     /* core_worker.c names it; IlaMED opens no network */

static void tell_text(const char *title, const char *words)
{
    static char text[1400];
    copy_text(text, words, sizeof text);
    text_wrap(text, 64);
    ask_yes(app.window, title, text, "OK");
}

/* ---------------------------------------------------------------- SNES music */
struct SpcJob { Song *song; const UBYTE *data; ULONG size; char msg[256]; };

static LONG spc_job(void *data)
{
    struct SpcJob *const j = data;
    return spc_import_mem(j->song, j->data, j->size, j->msg, sizeof j->msg);
}

Song *convert_spc(const UBYTE *d, ULONG size)
{
    static struct SpcJob j;
    LONG ok;
    j.song = song_new(), j.data = d, j.size = size, j.msg[0] = 0;
    if (!j.song) { say("There is not enough memory to convert."); return NULL; }
    say("Converting the SNES music: this takes a while...");
    ok = worker_run(spc_job, &j, CONVERT_STACK, 0);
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
static VgmFile vgm;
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

static LONG plain_job(void *data) { (void)data; return vgm_to_song(&vgm, &options, song, &report); }
static LONG propose_job(void *data) { (void)data; return v2s_assist_propose(&vgm, &options, song, &plan, message, sizeof message); }
static LONG apply_job(void *data)
{
    (void)data;
    return v2s_assist_apply(&vgm, &options, &plan, &want, song, &module, &warnings, message, sizeof message);
}

static int run(WorkerJob *job, const char *title)
{
    LONG ok;
    progress_work_begin(app.screen, app.info, title);
    ok = worker_run(job, NULL, CONVERT_STACK, 0);
    progress_work_end();
    return ok == 1;
}

/* The VGM stays in the project, as in the other versions. */
static void keep_vgm(void)
{
    IlaBuf b;
    buf_init(&b);
    if (!vgm_write(&vgm, &b) || b.error) { buf_free(&b); return; }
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
        tell_text("IlaMED - Assisted conversion", message[0] ? message : "The conversion could not run: memory may be short.");
        return 0;
    }
    want = plan;
    if (want.patterns > V2S_MOD_MAX_PATTERNS) {           /* a MOD holds 100: the tempo is lowered, in sight */
        want.patterns = V2S_MOD_MAX_PATTERNS;
        v2s_assist_fit(&plan, &want);
    }
    for (;;) {
        p = add_number(add_text_room(intro, end, "I would use BPM "), (ULONG)plan.bpm);
        p = add_number(add_text_room(p, end, ", speed "), (ULONG)plan.tpl);
        p = add_number(add_text_room(p, end, ", "), (ULONG)plan.patterns);
        p = add_number(add_text_room(p, end, " patterns, "), (ULONG)plan.max_kb);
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
        panel.count = 4;
        if (!params_ask(app.screen, app.info, &panel)) return 0;
        want.bpm = (int)panel.fields[0].value, want.tpl = (int)panel.fields[1].value;
        want.patterns = (int)panel.fields[2].value, want.max_kb = (int)panel.fields[3].value;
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
    done = saveas_ask(app.window, &kind, path, sizeof path, write_module, NULL);
    p = add_text_room(report_text, end, done == SAVEAS_SAVED ? "The module is saved.\n" :
                      done == SAVEAS_FAILED ? "The module could NOT be saved.\n" : "The module was not saved.\n");
    p = add_text_room(add_text_room(p, end, message), end, "\n");
    for (i = 0; i < warnings.count && i < MODEXP_MAX_WARN; ++i)
        p = add_text_room(add_text_room(add_text_room(p, end, "- "), end, warnings.msg[i]), end, "\n");
    text_wrap(report_text, 70);
    ask_yes(app.window, "IlaMED - Assisted conversion", report_text, "OK");
}

/* A VGM or VGZ file: asked how, converted, and the song given back (NULL: nothing was made). The assisted way also
 * saves the .mod, in drawer, once the song is in the window (convert_vgm_save). */
static int mod_waiting;

Song *convert_vgm(const UBYTE *d, ULONG size)
{
    static char err[128], text[400];
    char *const end = text + sizeof text;
    int how, ok;
    mod_waiting = 0;
    bytes_fill(&vgm, 0, sizeof vgm);
    err[0] = 0;
    if (!vgm_parse(&vgm, d, size, err, sizeof err)) {
        tell_text("IlaMED - VGM", err[0] ? err : "This VGM file cannot be read.");
        return NULL;
    }
    add_text_room(add_text_room(add_text_room(text, end, "A VGM file: "), end, vgm.title[0] ? vgm.title : "no title"),
                  end, "\nTurn it into a module? The result is close, not exact.");
    how = ask_yes(app.window, "IlaMED - VGM to module", text, "Convert|Assisted|Cancel");
    song = how ? song_new() : NULL;
    if (!song) { vgm_free(&vgm); return NULL; }
    v2s_defaults(&options);
    options.progress = percent_made;
    message[0] = 0;
    if (how == 1) {
        report.msg[0] = 0;
        ok = run(plain_job, "Converting the VGM");
        if (!ok) tell_text("IlaMED - VGM", report.msg[0] ? report.msg : "The conversion could not run: memory may be short.");
        else say(report.msg);
    } else {
        ok = assisted();
        mod_waiting = ok;
    }
    if (ok) keep_vgm();
    vgm_free(&vgm);
    if (ok) return song;
    song_free(song);
    buf_free(&module);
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
