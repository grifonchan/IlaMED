/*
 * IlaMED - tick based replayer, OctaMED-style command set:
 *
 *  00xy arpeggio          01xx slide up          02xx slide down
 *  03xx portamento        04xy vibrato           05xy porta+volslide
 *  06xy vibrato+volslide  07xy tremolo           08xy hold/decay
 *  09xx ticks per line    0Axy volume slide      0Bxx position jump
 *  0Cxx set volume (hex)  0Dxy volume slide
 *  0F00 pattern break     0F01-F0 tempo (BPM)    0FF1 replay once on tick 3
 *  0FF2 delay 3 (=1F30)   0FF3 retrigger 2 (=1F02)
 *  0FF4 delay 1/3 line    0FF5 delay 2/3 line    0FFD set pitch, no replay
 *  0FFE stop              0FFF note off
 *  11xx fine slide up     12xx fine slide down   14xy vibrato (fine)
 *  16xx loop              18xx cut after xx ticks 19xx sample offset
 *  1Axx fine vol up       1Bxx fine vol down     1Dxx break to line xx
 *  1Exx repeat line       1Fxy delay x / retrigger y
 *  2000 play backwards    20xx move position xx*256 (signed)
 *  21xx / 22xx slide up / down by a fixed ratio: frequency * (1 +- xx/2048) per tick
 *  2FE1-E6 echo depth (E1 = 1/64 .. E6 = 1/2, as OctaMED)   2FD0-D4/DC-DF OctaMED stereo separation
 *  2Bxx tempo 240+xx BPM  2Cxx OctaMED SPD tempo (xx/0.264 BPM)
 * 2Exx track pan (signed: F0 left .. 00 .. 10 right)
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_PLAYER_H
#define ILA_PLAYER_H

#include "song.h"
#include "mixer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PLAY_STOP = 0, PLAY_SONG, PLAY_BLOCK } PlayMode;

typedef struct {
    int      instr;          /* current instrument 1..255 */
    int      note;           /* last note */
    int32_t  period;         /* 1/16 period units (PAL clock based) */
    int32_t  porta_target;
    int      porta_speed;
    int      vol;            /* 0..64 */
    int      vib_pos, vib_speed, vib_depth;
    int      trem_pos, trem_speed, trem_depth;
    int      arp;            /* arpeggio arg for current line */
    int      cmd[2], arg[2]; /* commands of current line */
    int      cut_tick;
    int      delay_tick;     /* note delay pending (-1 none) */
    int      retrig;
    int      retrig_at;      /* 0FF1: one retrigger at this tick (0 = none) */
    int      loop_row, loop_count;
    Cell     pending;        /* delayed cell */
    int      vib_out, trem_out;
    int      arp_out;        /* arpeggio: temporary period offset (1/16 units) */
    uint32_t last_offset;    /* 19xx / 9xx memory (19 00 reuses it) */
    int      pan, pan_set;   /* 2E: pan -16..16 overrides the track pan */
    MedSynState syn;         /* OctaMED synth / hybrid instrument state */
    int      hold, decay;    /* OctaMED hold/decay of samples: hold ticks left (-1 off), decay per tick */
    int      hold_sus;       /* the next row sustains the hold (hold symbol) */
    int32_t  freq;           /* SONGF_MED_MIX: playback frequency in whole Hz, as OctaMED keeps it ... */
    int32_t  freq_per;       /* ... valid while period == freq_per */
} PlayTrack;

typedef struct {
    Song      *song;
    Mixer     *mix;
    PlayMode   mode;
    int        seq_pos;
    int        block;
    int        row;
    int        tick;
    int        tpl;
    int        bpm;
    int        bpm_frac;         /* hundredths */
    int        repeat_line;      /* 1E command */
    int        repeating;        /* current row is a repetition (no new notes) */
    int        next_row;         /* -1 none */
    int        next_seq;         /* -1 none */
    uint32_t   tick_frames;      /* 24.8 fixed */
    uint32_t   frames_left;      /* 24.8 fixed */
    PlayTrack  t[MAX_TRACKS];
    int        ended;            /* song reached end (for offline render) */
    int        loop_count;       /* times the song wrapped around */
    /* called on every tick while playing (plugins); runs inside player_render */
    void     (*tick_hook)(void *ud, int tick, int row);
    void      *tick_ud;
    /* playback position callback hint for GUI */
    volatile int  vis_row, vis_block, vis_seq;
    /* keyboard preview: synth / hybrid instruments run their tables on these */
    PlayTrack  jam[4];
    int        jam_syn;          /* bit v: jam voice v runs a synth script */
    uint32_t   jam_frames_left;  /* 24.8: tick clock of the jam voices while the song is stopped */
} Player;

void player_init(Player *p, Song *s, Mixer *m);
void player_start(Player *p, PlayMode mode, int seq_pos, int block, int row);
void player_stop(Player *p);
/* jam a note (keyboard input / preview), voice = MIX_JAM..MIX_JAM+3 */
void player_jam(Player *p, int voice, int instr, int note);
void player_jam_off(Player *p, int voice);
/* stop every voice (tracks and jam) that plays instrument instr: call it, under the lock, before
 * changing the instrument's memory (synth editor) */
void player_stop_instr(Player *p, int instr);
/* Render audio, running the sequencer */
void player_render(Player *p, int16_t *out, uint32_t frames);
/* Period helpers (also used by MOD export) */
int32_t player_note_period(int note, int finetune);   /* 1/16 units */

#ifdef __cplusplus
}
#endif

#endif
