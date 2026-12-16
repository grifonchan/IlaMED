/*
 * IlaMED - SNES music (.spc) import: the file is played on an emulated SNES
 * sound chip and what the eight voices do is written down as a module.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_SPC_H
#define ILA_SPC_H

#include "../song.h"
#include "../vgm/v2s_compact.h"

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

/* For the compact module (v2s_compact_src): the notes of the eight voices and each voice's sound alone, dry. Plays the
 * file for up to secs seconds (0 = 240) and looks for the point the music goes round. r gets the channels. d must stay
 * until spc_compact_close(). o: progress is not used */
int  spc_compact_open(const uint8_t *d, uint32_t size, int secs, V2CSource *src, V2SReport *r, char *msg, int msglen);
/* after spc_compact_open(): 1 = the voices' stems with the chip's echo (the default), 0 = without */
void spc_compact_echo(V2CSource *src, int on);
void spc_compact_close(V2CSource *src);

#ifdef __cplusplus
}
#endif

#endif
