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
 *  0FF8 / 0FF9 the Amiga's filter off / on
 *  23xy ProTracker's Exy: 33y glissando (0 off), 34y / 37y waveform of vibrato / tremolo (0 sine, 1 ramp, 2 square, +4: a note
 *       does not restart it), that is 233y, 234y, 237y; 23Fy invert loop: the bytes of the instrument's loop are inverted one after
 *       the other, y = speed (0 off); it works on copies made when the song starts, the song's samples stay as they are
 *  2Bxx tempo 240+xx BPM  2Cxx OctaMED SPD tempo (xx/0.264 BPM)
 *  2Dxx OctaMED 8-channel tempo xx = 1..10 (BPM 1953.125/(10+xx): a tick of 1.28 ms x (10+xx))
 * 2Exx track pan (signed: F0 left .. 00 .. 10 right)
 *
 * On a track whose instrument has a MIDI channel the note goes to MIDI out
 * and the commands take OctaMED's MIDI meanings (manual appendix A.2, timing
 * and values measured on OctaMED SoundStudio 1.03c):
 *  05xx controller number, 00xx its value (80 = 0)   01xx / 02xx pitchbend +- 8*xx per tick (0100 centres)
 *  03xx / 13xx set pitchbend (signed xx * 64; 13 beside a note, before it)
 *  04xx modulation (CC 1)   08xx hold xx ticks, then note off   0Axx polyphonic aftertouch
 *  0Dxx channel aftertouch  0Exx pan (CC 10)   10xx send MIDI message xx   17xx volume (CC 7)
 *  1Cxx instrument preset xx (program change on its next note)   0FFA / 0FFB hold pedal on / off
 *  31-3F the song's controller commands (Song.midi_ctl)
 * 0B 0F 16 1D 1E 1F act as usual; 15 18 19 1A 1B do nothing.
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
    uint8_t  wave;           /* 23xy: bits 0-2 vibrato waveform, 3 glissando, 4-6 tremolo waveform */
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
    uint32_t start;          /* ProTracker songs: where the instrument's sample starts now. A 9xx moves it on, for the notes without an
                                instrument number and the retriggers that follow too; PT_PAST = past the end */
    uint8_t  inv, inv_cnt;   /* 23Fy: speed, and what it has added up */
    uint32_t inv_pos;        /* the byte of the loop inverted last */
    int      pan, pan_set;   /* 2E: pan -16..16 overrides the track pan */
    MedSynState syn;         /* OctaMED synth / hybrid instrument state */
    int      hold, decay;    /* OctaMED hold/decay of samples: hold ticks left (-1 off), decay per tick */
    int      snd, snd_next;  /* the instrument whose sample plays, and the one that follows it (mixer_next) */
    int      wave_cnt;       /* a moving loop: ticks to its next step (0 = it rests) */
    uint32_t wave_pos;       /* ... and where the loop starts now */
    int      hold_sus;       /* the next row sustains the hold (hold symbol) */
    int32_t  freq;           /* SONGF_MED_MIX: playback frequency in whole Hz, as OctaMED keeps it ... */
    int32_t  freq_per;       /* ... valid while period == freq_per */
    /* MIDI */
    int8_t   midi_ch;        /* channel of the sounding note (0-15), -1 none */
    int8_t   midi_note;      /* sounding MIDI note, -1 none */
    uint8_t  midi_nooff;     /* its instrument suppresses note off */
    int8_t   midi_pending;   /* note to start after this row's commands (-1 none) */
    int16_t  midi_hold;      /* ticks until the hold sends note off (-1 off) */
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
    PlayMode   stopped_mode;     /* what player_stop() interrupted, for player_continue() */
    int        ended;            /* song reached end (for offline render) */
    int        loop_count;       /* times the song wrapped around */
    /* 0FF8 / 0FF9, the Amiga's low-pass filter: filter_out (if set) switches the real one, else player_render filters */
    int        filter;           /* 0 the song said nothing, 1 off, 2 on */
    void     (*filter_out)(int on);
    int32_t    flt_rate, flt_b, flt_a1, flt_a2, flt_x[2][2], flt_y[2][2];
    /* called on every tick while playing (plugins); runs inside player_render */
    void     (*tick_hook)(void *ud, int tick, int row);
    void      *tick_ud;
    /* playback position callback hint for GUI */
    volatile int  vis_row, vis_block, vis_seq;
    /* keyboard preview: synth / hybrid instruments run their tables on these */
    PlayTrack  jam[4];
    int        jam_syn;          /* bit v: jam voice v runs a synth script */
    uint8_t    keys_synth;       /* a note key let go stops its note (else it plays on until Stop) */
    uint32_t   jam_frames_left;  /* 24.8: tick clock of the jam voices while the song is stopped */
    /* MIDI out: called inside player_render() (and from player_stop / player_jam...) with one
     * message; frame = its position in the buffer being rendered (0 outside player_render).
     * Long messages (10xx) come whole, SysEx included. msg NULL, len 0: drop what was produced
     * but not sent yet (stop / start / silence, before their note offs; the sink still sends the
     * note offs among it). NULL = MIDI instruments are silent. */
    void     (*midi_out)(void *ud, const uint8_t *msg, int len, uint32_t frame);
    void      *midi_ud;
    uint32_t   render_pos;
    int16_t    midi_prog[16];    /* program last sent on each channel (-1 none) */
    int16_t    midi_bend[16];    /* pitchbend -8192..8191 */
    uint8_t    midi_ctl[16];     /* 05xx controller number */
    uint16_t   midi_preset[MAX_INSTR + 1];   /* 1Cxx: the instruments' presets while playing */
    int8_t     jam_midi[4][2];   /* keyboard preview on MIDI: channel, note (-1 none) */
    /* 23Fy: the copies of the samples whose loops it changes, made by player_start() and freed by player_stop() */
    int16_t   *inv[MAX_INSTR + 1];
    const int16_t *inv_src[MAX_INSTR + 1];       /* what each is a copy of: an instrument edited meanwhile plays as it is */
    uint32_t   inv_len[MAX_INSTR + 1];
    uint8_t    inv_twin[MAX_INSTR + 1];
} Player;

void player_init(Player *p, Song *s, Mixer *m);
void player_start(Player *p, PlayMode mode, int seq_pos, int block, int row);
void player_stop(Player *p);
/* go on from where player_stop() interrupted: same row and mode, and the tempo in effect
 * then (from the commands played so far). 0 = nothing was interrupted */
int  player_continue(Player *p);
/* jam a note (keyboard input / preview), voice = MIX_JAM..MIX_JAM+3 */
void player_jam(Player *p, int voice, int instr, int note);
void player_jam_off(Player *p, int voice);
/* A note key let go: the note stops only when the keys behave like a synth (Player.keys_synth, the setting
 * "Keys play like a synth"); otherwise it plays to its end, or on in its loop, until Stop (player_jam_silence). */
void player_jam_release(Player *p, int voice);
void player_jam_silence(Player *p);           /* Stop, the right mouse button: the notes of the keys and the audition */
/* Audition of an instrument that need not be in the song (the fine tune window, the Sample Editor), on the last jam
 * voice: its sample at note (0 = at its base rate). continuous = over and over, as Audacity's loop play: its loop, or the
 * whole sample when it has none. Call under the audio lock. */
#define PLAYER_AUDITION_VOICE (MIX_JAM + 3)
void player_audition(Player *p, const Instrument *in, int note, int continuous);
void player_audition_loop(Player *p, const Instrument *in, int continuous);  /* its loop changed: the sound follows it */
void player_audition_off(Player *p);
long player_audition_pos(const Player *p);   /* the frame playing, -1 = silent (for a cursor on the wave) */
/* stop every voice (tracks and jam) that plays instrument instr: call it, under the lock, before
 * changing the instrument's memory (synth editor) */
void player_stop_instr(Player *p, int instr);
/* MIDI: all notes still sounding (song and preview) get their note off now; reset = also centre
 * the pitchbenders and forget the programs sent (OctaMED's Reset Pitch/Presets) */
void player_midi_silence(Player *p, int reset);
/* the MIDI note of a tracker note (1 = C-1 = MIDI 0), with the instrument's transpose */
int  player_midi_note(const Instrument *in, int note);
/* Render audio, running the sequencer */
void player_render(Player *p, int16_t *out, uint32_t frames);
/* Period helpers (also used by MOD export) */
int32_t player_note_period(int note, int finetune);   /* 1/16 units */

#ifdef __cplusplus
}
#endif

#endif
