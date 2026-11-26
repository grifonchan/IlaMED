/*
 * IlaMED - chip patch files: native .ilpatch ("ILPT" + 256-byte patch)
 * and TFI (42-byte OPN patch used by TFM Music Maker, vgm2tfi, Furnace...).
 * License: GPL-2.0-or-later
 */
#ifndef ILA_PATCHFILE_H
#define ILA_PATCHFILE_H

#include "chippatch.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TFI_SIZE 42
#define ILPT_SIZE (4 + CHIPPATCH_SER_SIZE)

/* Detect and load. TFI files become an OPN patch on cur_chip when it is
 * an OPN/OPM chip, else on YM2612. Returns 1 ok, 0 error (err filled). */
int  patchfile_load(ChipPatch *p, const uint8_t *d, uint32_t n, ChipType cur_chip, char *err, int errlen);
void patchfile_native(const ChipPatch *p, uint8_t out[ILPT_SIZE]);
/* 4-op FM patches only (OPM/OPN); returns 0 for other chips */
int  patchfile_tfi(const ChipPatch *p, uint8_t out[TFI_SIZE]);

#ifdef __cplusplus
}
#endif

#endif
