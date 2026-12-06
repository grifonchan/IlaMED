/*
 * IlaMED - native song format: IFF "FORM ILMD"
 *
 *   VERS  u16 format version
 *   SONG  song header + sequence + track settings
 *   BLCK  one per block (rows, name, raw cells)
 *   INST  one per non-empty instrument (params, chip patch, 16-bit sample BE)
 *   SBSG  one per further song of the project: its own SONG, XTRA and BLCK chunks (the first song is at the top level,
 *         and the instruments are shared by every song); older readers skip it and see the first song only
 *   VGMD  embedded raw VGM (optional)
 * Unknown chunks are skipped, so newer files load in older versions.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_FMT_ILAMED_H
#define ILA_FMT_ILAMED_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ILMD_VERSION 3   /* 2: up to 64 tracks, blocks store their own width; 3: several songs (SBSG chunks) */

int  ilmd_save_mem(const Song *s, IlaBuf *out);
int  ilmd_load_mem(Song *s, const uint8_t *data, uint32_t size, char *err, int errlen);
int  ilmd_save(const Song *s, const char *path);
int  ilmd_load(Song *s, const char *path, char *err, int errlen);
int  ilmd_probe(const uint8_t *data, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif
