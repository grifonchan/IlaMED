/*
 * IlaMED - VGM player: drives IlaMED's chip cores from a VgmFile and mixes
 * them into the software mixer as an external stream.
 *
 * vgmplay_open() (main task) creates the cores and loads every ROM/PCM data
 * block up front, so vgmplay_mix() (audio process, under app.lock) never
 * allocates. Seeking resets the chips and replays the register writes.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_VGMPLAY_H
#define ILA_VGMPLAY_H

#include "vgm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    ChipCore   *core;
    ChipStream *st;
    uint32_t    mute;        /* bit n = logical channel n muted */
    int         gain;        /* 256 = unity */
    int32_t     peak;        /* for meters, cleared by the GUI */
} VgmPlayChip;

typedef struct {
    const VgmFile *v;
    VgmPlayChip    chip[VC_COUNT][2];
    uint32_t       out_rate;
    uint32_t       idx;          /* next event */
    uint64_t       pos;          /* current time, 44.1 kHz samples, 16.16 */
    uint32_t       step;         /* 16.16 VGM samples per output frame */
    int            playing;
    int            loops;        /* loops still allowed (-1 = forever) */
    uint32_t       end_idx;      /* stop before this event (section play), nev = whole */
    uint32_t       start_idx;    /* section start for looping a range */
    int            loop_range;   /* 1 = loop [start_idx, end_idx) */
    uint8_t       *pcm;          /* YM2612 PCM data bank (block type 0x00) */
    uint32_t       pcm_len, pcm_pos;
    int            missing;      /* chips present in the file but without a core */
    uint32_t       sid_idx;      /* SID music: the next event to hand to the SID cores ahead of its time */
    uint64_t       sid_frames;   /* frames made since the SID cores were last told the time */
    VgmStreams    *ss;           /* the file's DAC streams, their writes made as it plays (NULL: none) */
} VgmPlayer;

int  vgmplay_open(VgmPlayer *p, const VgmFile *v, uint32_t out_rate);
void vgmplay_close(VgmPlayer *p);
/* Reset the chips and replay all writes before 'time' (44.1 kHz samples) */
void vgmplay_seek(VgmPlayer *p, uint32_t time);
void vgmplay_start(VgmPlayer *p, uint32_t time, int loops);
void vgmplay_stop(VgmPlayer *p);
/* Level the player gives chip c in this file (256 = unity) */
int  vgmplay_chip_gain(const VgmFile *v, VgmChip c, int inst);
/* Mute logical channels of a chip (bit n = channel n) */
void vgmplay_set_mute(VgmPlayer *p, VgmChip c, int inst, uint32_t mask);
uint32_t vgmplay_time(const VgmPlayer *p);       /* current time, 44.1 kHz samples */
/* MixStreamFn: adds frames to acc (interleaved stereo int32) */
void vgmplay_mix(void *ud, int32_t *acc, uint32_t frames);
/* Offline render to interleaved stereo int16 (host tools, VGM -> sample) */
void vgmplay_render(VgmPlayer *p, int16_t *out, uint32_t frames);

/* Load the QSound DSP ROM from dl-1425.bin or MAME's qsound.zip.
 * Returns 1 if loaded. */
int vgmplay_load_qsound_rom(const char *path);

#ifdef __cplusplus
}
#endif

#endif
