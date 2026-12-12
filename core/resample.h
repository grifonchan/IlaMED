/*
 * IlaMED - lowering the rate of a sample, with the filter it needs
 *
 * What lies above half the new rate cannot be kept: without a filter it
 * comes back mirrored, at wrong pitches (a hi-hat's 14.1 kHz partial at
 * 7.9 kHz in a 22050 Hz sample).
 * License: GPL-2.0-or-later
 */
#ifndef ILA_RESAMPLE_H
#define ILA_RESAMPLE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* out[j] = in at j * step16 / 65536, band limited (Kaiser windowed sinc). step16 > 65536: the rate goes down.
 * loop_len > 0: in goes on with its loop after loop_start + loop_len, else with silence. 0 = out of memory */
int ila_downsample(const int16_t *in, uint32_t len, uint32_t loop_start, uint32_t loop_len, uint64_t step16, int16_t *out, uint32_t nout);
#ifdef __cplusplus
}
#endif
#endif
