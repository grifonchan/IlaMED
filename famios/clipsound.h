/* IlaMED (FamiOS) - samples on the shared clipboard (clipsound.c). License: GPL-2.0-or-later */
#ifndef ILA_CLIPSOUND_H
#define ILA_CLIPSOUND_H
#include <exec/types.h>
#include "song.h"

/* Frames a..b of the sample on the clipboard, as AIFF (16 bits) and 8SVX (8 bits) together; false when it could not. */
int clipsound_put(const Sample *s, ULONG a, ULONG b);
/* The sound the clipboard holds (AIFF, 8SVX, or the first sound file copied in FamiFiles) as mono frames (ila_alloc,
 * ila_free them), their count and rate set; NULL after saying why. */
int16_t *clipsound_take(ULONG *frames, ULONG *rate);

#endif
