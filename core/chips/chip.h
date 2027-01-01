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
/* VGM chips of 0.71 (only cores; their numbers are fixed: other work uses them): the NES APU (clock bit 31: and the
 * FDS wave channel), the Game Boy, the HuC6280, the OKIM6258 */
#define CHIP_CORE_NES      ((ChipType)(CHIP_COUNT + 7))
/* the Game Boy's APU (chip_gb.c): registers as in VGM files (address - 0xFF10), clock bit 31 = a Game Boy Color */
#define CHIP_CORE_GAMEBOY  ((ChipType)(CHIP_COUNT + 8))
/* the PC Engine's PSG: six 32-step 5-bit wave voices, DDA, noise on 5 and 6, LFO (chip_huc6280.c) */
#define CHIP_CORE_HUC6280  ((ChipType)(CHIP_COUNT + 9))
/* the OKI MSM6258 of VGM files (Sharp X68000): one 4-bit ADPCM voice fed byte by byte. It renders at the output rate
 * (its own rate, clock / divider, changes while it plays). Port 1 is IlaMED's: the VGM header's flags (0x94) */
#define CHIP_CORE_OKIM6258 ((ChipType)(CHIP_COUNT + 10))
/* the Namco 52XX (speech samples from its ROM; clock bit 31: the Pole Position board) and 54XX (its sounds recorded
 * from MAME), beside the WSG of Bosconian, Galaga, Xevious, Pole Position (chip_pcm.c) */
#define CHIP_CORE_NAMCO52XX ((ChipType)(CHIP_COUNT + 11))
#define CHIP_CORE_NAMCO54XX ((ChipType)(CHIP_COUNT + 12))
/* the Namco C140 (System 2, System 21): 24 voices of 8-bit or mu-law samples, at clock / 288. Port 0: its registers
 * 0x000-0x1FF. Clock bits 30-31: the VGM header's 0x96, the board's banking (0 System 2, 1 System 21) or 2, the ASIC
 * 219 of the NA-1 / NA-2 boards (16 voices, banks in registers 0x1F1-0x1F7, its ROM bytes swapped in pairs) */
#define CHIP_CORE_C140      ((ChipType)(CHIP_COUNT + 13))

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
/* The level of a part of the chip against the rest, 256 = as calibrated. Part 1: the SSG of a YM2203, YM2608 or YM2610,
 * which libvgm plays as a device of its own with its own volume (a VGM's extra header sets it in 14% of VGMRips). */
void      chip_set_part_gain(ChipCore *c, int part, int gain);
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
    void     (*set_part_gain)(void *impl, int part, int gain);   /* NULL in the chips without a linked part */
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
void *huc6280_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
void *sid_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
void *nes_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
/* the NES APU's state alone (chip_nes.c), no sound: for the converter. Registers as the VGM's (0x00-0x7F), the
 * DMC's memory at its CPU address, time in CPU cycles */
typedef struct {
    int      on;            /* heard now (pulses: length, sweep, volume; triangle: length and linear counter; DMC: playing) */
    int      vol;           /* 0-15 (FDS: its gain, 0-32) */
    int      period;        /* the timer's period (noise, DMC: in CPU cycles) */
    int      duty;          /* pulses: 0-3; noise and DMC: the period index; FDS: master volume 0-3 */
    int      mode;          /* noise: short mode; DMC: loop */
    int      level;         /* DMC: its output level, 0-127 */
    uint16_t addr;          /* DMC: the sample's address and length in bytes */
    uint32_t len;
    double   hz;            /* the tone (DMC: its bits a second) */
    uint8_t  wave[64];      /* FDS: its wave, 0-63 */
} NesVoice;
void    *ila_nes_new(uint32_t clock);
void     ila_nes_free(void *s);
void     ila_nes_write(void *s, int reg, int val);
void     ila_nes_ram(void *s, uint32_t start, const uint8_t *data, uint32_t len);
void     ila_nes_run(void *s, uint32_t cycles);
void     ila_nes_voice(const void *s, int ch, NesVoice *v);
uint32_t ila_nes_clock(const void *s);
const uint8_t *ila_nes_mem(const void *s);          /* $8000-$FFFF */
/* the NES's output filters as nesdev gives them (high-pass 90 and 440 Hz, low-pass 14 kHz) for the cores made from
 * now on; 0 (the default): only the DC taken away, as libvgm plays it */
void     ila_nes_filters(int on);
/* a SID's three envelope generators alone (chip_sid.cpp), for the SID converter */
void *sidenv_new(int is8580);
void *sidenv_copy(const void *e);
void  sidenv_free(void *e);
void  sidenv_write(void *e, int reg, int val);
void  sidenv_clock(void *e, uint32_t cycles);
int   sidenv_level(void *e, int voice);

/* the Game Boy APU's state machine alone, without sound (chip_gb.c), for the converter: what a voice does at any
 * time, the envelopes, sweeps and lengths that change it between the writes included. reg as in chip_write;
 * clock: cycles of 4194304 Hz */
void *gb_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt);
typedef struct {
    uint8_t  on, dac;        /* sounding (its length, sweep, DAC, power), its DAC on */
    uint8_t  vol;            /* pulses, noise: the envelope's volume 0-15; the wave voice: NR32's level (0 off, 1 100 %, 2 50 %, 3 25 %) */
    uint8_t  env_up, env_pace;   /* the envelope's direction and pace (0: it does not move) */
    uint8_t  duty;           /* pulses: 0-3 = 12.5, 25, 50, 75 % */
    uint8_t  nr43;           /* noise: shift, width, divider */
    uint16_t freq;           /* 11 bits (voice 1: as the sweep left it) */
} GbVoice;
void *gbapu_new(int cgb);
void  gbapu_free(void *a);
void  gbapu_write(void *a, int reg, int val);
void  gbapu_clock(void *a, uint32_t cycles);
void  gbapu_voice(const void *a, int voice, GbVoice *v);
const uint8_t *gbapu_regs(const void *a);    /* 0x30 bytes: NR10... as written, NR50 at 0x14, NR51 at 0x15, the wave RAM at 0x20 */

/* K007232: the period (4096 - step) of a voice, from its 6 registers */
uint32_t ila_k007232_period(const uint8_t *r);

/* K007232: the voice a write starts (0 = A, 1 = B), -1 = none. A write to 5 or 11 does, and so does a read of
 * them on the board, which VGM files give as register 0x1F with the register read as value */
static inline int ila_k007232_keyon(uint32_t reg, uint32_t val)
{
    if (reg == 0x1F) reg = val;
    return reg == 5 ? 0 : reg == 11 ? 1 : -1;
}

/* OKI / Dialogic ADPCM: the difference a nibble makes at this step, and the step it leaves (chip_pcm.c) */
int     ila_oki_diff(int *step, int nib);
/* OKIM6295: where the chip's address 'off' is in the ROM (after MAME's okim6295.cpp, Mirko Buffoni and Aaron Giles,
 * BSD-3-Clause: third_party/mame/LICENSE). Register 0x0F (base = value << 18) moves the whole 256 KB;
 * 0x0E != 0 switches on the NMK112 (Kaneko, NMK boards): each 64 KB quarter takes the bank of 0x10-0x13, and with
 * bit 7 the phrase table too, 256 bytes per quarter. As libvgm and MAME */
static inline uint32_t ila_oki_map(uint32_t off, uint8_t nmk, uint32_t base, const uint8_t bank[4])
{
    if (!nmk) return base | off;
    if (off < 0x400 && (nmk & 0x80)) return ((uint32_t)bank[(off >> 8) & 3] << 16) | off;
    return ((uint32_t)bank[(off >> 16) & 3] << 16) | (off & 0xffff);
}
/* MSM6258: n bytes of ADPCM (low nibble first) as the chip plays them from rest, 2n samples (12 bits << 4) at
 * 'rate' (the chip's: clock / divider), through the same 10 Hz high pass as the core; bits10: the 10-bit output
 * of the chip's own DAC */
void    ila_m58_decode(const uint8_t *in, uint32_t n, int16_t *out, int bits10, uint32_t rate);
/* MSM6258: its rate, clock / divider (flags bits 0-1: 1024, 768, 512, 512) */
static inline uint32_t ila_m58_rate(uint32_t clock, int divsel)
{
    static const uint16_t dv[4] = { 1024, 768, 512, 512 };
    uint32_t d = dv[divsel & 3];
    return (clock + d / 2) / d;
}

/* C140 and ASIC 219 helpers below: after MAME's c140.cpp (R. Belmont) and libvgm's c219.c (R. Belmont, superctr,
 * Valley Bell), BSD-3-Clause: third_party/mame/LICENSE */
/* C140: where bank:address is in the ROM, for the board's banking type (as MAME and libvgm) */
static inline uint32_t ila_c140_addr(int type, uint8_t bank, uint32_t adrs)
{
    adrs += (uint32_t)bank << 16;
    if (type == 0) return ((adrs & 0x200000) >> 2) | (adrs & 0x7ffff);
    if (type == 1) return ((adrs & 0x300000) >> 1) + (adrs & 0x7ffff);
    return adrs;
}
/* C140 / 219: the clock of old VGM logs, which wrote the sample rate there (as libvgm) */
static inline uint32_t ila_c140_clock(uint32_t clock, int type)
{
    if (type == 2 && clock == 44100) return 25056500;
    if (type != 2 && clock == 21390) return 12288000;
    return clock < 1000000 ? clock * 576 : clock;
}
/* ASIC 219: a mu-law byte as it plays it */
static inline int16_t ila_c219_mulaw(uint8_t i)
{
    int k, j = 0;
    for (k = 0; k < (i & 0x7f); k++) j += k < 16 ? 1 : k < 24 ? 2 : k < 48 ? 4 : k < 100 ? 8 : 16;
    return (int16_t)(i & 0x80 ? ~(j << 5) & ~0x1f : j << 5);
}
/* ASIC 219: where the voice's word address is (its bank register per four voices) */
static inline uint32_t ila_c219_addr(const uint8_t *reg, int voice, uint32_t adrs)
{
    static const uint16_t bk[4] = { 0x1f7, 0x1f1, 0x1f3, 0x1f5 };
    return ((uint32_t)reg[bk[(voice >> 2) & 3]] << 17) | adrs;
}
/* C140: a mu-law byte as the chip plays it (16 bits) */
static inline int16_t ila_c140_mulaw(uint8_t i)
{
    int sh = (int8_t)i >> 3, s1 = i & 7, s2 = (sh < 0 ? -sh : sh) & 0x1f;
    int v = ((0x80 << s1) & 0xff00) + (s2 << (s1 ? s1 + 3 : 4));
    return (int16_t)(i & 0x80 ? -v : v);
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
