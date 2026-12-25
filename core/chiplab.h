/*
 * IlaMED - Chip Sample Lab engine (portable)
 *
 * Owns an editable ChipPatch, a live chip core playing it through the
 * mixer as an external stream (polyphonic preview), and the parameter
 * tables the GUI uses to show/edit a patch generically.
 *
 * Threading: chiplab_mix() runs inside mixer_render() (audio process on
 * Amiga, under app.lock). Every other call must be made with that lock
 * held. chiplab_mix() never allocates.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_CHIPLAB_H
#define ILA_CHIPLAB_H

#include "chips/chippatch.h"
#include "mixer.h"
#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    ChipPatch   patch;
    ChipCore   *core;
    ChipStream *stream;
    ChipLive    live;
    Mixer      *mix;
    int         attached;
    uint32_t    tick_step;      /* 16.16 frames per 60 Hz tick */
    uint32_t    tick_pos;       /* 16.16 */
    int         vnote[CHIPLIVE_VOICES];   /* note held by voice, -1 free */
    uint32_t    vage[CHIPLIVE_VOICES];
    uint32_t    age;
    int         gain;           /* 256 = unity */
    ChipType    cur_chip;       /* what the core was created for */
    uint32_t    cur_clock;
    int32_t     peak;           /* max |output| since the GUI last cleared it */
} ChipLab;

/* Start the lab on patch p (copied). Adds the preview stream to the mixer. */
int  chiplab_open(ChipLab *l, Mixer *mix, const ChipPatch *p);
void chiplab_close(ChipLab *l);
/* Patch edited in place (l->patch): push it to the core. Recreates the
 * core when chip or clock changed. */
int  chiplab_update(ChipLab *l);
/* Switch chip: loads the chip's default patch */
int  chiplab_set_chip(ChipLab *l, ChipType t);
void chiplab_note_on(ChipLab *l, int note);     /* MIDI note */
void chiplab_note_off(ChipLab *l, int note);
void chiplab_all_off(ChipLab *l);
int  chiplab_can_play(const ChipLab *l);
/* MixStreamFn */
void chiplab_mix(void *ud, int32_t *acc, uint32_t frames);

/* ---- generic parameter tables ------------------------------------- */
typedef struct {
    const char *name;     /* short label, <= 6 chars */
    uint16_t    off;      /* byte offset inside the patch union / op */
    int16_t     min, max;
    uint8_t     type;     /* LP_U8, LP_S8, LP_U16 */
} LabParam;
enum { LP_U8 = 0, LP_S8, LP_U16 };

/* Global (per patch) parameters of chip t: returns count */
int chiplab_global_params(ChipType t, const LabParam **out);
/* Per-operator parameters (FM/OPL): returns count, *ops = operators */
int chiplab_op_params(ChipType t, const LabParam **out, int *ops);

/* The operators patch p has: an OPL3 voice with 4op on has four where its chip has two */
int chiplab_operators(const ChipPatch *p, int ops);

/* Read/write a parameter: op = -1 for globals */
int  chiplab_get(const ChipPatch *p, const LabParam *pr, int op);
void chiplab_set(ChipPatch *p, const LabParam *pr, int op, int val);

/* PCM chips have no synthesis: "creating a sample" means passing one
 * through the chip's codec (OKI ADPCM, 8-bit PCM). In place, returns 0
 * if the chip has no codec. */
int chiplab_pcm_color(ChipType t, int16_t *d, uint32_t n);

/* ---- Namco WSG: the waves of a game's sound PROM ------------------- */
/* d is MAME's ROM zip of a Pac-Man / Galaga / Mappy style game (the PROM found by its CRC among the known ones,
 * else the smoothest 256-byte member of 4-bit values), or the 256-byte PROM itself. Fills 8 WSG patches (one
 * wave each, the PROM's 32 4-bit steps), named "<label> wave n"; *found = the member used. Returns 8, or 0 with
 * the reason in msg. */
int chiplab_wsg_rom(const uint8_t *d, uint32_t len, const char *label, ChipPatch out[8], char *found, int flen, char *msg, int mlen);
/* The patches as chip instruments of the song, rendered (note, hold and release in ms, rate): each goes into the
 * next empty slot from first on (instruments in use are left alone). Returns how many, the slots in slots[] */
int chiplab_to_song(Song *s, int first, const ChipPatch *p, int n, int note, int hold_ms, int rel_ms, uint32_t rate,
                    int *slots);

#ifdef __cplusplus
}
#endif

#endif
