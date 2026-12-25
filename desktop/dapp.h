/*
 * IlaMED desktop (Linux / Windows) - application state and UI toolkit.
 *
 * The desktop front end reuses core/ unchanged (song, player, mixer, file
 * formats) and draws an OctaMED SoundStudio-like interface itself, into a
 * software framebuffer that SDL3 shows scaled (UI zoom 1x-4x). Internal
 * windows can be moved, resized and closed; their positions are saved.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_DAPP_H
#define ILA_DAPP_H

#include <SDL3/SDL.h>
#include "song.h"
#include "player.h"
#include "mixer.h"
#include "font_data.h"
#include "ila_types.h"

#define ILA_DESKTOP_VERSION ILA_VERSION_STR

/* ---------------- palette (same as the Amiga version) ---------------- */
enum {
    PEN_BG, PEN_BLACK, PEN_WHITE, PEN_ACCENT, PEN_DARK, PEN_CURSOR, PEN_ED_BG, PEN_ED_TEXT,
    PEN_ED_BEAT, PEN_ED_NOTE, PEN_ED_INSTR, PEN_ED_CMD, PEN_ED_PLAY, PEN_ED_MUTED, PEN_RED, PEN_GREEN,
    PEN_TITLE, PEN_TITLE_OFF, NUM_PENS
};

/* ---------------- drawing (ui.c) ---------------- */
typedef struct { int x, y, w, h; } Rect;

void ui_init(int w, int h);                   /* (re)size the framebuffer */
uint32_t *ui_pixels(void);
int  ui_w(void);
int  ui_h(void);
void ui_clip(Rect r);                         /* drawing is clipped to r */
void ui_noclip(void);
void ui_fill(int x, int y, int w, int h, int pen);
void ui_hline(int x, int y, int w, int pen);
void ui_vline(int x, int y, int h, int pen);
void ui_bevel(int x, int y, int w, int h, int recessed);
void ui_text(int x, int y, int fg, int bg, const char *s);   /* bg < 0 = transparent */
void ui_textn(int x, int y, int fg, int bg, const char *s, int n);
void ui_set_font(int idx);
int  ui_fw(void);
int  ui_fh(void);
void ui_text_center(Rect r, int fg, const char *s);

/* ---------------- input state for immediate-mode widgets ---------------- */
typedef struct {
    int mx, my;             /* mouse in framebuffer pixels */
    int down, pressed, released;   /* left button */
    int rpressed;           /* right button pressed this frame */
    int wheel;              /* +1 up / -1 down */
    int consumed;           /* a widget took the click */
} UiInput;
extern UiInput ui_in;

int  ui_hit(Rect r);
int  ui_button(Rect r, const char *label);                  /* 1 when clicked */
int  ui_toggle(Rect r, const char *label, int on);          /* returns new state */
/* "label [-] value [+]": returns 1 when the value changed */
int  ui_spin(int x, int y, const char *label, int lw, int *v, int vmin, int vmax, const char *fmt);
/* scrollable list; label(i) fills the text of row i. Returns 1 when the user picked a row */
int  ui_list(Rect r, int count, int *sel, int *scroll, void (*label)(int i, char *buf, int n));
int  ui_slider(Rect r, int *v, int vmin, int vmax);                /* 1 when changed */
/* text field: click to edit, Return/Tab/click elsewhere commits, Esc cancels.
 * Returns 1 when the user committed a new text into buf. id = any unique pointer */
int  ui_text_field(Rect r, const void *id, char *buf, int maxlen);
int  ui_int_field(Rect r, const void *id, long *v, long vmin, long vmax);
int  ui_text_focused(void);
void ui_text_commit(void);                                         /* commit the field in edit at its next draw */
int  ui_text_key(const SDL_KeyboardEvent *e);
void ui_text_input(const char *s);
int  ui_confirm(const char *msg);                                  /* main.c: Yes/No box */
int  ui_choice(const char *msg, const char *const *labels, int n); /* main.c: n buttons, -1 = the last (cancel) */

/* ---------------- internal windows (win.c) ---------------- */
typedef struct DWin DWin;
struct DWin {
    const char *id, *title;
    int  x, y, w, h;          /* outer rect in framebuffer pixels (font cells for defaults) */
    int  def_x, def_y, def_w, def_h, min_w, min_h;   /* in font cells */
    int  open, resizable;
    void (*draw)(DWin *w, Rect inner);
    int  (*key)(DWin *w, const SDL_KeyboardEvent *e);        /* active window first; 1 = handled */
    void (*keyup)(DWin *w, const SDL_KeyboardEvent *e);
    void (*on_close)(DWin *w);
};

void win_register(DWin *w);
void win_open(DWin *w);
void win_close(DWin *w);
void win_toggle(DWin *w);
void win_front(DWin *w);
DWin *win_active(void);
void win_draw_all(void);
int  win_mouse(void);               /* window frame interactions; 1 = handled */
void win_reset_layout(void);
void win_fit(DWin *w);                 /* Fit to screen: as large as the room around it lets it be */
void win_fit_all(void);
void win_load_layout(const char *ini);
void win_save_layout(FILE *f);

/* ---------------- application ---------------- */
typedef struct {
    Song     *song;
    Mixer     mix;
    Player    player;
    SDL_Mutex *lock;
    SDL_AudioStream *audio;
    int       audio_ok;
    uint32_t  rate;

    int  cur_block, cur_seq, cur_row, cur_track, cur_col;
    int  octave, step, cur_instr;
    int  edit_mode;
    int  ext_cols;          /* 2nd effect + volume columns */
    int  interp;            /* mixer interpolation MIX_INTERP_* (default sinc) */
    int  follow;            /* follow the play position */
    /* MIDI menu (OctaMED's names), saved in the settings */
    int  midi_in_active, midi_read_vol, midi_read_keyups, midi_thru, midi_kill_cc, midi_in_ch;

    char filename[1024];
    int  modified;
    int  quit;
    char status[160];

    int  font, zoom;        /* prefs */
    int  win_x, win_y, win_w, win_h, win_state;  /* the program's own window at the last exit; state 1 maximized, 2 full screen */
    char pref_path[1024];   /* settings file */
} App;

extern App app;
extern DWin win_main, win_tracker, win_mixer, win_instr, win_seq, win_sample, win_export, win_chiplab, win_vgm, win_v2s, win_assist, win_compact, win_plugins, win_synth, win_midi, win_finetune;
/* win_finetune.c: the instruments of a conversion to look at before Commit (it takes pending; keep = its VGM stays copied) */
void finetune_begin(Song *pending, int keep);

/* plugins.c */
void plugins_load(void);
void plugins_attach(void);   /* after every player_init() */
void plugins_unload(void);
int  plugins_midi_count(void);
void plugins_midi_out(const uint8_t *msg, int len);
const char *plugins_midi_port(void);

/* midi.c */
void midi_init(void);
void midi_shutdown(void);
void midi_attach(void);
void midi_render_begin(uint32_t latency_frames);
void midi_render_end(void);
void midi_sync(int drop);
void midi_stop_notes(void);
void midi_reset(int full);
void midi_send_now(const uint8_t *data, int len);
int  midi_active(void);
void midi_in_put(const unsigned char *msg, int len);
void midi_in_handle(void);
void editor_midi_note(int note, int vol, int on);   /* menu.c: pull-down menus across the top of the screen */
int  menu_bar_h(void);
void menu_mouse(void);        /* before the windows: takes the mouse on the menus */
void menu_draw(void);         /* after the windows */
int  menu_key(const SDL_KeyboardEvent *e);   /* 1 = taken (every key while a menu is open) */
int  menu_is_open(void);
void menu_test_open(const char *spec);
/* main.c, for the menus */
void app_about(void);
/* a modified song: Save, Save as, Don't save or Cancel. 1 = go on now; 0 = not now (cancelled, or a save dialog is open:
 * once the song is saved, then is done: one of DISCARD_*, path for DISCARD_DROP) */
enum { DISCARD_NEW = 1, DISCARD_QUIT, DISCARD_LOAD, DISCARD_DROP };
int  app_ask_discard(int then, const char *path);
void app_request_vgm_batch(void);            /* file dialog: several VGM files, each a song of the project */
void app_import_vgm_files(char **paths, int n);
void app_save_prefs(void);
int  app_fullscreen(void);
void app_toggle_fullscreen(void);

/* editor.c */
void app_request_midimsg(int save);                 /* main.c: file dialog for the MIDI window */
void midiwin_load_msg(const char *path);            /* win_midi.c */
void midiwin_save_msg(const char *path);

/* win_vgm.c */
int      vgmed_load_mem(const uint8_t *d, uint32_t n, const char *name);
void     vgmed_song_changed(void);
void     vgmed_store_to_song(void);
uint8_t *vgmed_serialise(uint32_t *len);
void     vgmed_shutdown(void);
void     vgmed_save_file(const char *path);
int      vgmed_export(const char *path, int what, char *report, int len);   /* what: 0 WAV, 1 stream 8 bits, 2 stream 4 bits */
void     app_request_vgm_save(void);
void     app_replace_song(Song *n);

void app_lock(void);
void app_unlock(void);
void app_status(const char *fmt, ...);
void app_progress(const char *what, int percent);   /* bar shown at once, during a long job */
void app_set_modified(int m);
void app_play(PlayMode m);
void app_continue(void);
void app_continue_block(void);     /* the block in a loop from the cursor row (Cont Block) */
void app_stop(void);
void app_new_song(void);
void app_select_song(int idx);               /* another song of the project */
void app_add_song(void);
void app_remove_song(void);
int  app_load_song(const char *path);
int  app_save_song(const char *path);
void app_request_load(void);
void app_request_save(int ask);
void app_request_export(void);
void app_request_export_med(int version);   /* OctaMED MMD1/2/3 */
void app_request_export_ilb(void);          /* ILBK: every song of the project for the game player */
void app_request_export_stream(int bits4);  /* .ilastream: the current song already mixed, for player/ils.c */
void app_request_export_wav(void);          /* the current song as a WAV */
void app_request_speech(void);              /* a WAV made a mono .ilastream (speech for games) */
void app_request_vgm_export(int what);       /* the VGM editor's VGM: 0 WAV, 1 stream 8 bits, 2 stream 4 bits */
void app_request_assist_save(void);
void assist_save_mod(const char *path);           /* win_vgm.c */
void app_request_sample(void);
void app_resample_instr(int ix, uint32_t rate);
void vgmed_set_source(const char *path, const uint8_t *d, uint32_t n);   /* win_vgm.c: the file the VGM came from */   /* main.c: Resample (from the chip patch or the original VGM) */
void app_request_sample_save(void);
void app_request_patch(int save);            /* Chip Lab patch files */
void chiplab_load_patch(const char *path);   /* win_chiplab.c */
void app_request_wsg_rom(void);              /* a game's Namco WSG waves (MAME ROM zip) */
void chiplab_wsg_import(const char *path);   /* win_chiplab.c */
void chiplab_save_patch(const char *path);
void app_set_font(int idx);
void app_set_zoom(int z);
Block *app_block(void);

/* menu.c: pull-down menus across the top of the screen */
int  menu_bar_h(void);
void menu_mouse(void);        /* before the windows: takes the mouse on the menus */
void menu_draw(void);         /* after the windows */
int  menu_key(const SDL_KeyboardEvent *e);   /* 1 = taken (every key while a menu is open) */
int  menu_is_open(void);
void menu_test_open(const char *spec);
/* main.c, for the menus */
void app_about(void);
void app_save_prefs(void);
int  app_fullscreen(void);
void app_toggle_fullscreen(void);

/* editor.c */
int  editor_key(const SDL_KeyboardEvent *e);
void editor_key_up(const SDL_KeyboardEvent *e);
int  tracker_ncols(void);

#endif
