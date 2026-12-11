/*
 * IlaMED - chip instrument patches (Chip Sample Lab)
 *
 * A ChipPatch describes a sound on a given chip in chip-neutral terms
 * (FM operators, PSG settings, wavetable). The functions here translate
 * patch + note into register writes, play it live, or render it to a
 * 16-bit mono sample.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_CHIPPATCH_H
#define ILA_CHIPPATCH_H

#include "chip.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 4-operator FM (OPM / OPN family). Operators are stored in algorithm
 * order op1..op4 (S1, S2, S3, S4). */
typedef struct {
    uint8_t ar, dr, sr, rr;   /* attack 0-31, decay1 0-31, decay2 0-31, release 0-15 */
    uint8_t sl, tl;           /* sustain level 0-15, total level 0-127 */
    uint8_t ks, mul;          /* key scale 0-3, multiple 0-15 */
    uint8_t dt, dt2;          /* detune1 0-7, detune2 0-3 (OPM only) */
    uint8_t am, ssg;          /* AM enable 0/1, SSG-EG 0-15 (OPN only) */
} FmOp;

typedef struct {
    uint8_t alg, fb;          /* algorithm 0-7, feedback 0-7 */
    uint8_t ams, pms;         /* LFO sensitivity */
    uint8_t lfo;              /* LFO freq (0 = off) */
    FmOp    op[4];
} FmPatch;

/* 2-operator FM (OPL2) */
typedef struct {
    uint8_t ar, dr, sl, rr;   /* 0-15 each */
    uint8_t tl, ksl;          /* 0-63, 0-3 */
    uint8_t mul, ksr, egt;    /* 0-15, 0/1, 0/1 (sustain) */
    uint8_t vib, am, ws;      /* 0/1, 0/1, waveform 0-3 */
} OplOp;

typedef struct {
    uint8_t con, fb;          /* connection 0/1, feedback 0-7 */
    OplOp   op[2];            /* modulator, carrier */
} OplPatch;

typedef struct {
    uint8_t  tone, noise;     /* enables */
    uint8_t  noise_period;    /* AY 0-31, SN: 0-3 (3 = use tone ch2) */
    uint8_t  noise_white;     /* SN: 1 = white noise, 0 = periodic */
    uint8_t  env_on;          /* AY hardware envelope */
    uint8_t  env_shape;       /* AY 0-15 */
    uint16_t env_period;
} PsgPatch;

typedef struct {
    int8_t   wave[32];        /* signed 8-bit (WSG uses top 4 bits) */
} WavePatch;

#define MACRO_LEN 64
/* Per-tick (60 Hz) macro, used by PSG and wavetable chips; for FM it
 * modulates the carrier level. */
typedef struct {
    uint8_t len;              /* 0 = no macro */
    uint8_t loop;             /* loop point, 0xff = hold last value */
    uint8_t vol[MACRO_LEN];   /* 0-15 */
    int8_t  arp[MACRO_LEN];   /* semitone offset */
} ChipMacro;

typedef struct ChipPatch {
    ChipType  chip;
    uint32_t  clock;          /* 0 = chip default */
    char      name[24];
    uint8_t   volume;         /* 0-15 for PSG/wave chips */
    int8_t    detune;         /* cents/2, -64..63 */
    uint8_t   fblock;         /* OPN/OPL: block + 1 the original used for this note (the key code moves the
                               * envelope rates); 0 = the lowest block that fits */
    union {
        FmPatch   fm;
        OplPatch  opl;
        PsgPatch  psg;
        WavePatch wave;
    } u;
    ChipMacro macro;
} ChipPatch;

/* Fill a pleasant default patch for the chip */
void chippatch_default(ChipPatch *p, ChipType chip);

/* Live playing state on a ChipCore (one per core) */
#define CHIPLIVE_VOICES 16
typedef struct {
    ChipCore        *core;
    const ChipPatch *patch;
    uint8_t          keymask;               /* SCC key-on mask */
    uint8_t          b0[CHIPLIVE_VOICES];   /* OPL: last 0xB0 value; OPN: last 0xA4 */
    int              note[CHIPLIVE_VOICES];
    int              tick[CHIPLIVE_VOICES];
    uint8_t          on[CHIPLIVE_VOICES];   /* 1 = key on, 2 = released */
} ChipLive;

int  chippatch_voices(ChipType t);                      /* voices usable for live play */
void chiplive_init(ChipLive *l, ChipCore *c, const ChipPatch *p);   /* also writes global setup */
void chiplive_set_patch(ChipLive *l, const ChipPatch *p);           /* reload patch on all voices */
void chiplive_note_on(ChipLive *l, int voice, int note);           /* note: MIDI 0-127 */
void chiplive_note_off(ChipLive *l, int voice);
void chiplive_tick(ChipLive *l);                                    /* call at 60 Hz */

/* Offline render: returns malloc'ed mono 16-bit sample, frames in *len.
 * hold_ms: key-on time, release_ms: tail after key off (trimmed on silence). */
int16_t *chippatch_render(const ChipPatch *p, int note, uint32_t rate,
                          uint32_t hold_ms, uint32_t release_ms, uint32_t *len);

/* Find a loop inside [from, to) whose length is a whole number of periods
 * of freq_hz, aligned on rising zero crossings. Returns 1 if found. */
int ila_find_loop(const int16_t *s, uint32_t from, uint32_t to, uint32_t rate,
                  double freq_hz, uint32_t *loop_start, uint32_t *loop_len);

double ila_note_hz(int note); /* MIDI note -> Hz (A4 = 69 = 440) */

/* Serialisation (fixed big-endian layout, used by the .ilmd CHIP chunk) */
#define CHIPPATCH_SER_SIZE 256
void chippatch_serialize(const ChipPatch *p, uint8_t out[CHIPPATCH_SER_SIZE]);
int  chippatch_deserialize(ChipPatch *p, const uint8_t *in, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif
