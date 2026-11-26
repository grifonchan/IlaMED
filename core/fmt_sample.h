/* IlaMED - sample file I/O. License: GPL-2.0-or-later */
#ifndef ILA_FMT_SAMPLE_H
#define ILA_FMT_SAMPLE_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Load WAV / IFF 8SVX / raw 8-bit into an instrument (replaces its sample) */
int sample_load_mem(Instrument *in, const uint8_t *d, uint32_t size, const char *name, char *err, int errlen);
int sample_load(Instrument *in, const char *path, char *err, int errlen);
int sample_save_8svx(const Instrument *in, const char *path);
int sample_save_wav(const Instrument *in, const char *path, uint32_t rate);

#ifdef __cplusplus
}
#endif

#endif
