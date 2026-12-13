/* IlaMED for FamiOS - what the front end's files share.
 *
 * The FamiOS version is one window (FamiOS programs have one main window), with four views in place of the AmigaOS
 * version's windows: the Block editor, Sequence and blocks, Instruments and the Mixer. Everything below the shell is
 * IlaMED's portable core (core/), unchanged: the song model, the player, the mixer and the file formats.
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

#define PROGRAM_NAME "IlaMED"
enum { PATH_BYTES = 512, SAY_BYTES = 200 };

/* The views of the window, in the order of the View menu and the tool bar. */
enum { VIEW_BLOCK, VIEW_SEQUENCE, VIEW_INSTRUMENTS, VIEW_MIXER, VIEW_VGM, VIEW_SAMPLE, VIEW_SYNTH, VIEW_MIDI, VIEW_CHIPLAB, VIEWS };

struct App {
    Song *song;
    Mixer mix;
    Player player;
    /* The editor's place, with OctaMED's names. */
    LONG cur_block, cur_seq, cur_row, cur_track, cur_col, cur_instr, octave, step;
    int edit_mode, follow, ext_cols, view, modified;
    char path[PATH_BYTES];          /* the song's file, "" when never saved */
    /* The window. */
    struct Screen *screen;
    struct DrawInfo *info;
    struct Window *window;
    struct RastPort *rp;
    struct TextFont *mono;          /* fixed-width letters of the editor and the lists */
    LONG cell_wide, cell_tall, cell_base;
    LONG left, top, right, bottom;  /* the view's place in the window */
};
extern struct App app;

/* ---- ilamed.c: the shell ---- */
void say(const char *words);                    /* the status line */
void say2(const char *first, const char *second);
void song_touched(void);                        /* the song changed: title, menus, tool bar */
void title_now(void);
void menus_now(void);
void draw_info(void);                           /* the song's line under the tool bar */
void draw_view(void);                           /* the view, whole */
void draw_tools(void);
void set_view(int view);
int  may_lose_work(void);                       /* true when nothing unsaved would be lost, or the user agreed */
Block *cur_block(void);                         /* the block in the editor, cur_block kept in range */
void choose_instrument(LONG instr);             /* the current instrument */
char *add_hex(char *to, ULONG value, int digits);
char *add_padded(char *to, ULONG value, int digits);   /* decimal, with leading zeros */
void mono_text(struct RastPort *rp, LONG x, LONG y, const char *text, LONG length, ULONG pen, ULONG back);
LONG piano_note(UWORD code);                    /* OctaMED's piano on the keys (raw codes): the note, or 0 */
void jam_key_down(UWORD code, UWORD qualifier); /* a note key heard, not written, until let go */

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
void play_stop(void);
int  playing(void);
void jam_note(LONG voice, LONG note);           /* a note of the current instrument heard (keyboard) */
void jam_off(LONG voice);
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
void take_drop(const char *path);
/* convert.c: a song made from SNES music or a VGM (NULL when none was made); convert_vgm_save writes the assisted
 * conversion's .mod once the song is in the window */
Song *convert_spc(const UBYTE *d, ULONG size);
void instrument_resample_asked(void);                       /* view_instruments.c: Resample... */
extern LONG vgm_conv_quality, vgm_conv_keep;                               /* view_vgm.c: the conversion quality, 0-2 */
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
void rename_song_asked(void);                   /* ilamed.c: the name edited where it is shown */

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
const char *sample_tip(LONG x, LONG y);
void sample_end(void);

/* ---- view_vgm.c: the VGM editor and the module page ---- */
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
