/*
 * IlaMED - VGM -> module conversion (lossy, heuristic)
 *
 * Follows key-on / key-off / frequency / volume of every channel of the
 * supported chips, quantises the notes on a row grid, extracts the FM and
 * PSG voices as chip instruments (rendered to samples) and writes blocks.
 *
 * Synth chips: YM2612, YM2151, YM2203, YM2610 (FM), YM3812, SN76489,
 * AY8910 (tone and noise), K051649 (SCC) - voices become chip instruments.
 * PCM: YM2612 DAC, OKIM6295, SegaPCM, QSound, YM2610 ADPCM-A/B - the
 * samples are extracted from the ROM/data blocks (ADPCM decoded through
 * the chip cores) and become sample instruments; pitch from the rate.
 * The SSG of YM2203/2610 becomes AY voices; each OPL rhythm drum becomes a
 * sample rendered by the chip core.
 * Pitch changes of a held note (slides, vibrato, legato) become, row by row,
 * the same note again with 0FFD (no replay) and 15xx (finetune): an absolute
 * pitch in 1/8 semitone steps.
 * AY/SSG hardware envelopes become volume values (a fast repeating one: its mean).
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_VGM2SONG_H
#define ILA_VGM2SONG_H

#include "vgm.h"
#include "../song.h"

#ifdef __cplusplus
extern "C" {
#endif

#define V2S_MAX_CHAN 64

typedef struct {
    uint32_t row_samples;     /* 44.1 kHz samples per row, 0 = detect */
    int      lpb;             /* rows per beat (display/tempo), default 4 */
    int      max_tracks;      /* 1..MAX_TRACKS (64) */
    uint8_t  pick[V2S_MAX_CHAN]; /* if any set: use exactly these channels (index into report) */
    int      use_pick;
    uint32_t render_rate;     /* sample rate for chip instruments, default 22050 */
    int      bpm, tpl;        /* 0 = chosen by the converter; both set = the rows follow them */
    uint32_t start, end;      /* time range in samples (0,0 = whole file, up to the loop end) */
    int      tail_floor_db;   /* condensing: a sample's tail below this level (dB, < 0; 0 = -54) may be cut by the next note */
    int      keep_tracks;     /* 1 = one track per chip channel; 0 (default) = condensed into as few tracks as possible */
    /* called with 0..100, only when the value grows (the conversion takes a while on 68k) */
    void   (*progress)(void *ud, int percent);
    void    *progress_ud;
} V2SOptions;

typedef struct {
    VgmChip  chip;
    uint8_t  inst, ch;
    int      notes;
    int      track;           /* -1 = not converted */
    char     name[24];        /* "YM2612 ch3" */
} V2SChannel;

typedef struct {
    int        nchan;
    V2SChannel chan[V2S_MAX_CHAN];
    uint32_t   row_samples;
    double     bpm;
    int        tpl;
    int        rows;
    int        instruments;
    int        notes, notes_dropped;
    int        pcm_skipped;   /* parts not converted (OPL rhythm) */
    int        samples;       /* PCM samples found */
    int        instr_dropped; /* instruments beyond 63 */
    char       msg[256];
} V2SReport;

void v2s_defaults(V2SOptions *o);
/* Analyse only (fills the channel list and the detected grid) */
int  vgm_analyse(const VgmFile *v, const V2SOptions *o, V2SReport *r);
/* Convert into an empty song (song_clear()ed by the function). */
int  vgm_to_song(const VgmFile *v, const V2SOptions *o, Song *s, V2SReport *r);

/* v2s_batch.c: many VGM files into one project, one song each, instruments shared when they sound the same.
 * v2s_add_to_project() moves the songs of src (a conversion) into dst and leaves src empty (free it); when dst is
 * blank (a new project) its empty song goes. Returns the index of the new song in dst, -1 when dst is full.
 * *shared = instruments of src that play as one dst already had. render_rate as V2SOptions (0 = 22050). */
int  v2s_add_to_project(Song *dst, Song *src, uint32_t render_rate, int *shared);
/* Load, convert and add one file. msg gets "file: report" or the error. Returns the song index or -1. */
int  v2s_add_file(Song *dst, const char *path, const V2SOptions *o, V2SReport *r, int *shared, char *msg, int msglen);

#ifdef __cplusplus
}
#endif

#endif
