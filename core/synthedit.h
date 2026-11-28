/*
 * IlaMED - editing OctaMED synth / hybrid instruments (the "Synth Editor").
 *
 * Shared by the Amiga and desktop front ends. These functions only change
 * data: the caller holds the player lock and, for changes that move or
 * reallocate memory (types, waveform count or length, table edits), first
 * stops the voices that play the instrument (player_stop_instr).
 *
 * Script tables follow OctaMED's SynthSound editor: one line per byte, a
 * command with a level takes two lines, END (FF) closes the sequence, at most
 * 127 lines before it. Jump levels (JMP, and JWS / JVS from the other table)
 * that point after an inserted or deleted line follow it; 0E player commands
 * in the blocks are not changed.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_SYNTHEDIT_H
#define ILA_SYNTHEDIT_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SYNED_MAX_LINES 127          /* lines before END */
#define SYNED_WAVE_MAX  128          /* bytes per waveform */

enum { SYNED_SAMPLE = 0, SYNED_SYNTH, SYNED_HYBRID };
enum { SYNED_SINE = 0, SYNED_SAW, SYNED_RAMP, SYNED_SQUARE, SYNED_TRIANGLE, SYNED_NOISE, SYNED_CLEAR };

int  syned_type(const Instrument *in);
/* make the instrument a synth (new 32-byte sine waveform 0) or a hybrid (its sample is waveform 0),
 * or back to a plain sample (the synth part is dropped). Returns 0 if out of memory. */
int  syned_set_type(Instrument *in, int type);

/* tables: seq 0 = volume, 1 = waveform */
uint8_t *syned_table(MedSynth *m, int seq);
int  syned_lines(const MedSynth *m, int seq);              /* lines up to and including END */
int  syned_insert(MedSynth *m, int seq, int pos);           /* a 00 before line pos */
int  syned_delete(MedSynth *m, int seq, int pos);           /* a command goes with its level; not END */
int  syned_set_value(MedSynth *m, int seq, int pos, int v); /* on a command line: the line becomes a value */
int  syned_set_cmd(MedSynth *m, int seq, int pos, int cmd); /* adds / removes the level line as needed */
/* OctaMED's command keys: 'h' HLT, 'j' JMP, 'J' JWS/JVS, 'w' WAI, 's' SPD, 'd' CHD, 'u' CHU;
 * volume: 'e' EN1, 'E' EN2; waveform: 'r' RES, 'a' ARP, 'e' ARE, 'v' VBD, 'V' VBS, 'W' VWF.
 * Returns the command byte or -1. */
int  syned_key_cmd(int ch, int seq);

/* waveforms: 0 is the instrument's sample (for a hybrid it is not a waveform to edit) */
int  syned_wave(Instrument *in, int w, int16_t **data, uint32_t *len);
int  syned_set_wave_len(Instrument *in, int w, uint32_t len);   /* 2..128, even; pads with silence */
int  syned_preset(Instrument *in, int w, int kind);
int  syned_add_wave(Instrument *in, int copy_of);               /* returns the new index or -1 */
int  syned_del_wave(Instrument *in, int w);                     /* not waveform 0 */
/* after any change: retranslate the tables */
void syned_rebuild(Instrument *in);

#ifdef __cplusplus
}
#endif

#endif
