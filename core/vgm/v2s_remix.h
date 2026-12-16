/*
 * IlaMED - compact remix: the music of a VGM played again with tiny material
 *
 * Not a conversion of the chip's sound: a module of 4 channels whose instruments are single cycles (with a short attack)
 * taken from each timbre, and short excerpts for drums and noises. Envelopes and slides go to the volume column and
 * effects; one note at a time per track. Where asked ("move"), a wave whose chip timbre changes while the note sounds is a
 * row of cycles taken from the chip one after the other, and the instrument's loop walks over them (Instrument.wave_*). Where asked, a column of several channels is instead mixed from what the chip
 * plays, as the compact module does (v2s_compact.h). No chord is built from waves and there is no arpeggio. Three channels carry the music; the fourth holds what a game's sound effects
 * may steal (percussion, doubled parts).
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_V2S_REMIX_H
#define ILA_V2S_REMIX_H

#include "vgm2song.h"

#ifdef __cplusplus
extern "C" {
#endif

#define V2R_OUT 0xFF
#define V2R_SFX 3                         /* the column a game's effects may take (percussion, doubles) */

typedef struct {
    uint8_t col[V2S_MAX_CHAN];            /* each channel of the report: column 0-3 (V2R_SFX = the stealable one) or V2R_OUT */
    uint8_t whole[V2S_MAX_CHAN];          /* 1: its sounds are kept whole, as excerpts (speech) */
    int8_t  db[V2S_MAX_CHAN];
    uint8_t chords[4];                    /* 1: the column's channels sound together, mixed from the chip */
    uint8_t move[V2S_MAX_CHAN];           /* 1: the channel's waves may move, where the chip's timbre does */
    int     given;                        /* 0: the columns are proposed (and written here) */
    int     sfx;                          /* the Paula channel (0-3) of column V2R_SFX */
    int     max_bytes;                    /* the ILBK file's limit, 0 = none */
} V2ROptions;

#define V2R_MOVING 48
typedef struct { int chan, windows, wait, bytes, notes; double at, change, first; } V2RMoving;  /* a moving wave. at: the chip note it is taken
                                           * from (s); wait: ticks a window; change: the least likeness of its spectrum to the last window's
                                           * (1 = the same); first: the first time the module strikes it (s) */
#define V2R_EXCERPTS 64
typedef struct { int chan, rate, looped; double at, chip, asked, kept; } V2RExcerpt;  /* a sample or noise of the chip. at: where its
                                           * model note is (s); chip: the seconds the chip sounds it; asked: those the track lets it
                                           * sound before the next note; kept: those in the sample. rate 0: it became a wave */
typedef struct {
    uint32_t size, samples;               /* ILBK bytes; of which sample data */
    int      step, fits, sounds, instruments;
    int      notes[V2S_MAX_CHAN], heard[V2S_MAX_CHAN];  /* notes of each channel, and those the module plays */
    uint8_t  track[V2S_MAX_CHAN];         /* the Paula channel each went to, V2R_OUT = none */
    uint8_t  drum[V2S_MAX_CHAN];          /* 1: taken as percussion */
    int8_t   twin[V2S_MAX_CHAN];          /* the channel it doubles, -1 = none */
    int      lead[V2S_MAX_CHAN];          /* of heard: the notes a column plays as its own note */
    int      mix_step, mix_lost;          /* the mix: how far its samples were reduced (-1: no mix), its notes that fell on one row */
    uint8_t  mixed[V2S_MAX_CHAN];         /* 1: the channel is in the mix */
    int      nex;
    V2RExcerpt ex[V2R_EXCERPTS];
    int      nmv;
    V2RMoving mv[V2R_MOVING];
} V2RReport;

int v2s_remix(const VgmFile *v, const V2SOptions *o, V2ROptions *c, Song *s, V2SReport *r, V2RReport *rr);

#ifdef __cplusplus
}
#endif

#endif
