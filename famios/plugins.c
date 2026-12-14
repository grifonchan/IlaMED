/* IlaMED for FamiOS - plugins (.ilp), the same API and the same files as the AmigaOS version (amiga/ila_plugin.h):
 * loaded from PROGDIR:plugins/ with LoadSeg when the program starts, one item each in the Plugins menu, on_tick called
 * from the sound process, signals waited on by the window's task.
 *
 * MIDI is FamiOS's own here (core_midi, see midi.c): a plugin that brings a MIDI driver (midi_out, like camdmidi.ilp)
 * is not loaded, so that two drivers do not both open camd.library and send everything twice.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "core/core.h"
#include "ilamed.h"
#include "../amiga/ila_plugin.h"

enum { MAX_PLUGINS = 16 };
static struct { BPTR seg; const IlaPlugin *p; } pl[MAX_PLUGINS];
static int npl;

/* ---------------------------------------------------------------- what plugins may ask of the host */
static void h_note_on(int voice, int instr, int note, int volume)
{
    if (voice < 0 || voice > 3) return;
    audio_lock();                          /* exec semaphores nest: fine from on_tick too */
    player_jam(&app.player, MIX_JAM + voice, instr, note);
    mixer_set_vol(&app.mix, MIX_JAM + voice, volume < 0 ? 0 : volume > 64 ? 64 : volume, 0);
    audio_unlock();
}

static void h_note_off(int voice)
{
    if (voice < 0 || voice > 3) return;
    audio_lock();
    player_jam_off(&app.player, MIX_JAM + voice);
    audio_unlock();
}

static void h_status(const char *text) { say(text); }

static void h_song_info(struct IlaSongInfo *o)
{
    bytes_fill(o, 0, sizeof *o);
    o->name = app.song->name;
    o->tracks = app.song->tracks, o->bpm = app.song->bpm, o->tpl = app.song->tpl, o->lpb = app.song->lpb;
    o->cur_block = (int)app.cur_block, o->cur_row = (int)app.cur_row, o->cur_track = (int)app.cur_track;
    o->cur_instr = (int)app.cur_instr, o->octave = (int)app.octave;
    o->playing = app.player.mode == PLAY_SONG ? 1 : app.player.mode == PLAY_BLOCK ? 2 : 0;
    o->play_block = app.player.vis_block, o->play_row = app.player.vis_row;
}

static int h_put_note(int row, int track, int note, int instr, int cmd, int arg)
{
    Block *const b = cur_block();
    Cell *c;
    if (row < 0 || row >= b->rows || track < 0 || track >= app.song->tracks) return 0;
    if (note < 0 || (note > NOTE_MAX && note != NOTE_OFF) || instr < 0 || instr > MAX_INSTR) return 0;
    audio_lock();
    c = block_cell(b, row, track);
    c->note = (uint8_t)note, c->instr = (uint8_t)instr;
    c->cmd = (uint8_t)(cmd & 0x3f), c->arg = (uint8_t)arg;
    audio_unlock();
    history_changed(CHANGED_CELLS, app.cur_block);
    return 1;
}

static void h_refresh(void) { views_draw(); }
static void h_play(int song) { play(song ? PLAY_SONG : PLAY_BLOCK); }
static void h_stop(void) { play_stop(); }
static void h_midi_in(const unsigned char *msg, int len) { (void)msg, (void)len; }   /* MIDI in is core_midi's */

static const IlaHost host = {ILA_PLUGIN_API, h_note_on, h_note_off, h_status, h_song_info, h_put_note, h_refresh, h_play, h_stop, h_midi_in};

/* ---------------------------------------------------------------- the tick hook (sound process) */
static void tick_hook(void *ud, int tick, int row)
{
    int i;
    (void)ud;
    for (i = 0; i < npl; ++i)
        if (pl[i].p->on_tick) pl[i].p->on_tick(tick, row);
}

/* After every player_init(): it clears the hook. Under the sound's lock by the caller. */
void plugins_attach(void)
{
    if (npl) app.player.tick_ud = NULL, app.player.tick_hook = tick_hook;
}

/* ---------------------------------------------------------------- loading */
static void try_load(const char *path)
{
    BPTR seg = LoadSeg((CONST_STRPTR)path);
    const IlaPlugin *p;
    if (!seg) return;
    p = ((IlaPluginEntry)((ULONG)BADDR(seg) + 4))(&host);                 /* the first hunk's code */
    if (!p || p->magic != ILA_PLUGIN_MAGIC || p->api_version > ILA_PLUGIN_API || !p->name ||
        (p->api_version >= 2 && p->midi_out) || (p->init && !p->init())) {
        UnLoadSeg(seg);
        return;
    }
    pl[npl].seg = seg, pl[npl].p = p;
    ++npl;
}

void plugins_load(void)
{
    struct Process *const me = (struct Process *)FindTask(NULL);
    APTR const old = me->pr_WindowPtr;
    struct FileInfoBlock *const fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    BPTR lock;
    me->pr_WindowPtr = (APTR)-1;
    lock = Lock((CONST_STRPTR)"PROGDIR:plugins", ACCESS_READ);
    if (lock && fib && Examine(lock, fib)) {
        while (npl < MAX_PLUGINS && ExNext(lock, fib)) {
            static char path[160];
            const char *const name = (const char *)fib->fib_FileName;
            const LONG n = text_length(name);
            if (fib->fib_DirEntryType > 0 || n < 5 || name[n - 4] != '.' || (name[n - 3] | 0x20) != 'i' ||
                (name[n - 2] | 0x20) != 'l' || (name[n - 1] | 0x20) != 'p')
                continue;
            add_text(add_text(path, "PROGDIR:plugins/"), name);
            try_load(path);
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    if (lock) UnLock(lock);
    me->pr_WindowPtr = old;
}

void plugins_unload(void)
{
    int i;
    audio_lock();
    app.player.tick_hook = NULL;
    audio_unlock();
    for (i = 0; i < npl; ++i) {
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
    for (i = 0; i < npl; ++i) m |= pl[i].p->signals;
    return m;
}

void plugins_signal(ULONG sigs)
{
    int i;
    for (i = 0; i < npl; ++i)
        if ((pl[i].p->signals & sigs) && pl[i].p->on_signal) pl[i].p->on_signal(sigs & pl[i].p->signals);
}
