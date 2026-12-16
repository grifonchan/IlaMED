/*
 * IlaMED - compact module: a VGM as a 4-channel module for games, whose samples are whole chords
 *
 * The chip's voices are shared out among four columns (the Amiga's channels). The voices of a column that sound
 * together become one sample, mixed here at conversion time: no mixing while the song plays. The mixes are made of
 * the notes the music really plays; one sample serves every place where the same chord comes back, transposed too.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_V2S_COMPACT_H
#define ILA_V2S_COMPACT_H

#include "vgm2song.h"

#ifdef __cplusplus
extern "C" {
#endif

#define V2C_OUT 0xFF                      /* a channel left out */
#define V2C_COLS 8                        /* the most columns */

typedef struct V2COptions {
    uint8_t col[V2S_MAX_CHAN];            /* the column of each channel of the report, 0 to ncol - 1, or V2C_OUT. Column 3
                                           * is Paula channel 4, the one a game lends to its effects */
    int     ncol;                         /* the columns: 0 or 4 = one for each Paula channel, nothing mixed while it plays;
                                           * 5 to 8 = that many tracks, column 4 on the channel of column 0 and so on: the player
                                           * mixes them. With 7 at most column 3 stays alone on its channel */
    int8_t  db[V2S_MAX_CHAN];             /* louder or softer, dB */
    uint8_t whole[V2S_MAX_CHAN];          /* 1: a timbre that moves: its mixes are kept as the chip plays them, no loop */
    int     max_bytes;                    /* the ILBK file's limit, 0 = none */
    int     keep_order;                   /* 1: the columns are Paula channels 1-4 as given (always, over 4 columns); 0: the first three are
                                           * arranged so that left (1, 4) and right (2, 3) are about as loud */
    int     zone;                         /* 0: one sample for a sound, repitched up to 14 semitones (chords 12). N: one
                                           * for every N semitones of its notes; 1 = every pitch its own */
    int     zone_cols;                    /* the columns zone and by_length are for, a bit each; 0: all */
    int     by_length;                    /* 1: short, medium and long notes of a sound take a sample each */
    int     rate;                         /* 0: by the size limit (a source with none: 24000); else every sound at this rate, Hz */
    int     attack_ms;                    /* 0: by the size limit (150 with none); the attack kept before a sound's loop */
    int     keep_ms;                      /* a source (SPC): the most of a sound that does not loop; 0 = 3500 */
    int     both_sides;                   /* 1: a note that plays while the other side is silent is doubled there, half each */
} V2COptions;

typedef struct {
    uint32_t size;                        /* ILBK bytes */
    int      step;                        /* how far the samples were reduced to fit: 0 = not at all */
    int      fits;                        /* 0: too big even so (the song is the smallest there is) */
    int      notes, lost;                 /* notes of the chosen channels, and those that could not be played */
    int      sounds, mixes;
    double   row, s0;                     /* the grid: a row in 44.1 kHz samples, and where the first one is */
    double   gain;                        /* volume 64 with a full sample = 127 x 64 / gain of the chip's level */
} V2CReport;

/* channels and notes: first vgm_analyse(), then the columns. Converts into an empty song. o: range, row_samples */
int v2s_compact(const VgmFile *v, const V2SOptions *o, const V2COptions *c, Song *s, V2SReport *r, V2CReport *cr);

/* Which channels to put together: fills c->col (the rest of c stays). The fewest different chords, and on channel 4 the
 * column whose notes come most often. A start to change by ear, not the last word. */
int v2s_compact_propose(const VgmFile *v, const V2SOptions *o, V2SReport *r, V2COptions *c);

/* a channel's line in the windows: "[1] YM3812 ch3   368 notes   -7 dB   whole" */
void v2s_compact_label(const V2SReport *r, const V2COptions *c, int i, char *buf, int n);

/* ---- vgm2song.c: what the converter hears, for v2s_compact.c ---- */
typedef struct { uint32_t t0, t1; double pitch; int chan, ins, vol; uint8_t half; } V2SNote;   /* pitch: MIDI; ins: a sound's number;
                                           * vol 0-64; half: its period is twice the note's (a modulator at half the pitch) */
typedef struct { uint32_t t; int note; double pitch; } V2SPitch;     /* the pitch of a sounding note moved */
typedef struct { V2SNote *n; V2SPitch *p; int nn, np; uint32_t start, end, row; } V2SNotes;
int  v2s_notes(const VgmFile *v, const V2SOptions *o, V2SReport *r, V2SNotes *out);
void v2s_notes_free(V2SNotes *n);

/* ---- the same module from other music than a VGM (SPC: core/spc): the notes and each channel's sound alone ---- */
typedef struct { int chan; uint32_t from, to; } V2CHold;    /* the pitch stays as it is from..to (a vibrato) */
typedef struct {
    const char *title, *author;
    uint32_t loop;                        /* the frames at the end (notes.end) that repeat, 0 = none */
    V2SNotes notes;                       /* times in 44.1 kHz frames; points by note */
    int (*stem)(void *ud, int chan, int16_t *out, uint32_t len, const V2CHold *h, int nh);  /* mono, 44.1 kHz; 0 = failed */
    void *ud;
} V2CSource;
/* r: nchan and each channel's name and notes filled by the caller. o: progress, row_samples */
int v2s_compact_src(const V2CSource *src, const V2SOptions *o, const V2COptions *c, Song *s, V2SReport *r, V2CReport *cr);
int v2s_compact_propose_src(const V2CSource *src, const V2SOptions *o, V2SReport *r, V2COptions *c);

#ifdef __cplusplus
}
#endif

#endif
