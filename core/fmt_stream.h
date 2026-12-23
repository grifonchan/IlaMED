/*
 * IlaMED - ILST (.ilastream): a song already mixed into two channels for Paula, the file the game player
 * player/ils.c (and ils_play.s) plays from memory or from the disk while it plays. Format: player/ils.h.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_FMT_STREAM_H
#define ILA_FMT_STREAM_H
#include <stdint.h>
#include "song.h"
#ifdef __cplusplus
extern "C" {
#endif

#define STREAM_PER_PAL   323           /* 3546895 / 323 = 10981 Hz */
#define STREAM_PER_NTSC  326           /* 3579545 / 326 = 10980 Hz */
#define STREAM_MAX_SEC   600           /* a song that neither ends nor loops is cut here */

typedef struct {
    int      bits4;
    uint32_t samples, loop;            /* a side; loop start (-1 = none), in samples */
    uint32_t bytes, pieces, slot;      /* the file; its pieces; bytes of the largest */
    uint32_t peak;                     /* as in the file: 65536 = the source's full scale */
    double   snr_l, snr_r;             /* 4 bits against the 8 they come from, dB */
    char     note[200];                /* how the end and the loop were found */
} StreamReport;

/* lr: 16-bit stereo (L, R...) at rate; the loop goes from frame loop (-1 = none) to the end. bits4: compressed.
 * -> a malloc'd .ilastream; 0 = out of memory or nothing to play */
int  stream_make(const int16_t *lr, uint32_t frames, uint32_t rate, int64_t loop, int bits4,
                 uint8_t **out, uint32_t *size, StreamReport *rep);
/* the current song of a project, rendered by the editor's player at 44100 Hz up to where it ends or loops */
int  stream_from_song(Song *s, int bits4, uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen);
/* a 16-bit WAV (a MAME recording), from start to end seconds (end 0 = the file's end), looping back to loop (< 0 none) */
int  stream_from_wav(const uint8_t *wav, uint32_t n, double start, double loop, double end, int bits4,
                     uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen);
/* vgm: a VgmFile (vgm/vgm.h), a VGM or a SID turned into one: the chips to its end, looping where the VGM says */
int  stream_from_vgm(const void *vgm, int bits4, uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen);
/* an SPC: the SNES sound chip itself, up to where the music goes round (found as the SPC conversion finds it) */
int  stream_from_spc(const uint8_t *spc, uint32_t n, int bits4, uint8_t **out, uint32_t *size, StreamReport *rep, char *err, int elen);
/* a WAV file (16 bits stereo, 44100 Hz) of the current song as the editor plays it, to its end or to where it goes
 * back, or of a VGM to its end; note says which */
int  wav_from_song(Song *s, uint8_t **out, uint32_t *size, char *note, int nlen, char *err, int elen);
int  wav_from_vgm(const void *vgm, uint8_t **out, uint32_t *size, char *note, int nlen, char *err, int elen);
/* both sides as the player gives them, the loop played once: malloc'd l and r of *samples each. 0 = not a valid file */
int  stream_decode(const uint8_t *f, uint32_t n, int8_t **l, int8_t **r, uint32_t *samples);
void stream_report_text(const StreamReport *r, char *out, int len);
#ifdef __cplusplus
}
#endif
#endif
