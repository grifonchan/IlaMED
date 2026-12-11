/* Baked game music (ILBK): the converter. The file format and its players are in player/ilb.h. */
#ifndef FMT_BAKE_H
#define FMT_BAKE_H

#include "song.h"

/* Converts every song of the project to an ILBK image (malloc'ed, free() it). The text report says what was left out.
 * Chip instruments are rendered at their own rate first (so the project is not const). Returns 1, or 0 with a message. */
int  bake_project(Song *project, uint8_t **out, uint32_t *size, char *report, int rlen);
int  bake_save(Song *project, const char *path, char *report, int rlen);
/* the Amiga 500 player's mixing rate written into the songs (0 = its default, 11015 Hz); rounded to an even Paula
 * period between 124 and 510 (28.6 kHz .. 6.95 kHz) */
void bake_set_a500_rate(uint32_t hz);

#endif
