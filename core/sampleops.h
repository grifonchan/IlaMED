/*
 * IlaMED - sample editing operations (portable, used by the Sample Editor)
 *
 * All ranges are [start, end) in frames. Operations keep the loop sane
 * (moved/clipped when frames are inserted or removed) and return 0 on
 * failure (out of memory / empty range).
 * License: GPL-2.0-or-later
 */
#ifndef ILA_SAMPLEOPS_H
#define ILA_SAMPLEOPS_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t *data;
    uint32_t len;
} SmpClip;

void smp_clip_free(SmpClip *c);

int smp_copy(const Sample *s, uint32_t a, uint32_t b, SmpClip *clip);
int smp_delete(Sample *s, uint32_t a, uint32_t b);
int smp_cut(Sample *s, uint32_t a, uint32_t b, SmpClip *clip);
int smp_insert(Sample *s, uint32_t at, const int16_t *d, uint32_t n);
int smp_crop(Sample *s, uint32_t a, uint32_t b);
int smp_reverse(Sample *s, uint32_t a, uint32_t b);
int smp_silence(Sample *s, uint32_t a, uint32_t b);
int smp_gain(Sample *s, uint32_t a, uint32_t b, int percent);         /* 0..400 % */
int smp_normalize(Sample *s, uint32_t a, uint32_t b);                 /* peak to full scale */
int smp_fade(Sample *s, uint32_t a, uint32_t b, int fade_in);
int smp_dc_remove(Sample *s, uint32_t a, uint32_t b);
/* change the sample rate (length changes, pitch stays: base_rate follows) */
int smp_resample(Sample *s, uint32_t new_rate);
/* A loop for a sustained sound: its end on the last rising zero crossing near the sample's end, its start on the
 * rising zero crossing whose preceding wave matches the end's best, at least a quarter of the sample back (a seamless
 * wrap). 0 = not found (too short, silent). Sets nothing: the caller writes loop_start / loop_len. */
int smp_find_loop(const Sample *s, uint32_t *start, uint32_t *len);
/* the rising zero crossing after (dir > 0) or before (dir < 0) frame from; from itself when there is none that way */
uint32_t smp_zero_cross(const Sample *s, uint32_t from, int dir);
/* A loop point moved from the keyboard or the mouse: which = 0 the start (the end stays), 1 the end; to = the frame.
 * Kept inside the sample, the loop at least 2 frames long; a loop that did not exist starts as start..end of sample.
 * Returns 1 when the loop changed. */
int smp_loop_set(Sample *s, int which, uint32_t to);
/* reduce to 8 bits (sets bits = 8, with optional TPDF dither) */
int smp_to_8bit(Sample *s, int dither);

/* single level undo */
typedef struct {
    int16_t *data;
    uint32_t len, loop_start, loop_len, base_rate;
    uint8_t  bits;
    int      valid;
} SmpUndo;
int  smp_undo_save(SmpUndo *u, const Sample *s);
int  smp_undo_restore(SmpUndo *u, Sample *s);      /* swaps: a second call redoes */
void smp_undo_free(SmpUndo *u);

#ifdef __cplusplus
}
#endif

#endif
