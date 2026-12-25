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
#define MIX_ECHO_MAX_MS 2000    /* OctaMED SoundStudio echo: up to 2 s */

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
    int      rev;                   /* playing backwards (OctaMED 20) */
    int      half;                  /* 1 = half amplitude (OctaMED 5-8 channel "halved" samples) */
    int      looped;                /* has wrapped at least once: before the loop start comes the loop end */
    int      lvol, rvol;            /* cached 0..1024 */
    uint8_t  dry;           /* not sent to the echo */
    uint8_t  steps;                 /* played without interpolation: each sample value held to the next (a chip's DAC) */
    uint8_t  ended;                 /* not active because its sample came to the end (not stopped) */
    uint8_t  nx_on;                 /* the sound that follows at the end of the sample or of the loop */
    const int16_t *nx_data;
    uint32_t nx_start, nx_len;      /* its loop; nx_len 0 = silence */
} MixVoice;

/* external stream: must ADD frames into acc (interleaved stereo int32) */
typedef void (*MixStreamFn)(void *ud, int32_t *acc, uint32_t frames);

/* interpolation of the sample voices: OctaMED's mix player uses none (nearest) */
enum { MIX_INTERP_NEAREST = 0, MIX_INTERP_LINEAR, MIX_INTERP_CUBIC, MIX_INTERP_SINC };

typedef struct {
    uint32_t  rate;
    int       interp;               /* MIX_INTERP_*, default SINC (best) */
    int       master;               /* 0..64 */
    int       gain;                 /* % (100 = unity), song mix gain */
    int       stereo_sep;           /* 0..16 (16 = full) */
    MixVoice  v[MIX_VOICES];
    MixStreamFn stream_fn[MIX_STREAMS];
    void     *stream_ud[MIX_STREAMS];
    int32_t  *acc;
    uint32_t  acc_frames;
    /* peak meters (per voice, 0..32767), decayed by the GUI */
    int       peak[MIX_VOICES];
    /* global echo on the voices (OctaMED): 0 off, 1 normal, 2 cross (sides swap at every repeat) */
    int       echo_type, echo_depth;        /* each repeat is 1/2^depth of the previous one */
    uint32_t  echo_len, echo_pos;           /* delay in frames */
    /* type 3, as the SNES: the delayed signal goes through an 8-tap filter whose taps are
     * 1/32000 s apart (echo_fir[7] = newest), is added at echo_level/128 and fed back at echo_fb/128 */
    int       echo_level, echo_fb;
    int8_t    echo_fir[8];
    int32_t  *echo_buf;                     /* stereo, MIX_ECHO_MAX_MS long (allocated by mixer_init) */
    /* OctaMED Mix "stereo separation" -4..4, after the echo: n > 0 subtracts the other side
     * >> (5 - n) (wider), n < 0 adds it >> (5 + n) (narrower) */
    int       med_sep;
} Mixer;

int  mixer_init(Mixer *m, uint32_t rate, uint32_t max_frames);
void mixer_free(Mixer *m);
void mixer_play(Mixer *m, int voice, const int16_t *data, uint32_t len,
                uint32_t loop_start, uint32_t loop_len, uint32_t offset);
/* the voice plays its sample in steps, with no interpolation (until the next mixer_play) */
void mixer_set_steps(Mixer *m, int voice, int on);
void mixer_window(Mixer *m, int voice, uint32_t loop_start);   /* moving loops: loop_start only goes on */
void mixer_stop(Mixer *m, int voice);
/* change the sample of a playing voice without restarting it (OctaMED synth
 * waveforms): the position is kept, or restarts at 0 past the new end */
void mixer_swap(Mixer *m, int voice, const int16_t *data, uint32_t len, uint32_t loop_start, uint32_t loop_len);
/* ProTracker's instrument number without a note: the loop of this sample follows when the voice comes to its end or to the
 * end of its loop (no loop: silence); at once if it had already ended. A stopped voice stays silent */
void mixer_next(Mixer *m, int voice, const int16_t *data, uint32_t len, uint32_t loop_start, uint32_t loop_len);
/* play backwards; a voice that has just started jumps to the sample end */
void mixer_set_reverse(Mixer *m, int voice, int on);
void mixer_set_rate(Mixer *m, int voice, uint64_t hz_16_16);  /* playback rate in Hz (16.16, 64-bit) */
void mixer_set_vol(Mixer *m, int voice, int vol, int pan);
/* play at half amplitude, exactly (OctaMED "halve", without touching the sample) */
void mixer_set_half(Mixer *m, int voice, int on);
int  mixer_add_stream(Mixer *m, MixStreamFn fn, void *ud);    /* returns slot or -1 */
/* type 0 = off; depth 1..6; ms 1..2000. Clears the delay line when it changes. */
void mixer_set_echo(Mixer *m, int type, int depth, int ms);
void mixer_set_echo_levels(Mixer *m, int level, int fb, const int8_t fir[8]);   /* type 3 */
void mixer_set_med_sep(Mixer *m, int sep);
/* change only the depth (player command 2F): the delay line is kept */
void mixer_set_echo_depth(Mixer *m, int depth);
/* move a playing voice by delta frames in its direction (player command 20xx); ignored if it would leave the sample */
void mixer_seek_rel(Mixer *m, int voice, int32_t delta);
void mixer_remove_stream(Mixer *m, MixStreamFn fn, void *ud);
/* Mix 'frames' (<= max_frames) into interleaved stereo int16 */
void mixer_render(Mixer *m, int16_t *out, uint32_t frames);

#ifdef __cplusplus
}
#endif

#endif
