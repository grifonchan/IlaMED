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
