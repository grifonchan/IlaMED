/*
 * IlaMED - SNES music (.spc) import: the file is played on an emulated SNES
 * sound chip and what the eight voices do is written down as a module.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_SPC_H
#define ILA_SPC_H

#include "../song.h"

#ifdef __cplusplus
extern "C" {
#endif

int spc_probe(const uint8_t *d, uint32_t size);
/* Convert into a cleared song. msg receives a summary (or the error). Returns 1 on success. */
int spc_import_mem(Song *s, const uint8_t *d, uint32_t size, char *msg, int msglen);
/* The same with a callback told the percent done (0-100) while the music is played through; ud is handed back. */
int spc_import_mem_progress(Song *s, const uint8_t *d, uint32_t size, char *msg, int msglen,
                            void (*progress)(void *ud, int percent), void *ud);
/* The original sound, for comparisons: frames stereo pairs at 32000 Hz, voices in mute silenced */
int spc_render(const uint8_t *d, uint32_t size, int16_t *out, uint32_t frames, int mute);

#ifdef __cplusplus
}
#endif

#endif
