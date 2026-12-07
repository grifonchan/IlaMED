/*
 * IlaMED - OctaMED module export (MMD3, MMD2 or MMD1, one module per song, chained with nextmod).
 *
 * The layout is the one fmt_med.c reads; the note, tempo and mix rules are its inverse, so a module written here and
 * read back gives the same song (instruments over 63, chip and synth instruments, SNES echo and some commands
 * have no OctaMED equivalent: they are counted in the report).
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_FMT_MEDEXP_H
#define ILA_FMT_MEDEXP_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int songs;             /* modules written */
    int instruments;       /* instruments written (largest song) */
    int instr_over_63;     /* instrument numbers above 63 (cells that used them play none) */
    int chip_as_sample;    /* chip instruments written as their rendered sample */
    int synth_as_sample;   /* synth / hybrid: first waveform only */
    int empty_used;        /* instruments used by a song but without sound */
    int octave_lowered;    /* instruments whose sample was halved (their notes lie above OctaMED's range) */
    int notes_clamped;     /* notes outside OctaMED's range */
    int tempo_clamped;     /* BPM above 240 */
    int snes_echo;         /* songs with the SNES echo (not written) */
    int muted_tracks;      /* muted tracks (OctaMED's file has no mute: written as they are) */
    int mix_lost, pan_lost, echo_lost, gain_lost, tracks_over_16, seq_cut;   /* what the older formats cannot hold */
    int mix_forced, hw_over_8;   /* hardware mode beyond 8 tracks */
    int bpm_fraction;      /* songs whose tempo could not be written exactly */
    uint32_t cmd_dropped[256];   /* commands with no OctaMED number */
    char msg[256];
} MedExportReport;

/* MEDEXP_HW8 added to the version: hardware-mode songs of 5-8 tracks stay in OctaMED's 8-channel mode (Paula sound, but
 * only ten tempos, 98-178 BPM); without it they are written in Mix mode (exact tempo). MMD1 always uses the 8-channel mode. */
#define MEDEXP_HW8 0x100
/* 1 when a song of the project is in hardware mode with 5-8 tracks (the choice above matters) */
int  med_export_has_hw58(Song *s);
/* version 1, 2 or 3 (MMD1, MMD2, MMD3). The whole project: every song becomes a module. out is filled (free with buf_free). Returns 1 on success. */
int  med_export_mem(Song *s, int version, IlaBuf *out, MedExportReport *rep, char *err, int errlen);
int  med_export(Song *s, int version, const char *path, MedExportReport *rep, char *err, int errlen);
void med_export_report_text(const MedExportReport *r, char *out, int outlen);

#ifdef __cplusplus
}
#endif

#endif
