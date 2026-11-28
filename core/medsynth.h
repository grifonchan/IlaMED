/*
 * IlaMED - OctaMED synth / hybrid instruments.
 *
 * An OctaMED synth instrument is a set of short looped waveforms driven by
 * two small programs that run on every player tick: the volume table and
 * the waveform table (OctaMED "SynthSound" editor). A hybrid instrument
 * is the same, with a normal sample as waveform 0.
 *
 * The tables are kept as in the file (so they can be saved and edited)
 * and translated into a list of events, following the rules of OpenMPT's
 * MED loader and InstrumentSynth (BSD-3), which is also the reference of
 * the tests. Waveform 0 is the instrument's own sample (Instrument.smp);
 * waveforms 1..n-1 belong to the MedSynth.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_MEDSYNTH_H
#define ILA_MEDSYNTH_H

#include "ila_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MEDSYN_MAX_WAVES 64
#define MEDSYN_MAX_EV    (2 * 128 + 4)
#define MEDSYN_STOP      0xFFFF

typedef struct {
    uint8_t  type;
    uint8_t  u8;
    uint8_t  b1, b2;
    uint16_t u16;
    int16_t  i16;
} MedSynEv;

typedef struct MedSynth {
    /* as in the file */
    uint8_t  vol_tbl[128], wf_tbl[128];
    uint8_t  vol_len, wf_len;         /* 0..128 */
    uint8_t  vol_speed, wf_speed;
    uint8_t  hybrid;                  /* waveform 0 is a sample */
    uint8_t  nwaves;                  /* 1..64 (waveform 0 = Instrument.smp) */
    int16_t *wave[MEDSYN_MAX_WAVES];  /* [0] unused */
    uint32_t wlen[MEDSYN_MAX_WAVES];
    /* translated (medsynth_build) */
    MedSynEv ev[2][MEDSYN_MAX_EV];
    uint16_t nev[2];
} MedSynth;

/* per-track playing state: one per table (0 volume, 1 waveform); the
 * effects of both are combined when applied */
typedef struct {
    uint16_t cur, next, ticks_remain;
    uint8_t  step_speed, steps_remain;
    int32_t  vol_factor;              /* 0..16384 */
    int32_t  period_add;              /* Amiga period units (positive = lower pitch) */
    int32_t  semi;                    /* arpeggio, semitones up */
    int      vib_env, vib_speed, vib_depth, vib_value, vib_pos;
    int32_t  vol_step, period_step;
    uint16_t arp_off;
    uint8_t  arp_pos;
    int      hold;                    /* -1 = off */
    uint16_t decay;
    int      vol_env, vol_env_pos;    /* -1 = off; bit 7 = loop */
} MedSynScript;

typedef struct {
    MedSynScript sc[2];
    int      active;
    int      wave;                    /* current waveform, -1 = the note's start */
    int      wave_changed;            /* set by a tick: the player swaps the sample */
} MedSynState;

/* Table bytes: what each byte of a volume (vol = 1) or waveform table is. One line of
 * OctaMED's script editor is one byte. The same rules drive the player (medsynth_build). */
enum { MSR_VALUE = 0,   /* set volume / play waveform */
       MSR_CMD,         /* a command (FB HLT, FE JMP ...) */
       MSR_ARG,         /* the level of the command before it */
       MSR_ARPVAL,      /* a note of an ARP list */
       MSR_ARPEND };    /* the byte that ends an ARP list (normally FD ARE) */
/* fills role[0..n) and returns the byte position of END (the first FF command), or n */
int  medsynth_roles(const uint8_t *tbl, int n, int vol, uint8_t *role);
/* 3-letter name of a command byte in a volume / waveform table, NULL for a plain value */
const char *medsynth_cmd_name(int b, int vol);
int  medsynth_cmd_has_arg(int b, int vol);

/* allocate / free; medsynth_build() after the tables change */
MedSynth *medsynth_new(void);
void      medsynth_free(MedSynth *m);
void      medsynth_build(MedSynth *m, int hold, int decay);

/* start a note (resets the state) */
void medsynth_trigger(MedSynState *st);
/* 0E xx on the first tick: jump the waveform table to byte position xx */
void medsynth_jump(const MedSynth *m, MedSynState *st, int pos, int fresh);
/* run one tick; waveform samples are needed for envelopes (signed 8-bit view) */
void medsynth_tick(const MedSynth *m, MedSynState *st, const int16_t *wave0, uint32_t wave0_len);
/* apply to a period (1/16 Amiga units) and a volume (0..64) */
int32_t medsynth_period(const MedSynState *st, int32_t period16);
int     medsynth_volume(const MedSynState *st, int vol, int octamed_even);

/* .ilmd serialisation (big endian); returns bytes written / read, 0 on error */
uint32_t medsynth_save(const MedSynth *m, IlaBuf *b);
MedSynth *medsynth_load(const uint8_t *d, uint32_t len, int hold, int decay);

#ifdef __cplusplus
}
#endif

#endif
