/*
 * IlaMED - assisted VGM conversion: the converter says what it would use
 * (tempo, speed, patterns, MOD size, channels), the user accepts or sets limits, and
 * the song is converted and written as a MOD inside them.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_V2S_ASSIST_H
#define ILA_V2S_ASSIST_H

#include "vgm2song.h"
#include "../fmt_mod.h"

#ifdef __cplusplus
extern "C" {
#endif

#define V2S_MOD_MAX_PATTERNS 100

typedef struct {
    int    bpm;               /* 32..255 */
    int    tpl;               /* ticks per row, 1..31 */
    int    patterns;          /* proposal: used; request: at most */
    int    max_kb;            /* proposal: size of the MOD; request: at most */
    int    channels;          /* proposal: the tracks the song takes; request: at most (4 = a ProTracker M.K., more = xCHN),
                               * the voices packed into them as Convert does with its track limit */
    double seconds;           /* proposal only: length of the song */
    double loop_at;           /* proposal only: where the loop starts (a block starts there), 0 = none */
    int    frame_bpm;         /* proposal only: SID music, the BPM at which a tick is one call of its player
                               * (rows of whole calls keep the notes on time), 0 = none */
} V2SPlan;

/* Convert as plain Convert does, into s, and measure the result */
int v2s_assist_propose(const VgmFile *v, const V2SOptions *o, Song *s, V2SPlan *p, char *msg, int msglen);
/* patterns of 64 rows the song takes at this tempo and speed */
int v2s_assist_patterns(const V2SPlan *proposal, int bpm, int tpl);
/* lower want->bpm (then raise want->tpl) until the song fits want->patterns; 0 = it cannot */
int v2s_assist_fit(const V2SPlan *proposal, V2SPlan *want);
/*
 * s holds the proposed conversion and is converted again when tempo or speed
 * differ. mod receives the module (buf_free() it). Returns 0 with the
 * reason in msg when the limits cannot be met; nothing is cut silently.
 */
int v2s_assist_apply(const VgmFile *v, const V2SOptions *o, const V2SPlan *proposal, const V2SPlan *want,
                     Song *s, IlaBuf *mod, ModWarnings *w, char *msg, int msglen);

#ifdef __cplusplus
}
#endif
#endif
