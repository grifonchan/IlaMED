/*
 * IlaMED - OctaMED module import (MMD0, MMD1, MMD2, MMD3).
 *
 * Layout and playback rules follow the OctaMED documentation and the
 * OpenMPT loader (Load_med.cpp, BSD-3), which is also the reference used
 * by the tests. Everything that cannot be carried over is counted in the
 * report.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_FMT_MED_H
#define ILA_FMT_MED_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int  version;            /* 0..3 */
    int  tracks;             /* tracks in the file */
    int  tracks_dropped;     /* beyond MAX_TRACKS */
    int  blocks, blocks_split;
    int  instruments;
    int  synth;              /* synth / hybrid instruments */
    int  stereo;             /* stereo samples mixed to mono */
    int  pingpong;           /* ping-pong loops unrolled */
    int  midi_instr;         /* instruments with a MIDI channel */
    int  midi_ctrl_cmds;     /* 31-3F commands on MIDI tracks */
    int  midi_msgs;          /* MIDI messages (10xx) */
    int  skipped_instr;      /* packed / unreadable */
    int  extra_songs;        /* modules chained after the first (nextmod), imported as further songs */
    int  songs_skipped;      /* chained modules that could not be imported */
    int  no_room;            /* commands lost: more than 2 per cell after the volume column */
    int  notes_clamped;      /* notes out of range */
    int  tempo_clamped;
    int  chmode58;           /* 5..8: the file is in OctaMED's 5-8 channel mode */
    uint32_t cmd_dropped[64];/* commands 00..3F that have no IlaMED equivalent */
    char msg[256];           /* one line summary */
} MedReport;

int  med_probe(const uint8_t *d, uint32_t size);
int  med_import_mem(Song *s, const uint8_t *d, uint32_t size, MedReport *rep, char *err, int errlen);
/* Multi-line description of what was lost (for the requester / CLI) */
void med_report_text(const MedReport *r, char *out, int outlen);

#ifdef __cplusplus
}
#endif

#endif
