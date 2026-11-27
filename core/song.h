/*
 * IlaMED - song model (OctaMED-style: blocks of variable length, playing
 * sequence, up to 64 tracks, 255 instruments).
 * License: GPL-2.0-or-later
 */
#ifndef ILA_SONG_H
#define ILA_SONG_H

#include "ila_types.h"
#include "chips/chippatch.h"
#include "mixer.h"
#include "medsynth.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_TRACKS   MIX_TRACK_VOICES   /* 64, OctaMED SoundStudio limit; MOD export: up to 32 */
#define MAX_INSTR    255     /* instruments 01..FF, 0 = none (MOD export: 31, see fmt_mod.c) */
#define MAX_BLOCKS   256
#define MAX_ROWS     256
#define MAX_SEQ      999

/* Notes: 0 = empty, 1..96 = C-1..B-8, NOTE_OFF = key off ("===") */
#define NOTE_NONE  0
#define NOTE_MAX   96
#define NOTE_OFF   0x80
/* Note 13 (C-2) plays a sample at its base rate (ProTracker convention:
 * C-2 = period 428 ~ 8287 Hz). MIDI equivalent of note n is n + 35. */
#define NOTE_BASE  13
#define NOTE_TO_MIDI(n) ((n) + 35)

#define BPM_MIN 32
#define BPM_MAX 999
/* Song flags */
#define SONGF_MED_SLIDES 0x01   /* OctaMED slides: 01/02/03/05 and volume slides also act on tick 0 */
#define SONGF_MED_HALVE  0x02   /* OctaMED 5-8 channel mode: the paired tracks play at half amplitude, as
                                   OctaMED's "halved" samples (the sample data is not changed) */
#define SONGF_MED_MIX    0x04   /* OctaMED Mix mode: pitch slides 01/02/11/12/21/22 work on the playback
                                   frequency in Hz as OctaMED's mix player does (measured on 1.03c) */

typedef struct {
    uint8_t note;       /* 0, 1..96, NOTE_OFF */
    uint8_t instr;      /* 0..255 */
    uint8_t cmd, arg;   /* effect column 1 (OctaMED numbering, 00-1F) */
    uint8_t cmd2, arg2; /* effect column 2 */
    uint8_t vol;        /* 0 = none, 1..65 = volume 0..64 */
    uint8_t pad;
} Cell;

typedef struct {
    uint16_t rows;      /* 1..256 */
    uint16_t tracks;    /* width of the cell array (kept equal to Song.tracks) */
    char     name[32];
    Cell    *cells;     /* rows * tracks */
} Block;

typedef enum { INST_EMPTY = 0, INST_SAMPLE = 1, INST_CHIP = 2 } InstType;

typedef struct {
    int16_t  *data;       /* always stored as 16-bit internally */
    uint32_t  length;     /* frames */
    uint32_t  loop_start;
    uint32_t  loop_len;   /* 0 = no loop */
    uint8_t   bits;       /* original resolution: 8 or 16 (export hint) */
    uint32_t  base_rate;  /* Hz at NOTE_BASE (C-2) */
} Sample;

typedef struct {
    InstType  type;
    char      name[40];
    uint8_t   volume;     /* 0..64 */
    int8_t    transpose;  /* semitones */
    int8_t    finetune;   /* -8..7 (1/8 semitone) */
    uint8_t   hold, decay;/* OctaMED hold/decay (0 = off) */
    Sample    smp;
    /* chip instruments: the patch is rendered ("frozen") into smp */
    ChipPatch patch;
    uint8_t   chip_note;      /* MIDI note rendered */
    uint16_t  chip_hold_ms;
    uint16_t  chip_rel_ms;
    uint8_t   chip_dirty;     /* patch changed, needs re-render */
    /* OctaMED synth / hybrid: tables + extra waveforms (NULL for plain samples);
     * waveform 0 is smp. Owned by the instrument (freed by instr_clear) */
    MedSynth *synth;
} Instrument;

typedef struct {
    int8_t  volume;      /* 0..64 */
    int8_t  pan;         /* -16..16 */
    uint8_t mute;
} TrackSettings;

typedef struct {
    char          name[64];
    char          author[64];
    int           tracks;           /* 1..MAX_TRACKS: change it with song_set_tracks() */
    int           bpm;              /* 32..999 (ticks/s = bpm * 2 / 5, as ProTracker's CIA tempo) */
    int           bpm_frac;         /* hundredths of BPM (OctaMED tempos are fractional) */
    int           tpl;              /* ticks per line 1..32 */
    int           lpb;              /* lines per beat (display only) */
    int           master_vol;       /* 0..64 */
    uint32_t      flags;            /* SONGF_* */
    uint8_t       echo_type;        /* 0 off, 1 normal, 2 cross (OctaMED mix echo) */
    uint8_t       echo_depth;       /* 1..6: each repeat is 1/2^depth of the previous */
    uint16_t      echo_ms;          /* delay 1..2000 ms */
    int8_t        med_sep;          /* OctaMED Mix stereo separation -4..4 (0 = none): crossfeed, see mixer.h */
    uint16_t      mix_gain;         /* % applied to the whole mix (OctaMED "volume adjust"), 100 = unity */
    int           num_blocks;
    Block        *blocks[MAX_BLOCKS];
    int           seq_len;
    uint16_t      seq[MAX_SEQ];
    Instrument    instr[MAX_INSTR + 1];  /* index 1..255 used */
    TrackSettings track[MAX_TRACKS];
    /* embedded raw VGM project data (VGM editor mode), may be NULL */
    uint8_t      *vgm_data;
    uint32_t      vgm_size;
} Song;

Song   *song_new(void);
/* OctaMED 5-8 channel mode pairs tracks t and t+4 on one Paula channel (5: 0/4, 6: also 1/5 ...) */
int     song_med_paired(const Song *s, int track);
void    song_free(Song *s);
void    song_clear(Song *s);           /* reset to an empty song with 1 block */
Block  *block_new(int rows, int tracks);
void    block_free(Block *b);
int     block_resize(Block *b, int rows);
int     block_set_tracks(Block *b, int tracks);
/* A track outside the block reads as an empty cell (scratch, never stored) */
extern Cell block_cell_none;
static inline Cell *block_cell(Block *b, int row, int track)
{
    if ((unsigned)track >= b->tracks || (unsigned)row >= b->rows) { Cell z = { 0 }; block_cell_none = z; return &block_cell_none; }
    return &b->cells[row * b->tracks + track];
}
/* Change the number of tracks of the song and of every block (keeps data) */
int     song_set_tracks(Song *s, int tracks);
int     song_add_block(Song *s, int rows);           /* returns index or -1 */
int     song_clone_block(Song *s, int idx);          /* copy appended at the end, returns index or -1 */
void    song_delete_block(Song *s, int idx);         /* fixes up sequence */
void    instr_clear(Instrument *in);
int     instr_set_sample(Instrument *in, const int16_t *data, uint32_t len, uint32_t rate); /* copies */
/* Render a chip instrument into its sample (when dirty or forced) */
int     instr_render_chip(Instrument *in, uint32_t rate, int force);

/* Note helpers */
void    note_name(int note, char out[4]);     /* "C#2", "---", "===" */
/* playback rate (Hz) for note n of instrument; 16.16 fixed */
uint64_t instr_note_rate(const Instrument *in, int note);

#ifdef __cplusplus
}
#endif

#endif
