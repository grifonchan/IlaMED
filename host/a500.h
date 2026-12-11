/* ilarender a500: what an Amiga 500 plays with the 68000 player, rendered on the PC (Paula simulated) */
#ifndef A500_H
#define A500_H
#include <stdint.h>
/* 16-bit stereo frames at 44100 Hz (malloc'ed; *nframes of them), or NULL. solo: channel bits (0 = all) */
int16_t *a500_render(const char *ilb, int song, int secs, int mixper, int solo, uint32_t *nframes);
#endif
