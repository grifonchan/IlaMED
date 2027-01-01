/* IlaMED for FamiOS - the VGM editor and the "VGM to module" choices, as one view (the other versions' two windows).
 *
 * The VGM's command stream is an event list (time, chip, port, register, value, channel, meaning), filtered by chip
 * and channel; an event can be changed, muted, duplicated or deleted; channels can be muted while listening; a range
 * A-B can be played in a loop. The VGM is played by IlaMED's chip cores through the song's mixer (so through the
 * sound system FamiOS gave the program: core_asio), and kept in the project (the .ilmd's VGMD chunk) or saved as
 * a .vgm. The second page chooses the channels, the row length and the sample rate, and converts.
 *
 * Every change to the events is a step of this view's own Undo (the events are not part of the song's snapshots):
 * Undo and Redo act on it while this view is shown.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <devices/inputevent.h>
#include <graphics/rastport.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_list.h"
#include "core/core_params.h"
#include "core/core_progress.h"
#include "core/core_saveas.h"
#include "core/core_save.h"
#include "core/core_worker.h"
#include "fmt_stream.h"
#include "ilamed.h"
#include "ila_libc.h"

static VgmFile vf;
static VgmPlayer vp;
static int loaded, player_on, dirty, follow = 1, hide_waits;
/* Three windows: the events (page 0), the VGM to module (1), the compact module (2); which one is the view at work. */
#define page (app.view == VIEW_COMPACT ? 2 : app.view == VIEW_MODULE ? 1 : 0)
static char vname[PATH_BYTES], vdrawer[PATH_BYTES];

enum { MAX_FILT = 24 };
static UBYTE filt_chip[MAX_FILT], filt_inst[MAX_FILT];
static char filt_name[MAX_FILT][24];
static int nfilt, fsel, chsel;                 /* 0 = all */
static ULONG *vis, nvis, vis_cap;
static LONG mark_a = -1, mark_b = -1;
static ULONG last_play_idx = (ULONG)-1;
static struct CoreList events, page_chans[2];
#define chans (page_chans[page == 2])       /* each window's own list of channels */
static int begun, keep_next;

/* the module page */
static V2SReport rep;
static UBYTE pick[V2S_MAX_CHAN];
static LONG row_ms10, conv_rate = 22050, auto_ms10;
LONG vgm_conv_short;                    /* V2SOptions.short_pcm: OKIM6295 phrases of at most 10 s */
LONG vgm_conv_quality;                  /* V2SOptions.quality: 0 faithful, 1 balanced, 2 compact (also for the batch) */
LONG vgm_conv_keep;                     /* 1: a copy of the VGM in the project (else linked by its path) */
static char src_path[PATH_BYTES];       /* the file loaded: a conversion links its samples to it */
static UBYTE *src_data;
static ULONG src_size;
static int src_edited;                  /* changed since it was loaded from or saved to its file */
static ULONG auto_rows;
static int ab_only;
static char cinfo[200];

/* the compact module's page: the channels on Paula's four (core/vgm/v2s_compact.c) */
static V2SReport co_rep;
static V2COptions co;
static LONG co_kb;
static char co_info[200];

/* ---------------------------------------------------------------- Undo of the events */
enum { STEPS = 12, STEP_BUDGET = 8 * 1024 * 1024 };
struct Step { VgmEvent *ev; ULONG nev; LONG loop_ev; };
static struct Step undo_s[STEPS], redo_s[STEPS];
static int n_undo, n_redo;

static void step_free(struct Step *s) { if (s->ev) ila_free(s->ev); s->ev = NULL; s->nev = 0; }
static int step_take(struct Step *s)
{
    s->ev = ila_alloc((vf.nev ? vf.nev : 1) * sizeof(VgmEvent));
    if (!s->ev) return 0;
    bytes_copy(s->ev, vf.ev, vf.nev * sizeof(VgmEvent));
    s->nev = vf.nev, s->loop_ev = vf.loop_ev;
    return 1;
}
static void steps_clear(void)
{
    int i;
    for (i = 0; i < n_undo; ++i) step_free(&undo_s[i]);
    for (i = 0; i < n_redo; ++i) step_free(&redo_s[i]);
    n_undo = n_redo = 0;
}
static void undo_push(void)
{
    int i;
    ULONG total = 0;
    for (i = 0; i < n_redo; ++i) step_free(&redo_s[i]);
    n_redo = 0;
    for (i = 0; i < n_undo; ++i) total += undo_s[i].nev * sizeof(VgmEvent);
    while (n_undo > 0 && (n_undo >= STEPS || total + vf.nev * sizeof(VgmEvent) > STEP_BUDGET)) {
        total -= undo_s[0].nev * sizeof(VgmEvent);
        step_free(&undo_s[0]);
        for (i = 1; i < n_undo; ++i) undo_s[i - 1] = undo_s[i];
        --n_undo;
    }
    if (step_take(&undo_s[n_undo])) ++n_undo;
}

/* ---------------------------------------------------------------- the events shown */
static int ev_visible(const VgmEvent *e)
{
    if (fsel > 0) {
        if (e->kind != VE_WRITE)
            return e->kind == VE_RAW && filt_chip[fsel - 1] == VC_YM2612 && e->op >= 0x80 && e->op <= 0x8F && (!chsel || chsel - 1 == 5);
        if (e->chip != filt_chip[fsel - 1] || e->inst != filt_inst[fsel - 1]) return 0;
        if (chsel && e->ch != chsel - 1) return 0;
        return 1;
    }
    if (hide_waits && e->kind == VE_WAIT) return 0;
    return 1;
}

static LONG cursor(void) { return events.chosen >= 0 && (ULONG)events.chosen < nvis ? events.chosen : -1; }

static void build_vis(void)
{
    ULONG i, keep = 0;
    LONG cur = cursor();
    if (cur >= 0) keep = vis[cur];
    nvis = 0;
    if (!loaded) return;
    if (vis_cap < vf.nev + 1) {
        ULONG *const n = ila_alloc((vf.nev + 1024) * sizeof(ULONG));
        if (!n) return;
        if (vis) ila_free(vis);
        vis = n, vis_cap = vf.nev + 1024;
    }
    for (i = 0; i < vf.nev; ++i)
        if (ev_visible(&vf.ev[i])) vis[nvis++] = i;
    cur = 0;
    while ((ULONG)cur + 1 < nvis && vis[cur] < keep) ++cur;
    events.chosen = nvis ? cur : -1;
}

static void build_filters(void)
{
    int c, i;
    nfilt = 0;
    for (c = 0; c < VC_COUNT && nfilt < MAX_FILT; ++c) {
        if (!loaded || !vf.clock[c]) continue;
        for (i = 0; i <= vf.dual[c] && nfilt < MAX_FILT; ++i) {
            char *p = add_text(filt_name[nfilt], vgm_chip_name((VgmChip)c));
            if (vf.dual[c]) add_number(add_text(p, " #"), (ULONG)(i + 1));
            filt_chip[nfilt] = (UBYTE)c, filt_inst[nfilt] = (UBYTE)i;
            ++nfilt;
        }
    }
    if (fsel > nfilt) fsel = 0;
}

static int sel_channels(void) { return fsel > 0 ? vgm_chip_channels((VgmChip)filt_chip[fsel - 1]) : 0; }

static char *add_time(char *to, ULONG t)
{
    const ULONG ms = (ULONG)((unsigned long long)t * 1000 / 44100);
    char *p = add_padded(to, ms / 60000, 2);
    p = add_padded(add_text(p, ":"), ms / 1000 % 60, 2);
    return add_padded(add_text(p, "."), ms % 1000, 3);
}

/* ---------------------------------------------------------------- the player */
static void player_close(void)
{
    if (!player_on) return;
    audio_lock();
    mixer_remove_stream(&app.mix, vgmplay_mix, &vp);
    vgmplay_close(&vp);
    audio_unlock();
    player_on = 0;
}

static int looked, proposed;             /* the VGM was looked at for the module, for the compact module */
static ULONG vgm_serial;                /* a new number each time the VGM shown is let go (another one comes) */
ULONG vged_serial(void) { return vgm_serial; }

static void vgm_close_all(void)
{
    ++vgm_serial;
    player_close();
    if (loaded) vgm_free(&vf);
    loaded = 0, dirty = 0;
    if (src_data) ila_free(src_data);
    src_data = NULL, src_size = 0, src_path[0] = 0, src_edited = 0;
    nvis = 0, mark_a = mark_b = -1, fsel = chsel = 0, rep.nchan = co_rep.nchan = 0, row_ms10 = 0;
    looked = proposed = 0;
    events.chosen = -1;
    steps_clear();
}

static void load_qsound_rom(void);
static int player_make(void)
{
    if (!loaded) return 0;
    load_qsound_rom();
    if (player_on) return 1;
    if (!vgmplay_open(&vp, &vf, (uint32_t)app.mix.rate)) { say("The VGM player could not start: memory may be short."); return 0; }
    audio_lock();
    player_on = mixer_add_stream(&app.mix, vgmplay_mix, &vp) >= 0;
    audio_unlock();
    if (!player_on) vgmplay_close(&vp);
    return player_on;
}

static void play_from_time(ULONG time, int range)
{
    if (!player_make()) return;
    if (playing()) play_stop();
    audio_lock();
    vp.loop_range = range;
    if (range && mark_a >= 0 && mark_b >= mark_a) {
        vp.start_idx = (ULONG)mark_a;
        vp.end_idx = (ULONG)mark_b + 1 <= vf.nev ? (ULONG)mark_b + 1 : vf.nev;
        time = vf.ev[mark_a].time;
    } else {
        vp.loop_range = 0;
        vp.end_idx = vf.nev;
    }
    vgmplay_start(&vp, time, -1);
    audio_unlock();
    say(range ? "VGM playing the range A-B." : "VGM playing.");
}

static void vgm_stop(void)
{
    if (!player_on) return;
    audio_lock();
    vgmplay_stop(&vp);
    audio_unlock();
    say("VGM stopped.");
}

int vged_playing(void) { return player_on && vp.playing; }
void vged_stop(void) { if (vged_playing()) vgm_stop(); }

/* ---------------------------------------------------------------- editing */
static void edited(void)
{
    dirty = 1, src_edited = 1;
    song_touched();
    if (player_on && vp.playing) vgmplay_seek(&vp, vgmplay_time(&vp));
    build_vis();
}

static void change_value(LONG delta, int absolute, LONG v)
{
    const LONG cur = cursor();
    VgmEvent *e;
    LONG nv, max;
    if (!loaded || cur < 0) return;
    e = &vf.ev[vis[cur]];
    if (e->kind != VE_WRITE && e->kind != VE_WAIT) return;
    max = e->kind == VE_WAIT ? 0x7fffffffL : (e->chip == VC_QSOUND ? 0xffff : 0xff);
    nv = absolute ? v : (LONG)e->val + delta;
    if (nv < 0) nv = 0;
    if (nv > max) nv = max;
    if ((ULONG)nv == e->val) return;
    undo_push();
    audio_lock();
    if (e->kind == VE_WAIT) {
        vgm_set_wait(&vf, vis[cur], (ULONG)nv);
        if (e->op != 0x61) e->op = 0x61;
    } else e->val = (ULONG)nv;
    edited();
    audio_unlock();
}

static void delete_events(void)
{
    const LONG cur = cursor();
    ULONG from, count;
    if (!loaded || cur < 0) return;
    if (mark_a >= 0 && mark_b >= mark_a) from = (ULONG)mark_a, count = (ULONG)(mark_b - mark_a + 1);
    else from = vis[cur], count = 1;
    if (count > 1) {
        static char q[64];
        add_text(add_number(add_text(q, "Delete "), count), " events?\n(Undo brings them back.)");
        if (ask_yes(asking(), PROGRAM_NAME, q, "Delete|Cancel") != 1) return;
    }
    undo_push();
    audio_lock();
    vgm_delete(&vf, from, count);
    mark_a = mark_b = -1;
    edited();
    audio_unlock();
}

static void duplicate_event(void)
{
    const LONG cur = cursor();
    VgmEvent e;
    if (!loaded || cur < 0) return;
    e = vf.ev[vis[cur]];
    if (e.kind == VE_RAW) { say("Data and stream commands cannot be duplicated."); return; }
    undo_push();
    audio_lock();
    vgm_insert(&vf, vis[cur] + 1, &e);
    edited();
    audio_unlock();
}

static void mute_event(void)
{
    const LONG cur = cursor();
    if (!loaded || cur < 0) return;
    undo_push();
    audio_lock();
    vf.ev[vis[cur]].flags ^= VEF_MUTED;
    audio_unlock();
    dirty = 1, src_edited = 1;
    song_touched();
    listview_draw(&events, app.window);
}

static void loop_here(void)
{
    const LONG cur = cursor();
    if (!loaded || cur < 0) return;
    undo_push();
    audio_lock();
    vf.loop_ev = (LONG)vis[cur];
    vgm_retime(&vf);
    audio_unlock();
    dirty = 1, src_edited = 1;
    song_touched();
    say("The loop point is here.");
}

static void value_asked(void)
{
    static struct ParamPanel panel;
    const LONG cur = cursor();
    const VgmEvent *e;
    if (!loaded || cur < 0) return;
    e = &vf.ev[vis[cur]];
    if (e->kind != VE_WRITE && e->kind != VE_WAIT) { say("This event has no value to set."); return; }
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Event value";
    panel.intro = e->kind == VE_WAIT ? "The wait's length, in samples at 44.1 kHz." : "The value written to the register.";
    panel.button = "Set";
    panel.fields[0].name = "Value", panel.fields[0].unit = NULL, panel.fields[0].help = "The new value";
    panel.fields[0].least = 0;
    panel.fields[0].most = e->kind == VE_WAIT ? 0x7fffffffL : (e->chip == VC_QSOUND ? 0xffff : 0xff);
    panel.fields[0].first = panel.fields[0].value = (LONG)e->val;
    panel.count = 1;
    if (params_ask(app.screen, app.info, &panel)) change_value(0, 1, panel.fields[0].value);
}

/* SID music: another song of the file, or another length (the file is played again) */
static void sid_song_asked(void)
{
    static struct ParamPanel panel;
    static char path[PATH_BYTES];
    uint32_t wl;
    uint8_t *w;
    if (!loaded || !vf.sid) return;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "SID song";
    panel.intro = "Which song of the SID file, and how many seconds of it are played.";
    panel.button = "Play it";
    panel.fields[0].name = "Song", panel.fields[0].unit = NULL, panel.fields[0].help = "The song of the file";
    panel.fields[0].least = 1, panel.fields[0].most = vf.sid_songs, panel.fields[0].first = panel.fields[0].value = vf.sid_song;
    panel.fields[1].name = "Length", panel.fields[1].unit = "s", panel.fields[1].help = "How long it is played";
    panel.fields[1].least = 1, panel.fields[1].most = VGM_SID_MAX_SECS, panel.fields[1].first = panel.fields[1].value = vf.sid_secs;
    panel.count = 2;
    if (!params_ask(app.screen, app.info, &panel)) return;
    w = vgm_sid_wrap(vf.sid, vf.sid_len, (int)panel.fields[0].value, (int)panel.fields[1].value, &wl);
    if (!w) { say("Not enough memory."); return; }
    copy_text(path, src_path, sizeof path);
    vged_load(path, w, wl);
    ila_free(w);
}

/* ---------------------------------------------------------------- Undo and Redo */
static void swap_in(struct Step *from, struct Step *keep_in)
{
    if (!step_take(keep_in)) { say("There is not enough memory for the step."); return; }
    audio_lock();
    ila_free(vf.ev);
    vf.ev = from->ev, vf.nev = vf.cap = from->nev, vf.loop_ev = from->loop_ev;
    from->ev = NULL, from->nev = 0;
    vgm_retime(&vf);
    mark_a = mark_b = -1;
    if (player_on && vp.playing) vgmplay_seek(&vp, vgmplay_time(&vp));
    audio_unlock();
}

int vged_can_undo(void) { return loaded && n_undo > 0; }
int vged_can_redo(void) { return loaded && n_redo > 0; }

static void draw_events(void)
{
    const int was = view_bind(VIEW_VGM);
    if (app.window) draw_view();
    view_unbind(was);
}

int vged_undo(void)
{
    if (!vged_can_undo() || n_redo >= STEPS) return 0;
    swap_in(&undo_s[n_undo - 1], &redo_s[n_redo]);
    if (!undo_s[n_undo - 1].ev) { ++n_redo; --n_undo; }
    dirty = 1, src_edited = 1;
    build_vis();
    draw_events();
    say("Undone (the VGM).");
    return 1;
}

int vged_redo(void)
{
    if (!vged_can_redo() || n_undo >= STEPS) return 0;
    swap_in(&redo_s[n_redo - 1], &undo_s[n_undo]);
    if (!redo_s[n_redo - 1].ev) { ++n_undo; --n_redo; }
    dirty = 1, src_edited = 1;
    build_vis();
    draw_events();
    say("Redone (the VGM).");
    return 1;
}

/* ---------------------------------------------------------------- the file, the project */
int vged_loaded(void) { return loaded; }
int vged_dirty(void) { return loaded && dirty; }

void vged_store_to_song(void)
{
    IlaBuf b;
    if (!loaded || !dirty) return;
    buf_init(&b);
    if (!vgm_write(&vf, &b) || b.error) { buf_free(&b); return; }
    if (app.song->vgm_data) ila_free(app.song->vgm_data);
    app.song->vgm_data = b.data, app.song->vgm_size = b.size;
    dirty = 0;
}

static void analyse(int keep_grid);
static void filters_reset(void)
{
    build_filters();
    build_vis();
    events.chosen = nvis ? 0 : -1;
    events.first = 0;
}

/* The QSound DSP ROM (Capcom's, not distributable: the user's own, MAME's qsound.zip or dl-1425.bin) in PROGDIR:roms/
 * or beside the program, looked for once; without it QSound is an approximation. */
static void load_qsound_rom(void)
{
    static const char *const paths[] = {"PROGDIR:roms/qsound.zip", "PROGDIR:roms/dl-1425.bin", "PROGDIR:qsound.zip",
                                        "PROGDIR:dl-1425.bin", NULL};
    static int tried;
    struct Process *const me = (struct Process *)FindTask(NULL);
    APTR const old = me->pr_WindowPtr;
    int i;
    if (tried) return;
    tried = 1;
    me->pr_WindowPtr = (APTR)-1;            /* no "insert volume" requester for a path that is not there */
    for (i = 0; paths[i]; ++i) {
        const BPTR l = Lock((CONST_STRPTR)paths[i], ACCESS_READ);
        if (!l) continue;
        UnLock(l);
        if (vgmplay_load_qsound_rom(paths[i])) break;
    }
    me->pr_WindowPtr = old;
}

/* A VGM or VGZ given by its bytes: kept in the view, shown. */
int vged_load(const char *path, const UBYTE *d, ULONG size)
{
    static char err[128];
    VgmFile fresh;
    err[0] = 0;
    load_qsound_rom();
    if (loaded && dirty &&
        ask_yes(asking(), PROGRAM_NAME, "The VGM in the editor was changed.\nOpen the other one and lose the changes?", "Open|Cancel") != 1)
        return 0;
    bytes_fill(&fresh, 0, sizeof fresh);
    if (!vgm_parse(&fresh, d, size, err, sizeof err)) {
        static char text[240];
        add_text(add_text(add_text(text, "This VGM cannot be read: "), err[0] ? err : "it is damaged"), ".");
        ask_yes(asking(), PROGRAM_NAME, text, "OK");
        return 0;
    }
    vgm_close_all();
    vf = fresh;
    loaded = 1;
    copy_text(vname, path, sizeof vname);
    copy_text(src_path, path, sizeof src_path);
    {   /* SID music: its song and length go with it (IlaMED's wrapper of the SID file) */
        uint32_t wl = 0;
        uint8_t *w = vf.sid && vgm_is_sid(d, size) ? vgm_sid_wrap(d, size, vf.sid_song, vf.sid_secs, &wl) : NULL;
        if (w) d = w, size = wl;
        if ((src_data = (UBYTE *)ila_alloc(size ? size : 1)) != NULL) { CopyMem((APTR)d, src_data, size); src_size = size; }
        if (w) ila_free(w);
    }
    copy_text(vdrawer, path, sizeof vdrawer);
    *(char *)PathPart((CONST_STRPTR)vdrawer) = 0;
    rep.nchan = co_rep.nchan = 0, looked = proposed = 0;
    filters_reset();
    views_stale(1UL << VIEW_VGM | 1UL << VIEW_MODULE | 1UL << VIEW_COMPACT);
    set_view(VIEW_VGM);
    say2("VGM: ", vf.title[0] ? vf.title : (const char *)FilePart((CONST_STRPTR)path));
    return 1;
}

void vged_keep_for_conversion(void) { keep_next = 1; }

/* A project opened or made: its VGM, if it holds one, is the editor's. */
void vged_song_changed(void)
{
    char err[96];
    if (keep_next) {        /* a conversion keeps the VGM it came from: it is the one shown already */
        keep_next = 0;
        if (loaded) { dirty = 0; return; }
    }
    vgm_close_all();
    if (app.song->vgm_data && app.song->vgm_size) {
        bytes_fill(&vf, 0, sizeof vf);
        if (vgm_parse(&vf, app.song->vgm_data, app.song->vgm_size, err, sizeof err)) {
            loaded = 1;
            copy_text(vname, "(project)", sizeof vname);
            vdrawer[0] = 0;
            filters_reset();
        }
    }
}

static int write_vgm(const char *path, void *data)
{
    IlaBuf b;
    int ok;
    (void)data;
    buf_init(&b);
    audio_lock();
    ok = vgm_write_vgm(&vf, &b);
    audio_unlock();
    ok = ok && !b.error && save_whole(path, b.data, b.size, NULL);
    if (ok) {                               /* a conversion now links its samples to this file */
        if (src_data) ila_free(src_data);
        src_data = NULL, src_size = 0, src_edited = 0;
        copy_text(src_path, path, sizeof src_path);
        if ((src_data = (UBYTE *)ila_alloc(b.size ? b.size : 1)) != NULL) { CopyMem(b.data, src_data, b.size); src_size = b.size; }
    }
    buf_free(&b);
    return ok;
}

static void save_vgm_asked(void)
{
    static struct SaveAsKind kind = {"Save the VGM as", "#?.vgm", ".vgm", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    int done;
    if (!loaded) return;
    safe_file_name(vf.title[0] ? vf.title : "Untitled", untitled, sizeof untitled - 6);
    add_text(untitled + text_length(untitled), ".vgm");
    kind.untitled = untitled;
    kind.drawer = vdrawer[0] ? vdrawer : NULL;
    path[0] = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_vgm, NULL);
    if (done == SAVEAS_FAILED) say("The VGM could not be saved: the disk may be full or write-protected.");
    else if (done == SAVEAS_SAVED) say2("VGM saved: ", (const char *)FilePart((CONST_STRPTR)path));
    else say("Not saved.");
}

/* the chips' own sound, to the VGM's end: a WAV (what 1) or a stream for the games, 4 bits (2) or 8 (3) */
static int export_what, export_made;
static char export_report[1000];

/* the bar of FamiOS' progress window; its Stop (or Esc) ends the export */
static int export_step(void *ud, int percent) { (void)ud; return progress_work_step((ULONG)percent, 100); }

static int write_export(const char *path, void *data)
{
    uint8_t *d = NULL;
    uint32_t n = 0;
    StreamReport r;
    char err[160], note[200];
    int ok;
    (void)data;
    progress_work_begin(app.screen, app.info, export_what == 1 ? "Exporting the VGM as a WAV" : "Exporting the VGM as a stream");
    progress_work_say("The chips play the VGM to its end...");
    stream_progress(export_step, NULL);
    audio_lock();
    ok = export_made = export_what == 1 ? wav_from_vgm(&vf, &d, &n, note, sizeof note, err, sizeof err)
                                        : stream_from_vgm(&vf, export_what == 2, &d, &n, &r, err, sizeof err);
    audio_unlock();
    stream_progress(NULL, NULL);
    progress_work_end();
    if (!ok) copy_text(export_report, err, sizeof export_report);
    else if (export_what == 1) { copy_text(export_report, note, sizeof export_report); add_text(export_report + text_length(export_report), ", 16 bits stereo at 44100 Hz"); }
    else stream_report_text(&r, export_report, sizeof export_report);
    ok = ok && save_whole(path, d, n, NULL);
    ila_free(d);
    return ok;
}

static void export_vgm_asked(void)
{
    static struct SaveAsKind wav = {"Export the VGM as a WAV", "#?.wav", ".wav", NULL, NULL, 1};
    static struct SaveAsKind st = {"Export the VGM as a stream", "#?.ilastream", ".ilastream", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    struct SaveAsKind *kind;
    int done;
    if (!loaded) return;
    export_what = ask_yes(asking(), "Export the VGM", "The chips' own sound, to the end of the VGM: a WAV (16 bits, 44100 Hz),\n"
                          "or a stream for the games (.ilastream, two channels for Paula, with the VGM's loop).",
                          "WAV|Stream, 4 bits|Stream, 8 bits|Cancel");
    if (export_what < 1 || export_what > 3) return;
    kind = export_what == 1 ? &wav : &st;
    vgm_stop();
    safe_file_name(vf.title[0] ? vf.title : "Untitled", untitled, sizeof untitled - 11);
    add_text(untitled + text_length(untitled), export_what == 1 ? ".wav" : ".ilastream");
    kind->untitled = untitled;
    kind->drawer = vdrawer[0] ? vdrawer : NULL;
    path[0] = 0;
    export_made = 1;
    export_report[0] = 0;
    say("Exporting...");
    done = saveas_ask(asking(), kind, path, sizeof path, write_export, NULL);
    if (done == SAVEAS_FAILED) {
        if (export_made) say("The file could not be written: the disk may be full or write-protected.");
        else say2("Not exported: ", export_report);
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    text_wrap(export_report, 70);
    say2("Exported: ", (const char *)FilePart((CONST_STRPTR)path));
    ask_yes(asking(), "Export the VGM", export_report, "OK");
}

/* ---------------------------------------------------------------- the module page */
struct AnalyseJob { V2SOptions o; };
static struct AnalyseJob aj;
static LONG analyse_job(void *data) { (void)data; return vgm_analyse(&vf, &aj.o, &rep); }

static ULONG row_of_field(void)
{
    return row_ms10 == auto_ms10 && auto_rows ? auto_rows : (ULONG)((unsigned long long)row_ms10 * 441 / 100);
}

static int picked(void)
{
    int i, n = 0;
    for (i = 0; i < rep.nchan; ++i) n += pick[i];
    return n;
}

static int marks(ULONG *s, ULONG *e)
{
    if (!loaded || mark_a < 0 || mark_b < mark_a) return 0;
    *s = vf.ev[mark_a].time;
    *e = (ULONG)mark_b + 1 < vf.nev ? vf.ev[mark_b + 1].time : vf.total_samples;
    return 1;
}

static void analyse(int keep_grid)
{
    int i, k;
    if (!loaded) { rep.nchan = 0; copy_text(cinfo, "No VGM loaded", sizeof cinfo); return; }
    looked = 1;
    v2s_defaults(&aj.o);
    if (ab_only) marks(&aj.o.start, &aj.o.end);
    if (keep_grid && row_ms10 > 0) aj.o.row_samples = row_of_field();
    else auto_rows = 0;
    say("Looking at the VGM...");
    worker_run(analyse_job, NULL, 4 * WORKER_STACK, 0);
    row_ms10 = (LONG)((unsigned long long)rep.row_samples * 10000 / 44100);
    if (!aj.o.row_samples) auto_rows = rep.row_samples, auto_ms10 = row_ms10;
    bytes_fill(pick, 0, sizeof pick);
    for (k = 0; k < MAX_TRACKS; ++k) {
        int best = -1;
        for (i = 0; i < rep.nchan; ++i)
            if (!pick[i] && rep.chan[i].notes && (best < 0 || rep.chan[i].notes > rep.chan[best].notes)) best = i;
        if (best < 0) break;
        pick[best] = 1;
    }
    {
        char *p = add_number(cinfo, (ULONG)rep.nchan);
        p = add_number(add_text(p, " channels, "), (ULONG)rep.notes);
        p = add_number(add_text(p, " notes, "), (ULONG)rep.samples);
        add_text(p, " PCM samples. Click a line to choose it (up to 64 tracks).");
    }
    say("Ready.");
}

static const char *chan_text(void *data, LONG row)
{
    static char text[80];
    char *p;
    (void)data;
    if (page == 2) {
        if (row < 0 || row >= co_rep.nchan) return "";
        v2s_compact_label(&co_rep, &co, (int)row, text, sizeof text);
        return text;
    }
    if (row < 0 || row >= rep.nchan) return "";
    p = add_text(text, pick[row] ? "[x] " : "[ ] ");
    p = add_text(p, rep.chan[row].name);
    p = add_text(p, "   ");
    p = add_number(p, (ULONG)rep.chan[row].notes);
    add_text(p, " notes");
    return text;
}

static void options_asked(void)
{
    static struct ParamPanel panel;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "VGM to module";
    panel.intro = "How the VGM is turned into rows and samples.";
    panel.button = "Set";
    panel.fields[0].name = "Row", panel.fields[0].unit = "0.1 ms", panel.fields[0].help = "The length of a row: the beat grid the notes are put on";
    panel.fields[0].least = 20, panel.fields[0].most = 100000, panel.fields[0].first = auto_ms10 > 0 ? auto_ms10 : 200;
    panel.fields[0].value = row_ms10 < 20 ? 200 : row_ms10;
    panel.fields[1].name = "Sample rate", panel.fields[1].unit = "Hz", panel.fields[1].help = "For the chips' sounds rendered as samples";
    panel.fields[1].least = 4000, panel.fields[1].most = 48000, panel.fields[1].first = 22050, panel.fields[1].value = conv_rate;
    panel.fields[1].log = 1;
    panel.fields[2].name = "Quality", panel.fields[2].unit = "|Faithful|Balanced|Compact";
    panel.fields[2].help = "Faithful: all at the sample rate, one sample per octave; Balanced: each at the lowest rate that holds its sound; Compact: up to 16000 Hz, one per two octaves";
    panel.fields[2].least = 0, panel.fields[2].most = 2, panel.fields[2].first = 0, panel.fields[2].value = vgm_conv_quality;
    panel.fields[3].name = "Keep VGM", panel.fields[3].unit = "|Linked|Copied";
    panel.fields[3].help = "Linked: the samples remember the VGM's file (found beside the project too); Copied: the VGM goes into the project (larger), for Resample";
    panel.fields[3].least = 0, panel.fields[3].most = 1, panel.fields[3].first = 0, panel.fields[3].value = vgm_conv_keep;
    panel.fields[4].name = "OKI phrases", panel.fields[4].unit = "|30 s|10 s";
    panel.fields[4].help = "The longest sample an OKIM6295 phrase becomes: 30 s for music played as long phrases (B.Rap Boys), 10 s for a smaller module. The compact conversions always take 10 s";
    panel.fields[4].least = 0, panel.fields[4].most = 1, panel.fields[4].first = 0, panel.fields[4].value = vgm_conv_short;
    panel.count = 5;
    if (!params_ask(app.screen, app.info, &panel)) return;
    row_ms10 = panel.fields[0].value;
    conv_rate = panel.fields[1].value;
    vgm_conv_quality = panel.fields[2].value;
    vgm_conv_keep = panel.fields[3].value;
    vgm_conv_short = panel.fields[4].value;
    analyse(1);
}

/* The conversion with the page's choices (NULL: none made), its samples linked to the VGM: a copy of it in the song
 * when copy (the fine tune view), else as Keep VGM says. *must_keep: the copy has to stay in the project (Keep VGM,
 * SID music, an edited VGM). */
static Song *convert_picked(int assisted_way, int copy, int *must_keep)
{
    V2SOptions o;
    Song *n;
    int i, keep;
    v2s_defaults(&o);
    if (ab_only) marks(&o.start, &o.end);
    o.row_samples = row_of_field();
    o.render_rate = (uint32_t)conv_rate;
    o.quality = (int)vgm_conv_quality;
    o.short_pcm = (int)vgm_conv_short;
    o.src_vgm = 1;
    o.use_pick = 1;
    for (i = 0; i < rep.nchan; ++i) o.pick[i] = pick[i];
    n = convert_vgm(&vf, &o, assisted_way);
    if (!n) return NULL;
    /* SID music: always a copy in the project (a path to the .sid alone would not say which song, how long) */
    keep = (int)vgm_conv_keep || !src_data || src_edited || vgm_is_sid(src_data, src_size);
    if (src_data && !src_edited) v2s_source_add(n, src_path, src_data, src_size, keep || copy);
    else {                                  /* an edited VGM is not the file any more: its copy is kept */
        IlaBuf b;
        buf_init(&b);
        if (vgm_write(&vf, &b) && !b.error) v2s_source_add(n, src_path, b.data, b.size, 1);
        buf_free(&b);
    }
    song_check_sources(n);                  /* not registered (no memory): no links */
    if (must_keep) *must_keep = keep;
    return n;
}

static void convert_now(int assisted_way)
{
    Song *n;
    static char source[PATH_BYTES];
    if (!loaded) return;
    if (!picked()) { say("Choose at least one channel."); return; }
    if (!may_lose_work()) return;
    copy_text(source, vname, sizeof source);
    n = convert_picked(assisted_way, 0, NULL);
    if (n) adopt_converted(n, source, 1);
}

/* Instrument fine tune: converted as Convert does, and the instruments shown one by one (view_finetune.c) before
 * anything goes into the song; the song open is asked about only at a Commit of the whole module. */
static void finetune_now(void)
{
    Song *n;
    int keep = 0;
    if (!loaded) return;
    if (!picked()) { say("Choose at least one channel."); return; }
    n = convert_picked(0, 1, &keep);
    if (n) finetune_begin(n, keep, vname);
}

/* ---------------------------------------------------------------- the compact module's page */
static struct AnalyseJob cj;
static LONG compact_propose_job(void *data) { (void)data; return v2s_compact_propose(&vf, &cj.o, &co_rep, &co); }

static void compact_options(V2SOptions *o)
{
    v2s_defaults(o);
    if (ab_only) marks(&o->start, &o->end);
    if (row_ms10 != auto_ms10) o->row_samples = row_of_field();      /* else a row of its own choice */
}

static void compact_propose(void)
{
    if (!loaded) return;
    proposed = 1;
    if (!looked) analyse(0);                /* its grid is the compact module's start */
    compact_options(&cj.o);
    bytes_fill(&co, 0, sizeof co);
    say("Looking for the fewest chords...");
    if (worker_run(compact_propose_job, NULL, 4 * WORKER_STACK, 0) == 1) copy_text(co_info, "A proposal: the fewest chords. Change it by ear. Paula 4 is lent to the effects.", sizeof co_info);
    else copy_text(co_info, co_rep.msg[0] ? co_rep.msg : "The proposal could not be made: memory may be short.", sizeof co_info);
    page_chans[1].chosen = co_rep.nchan ? 0 : -1;
    say("Ready.");
}

static void compact_channel_asked(void)
{
    static struct ParamPanel panel;
    const LONG c = chans.chosen;
    if (c < 0 || c >= co_rep.nchan) return;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Compact module: channel";
    panel.intro = co_rep.chan[c].name;
    panel.button = "Set";
    panel.fields[0].name = "Column", panel.fields[0].unit = "|Paula 1|Paula 2|Paula 3|Paula 4|Out", panel.fields[0].help = "Channels on one column become chords. Paula 4 is lent to the effects";
    panel.fields[0].least = 0, panel.fields[0].most = 4, panel.fields[0].value = panel.fields[0].first = co.col[c] < 4 ? co.col[c] : 4;
    panel.fields[1].name = "Level", panel.fields[1].unit = "dB", panel.fields[1].help = "Softer or louder than in the VGM";
    panel.fields[1].least = -24, panel.fields[1].most = 12, panel.fields[1].first = 0, panel.fields[1].value = co.db[c];
    panel.fields[2].name = "Sound", panel.fields[2].unit = "|Looped|Whole", panel.fields[2].help = "Whole: for a timbre that goes on changing; it takes many more bytes";
    panel.fields[2].least = 0, panel.fields[2].most = 1, panel.fields[2].first = 0, panel.fields[2].value = co.whole[c];
    panel.count = 3;
    if (!params_ask(app.screen, app.info, &panel)) return;
    co.col[c] = (uint8_t)(panel.fields[0].value < 4 ? panel.fields[0].value : V2C_OUT);
    co.db[c] = (int8_t)panel.fields[1].value;
    co.whole[c] = (uint8_t)panel.fields[2].value;
}

static void compact_limits_asked(void)
{
    static struct ParamPanel panel;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Compact module";
    panel.intro = "The size of the game's file, and where the columns go.";
    panel.button = "Set";
    panel.fields[0].name = "Max size", panel.fields[0].unit = "KB", panel.fields[0].help = "Of the ILBK file; 0 for any size. Shorter and darker samples until it fits";
    panel.fields[0].least = 0, panel.fields[0].most = 2000, panel.fields[0].first = 0, panel.fields[0].value = co_kb;
    panel.fields[1].name = "Columns", panel.fields[1].unit = "|Balanced|As given", panel.fields[1].help = "Balanced: Paula 1 to 3 are arranged so that left and right are about as loud";
    panel.fields[1].least = 0, panel.fields[1].most = 1, panel.fields[1].first = 0, panel.fields[1].value = co.keep_order;
    panel.count = 2;
    if (!params_ask(app.screen, app.info, &panel)) return;
    co_kb = panel.fields[0].value, co.keep_order = (int)panel.fields[1].value;
}

static void compact_now(void)
{
    static char source[PATH_BYTES];
    V2SOptions o;
    Song *n;
    if (!loaded || !may_lose_work()) return;
    compact_options(&o);
    co.max_bytes = (int)co_kb * 1000;
    copy_text(source, vname, sizeof source);
    n = convert_vgm_compact(&vf, &o, &co, co_info, sizeof co_info);
    if (n) adopt_converted(n, source, 1);
}

/* ---------------------------------------------------------------- the buttons */
enum {
    B_PLAY, B_PLAYCUR, B_PLAYAB, B_STOP, B_FOLLOW, B_TOMOD, B_SAVE, B_EXPORT, B_CHIP, B_CH, B_HIDE, B_MARKA, B_MARKB, B_CLEAR,
    B_LOOP, B_MUTEEV, B_DUP, B_DEL, B_VALUE, B_SIDSONG,
    B_DETECT, B_OPTIONS, B_ABONLY, B_CONVERT, B_ASSIST, B_FINETUNE,
    B_COMPACT, B_PROPOSE, B_COLUMN, B_LIMITS, B_MAKE, BUTTON_KINDS
};
static const char *const tips[BUTTON_KINDS] = {
    "Play the VGM from the start", "Play from the chosen event", "Play the range A-B in a loop", "Stop the VGM",
    "The list follows the playing VGM", "Choose channels and turn the VGM into a module",
    "Save the VGM as a .vgm file (the project keeps it too)",
    "The chips' own sound to the VGM's end: a WAV, or a stream for the games (.ilastream)",
    "The chip whose events are shown (click for the next one)", "The channel shown (click for the next one)",
    "Hide the wait events (with all chips shown)", "A: the range starts at the chosen event", "B: the range ends at the chosen event",
    "No range", "The loop point of the VGM is the chosen event", "Mute or unmute the chosen event (the player skips it)",
    "Duplicate the chosen event (Return)", "Delete the chosen event, or the range A-B (Delete)", "Set the chosen event's value (Left and Right: -1 and +1)",
    "SID music: the song of the file and how long it is played",
    "Look at the VGM again: the channels and the row it would use", "The row length and the sample rate",
    "Only the range A-B is converted", "Convert with these choices", "Say what would be used, set limits, and save a .mod",
    "Convert, then look at the instruments one by one (loop, rate, delete) before they or the whole module go in",
    "A small module for games: the channels on Paula's four, whole chords as samples",
    "The columns with the fewest different chords", "The chosen channel: its column, its level, its sound whole", "The largest size, and the order of the columns",
    "Make the module with these columns"};
enum { BUTTONS_MOST = 24 };
static struct { UBYTE kind; const char *label; LONG left, right, top; int style; } btn[BUTTONS_MOST];
static int nbtn;
static LONG buttons_tall, info_top, list_top, check_top, check_tall;
static char chip_label[40], ch_label[24];
static struct CoreCheck mutes[MAX_FILT];

static void add_button(int kind, const char *label, LONG *x, LONG *y)
{
    LONG wide;
    int style = TOOL_PLAIN;
    if (nbtn >= BUTTONS_MOST) return;
    wide = tool_wide(app.rp, label, ui_gap(8));
    if (*x + wide - 1 > app.right && *x > app.left) *x = app.left, *y += buttons_tall + ui_gap(3);
    switch (kind) {
    case B_FOLLOW: style = follow ? TOOL_STRONG : TOOL_PLAIN; break;
    case B_HIDE: style = hide_waits ? TOOL_STRONG : TOOL_PLAIN; if (fsel) style = TOOL_OFF; break;
    case B_ABONLY: style = ab_only ? TOOL_STRONG : TOOL_PLAIN; break;
    case B_CH: if (!fsel) style = TOOL_OFF; break;
    case B_STOP: if (!vged_playing()) style = TOOL_OFF; break;
    case B_PLAYAB: if (mark_a < 0 || mark_b < mark_a) style = TOOL_OFF; break;
    default: break;
    }
    if (!loaded) style = TOOL_OFF;
    btn[nbtn].kind = (UBYTE)kind, btn[nbtn].label = label, btn[nbtn].left = *x, btn[nbtn].right = *x + wide - 1;
    btn[nbtn].top = *y, btn[nbtn].style = style;
    ++nbtn;
    *x += wide + ui_gap(4);
}

static void layout(void)
{
    LONG x = app.left, y = app.top;
    char *p;
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    buttons_tall = ui_tall(24);
    nbtn = 0;
    if (page == 0) {
        p = add_text(chip_label, "Chip: ");
        add_text(p, fsel ? filt_name[fsel - 1] : "all");
        if (chsel) add_number(add_text(ch_label, "Ch "), (ULONG)chsel);
        else add_text(ch_label, "All ch");
        add_button(B_PLAY, "Play", &x, &y);
        add_button(B_PLAYCUR, "Play here", &x, &y);
        add_button(B_PLAYAB, "Play A-B", &x, &y);
        add_button(B_STOP, "Stop", &x, &y);
        add_button(B_FOLLOW, "Follow", &x, &y);
        add_button(B_TOMOD, "To module...", &x, &y);
        add_button(B_SAVE, "Save VGM...", &x, &y);
        add_button(B_EXPORT, "Export...", &x, &y);
        x = app.left, y += buttons_tall + ui_gap(3);
        add_button(B_CHIP, chip_label, &x, &y);
        add_button(B_CH, ch_label, &x, &y);
        add_button(B_HIDE, "Hide waits", &x, &y);
        add_button(B_MARKA, "A", &x, &y);
        add_button(B_MARKB, "B", &x, &y);
        add_button(B_CLEAR, "No range", &x, &y);
        add_button(B_LOOP, "Loop here", &x, &y);
        add_button(B_MUTEEV, "Mute", &x, &y);
        add_button(B_DUP, "Duplicate", &x, &y);
        add_button(B_DEL, "Delete", &x, &y);
        add_button(B_VALUE, "Value...", &x, &y);
        if (loaded && vf.sid) add_button(B_SIDSONG, "SID song...", &x, &y);
    } else if (page == 2) {
        add_button(B_PROPOSE, "Propose", &x, &y);
        add_button(B_COLUMN, "Channel...", &x, &y);
        add_button(B_LIMITS, "Size...", &x, &y);
        add_button(B_MAKE, "Make compact module", &x, &y);
    } else {
        add_button(B_DETECT, "Detect", &x, &y);
        add_button(B_OPTIONS, "Row and rate...", &x, &y);
        add_button(B_ABONLY, "A-B only", &x, &y);
        add_button(B_CONVERT, "Convert", &x, &y);
        add_button(B_ASSIST, "Assisted conversion", &x, &y);
        add_button(B_FINETUNE, "Instrument fine tune", &x, &y);
        add_button(B_COMPACT, "Compact...", &x, &y);
        if (!picked() && loaded) {
            LONG i;
            for (i = 0; i < nbtn; ++i)
                if (btn[i].kind == B_CONVERT || btn[i].kind == B_ASSIST || btn[i].kind == B_FINETUNE) btn[i].style = TOOL_OFF;
        }
    }
    info_top = y + buttons_tall + ui_gap(3);
    list_top = info_top + ui_tall(22);
    check_tall = ui_tall(22);
    check_top = app.bottom - check_tall + 1;
}

/* ---------------------------------------------------------------- the lists */
static const char *event_text(void *data, LONG row)
{
    (void)data, (void)row;
    return "";
}

static void event_row_draw(void *data, struct RastPort *rp, LONG row, LONG left, LONG top, LONG right, LONG bottom, int chosen)
{
    static char line[200];
    const LONG y = top + (bottom - top + 1 - app.cell_tall) / 2;
    const VgmEvent *e;
    ULONG ei;
    ULONG pen = pen_text, back = chosen ? pen_accent : pen_back;
    char desc[48];
    char *p;
    LONG room, n;
    (void)data;
    if (row < 0 || (ULONG)row >= nvis) return;
    ei = vis[row];
    e = &vf.ev[ei];
    vgm_event_desc(e, desc, sizeof desc);
    p = add_padded(line, ei, 7);
    p = add_time(add_text(p, " "), e->time);
    p = add_text(p, " ");
    if (e->kind == VE_WRITE) {
        const char *cn = vgm_chip_name((VgmChip)e->chip);
        char *q = p;
        p = add_text(p, cn);
        if (e->inst) p = add_text(p, "#2");
        while (p - q < 10) *p++ = ' ';
        *p = 0;
        if (e->chip == VC_SID) p = add_padded(add_text(p, " c"), e->port, 2);    /* the write's cycle in its sample */
        else p = add_number(add_text(p, " "), e->port);
        p = add_hex(add_text(p, " "), e->reg, 3);
        p = add_hex(add_text(p, " "), e->val, 4);
        p = add_text(p, " ");
        if (e->ch >= 0) p = add_padded(p, (ULONG)(e->ch + 1), 2);
        else p = add_text(p, "  ");
        p = add_text(p, " ");
        p = add_text(p, desc);
        if (!chosen) pen = !bytes_compare(desc, "KEY ON", 6) || !bytes_compare(desc, "GATE", 4) ? pen_accent : pen_text;
    } else {
        p = add_text(add_text(p, "           "), desc);
        if (!chosen) pen = e->kind == VE_WAIT ? pen_light : pen_dim;
    }
    if (e->flags & VEF_MUTED && !chosen) pen = pen_dim;
    if ((LONG)ei == vf.loop_ev) line[0] = 'L';
    if (!chosen) {
        if ((mark_a >= 0 && mark_b >= 0 && (LONG)ei >= mark_a && (LONG)ei <= mark_b) || (LONG)ei == mark_a || (LONG)ei == mark_b) back = pen_shade;
        if (player_on && vp.playing && ei + 1 == vp.idx) back = pen_line;
    } else pen = pen_on_accent;
    draw_fill(rp, left, top, right, bottom, back);
    room = (right - left - 4) / app.cell_wide;
    n = (LONG)(p - line);
    if (n > room) n = room;
    if (n > 0) mono_text(rp, left + 4, y, line, n, pen, back);
}

static void channel_row_draw(void *data, struct RastPort *rp, LONG row, LONG left, LONG top, LONG right, LONG bottom, int chosen)
{
    const LONG y = top + (bottom - top + 1 - app.cell_tall) / 2;
    const char *text = chan_text(data, row);
    LONG n = (LONG)text_length(text), room = (right - left - 4) / app.cell_wide;
    if (n > room) n = room;
    draw_fill(rp, left, top, right, bottom, chosen ? pen_accent : pen_back);
    if (n > 0) mono_text(rp, left + 4, y, text, n, chosen ? pen_on_accent : ((page == 2 ? row < co_rep.nchan && co.col[row] < 4 : row < rep.nchan && pick[row]) ? pen_text : pen_dim), chosen ? pen_accent : pen_back);
}

static void begin(void)
{
    if (begun) return;
    begun = 1;
    listview_begin(&events);
    listview_begin(&page_chans[0]);
    listview_begin(&page_chans[1]);
    events.text = event_text, events.draw = event_row_draw;
    page_chans[0].text = page_chans[1].text = chan_text, page_chans[0].draw = page_chans[1].draw = channel_row_draw;
    events.chosen = page_chans[0].chosen = page_chans[1].chosen = -1;
}

void vged_place(void)
{
    if (!app.window) return;
    begin();
    layout();
    {
        struct CoreList *const list = page ? &chans : &events;
        list->font = app.mono;
        list->row_tall = app.cell_tall + 2;
        listview_place(list, app.left, list_top, app.right, page ? app.bottom : check_top - ui_gap(3));
    }
}

static void draw_info_line(void)
{
    static char text[200];
    char *p;
    if (!loaded) p = add_text(text, "No VGM: open a .vgm or .vgz file (File > Open, or drop it on the window).");
    else if (page == 1) p = add_text(text, cinfo);
    else if (page == 2) p = add_text(text, co_info);
    else {
        const LONG cur = cursor();
        const ULONG ei = cur >= 0 ? vis[cur] : 0;
        p = add_text(text, vf.title[0] ? vf.title : "(no title)");
        p = add_number(add_text(p, "   event "), ei);
        p = add_number(add_text(p, " of "), vf.nev);
        p = add_time(add_text(p, "   "), cur >= 0 ? vf.ev[ei].time : 0);
        p = add_time(add_text(p, " / "), vf.total_samples);
        if (vf.loop_ev >= 0) p = add_text(p, "   loop");
        if (dirty) p = add_text(p, "   changed");
        if (vf.clock[VC_QSOUND]) p = add_text(p, chip_qsound_has_dsp_rom() ? "   QSound: DSP ROM" : "   QSound: approximated (no ROM)");
        if (vp.missing && player_on) add_text(p, "   (some chips are not emulated)");
    }
    draw_fill(app.rp, app.left, info_top, app.right, list_top - 1, pen_back);
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, text, app.left, info_top, ui_tall(22), app.right - app.left, pen_dim);
}

static void draw_mutes(void)
{
    const int n = sel_channels() > MAX_FILT ? MAX_FILT : sel_channels();
    LONG i, x = app.left + TextLength(app.rp, (CONST_STRPTR)"Mute ", 5);
    draw_fill(app.rp, app.left, check_top, app.right, app.bottom, pen_back);
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    if (n && player_on) {
        const ULONG m = vp.chip[filt_chip[fsel - 1]][filt_inst[fsel - 1]].mute;
        static char labels[MAX_FILT][4];
        draw_text(app.rp, "Mute", app.left, check_top, check_tall, x - app.left, pen_dim);
        for (i = 0; i < n; ++i) {
            const LONG wide = CONTROL_CHECK_SIZE + TextLength(app.rp, (CONST_STRPTR)"88", 2) + ui_gap(6);
            if (x + wide > app.right) { mutes[i].off = 1; mutes[i].left = -1; continue; }
            add_number(labels[i], (ULONG)(i + 1));
            mutes[i].left = x, mutes[i].top = check_top + (check_tall - CONTROL_CHECK_SIZE) / 2, mutes[i].right = x + wide - 1;
            mutes[i].label = labels[i], mutes[i].on = (int)((m >> i) & 1), mutes[i].off = 0;
            check_draw(app.rp, &mutes[i]);
            x += wide + ui_gap(2);
        }
    } else {
        for (i = 0; i < MAX_FILT; ++i) mutes[i].left = -1;
        draw_text(app.rp, loaded ? "(choose a chip to mute its channels while listening)" : "", app.left, check_top, check_tall, app.right - app.left, pen_dim);
    }
}

void vged_draw(void)
{
    LONG i;
    if (!app.window) return;
    begin();
    /* First: the buttons and the line of words tell what it found. Not inside a refresh, which holds the screen. */
    if (loaded && !app.refreshing) {
        if (page == 1 && !looked) analyse(0);
        if (page == 2 && !proposed) compact_propose();
    }
    vged_place();
    {
        static LONG before[3];                 /* there may have been more rows of buttons */
        draw_fill(app.rp, app.left, app.top, app.right, (before[page] > list_top ? before[page] : list_top) - 1, pen_back);
        before[page] = list_top;
    }
    for (i = 0; i < nbtn; ++i)
        tool_button(app.rp, btn[i].label, btn[i].left, btn[i].top, btn[i].right - btn[i].left + 1, buttons_tall, ui_gap(8), btn[i].style);
    draw_info_line();
    if (page == 0) {
        draw_mutes();
        listview_set_count(&events, (LONG)nvis);
        listview_choose(&events, app.window, nvis ? (events.chosen < 0 ? 0 : events.chosen) : -1);
    } else {
        draw_fill(app.rp, app.left, check_top, app.right, app.bottom, pen_back);
        listview_set_count(&chans, page == 2 ? co_rep.nchan : rep.nchan);
        listview_choose(&chans, app.window, chans.chosen);
    }
}

/* ---------------------------------------------------------------- the mouse and the keys */
static void act_button(int kind)
{
    const LONG cur = cursor();
    switch (kind) {
    case B_PLAY: play_from_time(0, 0); break;
    case B_PLAYCUR: if (cur >= 0) play_from_time(vf.ev[vis[cur]].time, 0); break;
    case B_PLAYAB: play_from_time(0, 1); break;
    case B_STOP: vgm_stop(); break;
    case B_FOLLOW: follow = !follow; break;
    case B_TOMOD: set_view(VIEW_MODULE); return;
    case B_SAVE: save_vgm_asked(); break;
    case B_EXPORT: export_vgm_asked(); break;
    case B_CHIP: fsel = (fsel + 1) % (nfilt + 1), chsel = 0; build_vis(); events.chosen = nvis ? 0 : -1; events.first = 0; break;
    case B_CH: { const int n = sel_channels(); chsel = (chsel + 1) % (n + 1); build_vis(); events.chosen = nvis ? 0 : -1; events.first = 0; break; }
    case B_HIDE: hide_waits = !hide_waits; build_vis(); break;
    case B_MARKA: if (cur >= 0) { mark_a = (LONG)vis[cur]; if (mark_b >= 0 && mark_b < mark_a) mark_b = -1; } break;
    case B_MARKB: if (cur >= 0) { mark_b = (LONG)vis[cur]; if (mark_a > mark_b) mark_a = -1; } break;
    case B_CLEAR: mark_a = mark_b = -1; break;
    case B_LOOP: loop_here(); break;
    case B_MUTEEV: mute_event(); break;
    case B_DUP: duplicate_event(); break;
    case B_DEL: delete_events(); break;
    case B_VALUE: value_asked(); break;
    case B_SIDSONG: sid_song_asked(); break;
    case B_DETECT: row_ms10 = 0; analyse(0); break;
    case B_OPTIONS: options_asked(); break;
    case B_ABONLY: ab_only = !ab_only; analyse(0); break;
    case B_FINETUNE: finetune_now(); return;
    case B_CONVERT: convert_now(0); return;
    case B_ASSIST: convert_now(1); return;
    case B_COMPACT: set_view(VIEW_COMPACT); return;
    case B_PROPOSE: compact_propose(); break;
    case B_COLUMN: compact_channel_asked(); break;
    case B_LIMITS: compact_limits_asked(); break;
    case B_MAKE: compact_now(); return;
    }
    draw_view();
}

int vged_press(LONG x, LONG y, UWORD qualifier)
{
    LONG i;
    (void)qualifier;
    vged_place();                           /* the buttons and the lists are this window's */
    for (i = 0; i < nbtn; ++i)
        if (y >= btn[i].top && y < btn[i].top + buttons_tall && x >= btn[i].left && x <= btn[i].right) {
            if (btn[i].style != TOOL_OFF) act_button(btn[i].kind);
            return 1;
        }
    if (page == 0 && y >= check_top && loaded && player_on && fsel) {
        for (i = 0; i < MAX_FILT && i < sel_channels(); ++i)
            if (mutes[i].left >= 0 && !mutes[i].off && x >= mutes[i].left && x <= mutes[i].right) {
                const VgmChip c = (VgmChip)filt_chip[fsel - 1];
                const int inst = filt_inst[fsel - 1];
                audio_lock();
                vgmplay_set_mute(&vp, c, inst, vp.chip[c][inst].mute ^ (1u << i));
                audio_unlock();
                draw_mutes();
                return 1;
            }
        return 1;
    }
    if (page == 0) {
        listview_click(&events, app.window, x, y);
        draw_info_line();
    } else if (page == 2) {
        if (listview_click(&chans, app.window, x, y) != LIST_NOTHING) vged_draw();
    } else if (listview_click(&chans, app.window, x, y) != LIST_NOTHING && chans.chosen >= 0 && chans.chosen < rep.nchan) {
        const LONG c = chans.chosen;
        if (pick[c]) pick[c] = 0;
        else if (picked() < MAX_TRACKS) pick[c] = 1;
        else say("At most 64 tracks: take a channel off first.");
        vged_draw();
    }
    return 1;
}

void vged_move(LONG x, LONG y)
{
    (void)x;
    listview_move(page == 0 ? &events : &chans, app.window, y);
}

void vged_release(void)
{
    listview_release(&events);
    listview_release(&page_chans[0]);
    listview_release(&page_chans[1]);
}

void vged_wheel(int down) { vged_key(down ? RAW_WHEEL_DOWN : RAW_WHEEL_UP, 0); }

int vged_key(UWORD code, UWORD qualifier)
{
    const int shift = (qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    const LONG cur = cursor();
    vged_place();
    if (page == 2 && code == RAW_RETURN) { act_button(B_COLUMN); return 1; }
    if (page != 0) {
        const int r = listview_key(&chans, app.window, code);
        return r != LIST_NOTHING || code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN;
    }
    if (!loaded) return 0;
    switch (code) {
    case RAW_LEFT: change_value(shift ? -16 : -1, 0, 0); draw_view(); return 1;
    case RAW_RIGHT: change_value(shift ? 16 : 1, 0, 0); draw_view(); return 1;
    case RAW_DELETE: delete_events(); draw_view(); return 1;
    case RAW_RETURN: duplicate_event(); draw_view(); return 1;
    case 0x37: mute_event(); return 1;                                  /* M */
    case RAW_A: act_button(B_MARKA); return 1;
    case RAW_S: act_button(B_MARKB); return 1;
    case RAW_C: act_button(B_CLEAR); return 1;
    case RAW_L: loop_here(); draw_view(); return 1;
    case 0x40:                                                         /* Space */
        if (vged_playing()) vgm_stop();
        else if (cur >= 0) play_from_time(vf.ev[vis[cur]].time, 0);
        draw_view();
        return 1;
    default: break;
    }
    if (listview_key(&events, app.window, code) != LIST_NOTHING) { draw_info_line(); return 1; }
    return code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN || (code < 0x60);   /* the list eats the other keys: no notes by mistake */
}

void vged_tick(ULONG seconds, ULONG micros)
{
    (void)seconds, (void)micros;
    if (!loaded || !app.window) return;
    if (player_on && vp.playing && follow && nvis && vp.idx != last_play_idx) {
        ULONG lo = 0, hi = nvis;
        const ULONG target = vp.idx ? vp.idx - 1 : 0;
        last_play_idx = vp.idx;
        while (lo < hi) {
            const ULONG m = (lo + hi) / 2;
            if (vis[m] < target) lo = m + 1;
            else hi = m;
        }
        if (lo >= nvis) lo = nvis - 1;
        listview_choose(&events, app.window, (LONG)lo);
        draw_info_line();
    }
}

const char *vged_tip(LONG x, LONG y)
{
    LONG i;
    vged_place();
    for (i = 0; i < nbtn; ++i)
        if (y >= btn[i].top && y < btn[i].top + buttons_tall && x >= btn[i].left && x <= btn[i].right) return tips[btn[i].kind];
    if (page == 0 && y >= check_top) return "Mute a channel of this chip while the VGM plays (for listening)";
    if (y >= list_top) return page == 0 ? "The VGM's events: Up and Down, Left and Right change the value, M mutes, A and S mark the range"
                        : page == 2 ? "The channels and their columns: Return changes the chosen one"
                                        : "The channels: click to take one into the module or out of it";
    return NULL;
}

void vged_end(void)
{
    vgm_close_all();
    if (vis) ila_free(vis);
    vis = NULL, vis_cap = 0;
}
