/*
 * IlaMED - unified sound chip interface
 *
 * Every emulated chip is driven through the same tiny API: register writes
 * (port/reg/value, using the VGM addressing convention) and rendering of
 * stereo 16-bit frames at the chip's native rate. ChipStream wraps a core
 * and resamples it to the mixer rate.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_CHIP_H
#define ILA_CHIP_H

#include "../ila_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CHIP_YM2151 = 0,   /* OPM   - CPS1, System 16, X68000            */
    CHIP_YM2612,       /* OPN2  - Mega Drive, System C2              */
    CHIP_YM2203,       /* OPN   - many '80s arcade boards            */
    CHIP_YM2610,       /* OPNB  - Neo Geo (FM + SSG + ADPCM-A/B)     */
    CHIP_YM3812,       /* OPL2  - Toaplan, Irem, Data East           */
    CHIP_AY8910,       /* PSG                                        */
    CHIP_SN76489,      /* DCSG  - Sega, Konami                       */
    CHIP_NAMCO_WSG,    /* Namco 3-voice/8-voice wavetable            */
    CHIP_K051649,      /* Konami SCC                                 */
    CHIP_OKIM6295,     /* OKI ADPCM                                  */
    CHIP_SEGAPCM,      /* Sega PCM (System 16/X/Y, OutRun)           */
    CHIP_QSOUND,       /* Capcom QSound (CPS2), HLE                  */
    CHIP_SID,          /* MOS 6581/8580 - Commodore 64 (reSID); clock bit 31 = the 8580 */
    CHIP_K007232,      /* Konami 2-voice 7-bit PCM (appended: the numbers are stored in modules) */
    CHIP_COUNT
} ChipType;

/* a core used only to play VGM files (not a Chip Lab chip, never stored in a module):
 * the YM2608, whose voices are converted as YM2612 and AY patches */
#define CHIP_CORE_YM2608 ((ChipType)(CHIP_COUNT + 1))
/* also only cores: the whole OPL3 and the Y8950 play VGM files; an "OPL3 bank" is an OPL2 with the OPL3's eight
 * waveforms and four-operator voices (channels 1-3 paired with 4-6, by writing their mask to register 0x03),
 * for one bank of a converted OPL3 file and for the patches that need it */
#define CHIP_CORE_YMF262   ((ChipType)(CHIP_COUNT + 2))
#define CHIP_CORE_Y8950    ((ChipType)(CHIP_COUNT + 3))
#define CHIP_CORE_OPL3BANK ((ChipType)(CHIP_COUNT + 4))
#define CHIP_CORE_YM2413   ((ChipType)(CHIP_COUNT + 5))   /* clock bit 31: a VRC7 */
/* the OPL4 of VGM files: its OPL3 on ports 0-1, its 24 wavetable voices on port 2 (ROM: CHIPROM_MAIN, RAM: CHIPROM_RAM) */
#define CHIP_CORE_YMF278B  ((ChipType)(CHIP_COUNT + 6))

typedef enum {
    CHIPFAM_FM = 0, CHIPFAM_PSG, CHIPFAM_WAVE, CHIPFAM_PCM, CHIPFAM_SID
} ChipFamily;

/* ROM / data regions (VGM data block types map onto these) */
typedef enum {
    CHIPROM_MAIN = 0,      /* OKI, SegaPCM, QSound, K007232 sample ROM */
    CHIPROM_ADPCM_A,       /* YM2610 ADPCM-A */
    CHIPROM_ADPCM_B,       /* YM2610 ADPCM-B (delta-T) */
    CHIPROM_RAM            /* OPL4: its sample RAM, from 2 MB (or the end of a bigger ROM) */
} ChipRomType;

typedef struct ChipInfo {
    ChipType    type;
    ChipFamily  family;
    const char *name;        /* "YM2151" */
    const char *desc;        /* "OPM 8ch 4op FM" */
    uint32_t    def_clock;   /* typical arcade clock in Hz */
    int         channels;    /* logical voices */
} ChipInfo;

typedef struct ChipCore ChipCore;

const ChipInfo *chip_info(ChipType t);
const ChipInfo *chip_info_by_name(const char *name);

/* out_rate is a hint: cores with built-in rate conversion use it directly,
 * the others report their native rate via chip_rate(). */
ChipCore *chip_create(ChipType t, uint32_t clock, uint32_t out_rate);
void      chip_destroy(ChipCore *c);
void      chip_reset(ChipCore *c);
/* port: 0/1 for dual-port chips (YM2612/2610 bank), reg: register, val: value.
 * For chips with a 16-bit register space (SegaPCM, QSound) reg is 16 bit. */
void      chip_write(ChipCore *c, int port, uint32_t reg, uint32_t val);
/* Render frames (interleaved L/R int16) at chip_rate() */
void      chip_render(ChipCore *c, int16_t *out, uint32_t frames);
uint32_t  chip_rate(const ChipCore *c);
ChipType  chip_type(const ChipCore *c);
/* Attach ROM (data is copied into an internal growable ROM image) */
void      chip_write_rom(ChipCore *c, ChipRomType rt, uint32_t rom_size, uint32_t start,
                         const uint8_t *data, uint32_t len);
void      chip_set_mute(ChipCore *c, uint32_t mask); /* bit n = mute voice n (best effort) */
/* QSound DSP internal ROM (dl-1425.bin, little-endian words): pan tables and
 * the Q1 filters. Optional, process-wide. Returns 1 if accepted. */
int       chip_qsound_set_dsp_rom(const uint8_t *data, uint32_t len);
int       chip_qsound_has_dsp_rom(void);

/* --- resampling wrapper --- */
typedef struct {
    ChipCore *core;
    uint32_t  in_rate, out_rate;
    uint32_t  step;          /* 16.16 */
    uint32_t  frac;          /* 16.16 */
    int16_t   prev[2], cur[2];
    int       gain;          /* 256 = unity */
    int16_t   tmp[512];      /* render scratch (kept off the stack) */
} ChipStream;

void chip_stream_init(ChipStream *s, ChipCore *core, uint32_t out_rate);
/* Adds (mixes) frames into a 32-bit stereo accumulator */
void chip_stream_mix(ChipStream *s, int32_t *acc, uint32_t frames);

/* internal backend constructors (implemented in chip_*.c / chip_ymfm.cpp) */
typedef struct ChipVTable {
    void     (*destroy)(void *impl);
    void     (*reset)(void *impl);
    void     (*write)(void *impl, int port, uint32_t reg, uint32_t val);
    void     (*render)(void *impl, int16_t *out, uint32_t frames);
    void     (*write_rom)(void *impl, ChipRomType rt, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len);
    void     (*set_mute)(void *impl, uint32_t mask);
} ChipVTable;

struct ChipCore {
    ChipType          type;
    const ChipVTable *vt;
    void             *impl;
    uint32_t          clock;
    uint32_t          rate;
};

void *ymfm_create(ChipType t, uint32_t clock, uint32_t *rate, const ChipVTable **vt);
void *psg_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
void *wave_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
void *pcm_create(ChipType t, uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
void *sid_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
/* a SID's three envelope generators alone (chip_sid.cpp), for the SID converter */
void *sidenv_new(int is8580);
void *sidenv_copy(const void *e);
void  sidenv_free(void *e);
void  sidenv_write(void *e, int reg, int val);
void  sidenv_clock(void *e, uint32_t cycles);
int   sidenv_level(void *e, int voice);

/* K007232: the period (4096 - step) of a voice, from its 6 registers */
uint32_t ila_k007232_period(const uint8_t *r);

/* K007232: the voice a write starts (0 = A, 1 = B), -1 = none. A write to 5 or 11 does, and so does a read of
 * them on the board, which VGM files give as register 0x1F with the register read as value */
static inline int ila_k007232_keyon(uint32_t reg, uint32_t val)
{
    if (reg == 0x1F) reg = val;
    return reg == 5 ? 0 : reg == 11 ? 1 : -1;
}

/* Growable ROM helper shared by PCM backends */
typedef struct { uint8_t *data; uint32_t size; } ChipRom;
void chiprom_write(ChipRom *r, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len);
void chiprom_free(ChipRom *r);
static inline uint8_t chiprom_rd(const ChipRom *r, uint32_t a) { return a < r->size ? r->data[a] : 0; }

#ifdef __cplusplus
}
#endif

#endif
