/* IlaMED - windowed-sinc interpolation tables for the mixer.
 * 16 taps, 1024 phases, Kaiser window; one table per playback-step range
 * (above step 1 the cutoff follows 1/step, so high notes do not alias).
 * Built once at run time (mix_sinc_init, called by mixer_init) with the
 * libm-free helpers of ila_math.h. License: GPL-2.0-or-later */
#ifndef ILA_SINC_TAB_H
#define ILA_SINC_TAB_H

#include <stdint.h>

#define MIX_SINC_TAPS    16     /* taps at position -7 .. +8 */
#define MIX_SINC_HALF    7      /* taps before the position */
#define MIX_SINC_PHASES  1024
#define MIX_SINC_TABLES  7
#define MIX_SINC_SHIFT   14     /* coefficients scaled to 2^14 */

/* table k is for steps (16.16) <= mix_sinc_bound[k]; above the last bound the last table is used */
extern const uint32_t mix_sinc_bound[MIX_SINC_TABLES];
extern int16_t (*mix_sinc)[MIX_SINC_PHASES][MIX_SINC_TAPS];    /* [MIX_SINC_TABLES] */

/* returns 0 if out of memory (the mixer then falls back to cubic) */
int mix_sinc_init(void);

#endif
