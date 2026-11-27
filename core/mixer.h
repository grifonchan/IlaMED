/*
 * IlaMED - software mixer.
 * One mixer, one stereo 16-bit stream. Sample voices (tracker tracks and
 * preview) and external streams (chip live preview, VGM player) all end
 * up here; audio backends (AHI, Paula) only pull the final buffer.
 * Integer only (no FPU in the hot path).
 * License: GPL-2.0-or-later
 */
#ifndef ILA_MIXER_H
#define ILA_MIXER_H

#include "ila_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MIX_TRACK_VOICES 64  /* one per track (song.h MAX_TRACKS) */
#define MIX_JAM      MIX_TRACK_VOICES   /* first of the 4 preview/jam voices */
#define MIX_VOICES   (MIX_TRACK_VOICES + 4)
#define MIX_STREAMS  4

typedef struct {
    const int16_t *data;
    uint32_t length;
    uint32_t loop_start, loop_len;  /* loop_len 0 = one shot */
    uint32_t pos;                   /* integer position */
    uint32_t frac;                  /* 16-bit fraction */
    uint32_t step;                  /* 16.16 */
    int      vol;                   /* 0..64 */
    int      pan;                   /* -16..16 */
    int      active;
    int      lvol, rvol;            /* cached 0..1024 */
} MixVoice;

/* external stream: must ADD frames into acc (interleaved stereo int32) */
typedef void (*MixStreamFn)(void *ud, int32_t *acc, uint32_t frames);

typedef struct {
    uint32_t  rate;
    int       master;               /* 0..64 */
    int       stereo_sep;           /* 0..16 (16 = full) */
    MixVoice  v[MIX_VOICES];
    MixStreamFn stream_fn[MIX_STREAMS];
    void     *stream_ud[MIX_STREAMS];
    int32_t  *acc;
    uint32_t  acc_frames;
    /* peak meters (per voice, 0..32767), decayed by the GUI */
    int       peak[MIX_VOICES];
} Mixer;

int  mixer_init(Mixer *m, uint32_t rate, uint32_t max_frames);
void mixer_free(Mixer *m);
void mixer_play(Mixer *m, int voice, const int16_t *data, uint32_t len,
                uint32_t loop_start, uint32_t loop_len, uint32_t offset);
void mixer_stop(Mixer *m, int voice);
void mixer_set_rate(Mixer *m, int voice, uint64_t hz_16_16);  /* playback rate in Hz (16.16, 64-bit) */
void mixer_set_vol(Mixer *m, int voice, int vol, int pan);
int  mixer_add_stream(Mixer *m, MixStreamFn fn, void *ud);    /* returns slot or -1 */
void mixer_remove_stream(Mixer *m, MixStreamFn fn, void *ud);
/* Mix 'frames' (<= max_frames) into interleaved stereo int16 */
void mixer_render(Mixer *m, int16_t *out, uint32_t frames);

#ifdef __cplusplus
}
#endif

#endif
