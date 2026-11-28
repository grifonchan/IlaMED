/*
 * IlaMED desktop - plugin host. Same API as the Amiga version
 * (amiga/ila_plugin.h); plugins are shared libraries in the "plugins"
 * folder next to the program or in the settings folder (.so on Linux,
 * .dll on Windows) exporting ila_plugin_entry. The Plugins window lists
 * them; "Activate" calls the plugin's activate().
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "../amiga/ila_plugin.h"
#include <stdio.h>
#include <string.h>

#define MAX_PLUGINS 16
typedef struct { SDL_SharedObject *so; const IlaPlugin *p; char file[128]; } Loaded;
static Loaded pl[MAX_PLUGINS];
static int npl;

/* ---------------- host functions (SDL mutexes are recursive: fine from on_tick) ---------------- */
static void h_note_on(int voice, int instr, int note, int volume)
{
    if (voice < 0 || voice > 3) return;
    app_lock();
    player_jam(&app.player, MIX_JAM + voice, instr, note);
    mixer_set_vol(&app.mix, MIX_JAM + voice, volume < 0 ? 0 : volume > 64 ? 64 : volume, 0);
    app_unlock();
}
static void h_note_off(int voice)
{
    if (voice < 0 || voice > 3) return;
    app_lock(); player_jam_off(&app.player, MIX_JAM + voice); app_unlock();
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
    app_set_modified(1);
    return 1;
}
static void h_refresh(void) { }                 /* the desktop GUI redraws every frame */
static void h_play(int song) { app_play(song ? PLAY_SONG : PLAY_BLOCK); }
static void h_stop(void) { app_stop(); }

static void h_midi_in(const unsigned char *msg, int len) { midi_in_put(msg, len); }

static const IlaHost host = {
    ILA_PLUGIN_API, h_note_on, h_note_off, h_status, h_song_info, h_put_note, h_refresh, h_play, h_stop, h_midi_in
};

/* a plugin built for API 1 has no MIDI fields */
static int has_midi_out(const IlaPlugin *p) { return p->api_version >= 2 && p->midi_out; }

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

static void tick_hook(void *ud, int tick, int row)
{
    int i;
    (void)ud;
    for (i = 0; i < npl; i++) if (pl[i].p->on_tick) pl[i].p->on_tick(tick, row);
}

/* (re)attach the tick hook: player_init() clears it */
void plugins_attach(void)
{
    app_lock();
    midi_attach();
    if (npl) { app.player.tick_ud = NULL; app.player.tick_hook = tick_hook; }
    app_unlock();
}

static void try_load(const char *path, const char *file)
{
    SDL_SharedObject *so;
    IlaPluginEntry entry;
    const IlaPlugin *p;
    int i;
    if (npl >= MAX_PLUGINS) return;
    for (i = 0; i < npl; i++) if (!strcmp(pl[i].file, file)) return;   /* same name in both folders */
    so = SDL_LoadObject(path);
    if (!so) return;
    entry = (IlaPluginEntry)SDL_LoadFunction(so, "ila_plugin_entry");
    p = entry ? entry(&host) : NULL;
    if (!p || p->magic != ILA_PLUGIN_MAGIC || p->api_version > ILA_PLUGIN_API || !p->name || (p->init && !p->init())) {
        SDL_UnloadObject(so);
        return;
    }
    pl[npl].so = so; pl[npl].p = p;
    snprintf(pl[npl].file, sizeof(pl[npl].file), "%s", file);
    npl++;
}

static SDL_EnumerationResult SDLCALL enum_cb(void *ud, const char *dir, const char *name)
{
    size_t l = strlen(name);
#if defined(_WIN32)
    const char *ext = ".dll";
#else
    const char *ext = ".so";
#endif
    size_t el = strlen(ext);
    (void)ud;
    if (l > el && !SDL_strcasecmp(name + l - el, ext)) {
        char p[1200];
        snprintf(p, sizeof(p), "%s%s", dir, name);
        try_load(p, name);
    }
    return SDL_ENUM_CONTINUE;
}

void plugins_load(void)
{
    char d[1100];
    const char *base = SDL_GetBasePath();
    char *pref = SDL_GetPrefPath("IlaMED", "IlaMED");
    if (base) { snprintf(d, sizeof(d), "%splugins", base); SDL_EnumerateDirectory(d, enum_cb, NULL); }
    if (pref) { snprintf(d, sizeof(d), "%splugins", pref); SDL_EnumerateDirectory(d, enum_cb, NULL); SDL_free(pref); }
    plugins_attach();
}

void plugins_unload(void)
{
    int i;
    app_lock();
    app.player.tick_hook = NULL;
    app_unlock();
    for (i = 0; i < npl; i++) {
        if (pl[i].p->cleanup) pl[i].p->cleanup();
        SDL_UnloadObject(pl[i].so);
    }
    npl = 0;
}

/* ---------------- Plugins window ---------------- */
static void plugins_draw(DWin *w, Rect r)
{
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, i, y = r.y + 6;
    char buf[300];
    (void)w;
    if (!npl) {
#if defined(_WIN32)
        ui_text(r.x + 6, y, PEN_BLACK, -1, "No plugins: put .dll files in the \"plugins\" folder next to IlaMED.exe.");
#else
        ui_text(r.x + 6, y, PEN_BLACK, -1, "No plugins: put .so files in the \"plugins\" folder next to ilamed.");
#endif
        return;
    }
    for (i = 0; i < npl; i++) {
        Rect b = { r.x + 6, y, 10 * fw, bh };
        if (ui_button(b, "Activate") && pl[i].p->activate) pl[i].p->activate();
        snprintf(buf, sizeof(buf), "%s - %s (%s)", pl[i].p->name, pl[i].p->description ? pl[i].p->description : "", pl[i].file);
        ui_text(b.x + b.w + fw, y + 3, PEN_BLACK, -1, buf);
        y += bh + gap;
        if (y + bh > r.y + r.h) break;
    }
}

DWin win_plugins = { "plugins", "Plugins", 0, 0, 0, 0, 24, 30, 80, 10, 40, 4, 0, 1, plugins_draw, NULL, NULL, NULL };
