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
#define SONGF_MED_HALVE  0x02   /* the samples play at half amplitude, as OctaMED "halves" them when a song goes
                                   to 5-8 channel mode (the sample data is not changed; off by default: modules
                                   saved in that mode already contain the halved samples) */
#define SONGF_MED_MIX    0x04   /* OctaMED Mix mode: pitch slides 01/02/11/12/21/22 work on the playback
                                   frequency in Hz as OctaMED's mix player does (measured on 1.03c) */
#define SONGF_PT_SWAP    0x08   /* a ProTracker song: an instrument number without a note also changes the sound that
                                   plays, when it comes to its end or to the end of its loop (cell_pt_swap); E9y without
                                   a note also plays on tick 0 (cell_pt_retrig); the periods are Paula's whole ones */
#define SONGF_PT_START   0x10   /* a ProTracker song of 4 channels (not the MODs of other trackers): a 9xx moves the start of the
                                   instrument's sample on from where it is, also for the notes without an instrument number and
                                   the retriggers after it, until the next instrument number */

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
    uint16_t width;     /* tracks this block uses, as OctaMED's tracks of a block: 0 = all (Song.tracks). The cells
                         * past it are always empty: block_cell() reads them as empty and does not write them */
} Block;

#define MIDIF_NO_NOTEOFF 0x01   /* OctaMED "Suppress NoteOff" */
#define MIDIF_EXT_PRESET 0x02   /* OctaMED "Extended Preset" (presets above 100 sent as hundreds + rest) */

typedef enum { INST_EMPTY = 0, INST_SAMPLE = 1, INST_CHIP = 2 } InstType;

/* where a sample converted from a VGM came from, to make it again from the original (Resample):
 * the project's VGM source vgm (1.., 0 = none), the chip and what it plays (as the converter's PcmSmp) */
typedef struct {
    uint8_t   vgm;        /* Song.vsrc index + 1; 0 = not from a VGM */
    uint8_t   chip, inst; /* VgmChip and its instance */
    uint32_t  start, end, loop, param;
    uint32_t  rate_mhz;   /* the converter's rate (millihertz): ADPCM-B speed, OPL drum */
    uint32_t  cur_rate;   /* the rate of the sample data now (Hz) */
    uint8_t   regs[39];   /* OPL drum: registers of channels 7-9 */
} InstrSrc;

/* a VGM file the project's instruments were converted from: found by its path (or the project's folder),
 * checked by size and CRC-32; or kept in the project (data) */
#define MAX_VSRC 64
typedef struct {
    char      path[512];
    uint32_t  size, crc;
    uint8_t  *data;       /* the file kept in the project, or NULL */
} VgmSource;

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
    /* MIDI: an instrument with a MIDI channel is played on MIDI out instead of
     * its sample (as OctaMED's MIDI instruments) */
    uint8_t   midi_ch;    /* 0 = none, 1..16 */
    uint16_t  midi_preset;/* 0 = the device's default, 1..128 (program change preset-1) */
    uint8_t   midi_flags; /* MIDIF_* */
    Sample    smp;
    /* chip instruments: the patch is rendered ("frozen") into smp */
    ChipPatch patch;
    uint8_t   chip_note;      /* MIDI note rendered */
#define FM_LOOP_MS 4000u            /* an FM sample held longer than this gets a loop, if it stands still */
    uint16_t  chip_hold_ms;
    uint16_t  chip_rel_ms;
    uint8_t   chip_dirty;     /* patch changed, needs re-render */
    uint32_t  chip_rate;      /* sample rate this instrument is rendered at; 0 = the one asked by the caller */
    InstrSrc  src;            /* a sample converted from a VGM: how to make it again */
    /* OctaMED synth / hybrid: tables + extra waveforms (NULL for plain samples);
     * waveform 0 is smp. Owned by the instrument (freed by instr_clear) */
    MedSynth *synth;
    /* moving loop (remix waves): a note starts with the loop at wave_first; every wave_wait ticks the loop (loop_len long)
     * goes wave_step on, until it rests at smp.loop_start. wave_step 0 = the loop stays (see instr_wave()) */
    uint32_t  wave_first;
    uint16_t  wave_step;
    uint8_t   wave_wait;
    /* played in steps, without interpolation: a chip's low-rate DAC (the PC Engine's DDA), whose held values are its highs */
    uint8_t   steps;
} Instrument;

/* 1: the instrument's loop moves (its fields fit the sample) */
static inline int instr_wave(const Instrument *in)
{
    return in->wave_step && in->wave_wait && in->smp.loop_len && in->wave_first < in->smp.loop_start;
}

/* MIDI controller commands 31-3F (OctaMED's MIDI Controllers window) */
enum { MIDICTL_NONE = 0, MIDICTL_CC, MIDICTL_CC_LSB, MIDICTL_RPN_MSB, MIDICTL_RPN_LSB, MIDICTL_NRPN_MSB, MIDICTL_NRPN_LSB };
typedef struct {
    uint8_t  type;       /* MIDICTL_* */
    uint16_t num;        /* controller 0-127, RPN / NRPN 0-16383 */
} MidiCtlDef;

/* MIDI messages sent by 10xx (OctaMED's MIDI Message Editor "dumps"), SysEx included */
#define MIDI_MSG_MAX 256
typedef struct {
    char      name[24];
    uint32_t  len;
    uint8_t  *data;
} MidiMsg;

typedef struct {
    int8_t  volume;      /* 0..64 */
    int8_t  pan;         /* -16..16 */
    uint8_t mute;
    uint8_t no_echo;     /* not sent to the song echo */
} TrackSettings;

/* A project holds several songs (one file, one instrument bank). The Song struct below is the project: its instruments,
 * MIDI settings and embedded VGM are shared by every song, and the fields of the song being edited or played (the
 * current one) live in it directly, so nothing that reads song->blocks, ->seq, ->bpm... changes. The other songs are
 * parked in sub[] as SubSong and are swapped in by song_select(). */
#define MAX_SONGS 64

typedef struct SubSong {
    char          name[64];
    char          author[64];
    int           tracks, bpm, bpm_frac, tpl, lpb, master_vol;
    uint32_t      flags;
    uint8_t       echo_type, echo_depth;
    uint16_t      echo_ms;
    uint8_t       echo_level;
    int8_t        echo_fb;
    int8_t        echo_fir[8];
    int8_t        med_sep;
    uint16_t      mix_gain;
    int           num_blocks;
    Block        *blocks[MAX_BLOCKS];
    int           seq_len;
    uint16_t      seq[MAX_SEQ];
    TrackSettings track[MAX_TRACKS];
} SubSong;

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
    uint8_t       echo_type;        /* 0 off, 1 normal, 2 cross (OctaMED mix echo), 3 SNES */
    uint8_t       echo_depth;       /* 1..6: each repeat is 1/2^depth of the previous */
    uint16_t      echo_ms;          /* delay 1..2000 ms */
    uint8_t       echo_level;       /* type 3: volume of the echo, /128 */
    int8_t        echo_fb;          /* type 3: feedback, /128 */
    int8_t        echo_fir[8];      /* type 3: filter on the echo (127,0.. = none), as the SNES */
    int8_t        med_sep;          /* OctaMED Mix stereo separation -4..4 (0 = none): crossfeed, see mixer.h */
    uint16_t      mix_gain;         /* % applied to the whole mix (OctaMED "volume adjust"), 100 = unity */
    int           num_blocks;
    Block        *blocks[MAX_BLOCKS];
    int           seq_len;
    uint16_t      seq[MAX_SEQ];
    Instrument    instr[MAX_INSTR + 1];  /* index 1..255 used */
    TrackSettings track[MAX_TRACKS];
    MidiCtlDef    midi_ctl[15];     /* commands 31..3F */
    int           midi_nmsg;
    MidiMsg      *midi_msg;         /* midi_nmsg messages (10xx), may be NULL */
    /* embedded raw VGM project data (VGM editor mode), may be NULL */
    uint8_t      *vgm_data;
    uint32_t      vgm_size;
    /* the VGM files the instruments were converted from (InstrSrc.vgm) */
    int           nvsrc;
    VgmSource     vsrc[MAX_VSRC];
    /* the songs of the project: nsongs >= 1, cur_song is the one held in the fields above (sub[cur_song] is NULL) */
    int           nsongs;
    int           cur_song;
    SubSong      *sub[MAX_SONGS];
} Song;

Song   *song_new(void);
void    song_free(Song *s);
void    song_clear(Song *s);           /* reset to an empty song with 1 block */
void    song_check_sources(Song *s);   /* links to a VGM source the project does not have are dropped */
void    song_free_midi_msgs(Song *s);
Block  *block_new(int rows, int tracks);
void    block_free(Block *b);
int     block_resize(Block *b, int rows);
int     block_set_tracks(Block *b, int tracks);
/* The tracks a block uses (its width), 1..tracks */
static inline int block_width(const Block *b) { return b->width && b->width < b->tracks ? b->width : b->tracks; }
/* Set it (0 or >= the song's tracks = all): the cells of the tracks taken away are cleared */
void    block_set_width(Block *b, int width);
/* A track outside the block (or past its width) reads as an empty cell (scratch, never stored) */
extern Cell block_cell_none;
static inline Cell *block_cell(Block *b, int row, int track)
{
    if ((unsigned)track >= (unsigned)block_width(b) || (unsigned)row >= b->rows) { Cell z = { 0, 0, 0, 0, 0, 0, 0, 0 }; block_cell_none = z; return &block_cell_none; }
    return &b->cells[row * b->tracks + track];
}
/* Change the number of tracks of the song and of every block (keeps data) */
int     song_set_tracks(Song *s, int tracks);
/* Several songs in one project. Instruments are shared by number. */
int     song_count(const Song *s);
/* The fields of song idx as a SubSong: for the current one a copy of the live fields (the blocks are not copied: the
 * pointers are shared, so do not free it), for another the parked one. */
const SubSong *song_view(const Song *s, int idx, SubSong *scratch);
/* For readers of files: park the live song's fields into out and leave the live song empty (no blocks); and back. */
void    song_fields_park(Song *s, SubSong *out);
void    song_fields_restore(Song *s, const SubSong *from);
int     song_adopt_parked(Song *s, SubSong *u);    /* u (heap) becomes the project's last song: its index or -1 */
int     song_select(Song *s, int idx);             /* park the current song, bring in idx: 1 on success */
int     song_new_song(Song *s);                    /* appends an empty song (not selected): its index or -1 */
int     song_remove_song(Song *s, int idx);        /* the last one cannot go; the current one moves to a neighbour */
const char *song_title(const Song *s, int idx);    /* name of any song of the project */
void    song_set_title(Song *s, int idx, const char *name);
/* Instruments: the same sound (type, parameters, sample, loop, synth tables and waveforms; not the name). */
int     instr_same(const Instrument *a, const Instrument *b);
/* Move the songs of src into dst (src is left empty and must be freed): src's instruments that dst already has are
 * not copied (their numbers in the cells are changed to dst's), the rest take free numbers in dst. Returns the index
 * of the first song added, or -1 when dst has no room for the instruments or the songs (nothing is changed then). */
int     song_merge(Song *dst, Song *src);
/* The same, but premap[i] != 0 (when premap is given) makes src's instrument i play as dst's premap[i]: the caller has
 * already made its cells fit that instrument (src's copy is left behind and freed with src). */
int     song_merge_map(Song *dst, Song *src, const uint8_t *premap);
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

/* ProTracker's periods: fine tune 0..7, -8..-1, then notes C-1..B-3. They are not the rounded equal temperament: 14 of the 36 notes
 * of fine tune 0 are one lower, and two channels that sound together beat differently */
extern const uint16_t pt_periods[16][36];

/* SONGF_PT_SWAP: does the cell change the sound that plays to the loop of in, its instrument? */
int cell_pt_swap(const Cell *c, const Instrument *in);
/* the same songs: does the sample start again on the row's first tick? (1F0y = E9y on a row without a note) */
int cell_pt_retrig(const Cell *c);
/* 23Fx (ProTracker's EFx, invert loop): how much each speed adds at every tick, at 128 a byte of the loop is inverted */
extern const uint8_t invert_speed[16];
/* marks the instruments on the tracks that have a 23Fx (their loops may change while the song plays); returns how many 23Fx there are */
int  blocks_invert(Block *const *blocks, int num_blocks, uint8_t mark[MAX_INSTR + 1]);
/* the loop is a copy of the sample's first bytes (how a MOD's loop from 0 is kept): 23Fx inverts both */
int  sample_loop_twin(const Sample *smp);

#ifdef __cplusplus
}
#endif

#endif
