/* ILBK: the IlaMED game music format ("baked" songs) and its player.
 *
 * A song written in IlaMED (any format the editor reads: ILMD, MOD, OctaMED MMD, ...) is converted on the PC by
 * `ilarender bake` into a compact, read-only file the player uses as it is: samples are 8-bit, pitches are Paula
 * periods, the patterns are packed. The player needs no memory of its own for the music (the file is the data) and
 * has two ways to make sound:
 *   - the software mixer, ilb_mix(): any number of tracks (up to ILB_MAX_TRACKS), 68020 and up (C and 68k assembler);
 *   - Paula, ilb_paula_*(): songs of 4 tracks or fewer play on the Amiga hardware channels, no mixing at all.
 * The sequencer is the same for both: ilb_tick() runs one tick of the song (the "50 Hz" of ProTracker).
 * The same player exists in 68k assembler (ilb_play.s, same calls, register-based).
 *
 * File layout (all numbers big-endian; offsets are from the start of the file):
 *   header   0  'ILBK'   4 u8 version (2)   5 u8 flags (ILB_F_*)   6 u8 songs   7 u8 highest instrument number
 *            8  u32 songtab (songs x u32 offset of a song record)   12 u32 insttab ((highest+1) x u32, 0 = none)
 *   song     0  u16 blocks  2 u16 sequence length  4 u8 tracks  5 u8 ticks per line  6 u16 BPM  8 u8 master volume 0..64
 *            9 u8 BPM fraction 0..99 (hundredths: a tempo of 143.99 is 143 + 99; 0 in a file made before it existed)
 *            10 u16 gain (1/256 units: the editor's mix volume adjust x song master / 64, halved for OctaMED "halve" songs;
 *            256 = the editor's level of a song at 100%. 0 = the old rule, 512 >> headroom shift by track count)
 *            24 s8 OctaMED stereo separation -4..4 (the editor's: L -= R >> (5 - |sep|), R -= L >> (5 - |sep|); + when negative)
 *            32 u8 echo type (0 none, 1 echo, 2 cross echo, 3 SNES echo)  33 u8 depth (each repeat is 1/2^depth)  34 u16 delay in ms
 *            26 u8 1 = ProTracker's 9xx: every 19xx moves the start of the instrument's sample on from where it is, before the row's
 *            note and once more after it, until the next instrument number (files before IlaMED 0.66: 0)
 *            28 u32 the loops that 23Fy changes (0 = none): records of 16 bytes, u32 loop offset in the file (0 = the list ends),
 *            u32 offset of its copy, u32 length, u32 offset of its twin (0 = none: a loop from 0 is kept twice, both change)
 *            36 u8 level (SNES)  37 s8 feedback (SNES)  38 s8[8] FIR taps (SNES)   (the record is 48 bytes)
 *            The track table's volume byte: bit 7 = the track is not sent to the echo.
 *            12 u32 sequence (u16 per position: the block number)  16 u32 blocktab (blocks x u32)
 *            20 u32 tracktab (tracks x [u8 volume 0..64, s8 pan -16..16])
 *   block    0  u16 rows   2  rows x u16 offset of the row from the start of the block, then the rows.
 *            A row is: u8 n (the first n tracks have a cell, the others are empty), n cells.
 *            A cell is: u8 mask, then in this order the fields the mask names:
 *              0x01 note (1..96, 0x80 = note off)  0x02 instrument (1..255)  0x04 volume column (1..65 = volume 0..64)
 *              0x08 effect 1 (cmd, arg)  0x10 effect 2 (cmd, arg)   (OctaMED effect numbers)
 *              0x20 (no field) ProTracker's instrument without a note: the sound that plays gives way to the instrument's
 *              loop when it comes to its end or to the end of its own loop (players before IlaMED 0.63 ignore it)
 *              0x40 (no field) ProTracker's E9y without a note: the sample also starts again on this row's first tick
 *              (players before IlaMED 0.64 ignore it)
 *              0x80 (no field) the row is a repetition (1E, ProTracker's EEx): 23Fy works on its first tick too
 *   instrument (28 bytes)  0 u32 sample data offset  4 u32 length in bytes (even)  8 u32 loop start  12 u32 loop length
 *            (0 = no loop; both even)  16 u16 Paula period of note C-2 (transposition and fine tune are in it), 22 u8 its fraction (1/256)
 *            18 u8 volume 0..64  19 s8 fine tune (-8..7, already in the period of C-2; 15xx replaces it)  20 u8 hold (ticks, 0 = none)  21 u8 decay (volume per tick)  22 u8 period fraction  23 u8 lowest period the instrument may play (0 = 16; 1 = a rendered chip
 *            instrument, which has no lowest note)  24 s8 transposition (it is in the period of C-2; the player needs it for the limits of
 *            the note range: note + transposition is held between 1 and 96, 1 only for samples)  25..27 u24 offset of its 36 u16 periods of
 *            the notes 1..36 (after transposition), ProTracker's own table; 0 = none, the period of C-2 is used (players before 0.64 always do)
 *            The sample data is signed 8-bit, 2-byte aligned.
 *            With ILB_F_WAVE every record goes on: 28 u32 first window (a loop start), 32 u16 step in bytes (0 = the loop
 *            stays), 34 u8 wait in ticks, 35 u8 0. A MOVING LOOP: a note starts with the loop at "first window"; every "wait"
 *            ticks the loop (same length) goes "step" bytes on, until it rests at the record's own loop start. The sample is
 *            not struck again: the hardware takes the new pointer when the window it is playing ends.
 *            The step must be the loop's length (windows one after the other): only then do the software mixers and Paula
 *            play the same. A player that does not
 *            know the flag plays the windows once, one after the other, and rests on the last one.
 *
 *   A song with 23Fy changes its samples while it plays, as in ProTracker: such a file must be in RAM that can be written (the
 *   others are only read). ilb_start() puts the loops back as they were.
 *   The last 2 bytes of the file are zero: Paula plays them where a sample has no loop. The file must start at an even
 *   address (in chip RAM for the hardware player).
 *
 * Effects the player knows (the converter drops the others and says so): 00 arpeggio, 01/02 slide up/down,
 * 03 tone portamento, 04 vibrato, 08 hold/decay, 05 portamento + volume slide, 06 vibrato + volume slide, 07 tremolo, 09 ticks per line,
 * 0A/0D volume slide, 0B position jump, 0C volume, 0F tempo (01..F0 BPM) / pattern break (00) / stop (FE) / voice off (FF),
 * 11/12 fine slide up/down, 19 sample offset, 1F0y retrigger, 2C fine tempo, 2D OctaMED 8-channel tempo (1..10), 2E pan, 14 fine vibrato, 18 note cut, 1A/1B fine volume up/down, 1D break to row,
 * 23Fy invert loop (speed y, 0 off), 15 fine tune of this note (-8..7, 1/8 semitone), 0FFD new pitch without striking the sample again.
 */
#ifndef ILB_H
#define ILB_H

#include <stdint.h>

#define ILB_MAX_TRACKS 32
#define ILB_CHUNK      512         /* frames the mixer sums at a time */
#define ILB_F_PAULA    0x01        /* the converter checked the song for the hardware: <= 4 tracks, even loops */
#define ILB_F_WAVE     0x02        /* moving loops: every instrument record is 36 bytes, see above */

typedef struct IlbVoice {
    /* what the sound hardware (or the mixer) plays: read by ilb_paula_update() and ilb_mix() */
    const int8_t *smp;             /* sample being played (NULL = silent) */
    uint32_t len, lstart, llen;    /* its length, loop start, loop length in bytes (smp NULL: len is not 0 if it came to its end) */
    int32_t  period;               /* Paula period */
    int32_t  vol;                  /* 0..64: the note's volume */
    int32_t  vout;                 /* 0..64: the volume to play = vol with the tremolo */
    uint8_t  trig;                 /* a new sample started on this tick (the hardware restarts DMA) */
    /* the mixer */
    uint32_t pos, frac, step;      /* position in bytes, its fraction (16 bits), and the step (16.16) */
    /* the sequencer */
    int32_t  base;                 /* period without vibrato / arpeggio */
    int32_t  target;               /* tone portamento target (0 = none) */
    int16_t  hold, decay;          /* OctaMED hold / decay of the sample (-1 = off) */
    uint8_t  hsus;                 /* the next row sustains the hold */
    uint32_t last_offset;          /* 19xx: the last sample offset */
    uint8_t  retrig;               /* 1F0y: the sample starts again every y ticks */
    uint8_t  inst, porta, vspeed, vdepth, vpos, tspeed, tdepth, tpos, cmd[2], arg[2], cut, pad;
    int8_t   pan;                  /* -16..16 */
    uint8_t  tvol;                 /* the track's own volume 0..64 */
    uint8_t  dry;                  /* not sent to the song's echo */
    uint8_t  minper;               /* lowest period of the instrument */
    uint8_t  swap;                 /* the instrument whose loop follows at the end of the sample or of the loop (0 = none) */
    uint8_t  wave;                 /* 23xy: bits 0-2 vibrato waveform, 3 glissando, 4-6 tremolo waveform */
    uint8_t  delay, dnote, dinst, dvol;   /* 1Fx0: the cell's note, instrument and volume wait for tick x (0 = none) */
    uint8_t  inv, inv_cnt;         /* 23Fy: speed, and what it has added up */
    uint32_t inv_pos;              /* the byte of the loop inverted last */
    uint32_t start;                /* where the instrument's sample starts (ProTracker's 9xx moves it), 0xFFFFFFFF = past its end */
    const uint8_t *wrec;           /* the record of the instrument whose loop is moving (NULL = it rests) */
    uint8_t  wcnt;                 /* ticks to its next step */
    uint8_t  moved;                /* the loop went on at this tick: a hardware driver gives the channel the new pointer */
} IlbVoice;

typedef struct Ilb {
    const uint8_t *file;
    uint32_t       size;
    const uint8_t *song;           /* the song record being played */
    uint8_t        tracks, tpl, master, loop, shift;
    int8_t         sep;                         /* OctaMED stereo separation */
    uint8_t        echo_type, echo_depth, echo_level, echo_on;   /* the song's echo (0 off, 1 echo, 2 cross, 3 SNES); on = it has its buffer */
    int8_t         echo_fb, echo_fir[8];
    int32_t       *echo_buf;                    /* the delay line, given by ilb_set_echo_buffer() */
    uint32_t       echo_cap, echo_len, echo_pos;   /* frames it holds, frames of the delay, where it is */
    uint16_t       gain;                        /* the song's mix gain, 1/256 units */
    uint16_t       bpm, seqlen, nblocks;
    uint32_t       bpm100;                      /* tempo x 100 (22C gives fractions) */
    uint16_t       seq_pos, row, tick;
    int16_t        next_seq, next_row;     /* -1 = none */
    uint16_t       rows;
    const uint8_t *block;
    uint32_t       rate, tick_len, tick_left;   /* mixer: output rate, frames per tick (24.8), left in this tick (24.8) */
    uint32_t       kstep;                       /* (PAL clock << 16) / rate */
    uint32_t       loops;                       /* how many times the song came to its end */
    const uint8_t *invtab;                      /* the loops that 23Fy changes (NULL = none) */
    uint8_t        ptstart;                     /* 19xx moves the start of the sample (ProTracker) */
    uint8_t        stopped;
    uint8_t        linear;                      /* the mixer interpolates: ilb_set_linear() */
    uint8_t        filter;                      /* 0FF8 / 0FF9 asked for the Amiga's filter: 1 off, 2 on; the Paula driver does it and clears it */
    IlbVoice       v[ILB_MAX_TRACKS];
    int32_t        acc[ILB_CHUNK * 2];          /* the mixer's sums (a chunk of frames) */
} Ilb;

/* The song's echo needs a delay line in RAM (stereo int32: 8 bytes a frame). ilb_echo_frames() says how many frames the song
 * wants at a mixing rate (0 = no echo); give the buffer with ilb_set_echo_buffer() BEFORE ilb_start(). Without it the song
 * plays dry. */
uint32_t ilb_echo_frames(const Ilb *p, int song, uint32_t rate);
void ilb_set_echo_buffer(Ilb *p, int32_t *buf, uint32_t frames);
/* validate a file; returns the number of songs, or 0 if it is not a usable ILBK file */
int  ilb_open(Ilb *p, const uint8_t *file, uint32_t size);
/* start a song. rate = the software mixer's output rate (0 when the hardware plays). loop: start again at the end */
int  ilb_start(Ilb *p, int song, int loop, uint32_t rate);
void ilb_stop(Ilb *p);
void ilb_set_master(Ilb *p, int vol);        /* 0..64 on top of the song's own: fades */
/* one track's volume, 0..64 on top of the track's own (the song's track table): a game mutes a track whose voice it
 * lends to an effect, or fades a group of tracks with a curve of its own. After ilb_start(), which sets every track back
 * to 64; a track the song does not have is ignored. (Players after IlaMED 0.66) */
void ilb_set_track_volume(Ilb *p, int track, int vol);
/* one tick of the song. The Paula player calls it from a timer (ilb_tick_hz()); ilb_mix() calls it itself */
void ilb_tick(Ilb *p);
/* for a driver that sends the voices to the hardware: v->swap (and v->smp) set = v becomes that instrument, to be given as the
 * next loop of the channel. Returns 0 when what follows is silence */
int  ilb_take_swap(const Ilb *p, IlbVoice *v);
uint32_t ilb_tick_hz100(const Ilb *p);       /* ticks per second x 100 (BPM * 2 / 5) */
/* the mixer's way between two samples: 0 = the nearest one, as Paula (ilb_open sets it), 1 = a straight line between them: less noise,
 * more CPU. For machines that mix everything (RTG, AHI), with samples at a high rate. After ilb_open(); it stays for every song */
void ilb_set_linear(Ilb *p, int on);
/* software mixer: frames of 16-bit stereo (L, R interleaved) */
void ilb_mix(Ilb *p, int16_t *out, uint32_t frames);

/* Paula: the hardware channels play the first 4 voices. Needs the file (the samples) in chip RAM. */
#define ILB_PAULA_CLOCK 3546895u
void ilb_paula_init(void);                   /* DMA of the 4 channels off, volumes 0 */
void ilb_paula_update(Ilb *p);               /* after ilb_tick(): sends the voices to the hardware */
void ilb_paula_off(void);
/* AmigaOS: a CIA-B timer calls ilb_tick() + ilb_paula_update() at the song's tempo, tempo changes included (ilb_cia.c) */
int  ilb_cia_start(Ilb *p);                   /* 0 if the timer is taken */
void ilb_cia_stop(void);

#endif
