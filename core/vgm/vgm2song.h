/*
 * IlaMED - VGM -> module conversion (lossy, heuristic)
 *
 * Follows key-on / key-off / frequency / volume of every channel of the
 * supported chips, quantises the notes on a row grid, extracts the FM and
 * PSG voices as chip instruments (rendered to samples) and writes blocks.
 *
 * Synth chips: YM2612, YM2151, YM2203, YM2610 (FM), YM3812, SN76489,
 * AY8910 (tone and noise), K051649 (SCC) - voices become chip instruments.
 * PCM: YM2612 DAC, OKIM6295, SegaPCM, QSound, YM2610 ADPCM-A/B - the
 * samples are extracted from the ROM/data blocks (ADPCM decoded through
 * the chip cores) and become sample instruments; pitch from the rate.
 * The SSG of YM2203/2610 becomes AY voices; each OPL rhythm drum becomes a
 * sample rendered by the chip core.
 * Pitch changes of a held note (slides, vibrato, legato) become, row by row,
 * the same note again with 0FFD (no replay) and 15xx (finetune): an absolute
 * pitch in 1/8 semitone steps.
 * AY/SSG hardware envelopes become volume values (a fast repeating one: its mean).
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_VGM2SONG_H
#define ILA_VGM2SONG_H

#include "vgm.h"
#include "../song.h"

#ifdef __cplusplus
extern "C" {
#endif

#define V2S_MAX_CHAN 64

typedef struct {
    uint32_t row_samples;     /* 44.1 kHz samples per row, 0 = detect */
    int      lpb;             /* rows per beat (display/tempo), default 4 */
    int      max_tracks;      /* 1..MAX_TRACKS (64) */
    uint8_t  pick[V2S_MAX_CHAN]; /* if any set: use exactly these channels (index into report) */
    int      use_pick;
    uint32_t render_rate;     /* sample rate for chip instruments, default 22050 */
    int      bpm, tpl;        /* 0 = chosen by the converter; both set = the rows follow them */
    uint32_t start, end;      /* time range in samples (0,0 = whole file, up to the loop end) */
    int   rel_ms;        /* how long an FM voice may fade after its key-off, ms (0 = 600; a voice that is silent sooner is cut there) */
    int      tail_floor_db;   /* condensing: a sample's tail below this level (dB, < 0; 0 = -54) may be cut by the next note */
    int      keep_tracks;     /* 1 = one track per chip channel; 0 (default) = condensed into as few tracks as possible */
    int      old_grid;        /* 1: the detected row even when it moves the notes by more than 5 ms (comparisons) */
    int      render_ranges;   /* 0 (default): a chip voice becomes one instrument per range of notes it plays (each rendered
                               * at its own note, up to the instrument limit); -1: one instrument per voice */
    int      keep_vgm;        /* v2s_add_file(): a copy of the file in the project (else linked by its path) */
    int      src_vgm;         /* the project's VGM source (Song.vsrc index + 1) the samples are linked to; 0 = none */
    int      sid_calls;       /* SID music: calls of its player per row (one tick each), 0 = chosen from the notes */
    int      max_instr;       /* 0 = 255; fewer (31 for a ProTracker MOD): the least used chip sounds take the nearest
                               * one kept, before the instruments are split into ranges of notes */
    int      quality;         /* chip instruments: 0 (default) faithful: all at render_rate, one per octave;
                               * 1 balanced: each at the lowest of 8000/11025/16000/22050 Hz (at most render_rate) that holds
                               * 99% of its energy, one per octave; 2 compact: the same up to 16000 Hz, one per two octaves */
    int      beat_rows;       /* 1: rows as long as the music's own steps allow (30 to 250 ms), for few patterns; the row
                               * found otherwise when there is none. Not with row_samples, bpm or SID music */
    int      loop_ms;         /* > 0: small samples. A chip voice keeps its attack (at most these ms) and then loops one cycle;
                               * the volume column follows its envelope. The instruments become plain samples */
    int      loop_rate;       /* with loop_ms: the rate its highest note plays at (0 or over 28000 = 28000, the most Paula does) */
    int      max_bytes;       /* with loop_ms: the most the chip voices' samples may take together (8-bit), 0 = no limit: over
                               * it they get shorter attacks, loops and lower rates, the least heard for their size first */
    int      no_pan;          /* 1: the chips' left and right are not followed (a ProTracker MOD has the Amiga's fixed sides) */
    int      short_pcm;       /* 1: an OKIM6295 phrase becomes a sample of at most 10 s (else 30 s: B.Rap Boys' music is phrases
                               * of 15-17 s, 1.5 MB). Always 10 s with quality 2, loop_ms (the small module) and a MOD */
    /* called with 0..100, only when the value grows (the conversion takes a while on 68k) */
    void   (*progress)(void *ud, int percent);
    void    *progress_ud;
} V2SOptions;

typedef struct {
    VgmChip  chip;
    uint8_t  inst, ch;
    int      notes;
    int      track;           /* -1 = not converted */
    char     name[24];        /* "YM2612 ch3" */
} V2SChannel;

typedef struct {
    int        nchan;
    V2SChannel chan[V2S_MAX_CHAN];
    uint32_t   row_samples;
    double     bpm;
    int        tpl;
    int        rows;
    int        instruments;
    int        notes, notes_dropped;
    int        pcm_skipped;   /* parts not converted (OPL rhythm) */
    int        samples;       /* PCM samples found */
    int        instr_dropped; /* instruments beyond 63 */
    char       msg[256];
} V2SReport;

void v2s_defaults(V2SOptions *o);
/* Analyse only (fills the channel list and the detected grid) */
int  vgm_analyse(const VgmFile *v, const V2SOptions *o, V2SReport *r);
/* Convert into an empty song (song_clear()ed by the function). */
int  vgm_to_song(const VgmFile *v, const V2SOptions *o, Song *s, V2SReport *r);

/* v2s_batch.c: the small module for games: short looping samples, effects for vibratos and fades, and an ILBK file of
 * about kb * 1000 bytes at most (0 = no limit). o: channels, range and links as for vgm_to_song(); the rest is set
 * here. *size: the ILBK size it came to */
int  v2s_small(const VgmFile *v, const V2SOptions *o, int kb, Song *s, V2SReport *r, uint32_t *size);

/* v2s_batch.c: many VGM files into one project, one song each, instruments shared when they sound the same.
 * v2s_add_to_project() moves the songs of src (a conversion) into dst and leaves src empty (free it); when dst is
 * blank (a new project) its empty song goes. Returns the index of the new song in dst, -1 when dst is full.
 * *shared = instruments of src that play as one dst already had. render_rate as V2SOptions (0 = 22050). */
int  v2s_add_to_project(Song *dst, Song *src, uint32_t render_rate, int *shared);
/* Load, convert and add one file. msg gets "file: report" or the error. Returns the song index or -1. */
int  v2s_add_file(Song *dst, const char *path, const V2SOptions *o, V2SReport *r, int *shared, char *msg, int msglen);

/* The VGM files a project's samples came from (Song.vsrc). v2s_source_add() links file (its bytes, from path) and
 * returns its number (1..) for V2SOptions.src_vgm; the same file twice is one source; keep = a copy in the project.
 * v2s_source_load() gives the file's bytes (free them): the copy, else the file at its path, else beside the project,
 * checked by size and CRC-32; NULL = not found (ask the user, then v2s_source_relink()). */
uint32_t ila_crc32(const uint8_t *d, uint32_t n);
int      v2s_source_add(Song *s, const char *path, const uint8_t *file, uint32_t size, int keep);
uint8_t *v2s_source_load(Song *s, int vgm, const char *project_path, uint32_t *size);
int      v2s_source_relink(Song *s, int vgm, const char *path);
int      v2s_source_keep(Song *s, int vgm, int keep, const char *project_path);
/* Instruments only (the fine tune window): the instruments of src go into the empty slots of dst, in order, and src
 * loses them; its blocks and sequence are left. A sample converted from a VGM keeps its link: the source goes into
 * dst too (keep = a copy in dst's project, else the path). Returns how many went in; *left = how many found no slot */
int      v2s_take_instruments(Song *dst, Song *src, int keep, const char *project_path, int *left);
/* vgm2song.c: a converted sample made again from the VGM (16-bit, base_rate = its rate) */
int      v2s_extract(const VgmFile *v, const InstrSrc *q, Sample *out);
/* Resample instrument ix to rate: a chip instrument is rendered again from its patch; a sample from a VGM is made
 * again from vgm (the file's bytes, NULL = not available: from the sample it has). The pitch stays. */
int      v2s_resample(Song *s, int ix, uint32_t rate, const uint8_t *vgm, uint32_t vgm_size, char *msg, int msglen);

#ifdef __cplusplus
}
#endif

#endif
