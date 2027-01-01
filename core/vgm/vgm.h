/*
 * IlaMED - VGM files (v1.00 - 1.72): parse into an editable event list,
 * write back (byte-identical when unchanged), GD3 tags, chip decoding.
 *
 * The command stream becomes a flat array of events. Register writes of
 * the chips IlaMED knows are decoded (chip, instance, port, reg, value);
 * waits keep their value and original opcode; everything else (data
 * blocks, PCM RAM writes, DAC stream control, other chips) is kept as an
 * opaque byte string so it survives editing untouched.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_VGM_H
#define ILA_VGM_H

#include "../ila_types.h"
#include "../chips/chip.h"

#ifdef __cplusplus
extern "C" {
#endif

/* chips that can appear in a VGM (header clock slots we look at) */
typedef enum {
    VC_SN76489 = 0, VC_YM2413, VC_YM2612, VC_YM2151, VC_SEGAPCM, VC_YM2203,
    VC_YM2608, VC_YM2610, VC_YM3812, VC_YM3526, VC_Y8950, VC_YMF262,
    VC_AY8910, VC_OKIM6295, VC_K051649, VC_QSOUND,
    VC_SID,             /* the C64's SID: from a SID music file (no VGM slot; private command 0xD7) */
    VC_K007232,         /* Konami PCM (VGM 1.72). Appended: InstrSrc.chip is stored in projects */
    VC_YMF278B,         /* OPL4: an OPL3 and 24 wavetable voices (command 0xD0, ROM block 0x84, RAM block 0x87). Appended */
    VC_NES,             /* NES APU, 2A03 (command 0xB4, DMC memory in RAM block 0xC2); clock bit 31 (clkflag): the FDS too.
                         * (the numbers of these five are fixed: other work adds them in this order) */
    VC_GAMEBOY,         /* the Game Boy's APU (VGM 1.61, clock at 0x80, command 0xB3); clock bit 31 = a Game Boy Color */
    VC_HUC6280,         /* PC Engine PSG (VGM 1.61, clock at 0xA4, command 0xB9; DDA also by DAC stream). Appended */
    VC_OKIM6258,        /* OKI one-voice 4-bit ADPCM (X68000): command 0xB7, data mostly from DAC streams (bank 0x04) */
    VC_NAMCOWSG,        /* Namco WSG (Pac-Man, Galaga, Mappy...): recorded from MAME, IlaMED's private command 0xD8.
                         * Port 0 voice v*8+k (0 wave, 1 volume, 2-4 frequency, 5 phase), port 1 wave RAM, port 2 enable;
                         * header of 0x110 bytes: "IWSG" at 0x100, clock at 0x104 (bit 31: an 8-voice 15XX board) */
    VC_NAMCO52XX,       /* the Namco 52XX beside it (Bosconian, Pole Position: speech samples), command 0xD9 (port 0 reg 0 =
                         * its command), its ROM in block 0xBE; clock at 0x108 of the IWSG header (bit 31: Pole Position) */
    VC_NAMCO54XX,       /* the Namco 54XX (noise: Galaga, Bosconian, Xevious), command 0xDA (port 0 reg 0-2 = its sound
                         * types A, B, C: sound n + 1, 0 = stop), its sounds recorded from MAME in block 0xBF; clock at 0x10C */
    VC_C140,            /* Namco C140 (System 2, System 21; VGM 1.61): command 0xD4 (reg = 16-bit address, bit 15 of the
                         * command's address the second chip), ROM block 0x8D, clock at 0xA8, banking type at 0x96. Appended */
    VC_COUNT,
    VC_NONE = 0xff
} VgmChip;

typedef enum { VE_WRITE = 0, VE_WAIT, VE_RAW } VgmEvKind;

typedef struct {
    uint32_t time;      /* absolute time in 44.1 kHz samples */
    uint8_t  kind;      /* VgmEvKind */
    uint8_t  op;        /* original command byte */
    uint8_t  chip;      /* VgmChip (writes) */
    uint8_t  inst;      /* 0 / 1 (dual chip) */
    uint8_t  port;
    uint8_t  flags;     /* VEF_* */
    int8_t   ch;        /* logical channel (vgm_retime), -1 = global */
    uint16_t reg;
    uint32_t val;       /* write value, wait length in samples, or
                           VE_RAW: offset of the command bytes in VgmFile.blob */
} VgmEvent;             /* 20 bytes */

#define VEF_MUTED 1     /* editor: skipped by the player */

typedef struct VgmFile {
    /* header */
    uint8_t  *header;       /* bytes [0, data start) as read */
    uint32_t  header_len;
    uint32_t  version;      /* BCD, e.g. 0x171 */
    uint32_t  clock[VC_COUNT];     /* Hz, 0 = absent (bits 30/31 stripped) */
    uint8_t   dual[VC_COUNT];      /* 1 = two chips */
    uint8_t   clkflag[VC_COUNT];   /* clock bit 31 (YM2610B, OKI pin 7, ...) */
    uint32_t  flags2610b;          /* YM2610B */
    uint8_t   viewed;              /* already a vgm_opl_view: it is not viewed again */
    uint8_t   opl3;                /* in a view: bit 0 = the YM3812 pair is an OPL3's two banks, bit 1 = the YM3526 pair a second one */
    uint8_t   opll;                /* bit n: YM3812 n here is a YM2413 */
    const struct VgmFile *orig;    /* in a view: the file it was made from, whose chips set the levels */
    uint8_t   src_chip[2][2], src_inst[2][2];   /* and the chip of each OPL here: [the YM3526 pair][instance] */
    uint16_t  fm4_gain;            /* in a view of an OPL4's FM: its level against the OPL3 that stands for it, 256 = the same */
    uint32_t  segapcm_intf;
    uint8_t   ay_type;
    uint8_t   c140_type;           /* header 0x96: 0 System 2, 1 System 21, 2 linear (ASIC 219) */
    uint32_t  rate;
    /* stream */
    VgmEvent *ev;
    uint32_t  nev, cap;
    IlaBuf    blob;
    int32_t   loop_ev;      /* event index of the loop point, -1 = none */
    uint32_t  total_samples, loop_samples;
    uint8_t  *trailer;      /* bytes between the 0x66 end command and GD3 */
    uint32_t  trailer_len;
    uint8_t  *gd3;          /* raw GD3 block (with "Gd3 " header) */
    uint32_t  gd3_len;
    char      title[64], game[64], system[48], author[64];
    int       unsupported;  /* opaque commands of chips we cannot play */
    char      missing_chips[96];  /* names of the chips present that cannot be played */
    /* made from a SID music file: the file, the song and the length played (vgm_write gives it back while
     * the events are as made: sid_sum) */
    uint8_t  *sid;
    uint32_t  sid_len, sid_sum;
    uint16_t  sid_song, sid_secs, sid_songs;
    uint8_t   sid_ntsc;
} VgmFile;

/* SID music files: the song (0 = the file's start song) and the seconds a SID file opened next plays for */
void vgm_sid_options(int song, int seconds);
#define VGM_SID_DEFAULT_SECS 180
/* the longest a SID song is played for: about 1000 writes a second at the most (PSID digi music), 20 bytes each */
#define VGM_SID_MAX_SECS 600
/* 1 for a PSID / RSID file, or IlaMED's wrapper of one (song and length with it) */
int  vgm_is_sid(const uint8_t *d, uint32_t len);
/* IlaMED's wrapper: "ILSD", version, song, seconds (big-endian), then the SID file. malloc()ed */
uint8_t *vgm_sid_wrap(const uint8_t *sid, uint32_t len, int song, int seconds, uint32_t *out_len);

/* Parse a VGM (or gzip-compressed VGZ) image. Returns 1 ok. */
int  vgm_parse(VgmFile *v, const uint8_t *data, uint32_t len, char *err, int errlen);
void vgm_free(VgmFile *v);
/* Serialise (uncompressed). Header fields EOF/GD3/total/loop are updated. */
int  vgm_write(const VgmFile *v, IlaBuf *out);
/* the same, but always a VGM (for a .vgm file): SID music as IlaMED's own SID command, not its SID file */
int  vgm_write_vgm(const VgmFile *v, IlaBuf *out);
/* Recompute event times / totals after edits */
void vgm_retime(VgmFile *v);

/* VE_RAW: command bytes and their length */
const uint8_t *vgm_raw(const VgmFile *v, const VgmEvent *e);
uint32_t       vgm_raw_len(const VgmFile *v, const VgmEvent *e);

/* Editing */
int  vgm_insert(VgmFile *v, uint32_t at, const VgmEvent *e);   /* before index at */
void vgm_delete(VgmFile *v, uint32_t at, uint32_t count);
void vgm_set_wait(VgmFile *v, uint32_t at, uint32_t samples);
uint32_t vgm_find_time(const VgmFile *v, uint32_t time);       /* first event at/after time */

/* Chip helpers */
const char *vgm_chip_name(VgmChip c);
ChipType    vgm_chip_type(VgmChip c);      /* CHIP_COUNT if IlaMED has no core */
/* Logical channel touched by a write (-1 = global/unknown) and a short
 * description ("KEY ON", "FNUM", "TL op2"...). */
int  vgm_event_channel(const VgmEvent *e);
void vgm_event_desc(const VgmEvent *e, char *out, int outlen);
int  vgm_chip_channels(VgmChip c);
/* the chips of a view the conversions treat as a YM3812: itself, and the YM3526 pair that holds a second OPL3 */
#define IS_OPL(c) ((c) == VC_YM3812 || (c) == VC_YM3526)
#define OPL_UNIT(c, inst) (((c) == VC_YM3526 ? 2 : 0) + (inst))
static inline int vgm_is_opl3(const VgmFile *v, int c)
{
    return c == VC_YM3812 ? v->opl3 & 1 : c == VC_YM3526 ? v->opl3 & 2 : 0;
}

/* The DAC streams of a file (commands 0x90-0x95, vgm_stream.c): the chip writes they make, made while the music
 * plays (nothing is kept but the data banks). A runner reads the stream commands of the list by itself, so the
 * players and the conversion see the writes as if the file had them. Chips: those IlaMED plays one write an item
 * (the YM2612's DAC, the OKIM6258, the HuC6280's DDA, OPN/OPL/AY registers ...); SN76489, OKIM6295 and QSound
 * streams are left out (their items are several writes). ch: the stream's port, reg its register */
typedef struct { uint32_t time, seq; uint8_t chip, inst, ch, reg, val; } VgmStreamWrite;
typedef struct VgmStreams VgmStreams;
/* NULL when the file has no stream for those chips (or no memory) */
VgmStreams *vgm_streams_new(const VgmFile *v);
void vgm_streams_free(VgmStreams *r);
/* the next write before 'until' (in samples): 1, or 0 when there is none yet. A stream command at a time comes
 * before the writes of that time; the events must keep the times vgm_retime gave them */
int  vgm_streams_next(VgmStreams *r, uint32_t until, VgmStreamWrite *w);
/* when the next write is due, as the streams run now (0xFFFFFFFF: none) */
uint32_t vgm_streams_when(VgmStreams *r);
/* the streams as they are at 'time' (the writes before it are skipped) */
void vgm_streams_seek(VgmStreams *r, uint32_t time);
/* after a seek: the last write each stream skipped (*i from 0, 1 while there is one), to give a DAC its level */
int  vgm_streams_held(VgmStreams *r, int *i, VgmStreamWrite *w);
/* a write as the VE_WRITE event of the chip (port and register as the players and vgm2song take them) */
int  vgm_stream_event(const VgmStreamWrite *w, VgmEvent *e);
/* all the writes at once, in time order: malloc()ed, NULL when there are none */
VgmStreamWrite *vgm_stream_writes(const VgmFile *v, uint32_t *n);
/* the first write at or after time */
uint32_t vgm_stream_find(const VgmStreamWrite *w, uint32_t n, uint32_t time);

/* the file as the conversions see it: YM3526, Y8950 (FM) and YMF262 become YM3812 (vgm_opl.c). v itself when
 * there is nothing to change, else *alias (to be freed with vgm_opl_view_free) */
const VgmFile *vgm_opl_view(const VgmFile *v, VgmFile *alias);
void vgm_opl_view_free(const VgmFile *used, VgmFile *alias);
/* the YM2413's built-in instruments, or the VRC7's (from ymfm) */
const uint8_t *ila_opll_rom(int vrc7);

#ifdef __cplusplus
}
#endif

#endif
