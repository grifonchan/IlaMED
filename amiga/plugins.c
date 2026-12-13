/*
 * IlaMED - plugin host (see ila_plugin.h)
 * Plugins are loaded from PROGDIR:plugins/#?.ilp at start-up and listed in
 * the Plugins menu.
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include "ila_plugin.h"
#include <proto/exec.h>
#include <proto/dos.h>
#include <dos/dosextens.h>
#include <stdio.h>
#include <string.h>

#define MAX_PLUGINS 16

typedef struct { BPTR seg; const IlaPlugin *p; char file[64]; } Loaded;
static Loaded pl[MAX_PLUGINS];
static int npl;

/* ---------------- host functions ---------------- */
static void h_note_on(int voice, int instr, int note, int volume)
{
    if (voice < 0 || voice > 3) return;
    ObtainSemaphore(&app.lock);              /* exec semaphores nest: fine from on_tick too */
    player_jam(&app.player, MIX_JAM + voice, instr, note);
    mixer_set_vol(&app.mix, MIX_JAM + voice, volume < 0 ? 0 : volume > 64 ? 64 : volume, 0);
    ReleaseSemaphore(&app.lock);
}
static void h_note_off(int voice)
{
    if (voice < 0 || voice > 3) return;
    ObtainSemaphore(&app.lock);
    player_jam_off(&app.player, MIX_JAM + voice);
    ReleaseSemaphore(&app.lock);
}
static void h_status(const char *t) { app_status("%s", t); }
static void h_song_info(struct IlaSongInfo *o)
{
    memset(o, 0, sizeof(*o));
    o->name = app.song->name;
    o->tracks = app.song->tracks; o->bpm = app.song->bpm; o->tpl = app.song->tpl; o->lpb = app.song->lpb;
    o->cur_block = app.cur_block; o->cur_row = app.cur_row; o->cur_track = app.cur_track;
    o->cur_instr = app.cur_instr; o->octave = app.octave;
    o->playing = app.player.mode == PLAY_SONG ? 1 : app.player.mode == PLAY_BLOCK ? 2 : 0;
    o->play_block = app.player.vis_block; o->play_row = app.player.vis_row;
}
static int h_put_note(int row, int track, int note, int instr, int cmd, int arg)
{
    Block *b = app_block();
    Cell *c;
    if (row < 0 || row >= b->rows || track < 0 || track >= app.song->tracks) return 0;
    if (note < 0 || (note > NOTE_MAX && note != NOTE_OFF) || instr < 0 || instr > MAX_INSTR) return 0;
    app_lock();
    c = block_cell(b, row, track);
    c->note = (uint8_t)note; c->instr = (uint8_t)instr;
    c->cmd = (uint8_t)(cmd & 0x3F); c->arg = (uint8_t)arg;
    app_unlock();
    app_set_modified(TRUE);
    return 1;
}
static void h_refresh(void) { winmgr_update_all(); }
static void h_play(int song) { app_play(song ? PLAY_SONG : PLAY_BLOCK); }
static void h_stop(void) { app_stop(); }

static void h_midi_in(const unsigned char *msg, int len) { midi_in_put(msg, len); }

static const IlaHost host = {
    ILA_PLUGIN_API, h_note_on, h_note_off, h_status, h_song_info, h_put_note, h_refresh, h_play, h_stop, h_midi_in
};

/* a plugin built for API 1 has no MIDI fields */
static int has_midi_out(const IlaPlugin *p) { return p->api_version >= 2 && p->midi_out; }

/* ---------------- tick hook (audio process) ---------------- */
void plugins_attach(void);

static void tick_hook(void *ud, int tick, int row)
{
    int i;
    (void)ud;
    for (i = 0; i < npl; i++) if (pl[i].p->on_tick) pl[i].p->on_tick(tick, row);
}

/* ---------------- loading ---------------- */
static void try_load(const char *path, const char *file)
{
    BPTR seg;
    IlaPluginEntry entry;
    const IlaPlugin *p;
    if (npl >= MAX_PLUGINS) return;
    seg = LoadSeg((CONST_STRPTR)path);
    if (!seg) { ila_log("plugin %s: LoadSeg failed", file); return; }
    entry = (IlaPluginEntry)((ULONG)BADDR(seg) + 4);    /* first hunk's code */
    p = entry(&host);
    if (!p || p->magic != ILA_PLUGIN_MAGIC || p->api_version > ILA_PLUGIN_API || !p->name || (p->init && !p->init())) {
        ila_log("plugin %s refused", file);
        UnLoadSeg(seg);
        return;
    }
    pl[npl].seg = seg; pl[npl].p = p;
    strncpy(pl[npl].file, file, sizeof(pl[npl].file) - 1);
    npl++;
    ila_log("plugin %s: %s", file, p->name);
}

void plugins_load(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    BPTR lock;
    struct FileInfoBlock *fib;
    me->pr_WindowPtr = (APTR)-1;
    lock = Lock((CONST_STRPTR)"PROGDIR:plugins", ACCESS_READ);
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (lock && fib && Examine(lock, fib)) {
        while (ExNext(lock, fib)) {
            char path[160];
            size_t l = strlen((char *)fib->fib_FileName);
            if (fib->fib_DirEntryType > 0 || l < 5 || strcmp((char *)fib->fib_FileName + l - 4, ".ilp")) continue;
            snprintf(path, sizeof(path), "PROGDIR:plugins/%s", fib->fib_FileName);
            try_load(path, (char *)fib->fib_FileName);
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    if (lock) UnLock(lock);
    me->pr_WindowPtr = oldwin;
    plugins_attach();
}

/* (re)attach the tick hook: player_init() clears it */
void plugins_attach(void)
{
    app_lock();
    midi_attach();
    app_filter_attach();
    if (npl) { app.player.tick_ud = NULL; app.player.tick_hook = tick_hook; }
    app_unlock();
}

int plugins_midi_count(void)
{
    int i, n = 0;
    for (i = 0; i < npl; i++) if (has_midi_out(pl[i].p)) n++;
    return n;
}

void plugins_midi_out(const uint8_t *msg, int len)
{
    int i;
    for (i = 0; i < npl; i++) if (has_midi_out(pl[i].p)) pl[i].p->midi_out(msg, len);
}

const char *plugins_midi_port(void)
{
    int i;
    for (i = 0; i < npl; i++)
        if (has_midi_out(pl[i].p)) return pl[i].p->midi_port ? pl[i].p->midi_port() : pl[i].p->name;
    return NULL;
}

void plugins_unload(void)
{
    int i;
    app_lock();
    app.player.tick_hook = NULL;
    app_unlock();
    for (i = 0; i < npl; i++) {
        if (pl[i].p->cleanup) pl[i].p->cleanup();
        UnLoadSeg(pl[i].seg);
    }
    npl = 0;
}

int plugins_count(void) { return npl; }
const char *plugins_name(int i) { return i >= 0 && i < npl ? pl[i].p->name : NULL; }
void plugins_activate(int i) { if (i >= 0 && i < npl && pl[i].p->activate) pl[i].p->activate(); }

ULONG plugins_signals(void)
{
    ULONG m = 0;
    int i;
    for (i = 0; i < npl; i++) m |= pl[i].p->signals;
    return m;
}

void plugins_signal(ULONG sigs)
{
    int i;
    for (i = 0; i < npl; i++) if ((pl[i].p->signals & sigs) && pl[i].p->on_signal) pl[i].p->on_signal(sigs & pl[i].p->signals);
}
