/*
 * IlaMED - AmigaOS 3.x front end: shared declarations
 * License: GPL-2.0-or-later
 */
#ifndef ILA_AMIGA_H
#define ILA_AMIGA_H

#include <exec/types.h>
#include <exec/semaphores.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <graphics/text.h>

#include "song.h"
#include "mixer.h"
#include "player.h"

/* ---------------- pens (screen palette, 16 colours) ---------------- */
enum {
    PEN_BG = 0, PEN_BLACK, PEN_WHITE, PEN_ACCENT, PEN_DARK, PEN_CURSOR,
    PEN_ED_BG, PEN_ED_TEXT, PEN_ED_BEAT, PEN_ED_NOTE, PEN_ED_INSTR,
    PEN_ED_CMD, PEN_ED_PLAY, PEN_ED_MUTED, PEN_RED, PEN_GREEN,
    NUM_PENS
};

/* ---------------- preferences ---------------- */
#define MAX_WINPREFS 24          /* the program has 14 windows: with 12 the last was never remembered */
typedef struct {
    char  id[16];
    WORD  l, t, w, h;
    BYTE  open;
    BYTE  valid;
} WinPref;

typedef struct {
    ULONG   display_id;     /* INVALID_ID = ask */
    UWORD   scr_w, scr_h, scr_depth;
    ULONG   ahi_unit;
    ULONG   mix_rate;
    UWORD   buffer_frames;
    BYTE    audio_paula;    /* 1 = force Paula fallback */
    BYTE    show_ext_cols;  /* 2nd effect + volume column in the editor */
    BYTE    mix_interp;     /* mixer interpolation MIX_INTERP_* (default sinc) */
    BYTE    audio_filter;   /* Amiga low-pass (LED) filter: 1 on, 0 off, -1 leave as found */
    BYTE    keys_synth;     /* Keys play like a synth: a note key let go stops its note (else it plays on until Stop) */
    /* MIDI menu (OctaMED's names) */
    BYTE    midi_in_active; /* Input Active: notes from MIDI in are played / entered */
    BYTE    midi_read_vol;  /* Read Volume: velocity entered as 0C */
    BYTE    midi_read_keyups; /* Read Key-Up's: key releases entered as 0FFF while playing */
    BYTE    midi_thru;      /* Send Out Input: MIDI in echoed to MIDI out */
    BYTE    midi_kill_cc;   /* Note Killing: also $Bx 7B 00 on every channel at stop */
    BYTE    midi_in_ch;     /* Input Channel 1-16, 0 = all */
    char    font_name[32];  /* screen/GUI font, fixed width ("topaz.font") */
    UWORD   font_size;
    char    song_dir[256];
    char    sample_dir[256];
    WinPref win[MAX_WINPREFS];
    int     nwin;
} IlaPrefs;

void     prefs_defaults(IlaPrefs *p);
void     prefs_load(IlaPrefs *p);
void     prefs_save(const IlaPrefs *p);
WinPref *prefs_win(IlaPrefs *p, const char *id);

/* ---------------- window manager ---------------- */
typedef struct IlaWin IlaWin;
struct IlaWin {
    const char      *id;
    const char      *title;
    WORD             def_l, def_t, def_w, def_h;   /* default rect (h/w = inner size hints) */
    WORD             min_w, min_h;
    BOOL             sizeable;
    ULONG            idcmp;
    /* callbacks */
    BOOL (*create)(IlaWin *w);           /* build gadgets (w->glist), may set w->menu */
    void (*destroy)(IlaWin *w);          /* free gadgets */
    void (*render)(IlaWin *w);           /* full redraw of custom content */
    void (*handle)(IlaWin *w, struct IntuiMessage *m);   /* GT-filtered message */
    void (*update)(IlaWin *w);           /* model changed: refresh gadgets/content */
    /* state */
    struct Window   *win;
    struct Gadget   *glist;
    struct Menu     *menu;
    APTR             data;
    BYTE             forget;         /* its place is not to be saved (its size gadget was off the screen) */
};

BOOL winmgr_open(IlaWin *w);
void winmgr_close(IlaWin *w);
void winmgr_toggle(IlaWin *w);
void winmgr_store(IlaWin *w);            /* remember position in prefs */
void winmgr_rebuild(IlaWin *w);          /* re-create gadgets (after resize) */
void winmgr_update_all(void);
IlaWin *winmgr_find(struct Window *win);
void winmgr_close_all(BOOL remember_open);
void winmgr_snap(IlaWin *w, UWORD qualifier);   /* moved or resized: against the others and the screen's edges (not with Shift) */
void winmgr_fit(IlaWin *w);              /* Fit to screen: as large as the free room around it lets it be */
void winmgr_fit_all(void);
void winmgr_keep_start(void);            /* the places read from the prefs, for winmgr_check_out */
BOOL winmgr_check_out(IlaWin *only);     /* size gadgets outside the screen: ask, and forget those places; FALSE = cancelled */

/* ---------------- application state ---------------- */
typedef struct {
    Song                  *song;
    Mixer                  mix;
    Player                 player;
    struct SignalSemaphore lock;        /* held by audio while rendering a buffer */

    struct Screen         *scr;
    APTR                   vi;
    struct DrawInfo       *dri;
    struct TextFont       *font;
    struct TextAttr        ta;
    struct MsgPort        *port;        /* shared IDCMP port */
    UWORD                  fw, fh;      /* font cell size */

    /* audio */
    BOOL                   audio_ok;
    char                   audio_name[64];
    BYTE                   sig_pos;     /* audio -> GUI: play position changed */
    volatile BOOL          vgm_tick;    /* VGM playing: audio signals every buffer */

    /* editor state (OctaMED terminology) */
    int  cur_block, cur_seq, cur_row, cur_track, cur_col;
    int  octave, step, cur_instr;
    BOOL edit_mode;
    int  last_vis_row, last_vis_block;

    char filename[256];
    BOOL modified;
    BOOL quit;
    char status[128];

    IlaPrefs prefs;
} App;

extern App app;

/* global menu strip, shared by all windows (winmgr.c) */
extern struct Menu *app_menu;

/* windows (defined in gui/ *.c) */
void tracker_follow(void);      /* win_tracker.c: the play position moved, only what changed is drawn */
void tracker_release(void);     /* win_tracker.c: frees what belongs to the screen, before it closes */
extern IlaWin win_main, win_tracker, win_instr, win_chiplab, win_vgm, win_v2s, win_assist, win_compact, win_seq, win_mixer, win_sample, win_synth, win_midi, win_finetune;
void finetune_begin(Song *pending, int keep);   /* gui/win_finetune.c: a conversion's instruments, one by one */
void mixer_win_vu(void);                     /* gui/win_mixer.c */

/* plugins (plugins.c) */
void plugins_load(void);
void plugins_attach(void);                   /* after every player_init() */
void plugins_unload(void);
int  plugins_count(void);
const char *plugins_name(int i);
void plugins_activate(int i);
ULONG plugins_signals(void);
void plugins_signal(ULONG sigs);
int  plugins_midi_count(void);                /* plugins with MIDI out */
void plugins_midi_out(const uint8_t *msg, int len);   /* MIDI clock process */
const char *plugins_midi_port(void);

/* midi.c */
void midi_init(void);
void midi_shutdown(void);
void midi_attach(void);                       /* after every player_init() (plugins_attach does it) */
void midi_render_begin(ULONG latency_frames); /* audio process, around player_render */
void midi_render_end(void);
void midi_sync(BOOL drop);                    /* before freeing a song (drop: also what is queued) */
void midi_stop_notes(void);
void midi_reset(BOOL full);
void midi_send_now(const uint8_t *data, int len);
void midi_in_put(const unsigned char *msg, int len);
ULONG midi_in_signal(void);
void midi_in_handle(void);
void editor_midi_note(int note, int vol, BOOL on);   /* editor.c: a note from MIDI in */

/* VGM editor (gui/win_vgm.c) */
BOOL vgmed_load_mem(const uint8_t *d, uint32_t n, const char *name);
void vgmed_set_source(const char *path, const uint8_t *d, uint32_t n);   /* the file the VGM came from */
void vgmed_link_source(Song *n, int keep);    /* a conversion's samples linked to it (o.src_vgm was 1) */
int  vgmed_link_copy(Song *n, int keep);      /* linked as a copy (fine tune): TRUE = the copy stays at Commit */
void vgmed_song_changed(void);
void vgmed_store_to_song(void);
void vgmed_follow(void);
void vgmed_shutdown(void);
int  vgmed_marks(uint32_t *s, uint32_t *e);
uint8_t *vgmed_serialise(uint32_t *len);
void v2s_reset(void);                        /* gui/win_v2s.c */
void app_replace_song(Song *n);              /* main.c: install a new song, keep the VGM */

/* helpers */
void ila_log(const char *fmt, ...);   /* debug log (LOG=file argument) */
int  ila_log_enabled(void);
void audio_diag(const int16_t *buf, ULONG frames, ULONG rate);
void audio_diag_flush(void);
void ila_diag_note(const char *s);
void app_lock(void);
void app_unlock(void);
void app_status(const char *fmt, ...);
void app_set_modified(BOOL m);
void app_new_song(void);
void app_select_song(int idx);               /* another song of the project */
void app_add_song(void);
void app_remove_song(void);
BOOL app_load_song(const char *path);
BOOL app_save_song(const char *path);
void app_play(PlayMode mode);
void app_stop(void);
void app_continue(void);
void app_continue_block(void);        /* the block in a loop from the cursor row (Cont Block) */
void app_handle_key(struct IntuiMessage *m);   /* global OctaMED-style keys (editor.c) */
void app_handle_menu(UWORD code);              /* main.c */
void editor_key_up(UWORD code);                /* key release: stop jam */
Block *app_block(void);
void app_title_update(void);
BOOL app_filter_get(void);                   /* the Amiga low-pass (LED) filter */
void app_filter_set(BOOL on);
void app_filter_user(BOOL on);               /* the Filter switch: also kept in the prefs */
void app_filter_attach(void);                /* the song's 0FF8 / 0FF9 switch the real filter (after every player_init) */

/* screen */
BOOL screen_open(void);
void screen_close(void);
BOOL screen_ask_mode(void);
BOOL screen_ask_font(void);

/* audio backends */
BOOL audio_start(void);
void app_audio_switch(void);                 /* the other output (prefs.audio_paula) without a restart */
void audio_stop(void);

/* requesters */
BOOL req_file(const char *title, char *path, int pathlen, const char *pattern, BOOL save, char *dir);
int  req_files(const char *title, char **out, int max, const char *pattern, char *dir);   /* multi-select, malloc()ed paths */
void app_import_vgm_files(char **paths, int n);   /* each VGM a song of the project, instruments shared */
void req_message(const char *title, const char *fmt, ...);
BOOL req_confirm(const char *title, const char *fmt, ...);
LONG req_choice(const char *title, const char *gadgets, const char *body);
void gui_bar(IlaWin *w, struct Gadget *g, int percent);   /* win_v2s.c: a progress bar over a gadget */   /* 1.. from the left, 0 = rightmost */

/* drawing helpers */
void draw_bevel(struct RastPort *rp, WORD x, WORD y, WORD w, WORD h, BOOL recessed);
void draw_text(struct RastPort *rp, WORD x, WORD y, UBYTE fg, UBYTE bg, const char *s, int len);

#endif
