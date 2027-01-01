/* IlaMED for FamiOS - what the front end's files share.
 *
 * The FamiOS version is laid out as the AmigaOS one: the main window with the panel (panel.c) and a window for each
 * view beside it (windows.c). Everything below the shell is IlaMED's portable core (core/), unchanged: the song model,
 * the player, the mixer and the file formats.
 *
 * Threads: the core's sound process (core_asio) calls the player for every block of sound. Whatever the player reads
 * (the song, the player, the mixer) is changed only between audio_lock and audio_unlock, as the AmigaOS version does
 * with its semaphore.
 *
 * License: GPL-2.0-or-later */
#ifndef ILAMED_FAMIOS_H
#define ILAMED_FAMIOS_H

#include <exec/types.h>
#include "core/core_bytes.h"
#include "core/core_scrollbar.h"
#include "song.h"
#include "mixer.h"
#include "player.h"
#include "fmt_mod.h"
#include "fmt_medexp.h"
#include "vgm/vgmplay.h"
#include "sampleops.h"
#include "synthedit.h"
#include "vgm/vgm2song.h"
#include "vgm/v2s_compact.h"

struct Screen;
struct DrawInfo;
struct Window;
struct RastPort;
struct TextFont;
struct Offscreen;

#define PROGRAM_NAME "IlaMED"
enum { PATH_BYTES = 512, SAY_BYTES = 200 };

/* The views, each with its window: the first nine in the order of the View menu; the last three open from the VGM Editor. */
enum { VIEW_NONE = -1, VIEW_BLOCK, VIEW_SEQUENCE, VIEW_INSTRUMENTS, VIEW_MIXER, VIEW_VGM, VIEW_SAMPLE, VIEW_SYNTH, VIEW_MIDI, VIEW_CHIPLAB, VIEW_MODULE, VIEW_COMPACT,
       VIEW_FINETUNE, VIEWS };

struct App {
    Song *song;
    Mixer mix;
    Player player;
    /* The editor's place, with OctaMED's names. */
    LONG cur_block, cur_seq, cur_row, cur_track, cur_col, cur_instr, octave, step;
    int edit_mode, follow, ext_cols, modified;
    int view;                       /* the view at work, whose window is below; VIEW_NONE: the main window's shell */
    int focus;                      /* the view whose window was used last: Undo is the VGM's when it was the VGM's */
    int refreshing;                 /* inside a window's refresh: draw only, start no long work */
    char path[PATH_BYTES];          /* the song's file, "" when never saved */
    struct Screen *screen;
    struct DrawInfo *info;
    struct Window *main;            /* the main window: menus, panel, status line */
    /* The window of the view at work (windows.c, view_bind), NULL while it is closed. */
    struct Window *window;
    struct RastPort *rp;
    struct TextFont *mono;          /* fixed-width letters of the editor and the lists */
    LONG cell_wide, cell_tall, cell_base;
    LONG left, top, right, bottom;  /* the view's place in the window */
};
extern struct App app;

/* ---- ilamed.c: the shell ---- */
/* What an item of the menus, a button or a key does; false when the program is to end. */
enum {
    A_ABOUT = 1, A_NEW, A_OPEN, A_VGM_BATCH, A_SAVE, A_SAVE_AS, A_IMPORT_SAMPLE, A_SAVE_SAMPLE, A_EXPORT, A_EXPORT_MED, A_EXPORT_ILB, A_CLOSE,
    A_UNDO, A_REDO, A_CUT, A_COPY, A_PASTE, A_CUT_BLOCK, A_COPY_BLOCK, A_INSERT_ROW, A_DELETE_ROW, A_EDIT_MODE,
    A_VIEW_BLOCK, A_VIEW_SEQUENCE, A_VIEW_INSTRUMENTS, A_VIEW_MIXER, A_VIEW_VGM, A_VIEW_SAMPLE, A_VIEW_SYNTH, A_VIEW_MIDI, A_VIEW_CHIPLAB, A_FOLLOW, A_EXT_COLS,
    A_SONG_SETTINGS, A_RENAME_SONG, A_SONG_NEXT, A_SONG_PREV, A_SONG_ADD, A_SONG_DEL, A_BLOCK_NEW, A_BLOCK_CLONE, A_BLOCK_DELETE, A_BLOCK_SETTINGS, A_BLOCK_RENAME,
    A_SEQ_INSERT, A_SEQ_DELETE, A_SEQ_SET,
    A_PLAY_SONG, A_PLAY_BLOCK, A_CONTINUE, A_STOP, A_CONT_BLOCK,
    A_INSTR_SETTINGS, A_INSTR_RENAME, A_INSTR_CLEAR, A_MIX_SETTINGS,
    A_QUALITY_NEAREST, A_QUALITY_LINEAR, A_QUALITY_CUBIC, A_QUALITY_SINC, A_TEXT_SMALL, A_TEXT_MEDIUM, A_TEXT_LARGE, A_PAULA, A_FILTER, A_EXPORT_STREAM, A_EXPORT_STREAM8, A_EXPORT_WAV, A_EXPORT_SPEECH,
    A_FIT_ONE, A_FIT_ALL, A_KEYS_SYNTH,
    A_PLUGIN = 700,
    A_QUIT = 900
};
int  act(LONG action);
int  filter_get(void);                          /* the Amiga's audio filter is on */
void song_touched(void);                        /* the song changed: title, menus, tool bar */
void title_now(void);
void menus_now(void);
int  may_lose_work(void);                       /* true when nothing unsaved would be lost, or the user agreed */
Block *cur_block(void);                         /* the block in the editor, cur_block kept in range */
void choose_instrument(LONG instr);             /* the current instrument */
char *add_hex(char *to, ULONG value, int digits);
char *add_padded(char *to, ULONG value, int digits);   /* decimal, with leading zeros */
void mono_text(struct RastPort *rp, LONG x, LONG y, const char *text, LONG length, ULONG pen, ULONG back);
LONG piano_note(UWORD code);                    /* OctaMED's piano on the keys (raw codes): the note, or 0 */
void jam_key_down(UWORD code, UWORD qualifier); /* a note key heard, not written, until let go */

/* ---- panel.c: the main window's panel and status line ---- */
void say(const char *words);                    /* the status line */
void say2(const char *first, const char *second);
void draw_info(void);                           /* the panel's values, where they changed; the windows that follow them */
void draw_tools(void);                          /* the panel's buttons, where they changed */
void panel_size(LONG *wide, LONG *tall);        /* what it needs inside the window's borders, the menus included */
void panel_layout(void);
void panel_draw(void);                          /* the main window, whole */
int  panel_press(LONG x, LONG y);               /* false when the program is to end */
const char *panel_tip(LONG x, LONG y);
void rename_song_asked(void);                   /* the name edited where it is shown */

/* ---- windows.c: a window for each view ---- */
int  view_bind(int view);                       /* app.window, app.rp and the view's place are this view's; what they were */
void view_unbind(int was);
struct Window *asking(void);                    /* the window a requester belongs to: the one at work, or the main one */
struct Window *view_window(int view);
int  view_is_open(int view);
void set_view(int view);                        /* its window opened, or brought to the front */
void view_toggle(int view);
void view_close_ask(int view);                  /* closed at the end of the loop's pass */
void draw_view(void);                           /* the view at work, whole; every window when it is the shell */
void views_draw(void);                          /* every open window */
void views_place(void);
void views_stale(ULONG views);                  /* drawn again at the end of the loop's pass (a bit for each view) */
void views_changed(int what);                   /* the same, from what changed (CHANGED_CELLS...) */
void views_follow(void);
void views_settle(void);                        /* the end of the pass */
void views_menus(int on);                       /* the menus given to every window, or taken off them */
void views_open(void);
void views_close(void);
void views_box_changed(int view, UWORD qualifier);   /* moved or resized (view, or VIEW_NONE: the panel): snapped */
void views_fit(int view);                       /* Fit to screen: as large as the free room around it lets it be */
void views_fit_all(void);
void views_check_out(void);                     /* at the end: size gadgets off the screen, save those places or not */
ULONG views_signal(void);
void view_refresh(int view);
void view_resized(int view);
int  view_press(LONG x, LONG y, UWORD qualifier);   /* for the bound view */
void view_move(LONG x, LONG y);
void view_release(void);
void view_wheel(int down);
int  view_key(UWORD code, UWORD qualifier);
const char *view_tip(LONG x, LONG y);
int  view_right_wanted(LONG x, LONG y);          /* the right button is the view's there (not the menus') */
void view_right_press(LONG x, LONG y);

/* ---- audio.c: the sound, through core_asio ---- */
int  audio_begin(int paula_only, const char **why);
void audio_end(void);
int audio_select_song(int idx);                     /* another song of the project: 1 when it was there */
const char *audio_switch(int paula_only, int interp);   /* NULL when it worked, else why not */
void audio_lock(void);
void audio_unlock(void);
ULONG audio_signal(void);                       /* the play position moved */
int  audio_running(void);
const char *audio_words(void);                  /* "AHI, 44100 Hz", "Paula, 28603 Hz", "No sound" */
void audio_song_mix(void);                      /* the song's master, gain, echo and separation into the mixer */
void audio_set_song(Song *song);                /* a new song in place (the old one is the caller's to free) */
void play(PlayMode mode);
void play_from(int position);                  /* the song from this position of the sequence */
void play_continue(void);
void play_continue_block(void);                 /* the block in a loop from the cursor row (Cont Block) */
void play_stop(void);
int  playing(void);
void jam_note(LONG voice, LONG note);           /* a note of the current instrument heard (keyboard) */
void jam_off(LONG voice);                       /* the key let go: the note stops only with Keys play like a synth */
int  preview_sounding(void);                    /* a note of the keys, or the audition, is heard */
void preview_stop(void);                        /* those notes stopped (Stop, the right mouse button) */
/* Every voice that plays the instrument's frames or synth waveforms stopped, before they are freed or replaced
 * (the player's own player_stop_instr finds voices only by their track's current instrument). Under audio_lock. */
void instrument_silence(LONG instrument);
void freeze_chip_instruments(void);             /* chip instruments without their sample rendered before they play */

/* ---- history.c: Undo and Redo, through core_undo ---- */
enum { CHANGED_CELLS, CHANGED_BLOCKS, CHANGED_SONG, CHANGED_INSTRUMENT, CHANGED_SAMPLE };
int  history_begin(void);
void history_reset(void);                       /* a song opened or made new: no steps, the state now kept */
/* After a change: what changed (CHANGED_CELLS of block index, CHANGED_SAMPLE of instrument index...) becomes a step. */
void history_changed(int what, LONG index);
/* The same, without a step: the state kept as "now" is the new one (a chip rendered, the end of a drag). */
void history_settle(int what, LONG index);
/* Before the core changes instrument's sample frames in place: a copy of its own when the history shares them. False
 * without memory for the copy (the change must not be made). */
int  history_own_sample(LONG instrument);
/* Before instrument's sample or synth is replaced or freed (a sample loaded, the instrument cleared, a chip rendered):
 * frames the history shares are left to it, and the instrument's pointer to them is cleared (its voices stopped). */
void history_drop_sample(LONG instrument);
/* Before the live song is freed or replaced: the samples the history shares are left to it. */
void history_let_go(Song *song);
int  history_undo(void);
int  history_redo(void);
int  history_can_undo(void);
int  history_can_redo(void);
void history_end(void);

/* ---- files.c: songs, samples, the MOD export, drops ---- */
int  open_song_file(const char *path);          /* asks nothing: the caller asked about unsaved work */
void open_song_asked(void);                     /* File > Open */
void open_given(const char *path);              /* a second start or a drop: asks about unsaved work first */
int  save_song(int ask_name);
void new_song(void);
void load_sample_asked(void);
void save_sample_asked(void);
void export_mod_asked(void);
void export_med_asked(void);
void export_ilb_asked(void);
void export_stream_asked(int bits4);
void export_wav_asked(void);
void export_speech_asked(void);
void take_drop(const char *path);
/* convert.c: a song made from SNES music or a VGM (NULL when none was made); convert_vgm_save writes the assisted
 * conversion's .mod once the song is in the window */
Song *convert_spc(const UBYTE *d, ULONG size);
void instrument_resample_asked(void);                       /* view_instruments.c: Resample... */
extern LONG vgm_conv_quality, vgm_conv_keep, vgm_conv_short;                               /* view_vgm.c: the conversion quality, 0-2 */
void convert_vgm_batch(char (*paths)[PATH_BYTES], int n);   /* each VGM a song of the project, instruments shared */
void import_vgm_files_asked(void);              /* File > Import VGM files as songs... */
void song_imported(int idx);                    /* songs were added: go to idx, the project is modified */
Song *convert_vgm(const VgmFile *file, const V2SOptions *options, int assisted_way);
Song *convert_vgm_compact(const VgmFile *file, const V2SOptions *options, const V2COptions *columns, char *msg, int size);
void  convert_vgm_save(const char *drawer);

/* A song made by a conversion in place of the live one, not saved yet (Save offers an .ilmd beside source); a VGM's
 * conversion also asks where to save the assisted .mod. */
void adopt_converted(Song *song, const char *source, int vgm);

void set_song(Song *song);                      /* a song in place of the live one, which is freed */

/* ---- panels.c: values set in FamiOS's panels ---- */
void song_settings_asked(void);
void block_settings_asked(void);
void instrument_settings_asked(void);
void mix_settings_asked(void);
int  mod_options_asked(ModExportOpts *options);  /* the MOD export's choices; false when given up */
void song_values_now(LONG tracks, LONG bpm, LONG tpl, LONG lpb);    /* set, with their Undo step */
void block_values_now(LONG rows, LONG tracks);

/* ---- view_block.c: the block editor ---- */
void block_place(void);
void block_draw(void);
void block_draw_rows(void);                     /* the rows only (cursor moved, a note typed) */
int  block_press(LONG x, LONG y, UWORD qualifier);
void block_move(LONG x, LONG y);
void block_release(void);
int  block_key(UWORD code, UWORD qualifier);
void block_wheel(int down);
const char *block_tip(LONG x, LONG y);
void block_copy(int whole_block, int cut);
void block_paste(void);
void block_insert_row(int all_tracks);
void block_delete_row(int all_tracks);
void block_end(void);
int  editor_columns(void);
void editor_go_block(LONG block);

/* ---- view_sequence.c: the playing sequence and the blocks ---- */
void sequence_place(void);
void sequence_draw(void);
int  sequence_press(LONG x, LONG y, UWORD qualifier);
void sequence_move(LONG x, LONG y);
void sequence_release(void);
int  sequence_key(UWORD code, UWORD qualifier);
void sequence_tick(ULONG seconds, ULONG micros);
const char *sequence_tip(LONG x, LONG y);
void sequence_insert(void);
void sequence_delete(void);
void sequence_shift(int down);
void sequence_set_block(void);
void block_new_asked(void);
void block_clone_asked(void);
void block_delete_asked(void);
void block_rename_asked(void);
void sequence_end(void);

/* ---- view_instruments.c ---- */
void instruments_place(void);
void instruments_draw(void);
int  instruments_press(LONG x, LONG y, UWORD qualifier);
void instruments_move(LONG x, LONG y);
void instruments_release(void);
int  instruments_key(UWORD code, UWORD qualifier);
void instruments_tick(ULONG seconds, ULONG micros);
const char *instruments_tip(LONG x, LONG y);
void instrument_clear_asked(void);
void instrument_rename_asked(void);
void instruments_end(void);
const char *instrument_kind(const Instrument *in);

/* ---- view_mixer.c ---- */
void mixer_place(void);
void mixer_draw(void);
void mixer_meters(void);                        /* the meters only */
int  mixer_press(LONG x, LONG y, UWORD qualifier);
void mixer_move(LONG x, LONG y);
void mixer_release(void);
int  mixer_key(UWORD code, UWORD qualifier);
void mixer_wheel(int down);
const char *mixer_tip(LONG x, LONG y);
void mixer_end(void);

UBYTE *read_file(const char *path, ULONG *size);   /* files.c: the whole file (FreeVec it), NULL after saying why */

/* ---- plugins.c: .ilp plugins ---- */
void plugins_load(void);
void plugins_attach(void);                      /* after every player_init(), under the sound's lock */
void plugins_unload(void);
int  plugins_count(void);
const char *plugins_name(int i);
void plugins_activate(int i);
ULONG plugins_signals(void);
void plugins_signal(ULONG sigs);

/* ---- midi.c, view_midi.c: MIDI ---- */
extern int midi_in_active, midi_read_vol, midi_read_keyups, midi_thru, midi_kill_cc, midi_in_ch;
void midi_init(void);
void midi_attach(void);
void midi_render_begin(ULONG latency_frames);
void midi_render_end(void);
void midi_sync(int drop);
void midi_stop_notes(void);
void midi_send_now(const UBYTE *data, int len);
void midi_reset(int full);
void midi_shutdown(void);
int  midi_active(void);
const char *midi_why(void);
ULONG midi_in_signal(void);
void midi_in_handle(void);
void block_midi_note(LONG note, LONG vol, int on);
void midi_place(void);
void midi_draw(void);
int  midi_press(LONG x, LONG y, UWORD qualifier);
void midi_move(LONG x, LONG y);
void midi_release(void);
int  midi_key(UWORD code);
void midi_wheel(int down);
void midi_tick(ULONG seconds, ULONG micros);
const char *midi_tip(LONG x, LONG y);
void midi_end(void);

/* ---- view_chiplab.c: the Chip Sample Lab ---- */
void chiplab_place(void);
void chiplab_draw(void);
void chiplab_leave(void);
int  chiplab_press(LONG x, LONG y, UWORD qualifier);
void chiplab_move(LONG x, LONG y);
void chiplab_release(void);
int  chiplab_key(UWORD code, UWORD qualifier);
void chiplab_key_up(UWORD code);
void chiplab_wheel(int down);
const char *chiplab_tip(LONG x, LONG y);

/* ---- view_synth.c: the Synth Editor ---- */
void synth_place(void);
void synth_draw(void);
int  synth_press(LONG x, LONG y, UWORD qualifier);
void synth_move(LONG x, LONG y);
void synth_release(void);
int  synth_key(UWORD code, UWORD qualifier);
void synth_wheel(int down);
const char *synth_tip(LONG x, LONG y);

/* ---- view_sample.c: the Sample Editor ---- */
void sample_place(void);
void sample_draw(void);
int  sample_press(LONG x, LONG y, UWORD qualifier);
void sample_move(LONG x, LONG y);
void sample_release(void);
int  sample_key(UWORD code, UWORD qualifier);
void sample_wheel(int down);
void sample_clip(int what);                  /* view_sample.c: 0 Cut, 1 Copy, 2 Paste, on the shared clipboard */
const char *sample_tip(LONG x, LONG y);
int  sample_right_wanted(LONG x, LONG y);
void sample_right_press(LONG x, LONG y);
void sample_tick(ULONG seconds, ULONG micros);   /* the line of the frame playing */
void sample_end(void);

/* ---- view_finetune.c: Instrument fine tune, a VGM conversion's instruments one at a time before they go in ---- */
/* pending: the conversion (its VGM copied in it), now the view's; must_keep: the copy stays in the project at Commit;
 * source: the VGM's name, for the converted song. */
void finetune_begin(Song *pending, int must_keep, const char *source);
void finetune_place(void);
void finetune_draw(void);
int  finetune_press(LONG x, LONG y, UWORD qualifier);
void finetune_move(LONG x, LONG y);
void finetune_release(void);
int  finetune_key(UWORD code, UWORD qualifier);
void finetune_wheel(int down);
int  finetune_right_wanted(LONG x, LONG y);
void finetune_right_press(LONG x, LONG y);
void finetune_tick(ULONG seconds, ULONG micros);
const char *finetune_tip(LONG x, LONG y);
void finetune_leave(void);                      /* the window closes: the pending conversion is thrown away */

/* ---- wave.c: a sample's wave, for the Sample Editor and the fine tune view ---- */
struct WaveView {
    ULONG vs, vlen;                 /* the frames shown */
    LONG left, top, right, bottom;  /* where, in the bound window */
    LONG cursor;                    /* x of the line of the frame playing, -1 = none drawn */
    int drag;                       /* a loop marker held: 1 the start, 2 the end */
    struct ScrollBar bar;           /* under the wave: the part in view */
};
int   audition_plays(const Instrument *in);     /* the audition voice plays in's frames */
void  audition_loop(const Instrument *in, int continuous);  /* its loop changed: heard at once (under audio_lock) */
void  wave_all(struct WaveView *v, const Sample *s);
/* the wave, the range a-b shaded, the loop's markers, the frame playing; empty: the words when there is no sample */
void  wave_draw(struct WaveView *v, struct Offscreen *back, const Instrument *in, ULONG a, ULONG b, const char *empty);
void  wave_cursor(struct WaveView *v, const Instrument *in);  /* the line of the frame playing moved (not under the lock) */
ULONG wave_frame(const struct WaveView *v, const Sample *s, LONG x);
int   wave_grab(struct WaveView *v, const Sample *s, LONG x, LONG y);   /* a loop marker taken by the mouse */
int   wave_drag(struct WaveView *v, Sample *s, LONG x);  /* the marker held moved: true when the loop changed (under audio_lock) */
/* a loop point (which: 0 the start, 1 the end) set at frame, heard at once: true when it changed (takes the lock) */
int   wave_loop_point(Instrument *in, int which, ULONG frame, int continuous);
/* Left / Right: the loop's start a frame back or on, with Shift its end, with Ctrl to the rising zero crossing that
 * way. 0: not such a key; 1: used; 2: the loop changed (takes the lock) */
int   wave_loop_key(Instrument *in, UWORD code, UWORD qualifier, int continuous);
void  wave_zoom(struct WaveView *v, const Sample *s, int in, LONG x);   /* in or out, the frame at x staying put */
void  wave_bar_draw(struct WaveView *v, const Sample *s, LONG top, LONG bottom);
int   wave_bar_press(struct WaveView *v, const Sample *s, LONG x, LONG y);  /* true when the view scrolled */
int   wave_bar_drag(struct WaveView *v, const Sample *s, LONG x, LONG y);
int   loop_values_asked(const Sample *s, ULONG *start, ULONG *len);   /* the loop's start and length in a panel */

/* ---- view_vgm.c: the VGM Editor, VGM to module and Compact module windows ---- */
void vged_place(void);
void vged_draw(void);
int  vged_press(LONG x, LONG y, UWORD qualifier);
void vged_move(LONG x, LONG y);
void vged_release(void);
int  vged_key(UWORD code, UWORD qualifier);
void vged_wheel(int down);
void vged_tick(ULONG seconds, ULONG micros);
const char *vged_tip(LONG x, LONG y);
void vged_end(void);
int  vged_load(const char *path, const UBYTE *d, ULONG size);   /* a VGM or VGZ, into the editor */
void vged_keep_for_conversion(void);           /* the song about to be set comes from this VGM */
void vged_song_changed(void);                   /* a project opened or made: its VGM is the editor's */
void vged_store_to_song(void);                  /* before the project is saved: the edited VGM goes into it */
int  vged_loaded(void);
ULONG vged_serial(void);                        /* changes when another VGM takes the editor's place */
int  vged_dirty(void);
int  vged_playing(void);
void vged_stop(void);
int  vged_can_undo(void);
int  vged_can_redo(void);
int  vged_undo(void);
int  vged_redo(void);
/* Solo is for listening only: the tracks' own mute flags are kept aside while a track is solo. */
void solo_forget(void);                         /* solo off, the song's own mutes back (before saving, undo...) */
int  track_muted(LONG track);                   /* the song's own mute, solo or not */
void track_set_mute(LONG track, int on);        /* the song's own mute changed (an Undo step) */

#endif
