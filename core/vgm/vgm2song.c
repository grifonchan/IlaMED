/*
 * IlaMED - VGM -> module conversion (see vgm2song.h)
 *
 * Pass 1 replays the register writes into per-chip shadows. Writes only
 * mark channels "dirty"; when the time advances every dirty channel is
 * evaluated (audible?, pitch, volume, voice), so drivers that write the
 * key-on before the frequency in the same tick still give the right note.
 * Pass 2 finds the row grid, maps channels to tracks, builds instruments
 * and writes the blocks.
 *
 * License: GPL-2.0-or-later
 */
#include "vgm2song.h"
#include "v2s_compact.h"
#include "vgmplay.h"
#include "../chips/chippatch.h"
#include "../ila_math.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ins >= 0: chip patch index; ins < 0: PCM sample -(ins + 1) */
typedef struct { uint32_t t0, t1; int16_t midi; int8_t vol; int16_t ins; uint8_t chan; uint8_t blk; float rate; float fp; uint8_t lvl0; uint16_t dly; int8_t pan; uint8_t pg; uint8_t rel; } Note;   /* rel: YMF278B, its release after the key-off (Ctx relc) + 1, 0: cut */   /* blk: OPN/OPL block + 1 */   /* fp: midi pitch with its fraction */   /* lvl0: SID, envelope level + 1 at the gate-on (0: not known); dly: SID, output samples from the gate-on to the envelope's start (a hard restart's ADSR delay) */
typedef struct { uint32_t t; int note; float fp; } PitchEv;     /* the pitch of a held note moved */
#define REL_STEPS 400
typedef struct { uint32_t key; uint16_t n; uint8_t db[REL_STEPS]; } RelCurve;  /* a release as the chip makes it: half dB under the key-off level every 10 ms */

/* a PCM sample referenced by the music */
typedef struct {
    VgmChip  chip;
    uint8_t  inst;
    uint32_t start, end, loop;  /* ROM byte addresses (end exclusive); loop = ~0 none */
    uint32_t param;             /* chip specific: OKI phrase, ADPCM-B delta-N */
    double   rate;              /* Hz of the first use (= C-2 of the instrument) */
    int      uses;
    int16_t *data;              /* extracted after the scan */
    uint32_t len, lstart, llen;
    uint32_t srate;
    uint8_t  regs[39];          /* OPL drum: registers of channels 7-9 */
} PcmSmp;
#define MAX_PCM 255
#define SMP_CAP 0x80000000u     /* param: the sample's bytes are in Ctx.cap (DAC streams, OKIM6258), not in a ROM */
typedef struct { uint32_t t; uint8_t chan; int8_t vol; uint8_t pg, stop; } VolEv;   /* stop: nothing is heard from here, a release neither */
/* where a chip plays a voice: pan -16..16, and pg, the note volume's share (of 64) that gives the voice the chip's
 * level: the mixer plays a voice on one side twice as loud there, a chip that switches the other side off does not */
typedef struct { uint32_t t; uint8_t chan; int8_t pan; uint8_t on; } PanEv;
#define PAN_NONE 127                        /* pan grids: nothing sounds here */

typedef struct {
    int on, keyon, dirty;
    int note;                 /* index in notes[] while on */
    int vol;
    double hz;
    double fp;                /* midi pitch (with fraction) of what sounds */
    int pdirty, pan, pg;      /* its pan registers were written; the pan and its share of the volume (PanEv) */
    int tail;                 /* OPL: a note was started and its release may still be heard */
} ChState;

typedef struct {
    /* shadows */
    uint8_t  opn[2][2][256];                    /* [inst][port][reg] (YM2612/2203/2610) */
    uint8_t  opm[2][256];
    uint32_t now;                   /* time being evaluated */
    uint32_t env_t0[3][2];          /* AY, YM2203 SSG, YM2610 SSG: when the envelope was restarted */
    int      env_used;
    uint8_t  opm_key[2][8];         /* slots keyed on (no register is free for this) */
    uint8_t  opl[4][256];           /* by unit: the YM3812 pair, then the second OPL3's (YM3526 in the view) */
    uint8_t  opl_key[4][9];         /* key-on bit per channel (0xF0+ are wave selects) */
    uint8_t  ay[2][16];
    uint16_t sn_per[2][4];
    uint8_t  sn_att[2][4], sn_latch[2], sn_lvol[2], sn_noise[2];
    int8_t   scc_wave[2][5][32];
    uint16_t scc_per[2][5];
    uint8_t  scc_vol[2][5], scc_key[2];
    uint8_t  wsg[2][64];            /* Namco WSG: voice registers (v * 8 + k, as in the VGM), wave RAM, sound off */
    uint8_t  wsg_wave[2][256];
    uint8_t  wsg_off[2];
    uint8_t  sid[2][32];            /* SID registers */
    void    *senv[2];               /* SID: its envelope generators, run along the music */
    int      sid_dly;               /* SID: the ADSR delay sid_program found (256 cycles) */
    uint64_t senv_cyc[2];           /* the SID cycle they are at */
    uint64_t gate_cyc[2][3];        /* the cycle of each voice's last gate-on */
    double   sid_per;               /* SID music: 44.1 kHz samples from one play call to the next */
    uint32_t ev_i;                  /* the event being read (SID: the programs are read ahead from it) */
    /* channels */
    int      nchan;
    V2SChannel *info;
    ChState  st[V2S_MAX_CHAN];
    int      key[VC_COUNT][2][24];              /* -> channel index + 1 */
    /* output */
    Note    *notes; int nnotes, capnotes;
    VolEv   *vols; int nvols, capvols;
    PitchEv *pits; int npits, cappits;
    PanEv   *pans; int npans, cappans;
    uint8_t  sn_gg[2];              /* Game Gear stereo register (0: never written) */
    const V2SOptions *opt; int percent;
    ChipPatch pat[MAX_INSTR];
    int      npat;
    /* PCM */
    PcmSmp   smp[MAX_PCM];
    int      nsmp;
    ChipRom  rom_oki[2], rom_spcm[2], rom_qs, rom_adpa, rom_adpb, rom_y8950[2];
    ChipRom  ram_opna[2];            /* YM2608: its ADPCM RAM, from block 0x81 and from the registers (port 1, 0x08) */
    uint32_t opna_waddr[2];          /* where the next byte written through the registers goes */
    uint8_t  opna_rhythm;            /* the song keys the YM2608's rhythm voices on */
    uint8_t  opna_wmode[2];          /* 0: not writing; 1: writing, from the start address at the first byte; 2: writing */
    uint8_t  spcm_ram[2][256];
    uint16_t spcm_newaddr[2];        /* channels whose play address was written since their last start */
    uint16_t qs_reg[256], qs_bank[16];
    uint8_t  c140[2][0x200];        /* the C140's registers (the 219's too) */
    ChipRom  rom_c140[2];
    ChipRom  rom_k7[2];
    ChipRom  rom_n52[2], rom_n54[2];     /* Namco 52XX: its sample ROM; 54XX: the bank of its sounds recorded from MAME */
    uint8_t  n52_cmd[2], n54_snd[2][3];  /* the sample asked for; the sound (+ 1) of each 54XX type */
    ChipRom  rom_opl4[2], ram_opl4[2];   /* YMF278B: its ROM, and its RAM right after it (as libvgm, see chip_ymfm.cpp) */
    uint8_t  opl4[2][256];               /* YMF278B wavetable registers */
    uint32_t opl4_addr[2];               /* its memory address for register 6 */
    RelCurve *relc; int nrelc;           /* its releases, one per setting heard */
    void    *gb[2];                  /* Game Boy: its APU's state machine (chip_gb.c), run along the music */
    uint64_t gb_cyc[2];              /* the cycle it is at */
    uint32_t gb_trig[2][4];          /* the time of each voice's last trigger */
    struct GbRun *gbrun[2];          /* the wave voice's runs of streamed wave RAM (samples played 32 steps at a time) */
    struct WsgRun *wrun[2];          /* Namco WSG: runs of phase writes (Grobda's speech), each a sample */
    int      nwrun[2], wcur[2], wrun_on[2];      /* how many; the next one to look at; the one playing, + 1 */
    int      ngbrun[2], gbcur[2], gbrun_on[2];   /* how many; the next one to look at; the one playing, + 1 */
    uint8_t  gb51[2];                /* the last NR51 that sent the wave voice somewhere */
    uint8_t  k7[2][32];              /* K007232 registers */
    uint32_t k7_on[2][2];            /* the event of each voice's last key on, + 1 */
    uint32_t k7_start[2][2];         /* and its start address, with the bank */
    uint8_t  k7_loop[2][2];          /* the voice's note loops */
    uint32_t k7_held[2][2];          /* until then the note has the period it was given at its key on */
    uint8_t  oki_phrase[2];          /* 0x80 | phrase while a phrase byte is pending */
    uint8_t  oki_pending[2][4];      /* phrase to start, att in high nibble */
    uint8_t  oki_att[2][4];
    uint8_t  oki_nmk[2], oki_bank[2][4];    /* the OKIM6295's banks (ila_oki_map) */
    uint32_t oki_base[2];
    uint8_t *dac; uint32_t dac_len, dac_pos;
    uint8_t  opl_bd[4];              /* last rhythm register */
    uint8_t  y8950[2][32];           /* the Y8950's ADPCM registers */
    uint8_t  fm_top[VC_COUNT];       /* FM: the attenuation (0.75 dB steps) of the loudest voice of the song: the notes' 64 */
    uint8_t  psg_top[VC_COUNT];      /* AY, SSG: the highest volume the song uses */
    uint8_t  c140_top;               /* C140: the highest side volume the song writes: the notes' 64 (balance_tracks) */
    double   bd_over;                /* OPL bass drum: its loudest level over a melodic voice's, if above 1 */
    uint8_t  opn_pre[2];             /* YM2203 prescaler (and the YM2608 ADPCM rate): 0 = /6 (reset), 3, 2 */
    /* HuC6280: its registers, and the DDA sound being written to each voice (a "run": one note) */
    uint8_t  hu_sel[2], hu_mbal[2], hu_lfo_f[2], hu_lfo_c[2];
    uint16_t hu_freq[2][6];
    uint8_t  hu_ctl[2][6], hu_bal[2][6], hu_noise[2][6], hu_idx[2][6];
    uint8_t  hu_wave[2][6][32];
    uint32_t hu_lfo_t0[2];              /* when the LFO's modulator started from step 0 */
    struct HuRun {
        int      on, quiet;             /* a sound is being written; quiet: the voice holds a value (silence) */
        uint32_t t0, last, tconst;      /* first and last write, first write of the value held now */
        uint32_t start, n, nconst;      /* in hu_dda: its values; how many of the last ones are the same */
        uint8_t  prev, qv;
        int      vol0, pan0, pg0, nv;   /* the volume at its start and its changes (they become volume events) */
        uint32_t vt[48];
        int8_t   vv[48];
        uint8_t  vp[48];                /* the pan's share of the volume then (ChState.pg) */
        uint8_t *buf; uint32_t cap;
    } hu_run[2][6];
    uint8_t *hu_dda; uint32_t hu_dda_len, hu_dda_cap;
    int      dac_run;                /* sample index of the running DAC note, -1 */
    uint32_t dac_t0, dac_start, dac_count, dac_last;
    void    *nes[2];                 /* NES APU: its state run along the music (chip_nes.c), no sound */
    uint64_t nes_cyc[2];
    uint8_t nes_pw[2][6];            /* a period register written since the channel was last looked at */             /* the CPU cycle it is at */
    VgmStreams *ss;                  /* the file's DAC streams: the writes they make */
    uint8_t  s_feed[256];            /* what each stream feeds: 1 + instance of an OKIM6258, 3 the YM2612's DAC, 0 else */
    uint8_t *cap; uint32_t ncap, ccap;   /* the bytes the OKIM6258 and the streamed YM2612 DAC played: their samples */
    struct {
        uint8_t  play, open, pan, div, bits10, clkb[4];
        uint32_t clock, t0, tlast, start, n;
        int      pit0;               /* the first pitch change of the open phrase */
        double   rate0;
    } m58[2];                        /* OKIM6258: the phrase being played */
    int      sdac_on;                /* YM2612 DAC fed by a stream: the run being played */
    uint32_t sdac_t0, sdac_start, sdac_n, sdac_last;
    const VgmFile *v;
    int      pcm;
} Ctx;

static const char *chname(VgmChip c) { return vgm_chip_name(c); }

static void report(Ctx *x, int percent)
{
    if (!x->opt || !x->opt->progress || percent <= x->percent) return;
    x->percent = percent;
    x->opt->progress(x->opt->progress_ud, percent);
}

static int chan_index(Ctx *x, VgmChip c, int inst, int ch)
{
    int *k = &x->key[c][inst & 1][ch];
    if (!*k) {
        V2SChannel *i;
        if (x->nchan >= V2S_MAX_CHAN) return -1;
        i = &x->info[x->nchan];
        memset(i, 0, sizeof(*i));
        i->chip = c; i->inst = (uint8_t)inst; i->ch = (uint8_t)ch; i->track = -1;
        if (x->v->dual[c]) snprintf(i->name, sizeof(i->name), "%s#%d ch%d", chname(c), inst + 1, ch + 1);
        else snprintf(i->name, sizeof(i->name), "%s ch%d", chname(c), ch + 1);
        if (IS_OPL(c) && ch >= 9) {
            static const char *const drum[5] = { "bass drum", "snare", "tom", "cymbal", "hi-hat" };
            snprintf(i->name, sizeof(i->name), "%s%s %s", vgm_is_opl3(x->v, c) ? (x->v->src_chip[0][0] == VC_YMF278B ? "YMF278B FM" : chname(VC_YMF262)) : (x->v->opll >> inst) & 1 ? chname(VC_YM2413) : chname(c),
                     x->v->opl3 & 2 ? (c == VC_YM3526 ? "#2" : "#1") : "", drum[ch - 9]);
        } else if (vgm_is_opl3(x->v, c)) snprintf(i->name, sizeof(i->name), "%s%s ch%u",
                                                  x->v->src_chip[0][0] == VC_YMF278B ? "YMF278B FM" : chname(VC_YMF262),
                                                  x->v->opl3 & 2 ? (c == VC_YM3526 ? "#2" : "#1") : "", (unsigned)(uint8_t)(inst * 9 + ch + 1));
        else if (c == VC_YM3812 && ((x->v->opll >> inst) & 1)) snprintf(i->name, sizeof(i->name), "%s ch%d", chname(VC_YM2413), ch + 1);
        else if (c == VC_Y8950 || (c == VC_YM2608 && ch == 15)) snprintf(i->name, sizeof(i->name), "%s ADPCM", chname(c));
        else if (c == VC_NES && ch < 6) {
            static const char *const nn[6] = { "pulse 1", "pulse 2", "triangle", "noise", "DMC", "FDS" };
            if (x->v->dual[c]) snprintf(i->name, sizeof(i->name), "NES#%d %s", inst + 1, nn[ch]);
            else snprintf(i->name, sizeof(i->name), "NES %s", nn[ch]);
        }
        else if (c == VC_HUC6280 && ch >= 6) snprintf(i->name, sizeof(i->name), "%s%s %s %d", chname(c), x->v->dual[c] ? (inst ? "#2" : "#1") : "",
                                                       ch >= 12 ? "noise" : "DDA", ch >= 12 ? ch - 7 : ch - 5);
        else if ((c == VC_YM2203 || c == VC_YM2608 || c == VC_YM2610) && ch >= 6 && ch < 9)
            snprintf(i->name, sizeof(i->name), "%s SSG %d", chname(c), ch - 5);
        memset(&x->st[x->nchan], 0, sizeof(ChState));
        x->st[x->nchan].note = -1;
        x->st[x->nchan].pdirty = 1; x->st[x->nchan].pg = 64;
        *k = ++x->nchan;
    }
    return *k - 1;
}

static void mark(Ctx *x, VgmChip c, int inst, int ch, int keyon)
{
    int i = chan_index(x, c, inst, ch);
    if (i < 0) return;
    x->st[i].dirty = 1;
    if (keyon) x->st[i].keyon = 1;
}

static void mark_pan(Ctx *x, VgmChip c, int inst, int ch)
{
    int i = x->key[c][inst][ch] - 1;
    if (i >= 0) x->st[i].pdirty = 1;
}

/* ------------------------------------------------------------------ */
/* K007232                                                              */
/* ------------------------------------------------------------------ */
#define K7_TICK 600          /* VGM samples: a tick of the sound drivers (Chequered Flag: 530) */
static uint32_t k7_addr(const uint8_t *R, int v)
{
    const uint8_t *r = R + v * 6;
    return ((uint32_t)R[0x14 + v] << 17) | ((uint32_t)(r[4] & 1) << 16) | ((uint32_t)r[3] << 8) | r[2];
}

/* one past the byte with the end mark (which is played too) */
static uint32_t k7_end(const ChipRom *rom, uint32_t a)
{
    uint32_t lim = (a | 0x1FFFF) + 1;
    if (lim > rom->size) lim = rom->size;
    while (a < lim && !(rom->data[a] & 0x80)) a++;
    return a < lim ? a + 1 : lim;
}

/* is voice v keyed on within 2 ms of the write being read? what is written now then belongs to that note */
static int k7_keyon_soon(const Ctx *x, int in, int v, uint32_t t)
{
    uint32_t i;
    for (i = x->ev_i; i < x->v->nev && x->v->ev[i].time - t <= 88; i++) {
        const VgmEvent *e = &x->v->ev[i];
        if (e->kind == VE_WRITE && e->chip == VC_K007232 && e->inst == in && ila_k007232_keyon(e->reg, e->val) == v) return 1;
    }
    return 0;
}

/* Where the note keyed on last goes when it reaches its end mark: ~0 = it stops. The chip takes the start address
 * and the loop bit as they are at that moment (drivers write them right after the key on), so the writes that
 * follow are read ahead until the sample is over. A note cut by the next one before that: as 2 ms after its key on */
static uint32_t k7_loop_of(const Ctx *x, int in, int v)
{
    uint8_t R[32];
    uint32_t i = x->k7_on[in][v], t0 = x->v->ev[i - 1].time, t = t0, a = x->k7_start[in][v], early;
    double left, per = 4.0 * 44100.0 / x->v->clock[VC_K007232];   /* VGM samples a byte, per unit of period */
    int cut = 0;
    memcpy(R, x->k7[in], sizeof R);
    left = (double)(k7_end(&x->rom_k7[in], a) - a);
    early = ((R[0x0D] >> v) & 1) ? k7_addr(R, v) : ~0u;
    for (; i < x->v->nev; i++) {
        const VgmEvent *e = &x->v->ev[i];
        double p = per * ila_k007232_period(R + v * 6), d;
        if (e->kind != VE_WRITE || e->chip != VC_K007232 || e->inst != in || e->reg >= 0x20) continue;
        d = (e->time - t) / p;
        if (d >= left || e->time - t0 > 30u * 44100) break;
        if (ila_k007232_keyon(e->reg, e->val) == v) { cut = 1; break; }
        left -= d;
        t = e->time;
        R[e->reg] = (uint8_t)e->val;
        if (e->time - t0 <= 88) early = ((R[0x0D] >> v) & 1) ? k7_addr(R, v) : ~0u;
    }
    if (cut) return early;
    return ((R[0x0D] >> v) & 1) ? k7_addr(R, v) : ~0u;
}

/* The period of the note keyed on last. Some effects write it only at the driver's next tick: until then the
 * voice runs at what was left in the registers, which is not the note. So: the last one written within a tick */
static uint32_t k7_period_of(const Ctx *x, int in, int v)
{
    uint8_t R[2];
    uint32_t i = x->k7_on[in][v], t0 = x->v->ev[i - 1].time;
    R[0] = x->k7[in][v * 6]; R[1] = x->k7[in][v * 6 + 1];
    for (; i < x->v->nev && x->v->ev[i].time - t0 <= K7_TICK; i++) {
        const VgmEvent *e = &x->v->ev[i];
        if (e->kind != VE_WRITE || e->chip != VC_K007232 || e->inst != in) continue;
        if (ila_k007232_keyon(e->reg, e->val) == v) break;
        if (e->reg == v * 6 || e->reg == v * 6 + 1) R[e->reg - v * 6] = (uint8_t)e->val;
    }
    return ila_k007232_period(R);
}

/* is the voice, now at volume 0, heard again before its next key on? */
static int k7_heard_again(const Ctx *x, int in, int v)
{
    uint8_t l = x->k7[in][0x10 + v * 2], r = x->k7[in][0x11 + v * 2];
    uint32_t i;
    for (i = x->ev_i; i < x->v->nev; i++) {
        const VgmEvent *e = &x->v->ev[i];
        if (e->kind != VE_WRITE || e->chip != VC_K007232 || e->inst != in) continue;
        if (ila_k007232_keyon(e->reg, e->val) == v) return 0;
        if (e->reg == 0x10 + v * 2) l = (uint8_t)e->val;
        else if (e->reg == 0x11 + v * 2) r = (uint8_t)e->val;
        else continue;
        /* the two sides are written one after the other */
        if ((l || r) && !k7_keyon_soon(x, in, v, e->time)) return 1;
    }
    return 0;
}

static int k7_vol(const uint8_t *R, int v) { return ((R[0x10 + v * 2] + R[0x11 + v * 2]) * 64 + 255) / 510; }

/* ------------------------------------------------------------------ */
/* HuC6280                                                              */
/* ------------------------------------------------------------------ */
#define HU_GAP   1102        /* VGM samples without a DDA write: the sound is over (25 ms) */
#define HU_QUIET 1323        /* the same DDA value held this long (30 ms): silence, the sound is over */
#define HU_WAVE_DB 2.8      /* the level of its voices in a module (channel_gain), measured against the chip */
#define HU_DDA_DB  -3.4
#define HU_NOISE_DB -1.5
#define HU_DDA   0xDDA       /* PcmSmp.param of a DDA sound; a noise is 0x4E00 + its frequency */
/* the main balance and the voice's balance, in 1.5 dB steps on each side (31 and more: silent) */
static void hu_sides(const Ctx *x, int in, int v, int *al, int *ar)
{
    int b = x->hu_bal[in][v], m = x->hu_mbal[in];
#define HU_S(n) ((n) ? (n) * 2 + 1 : 0)
    *al = (31 - HU_S(b >> 4)) + (31 - HU_S(m >> 4));
    *ar = (31 - HU_S(b & 15)) + (31 - HU_S(m & 15));
#undef HU_S
}
/* a voice's volume (of 64): its own 5-bit volume and what the two balances take from both sides alike; the rest
 * is the pan (pan_levels) */
static int hu_vol(const Ctx *x, int in, int v, int vol5)
{
    int al, ar, a;
    hu_sides(x, in, v, &al, &ar);
    a = (31 - vol5) + (al < ar ? al : ar);
    return vol5 && a < 31 ? (int)(64.0 * ila_exp2(-a * 1.5 / 6.0206) + 0.5) : 0;
}
static void hu_mark_level(Ctx *x, int in, int v, uint32_t t);
static int hu_lfo_on(const Ctx *x, int in) { return (x->hu_lfo_c[in] & 3) && !(x->hu_lfo_c[in] & 0x80); }
static void dda_end(Ctx *x, int in, int c);
static int vol_moved(int a, int b);
static void dda_write(Ctx *x, int in, int c, uint8_t v, uint32_t t);

/* ------------------------------------------------------------------ */
/* register shadows                                                     */
/* ------------------------------------------------------------------ */
/* writing the envelope shape restarts it: a new attack on the channels that use it */
static void env_restart(Ctx *x, VgmChip chip, int in, const uint8_t *R, int first_ch, uint32_t t)
{
    int c;
    x->env_t0[chip == VC_AY8910 ? 0 : chip == VC_YM2203 ? 1 : 2][in] = t;
    x->env_used = 1;
    for (c = 0; c < 3; c++) if (R[8 + c] & 0x10) mark(x, chip, in, first_ch + c, 1);
}

/* the SID cycle of a SID write: its 44.1 kHz sample's first cycle and its own cycle in it */
static uint64_t sid_cycle(const Ctx *x, const VgmEvent *e)
{
    uint32_t clk = x->v->clock[VC_SID] ? x->v->clock[VC_SID] : 985248;
    return ((uint64_t)e->time * clk + 44099) / 44100 + (e->port & 31);
}

static uint32_t opl4_ram_base(const Ctx *x, int in);
static uint8_t opl4_rd(const Ctx *x, int in, uint32_t a);

/* the YM2608's ADPCM voice: port 1, registers 0x00-0x10, as the Y8950's 0x07-0x17 (one register less in front) */
static int opna_shift(const uint8_t *P1) { return P1[0x01] & 3 ? 5 : 2; }    /* ROM or 8-bit DRAM: 32 bytes, x1 DRAM: 4 */
/* the voice steps once a sample of its FM: clock / 144, or / 72 and / 48 with the prescaler at 3 or 2 */
static double opna_adpcm_rate(const Ctx *x, int in) { return x->v->clock[VC_YM2608] / (24.0 * (x->opn_pre[in] ? x->opn_pre[in] : 6)); }
static void opna_adpcm_write(Ctx *x, int in, int r, uint32_t val)
{
    const uint8_t *P1 = x->opn[in][1];
    if (r == 0x00) {
        int i;
        /* record + external, not playing: the CPU writes the RAM, from the start address set by the first byte */
        x->opna_wmode[in] = (val & 0xE0) == 0x60;
        if (x->opna_wmode[in]) return;
        if ((val & 0x80) && (val & 0x20) && !(val & 1)) i = chan_index(x, VC_YM2608, in, 15);      /* plays from memory */
        else i = x->key[VC_YM2608][in][15] - 1;                                          /* stops (or the CPU feeds it) */
        if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = (val & 0x80) && (val & 0x20) && !(val & 1) ? 1 : -1; }
    } else if (r == 0x08) {
        uint32_t a, e = ((((uint32_t)P1[0x05] << 8) | P1[0x04]) + 1) << opna_shift(P1);
        if (!x->opna_wmode[in]) return;
        if (x->opna_wmode[in] == 1) { x->opna_waddr[in] = (((uint32_t)P1[0x03] << 8) | P1[0x02]) << opna_shift(P1); x->opna_wmode[in] = 2; }
        a = x->opna_waddr[in];
        if (a >= e || a >= 0x200000) return;
        if (a >= x->ram_opna[in].size) chiprom_write(&x->ram_opna[in], (a | 0xFFFF) + 1, 0, NULL, 0);
        if (a < x->ram_opna[in].size) x->ram_opna[in].data[a] = (uint8_t)val;
        x->opna_waddr[in] = a + 1;
    } else if (r == 0x01) mark_pan(x, VC_YM2608, in, 15);
    else if (r >= 0x09 && r <= 0x0B) {
        int i = x->key[VC_YM2608][in][15] - 1;
        if (i >= 0) x->st[i].dirty = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Game Boy                                                             */
/* ------------------------------------------------------------------ */
/* A driver that streams a sample through the wave RAM rewrites it every few ms: a run of such rewrites is taken from
 * the chip as one PCM sample (as the YM2612 DAC runs), the same run heard again the same sample */
#define GB_RUN_GAP 2205      /* rewrites closer than 50 ms are one run */
#define GB_RUN_MIN 8         /* rewrites that make a run */
#define GB_SRATE 22050       /* the runs' samples: the wave voice at its fastest streaming rates, half the size */
typedef struct GbRun { uint32_t t0, t1, e0, e1, key, h; } GbRun;   /* key: the first run that sounds the same */

static void gb_runs(Ctx *x, int in)
{
    const VgmFile *v = x->v;
    uint32_t i, last = 0, b0 = 0, bl = 0, nb = 0, cap = 0;
    int k;
    for (i = 0; i <= v->nev; i++) {
        const VgmEvent *e = i < v->nev ? &v->ev[i] : NULL;
        int end = !e;
        if (e && (e->kind != VE_WRITE || e->chip != VC_GAMEBOY || e->inst != in || e->reg < 0x20 || e->reg >= 0x30)) continue;
        if (e && nb && e->time - last > GB_RUN_GAP) end = 1;
        if (end && nb >= GB_RUN_MIN) {
            GbRun *r;
            if (x->ngbrun[in] == (int)cap) {
                GbRun *nr = (GbRun *)realloc(x->gbrun[in], (cap = cap ? cap * 2 : 64) * sizeof(GbRun));
                if (!nr) return;
                x->gbrun[in] = nr;
            }
            r = &x->gbrun[in][x->ngbrun[in]++];
            r->t0 = b0;
            r->t1 = last + (last - b0) / (nb - 1) * 3;              /* the last rewrite plays out, about as long as the others */
        }
        if (end) nb = 0;
        if (!e) break;
        if (!nb) { b0 = e->time; bl = e->time; nb = 1; }
        else if (e->time - last > 40) { nb++; bl = e->time; }
        last = e->time;
    }
    (void)bl;
    /* their events, and which run sounds the same as an earlier one: the same wave data, pitch and volume written, in
     * about as long (a driver's timing moves by a few samples) */
    for (k = 0; k < x->ngbrun[in]; k++) {
        GbRun *r = &x->gbrun[in][k];
        uint32_t lo = 0, hi = v->nev, h = 2166136261u;
        int j;
        while (lo < hi) { uint32_t m = (lo + hi) / 2; if (v->ev[m].time < r->t0) lo = m + 1; else hi = m; }
        r->e0 = lo;
        for (i = lo; i < v->nev && v->ev[i].time < r->t1; i++) {
            const VgmEvent *e = &v->ev[i];
            if (e->kind != VE_WRITE || e->chip != VC_GAMEBOY || e->inst != in) continue;
            if (!((e->reg >= 0x0C && e->reg < 0x0F) || (e->reg >= 0x20 && e->reg < 0x30))) continue;
            h = (h ^ e->reg) * 16777619u; h = (h ^ (e->reg == 0x0E ? e->val & 0x47 : e->val)) * 16777619u;
        }
        r->e1 = i;
        r->t1 = i < v->nev ? v->ev[i].time : r->t1;
        r->h = h;
        for (j = 0; j < k; j++)
            if (x->gbrun[in][j].key == (uint32_t)j && x->gbrun[in][j].h == h &&
                ila_fabs((double)(x->gbrun[in][j].t1 - x->gbrun[in][j].t0) - (r->t1 - r->t0)) < 0.03 * (r->t1 - r->t0)) { r->key = (uint32_t)j; break; }
        if (j == k) r->key = (uint32_t)k;
    }
}

/* a run's sample: the wave voice alone, sent to both sides at full master volume (the note's pan and volume carry
 * NR51 and NR50), from the chip, with the state the song left before it */
static int16_t *gb_run_render(const VgmFile *v, int in, uint32_t e0, uint32_t e1, uint32_t *len)
{
    uint32_t clock = (v->clock[VC_GAMEBOY] ? v->clock[VC_GAMEBOY] : 4194304) | ((v->clkflag[VC_GAMEBOY] & 1) ? 0x80000000u : 0);
    ChipCore *c = chip_create(CHIP_CORE_GAMEBOY, clock, GB_SRATE);
    uint32_t i, t0, t1, frames, done = 0;
    int16_t *st, *mono;
    *len = 0;
    if (!c || e0 >= v->nev || e1 <= e0) { if (c) chip_destroy(c); return NULL; }
    t0 = v->ev[e0].time; t1 = e1 < v->nev ? v->ev[e1].time : v->ev[v->nev - 1].time;
    frames = (uint32_t)((uint64_t)(t1 - t0) * GB_SRATE / 44100);
    if (frames < 16) { chip_destroy(c); return NULL; }
    st = (int16_t *)malloc((size_t)frames * 4);
    mono = (int16_t *)malloc((size_t)frames * 2);
    if (!st || !mono) { free(st); free(mono); chip_destroy(c); return NULL; }
    chip_set_mute(c, 0xB);
    for (i = 0; i < e1 && i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        uint32_t val, at;
        if (e->kind != VE_WRITE || e->chip != VC_GAMEBOY || e->inst != in || e->reg >= 0x30) continue;
        val = e->val;
        if (e->reg == 0x14) val = 0x77;
        else if (e->reg == 0x15) val = (val & ~0x44u) | (val & 0x44 ? 0x44 : 0);
        if (i < e0) {                                         /* before the run: its registers, without sound */
            if (e->reg == 0x0E) val &= 0x7F;
            if (e->reg < 0x14 && e->reg / 5 != 2) continue;
        } else {
            at = (uint32_t)((uint64_t)(e->time - t0) * GB_SRATE / 44100);
            if (at > frames) at = frames;
            if (at > done) { chip_render(c, st + done * 2, at - done); done = at; }
        }
        chip_write(c, 0, e->reg, val);
    }
    if (frames > done) chip_render(c, st + done * 2, frames - done);
    for (i = 0; i < frames; i++) mono[i] = clip16(((int)st[i * 2] + st[i * 2 + 1]) * 9213 / 16384);   /* the noise's gain (0.5623) */
    while (frames > 16 && mono[frames - 1] > -48 && mono[frames - 1] < 48) frames--;    /* not its silent end */
    free(st);
    chip_destroy(c);
    *len = frames;
    return mono;
}

#define GB_BURST 64          /* VGM samples: writes this close are one change of the voice (a driver writes over a few) */
#define GB_RETRIG 1470       /* VGM samples: a retrigger this soon at the same pitch and sound is the driver's envelope */
/* its state machine brought to time t (it only goes forward) */
static void *gb_at(Ctx *x, int in, uint32_t t)
{
    uint64_t want = (uint64_t)t * (x->v->clock[VC_GAMEBOY] ? x->v->clock[VC_GAMEBOY] : 4194304) / 44100;
    if (!x->gb[in]) {
        x->gb[in] = gbapu_new(x->v->clkflag[VC_GAMEBOY] & 1);
        x->gb_cyc[in] = want;
        x->env_used = 1;                    /* envelopes, sweeps and lengths move with no write: looked at every 10 ms */
        gb_runs(x, in);
    }
    while (x->gb[in] && want > x->gb_cyc[in]) {
        uint64_t d = want - x->gb_cyc[in];
        if (d > 0x40000000u) d = 0x40000000u;
        gbapu_clock(x->gb[in], (uint32_t)d);
        x->gb_cyc[in] += d;
    }
    return x->gb[in];
}

/* the 32 steps of what voice c (0-2) plays: a pulse of its duty, or the wave RAM; as the DAC gives them (15 -> -1),
 * without their mean (the output's capacitor takes it away), 4.8 a level step: a pulse at volume 15 is 144 from
 * bottom to top */
static void gb_wave(const uint8_t *R, const GbVoice *g, int c, int8_t *w)
{
    int k, d[32], m = 0;
    for (k = 0; k < 32; k++) {
        if (c < 2) { static const uint8_t duty[4] = { 0x80, 0x81, 0xE1, 0x7E }; d[k] = (duty[g->duty] >> (7 - k / 4)) & 1 ? 15 : 0; }
        else d[k] = (R[0x20 + k / 2] >> (k & 1 ? 0 : 4)) & 15;
        m += d[k];
    }
    for (k = 0; k < 32; k++) {
        int v = (int)ila_floor((15.0 - 2.0 * d[k] - (15.0 - 2.0 * m / 32.0)) * 4.8 + 0.5);
        w[k] = (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v);
    }
}

/* ------------------------------------------------------------------ */
/* NES APU                                                              */
/* ------------------------------------------------------------------ */
/* the NES's state at VGM sample t: its length counters, envelopes, sweeps and DMC run without writes */
static void *nes_at(Ctx *x, int in, uint32_t t)
{
    uint32_t clk = x->v->clock[VC_NES];
    uint64_t cy;
    if (!x->nes[in]) {
        x->nes[in] = ila_nes_new(clk | (x->v->clkflag[VC_NES] & 1 ? 0x80000000u : 0));
        if (!x->nes[in]) return NULL;
        x->nes_cyc[in] = (uint64_t)t * clk / 44100;
    }
    cy = (uint64_t)t * clk / 44100;
    if (cy > x->nes_cyc[in]) { ila_nes_run(x->nes[in], (uint32_t)(cy - x->nes_cyc[in])); x->nes_cyc[in] = cy; }
    return x->nes[in];
}

/* a RAM block for the DMC (type 0xC2): drivers switch banks while they play, so it is written in the stream's order */
static int nes_block(const VgmEvent *e, const VgmFile *v, int *inst, uint32_t *addr, const uint8_t **data, uint32_t *len)
{
    const uint8_t *r = vgm_raw(v, e);
    uint32_t size;
    if (e->op != 0x67 || r[2] != 0xC2) return 0;
    size = rd_le32(r + 3);
    *inst = (int)(size >> 31);
    size &= 0x7fffffff;
    if (size <= 2) return 0;
    *addr = (uint32_t)(r[7] | (r[8] << 8)); *data = r + 9; *len = size - 2;
    return 1;
}

static uint32_t nes_hash(const uint8_t *ram, uint32_t a, uint32_t n)
{
    uint32_t h = 2166136261u, k;
    for (k = 0; k < n; k++) h = (h ^ ram[(a - 0x8000 + k) & 0x7FFF]) * 16777619u;     /* past $FFFF the DMC reads $8000 on */
    return h;
}

/* the noise's sound, by its period index and mode: where a loop of it is whole cycles of its sequence (the short
 * mode's 93 steps), the rate the sample is made at */
static double nes_noise_rate(uint32_t clock, int pidx, int mode)
{
    static const uint16_t per[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
    static const uint16_t pal[16] = { 4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778 };
    double cyc = 93.0 * (clock < 1730000 ? pal : per)[pidx & 15], n, k = 1;
    if (!mode) return 44100;
    while ((n = ila_floor(k * cyc * 44100.0 / clock + 0.5)) < 256) k++;
    return n * clock / (k * cyc);
}
static void m58_write(Ctx *x, const VgmEvent *e);

/* ------------------------------------------------------------------ */
/* Namco WSG: speech                                                    */
/* ------------------------------------------------------------------ */
/* Grobda speaks through the 15XX: the CPU rewrites the phase of voices at frequency 0 (register v*8+5) a few thousand
 * times a second, the wave's step chosen as a sample. A run of such writes is taken from the chip as one PCM sample,
 * with the voices it rewrites (Grobda: four at once, the same values) heard together; the same run again (the same
 * writes and the same state of its voices, about as long) is the same sample. As the Game Boy's streamed wave RAM */
#define WSG_RUN_GAP 2205     /* phase writes closer than 50 ms are one run */
#define WSG_RUN_MIN 8        /* writes to a voice that make it one of the run's */
#define WSG_SRATE 22050      /* the runs' samples: the speech is written at about 4.4 kHz */
typedef struct WsgRun { uint32_t t0, t1, e0, e1, key, h; uint8_t mask, lead; } WsgRun;

static uint32_t wsg_hash(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
static void wsg_runs(Ctx *x, int in)
{
    const VgmFile *v = x->v;
    uint8_t R[64], W[256], R0[64], W0[256];
    uint32_t i, last = 0, b0 = 0, be = 0, nb = 0, cap = 0, cnt[8];
    int k;
    free(x->wrun[in]); x->wrun[in] = NULL;              /* a second collect() starts over */
    x->nwrun[in] = x->wcur[in] = x->wrun_on[in] = 0;
    memset(R, 0, sizeof(R)); memset(W, 0, sizeof(W)); memset(cnt, 0, sizeof(cnt));
    for (i = 0; i <= v->nev; i++) {
        const VgmEvent *e = i < v->nev ? &v->ev[i] : NULL;
        int ph = 0, end = !e;
        if (e && (e->kind != VE_WRITE || e->chip != VC_NAMCOWSG || e->inst != in)) continue;
        if (e) ph = e->port == 0 && e->reg < 64 && (e->reg & 7) == 5 &&            /* a phase write to a voice that */
                    !R[(e->reg & 0x38) + 2] && !R[(e->reg & 0x38) + 3] && !R[(e->reg & 0x38) + 4];   /* does not move */
        if (e && ph && nb && e->time - last > WSG_RUN_GAP) end = 1;
        if (e && !ph && nb && e->time - last > WSG_RUN_GAP) end = 1;
        if (end && nb >= WSG_RUN_MIN) {
            uint8_t mask = 0;
            int c;
            for (c = 0; c < 8; c++) if (cnt[c] >= WSG_RUN_MIN) mask |= (uint8_t)(1u << c);
            if (mask) {
                WsgRun *r;
                uint32_t h = 2166136261u, j;
                if (x->nwrun[in] == (int)cap) {
                    WsgRun *nr = (WsgRun *)realloc(x->wrun[in], (cap = cap ? cap * 2 : 16) * sizeof(WsgRun));
                    if (!nr) return;
                    x->wrun[in] = nr;
                }
                r = &x->wrun[in][x->nwrun[in]++];
                r->t0 = b0;
                r->t1 = last + (last - b0) / (nb - 1) + 1;           /* the last write plays out, as long as the others */
                r->mask = mask;
                for (c = 0; !((mask >> c) & 1); c++) ;
                r->lead = (uint8_t)c;
                r->e0 = be;                                           /* its first phase write */
                for (j = be; j < v->nev && v->ev[j].time < r->t1; j++) ;
                r->e1 = j;
                /* what it sounds like: its voices as the run found them (wave, volume, frequency, the wave's steps), then
                 * every write to them and to the wave RAM */
                h = wsg_hash(h, mask);
                for (c = 0; c < 8; c++) if ((mask >> c) & 1) {
                    int q;
                    for (q = 0; q < 5; q++) h = wsg_hash(h, R0[c * 8 + q]);
                    for (q = 0; q < 32; q++) h = wsg_hash(h, W0[(R0[c * 8] & 7) * 32 + q]);
                }
                for (j = r->e0; j < r->e1; j++) {
                    const VgmEvent *f = &v->ev[j];
                    if (f->kind != VE_WRITE || f->chip != VC_NAMCOWSG || f->inst != in) continue;
                    if (f->port == 0 && f->reg < 64 && !((mask >> (f->reg >> 3)) & 1)) continue;
                    h = wsg_hash(wsg_hash(wsg_hash(h, f->port), f->reg), f->val);
                }
                r->h = h;
            }
        }
        if (end) { nb = 0; memset(cnt, 0, sizeof(cnt)); }
        if (!e) break;
        if (ph) {
            if (!nb) { b0 = e->time; be = i; memcpy(R0, R, sizeof(R)); memcpy(W0, W, sizeof(W)); }
            nb++; cnt[e->reg >> 3]++;
            last = e->time;
        }
        if (e->port == 0 && e->reg < 64) R[e->reg] = (uint8_t)e->val;
        else if (e->port == 1 && e->reg < 256) W[e->reg] = (uint8_t)(e->val & 15);
    }
    for (k = 0; k < x->nwrun[in]; k++) {
        WsgRun *r = &x->wrun[in][k];
        int j;
        for (j = 0; j < k; j++) {
            const WsgRun *q = &x->wrun[in][j];
            if (q->key == (uint32_t)j && q->h == r->h && q->mask == r->mask &&
                ila_fabs((double)(q->t1 - q->t0) - (r->t1 - r->t0)) < 0.03 * (r->t1 - r->t0)) break;
        }
        r->key = (uint32_t)j;
    }
}

/* a run's sample: its voices alone, from the chip, with the state the song left before it */
static int16_t *wsg_run_render(const VgmFile *v, int in, uint32_t e0, uint32_t e1, uint32_t mask, uint32_t *len)
{
    ChipCore *c = chip_create(CHIP_NAMCO_WSG, v->clock[VC_NAMCOWSG] ? v->clock[VC_NAMCOWSG] : 24000, WSG_SRATE);
    uint32_t i, t0, t1, frames, done = 0;
    int16_t *st, *mono;
    *len = 0;
    if (!c || e0 >= v->nev || e1 <= e0) { if (c) chip_destroy(c); return NULL; }
    t0 = v->ev[e0].time; t1 = e1 < v->nev ? v->ev[e1].time : v->ev[v->nev - 1].time;
    frames = (uint32_t)((uint64_t)(t1 - t0) * WSG_SRATE / 44100);
    if (frames < 16) { chip_destroy(c); return NULL; }
    st = (int16_t *)malloc((size_t)frames * 4);
    mono = (int16_t *)malloc((size_t)frames * 2);
    if (!st || !mono) { free(st); free(mono); chip_destroy(c); return NULL; }
    chip_set_mute(c, ~mask & 0xFF);
    for (i = 0; i < e1 && i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        if (e->kind != VE_WRITE || e->chip != VC_NAMCOWSG || e->inst != in) continue;
        if (i >= e0) {
            uint32_t at = (uint32_t)((uint64_t)(e->time - t0) * WSG_SRATE / 44100);
            if (at > frames) at = frames;
            if (at > done) { chip_render(c, st + done * 2, at - done); done = at; }
        }
        chip_write(c, e->port, e->reg, e->val);
    }
    if (frames > done) chip_render(c, st + done * 2, frames - done);
    for (i = 0; i < frames; i++) mono[i] = st[i * 2];
    free(st);
    chip_destroy(c);
    *len = frames;
    return mono;
}

static void on_write(Ctx *x, const VgmEvent *e)
{
    int in = e->inst & 1, r = e->reg;
    uint32_t val = e->val & 255;
    switch (e->chip) {
    case VC_YM2612: case VC_YM2203: case VC_YM2608: case VC_YM2610: {
        x->opn[in][e->port & 1][r] = (uint8_t)val;
        if ((e->chip == VC_YM2203 || e->chip == VC_YM2608) && e->port == 0 && r >= 0x2D && r <= 0x2F) {   /* the address alone selects it */
            if (r == 0x2D) x->opn_pre[in] = 0;
            else if (r == 0x2F) x->opn_pre[in] = 2;
            else if (!x->opn_pre[in]) x->opn_pre[in] = 3;
        }
        if (e->chip != VC_YM2612 && e->port == 0 && r < 14) {          /* SSG: channels 7-9 */
            int k;
            if (r == 13) env_restart(x, (VgmChip)e->chip, in, x->opn[in][0], 6, e->time);
            else if (r < 6) mark(x, (VgmChip)e->chip, in, 6 + r / 2, 0);
            else if (r >= 8 && r <= 10) mark(x, (VgmChip)e->chip, in, 6 + r - 8, 0);
            else if (r == 6 || r == 7 || r >= 11) for (k = 6; k < 9; k++) {
                if (x->key[e->chip][in][k]) mark(x, (VgmChip)e->chip, in, k, 0);
                else if (r == 7) mark(x, (VgmChip)e->chip, in, k, 0);
            }
            break;
        }
        if (e->port == 0 && r == 0x28) {
            int c = (int)(val & 7);
            if ((c & 3) == 3) break;
            c = (c & 3) + ((c & 4) ? 3 : 0);
            if (e->chip == VC_YM2203 && c > 2) break;
            /* a key-on rewritten while the operators already sound does nothing on the chip: the note goes on */
            if (val & 0xF0) mark(x, (VgmChip)e->chip, in, c, (val >> 4) & ~x->opn[in][1][0xF0 + c] & 15 ? 1 : 0);
            else {
                int i = chan_index(x, (VgmChip)e->chip, in, c);
                if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = 0; }
            }
            /* slot mask per channel, kept in an unused shadow area (port 1, 0xF0+) */
            x->opn[in][1][0xF0 + c] = (uint8_t)(val >> 4);
        } else if (r >= 0xA0 && r < 0xB8 && (r & 3) != 3) {
            int c = (r & 3) + e->port * 3;
            int i = x->key[e->chip][in][c] - 1;
            if (i >= 0) x->st[i].dirty = 1;
            if (r >= 0xB4 && e->chip != VC_YM2203) {
                mark_pan(x, (VgmChip)e->chip, in, c);
                if (e->chip == VC_YM2612 && c == 5) mark_pan(x, VC_YM2612, in, 6);      /* the DAC plays there */
            }
        } else if (r >= 0x40 && r < 0x50 && (r & 3) != 3) {
            int c = (r & 3) + e->port * 3;
            int i = x->key[e->chip][in][c] - 1;
            if (i >= 0) x->st[i].dirty = 1;
        }
        if (e->chip == VC_YM2610 && e->port == 1 && r == 0x00) {       /* ADPCM-A key on/off */
            int k;
            for (k = 0; k < 6; k++) if ((val >> k) & 1) {
                int i = chan_index(x, VC_YM2610, in, 9 + k);
                if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = (val & 0x80) ? 0 : 1; if (val & 0x80) x->st[i].keyon = -1; }
            }
        }
        if (e->chip == VC_YM2610 && e->port == 1 && r >= 0x08 && r <= 0x0D) {   /* ADPCM-A level */
            int i = x->key[VC_YM2610][in][9 + r - 0x08] - 1;
            if (i >= 0) x->st[i].dirty = 1;
            mark_pan(x, VC_YM2610, in, 9 + r - 0x08);
        }
        if (e->chip == VC_YM2610 && e->port == 0 && (r == 0x1B || r == 0x19 || r == 0x1A)) {   /* ADPCM-B level/rate */
            int i = x->key[VC_YM2610][in][15] - 1;
            if (i >= 0) x->st[i].dirty = 1;
        }
        if (e->chip == VC_YM2610 && e->port == 0 && r == 0x11) mark_pan(x, VC_YM2610, in, 15);
        if (e->chip == VC_YM2608 && e->port == 1 && r <= 0x10) opna_adpcm_write(x, in, r, val);
        if (e->chip == VC_YM2608 && e->port == 0 && r == 0x10 && !(val & 0x80) && (val & 0x3F)) x->opna_rhythm = 1;
        if (e->chip == VC_YM2610 && e->port == 0 && r == 0x10) {       /* ADPCM-B control */
            int i = chan_index(x, VC_YM2610, in, 15);
            if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = (val & 0x80) ? 1 : -1; }
        }
        break;
    }
    case VC_YM2151:
        x->opm[in][r] = (uint8_t)val;
        if (r >= 0x20 && r < 0x28) mark_pan(x, VC_YM2151, in, r & 7);
        if (r == 0x08) {
            int c = (int)(val & 7);
            if (val & 0x78) mark(x, VC_YM2151, in, c, (val >> 3) & ~x->opm_key[in][c] & 15 ? 1 : 0);
            else { int i = chan_index(x, VC_YM2151, in, c); if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = 0; } }
            x->opm_key[in][c] = (uint8_t)((val >> 3) & 15);
        } else if ((r >= 0x28 && r < 0x38) || (r >= 0x60 && r < 0x80)) {
            int i = x->key[VC_YM2151][in][r & 7] - 1;
            if (i >= 0) x->st[i].dirty = 1;
        }
        break;
    case VC_YM3812: case VC_YM3526: {
        const VgmChip oc = (VgmChip)e->chip;
        const int u = OPL_UNIT(oc, in);
        x->opl[u][r] = (uint8_t)val;
        /* OPL3: the second channel of a four-operator pair has no note of its own */
        if (vgm_is_opl3(x->v, oc) && r >= 0xA3 && r <= 0xB5 && (r & 15) >= 3 && (r & 15) <= 5 && (x->opl[u][3] >> ((r & 15) - 3)) & 1) break;
        if (vgm_is_opl3(x->v, oc) && r >= 0xC0 && r <= 0xC8) {
            int k;
            mark_pan(x, oc, in, r - 0xC0);
            for (k = 9; k < 14; k++) mark_pan(x, oc, in, k);
        }
        /* a YM2413 driver shapes its notes with the volume register: follow it while the note sounds (a
         * YM3812's own level writes are not followed: its conversions stay as they are) */
        if (((x->v->opll >> in) & 1) && r >= 0x40 && r < 0x56 && (r & 7) >= 3 && (r & 7) < 6) {
            int i = x->key[oc][in][(r - 0x40) / 8 * 3 + (r & 7) - 3] - 1;
            if (i >= 0) x->st[i].dirty = 1;
        }
        if (r >= 0xB0 && r <= 0xB8) {
            int c = r - 0xB0;
            if (val & 0x20) mark(x, oc, in, c, !(x->opl_key[u][c] & 0x20) ? 1 : 0);
            else { int i = x->key[oc][in][c] - 1; if (i >= 0) x->st[i].dirty = 1; }
            if (c == 6) { int i = x->key[oc][in][9] - 1; if (i >= 0) x->st[i].dirty = 1; }      /* the bass drum's pitch */
            x->opl_key[u][c] = (uint8_t)(val & 0x20);
        } else if (r >= 0xA0 && r <= 0xA8) {
            int i = x->key[oc][in][r - 0xA0] - 1;
            if (i >= 0) x->st[i].dirty = 1;
            if (r == 0xA6) { i = x->key[oc][in][9] - 1; if (i >= 0) x->st[i].dirty = 1; }
        }
        if (r == 0xBD) {                             /* rhythm mode: five drums, channels 10-14 */
            int k;
            for (k = 0; k < 5; k++)
                if ((val & 0x20) && (val & (0x10 >> k)) && !((x->opl_bd[u] & 0x20) && (x->opl_bd[u] & (0x10 >> k))))
                    mark(x, oc, in, 9 + k, 1);
            if (!((val & 0x20) && (val & 0x10))) { int i = x->key[oc][in][9] - 1; if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = 0; } }
            x->opl_bd[u] = (uint8_t)val;
        }
        break;
    }
    case VC_Y8950:
        if (r >= 32) break;
        x->y8950[in][r] = (uint8_t)val;
        if (r == 0x07) {
            int i = chan_index(x, VC_Y8950, in, 9);
            if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = (val & 0x80) && !(val & 1) ? 1 : -1; }
        } else if (r >= 0x10 && r <= 0x12) {
            int i = x->key[VC_Y8950][in][9] - 1;
            if (i >= 0) x->st[i].dirty = 1;
        }
        break;
    case VC_SN76489: {
        if (e->port) { int c; x->sn_gg[in] = (uint8_t)val; for (c = 0; c < 4; c++) mark_pan(x, VC_SN76489, in, c); break; }
        if (val & 0x80) {
            x->sn_latch[in] = (uint8_t)((val >> 5) & 3);
            x->sn_lvol[in] = (val & 0x10) != 0;
        }
        {
            int c = x->sn_latch[in];
            if (x->sn_lvol[in]) x->sn_att[in][c] = (uint8_t)(val & 15);
            else if (c == 3) { x->sn_noise[in] = (uint8_t)(val & 7); mark(x, VC_SN76489, in, 3, 1); break; }
            else if (val & 0x80) x->sn_per[in][c] = (uint16_t)((x->sn_per[in][c] & 0x3F0) | (val & 15));
            else x->sn_per[in][c] = (uint16_t)((x->sn_per[in][c] & 15) | ((val & 63) << 4));
            mark(x, VC_SN76489, in, c, 0);
        }
        break;
    }
    case VC_AY8910:
        if (r < 16) {
            x->ay[in][r] = (uint8_t)val;
            if (r == 13) env_restart(x, VC_AY8910, in, x->ay[in], 0, e->time);
            else if (r < 6) mark(x, VC_AY8910, in, r / 2, 0);
            else if (r >= 8 && r <= 10) mark(x, VC_AY8910, in, r - 8, 0);
            else if (r == 7 || r == 6) { int c; for (c = 0; c < 3; c++) { int i = x->key[VC_AY8910][in][c] - 1; if (i >= 0 || r == 7) mark(x, VC_AY8910, in, c, 0); } }
        }
        break;
    case VC_K051649:
        switch (e->port) {
        case 0: if (r < 0x80) { x->scc_wave[in][r >> 5][r & 31] = (int8_t)val; if ((r >> 5) == 3) x->scc_wave[in][4][r & 31] = (int8_t)val; } break;
        case 1: if (r < 10) { int c = r >> 1;
                    if (r & 1) x->scc_per[in][c] = (uint16_t)((x->scc_per[in][c] & 0xff) | ((val & 15) << 8));
                    else x->scc_per[in][c] = (uint16_t)((x->scc_per[in][c] & 0xf00) | val);
                    mark(x, VC_K051649, in, c, 0); } break;
        case 2: if (r < 5) { x->scc_vol[in][r] = (uint8_t)(val & 15); mark(x, VC_K051649, in, r, 0); } break;
        case 3: { int c; for (c = 0; c < 5; c++) if (((val ^ x->scc_key[in]) >> c) & 1) mark(x, VC_K051649, in, c, (val >> c) & 1); x->scc_key[in] = (uint8_t)val; } break;
        }
        break;
    case VC_NAMCOWSG:
        if (e->port == 0 && r < 64) {
            x->wsg[in][r] = (uint8_t)val;
            if ((r & 7) < 6) mark(x, VC_NAMCOWSG, in, r >> 3, 0);      /* the phase: a run of speech may start */
        } else if (e->port == 1 && r < 256) {
            int c;
            x->wsg_wave[in][r] = (uint8_t)(val & 15);       /* the voices playing that wave change sound */
            for (c = 0; c < 8; c++) if (x->key[VC_NAMCOWSG][in][c] && (x->wsg[in][c * 8] & 7) == (r >> 5)) mark(x, VC_NAMCOWSG, in, c, 0);
        } else if (e->port == 2 && r == 0) {
            int c;
            x->wsg_off[in] = !(val & 1);
            for (c = 0; c < 8; c++) if (x->key[VC_NAMCOWSG][in][c]) mark(x, VC_NAMCOWSG, in, c, 0);
        }
        break;
    case VC_NAMCO52XX:                  /* a command starts a sample (0 does nothing) */
        if (e->port == 0 && r == 0 && (val & 15)) { x->n52_cmd[in] = (uint8_t)(val & 15); mark(x, VC_NAMCO52XX, in, 0, 1); }
        break;
    case VC_NAMCO54XX:                  /* a type starts a sound, or stops */
        if (e->port == 0 && r < 3) {
            x->n54_snd[in][r] = (uint8_t)val;
            if (val) mark(x, VC_NAMCO54XX, in, (int)r, 1);
            else { int i = x->key[VC_NAMCO54XX][in][r] - 1; if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = -1; } }
        }
        break;
    case VC_OKIM6295:
        if (r == 0x0E) x->oki_nmk[in] = (uint8_t)val;
        else if (r == 0x0F) x->oki_base[in] = (val & 0xff) << 18;
        else if (r >= 0x10 && r <= 0x13) x->oki_bank[in][r & 3] = (uint8_t)val;
        if (r == 0) {
            if (x->oki_phrase[in]) {
                int k;
                for (k = 0; k < 4; k++) if ((val >> (4 + k)) & 1) {
                    x->oki_pending[in][k] = x->oki_phrase[in] & 0x7f;
                    x->oki_att[in][k] = (uint8_t)(val & 15);
                    mark(x, VC_OKIM6295, in, k, 1);
                }
                x->oki_phrase[in] = 0;
            } else if (val & 0x80) x->oki_phrase[in] = (uint8_t)val;
            else {
                int k;
                for (k = 0; k < 4; k++) if ((val >> (3 + k)) & 1) {
                    int i = chan_index(x, VC_OKIM6295, in, k);
                    if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = -1; }
                }
            }
        }
        break;
    case VC_SEGAPCM: {
        int c = (r >> 3) & 15;
        uint8_t old = x->spcm_ram[in][r & 0xff];
        x->spcm_ram[in][r & 0xff] = (uint8_t)val;
        if ((r & 0x87) == 0x84 || (r & 0x87) == 0x85) x->spcm_newaddr[in] |= (uint16_t)(1u << c);
        if ((r & 0x87) == 0x86) {
            /* the chip stops a one-shot by itself: a driver restarts it with a new address and
             * "run", without writing "stop" first */
            if (!(val & 1) && ((old & 1) || ((x->spcm_newaddr[in] >> c) & 1))) x->spcm_newaddr[in] &= (uint16_t)~(1u << c), mark(x, VC_SEGAPCM, in, c, 1);
            else if (!(old & 1) && (val & 1)) { int i = x->key[VC_SEGAPCM][in][c] - 1; if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = -1; } }
        } else if ((r & 0x87) == 0x02 || (r & 0x87) == 0x03 || (r & 0x87) == 0x07) {
            int i = x->key[VC_SEGAPCM][in][c] - 1;
            if (i >= 0) x->st[i].dirty = x->st[i].pdirty = 1;
        }
        break;
    }
    case VC_YMF278B: {
        uint8_t old;
        if (e->port != 2) break;                    /* its FM comes as an OPL3 (vgm_opl_view), when converted */
        old = x->opl4[in][r];
        x->opl4[in][r] = (uint8_t)val;
        if (r >= 0x03 && r <= 0x05) x->opl4_addr[in] = ((uint32_t)(x->opl4[in][3] & 0x3F) << 16) | ((uint32_t)x->opl4[in][4] << 8) | x->opl4[in][5];
        else if (r == 0x06) {                       /* the CPU writes the RAM a byte at a time (MoonSound software) */
            uint32_t a = x->opl4_addr[in]++, b = opl4_ram_base(x, in);
            if (a >= b) { uint8_t d = (uint8_t)val; chiprom_write(&x->ram_opl4[in], 0, a - b, &d, 1); }
        } else if (r >= 0x08 && r < 0xF8) {
            int c = (r - 0x08) % 24, g = (r - 0x08) / 24, i = x->key[VC_YMF278B][in][c] - 1;
            if (g == 4) {                           /* key on, damp, pan */
                if ((val & 0x80) && !(old & 0x80)) mark(x, VC_YMF278B, in, c, 1);
                else if (!(val & 0x80) && (old & 0x80) && i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = -1; }
                if (((val ^ old) & 15) && i >= 0) x->st[i].pdirty = 1;
            } else if (i >= 0 && g >= 1 && g <= 3) x->st[i].dirty = 1;    /* pitch, level */
            if (g == 0) {     /* a wave number: the chip loads its header's LFO, envelope rates (the release too) and AM */
                uint32_t wn = val | ((uint32_t)(x->opl4[in][0x20 + c] & 1) << 8), h = 12 * wn, bank = (x->opl4[in][0x02] >> 2) & 7, k;
                if (wn >= 384 && bank) h = 512u * 1024 * bank + (wn - 384) * 12;
                for (k = 0; k < 5; k++) x->opl4[in][0x80 + k * 24 + c] = opl4_rd(x, in, h + 7 + k);
            }
        }
        break;
    }
    case VC_SID:
        if (r < 0x19) {
            uint8_t old = x->sid[in][r];
            uint64_t cy = sid_cycle(x, e);
            if (!x->senv[in]) x->senv[in] = sidenv_new(x->v->clkflag[VC_SID] & 1);
            if (x->senv[in]) {
                if (cy > x->senv_cyc[in]) sidenv_clock(x->senv[in], (uint32_t)(cy - x->senv_cyc[in]));
                if (cy > x->senv_cyc[in]) x->senv_cyc[in] = cy;
                sidenv_write(x->senv[in], r, (int)val);
            }
            if (r < 21 && r % 7 == 4 && !(old & 1) && (val & 1)) x->gate_cyc[in][r / 7] = cy;
            x->sid[in][r] = (uint8_t)val;
            if (r < 21) {
                int c = r / 7;
                if (r % 7 == 4) mark(x, VC_SID, in, c, !(old & 1) && (val & 1));
                else if (r % 7 < 2) mark(x, VC_SID, in, c, 0);
            } else if (r == 0x18 && ((old ^ val) & 15)) { int c; for (c = 0; c < 3; c++) mark(x, VC_SID, in, c, 0); }
        }
        break;
    case VC_GAMEBOY: {
        void *g = gb_at(x, in, e->time);
        int c;
        if (!g || r >= 0x30) break;
        gbapu_write(g, r, (int)val);
        if (r == 0x15 && (val & 0x44)) x->gb51[in] = (uint8_t)val;
        if (r < 0x14) {
            c = r / 5;
            if (r % 5 == 4 && (val & 0x80)) mark(x, VC_GAMEBOY, in, c, 1);
            else if (x->key[VC_GAMEBOY][in][c]) mark(x, VC_GAMEBOY, in, c, 0);
        } else if (r < 0x17) {                      /* NR50, NR51, NR52 */
            for (c = 0; c < 4; c++) if (x->key[VC_GAMEBOY][in][c]) { mark(x, VC_GAMEBOY, in, c, 0); mark_pan(x, VC_GAMEBOY, in, c); }
        } else if (r >= 0x20 && x->key[VC_GAMEBOY][in][2]) mark(x, VC_GAMEBOY, in, 2, 0);
        break;
    }
    case VC_K007232: {
        uint8_t old;
        int k;
        if (r >= 0x20) break;
        old = x->k7[in][r];
        x->k7[in][r] = (uint8_t)val;
        if ((k = ila_k007232_keyon((uint32_t)r, val)) >= 0) {
            int i = chan_index(x, VC_K007232, in, k);
            if (i < 0) break;
            x->k7_on[in][k] = x->ev_i;
            x->k7_start[in][k] = k7_addr(x->k7[in], k);
            x->st[i].dirty = x->st[i].pdirty = 1;
            x->st[i].keyon = 1;
            x->st[i].pg = 64;
        } else if (r < 12 && r % 6 < 2) {
            k = r / 6;
            if (x->key[VC_K007232][in][k] && !k7_keyon_soon(x, in, k, e->time)) mark(x, VC_K007232, in, k, 0);
        } else if (r >= 0x10 && r < 0x14) {
            int i = chan_index(x, VC_K007232, in, (r - 0x10) / 2);
            if (i < 0) break;
            x->st[i].pdirty = 1;
            if (!k7_keyon_soon(x, in, (r - 0x10) / 2, e->time)) x->st[i].dirty = 1;
        } else if (r == 0x0D) {
            for (k = 0; k < 2; k++)         /* a looping voice told to stop looping */
                if (((old & ~val) >> k) & 1) {
                    int i = x->key[VC_K007232][in][k] - 1;
                    if (i >= 0 && x->st[i].on && x->k7_loop[in][k] && !k7_keyon_soon(x, in, k, e->time)) { x->st[i].dirty = 1; x->st[i].keyon = -1; }
                }
        }
        break;
    }
    case VC_NES: {
        void *a = nes_at(x, in, e->time);
        NesVoice d0, d1;
        int c;
        if (!a) break;
        ila_nes_voice(a, r == 0x0B ? 2 : 4, &d0);
        ila_nes_write(a, r, (int)val);
        if (r < 0x0C && (r & 3) >= 2) x->nes_pw[in][r / 4] = 1;
        else if (r == 0x22 || r == 0x23) x->nes_pw[in][5] = 1;
        if (r == 0x0B) {
            /* the triangle: $400B reloads its counters but never restarts the wave, and some drivers (Sunsoft) write it
             * every frame, moving the pitch a semitone at a time: a new note only when it was silent. A sounding
             * triangle that changes pitch is a pitch change of the same note (a new note restarts the wave: a click every
             * frame, heard as noise in Journey to Silius and Gimmick!) */
            mark(x, VC_NES, in, 2, !d0.on);
        } else if (r < 0x10) mark(x, VC_NES, in, r / 4, (r & 3) == 3);  /* the period's high byte: a new note */
        else if (r < 0x14) mark(x, VC_NES, in, 4, 0);
        else if (r == 0x15 || r == 0x17) {
            ila_nes_voice(a, 4, &d1);
            for (c = 0; c < 6; c++) if (x->key[VC_NES][in][c]) mark(x, VC_NES, in, c, 0);
            if (r == 0x15 && (val & 0x10) && !d0.vol && d1.vol) mark(x, VC_NES, in, 4, 1);   /* the DMC starts a sample */
        } else if (r >= 0x20 && x->v->clkflag[VC_NES] & 1) mark(x, VC_NES, in, 5, 0);
        break;
    }
    case VC_HUC6280: {
        /* port 0x10 + n: a DAC stream's write to voice n */
        int c = e->port >= 0x10 ? e->port - 0x10 : x->hu_sel[in], k = r & 15;
        uint8_t old;
        if (k == 0) { x->hu_sel[in] = (uint8_t)(val & 7); break; }
        if (k == 1) { x->hu_mbal[in] = (uint8_t)val; for (c = 0; c < 14; c++) mark_pan(x, VC_HUC6280, in, c); for (c = 0; c < 6; c++) hu_mark_level(x, in, c, e->time); break; }
        if (k == 8 || k == 9) {
            if (k == 9 && (((val & 0x80) && !(x->hu_lfo_c[in] & 0x80)) || ((val & 3) && !(x->hu_lfo_c[in] & 3)))) x->hu_lfo_t0[in] = e->time;
            if (k == 8) x->hu_lfo_f[in] = (uint8_t)val; else x->hu_lfo_c[in] = (uint8_t)val;
            if (hu_lfo_on(x, in)) x->env_used = 1;
            if (x->key[VC_HUC6280][in][0]) mark(x, VC_HUC6280, in, 0, 0);
            if (x->key[VC_HUC6280][in][1]) mark(x, VC_HUC6280, in, 1, 0);
            break;
        }
        if (c >= 6 || k > 7) break;
        switch (k) {
        case 2: case 3:
            x->hu_freq[in][c] = (uint16_t)(k == 2 ? (x->hu_freq[in][c] & 0xF00) | val : (x->hu_freq[in][c] & 0xFF) | ((val & 15) << 8));
            mark(x, VC_HUC6280, in, c, 0);
            break;
        case 4:
            old = x->hu_ctl[in][c];
            if ((old & 0x40) && !(val & 0x40)) x->hu_idx[in][c] = 0;
            x->hu_ctl[in][c] = (uint8_t)val;
            /* DDA: switched on again (a new sound), switched off, or a new volume while one sounds */
            if ((x->hu_run[in][c].on || x->hu_run[in][c].quiet) && ((!(old & 0x80) && (val & 0x80)) || (val & 0xC0) != 0xC0)) {
                dda_end(x, in, c);
                x->hu_run[in][c].quiet = 0;
            } else if (x->hu_run[in][c].on && (val & 31) != (old & 31)) hu_mark_level(x, in, c, e->time);
            if (!(val & 0x40) || x->key[VC_HUC6280][in][c]) mark(x, VC_HUC6280, in, c, !(old & 0x80) && (val & 0x80));
            if (c >= 4 && (x->hu_noise[in][c] & 0x80)) mark(x, VC_HUC6280, in, 8 + c, !(old & 0x80) && (val & 0x80));
            break;
        case 5:
            x->hu_bal[in][c] = (uint8_t)val;
            mark_pan(x, VC_HUC6280, in, c); mark_pan(x, VC_HUC6280, in, 6 + c);
            if (c >= 4) mark_pan(x, VC_HUC6280, in, 8 + c);
            hu_mark_level(x, in, c, e->time);
            break;
        case 6:
            if (x->hu_ctl[in][c] & 0x40) { dda_write(x, in, c, (uint8_t)(val & 31), e->time); break; }
            x->hu_wave[in][c][x->hu_idx[in][c] & 31] = (uint8_t)(val & 31);
            if (!(x->hu_ctl[in][c] & 0x80)) x->hu_idx[in][c] = (uint8_t)((x->hu_idx[in][c] + 1) & 31);
            if (x->key[VC_HUC6280][in][c]) mark(x, VC_HUC6280, in, c, 0);
            break;
        case 7:
            old = x->hu_noise[in][c];
            x->hu_noise[in][c] = (uint8_t)val;
            if (c < 4) break;
            if (x->key[VC_HUC6280][in][c]) mark(x, VC_HUC6280, in, c, 0);
            if ((val & 0x80) || x->key[VC_HUC6280][in][8 + c]) mark(x, VC_HUC6280, in, 8 + c, (val & 0x80) && !(old & 0x80));
            break;
        }
        break;
    }
    case VC_QSOUND:
        if (r < 0x80) {
            int c = r >> 3;
            if ((r & 7) == 0) x->qs_bank[(c + 1) & 15] = (uint16_t)e->val;
            x->qs_reg[r] = (uint16_t)e->val;
            if ((r & 7) == 1) mark(x, VC_QSOUND, 0, c, 1);                 /* new start address */
            else if ((r & 7) == 2) { int i = x->key[VC_QSOUND][0][c] - 1; if (i >= 0) x->st[i].dirty = 1; }
            else if ((r & 7) == 6) {
                int i = x->key[VC_QSOUND][0][c] - 1;
                if (i >= 0) { x->st[i].dirty = 1; if (!e->val) x->st[i].keyon = -1; }
            }
        } else if (r < 0x100) { x->qs_reg[r] = (uint16_t)e->val; if (r < 0x90) mark_pan(x, VC_QSOUND, 0, r & 15); }
        break;
    case VC_OKIM6258: m58_write(x, e); break;
    case VC_C140: {
        const int c219 = x->v->c140_type == 2;
        uint32_t a = r & 0x1ff;
        if (c219 && a >= 0x1f8 && (a & 1)) a &= ~8u;
        x->c140[in][a] = (uint8_t)e->val;
        if (a < (c219 ? 0x100u : 0x180u)) {
            int c = (int)(a >> 4), k = (int)(a & 15), i = x->key[VC_C140][in][c] - 1;
            if (k == 5) {
                if (e->val & 0x80) mark(x, VC_C140, in, c, 1);
                else if (i >= 0) { x->st[i].dirty = 1; x->st[i].keyon = -1; }
            } else if (k < 4 && i >= 0) { x->st[i].dirty = 1; if (k < 2) mark_pan(x, VC_C140, in, c); }
        }
        break;
    }
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* channel evaluation                                                   */
/* ------------------------------------------------------------------ */
static const uint8_t carriers[8] = { 0x8, 0x8, 0x8, 0x8, 0xA, 0xE, 0xE, 0xF };   /* bit n = op n+1 */
static const int slot2op[4] = { 0, 2, 1, 3 };

static int tl_to_vol(int tl, double db_per_step)
{
    double v = 64.0 * ila_exp2(-((tl > 0 ? tl : 0) * db_per_step) / 6.0206);
    return v < 0 ? 0 : v > 64 ? 64 : (int)(v + 0.5);
}

/* normalise the loudest carrier to TL 0, return the volume it had. clip: a YM2612, whose channel output
 * saturates at what one operator gives: carriers that sound together are normalised to the loudest level
 * their sum keeps clean (a channel the music itself drives louder stays as it is, saturated as on the chip) */
static int fm_norm(FmPatch *f, int clip, int top)
{
    int k, mn = 127, h = 0;
    uint8_t cm = carriers[f->alg & 7];
    for (k = 0; k < 4; k++) if ((cm >> k) & 1 && f->op[k].tl < mn) mn = f->op[k].tl;
    if (clip) {
        double sum = 0;
        for (k = 0; k < 4; k++) if ((cm >> k) & 1) sum += ila_exp2(-(f->op[k].tl - mn) * 0.75 / 6.0206);
        while (sum > 1.001) { sum *= ila_exp2(-0.75 / 6.0206); h++; }
        if (h > mn) h = mn;
    }
    for (k = 0; k < 4; k++) if ((cm >> k) & 1) f->op[k].tl = (uint8_t)(f->op[k].tl - mn + h);
    return tl_to_vol(mn - h - top, 0.75);
}

typedef struct { int audible; double hz; int vol; int blk; ChipPatch p; uint32_t end_delay; int lvl0, dly; } Eval;   /* blk: OPN/OPL block + 1 */   /* end_delay: SID, the release starts this many samples after the gate-off */

/* a volume step worth a row: 3/64, or an eighth of the level (quiet steps are large in dB) */
static int vol_moved(int a, int b) { int d = a > b ? a - b : b - a; return d >= 3 || (d && d * 8 >= b); }

/* the levels of the AY core, which also plays the instrument (not 3 dB a step), and of the SSG inside the Yamaha chips */
static const uint8_t ay_curve[16] = { 0, 3, 4, 6, 9, 13, 18, 29, 34, 55, 77, 98, 130, 166, 208, 255 };
static const uint16_t ssg_curve[16] = { 0, 141, 222, 306, 441, 585, 836, 1112, 1595, 2146, 3081, 4135, 6006, 8155, 11976, 16382 };

/* a YM2149 (header type 0x10 and up: Atari ST, MSX2+...) has its own curve, lower in the middle: as emu2149 and libvgm.
 * The instrument is still rendered on the AY curve (psg_vol's p) */
static const uint8_t ym_curve[16] = { 0, 1, 2, 3, 5, 7, 11, 15, 22, 31, 45, 63, 90, 127, 180, 255 };
static int g_ym2149;
static double psg_level(VgmChip chip, int v)
{
    return chip == VC_AY8910 ? (g_ym2149 ? ym_curve[v] : ay_curve[v]) / 255.0 : ssg_curve[v] / 16382.0;
}

/* level 0..1 of the hardware envelope dt samples after its restart. A shape that repeats
 * faster than a row is heard as a buzz: its mean level stands for it */
static double env_amp(VgmChip chip, const uint8_t *R, uint32_t clock, uint32_t dt)
{
    uint32_t ep = R[11] | (R[12] << 8), n;
    int shape = R[13] & 15, cont = shape & 8, att = (shape & 4) != 0, alt = (shape & 2) != 0, hold = shape & 1;
    int cycle, pos, up;
    if (!ep) ep = 1;
    if (cont && !hold && 256.0 * ep / clock < 0.02) return chip == VC_AY8910 ? 0.27 : 0.23;
    n = (uint32_t)((double)dt * clock / (16.0 * ep * 44100.0));
    cycle = (int)(n >> 4); pos = (int)(n & 15);
    if (cycle && !cont) return 0;
    if (cycle && hold) return psg_level(chip, (att ^ alt) ? 15 : 0);
    up = att ^ (alt && (cycle & 1));
    return psg_level(chip, up ? pos : 15 - pos);
}

/* The note volume of chip volume v, and the volume *pv the instrument is rendered at. The music often stays in the
 * low volumes, which of 64 steps would leave a handful: the instrument takes the level of the highest one
 * the song uses, and the notes have all the steps for the rest */
static double psg_vol(const Ctx *x, VgmChip chip, int v, uint8_t *pv)
{
    /* the chip's voice against the instrument, both at volume 15 (measured: host/tests/vgm_test.c checks them) */
    const double k = chip == VC_YM2610 ? 0.462 : chip == VC_YM2608 ? 0.933 : chip == VC_YM2203 ? 0.966 : 1.0;
    const double top = k * psg_level(chip, x->psg_top[chip]);
    int p = 1;
    while (p < 15 && ay_curve[p] / 255.0 < top * 0.98) p++;
    *pv = (uint8_t)p;
    v = v < 0 ? 0 : v > 15 ? 15 : v;
    return 64.0 * k * psg_level(chip, v) * 255.0 / ay_curve[p];
}

static void ay_eval(const Ctx *x, VgmChip chip, const uint8_t *R, int c, uint32_t clock, Eval *ev, uint32_t dt)
{
    int per = ((R[c * 2 + 1] & 15) << 8) | R[c * 2], vreg = R[8 + c];
    int tone = !((R[7] >> c) & 1), noise = !((R[7] >> (3 + c)) & 1);
    int vol = (vreg & 0x10) ? 15 : (vreg & 15);
    double l;
    /* noise through a tone too high to hear (period 0 or 1): the chip gives the noise at half its level. Drivers leave
     * the tone on like this for their drums */
    int half = tone && noise && per <= 1;
    if (half) tone = 0;
    chippatch_default(&ev->p, CHIP_AY8910);
    ev->audible = vol > 0 && (tone || noise) && (!tone || per > 0);
    l = psg_vol(x, chip, vol, &ev->p.volume);
    if (vreg & 0x10) l *= env_amp(chip, R, clock, dt);
    ev->vol = (int)(l + 0.5);
    if (ev->vol > 64) ev->vol = 64;
    if (vol && !(vreg & 0x10) && !ev->vol) ev->vol = 1;
    if (half && ev->vol) ev->vol = (ev->vol + 1) / 2;
    ev->hz = tone && per ? clock / (16.0 * per) : 0;
    ev->p.u.psg.tone = (uint8_t)tone; ev->p.u.psg.noise = (uint8_t)noise;
    ev->p.u.psg.noise_period = noise ? (uint8_t)(R[6] & 31) : 0;
}

/* ------------------------------------------------------------------ */
/* SID: a note's instrument is what the music player does with the voice from the gate-on, frame by
 * frame (waveforms, pitch steps, pulse width, filter): read ahead in the log                         */
/* ------------------------------------------------------------------ */
/* the play routine's call period (44.1 kHz samples): the most common distance between the starts of
 * bursts of writes */
static double sid_call_period(const VgmFile *v)
{
    static uint32_t hist[4002];
    uint32_t i, last = 0, bstart = 0, best = 882, bn = 0;
    int nb = 0, seen = 0;
    memset(hist, 0, sizeof hist);
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        if (e->kind != VE_WRITE || e->chip != VC_SID) continue;
        if (!seen || e->time - last >= 60) {
            if (nb && e->time - bstart < 4000) hist[e->time - bstart]++;
            bstart = e->time; nb++;
        }
        last = e->time; seen = 1;
    }
    for (i = 60; i < 4000; i++) { uint32_t h = hist[i - 1] + hist[i] + hist[i + 1]; if (h > bn) { bn = h; best = i; } }
    if (bn < 8) return 882;
    {   /* the mean distance around the peak, for the fraction */
        double sw = 0, sn = 0;
        for (i = best - 1; i <= best + 1; i++) { sw += (double)i * hist[i]; sn += hist[i]; }
        return sn > 0 ? sw / sn : best;
    }
}

/* how long the envelope of voice c stays at 0 after its gate-on (256 cycles; a hard restart's "ADSR
 * delay": the rate counter has to go round its 15 bits first): the envelopes run on from now */
static int sid_env_wait(Ctx *x, int in, int c, int release)
{
    const VgmFile *v = x->v;
    void *e;
    uint64_t cy, g = release ? x->senv_cyc[in] : x->gate_cyc[in][c], stop = g + 40000;
    uint32_t j = x->ev_i;
    int d = 0, l0;
    if (!x->senv[in]) return 0;
    l0 = sidenv_level(x->senv[in], c);
    if (release ? l0 == 0 : l0 >= 255) return 0;
    e = sidenv_copy(x->senv[in]);
    if (!e) return 0;
    cy = x->senv_cyc[in];
    while (cy < stop) {
        uint64_t next = cy + 64;
        while (j < v->nev && (v->ev[j].kind != VE_WRITE || v->ev[j].chip != VC_SID || (v->ev[j].inst & 1) != in || (v->ev[j].flags & VEF_MUTED))) j++;
        if (j < v->nev && sid_cycle(x, &v->ev[j]) < next) {
            uint64_t wc = sid_cycle(x, &v->ev[j]);
            if (wc > cy) { sidenv_clock(e, (uint32_t)(wc - cy)); cy = wc; }
            if (v->ev[j].reg == (uint16_t)(c * 7 + 4) && ((v->ev[j].val & 1) != !release)) break;   /* the gate moved again first */
            sidenv_write(e, v->ev[j].reg, (int)v->ev[j].val);
            j++;
            continue;
        }
        sidenv_clock(e, (uint32_t)(next - cy));
        cy = next;
        if (release ? sidenv_level(e, c) < l0 : sidenv_level(e, c) > l0) { d = (int)((cy - g) / 256); break; }
    }
    sidenv_free(e);
    return d > 255 ? 255 : d;
}

/* the SID's release from full level to silence, ms (its decay/release rates; the exponential
 * counter makes the tail longer than the datasheet's times: measured on reSID) */
static const uint16_t sid_rel_ms[16] = { 6, 24, 48, 72, 114, 168, 204, 240, 300, 750, 1500, 2400, 3000, 3000, 3000, 3000 };

#define SIDP_PWF 250                /* frames the pulse width and cutoff are followed for (5 s) */

static int semis_of(int f, int f0) { return f > 0 && f0 > 0 ? (int)ila_floor(12.0 * ila_log2((double)f / f0) + 0.5) : 0; }

/* the program of voice c of SID 'in', keyed on now; *p becomes its patch, the return the frequency of
 * the first frame */
static int sid_program(Ctx *x, int in, int c, ChipPatch *p)
{
    const VgmFile *v = x->v;
    static uint16_t pw[SIDP_PWF], cut[SIDP_PWF];
    uint8_t L[32];
    SidPatch *s;
    uint32_t j = x->ev_i;
    int k, n = 0, nfr = 0, f0 = 0, fmod = 0, fcar = 0, pulse = 0, noise = 0, q = x->opt->quality;
    int off[SIDP_FRAMES], fr[SIDP_FRAMES], ref = -1, rel = -1, rc = 0;
    uint8_t ctrl[SIDP_FRAMES], L0[32];
    memcpy(L, x->sid[in], 32);
    chippatch_default(p, CHIP_SID);
    s = &p->u.sid;
    for (k = 0; k < SIDP_PWF; k++) {
        uint32_t tk = x->now + (uint32_t)((k + 0.5) * x->sid_per);
        const uint8_t *V = L + c * 7;
        int f;
        while (j < v->nev && v->ev[j].time <= tk) {
            const VgmEvent *e = &v->ev[j++];
            if (e->kind == VE_WRITE && e->chip == VC_SID && (e->inst & 1) == in && !(e->flags & VEF_MUTED) && e->reg < 0x19) L[e->reg] = (uint8_t)e->val;
        }
        if (k && !(V[4] & 1)) { rel = V[6] & 15; rc = V[4] | 1; break; }   /* the gate went off: the held part is over */
        f = V[0] | V[1] << 8;
        if (!k) memcpy(L0, L, 32);
        if (k < SIDP_FRAMES) {
            ctrl[k] = V[4] & 0xFE;
            fr[k] = f;
            /* the note's pitch: the first frame the oscillator sounds in (a hard restart's first frame,
             * with the test bit, often still has the last note's frequency) */
            if (ref < 0 && (V[4] & 0xF0) && !(V[4] & 8) && f) { ref = k; f0 = f; }
            if ((V[4] & 6) && !fcar) { const uint8_t *M = L + ((c + 2) % 3) * 7; fmod = M[0] | M[1] << 8; fcar = f; }
            if (V[4] & 0x40) pulse = 1;
            if (V[4] & 0x80) noise = 1;
            n = k + 1;
        }
        pw[k] = (uint16_t)(V[2] | (V[3] & 15) << 8);
        cut[k] = (uint16_t)((L[0x15] & 7) | L[0x16] << 3);
        nfr = k + 1;
    }
    if (ref < 0) { ref = 0; f0 = n ? fr[0] : 0; }
    for (k = 0; k < n; k++) {
        off[k] = k < ref ? 0 : semis_of(fr[k], f0);
        if (off[k] > 96) off[k] = 96;
        if (off[k] < -96) off[k] = -96;
    }
    s->ad = L0[c * 7 + 5]; s->sr = L0[c * 7 + 6];
    if (rel >= 0) s->sr = (uint8_t)((s->sr & 0xF0) | rel);       /* the release the player set for the gate-off */
    x->sid_dly = sid_env_wait(x, in, c, 0);
    s->delay = (uint8_t)(x->sid_dly >= 232 ? 240 : (x->sid_dly + 8) & ~15);      /* to 4096 cycles: where in its program the sample starts */
    s->rctrl = (uint8_t)rc;
    s->frame_cyc = (uint16_t)(x->sid_per * (v->clock[VC_SID] ? v->clock[VC_SID] : 985248) / 44100.0 + 0.5);
    /* a pitch that moves and then stays somewhere else is a new note (legato) or a slide, not part of the
     * sound: the pitch moves of the song follow it. Sweeps without noise are slides too. */
    {
        int st = n - 1, mono = 1;
        while (st > 0 && off[st - 1] == off[n - 1]) st--;
        if (n >= 3 && n - st >= 3 && off[n - 1]) for (k = st; k < n; k++) off[k] = 0;
        {   /* one way only (steps of 0 allowed): a slide, not the instrument's */
            int dir = 0;
            for (k = 1; k < n; k++) {
                int d = off[k] - off[k - 1];
                if (!d) continue;
                if (!dir) dir = d > 0 ? 1 : -1;
                else if ((d > 0 ? 1 : -1) != dir) mono = 0;
            }
            if (n >= 6 && mono && dir && !noise) for (k = 0; k < n; k++) off[k] = 0;
        }
    }
    s->n = (uint8_t)n;
    s->loop = 0xff;
    if (n == SIDP_FRAMES) {         /* still moving at the window's end: a cycle repeats from 'loop' */
        int P, ok = 0;
        for (P = 1; P <= 8 && !ok; P++) {
            ok = 1;
            for (k = n - 2 * P; k < n; k++) if (ctrl[k] != ctrl[k - P] || off[k] != off[k - P]) { ok = 0; break; }
            if (ok && P > 1) s->loop = (uint8_t)(n - P);
        }
    }
    if (s->loop == 0xff)            /* frames that stay as they are: the last one holds them */
        while (n > 1 && ctrl[n - 1] == ctrl[n - 2] && off[n - 1] == off[n - 2]) n--;
    s->n = (uint8_t)n;
    memcpy(s->ctrl, ctrl, (size_t)n);
    for (k = 0; k < n; k++) s->arp[k] = (int8_t)off[k];
    /* the pulse width: fixed, or a sweep with its step and where it turns */
    if (pulse) {
        static const uint16_t qm[3] = { 0xFF0, 0xFC0, 0xF80 };
        int d0 = 0, turn = 0, wrap = 0, lo = pw[0], hi = pw[0], steps[16], ns = 0, stopped = 0;
        for (k = 1; k < nfr; k++) {
            int d = pw[k] - pw[k - 1];
            if (pw[k] < lo) lo = pw[k];
            if (pw[k] > hi) hi = pw[k];
            if (!d) continue;
            if (d > 2048 || d < -2048) { wrap = 1; continue; }
            if (!d0) d0 = d;
            else if ((d > 0) != (d0 > 0)) turn = 1;
            if (ns < 16) steps[ns++] = d < 0 ? -d : d;
        }
        if (nfr >= 4 && pw[nfr - 1] == pw[nfr - 2] && pw[nfr - 2] == pw[nfr - 3] && d0) stopped = 1;
        s->pw = (uint16_t)(pw[0] & qm[q > 2 ? 2 : q]);
        {
            /* what a pulse width does to the sound goes with its distance from the edge, not from
             * the middle: a step of 4, 8, 16 % of that distance by quality */
            static const double gr[3] = { 0.04, 0.08, 0.16 };
            int w = pw[0] & 4095, e = w < 2048 ? w : 4096 - w;
            if (e > 16) {
                double l = ila_log2((double)e) / ila_log2(1.0 + gr[q > 2 ? 2 : q]);
                e = (int)(ila_exp2(ila_floor(l + 0.5) * ila_log2(1.0 + gr[q > 2 ? 2 : q])) + 0.5);
                if (e > 2048) e = 2048;
                s->pw = (uint16_t)(w < 2048 ? e : 4096 - e);
            }
        }
        if (d0) {
            /* a sweep that runs on across the notes starts each one somewhere else: where it starts
             * matters less than how it moves */
            static const uint16_t qs[3] = { 0xF80, 0xF00, 0xE00 };
            int a, b, m;
            s->pw = (uint16_t)(pw[0] & qs[q > 2 ? 2 : q]);
            for (a = 1; a < ns; a++) for (b = a; b > 0 && steps[b - 1] > steps[b]; b--) { m = steps[b]; steps[b] = steps[b - 1]; steps[b - 1] = m; }
            m = steps[ns / 2];
            s->pw_step = (int16_t)(d0 > 0 ? m : -m);
            if (wrap) { s->pw_mode = 2; }
            else if (turn) { s->pw_mode = 1; s->pw_lo = (uint16_t)(lo & qm[2]); s->pw_hi = (uint16_t)(hi & qm[2]); }
            else if (stopped) { s->pw_mode = 3; s->pw_lo = (uint16_t)(lo & qm[2]); s->pw_hi = (uint16_t)(hi & qm[2]); }
            else { s->pw_mode = 1; s->pw_lo = d0 > 0 ? s->pw : 0x080; s->pw_hi = d0 > 0 ? 0xF80 : s->pw; }
        }
    } else s->pw = 0;
    /* the filter, when it takes this voice */
    if ((L0[0x17] >> c) & 1) {
        /* one filter for the whole chip, often swept on its own across the notes: a note gets where the
         * cutoff is at its start and which way it goes (to 1 step in 64, 32, 16 by quality) */
        static const uint16_t cm[3] = { 0x7E0, 0x7C0, 0x780 };
        int d = nfr > 1 ? (int)ila_floor(((double)cut[nfr - 1] - cut[0]) / (nfr - 1) + 0.5) : 0, a = d < 0 ? -d : d, st = 0;
        s->filt = (uint8_t)(1 | (L0[0x18] & 0x70));
        s->res = (uint8_t)(L0[0x17] >> 4);
        s->cutoff = (uint16_t)(cut[0] & cm[q > 2 ? 2 : q]);
        if (q < 2 && a) { st = 1; while (st * 2 <= a) st *= 2; }     /* a power of two */
        s->cut_step = (int16_t)(d < 0 ? -st : st);
    }
    if (fcar && fmod) { int m = semis_of(fmod, fcar); s->mod_semi = (int8_t)(m < -48 ? -48 : m > 48 ? 48 : m); }
    return f0;
}

/* two SID programs are the same instrument when one is the start of the other (a shorter note: it
 * ended before the program did) */
static int sid_same(SidPatch *a, const SidPatch *b)
{
    int m = a->n < b->n ? a->n : b->n;
    SidPatch x = *a, y = *b;
    if (memcmp(x.ctrl, y.ctrl, (size_t)m) || memcmp(x.arp, y.arp, (size_t)m)) return 0;
    if (a->n != b->n) { if ((a->n < b->n ? a->loop : b->loop) != 0xff) return 0; }
    else if (a->loop != b->loop) return 0;
    memset(x.ctrl, 0, sizeof x.ctrl); memset(y.ctrl, 0, sizeof y.ctrl);
    memset(x.arp, 0, sizeof x.arp); memset(y.arp, 0, sizeof y.arp);
    x.n = y.n = 0; x.loop = y.loop = 0;
    if (memcmp(&x, &y, sizeof x)) return 0;
    if (b->n > a->n) *a = *b;                       /* the longer one is kept */
    return 1;
}

static int eval_channel(Ctx *x, int ci, Eval *ev)
{
    const V2SChannel *ch = &x->info[ci];
    const VgmFile *v = x->v;
    int in = ch->inst, c = ch->ch, k;
    uint32_t clock = v->clock[ch->chip];
    memset(ev, 0, sizeof(*ev));
    if ((ch->chip == VC_YM2203 || ch->chip == VC_YM2608 || ch->chip == VC_YM2610) && c >= 6) {
        /* SSG: an AY whose tone is clock / (32 * period) on the YM2203, / (64 * period) on the
         * YM2610 (measured on the player) */
        uint32_t ssg = x->opn_pre[in] == 3 ? 2 : x->opn_pre[in] == 2 ? 4 : 1;
        uint32_t ay = ch->chip == VC_YM2203 ? clock / 2 * ssg : clock / 4;
        {
            uint32_t t0 = x->env_t0[ch->chip == VC_YM2203 ? 1 : 2][in];
            ay_eval(x, ch->chip, x->opn[in][0], c - 6, ay, ev, x->now > t0 ? x->now - t0 : 0);
        }
        ev->p.clock = ay;
        return 1;
    }
    switch (ch->chip) {
    case VC_YM2612: case VC_YM2203: case VC_YM2608: case VC_YM2610: {
        int port = c / 3, cc = c % 3;
        const uint8_t *R = x->opn[in][port];
        int fnum = ((R[0xA4 + cc] & 7) << 8) | R[0xA0 + cc], block = (R[0xA4 + cc] >> 3) & 7;
        double rate;
        FmPatch *f;
        /* a faster prescaler is the same as a faster chip, for pitch and envelopes alike */
        if (ch->chip == VC_YM2203 && x->opn_pre[in]) clock *= 6u / x->opn_pre[in];
        rate = clock / (ch->chip == VC_YM2203 ? 72.0 : 144.0);
        ChipType t = ch->chip == VC_YM2612 || ch->chip == VC_YM2608 ? CHIP_YM2612 : ch->chip == VC_YM2203 ? CHIP_YM2203 : CHIP_YM2610;
        ev->audible = x->opn[in][1][0xF0 + c] != 0;
        ev->hz = fnum * rate * (double)(1 << block) / 2097152.0;
        ev->blk = block + 1;
        chippatch_default(&ev->p, t);
        f = &ev->p.u.fm;
        f->alg = R[0xB0 + cc] & 7; f->fb = (R[0xB0 + cc] >> 3) & 7;
        f->ams = (R[0xB4 + cc] >> 4) & 3; f->pms = R[0xB4 + cc] & 7;
        f->lfo = (x->opn[in][0][0x22] & 8) ? (uint8_t)((x->opn[in][0][0x22] & 7) + 1) : 0;
        for (k = 0; k < 4; k++) {
            int o = cc + k * 4;
            FmOp *op = &f->op[slot2op[k]];
            op->dt = (R[0x30 + o] >> 4) & 7; op->mul = R[0x30 + o] & 15;
            op->tl = R[0x40 + o] & 127;
            op->ks = R[0x50 + o] >> 6; op->ar = R[0x50 + o] & 31;
            op->am = R[0x60 + o] >> 7; op->dr = R[0x60 + o] & 31;
            op->sr = R[0x70 + o] & 31;
            op->sl = R[0x80 + o] >> 4; op->rr = R[0x80 + o] & 15;
            op->ssg = R[0x90 + o] & 15; op->dt2 = 0;
        }
        /* channel 3 special mode: operators 1-3 have frequencies of their own (A8-AE,
         * the channel's A2/A6 is operator 4's): their ratios become part of the multiple */
        if (c == 2 && (x->opn[in][0][0x27] & 0xC0) == 0x40) {
            static const int lo[3] = { 0xA9, 0xA8, 0xAA };      /* register slots +0, +4, +8 */
            const uint8_t *G = x->opn[in][0];
            double f4 = (double)((((G[0xA6] & 7) << 8) | G[0xA2]) << ((G[0xA6] >> 3) & 7));
            for (k = 0; k < 3 && f4 > 0; k++) {
                double fk = (double)((((G[lo[k] + 4] & 7) << 8) | G[lo[k]]) << ((G[lo[k] + 4] >> 3) & 7));
                FmOp *op = &f->op[slot2op[k]];
                double m = (op->mul ? op->mul : 0.5) * fk / f4;
                op->mul = (uint8_t)(m < 0.75 ? 0 : m > 15 ? 15 : (int)(m + 0.5));
            }
        }
        ev->vol = fm_norm(f, t == CHIP_YM2612, x->fm_top[ch->chip]);
        if (t == CHIP_YM2203) f->lfo = f->ams = f->pms = 0;
        break;
    }
    case VC_YM2151: {
        const uint8_t *R = x->opm[in];
        int kc = R[0x28 + c], oct = (kc >> 4) & 7, code = kc & 15, idx = code - code / 4;
        double n = oct * 12 + idx + (R[0x30 + c] >> 2) / 64.0;
        FmPatch *f;
        ev->audible = x->opm_key[in][c] != 0;
        ev->hz = 440.0 * ila_exp2((n - 56.0) / 12.0) * (clock / 3579545.0);
        chippatch_default(&ev->p, CHIP_YM2151);
        f = &ev->p.u.fm;
        f->alg = R[0x20 + c] & 7; f->fb = (R[0x20 + c] >> 3) & 7;
        f->pms = (R[0x38 + c] >> 4) & 7; f->ams = R[0x38 + c] & 3;
        f->lfo = R[0x18];
        for (k = 0; k < 4; k++) {
            int o = c + k * 8;
            FmOp *op = &f->op[slot2op[k]];
            op->dt = (R[0x40 + o] >> 4) & 7; op->mul = R[0x40 + o] & 15;
            op->tl = R[0x60 + o] & 127;
            op->ks = R[0x80 + o] >> 6; op->ar = R[0x80 + o] & 31;
            op->am = R[0xA0 + o] >> 7; op->dr = R[0xA0 + o] & 31;
            op->dt2 = R[0xC0 + o] >> 6; op->sr = R[0xC0 + o] & 31;
            op->sl = R[0xE0 + o] >> 4; op->rr = R[0xE0 + o] & 15;
            op->ssg = 0;
        }
        ev->vol = fm_norm(f, 0, x->fm_top[ch->chip]);
        break;
    }
    case VC_YM3812: case VC_YM3526: {
        static const int opoff[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
        const uint8_t *R = x->opl[OPL_UNIT(ch->chip, in)];
        int bd = c == 9, fnum, block;                       /* the bass drum: channel 7, keyed by the rhythm register */
        OplPatch *o;
        if (bd) c = 6;
        fnum = ((R[0xB0 + c] & 3) << 8) | R[0xA0 + c]; block = (R[0xB0 + c] >> 2) & 7;
        ev->audible = bd ? (R[0xBD] & 0x30) == 0x30 : (R[0xB0 + c] & 0x20) != 0;
        if (vgm_is_opl3(x->v, ch->chip) && c >= 3 && c < 6 && ((R[3] >> (c - 3)) & 1)) ev->audible = 0;
        ev->hz = fnum * (clock / 72.0) / (double)(1 << (20 - block));
        ev->blk = block + 1;
        chippatch_default(&ev->p, CHIP_YM3812);
        o = &ev->p.u.opl;
        o->con = R[0xC0 + c] & 1; o->fb = (R[0xC0 + c] >> 1) & 7;
        if (vgm_is_opl3(x->v, ch->chip) && !bd && c < 3 && ((R[3] >> c) & 1)) { o->four = 1; o->con2 = R[0xC0 + c + 3] & 1; }
        for (k = 0; k < (o->four ? 4 : 2); k++) {
            int s = opoff[c + (k & 2 ? 3 : 0)] + (k & 1) * 3;
            OplOp *op = &o->op[k];
            op->am = R[0x20 + s] >> 7; op->vib = (R[0x20 + s] >> 6) & 1; op->egt = (R[0x20 + s] >> 5) & 1;
            op->ksr = (R[0x20 + s] >> 4) & 1; op->mul = R[0x20 + s] & 15;
            op->ksl = R[0x40 + s] >> 6; op->tl = R[0x40 + s] & 63;
            op->ar = R[0x60 + s] >> 4; op->dr = R[0x60 + s] & 15;
            op->sl = R[0x80 + s] >> 4; op->rr = R[0x80 + s] & 15;
            op->ws = R[0xE0 + s] & (vgm_is_opl3(x->v, ch->chip) ? 7 : 3);
        }
        if (bd && o->con) { o->con = 0; o->fb = 0; o->op[0].tl = 63; }     /* a drum's first operator never sounds by itself */
        if (bd) {                                           /* and plays twice as loud as a melodic voice */
            int vol = (int)(128.0 * ila_exp2(-(o->op[1].tl * 0.75) / 6.0206) / x->bd_over + 0.5);
            ev->vol = vol > 64 ? 64 : vol;
            o->op[1].tl = 0;
        } else {   /* normalise carrier level */
            int mn = 63, car = chippatch_opl_carriers(o);
            for (k = 0; k < 4; k++) if (((car >> k) & 1) && o->op[k].tl < mn) mn = o->op[k].tl;
            for (k = 0; k < 4; k++) if ((car >> k) & 1) o->op[k].tl = (uint8_t)(o->op[k].tl - mn);
            ev->vol = tl_to_vol(mn - x->fm_top[ch->chip], 0.75);
        }
        break;
    }
    case VC_SN76489: {
        int att = x->sn_att[in][c];
        chippatch_default(&ev->p, CHIP_SN76489);
        ev->audible = att < 15;
        ev->vol = (int)(64.0 * ila_exp2(-(att * 2.0) / 6.0206) + 0.5);
        if (c < 3) {
            int n = x->sn_per[in][c];
            ev->hz = n ? clock / (32.0 * n) : 0;
            ev->p.u.psg.tone = 1; ev->p.u.psg.noise = 0;
            if (n < 2) ev->audible = 0;
        } else {
            int nm = x->sn_noise[in];
            ev->hz = 0;                                     /* fixed-pitch drum */
            ev->p.u.psg.tone = 0; ev->p.u.psg.noise = 1;
            ev->p.u.psg.noise_period = (uint8_t)(nm & 3); ev->p.u.psg.noise_white = (uint8_t)((nm >> 2) & 1);
        }
        ev->p.volume = 15;
        break;
    }
    case VC_AY8910:
        ay_eval(x, VC_AY8910, x->ay[in], c, clock, ev, x->now > x->env_t0[0][in] ? x->now - x->env_t0[0][in] : 0);
        break;
    case VC_SID: {
        const uint8_t *R = x->sid[in], *V = R + c * 7;
        int f = V[0] | V[1] << 8, vol = R[0x18] & 15, arp = 0;
        ChState *s = &x->st[ci];
        ev->audible = (V[4] & 1) && f > 0;
        if (s->keyon) {
            f = sid_program(x, in, c, &ev->p); ev->audible = f > 0 && vol;
            ev->dly = (int)((uint64_t)x->sid_dly * 256 * 44100 / (clock ? clock : 985248));
        }
        else {
            chippatch_default(&ev->p, CHIP_SID);
            if (s->on && s->note >= 0 && x->notes[s->note].ins >= 0) {     /* the program's own steps are not pitch moves */
                const SidPatch *sp = &x->pat[x->notes[s->note].ins].u.sid;
                int t = (int)((x->now - x->notes[s->note].t0) / x->sid_per + 0.5);
                arp = sp->arp[t < sp->n ? t : sp->loop < sp->n ? sp->loop + (t - sp->n) % (sp->n - sp->loop) : sp->n - 1];
            }
        }
        ev->hz = f * (double)clock / 16777216.0 * ila_exp2(-arp / 12.0);
        if (x->senv[in] && s->keyon) ev->lvl0 = sidenv_level(x->senv[in], c) + 1 > 255 ? 255 : sidenv_level(x->senv[in], c) + 1;
        if (!(V[4] & 1) && s->on && (V[4] & 0xF8) > 0x08) ev->end_delay = (uint32_t)((uint64_t)sid_env_wait(x, in, c, 1) * 256 * 44100 / (clock ? clock : 985248));
        ev->vol = vol ? (vol * 64 + 7) / 15 : 0;
        if (!vol) ev->audible = 0;
        ev->p.clock = clock | (v->clkflag[VC_SID] & 1 ? 0x80000000u : 0);
        return 1;
    }
    case VC_GAMEBOY: {
        /* a pulse or the wave voice: an SCC wave of 32 steps at the SCC's own clock (its 12-bit period reaches down to
         * 27 Hz, the wave voice's lowest notes; the patch is in tune to 8 cents up to 1 kHz); its volume: the envelope,
         * or the wave voice's level */
        void *g = gb_at(x, in, x->now);
        const uint8_t *R;
        GbVoice gv;
        int nr51, side;
        if (!g || c > 2) return 0;
        R = gbapu_regs(g);
        gbapu_voice(g, c, &gv);
        nr51 = R[0x15]; side = ((nr51 >> c) | (nr51 >> (4 + c))) & 1;
        chippatch_default(&ev->p, CHIP_K051649);
        ev->hz = (clock ? clock : 4194304) / ((c < 2 ? 32.0 : 64.0) * (2048 - gv.freq));
        if (c < 2) ev->vol = (int)(64.0 * gv.vol / 15.0 + 0.5);
        else ev->vol = gv.vol ? 64 >> (gv.vol - 1) : 0;
        ev->audible = gv.on && gv.dac && side && (ev->vol > 0 || (c < 2 && gv.env_up && gv.env_pace)) && gv.freq < 2047;
        gb_wave(R, &gv, c, ev->p.u.wave.wave);
        ev->p.volume = 15;
        return 1;
    }
    case VC_NES: {
        void *a = nes_at(x, in, x->now);
        NesVoice nv;
        if (!a) return 0;
        ila_nes_voice(a, c, &nv);
        chippatch_default(&ev->p, CHIP_K051649);
        ev->p.volume = 15;
        ev->hz = nv.hz;
        ev->audible = nv.on;
        if (c < 2) {                    /* a pulse: duty 12.5, 25, 50, 75% = 4, 8, 16, 24 of 32 steps high */
            static const uint8_t high[4] = { 4, 8, 16, 24 };
            for (k = 0; k < 32; k++) ev->p.u.wave.wave[k] = (int8_t)(k < high[nv.duty & 3] ? 127 : -127);
            ev->vol = (nv.vol * 64 + 7) / 15;
        } else if (c == 2) {            /* the triangle's 32 steps of 4 bits; no volume: its level is the track's */
            for (k = 0; k < 32; k++) { int l = k < 16 ? 15 - k : k - 16; ev->p.u.wave.wave[k] = (int8_t)((l * 2 - 15) * 254 / 30); }
            ev->vol = 64;
        } else if (c == 5) {            /* FDS: 64 steps of 6 bits, two by two; its gain and master volume */
            static const uint8_t mv[4] = { 30, 20, 15, 12 };
            for (k = 0; k < 32; k++) ev->p.u.wave.wave[k] = (int8_t)((nv.wave[2 * k] + nv.wave[2 * k + 1] - 63) * 2);
            ev->vol = (nv.vol * 64 * mv[nv.duty & 3] + 480) / (32 * 30);
            ev->p.u.wave.lp_hz = 2000;      /* the FDS's own low-pass (about 2 kHz, one pole), as the chip plays it */
            if (!ev->vol) ev->audible = 0;
        } else return 0;
        return 1;                       /* the patch's clock stays the K051649's: the note's pitch is hz */
    }
    case VC_HUC6280: {
        /* a voice's wave as an SCC patch: the SCC at its usual clock has the HuC6280's periods (period - 1) */
        int ctl = x->hu_ctl[in][c], n = x->hu_freq[in][c] ? x->hu_freq[in][c] : 4096, i;
        chippatch_default(&ev->p, CHIP_K051649);
        ev->audible = (ctl & 0x80) && !(ctl & 0x40) && (ctl & 31) && !(c >= 4 && (x->hu_noise[in][c] & 0x80)) && !(c == 1 && hu_lfo_on(x, in));
        if (c == 0 && hu_lfo_on(x, in)) {
            /* the LFO: channel 2's wave, a step every frequency2 x reg8 clocks, added to the frequency */
            int n1 = x->hu_freq[in][1] ? x->hu_freq[in][1] : 4096, lf = x->hu_lfo_f[in] ? x->hu_lfo_f[in] : 1;
            double steps = (double)(x->now - x->hu_lfo_t0[in]) * (clock / 44100.0) / ((double)n1 * lf);
            int k = (int)((uint32_t)steps & 31);
            n += (x->hu_wave[in][1][k] - 16) << (((x->hu_lfo_c[in] & 3) - 1) * 2);
            if (n < 1) n = 1;
        }
        ev->hz = clock / (32.0 * n);
        ev->vol = hu_vol(x, in, c, ctl & 31);
        for (i = 0; i < 32; i++) ev->p.u.wave.wave[i] = (int8_t)((x->hu_wave[in][c][i] * 255 + 15) / 31 - 128);
        ev->p.volume = 15;
        return 1;                                           /* the SCC's own clock: no ev->p.clock */
    }
    case VC_K051649: {
        int per = x->scc_per[in][c];
        chippatch_default(&ev->p, CHIP_K051649);
        ev->audible = ((x->scc_key[in] >> c) & 1) && x->scc_vol[in][c] && per >= 9;
        ev->hz = clock / (16.0 * (per + 1));
        ev->vol = (int)(64.0 * x->scc_vol[in][c] / 15.0 + 0.5);
        memcpy(ev->p.u.wave.wave, x->scc_wave[in][c], 32);
        ev->p.volume = 15;
        break;
    }
    case VC_NAMCOWSG: {             /* a voice = its 32-step wave, the frequency and the volume (no key on: audible = sounding) */
        const uint8_t *R = x->wsg[in] + c * 8, *w = x->wsg_wave[in] + (R[0] & 7) * 32;
        uint32_t f = R[2] | ((uint32_t)R[3] << 8) | ((uint32_t)(R[4] & 15) << 16);
        chippatch_default(&ev->p, CHIP_NAMCO_WSG);
        ev->audible = !x->wsg_off[in] && (R[1] & 15) && f;
        ev->hz = clock * (double)f / 1048576.0;
        ev->vol = (int)(64.0 * (R[1] & 15) / 15.0 + 0.5);
        for (k = 0; k < 32; k++) ev->p.u.wave.wave[k] = (int8_t)(w[k] * 16 - 128);
        ev->p.volume = 15;
        break;
    }
    default: return 0;
    }
    if (clock && clock != chip_info(ev->p.chip)->def_clock) ev->p.clock = clock;
    return 1;
}

/* The envelope of an FM instrument, from a probe render: the same patch, note and block (so the
 * same envelope rates), with only its loudest carrier sounding, as a plain sine of 15 times the
 * note. Its rms every 5 ms is the envelope of the instrument's sample, without the beating and
 * the waveform of the real sound, from key-on (the hold, then the release) */
#define PENV_STEP 200                       /* 1/200 s */
typedef struct { float *e; int n, hold, peak; } ProbeEnv;
static ProbeEnv penv[MAX_INSTR + 1];

static void free_penv(void) { int i; for (i = 0; i <= MAX_INSTR; i++) { free(penv[i].e); memset(&penv[i], 0, sizeof penv[i]); } }

static const ProbeEnv *probe_env(const Instrument *in, int ix, uint32_t rate)
{
    ProbeEnv *pe = &penv[ix];
    ChipPatch p;
    int16_t *d;
    uint32_t len, w, k, i, hop;
    int best = -1, kk;
    double hz;
    if (pe->e) return pe->n ? pe : NULL;
    pe->e = (float *)malloc(sizeof(float)); pe->n = 0;      /* tried: no second attempt */
    if (in->type != INST_CHIP || (chip_info(in->patch.chip)->family != CHIPFAM_FM && in->patch.chip != CHIP_SID) || in->chip_hold_ms < 20) return NULL;
    p = in->patch;
    p.macro.len = 0;
    if (p.chip == CHIP_SID) {
        /* the envelope alone: a plain triangle, no steps, no filter */
        SidPatch *s = &p.u.sid;
        memset(s->ctrl, 0x10, sizeof s->ctrl); memset(s->arp, 0, sizeof s->arp);
        s->filt = 0; s->mod_semi = 0;
    } else if (p.chip == CHIP_YM3812) {
        OplPatch *o = &p.u.opl;
        int c;
        if (o->four) {                          /* its loudest carrier stands for it */
            int car = chippatch_opl_carriers(o), q, at = 3;
            for (q = 0; q < 4; q++) if (((car >> q) & 1) && o->op[q].tl < o->op[at].tl) at = q;
            o->op[1] = o->op[at]; o->op[0] = o->op[1];
            o->four = o->con = o->con2 = 0;
        }
        c = o->con && o->op[0].tl < o->op[1].tl ? 0 : 1;
        o->fb = 0;
        o->op[1 - c].tl = 63; o->op[1 - c].am = 0; o->op[1 - c].vib = 0;
        o->op[c].mul = 15; o->op[c].ws = 0; o->op[c].am = 0; o->op[c].vib = 0;
        if (c == 0) o->con = 1;
        best = c;
    } else {
        /* carriers of the 8 algorithms (op 0-3 = OP1-OP4) */
        static const uint8_t car[8] = { 8, 8, 8, 8, 10, 14, 14, 15 };
        FmPatch *f = &p.u.fm;
        for (kk = 0; kk < 4; kk++) if ((car[f->alg & 7] >> kk) & 1) if (best < 0 || f->op[kk].tl < f->op[best].tl) best = kk;
        f->fb = 0; f->ams = 0; f->pms = 0;
        for (kk = 0; kk < 4; kk++) if (kk != best) f->op[kk].tl = 127;
        f->op[best].mul = 15; f->op[best].am = 0; f->op[best].tl = 0;
    }
    /* raw: the sine may lie above half the rate, its level is all that counts */
    d = chippatch_render_raw(&p, in->chip_note, rate, in->chip_hold_ms, in->chip_rel_ms ? in->chip_rel_ms : 600, &len);
    if (!d) return NULL;
    hz = (p.chip == CHIP_SID ? 1.0 : 15.0) * ila_note_hz(in->chip_note);
    hop = rate / PENV_STEP;
    w = hz > 1 ? (uint32_t)(3.0 * rate / hz) : hop;       /* at least three periods */
    if (w < hop) w = hop;
    free(pe->e);
    pe->e = (float *)malloc((len / hop + 1) * sizeof(float));
    if (!pe->e) { free(d); return NULL; }
    for (k = 0; k * hop < len; k++) {
        uint32_t c0 = k * hop + hop / 2, a0 = c0 > w / 2 ? c0 - w / 2 : 0, b0 = a0 + w;
        double e = 0, m = 0;
        if (b0 > len) b0 = len;
        for (i = a0; i < b0; i++) { e += (double)d[i] * d[i]; m += d[i]; }
        m = b0 > a0 && p.chip == CHIP_YM2612 ? m / (b0 - a0) : 0;    /* a YM2612 puts out a constant level even when silent */
        e = b0 > a0 ? e / (b0 - a0) - m * m : 0;
        pe->e[k] = (float)(e > 1e-9 ? ila_exp2(0.5 * ila_log2(e)) : 0);
    }
    free(d);
    pe->n = (int)k;
    pe->hold = (int)((uint64_t)in->chip_hold_ms * PENV_STEP / 1000);
    if (pe->hold >= pe->n) pe->hold = pe->n - 1;
    for (kk = 1, pe->peak = 0; kk <= pe->hold; kk++) if (pe->e[kk] > pe->e[pe->peak]) pe->peak = kk;
    if (pe->e[pe->peak] < 30) { pe->n = 0; return NULL; }
    return pe;
}

/* the probe's level t seconds after key-on, with the key held (t past the hold: the held level) */
static double pe_held(const ProbeEnv *pe, double t)
{
    double x = t * PENV_STEP - 0.5;
    int k;
    if (x <= 0) return x < -0.5 ? 0 : pe->e[0];
    if (x >= pe->hold) return pe->e[pe->hold];
    k = (int)x;
    return pe->e[k] + (pe->e[k + 1] - pe->e[k]) * (x - k);
}

/* the probe's level t seconds into its sample (held part, then its own release) */
static double pe_smp(const ProbeEnv *pe, double t)
{
    double x = t * PENV_STEP - 0.5;
    int k;
    if (x < pe->hold) return pe_held(pe, t);
    k = (int)x;
    if (k + 1 >= pe->n) return 0;
    return pe->e[k] + (pe->e[k + 1] - pe->e[k]) * (x - k);
}

/* the release: what is left of a level dt seconds after the key-off (linear in dB on the chip,
 * so the same fraction from any level) */
static double pe_rel(const ProbeEnv *pe, double dt)
{
    double h = pe->e[pe->hold];
    double x = pe->hold + dt * PENV_STEP;
    int k = (int)x;
    if (dt <= 0) return 1;
    if (h <= 0 || k + 1 >= pe->n) return 0;
    return (pe->e[k] + (pe->e[k + 1] - pe->e[k]) * (x - k)) / h;
}

/* where the attack (from silence) reaches level l: seconds after key-on */
static double pe_inv(const ProbeEnv *pe, double l)
{
    int k;
    if (l <= 0) return 0;
    for (k = 0; k < pe->peak; k++)
        if (pe->e[k + 1] >= l) {
            double f = pe->e[k + 1] > pe->e[k] ? (l - pe->e[k]) / (pe->e[k + 1] - pe->e[k]) : 1;
            if (f < 0) f = 0;
            return (k + 0.5 + f) / PENV_STEP;
        }
    return (pe->peak + 0.5) / PENV_STEP;
}

/* small samples (V2SOptions.loop_ms): where each instrument's loop starts, in seconds of its sample; 0 = no loop */
static double loop_at[MAX_INSTR + 1];

/* pe_smp for a sample that loops: from there on its level stays */
static double smp_level(const ProbeEnv *pe, int ins, double t)
{
    return pe_smp(pe, loop_at[ins] > 0 && t > loop_at[ins] ? loop_at[ins] : t);
}

static double sq(double x) { return x > 1e-300 ? ila_exp2(0.5 * ila_log2(x)) : 0; }

/* in-place radix-2 FFT of n (a power of 2) complex values; the twiddles from the half-angle
 * formulas (no libm) */
static void fft(double *re, double *im, int n)
{
    int i, j, k, len;
    double c = -1, sn = 0;                        /* cos, sin of -2pi/len, from len = 2 */
    for (i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (len = 2; len <= n; len <<= 1) {
        if (len > 2) {                            /* halve the angle */
            double nc = sq((1 + c) / 2);
            sn = -sq((1 - c) / 2);
            c = nc;
        }
        for (i = 0; i < n; i += len) {
            double wr = 1, wi = 0;
            for (k = 0; k < len / 2; k++) {
                int a = i + k, b = a + len / 2;
                double tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr, t;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
                t = wr * c - wi * sn; wi = wr * sn + wi * c; wr = t;
            }
        }
    }
}

/* the lowest of 8000, 11025, 16000, 22050 Hz (up to max) whose half holds 99% of the
 * sample's energy, from the spectrum of its first second */
enum { SPN = 1024 };
static double sp_pw[SPN / 2];                 /* power spectrum of the sample's first second, its sum in *tot */
static int smp_spectrum(const Sample *sm, uint32_t rate, double *tot)
{
    enum { N = SPN };
    static double re[N], im[N];
    double *pw = sp_pw;
    uint32_t pos, end = sm->length < rate ? sm->length : rate, i;
    *tot = 0;
    if (!sm->data || !rate || sm->length < N) return 0;
    memset(sp_pw, 0, sizeof sp_pw);
    for (pos = 0; pos + N <= end; pos += N / 2) {
        for (i = 0; i < N; i++) {                 /* Hann window: 0.5 - 0.5 cos, by recursion */
            re[i] = sm->data[pos + i]; im[i] = 0;
        }
        {
            double c1 = 1, s1 = 0, cs = 0, sn2 = 0, wc;
            /* cos(2 pi i / N) step: angle 2pi/N from half-angles of cos(pi) */
            double cc = -1, ss = 0; int h;
            for (h = 2; h < N; h <<= 1) { double nc = sq((1 + cc) / 2); ss = sq((1 - cc) / 2); cc = nc; }
            for (i = 0; i < N; i++) {
                wc = 0.5 - 0.5 * c1;
                re[i] *= wc;
                cs = c1 * cc - s1 * ss; sn2 = c1 * ss + s1 * cc; c1 = cs; s1 = sn2;
            }
        }
        fft(re, im, N);
        for (i = 1; i < N / 2; i++) pw[i] += re[i] * re[i] + im[i] * im[i];
    }
    for (i = 1; i < N / 2; i++) *tot += pw[i];
    return 1;
}

static uint32_t smp_rate_for(const Sample *sm, uint32_t rate, uint32_t max)
{
    static const uint32_t rates[4] = { 8000, 11025, 16000, 22050 };
    enum { N = SPN };
    const double *pw = sp_pw;
    uint32_t i, r;
    double tot, acc;
    if (!smp_spectrum(sm, rate, &tot)) return max;
    if (tot <= 0) return rates[0] < max ? rates[0] : max;
    for (r = 0; r < 4; r++) {
        uint32_t lim = (uint32_t)((double)rates[r] / 2 * N / rate);
        if (rates[r] > max) break;
        for (i = 1, acc = 0; i < N / 2 && i <= lim; i++) acc += pw[i];
        if (acc >= 0.99 * tot) return rates[r];
    }
    return max;
}

/* does a sound (rendered at 44100 Hz) lose a tenth or more of its energy at this rate? Hi-hats, cymbals, noise */
#define WAVE_HOLD_MS 160
static int wave_cycle(const Instrument *in)
{
    return (in->patch.chip == CHIP_K051649 || in->patch.chip == CHIP_NAMCO_WSG) && !in->patch.macro.len;
}

static int smp_needs_more(const Sample *sm, uint32_t rate)
{
    double tot, hi = 0;
    uint32_t i;
    if (!smp_spectrum(sm, 44100, &tot) || tot <= 0) return 0;
    for (i = (uint32_t)(rate * 0.46 * SPN / 44100) + 1; i < SPN / 2; i++) hi += sp_pw[i];
    return hi > 0.1 * tot;
}

static double wave_corr(const int16_t *a, const int16_t *b, uint32_t n)
{
    double ab = 0, aa = 0, bb = 0;
    uint32_t i;
    for (i = 0; i < n; i++) { ab += (double)a[i] * b[i]; aa += (double)a[i] * a[i]; bb += (double)b[i] * b[i]; }
    return aa > 0 && bb > 0 ? ab / sq(aa * bb) : 0;
}

/* The small sample of an FM voice. Its operators run at whole multiples of the note (or of half of it), so once the
 * timbre has settled one cycle holds all of it: the sample is the attack and one cycle in a loop, at a rate that makes
 * the cycle a whole number of frames. A voice that is noise (strong feedback) has no cycle: it stays one shot, cut
 * where it is over. Returns where the loop starts (s), 0 = no loop */
typedef struct { int att, loop, shot; uint32_t rate; } SmallLim;         /* the most a small sample may take: ms, ms, ms, Hz */
static const SmallLim small_lim[] = { { 1000, 450, 4000, 28000 }, { 150, 300, 500, 28000 }, { 100, 200, 350, 28000 },
    { 70, 120, 250, 26000 }, { 50, 0, 180, 22000 }, { 40, 0, 120, 16000 } };       /* the length goes first: a low rate rasps */
#define SMALL_STEPS ((int)(sizeof small_lim / sizeof small_lim[0]))

/* step: how much smaller than asked (small_lim), when the module would be over its size */
static double small_sample(Instrument *in, const V2SOptions *o, int top, int step)
{
    double hz = ila_note_hz(in->chip_note), at = 0;
    uint32_t fs, P, i, A, n, amax, e, first = 0;
    int detuned = 0, many = 0, moving = 0, half = 0, k;
    const SmallLim *lim = &small_lim[step];
    uint32_t att = (uint32_t)(o->loop_ms < lim->att ? o->loop_ms : lim->att);
    int16_t *d;
    int32_t peak = 1;
    if (in->patch.chip == CHIP_YM3812) {         /* vibrato and tremolo are the pattern's (lfo_effects) */
        for (k = 0; k < 4; k++) in->patch.u.opl.op[k].vib = in->patch.u.opl.op[k].am = 0;
    } else in->patch.u.fm.lfo = in->patch.u.fm.pms = in->patch.u.fm.ams = 0;
    if (in->patch.chip == CHIP_YM3812) for (k = 0; k < (in->patch.u.opl.four ? 4 : 2); k++) half |= !(in->patch.u.opl.op[k].mul & 15);
    else for (k = 0; k < 4; k++) {
        const FmOp *a = &in->patch.u.fm.op[k], *b = &in->patch.u.fm.op[0];
        half |= !(a->mul & 15);
        detuned |= (a->dt & 3 ? a->dt : 0) != (b->dt & 3 ? b->dt : 0) || a->dt2 != b->dt2;      /* 0 and 4 are both none */
    }
    if (half) hz /= 2;
    /* Paula and the ILBK mixer play the nearest byte: a sample's images (its sound mirrored around its rate) are heard
     * as a rasp when it plays at a few kHz, however little its own sound needs. So it is as fast as the instrument's
     * highest note (top) allows, 28 kHz being the most Paula can do */
    fs = o->loop_rate > 0 && (uint32_t)o->loop_rate < lim->rate ? (uint32_t)o->loop_rate : lim->rate;
    if (top > in->chip_note) fs = (uint32_t)(fs / ila_exp2((top - in->chip_note) / 12.0));
    if (fs < 4000) fs = 4000;
    P = ((uint32_t)(fs / hz) + 1) & ~1u;                        /* even: a MOD's loops are in words */
    if (P < 8) P = 8;
    fs = (uint32_t)(P * hz + 0.5);
    in->chip_rate = fs;
    instr_render_chip(in, fs, 1);
    d = in->smp.data; n = in->smp.length;
    if (!d) return 0;
    for (i = 0; i < n; i++) { int32_t a = d[i] < 0 ? -d[i] : d[i]; if (a > peak) peak = a; }
    for (e = n; e > 1 && (d[e - 1] < 0 ? -d[e - 1] : d[e - 1]) < peak / 100; e--) ;     /* -40 dB: over */
    amax = (uint32_t)((uint64_t)att * fs / 1000);
    /* the earliest cycle that the rest of the held sound still looks like */
    {   /* not before a slow attack is over: where a cycle has most of the level of the loudest one */
        uint32_t held = (uint32_t)((uint64_t)in->chip_hold_ms * fs / 1000), t;
        double top = 0, *lv = NULL;
        if (held > e) held = e;
        if (held / P > 1 && (lv = (double *)malloc((held / P) * sizeof(double))) != NULL) {
            for (t = 0; t < held / P; t++) {
                lv[t] = 0;
                for (i = t * P; i < (t + 1) * P; i++) lv[t] += (double)d[i] * d[i];
                if (lv[t] > top) top = lv[t];
            }
            for (t = 0; t < held / P && lv[t] < 0.6 * top; t++) ;
            first = t * P;
            free(lv);
        }
    }
    if (first < fs / 50) first = fs / 50;
    if (amax < first) amax = first;
    for (A = first; A < amax; A += P) {
        uint32_t t, held = (uint32_t)((uint64_t)in->chip_hold_ms * fs / 1000), cnt = 0;
        double s = 0;
        if (held > e) held = e;
        if (held > A + fs / 2) held = A + fs / 2;
        for (t = A + P; t + P <= held; t += P) { s += wave_corr(d + A, d + t, P); cnt++; }
        if (!cnt || s / cnt > 0.95) break;
    }
    A = (A + 1) & ~1u;
    {   /* operators that beat against each other: no effect plays that, and one cycle would freeze it. The loop is
         * then 0.12 to 0.45 s long, the length whose two ends are the most alike */
        uint32_t held = (uint32_t)((uint64_t)in->chip_hold_ms * fs / 1000), t, cnt = 0, to;
        double c = 0, next = A + 2 * P < e ? wave_corr(d + A, d + A + P, P) : 0, lmin = 1e30, lmax = 0;
        if (held > e) held = e;
        to = held > A + fs / 2 ? A + fs / 2 : held;
        for (t = A + P; t + P <= to; t += P) {
            double l = 0;
            c += wave_corr(d + A, d + t, P); cnt++;
            for (i = t; i < t + P; i++) l += (double)d[i] * d[i];
            /* a level that goes up again is a tremolo or a beat; one that only falls is the envelope */
            if (l > lmin * 1.1) lmax = 1;
            if (l < lmin) lmin = l;
        }
        moving = detuned && lim->loop && (lmax > 0 || next < 0.8 || (cnt && c / cnt < 0.9));
        if (moving) {
            uint32_t L, best = 0, w = P * ((fs / 100 + P - 1) / P), from = A > w ? A - w : 0, hi = fs * (uint32_t)lim->loop / 1000;
            double bs = -2;
            for (L = P * ((fs * 12 / 100 + P - 1) / P); L <= hi && A + L + w <= held; L += P) {
                double s = wave_corr(d + from, d + from + L, A - from + w) - 0.03 * L / hi;
                if (s > bs) { bs = s; best = L; }
            }
            if (best) {
                double la = 1, lb = 1, g, m;
                for (i = A; i < A + w; i++) { la += (double)d[i] * d[i]; lb += (double)d[i + best] * d[i + best]; }
                g = la / lb;                              /* the envelope's fall is taken out: the volume column plays it */
                if (g > 16) g = 16;
                if (g < 0.25) g = 0.25;
                m = ila_exp2(0.5 * ila_log2(g) / best);
                for (i = 0, g = 1; i < best; i++, g *= m) {
                    double q = d[A + i] * g;
                    d[A + i] = (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q);
                }
                P = best; many = 1;
            }
        }
    }
    if (A + 2 * P + 64 >= e + (many ? P : 0) || (!many && wave_corr(d + A, d + A + P, P) < 0.8)) {  /* over before that, or noise */
        if (e < n) in->smp.length = (e + 1) & ~1u;
        if (in->smp.length > n) in->smp.length = n;
        if (in->smp.length > (uint64_t)lim->shot * fs / 1000) {       /* too long: cut, its last third fading out */
            uint32_t l = (uint32_t)((uint64_t)lim->shot * fs / 1000) & ~1u, z = l / 3;
            for (i = 0; i < z; i++) d[l - z + i] = (int16_t)((int32_t)d[l - z + i] * (int32_t)(z - i) / (int32_t)z);
            in->smp.length = l;
        }
        return 0;
    }
    {   /* the loop's end runs into its start */
        uint32_t f = many ? fs / 50 : P / 2;
        if (f > P / 2) f = P / 2;
        if (f > A) f = A;                        /* it takes what comes before the loop */
        for (i = 0; i < f; i++) {
            uint32_t q = A + P - f + i;
            d[q] = (int16_t)(d[q] + ((int32_t)d[q - P] - d[q]) * (int32_t)(i + 1) / (int32_t)f);
        }
    }
    at = (A + P / 2) / (double)fs;
    in->smp.length = A + P; in->smp.loop_start = A; in->smp.loop_len = P;
    return at;
}

/* how far apart two chip sounds are (< 0: not comparable): for a sound that has to take another's place */
static double patch_dist(const ChipPatch *pa, const ChipPatch *pb)
{
    if (pa->chip != pb->chip || pa->clock != pb->clock || pa->volume != pb->volume) return -1;
    if (pa->chip == CHIP_SID) {
        const SidPatch *a = &pa->u.sid, *b = &pb->u.sid;
        return (a->ad != b->ad) * 8 + (a->sr != b->sr) * 8 + ((a->ctrl[0] ^ b->ctrl[0]) & 0xF6 ? 16 : 0)
             + (a->filt != b->filt) * 4 + (a->n != b->n) + (a->pw_mode != b->pw_mode) * 2
             + ila_fabs((double)a->pw - b->pw) / 512.0 + ila_fabs((double)a->mod_semi - b->mod_semi) / 6.0
             + ila_fabs((double)a->cutoff - b->cutoff) / 256.0;
    } else {                        /* other chips: how many bytes of the patch differ */
        const uint8_t *a = (const uint8_t *)&pa->u, *b = (const uint8_t *)&pb->u;
        size_t k;
        int n = 0;
        for (k = 0; k < sizeof(pa->u); k++) n += a[k] != b[k];
        return n;
    }
}

/* at most lim instruments: the least used chip sounds go to the nearest sound of the same chip
 * that stays (their notes change sound, none is lost); PCM samples count but are not merged */
static void limit_patches(Ctx *x, const int *chan_track, int lim)
{
    static uint32_t used[MAX_INSTR];
    static int16_t to[MAX_INSTR];
    uint32_t i;
    int k, live = 0, pcm = 0, j;
    static uint8_t smp_used[MAX_PCM];
    if (lim <= 0 || lim >= MAX_INSTR) return;
    memset(used, 0, sizeof used); memset(smp_used, 0, sizeof smp_used);
    for (i = 0; i < (uint32_t)x->nnotes; i++) {
        const Note *n = &x->notes[i];
        if (chan_track[n->chan] < 0) continue;
        if (n->ins >= 0) used[n->ins]++;
        else if (-n->ins - 1 < MAX_PCM) smp_used[-n->ins - 1] = 1;
    }
    for (k = 0; k < x->npat; k++) { to[k] = (int16_t)k; live += used[k] > 0; }
    for (k = 0; k < MAX_PCM; k++) pcm += smp_used[k];
    while (live + pcm > lim) {
        int v = -1, w = -1;
        double bd = 0;
        for (k = 0; k < x->npat; k++) if (used[k] && (v < 0 || used[k] < used[v])) v = k;
        if (v < 0) break;
        for (k = 0; k < x->npat; k++) {
            double d;
            if (k == v || !used[k]) continue;
            d = patch_dist(&x->pat[k], &x->pat[v]);
            if (d >= 0 && (w < 0 || d < bd)) { w = k; bd = d; }
        }
        if (w < 0) {                /* the only sound of its chip: nothing to take its place */
            used[v] = 0; live--;    /* left as it is (it counts no more for the choice) */
            pcm++;
            continue;
        }
        used[w] += used[v]; used[v] = 0; live--;
        for (j = 0; j < x->npat; j++) if (to[j] == v) to[j] = (int16_t)w;
    }
    for (i = 0; i < (uint32_t)x->nnotes; i++) if (x->notes[i].ins >= 0) x->notes[i].ins = to[x->notes[i].ins];
}

static int find_patch(Ctx *x, const ChipPatch *p, VgmChip from)
{
    int i;
    for (i = 0; i < x->npat; i++)
        if (x->pat[i].chip == p->chip && x->pat[i].clock == p->clock && x->pat[i].volume == p->volume &&
            (p->chip == CHIP_SID ? sid_same(&x->pat[i].u.sid, &p->u.sid) : !memcmp(&x->pat[i].u, &p->u, sizeof(p->u)))) return i;
    if (x->npat >= MAX_INSTR) {
        /* no room: a SID sound takes the nearest one there is (same envelope and waveform first),
         * rather than leaving its note out */
        int best = -1;
        double bd = 0;
        if (p->chip != CHIP_SID && p->chip != CHIP_K051649) return -1;     /* a wave: the nearest wave */
        for (i = 0; i < x->npat; i++) {
            double d = patch_dist(&x->pat[i], p);
            if (d >= 0 && (best < 0 || d < bd)) { best = i; bd = d; }
        }
        return best;
    }
    x->pat[x->npat] = *p;
    /* named after the VGM's chip: the NES, Game Boy and PC Engine voices are SCC waves inside, not an SCC */
    snprintf(x->pat[x->npat].name, sizeof(x->pat[0].name), "%s %d", p->chip == CHIP_K051649 ? vgm_chip_name(from) : chip_info(p->chip)->name, x->npat + 1);
    return x->npat++;
}

static double hz_to_fmidi(double hz)
{
    if (hz <= 1) return 60;                 /* drums: fixed note */
    return 69.0 + 12.0 * ila_log2(hz / 440.0);
}

static int hz_to_midi(double hz) { return (int)ila_floor(hz_to_fmidi(hz) + 0.5); }

/* the sounding note of channel ci moved to frequency / rate v (same unit as s->hz) */
static void add_pitch(Ctx *x, int ci, uint32_t t, double v)
{
    ChState *s = &x->st[ci];
    double semis;
    if (!s->on || s->note < 0 || v <= 1 || s->hz <= 1) return;
    semis = 12.0 * ila_log2(v / s->hz);
    if (semis < 0.06 && semis > -0.06) return;
    if (x->npits == x->cappits) {
        int nc = x->cappits ? x->cappits * 2 : 1024;
        PitchEv *np = (PitchEv *)realloc(x->pits, nc * sizeof(PitchEv));
        if (!np) return;
        x->pits = np; x->cappits = nc;
    }
    s->fp += semis;
    s->hz = v;
    x->pits[x->npits].t = t; x->pits[x->npits].note = s->note; x->pits[x->npits].fp = (float)s->fp;
    x->npits++;
}

static void end_note(Ctx *x, int ci, uint32_t t)
{
    ChState *s = &x->st[ci];
    if (s->on && s->note >= 0) x->notes[s->note].t1 = t;
    s->on = 0; s->note = -1;
}

/* NES: a note a couple of milliseconds old, still the last one, is the driver writing the volume before the period
 * (the log puts them a sample apart): the new note takes its place and its start */
static uint32_t nes_glitch(Ctx *x, int ci, uint32_t t)
{
    ChState *s = &x->st[ci];
    if (x->info[ci].chip != VC_NES || !s->on || s->note < 0 || s->note != x->nnotes - 1 || t - x->notes[s->note].t0 >= 90) return t;
    x->nnotes--; x->info[ci].notes--; s->on = 0;
    return x->notes[x->nnotes].t0;
}

static void start_note(Ctx *x, int ci, uint32_t t, const Eval *ev)
{
    ChState *s = &x->st[ci];
    Note *n;
    int pi;
    t = nes_glitch(x, ci, t);
    end_note(x, ci, t);
    pi = find_patch(x, &ev->p, x->info[ci].chip);
    if (pi < 0) return;
    if (x->nnotes == x->capnotes) {
        int nc = x->capnotes ? x->capnotes * 2 : 1024;
        Note *nn = (Note *)realloc(x->notes, nc * sizeof(Note));
        if (!nn) return;
        x->notes = nn; x->capnotes = nc;
    }
    n = &x->notes[x->nnotes];
    n->t0 = t; n->t1 = t; n->midi = (int16_t)hz_to_midi(ev->hz);
    n->vol = (int8_t)ev->vol; n->ins = (int16_t)pi; n->chan = (uint8_t)ci; n->rate = 0; n->blk = (uint8_t)ev->blk;
    n->fp = (float)hz_to_fmidi(ev->hz); s->fp = n->fp;
    n->lvl0 = (uint8_t)ev->lvl0; n->dly = (uint16_t)ev->dly; n->pan = (int8_t)s->pan; n->pg = (uint8_t)s->pg; n->rel = 0;
    s->note = x->nnotes++;
    s->on = 1; s->tail = 1; s->vol = ev->vol; s->hz = ev->hz;
    x->info[ci].notes++;
}

static void add_vol(Ctx *x, int ci, uint32_t t, int vol)
{
    if (x->nvols == x->capvols) {
        int nc = x->capvols ? x->capvols * 2 : 1024;
        VolEv *nv = (VolEv *)realloc(x->vols, nc * sizeof(VolEv));
        if (!nv) return;
        x->vols = nv; x->capvols = nc;
    }
    x->vols[x->nvols].t = t; x->vols[x->nvols].chan = (uint8_t)ci; x->vols[x->nvols].vol = (int8_t)vol;
    x->vols[x->nvols].pg = (uint8_t)x->st[ci].pg;
    x->vols[x->nvols].stop = 0;
    x->nvols++;
    x->st[ci].vol = vol;
}

/* ------------------------------------------------------------------ */
/* pan                                                                  */
/* ------------------------------------------------------------------ */
/* the levels of a voice on the left and on the right (64 = a side's full level); both 0: no pan known */
static void pan_levels(const Ctx *x, const V2SChannel *ch, double *l, double *r)
{
    int in = ch->inst, c = ch->ch, bits = 0;
    *l = *r = 0;
    switch (ch->chip) {
    case VC_YM2612: case VC_YM2608: case VC_YM2610:
        if (ch->chip != VC_YM2612 && c >= 6 && c < 9) break;                     /* SSG: mono */
        if (c == 6) c = 5;                                                       /* YM2612 DAC: channel 6's */
        if (c < 6) bits = x->opn[in][c / 3][0xB4 + c % 3] >> 6;
        else if (c < 15) bits = x->opn[in][1][0x08 + c - 9] >> 6;
        else bits = ch->chip == VC_YM2608 ? x->opn[in][1][0x01] >> 6 : x->opn[in][0][0x11] >> 6;
        *l = bits & 2 ? 64 : 0; *r = bits & 1 ? 64 : 0;
        break;
    case VC_YM3812: case VC_YM3526:                                              /* an OPL3 bank */
        if (!vgm_is_opl3(x->v, ch->chip)) break;
        if (c >= 9) c = c == 9 ? 6 : c == 10 || c == 13 ? 7 : 8;
        bits = x->opl[OPL_UNIT(ch->chip, in)][0xC0 + c] >> 4;
        *l = bits & 1 ? 64 : 0; *r = bits & 2 ? 64 : 0;
        break;
    case VC_YM2151:                                                              /* the other way round */
        bits = x->opm[in][0x20 + c] >> 6;
        *l = bits & 1 ? 64 : 0; *r = bits & 2 ? 64 : 0;
        break;
    case VC_SN76489:
        *l = (x->sn_gg[in] >> (4 + c)) & 1 ? 64 : 0; *r = (x->sn_gg[in] >> c) & 1 ? 64 : 0;
        break;
    case VC_SEGAPCM:
        *l = (x->spcm_ram[in][c * 8 + 2] & 0x7f); *r = (x->spcm_ram[in][c * 8 + 3] & 0x7f);
        break;
    case VC_K007232:
        *l = x->k7[in][0x10 + c * 2] * 64 / 255.0; *r = x->k7[in][0x11 + c * 2] * 64 / 255.0;
        break;
    case VC_GAMEBOY:                     /* NR51 sends a voice to a side, NR50 is that side's volume (1-8 eighths) */
        if (x->gb[in]) {
            const uint8_t *R = gbapu_regs(x->gb[in]);
            int nr51 = c == 2 && x->gbrun_on[in] ? x->gb51[in] : R[0x15];    /* a run: the driver mutes it while it writes */
            *l = (nr51 >> (4 + c)) & 1 ? 8.0 * (((R[0x14] >> 4) & 7) + 1) : 0;
            *r = (nr51 >> c) & 1 ? 8.0 * ((R[0x14] & 7) + 1) : 0;
        }
        break;
    case VC_HUC6280: {                   /* the two balances, less what they take from both sides (in hu_vol) */
        int v = c >= 12 ? c - 8 : c >= 6 ? c - 6 : c, al, ar, m;
        hu_sides(x, in, v, &al, &ar);
        m = al < ar ? al : ar;
        if (m >= 31) break;
        *l = al < 31 ? 64.0 * ila_exp2(-(al - m) * 1.5 / 6.0206) : 0;
        *r = ar < 31 ? 64.0 * ila_exp2(-(ar - m) * 1.5 / 6.0206) : 0;
        break;
    }
    case VC_YMF278B: {                   /* 0-7: right side down 3 dB a step (7: right off), 9-15: the left, 8: off */
        int pan = x->opl4[in][0x68 + c] & 15;
        double dl = pan >= 9 ? (pan == 9 ? 96 : (16 - pan) * 3.0) : 0, dr = pan >= 1 && pan <= 7 ? (pan == 7 ? 96 : pan * 3.0) : 0;
        if (pan == 8) break;
        *l = 64.0 * ila_exp2(-dl / 6.0206); *r = 64.0 * ila_exp2(-dr / 6.0206);
        break;
    }
    case VC_OKIM6258:                    /* bit 1 the left side off, bit 0 the right (the X68000's PPI port) */
        *l = x->m58[in].pan & 2 ? 0 : 64; *r = x->m58[in].pan & 1 ? 0 : 64;
        break;
    case VC_C140: {                      /* the two sides' volumes against the louder one (the note's volume is their sum) */
        const int vl = x->c140[in][c * 16 + 1], vr = x->c140[in][c * 16], mx = vl > vr ? vl : vr;
        if (mx) { *l = vl * 64.0 / mx; *r = vr * 64.0 / mx; }
        break;
    }
    case VC_QSOUND: {                    /* a constant power pan of 33 places; the second table is the same without effect */
        static const uint8_t lv[33] = { 91, 90, 90, 90, 89, 88, 87, 85, 84, 82, 80, 78, 75, 73, 70, 67, 64,
                                        61, 57, 54, 50, 47, 43, 39, 35, 30, 26, 22, 18, 13, 9, 4, 0 };
        int i = (int)x->qs_reg[0x80 + c] - 0x110;
        if (i >= 0x30) i -= 0x30;
        if (i < 0 || i > 32) break;
        *l = lv[i]; *r = lv[32 - i];
        break;
    }
    default: break;
    }
}

static void pan_settle(Ctx *x, int ci, uint32_t t)
{
    ChState *s = &x->st[ci];
    double l, r;
    int pan, pg;
    s->pdirty = 0;
    pan_levels(x, &x->info[ci], &l, &r);
    if (l + r < 1) return;               /* off on both sides (drivers do that between notes): the pan stays */
    pan = (int)ila_floor(16.0 * (r - l) / (l + r) + 0.5);
    pg = x->info[ci].chip == VC_SEGAPCM || x->info[ci].chip == VC_K007232 || x->info[ci].chip == VC_C140 ? 64 : (int)((l + r) / 2 + 0.5);      /* its volume already is both sides' sum */
    if (pan != s->pan) {
        PanEv *pe = x->npans ? &x->pans[x->npans - 1] : NULL;
        if (!pe || pe->chan != ci || t - pe->t > 64) {       /* left and right written one after the other: one change */
            if (x->npans == x->cappans) {
                int nc = x->cappans ? x->cappans * 2 : 1024;
                PanEv *np = (PanEv *)realloc(x->pans, nc * sizeof(PanEv));
                if (!np) return;
                x->pans = np; x->cappans = nc;
            }
            pe = &x->pans[x->npans++];
        }
        pe->t = t; pe->chan = (uint8_t)ci; pe->pan = (int8_t)pan; pe->on = (uint8_t)s->on;
        s->pan = pan;
        if (s->on && s->note >= 0 && t - x->notes[s->note].t0 < 441) x->notes[s->note].pan = (int8_t)pan;   /* written just after the key-on */
    }
    if (pg != s->pg) {
        s->pg = pg;
        if (s->on && s->note >= 0) {
            if (t - x->notes[s->note].t0 < 441) x->notes[s->note].pg = (uint8_t)pg;
            else add_vol(x, ci, t, s->vol);
        }
    }
}

/* does the music pan anything that sounds? Then every track gets its chip's place: p0[], the pan each channel
 * holds longest, and gain[] (of 64), the most of the volume its pans leave it: the track's volume; the notes and
 * the volume changes keep only the rest. If not: 0, and the tracks keep the Amiga's left and right */
static int pan_setup(Ctx *x, int8_t *p0, uint8_t *gain)
{
    static uint32_t held[V2S_MAX_CHAN][33];
    int i, k, ci, used = 0;
    for (i = 0; i < x->nnotes; i++) if (x->notes[i].pan) used = 1;
    for (i = 0; i < x->npans; i++) if (x->pans[i].on && x->pans[i].pan) used = 1;
    if (!used) return 0;
    memset(held, 0, sizeof held);
    memset(gain, 0, V2S_MAX_CHAN);
    for (i = 0; i < x->nnotes; i++) {
        const Note *n = &x->notes[i];
        held[n->chan][n->pan + 16] += n->t1 - n->t0 + 1;
        if (n->pg > gain[n->chan]) gain[n->chan] = n->pg;
    }
    for (i = 0; i < x->nvols; i++) if (x->vols[i].pg > gain[x->vols[i].chan]) gain[x->vols[i].chan] = x->vols[i].pg;
    for (ci = 0; ci < x->nchan; ci++) {
        int b = 16;
        for (k = 0; k < 33; k++) if (held[ci][k] > held[ci][b]) b = k;
        p0[ci] = (int8_t)(b - 16);
        if (!gain[ci]) gain[ci] = 64;
    }
#define SHARE(v, pg, g) ((v) > 0 && (pg) != (g) ? (int8_t)(((v) * (pg) + (g) / 2) / (g) > 0 ? ((v) * (pg) + (g) / 2) / (g) : 1) : (v))
    for (i = 0; i < x->nnotes; i++) { Note *n = &x->notes[i]; n->vol = SHARE(n->vol, n->pg, gain[n->chan]); }
    for (i = 0; i < x->nvols; i++) { VolEv *e = &x->vols[i]; e->vol = SHARE(e->vol, e->pg, gain[e->chan]); }
#undef SHARE
    return 1;
}

/* ------------------------------------------------------------------ */
/* PCM                                                                  */
/* ------------------------------------------------------------------ */
/* the Namco 52XX's table: entry k = byte k and byte k + 16; sample n runs from entry n - 1 to entry n (chip_pcm.c) */
static uint32_t n52_entry(const ChipRom *r, int k) { return chiprom_rd(r, (uint32_t)k) | ((uint32_t)chiprom_rd(r, (uint32_t)k + 16) << 8); }

static int is_pcm_chan(const V2SChannel *c)
{
    return c->chip == VC_Y8950 || c->chip == VC_OKIM6295 || c->chip == VC_SEGAPCM || c->chip == VC_QSOUND || c->chip == VC_K007232 ||
           c->chip == VC_YMF278B || c->chip == VC_OKIM6258 || (c->chip == VC_GAMEBOY && c->ch == 3) || (c->chip == VC_NES && (c->ch == 3 || c->ch == 4)) ||
           (c->chip == VC_HUC6280 && c->ch >= 6) || c->chip == VC_NAMCO52XX || c->chip == VC_NAMCO54XX || c->chip == VC_C140 ||
           (c->chip == VC_YM2610 && c->ch >= 9) || (c->chip == VC_YM2612 && c->ch == 6) || (c->chip == VC_YM2608 && c->ch == 15) ||
           (IS_OPL(c->chip) && c->ch > 9);        /* the bass drum is an FM voice */
}

static int find_smp(Ctx *x, VgmChip chip, int inst, uint32_t start, uint32_t end, uint32_t loop, uint32_t param, double rate)
{
    int i;
    for (i = 0; i < x->nsmp; i++) {
        PcmSmp *p = &x->smp[i];
        if (p->chip == chip && p->inst == inst && p->start == start && p->param == param) {
            if (end > p->end) p->end = end;      /* DAC runs: keep the longest */
            p->uses++;
            return i;
        }
    }
    if (x->nsmp >= MAX_PCM || rate <= 0) return -1;
    memset(&x->smp[x->nsmp], 0, sizeof(PcmSmp));
    x->smp[x->nsmp].chip = chip; x->smp[x->nsmp].inst = (uint8_t)inst;
    x->smp[x->nsmp].start = start; x->smp[x->nsmp].end = end; x->smp[x->nsmp].loop = loop;
    x->smp[x->nsmp].param = param; x->smp[x->nsmp].rate = rate; x->smp[x->nsmp].uses = 1;
    return x->nsmp++;
}

static void start_pcm(Ctx *x, int ci, uint32_t t, int si, double rate, int vol)
{
    ChState *s = &x->st[ci];
    Note *n;
    t = nes_glitch(x, ci, t);
    end_note(x, ci, t);
    if (si < 0) return;
    if (x->nnotes == x->capnotes) {
        int nc = x->capnotes ? x->capnotes * 2 : 1024;
        Note *nn = (Note *)realloc(x->notes, nc * sizeof(Note));
        if (!nn) return;
        x->notes = nn; x->capnotes = nc;
    }
    n = &x->notes[x->nnotes];
    n->t0 = n->t1 = t; n->ins = (int16_t)(-si - 1); n->chan = (uint8_t)ci; n->rate = (float)rate;
    n->lvl0 = 0; n->dly = 0; n->pan = (int8_t)s->pan; n->pg = (uint8_t)s->pg; n->rel = 0;
    n->midi = (int16_t)(48 + (int)ila_floor(12.0 * ila_log2(rate / x->smp[si].rate) + 0.5));
    n->vol = (int8_t)(vol < 0 ? 0 : vol > 64 ? 64 : vol);
    n->fp = (float)(48.0 + 12.0 * ila_log2(rate / x->smp[si].rate)); s->fp = n->fp;
    s->note = x->nnotes++;
    s->on = 1; s->vol = n->vol; s->hz = rate;
    x->info[ci].notes++;
}

/* volume of a sounding PCM note changed: drivers often key on at volume 0
 * and raise the level a tick later, so early changes set the note volume */
static void pcm_vol(Ctx *x, int ci, uint32_t t, int nv)
{
    ChState *st = &x->st[ci];
    if (!st->on || st->note < 0) return;
    if (t - x->notes[st->note].t0 < 4410) { x->notes[st->note].vol = (int8_t)nv; st->vol = nv; return; }
    if (vol_moved(nv, st->vol)) add_vol(x, ci, t, nv);
}

/* ------------------------------------------------------------------ */
/* samples from the bytes a chip was fed: OKIM6258, DAC streams         */
/* ------------------------------------------------------------------ */
static int cap_put(Ctx *x, uint8_t b)
{
    if (x->ncap == x->ccap) {
        uint32_t nc = x->ccap ? x->ccap * 2 : 65536;
        uint8_t *nb = (uint8_t *)realloc(x->cap, nc);
        if (!nb) return 0;
        x->cap = nb; x->ccap = nc;
    }
    x->cap[x->ncap++] = b;
    return 1;
}

/* the sample of the n bytes at start of cap: one of the same bytes, or that begins with them, or with which they
 * begin (it becomes theirs: the longer is kept); else a new one. *drop: the bytes are another sample's already */
static int cap_smp(Ctx *x, VgmChip chip, int inst, uint32_t start, uint32_t n, double rate, uint32_t param, int *drop)
{
    int i;
    *drop = 0;
    for (i = 0; i < x->nsmp; i++) {
        PcmSmp *p = &x->smp[i];
        uint32_t m = p->end - p->start;
        if (p->chip != chip || p->inst != inst || p->param != param) continue;
        if (memcmp(x->cap + p->start, x->cap + start, m < n ? m : n)) continue;
        if (n > m) { p->start = start; p->end = start + n; }
        else *drop = 1;
        p->uses++;
        return i;
    }
    return find_smp(x, chip, inst, start, start + n, ~0u, param, rate);
}

/* a note whose sample is known only at its end: what the chip plays from t, at rate */
static void cap_note(Ctx *x, int ci, uint32_t t, double rate)
{
    ChState *s = &x->st[ci];
    Note *n;
    end_note(x, ci, t);
    if (x->nnotes == x->capnotes) {
        int nc = x->capnotes ? x->capnotes * 2 : 1024;
        Note *nn = (Note *)realloc(x->notes, nc * sizeof(Note));
        if (!nn) return;
        x->notes = nn; x->capnotes = nc;
    }
    n = &x->notes[x->nnotes];
    n->t0 = n->t1 = t; n->ins = -1; n->chan = (uint8_t)ci; n->rate = (float)rate;
    n->lvl0 = 0; n->dly = 0; n->pan = (int8_t)s->pan; n->pg = (uint8_t)s->pg; n->rel = 0;
    n->midi = 48; n->fp = 48; n->vol = 64;
    s->fp = 48;
    s->note = x->nnotes++;
    s->on = 1; s->vol = 64; s->hz = rate;
    x->info[ci].notes++;
}

/* its end: the sample si (its rate gives the pitch, the pitch changes since pit0 follow), or none (silent) */
static void cap_note_end(Ctx *x, int ci, uint32_t t, int si, double rate, int pit0)
{
    ChState *s = &x->st[ci];
    if (s->on && s->note >= 0) {
        Note *n = &x->notes[s->note];
        if (si >= 0) {
            double d = 12.0 * ila_log2(rate / x->smp[si].rate);
            int k;
            n->ins = (int16_t)(-si - 1);
            n->midi = (int16_t)(48 + (int)ila_floor(d + 0.5));
            n->fp = (float)(48.0 + d);
            for (k = pit0; k < x->npits; k++) if (x->pits[k].note == s->note) x->pits[k].fp += (float)d;
        } else n->vol = 0;
    }
    end_note(x, ci, t);
}

static int m58_chan(Ctx *x, int in)
{
    int ci = chan_index(x, VC_OKIM6258, in, 0);
    if (ci >= 0) {
        if (x->v->dual[VC_OKIM6258]) snprintf(x->info[ci].name, sizeof(x->info[ci].name), "OKIM6258#%d", in + 1);
        else snprintf(x->info[ci].name, sizeof(x->info[ci].name), "OKIM6258");
    }
    return ci;
}

static double m58_hz(const Ctx *x, int in) { return (double)ila_m58_rate(x->m58[in].clock, x->m58[in].div); }

/* the phrase played: one sample for the same bytes, the note ends at t */
static void m58_close(Ctx *x, int in, uint32_t t)
{
    int ci, si, drop;
    if (!x->m58[in].open) return;
    x->m58[in].open = 0;
    ci = m58_chan(x, in);
    if (ci < 0) return;
    si = cap_smp(x, VC_OKIM6258, in, x->m58[in].start, x->m58[in].n, x->m58[in].rate0, SMP_CAP | x->m58[in].bits10, &drop);
    cap_note_end(x, ci, t, si, x->m58[in].rate0, x->m58[in].pit0);
    if (drop && x->m58[in].start + x->m58[in].n == x->ncap) x->ncap = x->m58[in].start;
}

static void m58_retune(Ctx *x, int in, uint32_t t)
{
    int ci = x->key[VC_OKIM6258][in][0] - 1;
    if (x->m58[in].open && ci >= 0) add_pitch(x, ci, t, m58_hz(x, in));
}

/* the chip as the converter follows it: a phrase runs from play to stop; a play while it plays (the decoder starts
 * again), a new start of the stream that feeds it (another sound) or 50 ms without data end it there */
static void m58_write(Ctx *x, const VgmEvent *e)
{
    int in = e->inst & 1, r = e->reg, ci;
    uint32_t val = e->val & 255, t = e->time;
    switch (r) {
    case 0x00:
        if ((val & 1) || !(val & 2)) { m58_close(x, in, t); x->m58[in].play = 0; }
        else { m58_close(x, in, t); x->m58[in].play = 1; }
        break;
    case 0x01: {
        double hz = m58_hz(x, in);
        if (!x->m58[in].play) break;
        if (x->m58[in].open && t - x->m58[in].tlast > 2205)
            m58_close(x, in, x->m58[in].tlast + (uint32_t)(2 * 44100.0 / (hz > 1 ? hz : 1)));
        if (!x->m58[in].open) {
            ci = m58_chan(x, in);
            if (ci < 0) break;
            pan_settle(x, ci, t);
            cap_note(x, ci, t, hz);
            if ((x->m58[in].pan & 3) == 3 && x->st[ci].note >= 0) { x->notes[x->st[ci].note].vol = 0; x->st[ci].vol = 0; }
            x->m58[in].open = 1; x->m58[in].t0 = t; x->m58[in].start = x->ncap; x->m58[in].n = 0;
            x->m58[in].rate0 = hz; x->m58[in].pit0 = x->npits;
        }
        if (cap_put(x, (uint8_t)val)) x->m58[in].n++;
        x->m58[in].tlast = t;
        break;
    }
    case 0x02: {                        /* both sides off: silent (the pan stays), as some drivers mute it */
        int off = (val & 3) == 3, was = (x->m58[in].pan & 3) == 3;
        x->m58[in].pan = (uint8_t)val;
        if ((ci = x->key[VC_OKIM6258][in][0] - 1) >= 0) {
            pan_settle(x, ci, t);
            if (x->m58[in].open && off != was && x->st[ci].on) add_vol(x, ci, t, off ? 0 : 64);
        }
        break;
    }
    case 0x08: case 0x09: case 0x0A: case 0x0B:
        x->m58[in].clkb[r - 8] = (uint8_t)val;
        if (r == 0x0B) {
            const uint8_t *b = x->m58[in].clkb;
            uint32_t c = b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
            if (c) { x->m58[in].clock = c; m58_retune(x, in, t); }
        }
        break;
    case 0x0C: x->m58[in].div = (uint8_t)(val & 3); m58_retune(x, in, t); break;
    default: break;
    }
}

/* a YM2612 DAC fed by a stream: a run of bytes (until 50 ms without one, or a new start of the stream) is a sample */
static void sdac_finish(Ctx *x)
{
    int ci, si, drop;
    double rate;
    if (!x->sdac_on) return;
    x->sdac_on = 0;
    if (x->sdac_n < 16 || x->sdac_last <= x->sdac_t0) { if (x->sdac_start + x->sdac_n == x->ncap) x->ncap = x->sdac_start; return; }
    rate = (x->sdac_n - 1) * 44100.0 / (double)(x->sdac_last - x->sdac_t0);
    ci = chan_index(x, VC_YM2612, 0, 6);
    if (ci < 0) return;
    snprintf(x->info[ci].name, sizeof(x->info[ci].name), "YM2612 DAC");
    if (x->st[ci].pdirty) pan_settle(x, ci, x->sdac_t0);
    si = cap_smp(x, VC_YM2612, 0, x->sdac_start, x->sdac_n, rate, SMP_CAP, &drop);
    if (si >= 0) {
        start_pcm(x, ci, x->sdac_t0, si, rate, 64);
        end_note(x, ci, x->sdac_last + (uint32_t)(44100.0 / rate));
    }
    if (drop && x->sdac_start + x->sdac_n == x->ncap) x->ncap = x->sdac_start;
}

static void sdac_byte(Ctx *x, uint32_t t, uint8_t b)
{
    if (x->sdac_on && t - x->sdac_last > 2205) sdac_finish(x);
    if (!x->sdac_on) { x->sdac_on = 1; x->sdac_start = x->ncap; x->sdac_n = 0; x->sdac_t0 = t; }
    if (cap_put(x, b)) x->sdac_n++;
    x->sdac_last = t;
}

/* the stream writes before 'until', as the file's own writes */
static void stream_writes(Ctx *x, uint32_t until)
{
    VgmStreamWrite w;
    while (vgm_streams_next(x->ss, until, &w)) {
        VgmEvent e;
        if (w.chip == VC_YM2612 && w.reg == 0x2A && !(w.ch & 1)) { if (!w.inst) sdac_byte(x, w.time, w.val); continue; }
        vgm_stream_event(&w, &e);
        on_write(x, &e);
    }
}

/* a stream command: which streams feed the OKIM6258 or the YM2612 DAC, and where a new one starts */
static void stream_command(Ctx *x, const VgmEvent *e)
{
    const uint8_t *r = vgm_raw(x->v, e);
    int f;
    if (e->op == 0x90) {
        int tt = r[2] & 0x7F;
        x->s_feed[r[1]] = (uint8_t)(tt == 0x17 ? 1 + (r[2] >> 7) : tt == 0x02 && !(r[2] >> 7) && r[3] == 0 && r[4] == 0x2A ? 3 : 0);
        return;
    }
    if (e->op != 0x93 && e->op != 0x95) return;
    f = x->s_feed[r[1]];
    if (f == 1 || f == 2) m58_close(x, f - 1, e->time);
    else if (f == 3) sdac_finish(x);
}

/* the YMF278B's memory: ROM, then RAM from 2 MB (see chip_ymfm.cpp) */
static uint32_t opl4_ram_base(const Ctx *x, int in) { return x->rom_opl4[in].size > 0x200000 ? x->rom_opl4[in].size : 0x200000; }
static uint8_t opl4_rd(const Ctx *x, int in, uint32_t a)
{
    uint32_t b = opl4_ram_base(x, in);
    return a < b ? chiprom_rd(&x->rom_opl4[in], a) : chiprom_rd(&x->ram_opl4[in], a - b);
}

static uint32_t qs_rate_hz(const VgmFile *v)
{
    uint32_t c = v->clock[VC_QSOUND];
    if (c < 10000000) c *= 15;
    return c / 2 / 1248;
}

/* how a YMF278B voice fades after its key-off, with these registers (octave and reverb, rates, damp): measured on the
 * chip, a constant wave at full level, then the key-off. Gives the curve + 1 (0: none) */
static int opl4_release(Ctx *x, uint8_t r38, uint8_t r20, uint8_t rc8, uint8_t r68)
{
    uint32_t key = ((uint32_t)(r68 & 0x40) << 24) | ((uint32_t)(r38 & 0xFC) << 16) | ((uint32_t)(r20 & 0x80) << 8) | rc8, k, len;
    static uint8_t rom[0x1200];
    int16_t buf[2 * 441];
    double l0 = 0;
    RelCurve *rc, *nr;
    ChipCore *c;
    int i;
    for (i = 0; i < x->nrelc; i++) if (x->relc[i].key == key) return i + 1;
    if (x->nrelc >= 255) return 0;
    nr = (RelCurve *)realloc(x->relc, (size_t)(x->nrelc + 1) * sizeof *nr);
    if (!nr) return 0;
    x->relc = nr;
    c = chip_create(CHIP_CORE_YMF278B, 33868800, 44100);
    if (!c) return 0;
    rc = &x->relc[x->nrelc]; rc->key = key; rc->n = 0;
    memset(rom, 0, sizeof rom);
    rom[1] = 0x10; rom[5] = 0xFF; rom[6] = 0x00;          /* wave 0: 8 bits from 0x1000, 256 samples, looping from 0 */
    rom[8] = 0xF0; rom[10] = rc8;                          /* attack at once, no decay; the voice's release */
    memset(rom + 0x1000, 0x40, 0x100);
    chip_write_rom(c, CHIPROM_MAIN, sizeof rom, 0, rom, sizeof rom);
    chip_write(c, 1, 0x05, 0x03);
    chip_write(c, 2, 0x02, 0x00);
    chip_write(c, 2, 0x38, r38);
    chip_write(c, 2, 0x20, r20 & 0xFE);
    chip_write(c, 2, 0x08, 0x00);
    chip_write(c, 2, 0x50, 0x01);
    chip_write(c, 2, 0x68, 0x80);
    chip_render(c, buf, 441); chip_render(c, buf, 441);
    for (k = 0; k < 441; k++) l0 += buf[k * 2] < 0 ? -buf[k * 2] : buf[k * 2];
    chip_write(c, 2, 0x68, r68 & 0x40);                    /* key off, with its damp */
    for (len = 0; len < REL_STEPS && l0 > 0; len++) {
        double l = 0, db;
        chip_render(c, buf, 441);
        for (k = 0; k < 441; k++) l += buf[k * 2] < 0 ? -buf[k * 2] : buf[k * 2];
        db = l > 0 ? 6.0206 * ila_log2(l0 / l) : 99;
        if (db > 48) break;                                /* past what a module's volume gives */
        rc->db[len] = (uint8_t)(db < 0 ? 0 : db * 2 + 0.5);
    }
    rc->n = (uint16_t)len;
    chip_destroy(c);
    return ++x->nrelc;
}

static void pcm_settle(Ctx *x, int ci, uint32_t t)
{
    ChState *st = &x->st[ci];
    const V2SChannel *ch = &x->info[ci];
    const VgmFile *v = x->v;
    int in = ch->inst, c = ch->ch, si = -1, vol = 64;
    double rate = 0;
    if (st->keyon < 0) {
        if (ch->chip == VC_YMF278B && st->on && st->note >= 0) {      /* the chip fades it: the module will too */
            const uint8_t *R = x->opl4[in];
            x->notes[st->note].rel = (uint8_t)opl4_release(x, R[0x38 + c], R[0x20 + c], R[0xC8 + c], R[0x68 + c]);
        }
        end_note(x, ci, t); st->keyon = 0; return;
    }
    switch (ch->chip) {
    case VC_YM3812: case VC_YM3526: {
        /* a drum is the chip's own sound with these registers: one sample per setting,
         * the level of its operator becomes the note volume */
        static const uint8_t slot[6] = { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15 };
        static const uint8_t base[5] = { 0x20, 0x40, 0x60, 0x80, 0xE0 };
        static const uint8_t level_slot[5] = { 3, 4, 2, 5, 1 };       /* BD, SD, TOM, TC, HH */
        static const uint8_t parent[5] = { 0, 1, 2, 2, 1 };
        const uint8_t *R = x->opl[OPL_UNIT(ch->chip, in)];
        uint8_t regs[39];
        uint32_t h = 2166136261u;
        int k = c - 9, b, s, tl;
        if (!st->keyon) return;
        for (b = 0; b < 5; b++) for (s = 0; s < 6; s++) regs[b * 6 + s] = R[base[b] + slot[s]];
        for (s = 0; s < 3; s++) { regs[30 + s] = R[0xA6 + s]; regs[33 + s] = R[0xB6 + s] & 0x1F; regs[36 + s] = R[0xC6 + s]; }
        tl = regs[6 + level_slot[k]] & 63;
        regs[6 + level_slot[k]] &= 0xC0;
        /* only what this drum hears: its channel (metal drums mix channels 8 and 9) */
        for (s = 0; s < 6; s++) if (s % 3 != parent[k] && !((k == 3 || k == 4) && s % 3)) for (b = 0; b < 5; b++) regs[b * 6 + s] = 0;
        for (s = 0; s < 3; s++) if (s != parent[k] && !((k == 3 || k == 4) && s)) regs[30 + s] = regs[33 + s] = regs[36 + s] = 0;
        for (b = 0; b < 39; b++) h = (h ^ regs[b]) * 16777619u;
        si = find_smp(x, (VgmChip)ch->chip, in, h, h + 1, ~0u, (uint32_t)k, 44100);
        if (si >= 0) memcpy(x->smp[si].regs, regs, sizeof(regs));
        vol = tl_to_vol(tl, 0.75);
        break;
    }
    case VC_NAMCO52XX: {                /* one sample per sample number, as the chip plays it (chip_pcm.c) */
        uint32_t a, b;
        int n = x->n52_cmd[in];
        if (!st->keyon || !n) return;
        a = n52_entry(&x->rom_n52[in], n - 1); b = n52_entry(&x->rom_n52[in], n);
        if (b <= a) b = x->rom_n52[in].size;
        rate = 44100;
        if (b > a) si = find_smp(x, VC_NAMCO52XX, in, a, b, ~0u, (uint32_t)n, rate);
        break;
    }
    case VC_NAMCO54XX: {                /* one sample per recorded sound */
        const ChipRom *r = &x->rom_n54[in];
        uint32_t n = x->n54_snd[in][c], count = chiprom_rd(r, 0) | ((uint32_t)chiprom_rd(r, 1) << 8), at;
        if (!st->keyon || !n || n > count) return;
        at = 4 + 8 * (n - 1);
        rate = chiprom_rd(r, 2) | ((uint32_t)chiprom_rd(r, 3) << 8);
        if (rate <= 0) rate = 44100;
        {
            uint32_t off = chiprom_rd(r, at) | ((uint32_t)chiprom_rd(r, at + 1) << 8) | ((uint32_t)chiprom_rd(r, at + 2) << 16) | ((uint32_t)chiprom_rd(r, at + 3) << 24);
            uint32_t len = chiprom_rd(r, at + 4) | ((uint32_t)chiprom_rd(r, at + 5) << 8) | ((uint32_t)chiprom_rd(r, at + 6) << 16) | ((uint32_t)chiprom_rd(r, at + 7) << 24);
            if (len) si = find_smp(x, VC_NAMCO54XX, in, off, off + len, ~0u, n, rate);
        }
        break;
    }
    case VC_OKIM6295: {
        int ph = x->oki_pending[in][c], k;
        static const int8_t att_db[16] = { 0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 36, 39, 42, 45 };
        uint32_t a, b;
        const ChipRom *r = &x->rom_oki[in];
        const uint8_t nmk = x->oki_nmk[in], *bk = x->oki_bank[in];
        const uint32_t ob = x->oki_base[in];
#define OKI_RD(o) chiprom_rd(r, ila_oki_map((uint32_t)(o), nmk, ob, bk))
        if (!st->keyon) return;
        a = ((OKI_RD(ph * 8) & 3u) << 16) | (OKI_RD(ph * 8 + 1) << 8) | OKI_RD(ph * 8 + 2);
        b = ((OKI_RD(ph * 8 + 3) & 3u) << 16) | (OKI_RD(ph * 8 + 4) << 8) | OKI_RD(ph * 8 + 5);
#undef OKI_RD
        rate = (v->clock[VC_OKIM6295] & 0x3fffffff) / ((v->clkflag[VC_OKIM6295] & 1) ? 132.0 : 165.0);
        /* the sample by where it is in the ROM (banks switched, the same phrase is another sound); the render plays
         * it with the banks of now, kept in regs */
        if (b > a) si = find_smp(x, VC_OKIM6295, in, ila_oki_map(a, nmk & 0x7f, ob, bk), ila_oki_map(a, nmk & 0x7f, ob, bk) + (b + 1 - a), ~0u, (uint32_t)ph, rate);
        if (si >= 0 && x->smp[si].uses == 1) {
            PcmSmp *p = &x->smp[si];
            p->regs[0] = nmk; memcpy(p->regs + 1, bk, 4); p->regs[5] = (uint8_t)(ob >> 18);
        }
        k = x->oki_att[in][c] & 15;
        vol = (int)(64.0 * ila_exp2(-att_db[k] / 6.0206) + 0.5);
        break;
    }
    case VC_SEGAPCM: {
        const uint8_t *R = x->spcm_ram[in] + c * 8;
        uint32_t intf = v->segapcm_intf, shift = intf & 0xff ? intf & 0xff : 12, mask = intf >> 16 ? intf >> 16 : 0x70;
        uint32_t bank = (uint32_t)(R[0x86] & mask) << shift;
        uint32_t a = bank + ((uint32_t)R[0x85] << 8) + R[0x84], b = bank + (((uint32_t)R[6] + 1) << 8);
        uint32_t lp = (R[0x86] & 2) ? ~0u : bank + ((uint32_t)R[5] << 8) + R[4];
        if (st->keyon != 1) {
            if (R[7]) add_pitch(x, ci, t, v->clock[VC_SEGAPCM] / 128.0 * R[7] / 256.0);
            pcm_vol(x, ci, t, (int)(((R[2] & 0x7f) + (R[3] & 0x7f)) * 64 / 254)); return;
        }
        rate = v->clock[VC_SEGAPCM] / 128.0 * R[7] / 256.0;
        if (b > a && R[7]) si = find_smp(x, VC_SEGAPCM, in, a, b, lp, 0, rate);
        vol = (int)(((R[2] & 0x7f) + (R[3] & 0x7f)) * 64 / 254);
        break;
    }
    case VC_QSOUND: {
        const uint16_t *R = x->qs_reg + c * 8;
        uint32_t bank = (uint32_t)(x->qs_bank[c] & 0x7fff) << 16;
        uint32_t a = bank | R[1], b = bank | R[5];
        uint32_t lp = R[4] && R[4] <= R[5] ? bank | (uint32_t)(R[5] - R[4]) : ~0u;
        int nv = R[6] >= 0x800 ? 64 : (int)(R[6] * 64 / 0x800);
        if (st->keyon != 1) {
            if (R[2]) add_pitch(x, ci, t, qs_rate_hz(v) * R[2] / 4096.0);
            pcm_vol(x, ci, t, nv); return;
        }
        if (!R[2] || !R[6]) return;                 /* wait for rate and volume (keyon stays pending) */
        rate = qs_rate_hz(v) * R[2] / 4096.0;
        if (b > a) si = find_smp(x, VC_QSOUND, 0, a, b, lp, 0, rate);
        vol = nv;
        break;
    }
    case VC_C140: {
        /* the sample by where it is in the ROM (param bit 0 mu-law, bit 1 the 219's table); 44.1 kHz of the chip's
         * clock / 288 steps of freq / 65536 */
        const uint8_t *R = x->c140[in] + c * 16;
        const int c219 = v->c140_type == 2;
        uint32_t f = (uint32_t)(R[2] << 8 | R[3]), s0, e0, l0, a, b, lp;
        const int top = x->c140_top ? x->c140_top : 255;
        int nv = (R[0] + R[1]) * 64 / (2 * top);
        rate = f * (ila_c140_clock(v->clock[VC_C140], v->c140_type) / 288.0) / 65536.0;
        if (st->keyon != 1) {
            if (f) add_pitch(x, ci, t, rate);
            pcm_vol(x, ci, t, nv); return;
        }
        if (!f || (c219 && (R[5] & 0x04))) return;          /* no rate yet; the 219's noise is not a sample */
        s0 = (uint32_t)(R[6] << 8 | R[7]); e0 = (uint32_t)(R[8] << 8 | R[9]); l0 = (uint32_t)(R[10] << 8 | R[11]);
        if (c219) { a = ila_c219_addr(x->c140[in], c, s0 * 2); b = a + (e0 - s0) * 2; lp = (R[5] & 0x10) ? a + (l0 - s0) * 2 : ~0u; }
        else { a = ila_c140_addr(v->c140_type, R[4], s0); b = a + (e0 - s0); lp = (R[5] & 0x10) ? a + (l0 - s0) : ~0u; }
        if (b > a) si = find_smp(x, VC_C140, in, a, b, lp, (uint32_t)((c219 ? R[5] & 0x01 : (R[5] >> 3) & 1) | (c219 << 1)), rate);
        vol = nv;
        break;
    }
    case VC_K007232: {
        const uint8_t *R = x->k7[in];
        uint32_t a, b, lp;
        rate = v->clock[VC_K007232] / 4.0 / ila_k007232_period(R + c * 6);
        vol = k7_vol(R, c);
        if (st->keyon != 1) {
            /* a short sound switched off with volume 0 ends there (as a note that goes on, its silence would be
             * taken into the samples of the compact module) */
            if (st->on && !x->k7_loop[in][c] && !(R[0x10 + c * 2] | R[0x11 + c * 2]) && st->note >= 0 &&
                t - x->notes[st->note].t0 >= 441 && !k7_heard_again(x, in, c)) { end_note(x, ci, t); return; }
            if (t >= x->k7_held[in][c]) add_pitch(x, ci, t, rate);
            /* drivers here set the volume before the key on, and gate short sounds by writing 0: only a change
             * right after the key on is the note's volume, a later one is heard as a change */
            if (st->on && st->note >= 0 && t - x->notes[st->note].t0 >= 441 && vol_moved(vol, st->vol)) add_vol(x, ci, t, vol);
            else if (st->on && st->note >= 0 && t - x->notes[st->note].t0 < 441) pcm_vol(x, ci, t, vol);
            return;
        }
        if (!(R[0x10 + c * 2] | R[0x11 + c * 2])) return;          /* wait for the volume (keyon stays pending) */
        rate = v->clock[VC_K007232] / 4.0 / k7_period_of(x, in, c);
        x->k7_held[in][c] = x->v->ev[x->k7_on[in][c] - 1].time + K7_TICK + 1;
        a = x->k7_start[in][c];
        b = k7_end(&x->rom_k7[in], a);
        lp = k7_loop_of(x, in, c);
        x->k7_loop[in][c] = lp != ~0u;
        /* the loop target is part of a sample's identity (param): the same start loops to different places */
        if (b > a) si = find_smp(x, VC_K007232, in, a, b, lp, lp, rate);
        break;
    }
    case VC_HUC6280: {
        /* noise (channels 13 and 14 are the noise of voices 5 and 6): a sample of the chip's noise per frequency; the
         * DDA's notes are made by dda_end */
        int vc = c - 8, ctl, nz;
        if (c < 12) { st->keyon = 0; return; }
        ctl = x->hu_ctl[in][vc]; nz = x->hu_noise[in][vc];
        vol = hu_vol(x, in, vc, ctl & 31);
        if (!(ctl & 0x80) || !(nz & 0x80) || !vol) { if (st->on) end_note(x, ci, t); st->keyon = 0; return; }
        if (st->on && st->note >= 0 && st->keyon <= 0 && x->notes[st->note].ins < 0 &&
            x->smp[-x->notes[st->note].ins - 1].param == (uint32_t)(0x4E00 | (nz & 31))) {
            if (t - x->notes[st->note].t0 < 88) { x->notes[st->note].vol = (int8_t)vol; st->vol = vol; }
            else if (vol_moved(vol, st->vol)) add_vol(x, ci, t, vol);
            st->keyon = 0;
            return;
        }
        rate = 44100;
        si = find_smp(x, VC_HUC6280, in, (uint32_t)(nz & 31), (uint32_t)(nz & 31) + 1, 0, (uint32_t)(0x4E00 | (nz & 31)), rate);
        break;
    }
    case VC_YMF278B: {
        const uint8_t *R = x->opl4[in];
        int oct = R[0x38 + c] >> 4, tl = R[0x50 + c] >> 1;
        uint32_t fn = ((uint32_t)(R[0x38 + c] & 7) << 7) | (R[0x20 + c] >> 1), wn = R[0x08 + c] | ((uint32_t)(R[0x20 + c] & 1) << 8);
        uint32_t h = 12 * wn, a, n, lp, bank = (R[0x02] >> 2) & 7;
        if (oct >= 8) oct -= 16;
        rate = 22050.0 * ila_exp2(oct) * (1024 + fn) / 1024.0;     /* octave 0, F-number 0: a wave sample every two output samples */
        vol = (int)(64.0 * ila_exp2(-tl * 0.375 / 6.0206) + 0.5);
        if (st->keyon != 1) { add_pitch(x, ci, t, rate); pcm_vol(x, ci, t, vol); return; }
        if (wn >= 384 && bank) h = 512u * 1024 * bank + (wn - 384) * 12;
        /* the header: format and address, loop, end (negative); start = byte address, end = start + samples */
        a = ((uint32_t)(opl4_rd(x, in, h) & 0x3F) << 16) | ((uint32_t)opl4_rd(x, in, h + 1) << 8) | opl4_rd(x, in, h + 2);
        lp = ((uint32_t)opl4_rd(x, in, h + 3) << 8) | opl4_rd(x, in, h + 4);
        n = 0x10000u - (((uint32_t)opl4_rd(x, in, h + 5) << 8) | opl4_rd(x, in, h + 6));
        if (n > 0xFFFF) n = 0;
        if (n && lp >= n) lp = ~0u;
        if (n) si = find_smp(x, VC_YMF278B, in, a, a + n, lp, (uint32_t)(opl4_rd(x, in, h) >> 6), rate);
        if (si >= 0 && x->smp[si].uses == 1) {           /* and how the first note plays it */
            x->smp[si].regs[0] = R[0x02]; x->smp[si].regs[1] = (uint8_t)wn; x->smp[si].regs[2] = (uint8_t)(wn >> 8);
            x->smp[si].regs[3] = R[0x38 + c]; x->smp[si].regs[4] = R[0x20 + c];
        }
        break;
    }
    case VC_GAMEBOY: {
        /* the noise: the chip's own sound of each NR43 setting at volume 15, looped; the envelope as volumes */
        void *g = gb_at(x, in, t);
        GbVoice gv;
        int nr51, audible;
        if (!g) return;
        gbapu_voice(g, 3, &gv);
        nr51 = gbapu_regs(g)[0x15];
        audible = gv.on && gv.dac && ((nr51 >> 3) | (nr51 >> 7)) & 1 && (gv.vol || (gv.env_up && gv.env_pace));
        vol = (int)(64.0 * gv.vol / 15.0 + 0.5);
        if (!audible) { st->keyon = 0; if (st->on) end_note(x, ci, t); return; }
        if (st->keyon != 1 && st->on && st->note >= 0 && x->notes[st->note].ins < 0 &&
            x->smp[-x->notes[st->note].ins - 1].param == gv.nr43) {
            if (vol_moved(vol, st->vol)) add_vol(x, ci, t, vol);
            return;
        }
        rate = 44100;
        si = find_smp(x, VC_GAMEBOY, in, gv.nr43, gv.nr43 + 1u, 0, gv.nr43, rate);
        break;
    }
    case VC_NES: {
        void *a = nes_at(x, in, t);
        NesVoice nv;
        uint32_t key;
        int cur = st->on && st->note >= 0 && x->notes[st->note].ins < 0 ? -x->notes[st->note].ins - 1 : -1;
        if (!a) return;
        ila_nes_voice(a, c, &nv);
        if (!nv.on) { if (st->on) end_note(x, ci, t); st->keyon = 0; return; }
        if (c == 3) {                   /* noise: a sample of the chip's for each period and mode, its envelope as volumes */
            key = 0x10000u | (uint32_t)(nv.duty | nv.mode << 4);
            vol = (nv.vol * 64 + 7) / 15;
            if (st->keyon != 1 && cur >= 0 && x->smp[cur].start == key) {
                if (vol_moved(vol, st->vol) || (!vol) != (!st->vol)) add_vol(x, ci, t, vol);
                return;
            }
            rate = nes_noise_rate(v->clock[VC_NES], nv.duty, nv.mode);
            si = find_smp(x, VC_NES, in, key, key + 1, key, (uint32_t)nv.mode, rate);
            break;
        }
        /* DMC: its sample decoded from the memory it plays (identified by its bytes: banks change), at its rate */
        if (st->keyon != 1 && cur >= 0 && st->on) {
            if (nv.hz > 1) add_pitch(x, ci, t, nv.hz);
            return;
        }
        rate = nv.hz;
        si = find_smp(x, VC_NES, in, nv.addr, nv.addr + nv.len, nv.mode ? nv.addr : ~0u,
                      (nes_hash(ila_nes_mem(a), nv.addr, nv.len) & ~1u) | (nv.mode & 1), rate);   /* looped or not: two samples */
        if (si >= 0 && x->smp[si].uses == 1) x->smp[si].regs[0] = (uint8_t)nv.level;
        break;
    }
    case VC_YM2610: {
        const uint8_t *P0 = x->opn[in][0], *P1 = x->opn[in][1];
        if (!st->keyon) {
            if (c < 15) {
                int k = c - 9, lvl = P1[0x08 + k] & 0x1f, tot = P1[0x01] & 0x3f;
                pcm_vol(x, ci, t, (int)(64.0 * ila_exp2(-((31 - lvl) * 0.75 + (63 - tot) * 0.75) / 6.0206) + 0.5));
            } else {
                uint32_t dn = ((uint32_t)P0[0x1A] << 8) | P0[0x19];
                if (dn) add_pitch(x, ci, t, v->clock[VC_YM2610] / 144.0 * dn / 65536.0);
                pcm_vol(x, ci, t, P0[0x1B] * 64 / 255);
            }
            return;
        }
        if (c < 15) {
            int k = c - 9, lvl = P1[0x08 + k] & 0x1f, tot = P1[0x01] & 0x3f;
            uint32_t a = ((uint32_t)P1[0x18 + k] << 16) | ((uint32_t)P1[0x10 + k] << 8);
            uint32_t b = (((uint32_t)P1[0x28 + k] << 16) | ((uint32_t)P1[0x20 + k] << 8)) + 256;
            rate = v->clock[VC_YM2610] / 432.0;
            if (b > a) si = find_smp(x, VC_YM2610, in, a, b, ~0u, 0xA, rate);
            vol = (int)(64.0 * ila_exp2(-((31 - lvl) * 0.75 + (63 - tot) * 0.75) / 6.0206) + 0.5);
        } else {
            uint32_t a = ((uint32_t)P0[0x13] << 16) | ((uint32_t)P0[0x12] << 8);
            uint32_t b = (((uint32_t)P0[0x15] << 16) | ((uint32_t)P0[0x14] << 8)) + 256;
            uint32_t dn = ((uint32_t)P0[0x1A] << 8) | P0[0x19];
            rate = v->clock[VC_YM2610] / 144.0 * dn / 65536.0;
            if (b > a && dn) si = find_smp(x, VC_YM2610, in, a, b, (P0[0x10] & 0x10) ? a : ~0u, 0xB, rate);
            vol = P0[0x1B] * 64 / 255;
        }
        break;
    }
    case VC_YM2608: {                                   /* its ADPCM voice (channel 15): as the Y8950's */
        const uint8_t *P1 = x->opn[in][1];
        uint32_t dn = ((uint32_t)P1[0x0A] << 8) | P1[0x09];
        double sr = opna_adpcm_rate(x, in);
        int sh = opna_shift(P1);
        if (c != 15) return;
        if (!st->keyon) {
            if (dn) add_pitch(x, ci, t, sr * dn / 65536.0);
            pcm_vol(x, ci, t, P1[0x0B] * 64 / 255);
            return;
        }
        {
            uint32_t a = (((uint32_t)P1[0x03] << 8) | P1[0x02]) << sh, b = ((((uint32_t)P1[0x05] << 8) | P1[0x04]) + 1) << sh;
            rate = sr * dn / 65536.0;
            if (b > a && dn) si = find_smp(x, VC_YM2608, in, a, b, (P1[0x00] & 0x10) ? a : ~0u, (uint32_t)sh, rate);
            if (si >= 0) x->smp[si].regs[0] = P1[0x01];
            vol = P1[0x0B] * 64 / 255;
        }
        break;
    }
    case VC_Y8950: {
        const uint8_t *R = x->y8950[in];
        uint32_t dn = ((uint32_t)R[0x11] << 8) | R[0x10];
        double sr = (v->clock[VC_Y8950] & 0x3fffffff) / 72.0;
        int sh = R[0x08] & 3 ? 5 : 2;
        if (!st->keyon) {
            if (dn) add_pitch(x, ci, t, sr * dn / 65536.0);
            pcm_vol(x, ci, t, R[0x12] * 64 / 255);
            return;
        }
        {
            uint32_t a = (((uint32_t)R[0x0A] << 8) | R[0x09]) << sh, b = ((((uint32_t)R[0x0C] << 8) | R[0x0B]) + 1) << sh;
            if (!(R[0x07] & 0x20)) return;           /* fed by the CPU: there is no sample to take */
            rate = sr * dn / 65536.0;
            if (b > a && dn) si = find_smp(x, VC_Y8950, in, a, b, (R[0x07] & 0x10) ? a : ~0u, (uint32_t)sh, rate);
            if (si >= 0) x->smp[si].regs[0] = R[0x08];
            vol = R[0x12] * 64 / 255;
        }
        break;
    }
    default: return;
    }
    st->keyon = 0;
    if (si >= 0) start_pcm(x, ci, t, si, rate, vol);
}

/* a voice's volume, or a balance, changed: its wave and noise notes look again; a DDA sound being written takes it
 * as a volume change (or, just after a silent start, as its first volume and pan) */
static void hu_mark_level(Ctx *x, int in, int v, uint32_t t)
{
    struct HuRun *R = &x->hu_run[in][v];
    if (x->key[VC_HUC6280][in][v]) mark(x, VC_HUC6280, in, v, 0);
    if (v >= 4 && x->key[VC_HUC6280][in][8 + v]) mark(x, VC_HUC6280, in, 8 + v, 0);
    if (R->on) {
        int vol = hu_vol(x, in, v, x->hu_ctl[in][v] & 31), was = R->nv ? R->vv[R->nv - 1] : R->vol0, ci = x->key[VC_HUC6280][in][6 + v] - 1;
        int pg = R->nv ? R->vp[R->nv - 1] : R->pg0;
        if (ci < 0) return;
        pan_settle(x, ci, t);                                        /* the pan now, and its share of the volume */
        if (t - R->t0 < 441 && !R->nv && !R->vol0) {                 /* heard only from here */
            R->vol0 = vol; R->pan0 = x->st[ci].pan; R->pg0 = x->st[ci].pg;
        } else if ((vol_moved(vol, was) || x->st[ci].pg != pg) && R->nv < 48) {
            R->vt[R->nv] = t; R->vv[R->nv] = (int8_t)vol; R->vp[R->nv++] = (uint8_t)x->st[ci].pg;
        }
    }
}

/* HuC6280 DDA: the values the CPU writes to a voice, one after the other, are a sound. It starts at the first write
 * heard and ends where the writes stop (HU_GAP), where the voice holds one value (HU_QUIET: the drivers that write
 * all the time, silence between the sounds), or where it is switched off or on again. A sound already heard, or
 * the start of one, is that sample again; one that goes on longer than it takes its place */
static void dda_end(Ctx *x, int in, int c)
{
    struct HuRun *R = &x->hu_run[in][c];
    uint32_t kept, tl, tend, k;
    int ci, si = -1, i;
    double rate;
    if (!R->on) return;
    R->on = 0;
    kept = R->n; tl = R->last;
    if (R->nconst >= 8) { kept = R->n - R->nconst + 1; tl = R->tconst; }      /* the value held at the end: silence */
    if (kept < 16 || tl <= R->t0) return;
    rate = (kept - 1) * 44100.0 / (double)(tl - R->t0);
    tend = tl + (uint32_t)(44100.0 / rate + 0.5);
    ci = chan_index(x, VC_HUC6280, in, 6 + c);
    if (ci < 0) return;
    for (i = 0; i < x->nsmp && si < 0; i++) {
        PcmSmp *p = &x->smp[i];
        uint32_t m = p->end - p->start;
        if (p->chip != VC_HUC6280 || p->param != HU_DDA || p->inst != in) continue;
        if (rate > p->rate * 1.025 || rate < p->rate / 1.025) continue;
        if (memcmp(x->hu_dda + p->start, R->buf, m < kept ? m : kept)) continue;
        si = i;
        p->uses++;
    }
    if (si < 0 || kept > x->smp[si].end - x->smp[si].start) {
        /* a new sound, or a longer one: its values join the others */
        if (x->hu_dda_len + kept > x->hu_dda_cap) {
            uint32_t nc = (x->hu_dda_len + kept) * 2 + 65536;
            uint8_t *nb = (uint8_t *)realloc(x->hu_dda, nc);
            if (!nb) return;
            x->hu_dda = nb; x->hu_dda_cap = nc;
        }
        memcpy(x->hu_dda + x->hu_dda_len, R->buf, kept);
        if (si >= 0) { x->smp[si].start = x->hu_dda_len; x->smp[si].end = x->hu_dda_len + kept; }
        else si = find_smp(x, VC_HUC6280, in, x->hu_dda_len, x->hu_dda_len + kept, ~0u, HU_DDA, rate);
        x->hu_dda_len += kept;
    }
    if (si < 0) return;
    start_pcm(x, ci, R->t0, si, rate, R->vol0);
    if (x->st[ci].note >= 0) { x->notes[x->st[ci].note].pan = (int8_t)R->pan0; x->notes[x->st[ci].note].pg = (uint8_t)R->pg0; }
    for (k = 0; k < (uint32_t)R->nv; k++) if (R->vt[k] < tend) {
        int pg = x->st[ci].pg;
        x->st[ci].pg = R->vp[k];                                     /* as it was then */
        add_vol(x, ci, R->vt[k], R->vv[k]);
        x->st[ci].pg = pg;
    }
    end_note(x, ci, tend);
}

static void dda_write(Ctx *x, int in, int c, uint8_t v, uint32_t t)
{
    struct HuRun *R = &x->hu_run[in][c];
    if (R->on && t - R->last > HU_GAP) dda_end(x, in, c);
    if (!(x->hu_ctl[in][c] & 0x80)) return;              /* not heard */
    if (!R->on) {
        int ci;
        if (R->quiet && v == R->qv) return;
        ci = chan_index(x, VC_HUC6280, in, 6 + c);
        if (ci < 0) return;
        R->quiet = 0;
        R->on = 1; R->t0 = t; R->n = 0; R->nv = 0; R->nconst = 0;
        R->vol0 = hu_vol(x, in, c, x->hu_ctl[in][c] & 31);
        pan_settle(x, ci, t);
        R->pan0 = x->st[ci].pan; R->pg0 = x->st[ci].pg;
    }
    if (R->n && v == R->prev) R->nconst++; else { R->nconst = 1; R->tconst = t; }
    if (R->n == R->cap) {
        uint32_t nc = R->cap ? R->cap * 2 : 4096;
        uint8_t *nb = (uint8_t *)realloc(R->buf, nc);
        if (!nb) return;
        R->buf = nb; R->cap = nc;
    }
    R->buf[R->n++] = v;
    R->last = t; R->prev = v;
    if (R->nconst > 1 && t - R->tconst >= HU_QUIET) { dda_end(x, in, c); R->quiet = 1; R->qv = v; }
}

/* YM2612 DAC (0x8n stream from the PCM data bank) */
static void dac_finish(Ctx *x)
{
    int ci, si;
    double rate;
    if (x->dac_run < 0) return;
    x->dac_run = -1;
    if (x->dac_count < 16 || x->dac_last <= x->dac_t0) return;
    rate = x->dac_count * 44100.0 / (double)(x->dac_last - x->dac_t0);
    ci = chan_index(x, VC_YM2612, 0, 6);
    if (ci < 0) return;
    snprintf(x->info[ci].name, sizeof(x->info[ci].name), "YM2612 DAC");
    if (x->st[ci].pdirty) pan_settle(x, ci, x->dac_t0);
    si = find_smp(x, VC_YM2612, 0, x->dac_start, x->dac_start + x->dac_count, ~0u, 0, rate);
    if (si < 0) return;
    start_pcm(x, ci, x->dac_t0, si, rate, 64);
    end_note(x, ci, x->dac_last);
}

static void dac_event(Ctx *x, const VgmEvent *e)
{
    if (e->op == 0xE0) {
        dac_finish(x);
        x->dac_pos = rd_le32(vgm_raw(x->v, e) + 1);
        x->dac_run = 0;                  /* armed: the run starts at the first sample */
        x->dac_count = 0;
        x->dac_start = x->dac_pos;
        x->dac_t0 = e->time;
        return;
    }
    /* 0x8n */
    if (x->dac_run >= 0 && x->dac_count && e->time - x->dac_last > 2205) dac_finish(x);
    if (x->dac_run < 0) { x->dac_run = 0; x->dac_count = 0; x->dac_start = x->dac_pos; x->dac_t0 = e->time; }
    if (!x->dac_count) x->dac_t0 = e->time;
    x->dac_count++;
    x->dac_pos++;
    x->dac_last = e->time + (e->op & 15);
}

static void load_blocks(Ctx *x)
{
    const VgmFile *v = x->v;
    uint32_t i;
    IlaBuf dac;
    buf_init(&dac);
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        const uint8_t *r;
        uint32_t size, type;
        int inst;
        ChipRom *rom = NULL;
        if (e->kind != VE_RAW || e->op != 0x67) continue;
        r = vgm_raw(v, e);
        type = r[2]; size = rd_le32(r + 3); inst = (int)(size >> 31); size &= 0x7fffffff;
        if (type == 0x00) { buf_put(&dac, r + 7, size); continue; }
        switch (type) {
        case 0x80: rom = &x->rom_spcm[inst]; break;
        case 0x82: rom = &x->rom_adpa; break;
        case 0x83: rom = &x->rom_adpb; break;
        case 0x88: rom = &x->rom_y8950[inst]; break;
        case 0x81: rom = &x->ram_opna[inst]; break;
        case 0x8B: rom = &x->rom_oki[inst]; break;
        case 0x8F: rom = &x->rom_qs; break;
        case 0x8D:                      /* the ASIC 219's bytes are swapped in pairs (as libvgm) */
            if (v->c140_type == 2 && size >= 8) {
                uint8_t *sw = (uint8_t *)malloc(size);
                uint32_t k, n = (size - 8) & ~1u;
                if (sw) {
                    for (k = 0; k < n; k += 2) { sw[k] = r[15 + k + 1]; sw[k + 1] = r[15 + k]; }
                    chiprom_write(&x->rom_c140[inst], rd_le32(r + 7), rd_le32(r + 11), sw, n);
                    free(sw);
                }
                continue;
            }
            rom = &x->rom_c140[inst];
            break;
        case 0x94: rom = &x->rom_k7[inst]; break;
        case 0xBE: rom = &x->rom_n52[inst]; break;
        case 0xBF: rom = &x->rom_n54[inst]; break;
        case 0x84: rom = &x->rom_opl4[inst]; break;
        case 0x87: rom = &x->ram_opl4[inst]; break;
        default: break;
        }
        if (rom && size >= 8) chiprom_write(rom, rd_le32(r + 7), rd_le32(r + 11), r + 15, size - 8);
    }
    x->dac = dac.data; x->dac_len = dac.size;
}

/* render one sample through a chip core (ADPCM decoding stays exact) */
static int16_t *render_core(ChipType t, uint32_t clock, ChipRom *rom, ChipRomType rt,
                            void (*setup)(ChipCore *, const PcmSmp *), const PcmSmp *p, uint32_t frames, uint32_t *rate_out)
{
    ChipCore *c = chip_create(t, clock, 44100);
    int16_t *st, *mono;
    uint32_t i;
    if (!c) return NULL;
    if (rom->data) chip_write_rom(c, rt, rom->size, 0, rom->data, rom->size);
    setup(c, p);
    if (frames > chip_rate(c) * 30) frames = chip_rate(c) * 30;     /* callers cap their own lengths (10 s, the OKIM6295 30) */
    st = (int16_t *)malloc((size_t)frames * 4);
    mono = (int16_t *)malloc((size_t)frames * 2);
    if (!st || !mono) { free(st); free(mono); chip_destroy(c); return NULL; }
    chip_render(c, st, frames);
    for (i = 0; i < frames; i++) mono[i] = clip16((st[i * 2] + st[i * 2 + 1]) / 2 * 2);
    *rate_out = chip_rate(c);
    free(st);
    chip_destroy(c);
    return mono;
}
static void setup_n52(ChipCore *c, const PcmSmp *p) { chip_write(c, 0, 0, p->param & 15); }
static void setup_oki(ChipCore *c, const PcmSmp *p)
{
    int k;
    chip_write(c, 0, 0x0E, p->regs[0]); chip_write(c, 0, 0x0F, p->regs[5]);
    for (k = 0; k < 4; k++) chip_write(c, 0, 0x10 + k, p->regs[1 + k]);
    chip_write(c, 0, 0, 0x80 | (p->param & 0x7f)); chip_write(c, 0, 0, 0x10);
}
static void setup_adpa(ChipCore *c, const PcmSmp *p)
{
    chip_write(c, 1, 0x01, 0x3F); chip_write(c, 1, 0x08, 0xDF);
    chip_write(c, 1, 0x10, (p->start >> 8) & 255); chip_write(c, 1, 0x18, p->start >> 16);
    chip_write(c, 1, 0x20, ((p->end - 256) >> 8) & 255); chip_write(c, 1, 0x28, (p->end - 256) >> 16);
    chip_write(c, 1, 0x00, 0x01);
}
static uint32_t g_adpb_delta;
static void setup_adpb(ChipCore *c, const PcmSmp *p)
{
    chip_write(c, 0, 0x11, 0xC0);
    chip_write(c, 0, 0x12, (p->start >> 8) & 255); chip_write(c, 0, 0x13, p->start >> 16);
    chip_write(c, 0, 0x14, ((p->end - 256) >> 8) & 255); chip_write(c, 0, 0x15, (p->end - 256) >> 16);
    chip_write(c, 0, 0x19, g_adpb_delta & 255); chip_write(c, 0, 0x1A, g_adpb_delta >> 8);
    chip_write(c, 0, 0x1B, 0xFF);
    chip_write(c, 0, 0x10, 0x80);
}

static void setup_y8950(ChipCore *c, const PcmSmp *p)
{
    int sh = p->regs[0] & 3 ? 5 : 2;
    uint32_t a = p->start >> sh, b = (p->end >> sh) - 1;
    chip_write(c, 0, 0x08, p->regs[0] & 3);
    chip_write(c, 0, 0x09, a & 255); chip_write(c, 0, 0x0A, a >> 8);
    chip_write(c, 0, 0x0B, b & 255); chip_write(c, 0, 0x0C, b >> 8);
    chip_write(c, 0, 0x10, g_adpb_delta & 255); chip_write(c, 0, 0x11, g_adpb_delta >> 8);
    chip_write(c, 0, 0x12, 0xFF);
    chip_write(c, 0, 0x07, 0xA0);                  /* play from memory */
}

/* the YM2608's ADPCM voice alone, from memory, at full level (the RAM's format from the first note, register 1) */
static void setup_opna(ChipCore *c, const PcmSmp *p)
{
    int sh = p->regs[0] & 3 ? 5 : 2;
    uint32_t a = p->start >> sh, b = (p->end >> sh) - 1;
    chip_write(c, 1, 0x01, 0xC0 | (p->regs[0] & 3));
    chip_write(c, 1, 0x02, a & 255); chip_write(c, 1, 0x03, a >> 8);
    chip_write(c, 1, 0x04, b & 255); chip_write(c, 1, 0x05, b >> 8);
    chip_write(c, 1, 0x09, g_adpb_delta & 255); chip_write(c, 1, 0x0A, g_adpb_delta >> 8);
    chip_write(c, 1, 0x0B, 0xFF);
    chip_write(c, 1, 0x00, 0xA0);                  /* play from memory */
}
static void setup_gbnoise(ChipCore *c, const PcmSmp *p)
{
    chip_write(c, 0, 0x16, 0x80); chip_write(c, 0, 0x14, 0x77); chip_write(c, 0, 0x15, 0x88);
    chip_write(c, 0, 0x11, 0xF0); chip_write(c, 0, 0x12, p->param & 255); chip_write(c, 0, 0x13, 0x80);
}

static void setup_drum(ChipCore *c, const PcmSmp *p)
{
    static const uint8_t base[5] = { 0x20, 0x40, 0x60, 0x80, 0xE0 };
    int b, s;
    chip_write(c, 0, 0x01, 0x20);
    for (b = 0; b < 5; b++) for (s = 0; s < 6; s++) chip_write(c, 0, base[b] + 0x10 + s, p->regs[b * 6 + s]);
    for (s = 0; s < 3; s++) { chip_write(c, 0, 0xA6 + s, p->regs[30 + s]); chip_write(c, 0, 0xB6 + s, p->regs[33 + s]); chip_write(c, 0, 0xC6 + s, p->regs[36 + s]); }
    chip_write(c, 0, 0xBD, 0x20);
    chip_write(c, 0, 0xBD, 0x20 | (0x10 >> p->param));
}

/* a YMF278B wave as the chip plays it for the first note that uses it: one voice keyed on with that note's octave
 * and F-number (the envelope's speed depends on them), the envelope and LFO the wave's header gives, at the chip's
 * 44.1 kHz. Up to 6 s, until silent; a sound still held then loops a stretch as long as its wave's loop */
static void opl4_sample(Ctx *x, PcmSmp *p, uint32_t n)
{
    ChipCore *c = chip_create(CHIP_CORE_YMF278B, 33868800, 44100);
    const ChipRom *rom = &x->rom_opl4[p->inst], *ram = &x->ram_opl4[p->inst];
    uint32_t max = 44100 * 6, len = 0, quiet = 0, k, wn = p->regs[1] | ((uint32_t)p->regs[2] << 8);
    int16_t st[2 * 512];
    int peak = 1;
    if (!c) return;
    if (rom->data) chip_write_rom(c, CHIPROM_MAIN, rom->size, 0, rom->data, rom->size);
    if (ram->data) chip_write_rom(c, CHIPROM_RAM, ram->size, 0, ram->data, ram->size);
    p->data = (int16_t *)malloc((size_t)max * 2);
    if (!p->data) { chip_destroy(c); return; }
    chip_write(c, 1, 0x05, 0x03);                           /* NEW, NEW2: the wavetable answers */
    chip_write(c, 2, 0x02, p->regs[0]);
    chip_write(c, 2, 0x38, p->regs[3]);
    chip_write(c, 2, 0x20, (p->regs[4] & 0xFE) | ((wn >> 8) & 1));
    chip_write(c, 2, 0x08, wn & 255);                       /* the wave: its header sets the envelope */
    chip_write(c, 2, 0x50, 0x01);                           /* level 0 at once (level direct), not a glide to it */
    chip_write(c, 2, 0x68, 0x80);                           /* key on, both sides */
    while (len < max) {
        uint32_t m = max - len < 512 ? max - len : 512;
        chip_render(c, st, m);
        for (k = 0; k < m; k++) {
            int v = (st[k * 2] + st[k * 2 + 1]) / 2, a = v < 0 ? -v : v;
            p->data[len + k] = (int16_t)v;
            if (a > peak) peak = a;
            quiet = a * 2000 < peak ? quiet + 1 : 0;        /* -66 dB of its peak */
        }
        len += m;
        if (quiet >= 4410 && len > n / 4) { len -= quiet - 64; break; }
    }
    chip_destroy(c);
    p->len = len;
    p->srate = 44100;
    if (len == max && p->loop != ~0u && p->loop < n) {
        uint32_t ll = (uint32_t)((n - p->loop) * 44100.0 / p->rate + 0.5);       /* the wave's loop, in output samples */
        if (ll && ll < len / 2) { p->llen = ll; p->lstart = len - ll; }
    }
}

/* NES noise: the chip's sequence at period index pidx, full volume, averaged over each output sample (as the chip
 * plays it at 44.1 kHz); the short mode loops whole cycles of its 93 steps, the long one half a second */
static void nes_noise_sample(const VgmFile *v, PcmSmp *p)
{
    static const uint16_t per[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
    static const uint16_t pal[16] = { 4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778 };
    uint32_t clock = v->clock[VC_NES], P, n, i, lfsr = 1, left;
    int mode = (int)(p->start >> 4) & 1, pidx = (int)(p->start & 15);
    double cps;                                 /* CPU cycles an output sample */
    P = (clock < 1730000 ? pal : per)[pidx];
    cps = clock / p->rate;
    if (mode) { double k = 1; while (ila_floor(k * 93.0 * P / cps + 0.5) < 256) k++; n = (uint32_t)ila_floor(k * 93.0 * P / cps + 0.5); }
    else { n = (uint32_t)(32767.0 * P / cps + 0.5); if (n > 22050) n = 22050; if (n < 256) n = 256; }
    p->data = (int16_t *)malloc((size_t)n * 2);
    if (!p->data) return;
    {   /* a sample's worth of cycles at a time, with the fraction carried */
        double acc = 0, t = 0, edge = 0;
        left = P;
        for (i = 0; i < n; i++) {
            double end = (i + 1) * cps, hi = 0;
            while (t < end) {
                double nx = edge + left, upto = nx < end ? nx : end;
                if (!(lfsr & 1)) hi += upto - t;
                t = upto;
                if (t >= nx) {
                    uint32_t fb = (lfsr ^ (lfsr >> (mode ? 6 : 1))) & 1;
                    lfsr = (lfsr >> 1) | (fb << 14);
                    edge = nx; left = P;
                }
            }
            acc = hi / cps;                     /* 0..1 of the sample high */
            p->data[i] = (int16_t)((acc * 2 - 1) * 16000);
        }
    }
    p->len = n; p->srate = (uint32_t)(p->rate + 0.5);
    p->lstart = 0; p->llen = n;
}

/* NES DMC: the bytes it played, found again among the memory's states (the RAM blocks in the stream's order) by their
 * hash, decoded from the output level it started at: one step of 2 a bit, held between 0 and 127; the mean taken away */
static void nes_dmc_sample(const VgmFile *v, PcmSmp *p)
{
    uint8_t *ram = (uint8_t *)calloc(1, 0x8000);
    uint32_t i, n = p->end - p->start, k, found = 0;
    if (!ram) return;
    for (i = 0; i < v->nev && !found; i++) {
        int inst; uint32_t addr, len; const uint8_t *d;
        if (v->ev[i].kind != VE_RAW || !nes_block(&v->ev[i], v, &inst, &addr, &d, &len) || inst != p->inst) continue;
        for (k = 0; k < len; k++) if (((addr + k) & 0xFFFF) >= 0x8000) ram[((addr + k) & 0xFFFF) - 0x8000] = d[k];
        found = (nes_hash(ram, p->start, n) & ~1u) == (p->param & ~1u);
    }
    if (!found) { free(ram); return; }
    p->data = (int16_t *)malloc((size_t)n * 8 * 2);
    if (p->data) {
        int lv = p->regs[0];
        double sum = 0;
        for (i = 0; i < n * 8; i++) {
            uint8_t b = ram[(p->start - 0x8000 + i / 8) & 0x7FFF];
            if ((b >> (i & 7)) & 1) { if (lv <= 125) lv += 2; }
            else if (lv >= 2) lv -= 2;
            p->data[i] = (int16_t)lv;
            sum += lv;
        }
        sum /= n * 8;
        for (i = 0; i < n * 8; i++) p->data[i] = (int16_t)((p->data[i] - sum) * 256);
        p->len = n * 8;
        p->srate = (uint32_t)(p->rate + 0.5);
        if (p->loop != ~0u) { p->lstart = 0; p->llen = p->len; }
    }
    free(ram);
}

static void trim_tail(PcmSmp *p)
{
    while (p->len > 64 && p->data[p->len - 1] > -64 && p->data[p->len - 1] < 64 && !p->llen) p->len--;
}

static void extract_pcm(Ctx *x)
{
    const VgmFile *v = x->v;
    int i;
    for (i = 0; i < x->nsmp; i++) {
        PcmSmp *p = &x->smp[i];
        uint32_t k, n = p->end - p->start;
        report(x, 30 + i * 10 / x->nsmp);
        if (n > 4u * 1024 * 1024) n = 4u * 1024 * 1024;
        switch (p->chip) {
        case VC_K007232: {
            /* from the start through the end mark; a loop target outside that gets its own bytes after it */
            const ChipRom *r = &x->rom_k7[p->inst];
            uint32_t tail = 0, ls = 0, ll = 0, m, wave;
            if (p->loop != ~0u) {
                if (p->loop >= p->start && p->loop < p->end) { ls = p->loop - p->start; ll = n - ls; }
                else { tail = k7_end(r, p->loop) - p->loop; if (p->loop >= r->size) tail = 0; ls = n; ll = tail; }
            }
            m = n + tail;
            wave = ll;
            while (ll && ll < 64) { m += ll; ll *= 2; }       /* a wave of a few bytes, written out: same pitch */
            p->data = (int16_t *)malloc((size_t)m * 2);
            if (!p->data) break;
            for (k = 0; k < n + tail; k++) {
                uint32_t a = k < n ? p->start + k : p->loop + (k - n);
                p->data[k] = (int16_t)(((chiprom_rd(r, a) & 0x7F) - 0x40) * 512);
            }
            for (; k < m; k++) p->data[k] = p->data[k - wave];
            p->len = m;
            p->srate = (uint32_t)(p->rate + 0.5);
            p->lstart = ls; p->llen = ll;
            break;
        }
        case VC_OKIM6258:                    /* the phrase as the chip decodes it from rest: two samples a byte */
            if (!(p->param & SMP_CAP) || p->end > x->ncap) break;
            p->srate = (uint32_t)(p->rate + 0.5);
            p->data = (int16_t *)malloc((size_t)n * 4);
            if (!p->data) break;
            ila_m58_decode(x->cap + p->start, n, p->data, (int)(p->param & 1), p->srate);
            p->len = n * 2;
            break;
        case VC_C140: {
            const ChipRom *r = &x->rom_c140[p->inst];
            p->data = (int16_t *)malloc((size_t)n * 2);
            if (!p->data) break;
            for (k = 0; k < n; k++) {
                uint8_t b = chiprom_rd(r, p->start + k);
                p->data[k] = !(p->param & 1) ? (int16_t)((int8_t)b << 8) : (p->param & 2) ? ila_c219_mulaw(b) : ila_c140_mulaw(b);
            }
            p->len = n;
            p->srate = (uint32_t)(p->rate + 0.5);
            if (p->loop != ~0u && p->loop >= p->start && p->loop < p->end) { p->lstart = p->loop - p->start; p->llen = n - p->lstart; }
            break;
        }
        case VC_SEGAPCM: case VC_QSOUND: case VC_YM2612: {
            const ChipRom *r = p->chip == VC_SEGAPCM ? &x->rom_spcm[p->inst] : &x->rom_qs;
            p->data = (int16_t *)malloc((size_t)n * 2);
            if (!p->data) break;
            for (k = 0; k < n; k++) {
                uint32_t a = p->start + k;
                if (p->chip == VC_YM2612 && (p->param & SMP_CAP)) p->data[k] = (int16_t)(((a < x->ncap ? x->cap[a] : 0x80) - 0x80) << 8);
                else if (p->chip == VC_YM2612) p->data[k] = (int16_t)(((a < x->dac_len ? x->dac[a] : 0x80) - 0x80) << 8);
                else if (p->chip == VC_SEGAPCM) p->data[k] = (int16_t)(((int)chiprom_rd(r, a) - 0x80) << 8);
                else p->data[k] = (int16_t)((int8_t)chiprom_rd(r, a) << 8);
            }
            p->len = n;
            p->srate = (uint32_t)(p->rate + 0.5);
            if (p->loop != ~0u && p->loop >= p->start && p->loop < p->end) { p->lstart = p->loop - p->start; p->llen = n - p->lstart; }
            break;
        }
        case VC_YMF278B:
            opl4_sample(x, p, n);
            break;
        case VC_NAMCO52XX:          /* the sample through the chip's core: its DAC and the board's filter */
            p->data = render_core(CHIP_CORE_NAMCO52XX, v->clock[VC_NAMCO52XX] | ((v->clkflag[VC_NAMCO52XX] & 1) ? 0x80000000u : 0),
                                  &x->rom_n52[p->inst], CHIPROM_MAIN, setup_n52, p, (uint32_t)((uint64_t)n * 2 * 44100 * 384 / (v->clock[VC_NAMCO52XX] ? v->clock[VC_NAMCO52XX] : 1536000)) + 2205, &p->srate);
            p->len = p->data ? (uint32_t)((uint64_t)n * 2 * 44100 * 384 / (v->clock[VC_NAMCO52XX] ? v->clock[VC_NAMCO52XX] : 1536000)) + 2205 : 0;
            if (p->len > p->srate * 10) p->len = p->srate * 10;
            p->rate = p->srate;
            break;
        case VC_NAMCO54XX: {        /* the recorded sound as it is */
            const ChipRom *r = &x->rom_n54[p->inst];
            uint32_t count = chiprom_rd(r, 0) | ((uint32_t)chiprom_rd(r, 1) << 8), base = 4 + 8 * count;
            p->data = (int16_t *)malloc((size_t)n * 2);
            if (!p->data) break;
            for (k = 0; k < n; k++) {
                uint32_t q = base + 2 * (p->start + k);
                p->data[k] = (int16_t)(chiprom_rd(r, q) | (chiprom_rd(r, q + 1) << 8));
            }
            p->len = n;
            p->srate = (uint32_t)(p->rate + 0.5);
            break;
        }
        case VC_NAMCOWSG:        /* a run of speech */
            p->data = wsg_run_render(v, p->inst, p->start, p->end, p->param & 0xFF, &p->len);
            p->srate = WSG_SRATE; p->rate = WSG_SRATE; p->lstart = 0; p->llen = 0;
            break;
        case VC_GAMEBOY: {       /* one second of the noise, looped whole (a 15-bit LFSR repeats far later) */
            static ChipRom none;
            if (p->param & 0x100) {     /* a run of streamed wave RAM */
                p->data = gb_run_render(v, p->inst, p->start, p->end, &p->len);
                p->srate = GB_SRATE; p->rate = GB_SRATE; p->lstart = 0; p->llen = 0;
                break;
            }
            p->data = render_core(CHIP_CORE_GAMEBOY, (v->clock[VC_GAMEBOY] ? v->clock[VC_GAMEBOY] : 4194304) | ((v->clkflag[VC_GAMEBOY] & 1) ? 0x80000000u : 0),
                                  &none, CHIPROM_MAIN, setup_gbnoise, p, 44100, &p->srate);
            p->len = p->data ? 44100 : 0;
            p->lstart = 0; p->llen = p->len;
            p->rate = p->srate;
            break;
        }
        case VC_NES:
            if (p->start & 0x10000) nes_noise_sample(v, p);
            else nes_dmc_sample(v, p);
            break;
        case VC_HUC6280:
            if (p->param == HU_DDA) {                   /* the values written, at the rate they were written */
                if (!x->hu_dda || p->end > x->hu_dda_len) break;      /* not kept: made again only by a conversion */
                p->data = (int16_t *)malloc((size_t)n * 2);
                if (!p->data) break;
                for (k = 0; k < n; k++) p->data[k] = (int16_t)(((int)x->hu_dda[p->start + k] - 16) * 2048);
                p->len = n;
                p->srate = (uint32_t)(p->rate + 0.5);
            } else {                                    /* a noise: the chip's, half a second in a loop */
                ChipCore *c = chip_create(CHIP_CORE_HUC6280, v->clock[VC_HUC6280], 44100);
                int16_t *st = (int16_t *)malloc(22050 * 4);
                p->data = (int16_t *)malloc(22050 * 2);
                if (c && st && p->data) {
                    chip_write(c, 0, 1, 0xFF); chip_write(c, 0, 0, 4); chip_write(c, 0, 5, 0xFF);
                    chip_write(c, 0, 7, 0x80 | (p->param & 31)); chip_write(c, 0, 4, 0x9F);
                    chip_render(c, st, 4410);
                    chip_render(c, st, 22050);
                    for (k = 0; k < 22050; k++) p->data[k] = clip16(st[k * 2] * 5);
                    p->len = 22050; p->srate = 44100; p->lstart = 0; p->llen = 22050;
                } else { free(p->data); p->data = NULL; }
                free(st);
                if (c) chip_destroy(c);
            }
            break;
        case VC_OKIM6295:
            p->data = render_core(CHIP_OKIM6295, v->clock[VC_OKIM6295] | ((v->clkflag[VC_OKIM6295] & 1) ? 0x80000000u : 0),
                                  &x->rom_oki[p->inst], CHIPROM_MAIN, setup_oki, p, n * 2 + 64, &p->srate);
            /* up to 30 s: B.Rap Boys plays its music as phrases of 15-17 s across two NMK112 banks. 10 s when asked and in
             * the compact conversions: a module for a game has no room for them */
            {
                uint32_t sec = (x->opt->short_pcm || x->opt->quality >= 2 || x->opt->loop_ms > 0) ? 10 : 30;
                p->len = p->data ? (n * 2 + 64 < p->srate * sec ? n * 2 + 64 : p->srate * sec) : 0;
            }
            break;
        case VC_YM3812: case VC_YM3526:
            p->data = render_core(vgm_is_opl3(v, p->chip) ? CHIP_CORE_OPL3BANK : CHIP_YM3812, v->clock[p->chip] * (vgm_is_opl3(v, p->chip) ? 4 : 1),
                                  &x->rom_oki[0], CHIPROM_MAIN, setup_drum, p, 44100, &p->srate);
            p->len = p->data ? (44100 < p->srate * 10 ? 44100 : p->srate * 10) : 0;
            if (vgm_is_opl3(v, p->chip)) for (n = 0; n < p->len; n++) p->data[n] /= 2;     /* as the chip patches */
            p->rate = p->srate;
            break;
        case VC_Y8950: {
            uint32_t sr = (v->clock[VC_Y8950] & 0x3fffffff) / 72, dn = (uint32_t)(p->rate * 65536.0 / sr + 0.5), fr;
            if (!dn) dn = 1;
            g_adpb_delta = dn;
            fr = (uint32_t)((uint64_t)n * 2 * 65536 / dn) + 64;
            p->data = render_core(CHIP_CORE_Y8950, v->clock[VC_Y8950], &x->rom_y8950[p->inst], CHIPROM_ADPCM_B, setup_y8950, p, fr, &p->srate);
            p->len = p->data ? (fr < p->srate * 10 ? fr : p->srate * 10) : 0;
            break;
        }
        case VC_YM2608: {
            /* the core runs at clock / 48 and its ADPCM steps at clock / 144 (a new core: prescaler /6, whatever the song
             * set): rendered 3 times as long, then averaged by 3 */
            uint32_t dn = (uint32_t)(p->rate * 65536.0 / (v->clock[VC_YM2608] / 144.0) + 0.5), fr, sr;
            int16_t *raw;
            if (!dn) dn = 1;
            if (dn > 0xFFFF) dn = 0xFFFF;
            g_adpb_delta = dn;
            fr = (uint32_t)((uint64_t)n * 2 * 65536 / dn) * 3 + 64;
            raw = render_core(CHIP_CORE_YM2608, v->clock[VC_YM2608], &x->ram_opna[p->inst], CHIPROM_ADPCM_B, setup_opna, p, fr, &sr);
            if (!raw) break;
            if (fr > sr * 10) fr = sr * 10;
            p->len = fr / 3;
            p->data = (int16_t *)malloc((size_t)p->len * 2);
            if (p->data) for (k = 0; k < p->len; k++) p->data[k] = clip16(((int32_t)raw[k * 3] + raw[k * 3 + 1] + raw[k * 3 + 2]) / 3);
            p->srate = sr / 3;
            free(raw);
            break;
        }
        case VC_YM2610:
            if (p->param == 0xA) {
                uint32_t fr, sr;
                int16_t *raw = render_core(CHIP_YM2610, v->clock[VC_YM2610], &x->rom_adpa, CHIPROM_ADPCM_A, setup_adpa, p, n * 2 * 3 + 64, &sr);
                if (!raw) break;
                fr = n * 2 * 3 + 64; if (fr > sr * 10) fr = sr * 10;
                p->len = fr / 3;
                p->data = (int16_t *)malloc((size_t)p->len * 2);
                if (p->data) for (k = 0; k < p->len; k++) p->data[k] = clip16(((int32_t)raw[k * 3] + raw[k * 3 + 1] + raw[k * 3 + 2]) / 3 * 2);
                p->srate = sr / 3;
                free(raw);
            } else {
                uint32_t dn = (uint32_t)(p->rate * 65536.0 / (v->clock[VC_YM2610] / 144.0) + 0.5), fr;
                if (!dn) dn = 1;
                g_adpb_delta = dn;
                fr = (uint32_t)((uint64_t)n * 2 * 65536 / dn) + 64;
                p->data = render_core(CHIP_YM2610, v->clock[VC_YM2610], &x->rom_adpb, CHIPROM_ADPCM_B, setup_adpb, p, fr, &p->srate);
                p->len = p->data ? (fr < p->srate * 10 ? fr : p->srate * 10) : 0;
            }
            break;
        default: break;
        }
        if (p->data) trim_tail(p);
    }
}

/* mark the sounding channels that follow a hardware envelope */
static void env_tick(Ctx *x)
{
    int ci;
    for (ci = 0; ci < x->nchan; ci++) {
        const V2SChannel *ch = &x->info[ci];
        const uint8_t *R;
        int c = ch->ch;
        if (ch->chip == VC_GAMEBOY) { if (x->st[ci].on) x->st[ci].dirty = 1; continue; }
        if (ch->chip == VC_NES) { x->st[ci].dirty = 1; continue; }      /* its counters and envelopes run by themselves */
        if (ch->chip == VC_HUC6280) { if (!c && hu_lfo_on(x, ch->inst) && x->st[ci].on) x->st[ci].dirty = 1; continue; }
        if (ch->chip == VC_AY8910) R = x->ay[ch->inst];
        else if ((ch->chip == VC_YM2203 || ch->chip == VC_YM2608 || ch->chip == VC_YM2610) && c >= 6) { R = x->opn[ch->inst][0]; c -= 6; }
        else continue;
        if ((R[8 + c] & 0x10) && x->st[ci].on) x->st[ci].dirty = 1;
    }
}

/* pcm: settle the sample chips (at every new time) or the synthesis chips (after a burst) */
static void settle(Ctx *x, uint32_t t, int pcm)
{
    int ci;
    x->now = t;
    for (ci = 0; ci < x->nchan; ci++) {
        ChState *s = &x->st[ci];
        Eval ev;
        int fm;
        VgmChip chip = x->info[ci].chip;
        if ((chip == VC_OKIM6295 || chip == VC_SEGAPCM || chip == VC_QSOUND || chip == VC_K007232 || chip == VC_YMF278B ||
             chip == VC_NAMCO52XX || chip == VC_NAMCO54XX || chip == VC_C140) != pcm) continue;
        if (s->pdirty) pan_settle(x, ci, t);
        if (!s->dirty) continue;
        s->dirty = 0;
        if (is_pcm_chan(&x->info[ci])) { pcm_settle(x, ci, t); continue; }
        if (!eval_channel(x, ci, &ev)) { s->keyon = 0; continue; }
        if (chip == VC_GAMEBOY) {
            /* a trigger starts a note, and so does a voice heard again or a new duty or wave; a retrigger soon after the
             * last one, at the same pitch and sound and not louder, is the driver making its envelope: a volume.
             * Pitch moves without a trigger (sweeps, vibratos, slides) are pitch moves */
            int in = x->info[ci].inst, c = x->info[ci].ch, same = 0;
            if (c == 2 && x->ngbrun[in]) {
                const GbRun *R = x->gbrun[in];
                int k;
                while (x->gbcur[in] < x->ngbrun[in] && R[x->gbcur[in]].t1 <= t) x->gbcur[in]++;
                if (x->gbrun_on[in] && (x->gbcur[in] >= x->ngbrun[in] || x->gbrun_on[in] - 1 != x->gbcur[in] || t < R[x->gbcur[in]].t0)) {
                    if (s->on) end_note(x, ci, R[x->gbrun_on[in] - 1].t1);   /* the run is over: the voice as it is now */
                    x->gbrun_on[in] = 0; s->keyon = 1;
                }
                k = x->gbcur[in];
                if (k < x->ngbrun[in] && t + GB_BURST >= R[k].t0) {
                    if (x->gbrun_on[in] != k + 1) {
                        const GbRun *q = &R[R[k].key];
                        int si = find_smp(x, VC_GAMEBOY, in, q->e0, q->e1, ~0u, 0x100, GB_SRATE);
                        if (s->on && s->note == x->nnotes - 1 && x->notes[s->note].t0 + GB_BURST >= R[k].t0) {
                            x->nnotes--; x->info[ci].notes--; s->on = 0;      /* the trigger that began the run */
                        }
                        if (s->on) end_note(x, ci, t);
                        x->gbrun_on[in] = k + 1;
                        if (x->st[ci].pdirty) pan_settle(x, ci, t);
                        if (si >= 0) start_pcm(x, ci, R[k].t0 > t ? t : R[k].t0, si, GB_SRATE, 64);
                    }
                    s->keyon = 0;
                    continue;
                }
            }
            if (s->on && s->note >= 0 && x->notes[s->note].ins >= 0)
                same = !memcmp(x->pat[x->notes[s->note].ins].u.wave.wave, ev.p.u.wave.wave, 32) &&
                       ev.hz / s->hz < 1.029 && s->hz / ev.hz < 1.029;
            if (!ev.audible) { if (s->on) end_note(x, ci, t); }
            else if (s->on && s->note == x->nnotes - 1 && t - x->notes[s->note].t0 < GB_BURST &&
                     x->notes[s->note].t0 >= x->gb_trig[in][c] && s->keyon) {
                /* the driver wrote the voice over a few samples (volume, then the trigger): one note, as the trigger
                 * leaves it */
                x->nnotes--; x->info[ci].notes--; s->on = 0;
                start_note(x, ci, x->notes[x->nnotes].t0, &ev);
            }
            else if ((s->keyon && !(same && t - x->gb_trig[in][c] < GB_RETRIG && ev.vol <= s->vol)) || !s->on ||
                     (x->notes[s->note].ins >= 0 && memcmp(x->pat[x->notes[s->note].ins].u.wave.wave, ev.p.u.wave.wave, 32))) start_note(x, ci, t, &ev);
            else {
                add_pitch(x, ci, t, ev.hz);
                if (vol_moved(ev.vol, s->vol)) add_vol(x, ci, t, ev.vol);
            }
            if (s->keyon) x->gb_trig[in][c] = t;
            s->keyon = 0;
            continue;
        }
        if (chip == VC_NAMCOWSG && x->nwrun[x->info[ci].inst]) {
            /* a voice in a run of speech plays the run's sample (its lowest voice) or nothing */
            int in = x->info[ci].inst, c = x->info[ci].ch, k;
            const WsgRun *R = x->wrun[in];
            while (x->wcur[in] < x->nwrun[in] && R[x->wcur[in]].t1 <= t) x->wcur[in]++;
            if (x->wrun_on[in] && (x->wcur[in] >= x->nwrun[in] || x->wrun_on[in] - 1 != x->wcur[in] || t < R[x->wcur[in]].t0)) {
                const WsgRun *q = &R[x->wrun_on[in] - 1];
                int li = x->key[VC_NAMCOWSG][in][q->lead] - 1;
                if (li >= 0 && x->st[li].on && x->st[li].note >= 0 && x->notes[x->st[li].note].ins < 0) end_note(x, li, q->t1);
                x->wrun_on[in] = 0;
            }
            k = x->wcur[in];
            if (k < x->nwrun[in] && t + 64 >= R[k].t0 && ((R[k].mask >> c) & 1)) {
                if (c == R[k].lead && x->wrun_on[in] != k + 1) {
                    const WsgRun *q = &R[R[k].key];
                    int si = find_smp(x, VC_NAMCOWSG, in, q->e0, q->e1, ~0u, 0x100u | q->mask, WSG_SRATE);
                    if (s->on) end_note(x, ci, t);
                    x->wrun_on[in] = k + 1;
                    if (si >= 0) start_pcm(x, ci, R[k].t0 > t ? t : R[k].t0, si, WSG_SRATE, 64);
                } else if (c != R[k].lead && s->on) end_note(x, ci, t);
                s->keyon = 0;
                continue;
            }
        }
        fm = chip_info(ev.p.chip)->family == CHIPFAM_FM || ev.p.chip == CHIP_SID;    /* key on / key off notes */
        /* a YM2413 frequency of next to nothing (block 0, F-number 10 at most): how some drivers rest, the key still down.
         * The chip is silent; a note or a release here would not be */
        if (IS_OPL(chip) && ((x->v->opll >> x->info[ci].inst) & 1) && x->info[ci].ch < 9 && ev.hz < 1.0) {
            ev.audible = 0;
            if (s->tail) { int n0 = x->nvols; add_vol(x, ci, t, 0); if (x->nvols > n0) x->vols[n0].stop = 1; s->tail = 0; }
        }
        if (s->keyon && ev.audible) start_note(x, ci, t, &ev);
        else if (!ev.audible) { if (s->on) { int ni = s->note; end_note(x, ci, t); if (ni >= 0) x->notes[ni].t1 += ev.end_delay; } }
        else if (!s->on) { if (!fm) start_note(x, ci, t, &ev); }
        else if (!fm && ev.hz > 1 && s->hz > 1 && (ev.hz / s->hz > 1.029 || s->hz / ev.hz > 1.029)
                 && !(chip == VC_NES && (!x->nes_pw[x->info[ci].inst][x->info[ci].ch % 6] || x->info[ci].ch == 2))
                 && !(chip == VC_HUC6280 && x->info[ci].ch < 6)) start_note(x, ci, t, &ev);
                 /* NES: a pitch that moves with no period written is the sweep unit or the FDS modulation: a slide;
                  * the triangle never restarts its wave while it sounds;
                  * HuC6280: a wave voice never restarts its wave for a new frequency (the LFO moves it too): only switched
                  * on (bit 7 of register 4) or after a silence is it a new note. A glide written a semitone a frame became a
                  * new note every 17 ms, the wave restarted each time (Detana TwinBee 17, voice 5: «less fizzy») */
        else if (!fm && x->notes[s->note].ins >= 0 && ev.p.chip == CHIP_NAMCO_WSG &&
                 memcmp(ev.p.u.wave.wave, x->pat[x->notes[s->note].ins].u.wave.wave, 32)) start_note(x, ci, t, &ev);   /* another wave */
        else if (chip == VC_NES && x->notes[s->note].ins >= 0 && memcmp(ev.p.u.wave.wave, x->pat[x->notes[s->note].ins].u.wave.wave, 32))
            start_note(x, ci, t, &ev);         /* a new duty, a new FDS wave: another instrument */
        else if (chip != VC_NES && !fm && x->notes[s->note].ins >= 0 && ev.p.u.psg.noise != x->pat[x->notes[s->note].ins].u.psg.noise) start_note(x, ci, t, &ev);
        else if (chip == VC_HUC6280 && x->notes[s->note].ins >= 0 && memcmp(ev.p.u.wave.wave, x->pat[x->notes[s->note].ins].u.wave.wave, 32)) start_note(x, ci, t, &ev);
        else {
            if (ev.hz > 1) add_pitch(x, ci, t, ev.hz);      /* FM legato / slides, small PSG moves */
            if (vol_moved(ev.vol, s->vol)) add_vol(x, ci, t, ev.vol);
        }
        s->keyon = 0;
        if (chip == VC_NES) x->nes_pw[x->info[ci].inst][x->info[ci].ch % 6] = 0;
    }
}

/* the loudest settings of the voices whose instruments are rendered at the level the song needs */

/* the attenuation fm_norm() would take out of a channel with these registers; on an OPN slot + 0, 8, 4, 12 are
 * operators 1 to 4, on an OPM + 0, 16, 8, 24 */
static int fm_atten(const uint8_t *tl, int step, int alg, int clip)
{
    static const int so[4] = { 0, 2, 1, 3 };
    int k, mn = 127, h = 0;
    double sum = 0;
    for (k = 0; k < 4; k++) if ((carriers[alg & 7] >> k) & 1 && (tl[so[k] * step] & 127) < mn) mn = tl[so[k] * step] & 127;
    if (!clip) return mn;
    for (k = 0; k < 4; k++) if ((carriers[alg & 7] >> k) & 1) sum += ila_exp2(-((tl[so[k] * step] & 127) - mn) * 0.75 / 6.0206);
    while (sum > 1.001) { sum *= ila_exp2(-0.75 / 6.0206); h++; }
    return h > mn ? 0 : mn - h;
}

static void find_fm_tops(Ctx *x, const VgmFile *v, uint32_t start, uint32_t end)
{
    static uint8_t R[VC_COUNT][2][2][256];      /* chip, instance, port */
    static uint8_t on[VC_COUNT][2][9];
    static const VgmChip fm[7] = { VC_YM3526, VC_YM2151, VC_YM3812, VC_YM2203, VC_YM2608, VC_YM2610, VC_YM2612 };
    uint32_t i, since = 0;
    int c, dirty = 0;
    memset(R, 0, sizeof R); memset(on, 0, sizeof on);
    memset(x->fm_top, 255, sizeof x->fm_top);
    for (i = 0; i <= v->nev; i++) {
        const VgmEvent *e = i < v->nev ? &v->ev[i] : NULL;
        int in, r, p, k;
        if (e && e->time >= end) e = NULL;
        if (dirty && (!e || e->time > since + 88)) {     /* a burst of writes is over (the levels inside it are no one's) */
            for (c = 0; c < 7; c++) for (in = 0; in < 2; in++) for (k = 0; k < 9; k++) {
                VgmChip ch = fm[c];
                int a;
                if (on[ch][in][k] != 2) continue;
                on[ch][in][k] = 1;
                if (since < start) continue;
                if (ch == VC_YM2151) a = fm_atten(&R[ch][in][0][0x60 + k], 8, R[ch][in][0][0x20 + k], 0);
                else if (IS_OPL(ch)) {
                    static const int off[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
                    int m = R[ch][in][0][0x40 + off[k]] & 63;
                    a = R[ch][in][0][0x43 + off[k]] & 63;
                    if ((R[ch][in][0][0xC0 + k] & 1) && m < a) a = m;
                    if (vgm_is_opl3(v, ch) && k < 6 && ((R[ch][in][0][3] >> (k % 3)) & 1)) {      /* a four-operator pair */
                        OplPatch p4;
                        int q, car;
                        if (k >= 3) continue;
                        p4.four = 1; p4.con = R[ch][in][0][0xC0 + k] & 1; p4.con2 = R[ch][in][0][0xC3 + k] & 1;
                        car = chippatch_opl_carriers(&p4);
                        for (a = 63, q = 0; q < 4; q++)
                            if ((car >> q) & 1) { m = R[ch][in][0][0x40 + off[k + (q & 2 ? 3 : 0)] + (q & 1) * 3] & 63; if (m < a) a = m; }
                    }
                } else a = fm_atten(&R[ch][in][k / 3][0x40 + k % 3], 4, R[ch][in][k / 3][0xB0 + k % 3], ch == VC_YM2612);
                if (a < x->fm_top[ch]) x->fm_top[ch] = (uint8_t)a;
            }
            dirty = 0;
        }
        if (!e) break;
        if (e->kind != VE_WRITE) continue;
        for (c = 0; c < 7 && fm[c] != (VgmChip)e->chip; c++) ;
        if (c == 7) continue;
        c = e->chip; in = e->inst & 1; r = e->reg & 255; p = c == VC_YM2608 || c == VC_YM2610 || c == VC_YM2612 ? e->port & 1 : 0;
        R[c][in][p][r] = (uint8_t)e->val;
        if (!dirty) { dirty = 1; since = e->time; }
        /* the channels to look at: the one keyed on, and one whose levels change while its key is down */
        if (c == VC_YM2151) {
            if (r == 8) on[c][in][e->val & 7] = e->val & 0x78 ? 2 : 0;
            else if (((r >= 0x60 && r < 0x80) || (r >= 0x20 && r < 0x28)) && on[c][in][r & 7]) on[c][in][r & 7] = 2;
        } else if (IS_OPL(c)) {
            if (r >= 0xB0 && r < 0xB9) on[c][in][r - 0xB0] = e->val & 0x20 ? 2 : 0;
            else if ((r >= 0x40 && r < 0x56) || (r >= 0xC0 && r < 0xC9)) { for (k = 0; k < 9; k++) if (on[c][in][k]) on[c][in][k] = 2; }
        } else if (r == 0x28 && !p) {
            if ((e->val & 3) != 3) on[c][in][((e->val >> 2) & 1) * 3 + (e->val & 3)] = e->val & 0xF0 ? 2 : 0;
        } else if (((r >= 0x40 && r < 0x50) || (r >= 0xB0 && r < 0xB3)) && (r & 3) < 3 && on[c][in][p * 3 + (r & 3)]) on[c][in][p * 3 + (r & 3)] = 2;
    }
    for (c = 0; c < VC_COUNT; c++) if (x->fm_top[c] == 255) x->fm_top[c] = 0;
}

static void find_tops(Ctx *x, const VgmFile *v, uint32_t start, uint32_t end)
{
    uint32_t i;
    uint8_t tl[4] = { 63, 63, 63, 63 };
    int top = 63;
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        VgmChip c = (VgmChip)e->chip;
        if (e->time >= end) break;
        if (e->kind != VE_WRITE) continue;
        if (c == VC_C140 && (e->reg & 15) < 2 && e->reg < (v->c140_type == 2 ? 0x100 : 0x180)) {
            if (e->val > x->c140_top) x->c140_top = (uint8_t)e->val;
        } else if ((c == VC_AY8910 || ((c == VC_YM2203 || c == VC_YM2608 || c == VC_YM2610) && !e->port)) && e->reg >= 8 && e->reg <= 10) {
            int l = e->val & 0x10 ? 15 : e->val & 15;
            if (l > x->psg_top[c]) x->psg_top[c] = (uint8_t)l;
        } else if (c == VC_YM3812 || c == VC_YM3526) {
            if (e->reg == 0x53) tl[OPL_UNIT(c, e->inst & 1)] = e->val & 63;
            if (e->reg == 0xBD && (e->val & 0x30) == 0x30 && e->time >= start && tl[OPL_UNIT(c, e->inst & 1)] < top) top = tl[OPL_UNIT(c, e->inst & 1)];
        }
    }
    x->bd_over = 2.0 * ila_exp2(-(top * 0.75) / 6.0206);
    if (x->bd_over < 1) x->bd_over = 1;
}

static int collect(Ctx *x, const VgmFile *v, uint32_t start, uint32_t end)
{
    uint32_t i, last = 0;
    uint32_t first = 0;                  /* first write of the current burst */
    uint32_t tick_from = 0;
    int ci;
    load_blocks(x);
    find_tops(x, v, start, end);
    find_fm_tops(x, v, start, end);
    x->dac_run = -1;
    if (v->clock[VC_SID]) x->sid_per = sid_call_period(v);
    if (v->clock[VC_NAMCOWSG]) { wsg_runs(x, 0); if (v->dual[VC_NAMCOWSG]) wsg_runs(x, 1); }
    memset(x->spcm_ram, 0xff, sizeof(x->spcm_ram));     /* SegaPCM RAM resets to 0xFF (all channels off) */
    x->k7[0][0x10] = x->k7[0][0x13] = x->k7[1][0x10] = x->k7[1][0x13] = 255;   /* K007232 reset volumes */
    if (v->clock[VC_NES]) x->env_used = 1;              /* NES: look at its channels every 10 ms */
    for (i = 0; i < 2; i++) {               /* the OKIM6258 as the header sets it */
        uint8_t fl = v->header_len > 0x94 ? v->header[0x94] : 0;
        x->m58[i].clock = v->clock[VC_OKIM6258] & 0x3fffffff;
        x->m58[i].div = fl & 3; x->m58[i].bits10 = !(fl & 8);
        x->m58[i].clkb[0] = (uint8_t)x->m58[i].clock; x->m58[i].clkb[1] = (uint8_t)(x->m58[i].clock >> 8);
        x->m58[i].clkb[2] = (uint8_t)(x->m58[i].clock >> 16); x->m58[i].clkb[3] = (uint8_t)(x->m58[i].clock >> 24);
    }
    x->ss = vgm_streams_new(v);
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        if (!(i & 1023)) report(x, (int)((uint64_t)i * 25 / v->nev));
        /* evaluate when a burst of writes is over, not at every new sample: some drivers key a
         * note on and only then write its frequency, a sample or two later */
        if (e->time != last) settle(x, last < start ? start : last, 1);
        if (e->time - last > 3 || e->time - first > 88) {
            settle(x, first < start ? start : first, 0);
            first = e->time;
        }
        /* a running hardware envelope changes the volume with no write: look every 10 ms */
        if (x->env_used && e->time - last > 441 + 88) {
            uint32_t tk, stop = e->time < end ? e->time : end;
            for (tk = last + 441; tk + 88 < stop; tk += 441) { env_tick(x); settle(x, tk < start ? start : tk, 0); }
            tick_from = tk - 441;
        } else if (x->env_used && e->time - tick_from > 441 && e->time - last > 3) {
            env_tick(x); settle(x, last < start ? start : last, 0);
            tick_from = e->time;
        }
        last = e->time;
        if (x->ss) stream_writes(x, e->time < end ? e->time : end);
        if (e->time >= end) break;
        x->ev_i = i + 1;
        if (e->kind == VE_WRITE && !(e->flags & VEF_MUTED) &&
            ((e->chip != VC_NAMCOWSG && e->chip != VC_NAMCO52XX && e->chip != VC_NAMCO54XX) || v->clock[e->chip])) {
            on_write(x, e);              /* a Namco board's chip at clock 0 is not there (the player leaves it out too) */
        }
        else if (e->kind == VE_RAW && ((e->op & 0xF0) == 0x80 || e->op == 0xE0) && !(e->flags & VEF_MUTED)) dac_event(x, e);
        else if (e->kind == VE_RAW && e->op == 0x67 && v->clock[VC_NES]) {
            int in; uint32_t a, n; const uint8_t *d;
            if (nes_block(e, v, &in, &a, &d, &n) && nes_at(x, in, e->time)) ila_nes_ram(x->nes[in], a, d, n);
        }
        else if (e->kind == VE_RAW && e->op >= 0x90 && e->op <= 0x95 && !(e->flags & VEF_MUTED)) stream_command(x, e);
    }
    if (x->ss) stream_writes(x, end);
    settle(x, last < start ? start : last, 1);
    settle(x, first < start ? start : first, 0);
    if (x->env_used) {                       /* a hardware envelope still running after the last write */
        uint32_t tk;
        for (tk = last + 441; tk + 88 < end; tk += 441) { env_tick(x); settle(x, tk < start ? start : tk, 0); }
    }
    dac_finish(x);
    for (ci = 0; ci < 12; ci++) dda_end(x, ci / 6, ci % 6);
    sdac_finish(x);
    for (i = 0; i < 2; i++) m58_close(x, (int)i, end);
    for (ci = 0; ci < x->nchan; ci++) end_note(x, ci, end);
    /* notes that started before the range begin at its start */
    for (i = 0; i < (uint32_t)x->nnotes; i++) {
        if (x->notes[i].t0 < start) x->notes[i].t0 = start;
        if (x->notes[i].t1 < x->notes[i].t0) x->notes[i].t1 = x->notes[i].t0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* grid detection                                                       */
/* ------------------------------------------------------------------ */
static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static uint32_t detect_grid(const Ctx *x)
{
    uint32_t *on, *d, n = 0, nd = 0, i;
    double u, best_u = 735 * 8, best = -1;
    if (x->nnotes < 4) return 735 * 8;
    on = (uint32_t *)malloc(x->nnotes * sizeof(uint32_t));
    d = (uint32_t *)malloc(x->nnotes * sizeof(uint32_t));
    if (!on || !d) { free(on); free(d); return 735 * 8; }
    for (i = 0; i < (uint32_t)x->nnotes; i++) on[n++] = x->notes[i].t0;
    qsort(on, n, sizeof(uint32_t), cmp_u32);
    for (i = 1; i < n; i++) {
        uint32_t dd = on[i] - on[i - 1];
        if (dd > 100 && dd < 44100 * 3) d[nd++] = dd;
    }
    if (nd < 3) { free(on); free(d); return 735 * 8; }
    /* score candidate units, coarse to fine; keep the largest unit whose
     * score is close to the best one */
    {
        double scores[400], units[400];
        int nc = 0, k;
        for (u = 22050; u >= 300 && nc < 400; u *= 0.985) {
            int good = 0;
            for (i = 0; i < nd; i++) {
                double q = d[i] / u, r = q - ila_floor(q + 0.5);
                if (q >= 0.5 && (r < 0 ? -r : r) < 0.1) good++;
            }
            units[nc] = u; scores[nc] = (double)good / nd; nc++;
        }
        for (k = 0; k < nc; k++) if (scores[k] > best) best = scores[k];
        for (k = 0; k < nc; k++) if (scores[k] >= best * 0.97) { best_u = units[k]; break; }
    }
    /* refine on the matching deltas */
    {
        double s = 0, w = 0;
        for (i = 0; i < nd; i++) {
            double q = d[i] / best_u, kq = ila_floor(q + 0.5), r = q - kq;
            if (kq >= 1 && (r < 0 ? -r : r) < 0.1) { s += d[i]; w += kq; }
        }
        if (w > 0) best_u = s / w;
    }
    /* musical row: search 40..300 ms for the longest row on which most
     * onsets fall, each candidate with its best phase (circular histogram
     * of the residues, absolute tolerance because drivers with fractional
     * tempo jitter by up to one tick); then refine by linear regression */
    {
        double tick = best_u, cu, bu = best_u, bs = -1, bph = 0;
        static double sc[700], cuv[700], phv[700];
        int nc = 0, k2;
        for (cu = 44100 * 0.30; cu >= 44100 * 0.04 && nc < 700; cu *= 0.996) {
            int hist[64], h, best_h = 0, bestc = -1, w;
            double tol = 0.5 * tick + 0.01 * cu, chance;
            memset(hist, 0, sizeof(hist));
            for (i = 0; i < n; i++) {
                double q = on[i] / cu;
                hist[(int)((q - ila_floor(q)) * 64) & 63]++;
            }
            w = (int)(tol / cu * 64 + 0.5);
            if (w < 1) w = 1;
            for (h = 0; h < 64; h++) {
                int c = 0, j;
                for (j = -w; j <= w; j++) c += hist[(h + j) & 63];
                if (c > bestc) { bestc = c; best_h = h; }
            }
            /* hit rate above what random onsets would score */
            chance = (2.0 * w + 1) / 64.0;
            sc[nc] = chance < 1 ? ((double)bestc / n - chance) / (1 - chance) : 0;
            cuv[nc] = cu; phv[nc] = (best_h + 0.5) / 64.0 * cu;
            if (sc[nc] > bs) bs = sc[nc];
            nc++;
        }
        for (k2 = 0; k2 < nc; k2++) if (sc[k2] >= bs - 0.03) { bu = cuv[k2]; bph = phv[k2]; break; }
        if (bs >= 0.5) {
            double sk = 0, st = 0, skk = 0, skt = 0, cnt = 0, tol = 0.5 * tick + 0.01 * bu;
            for (i = 0; i < n; i++) {
                double q = (on[i] - bph) / bu, kq = ila_floor(q + 0.5), r = (q - kq) * bu;
                if ((r < 0 ? -r : r) <= tol) { sk += kq; st += on[i]; skk += kq * kq; skt += kq * (double)on[i]; cnt++; }
            }
            if (cnt > 2 && cnt * skk - sk * sk > 0) {
                double slope = (cnt * skt - sk * st) / (cnt * skk - sk * sk);
                if (slope > bu * 0.95 && slope < bu * 1.05) bu = slope;
            }
            best_u = bu;
        }
    }
    free(on); free(d);
    return (uint32_t)(best_u + 0.5);
}

/* The detected row is a musical one, too coarse for the volume envelopes and the fast
 * figures that make up a chip sound: split it in a whole number of parts of about 20 ms or
 * less, as long as the song still fits in the blocks. The beat stays on the grid. */
static uint32_t fine_row(uint32_t u, uint32_t length, int *parts)
{
    uint32_t shortest = (uint32_t)(2.5 * 44100 / 255) + 1;      /* one tick at the fastest tempo */
    uint32_t n = (u + 881) / 882;
    if (n < 1) n = 1;
    while (n > 1 && (u / n < shortest || length / (u / n) >= (uint32_t)MAX_BLOCKS * 64)) n--;
    if (parts) *parts = (int)n;
    return u / n;
}

/* How far the note onsets fall from a grid of rows of u samples, with the phase that suits them best: the share
 * of onsets more than lim samples off. *phase gets that phase (0..u-1). Drivers whose tick wanders (the sound CPU
 * timed by the main one) fit no long row: their notes would move by tens of ms */
static double grid_miss(const Ctx *x, uint32_t s, uint32_t u, double lim, uint32_t *phase)
{
    uint32_t i, n = 0, bad = 0, hist[128], h, bh = 0, bc = 0;
    int w = (int)(lim / u * 128), j;
    if (w > 63) w = 63;
    memset(hist, 0, sizeof(hist));
    for (i = 0; i < (uint32_t)x->nnotes; i++) { hist[(uint64_t)((x->notes[i].t0 - s) % u) * 128 / u]++; n++; }
    if (!n) { *phase = 0; return 0; }
    for (h = 0; h < 128; h++) {               /* the phase where most onsets fall within lim */
        uint32_t c = 0;
        for (j = -w; j <= w; j++) c += hist[(h + 128 + j) & 127];
        if (c > bc) { bc = c; bh = h; }
    }
    *phase = (uint32_t)(((uint64_t)bh * 2 + 1) * u / 256);
    for (i = 0; i < (uint32_t)x->nnotes; i++) {
        uint32_t r = (x->notes[i].t0 - s + u - *phase) % u;
        if ((r > u / 2 ? u - r : r) > lim) bad++;
    }
    return (double)bad / n;
}

/* first onset, used to align the grid phase */
static uint32_t first_onset(const Ctx *x)
{
    uint32_t i, f = 0xFFFFFFFFu;
    for (i = 0; i < (uint32_t)x->nnotes; i++) if (x->notes[i].t0 < f) f = x->notes[i].t0;
    return f;
}

/* ------------------------------------------------------------------ */
/* level of a converted channel against the original, linear. The chip's level
 * in the VGM player times how much quieter our instrument of that kind comes
 * out (dB, measured channel by channel with host/tests/v2s_ab.py) */
/* NES: the level of each channel's instruments against the chip (pulse 1, 2, triangle, noise, DMC, FDS), measured
 * on each channel alone (docs/CONVERSIONI.md) */
static const double nes_db[6] = { -3.2, -3.2, 0.75, -4.5, 4.8, 3.0 };

static double channel_gain(const VgmFile *v, const V2SChannel *c)
{
    double db = 12.3;                       /* chip instruments: FM, PSG, SCC, SSG */
    switch (c->chip) {
    case VC_AY8910:   db = 12.0; break;
    case VC_SEGAPCM:  db = 0.0; break;
    case VC_QSOUND:   db = -9.2; break;
    case VC_K007232:  db = 6.0; break;
    case VC_NAMCOWSG: db = 12.3; break;     /* MAME recordings of six games, 45 s: -0.5..+1.4 dB (+0.5 on average); 20-30 s ones -2.0..+0.2 */
    case VC_HUC6280:  db = c->ch >= 12 ? HU_NOISE_DB : c->ch >= 6 ? HU_DDA_DB : HU_WAVE_DB; break;
    case VC_YMF278B:  db = 11.8; break;     /* the waves as the chip renders them (opl4_sample) */
    case VC_GAMEBOY:  db = c->ch == 3 ? 5.9 : 10.9; break;   /* SCC waves; the noise as the chip renders it on both sides */
    case VC_NES:      db = nes_db[c->ch < 6 ? c->ch : 0]; break;
    case VC_OKIM6295: db = 5.8; break;
    case VC_OKIM6258: db = 11.2; break;
    case VC_C140:     db = 5.8; break;      /* the note volume is both sides' sum: 37 songs of System 2, 21 and NA-1 / NA-2 */
    case VC_NAMCO52XX: db = 6.6; break;     /* the samples as the core renders them: Bosconian -0.7 dB, Pole Position +0.2 against the listening */
    case VC_NAMCO54XX: db = 12.2; break;    /* the recorded sounds as they are: Bosconian, Galaga */
    case VC_YM2612:   if (c->ch == 6) db = 3.1; break;                   /* DAC */
    case VC_YM2608:   db = c->ch == 15 ? 6.1 : 6.0; break;   /* level of its YM2612 and AY patches, measured against the chip; ADPCM */
    case VC_YM3812: case VC_YM3526: if (c->ch > 9) db = 5.9; break;                    /* drums; the bass drum is an FM voice */
    case VC_YM2610:   if (c->ch == 15) db = 6.8; else if (c->ch >= 9) db = 1.2; break;   /* ADPCM */
    default: break;
    }
    if (vgm_is_opl3(v, c->chip)) db += 6.02;           /* ymfm plays an OPL3 at twice an OPL2's level */
    return vgmplay_chip_gain(v, c->chip, v->orig && IS_OPL(c->chip) ? c->inst : 0) / 256.0 * ila_exp2(db / 6.0206);
}

/* the loudest track stays at 64 and the song's mix gain brings the whole to the original level */
static void balance_tracks(const VgmFile *v, const Ctx *x, const int *chan_track, Song *song)
{
    double g[V2S_MAX_CHAN], top = 0;
    int ci, mg;
    for (ci = 0; ci < x->nchan; ci++) {
        if (chan_track[ci] < 0) continue;
        g[ci] = channel_gain(v, &x->info[ci]);
        if (IS_OPL(x->info[ci].chip) && x->info[ci].ch == 9) g[ci] *= x->bd_over;
        else if (x->info[ci].chip == VC_C140) g[ci] *= (x->c140_top ? x->c140_top : 255) / 255.0;
        else if (x->info[ci].chip == VC_YM2151 || x->info[ci].ch < (IS_OPL(x->info[ci].chip) ? 9 : x->info[ci].chip == VC_YM2203 ? 3 : 6))
            g[ci] *= ila_exp2(-(x->fm_top[x->info[ci].chip] * 0.75) / 6.0206);      /* 0 for the other chips */
        if (g[ci] > top) top = g[ci];
    }
    if (top <= 0) return;
    /* the mix gain stops at 800%: past that the whole tune came out quieter (6 dB on a YM2413 with drums), while the
     * tracks still had room. Now they use it, and only the channel that asked for more than 800% stays short */
    if (top > 8.0) top = 8.0;
    mg = (int)(top * 100.0 + 0.5);
    song->mix_gain = (uint16_t)(mg < 1 ? 1 : mg > 800 ? 800 : mg);
    for (ci = 0; ci < x->nchan; ci++) {
        int vol;
        if (chan_track[ci] < 0) continue;
        vol = (int)(64.0 * g[ci] / top + 0.5);
        song->track[chan_track[ci]].volume = (int8_t)(vol < 1 ? 1 : vol > 64 ? 64 : vol);
    }
}

void v2s_defaults(V2SOptions *o)
{
    memset(o, 0, sizeof(*o));
    o->lpb = 4;
    o->max_tracks = MAX_TRACKS;
    o->render_rate = 22050;
}

static void range_of(const VgmFile *v, const V2SOptions *o, uint32_t *s, uint32_t *e)
{
    *s = o->start;
    *e = o->end ? o->end : v->total_samples;
    if (*e > v->total_samples) *e = v->total_samples;
    if (*s >= *e) *s = 0;
}

static void ctx_free(Ctx *x)
{
    int i;
    sidenv_free(x->senv[0]); sidenv_free(x->senv[1]); x->senv[0] = x->senv[1] = NULL;
    gbapu_free(x->gb[0]); gbapu_free(x->gb[1]); x->gb[0] = x->gb[1] = NULL;
    free(x->gbrun[0]); free(x->gbrun[1]); x->gbrun[0] = x->gbrun[1] = NULL;
    ila_nes_free(x->nes[0]); ila_nes_free(x->nes[1]); x->nes[0] = x->nes[1] = NULL;
    free(x->wrun[0]); free(x->wrun[1]); x->wrun[0] = x->wrun[1] = NULL;
    free(x->notes); free(x->vols); free(x->pits); free(x->pans);
    for (i = 0; i < x->nsmp; i++) free(x->smp[i].data);
    for (i = 0; i < 2; i++) { chiprom_free(&x->rom_oki[i]); chiprom_free(&x->rom_spcm[i]); chiprom_free(&x->rom_c140[i]); }
    chiprom_free(&x->rom_k7[0]); chiprom_free(&x->rom_k7[1]);
    free(x->hu_dda);
    for (i = 0; i < 12; i++) free(x->hu_run[i / 6][i % 6].buf);
    for (i = 0; i < 2; i++) { chiprom_free(&x->rom_n52[i]); chiprom_free(&x->rom_n54[i]); }
    free(x->relc);
    chiprom_free(&x->rom_opl4[0]); chiprom_free(&x->rom_opl4[1]); chiprom_free(&x->ram_opl4[0]); chiprom_free(&x->ram_opl4[1]);
    chiprom_free(&x->rom_qs); chiprom_free(&x->rom_adpa); chiprom_free(&x->rom_adpb); chiprom_free(&x->rom_y8950[0]); chiprom_free(&x->rom_y8950[1]);
    chiprom_free(&x->ram_opna[0]); chiprom_free(&x->ram_opna[1]);
    free(x->dac);
    free(x->cap);
    vgm_streams_free(x->ss); x->ss = NULL;
}

static int extract_view(const VgmFile *v, const InstrSrc *q, Sample *out)
{
    Ctx *x = (Ctx *)calloc(1, sizeof(Ctx));
    PcmSmp *p;
    int ok = 0;
    if (!x) return 0;
    x->v = v; g_ym2149 = (v->ay_type & 0xF0) != 0;
    load_blocks(x);
    p = &x->smp[0];
    p->chip = (VgmChip)q->chip; p->inst = q->inst;
    p->start = q->start; p->end = q->end; p->loop = q->loop; p->param = q->param;
    p->rate = q->rate_mhz / 1000.0;
    memcpy(p->regs, q->regs, sizeof p->regs);
    x->nsmp = 1;
    if (p->end > p->start || p->chip == VC_YM3812) extract_pcm(x);
    if (p->data && p->len) {
        memset(out, 0, sizeof *out);
        out->data = p->data; out->length = p->len; out->bits = 16; out->base_rate = p->srate;
        if (p->llen && p->lstart + p->llen <= p->len) { out->loop_start = p->lstart; out->loop_len = p->llen; }
        p->data = NULL;
        ok = 1;
    }
    ctx_free(x);
    free(x);
    return ok;
}

int v2s_extract(const VgmFile *v, const InstrSrc *q, Sample *out)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = extract_view(w, q, out);
    vgm_opl_view_free(w, &opl);
    return ok;
}

/* an FM chip instrument whose sound stays while the key is down: one of its
 * carriers does not decay in the second stage */
static int ins_of_note(int k, int midi, const int *ck, const int *lo, const int *hi, const int *ins, int n, const int *instr_of)
{
    int j;
    for (j = 0; j < n; j++) if (ck[j] == k && midi >= lo[j] && midi <= hi[j]) return ins[j];
    return instr_of[k];
}

static int holds_on(const Instrument *in)
{
    static const uint8_t carriers[8] = { 8, 8, 8, 8, 10, 14, 14, 15 };
    const FmPatch *f = &in->patch.u.fm;
    int k;
    if (in->type == INST_CHIP && in->patch.chip == CHIP_SID) return (in->patch.u.sid.sr >> 4) != 0;   /* a sustain level */
    if (in->type != INST_CHIP || chip_info(in->patch.chip)->family != CHIPFAM_FM || in->patch.chip == CHIP_YM3812) return 0;
    for (k = 0; k < 4; k++)
        if ((carriers[f->alg & 7] >> k) & 1 && f->op[k].sr <= 1 && f->op[k].sl < 15) return 1;
    return 0;
}

/* the block of a song row */
static int block_of_row(const int *bstart, int nblocks, int row)
{
    int b = row / 64;
    if (b >= nblocks) b = nblocks - 1;
    while (b > 0 && bstart[b] > row) b--;
    while (b + 1 < nblocks && bstart[b + 1] <= row) b++;
    return b;
}

/* the cell of a song row, for blocks of any length */
static Cell *cell_at(Song *s, const int *bstart, int nblocks, int row, int tr)
{
    int b = row / 64;
    if (b >= nblocks) b = nblocks - 1;
    while (b > 0 && bstart[b] > row) b--;
    while (b + 1 < nblocks && bstart[b + 1] <= row) b++;
    return block_cell(s->blocks[b], row - bstart[b], tr);
}

/* a file with only an OPL (YM3526) is converted as if it had an OPL2: a shallow
 * copy of the header with the clock moved over (the data is shared, not freed) */
/* ---------------------------------------------------------------- fewer tracks
 * One track per chip channel leaves most tracks empty most of the time (a channel used only in the intro, drums on
 * three channels that never play together...). Each channel is cut into phrases: from a note after silence to the
 * row where its sound is over (a stop, volume 0, the end of a sample that is not stopped). Each phrase also knows
 * the last row it is heard: after it only a tail below the audible floor is left (a fade, a decaying sample).
 * Phrases are placed, in time order, on the lowest track (of the same level as the chip's) that is
 *   1. silent, or else
 *   2. playing only such a tail, which the new note cuts (it starts at full level there: the rest is not noticed),
 * and only when neither is found on a new track. Low tracks fill first, so each block ends with its last track in
 * use: its width (Block.width) is set there and the empty tracks after it are not stored. */
typedef struct { int src, start, end, hard, out, wrap, pin; } Phrase;   /* pin: 1 = goes on after the loop, 2 = sounds when the loop starts */   /* hard: last row heard; wrap: rows still sounding after the song's end (INT_MAX: for ever) */

/* 0D0y on a row: the volume falls from a to about b over its ticks. Gives how much it falls: 0 = it needs no slide, or
 * has no room for it */
static int fade_row(Cell *c, int a, int b, int tpl)
{
    int n = tpl - 1, y = n > 0 ? (2 * (a - b) + n) / (2 * n) : 0;
    if (a <= b || y < 1) return 0;
    if (y > 15) y = 15;
    if (!c->cmd && !c->arg) { c->cmd = 0x0D; c->arg = (uint8_t)y; }
    else if (!c->cmd2 && !c->arg2) { c->cmd2 = 0x0D; c->arg2 = (uint8_t)y; }
    else if (c->cmd == 0x04) { c->cmd = 0x06; c->arg = (uint8_t)y; }        /* speed and depth stay the last ones */
    else return 0;
    return y * n < a ? y * n : a;
}

/* is volume a near enough to the one sounding (now), so that a row needs no volume of its own? */
static int near_vol(int a, int now) { int d = a > now ? a - now : now - a; return now >= 0 && d <= a / 12; }

static int cell_used(const Cell *c) { return c->note || c->instr || c->vol || c->cmd || c->arg || c->cmd2 || c->arg2; }

#define ENV_WIN 64
#define FOREVER 0x7FFFFFFF
static double g_floor_db = -54.0;        /* below this (dB of full scale, at the mixer's input) a tail is not heard */

static uint16_t *envs[MAX_INSTR + 1];       /* the peak of every ENV_WIN frames, per instrument, while pack_tracks() runs */
static uint32_t nenv[MAX_INSTR + 1];
static uint16_t peak[MAX_INSTR + 1];
static void free_envs(void) { int i; for (i = 0; i <= MAX_INSTR; i++) { free(envs[i]); envs[i] = NULL; nenv[i] = 0; peak[i] = 0; } }

static void make_env(const Instrument *in, int i)
{
    uint32_t n = (in->smp.length + ENV_WIN - 1) / ENV_WIN, w, k;
    uint16_t *e = (uint16_t *)malloc((n ? n : 1) * sizeof(uint16_t));
    int top = 0;
    if (!e) return;
    for (w = 0; w < n; w++) {
        int pk = 0;
        for (k = w * ENV_WIN; k < (w + 1) * ENV_WIN && k < in->smp.length; k++) {
            int v = in->smp.data[k] < 0 ? -in->smp.data[k] : in->smp.data[k];
            if (v > pk) pk = v;
        }
        e[w] = (uint16_t)pk;
        if (pk > top) top = pk;
    }
    envs[i] = e, nenv[i] = n, peak[i] = (uint16_t)top;
}

/* Rows a note started on this row sounds when nothing stops it (floor_db = 0: to its last frame), or is heard
 * (floor_db < 0: until it stays below that level for good); FOREVER for a loop or a synth */
static int sound_rows(const Song *song, int ins, int note, uint32_t u, double gain, double floor_db)
{
    const Instrument *in = ins ? &song->instr[ins] : NULL;
    uint64_t rate;
    double frames_per_row;
    uint32_t heard;
    if (!in || in->type == INST_EMPTY) return 0;
    if (in->smp.loop_len || in->synth) return FOREVER;
    if (!in->smp.length) return 0;
    rate = instr_note_rate(in, note);
    if (!rate) return FOREVER;
    frames_per_row = (double)rate / 65536.0 * u / 44100.0;     /* sample frames played in one row */
    if (frames_per_row <= 0) return FOREVER;
    heard = in->smp.length;
    if (floor_db < 0 && envs[ins] && gain > 0) {
        const double floor_lvl = 32768.0 * ila_exp2(floor_db / 6.0206) / gain;
        long w = (long)nenv[ins] - 1;
        while (w >= 0 && envs[ins][w] < floor_lvl) w--;
        heard = w < 0 ? 0 : (uint32_t)(w + 1) * ENV_WIN;
        if (heard > in->smp.length) heard = in->smp.length;
    }
    return (int)(heard / frames_per_row) + 1;
}

/* a phrase goes only on a track that sounds as its channel's: the same volume, pan (left or right side), mute
 * and echo. The track keeps that pan, whatever its new place */
static int same_settings(const TrackSettings *a, const TrackSettings *b)
{
    return a->volume == b->volume && a->pan == b->pan && a->mute == b->mute && a->no_echo == b->no_echo;
}

static int pack_tracks(Song *song, const int *bstart, int nblocks, int rows, int tracks, uint32_t u, int loop_row, int *src_out, int8_t **pan)
{
    Cell *grid;
    Phrase *ph;
    int nph = 0, cap = 256, t, row, i, nout = 0, k, b;
    int busy[MAX_TRACKS], hard[MAX_TRACKS], last_ph[MAX_TRACKS], key_src[MAX_TRACKS], last_out[MAX_TRACKS], loop_out[MAX_TRACKS], wrap_at[MAX_TRACKS], reserved[MAX_TRACKS];
    int *blk_w, *width;
    long kept = 0;
    TrackSettings ts[MAX_TRACKS];
    for (t = 0; t < tracks; t++) src_out[t] = t;
    if (tracks < 2 || rows < 1 || nblocks < 1) return tracks;
    grid = (Cell *)malloc((size_t)rows * tracks * sizeof(Cell));
    ph = (Phrase *)malloc((size_t)cap * sizeof(Phrase));
    blk_w = (int *)calloc((size_t)nblocks, sizeof(int));
    width = (int *)calloc((size_t)nblocks, sizeof(int));
    if (!grid || !ph || !blk_w || !width) goto keep;
    for (row = 0; row < rows; row++)
        for (t = 0; t < tracks; t++) grid[(size_t)row * tracks + t] = *cell_at(song, bstart, nblocks, row, t);
    /* phrases */
    for (t = 0; t < tracks; t++) {
        const double tgain = song->track[t].volume / 64.0 * song->mix_gain / 100.0;
        const double floor_lvl = 32768.0 * ila_exp2(g_floor_db / 6.0206);
        int in_ph = 0, start = 0, last = 0, last_hard = 0, ins = 0, vol = 0;
        int until = -1, heard = -1;      /* last row still sounding / heard (FOREVER: while nothing stops it) */
        for (row = 0; row <= rows; row++) {
            const Cell *c = row < rows ? &grid[(size_t)row * tracks + t] : NULL;
            int used = c && cell_used(c);
            if (c && c->note == NOTE_OFF) { until = heard = row; }
            else if (c && c->note) {
                int cont = (c->cmd == 0x0F && c->arg == 0xFD) || (c->cmd2 == 0x0F && c->arg2 == 0xFD);
                if (c->instr) { ins = c->instr; vol = song->instr[ins].volume; }
                if (c->vol) vol = c->vol - 1;
                if (ins && !envs[ins] && song->instr[ins].smp.length) make_env(&song->instr[ins], ins);
                if (!cont) {
                    const double gain = vol / 64.0 * tgain;
                    int d = sound_rows(song, ins, c->note, u, gain, 0), h = sound_rows(song, ins, c->note, u, gain, g_floor_db);
                    until = d == FOREVER ? FOREVER : row + d;
                    heard = h == FOREVER ? FOREVER : row + h;
                } else if (until != FOREVER && heard < row) heard = row;
            } else if (c && c->vol) {
                vol = c->vol - 1;
                if (!vol) until = heard = row;     /* volume 0: silent from here, exactly as a stop */
                else if (until == FOREVER) heard = FOREVER;                 /* louder again: heard while it holds */
                else if (until >= row && heard < row) heard = row;
            }
            /* a held sound turned below the floor by the volume is a tail too */
            if (heard == FOREVER && ins && vol / 64.0 * tgain * (peak[ins] ? peak[ins] : 32767) < floor_lvl) heard = row - 1;
            if (heard != FOREVER && heard > until) heard = until;
            if (used || (in_ph && row <= until && row < rows)) {
                if (!in_ph) {
                    /* only a note with its instrument (not a 0FFD pitch change) can start a phrase on another
                     * track: a volume, a stop, a pitch change or a note without instrument act on what the
                     * channel played before, so they reopen its last phrase (the rows between stay its own) */
                    int starts = c->note && c->note != NOTE_OFF && c->instr &&
                                 !((c->cmd == 0x0F && c->arg == 0xFD) || (c->cmd2 == 0x0F && c->arg2 == 0xFD));
                    if (!starts && nph > 0 && ph[nph - 1].src == t) { nph--; start = ph[nph].start; last_hard = ph[nph].hard; }
                    else start = row, last_hard = row;
                    in_ph = 1;
                }
                last = row;
                /* heard here: a note, a loud volume, or a sound still above the floor (cells of a fade below the
                 * floor are a tail, which a note placed over them may cut) */
                if ((c && c->note && c->note != NOTE_OFF) || heard >= row) last_hard = row;
                continue;
            }
            if (in_ph) {
                if (nph == cap) {
                    Phrase *n2 = (Phrase *)realloc(ph, (size_t)cap * 2 * sizeof(Phrase));
                    if (!n2) goto keep;
                    ph = n2; cap *= 2;
                }
                ph[nph].src = t; ph[nph].start = start; ph[nph].end = last; ph[nph].out = -1; ph[nph].pin = 0;
                ph[nph].hard = last_hard < last ? last_hard : last;
                ph[nph].wrap = last == rows - 1 && until > rows - 1 ? (until == FOREVER ? FOREVER : until - (rows - 1)) : 0;
                nph++;
                in_ph = 0;
            }
        }
    }
    /* A sound still going at the song's end goes on after the jump back to the loop row, on its track, until its
     * channel plays again: that phrase starts at the loop row (or a phrase without cells holds the track there),
     * and the phrase at the end must then go on its track. */
    {
        int n0 = nph;
        for (i = 0; i < n0; i++) {
            Phrase *e = &ph[i];
            int q, next = -1;
            if (!e->wrap) continue;
            for (q = 0; q < n0; q++)
                if (ph[q].src == e->src && ph[q].end >= loop_row && (next < 0 || ph[q].start < ph[next].start)) next = q;
            if (next == i) continue;                       /* one phrase across the loop row: its own track */
            if (next >= 0) {
                if (ph[next].start > loop_row) ph[next].start = loop_row;
                ph[next].pin = 2;
            } else {
                int win_end = e->wrap == FOREVER || loop_row + e->wrap - 1 >= rows ? rows - 1 : loop_row + e->wrap - 1;
                if (nph == cap) {
                    Phrase *n2 = (Phrase *)realloc(ph, (size_t)cap * 2 * sizeof(Phrase));
                    if (!n2) goto keep;
                    ph = n2; cap *= 2; e = &ph[i];
                }
                if (win_end >= e->start) win_end = e->start - 1;
                if (win_end < loop_row) continue;
                ph[nph].src = e->src; ph[nph].start = loop_row; ph[nph].end = win_end; ph[nph].hard = win_end;
                ph[nph].out = -1; ph[nph].wrap = 0; ph[nph].pin = 2;
                nph++;
                e = &ph[i];
            }
            e->pin = 1;
        }
    }
    /* by start row (then channel) */
    for (i = 1; i < nph; i++) {
        Phrase p = ph[i];
        int j = i - 1;
        while (j >= 0 && (ph[j].start > p.start || (ph[j].start == p.start && ph[j].src > p.src))) { ph[j + 1] = ph[j]; j--; }
        ph[j + 1] = p;
    }
    for (t = 0; t < tracks; t++) last_out[t] = loop_out[t] = wrap_at[t] = -1;
    for (k = 0; k < MAX_TRACKS; k++) reserved[k] = FOREVER;
    for (i = 0; i < nph; i++) if (ph[i].pin == 1) wrap_at[ph[i].src] = ph[i].start;
    for (i = 0; i < nph; i++) {
        Phrase *p = &ph[i];
        int o = -1, cut = -1, bw = 0, b0 = block_of_row(bstart, nblocks, p->start), b1 = block_of_row(bstart, nblocks, p->end);
        for (b = b0; b <= b1; b++) if (blk_w[b] > bw) bw = blk_w[b];
        for (k = 0; k < nout && o < 0; k++) {
            if (!same_settings(&song->track[key_src[k]], &song->track[p->src])) continue;
            if (p->end >= reserved[k] && p->pin != 1) continue;     /* kept for a sound that goes on after the loop */
            if (busy[k] < p->start) o = k;
            else if (cut < 0 && hard[k] < p->start && ph[last_ph[k]].start < p->start) cut = k;
        }
        /* a free track past the blocks' tracks would widen them: a tail cut on a track inside comes first */
        if (o >= bw && cut >= 0 && cut < bw) o = -1;
        /* the channel's own track when it is free and does not widen its blocks: the sound stays where it was */
        if (o >= 0 && o != last_out[p->src] && last_out[p->src] >= 0 && last_out[p->src] < bw && busy[last_out[p->src]] < p->start &&
            p->end < reserved[last_out[p->src]])
            o = last_out[p->src];
        if (p->pin == 1) {              /* on the track its channel has when the loop starts */
            o = loop_out[p->src];
            if (o < 0) goto keep;
            if (busy[o] >= p->start) {
                if (hard[o] >= p->start || ph[last_ph[o]].start >= p->start) goto keep;
                ph[last_ph[o]].end = p->start - 1;
                ph[last_ph[o]].wrap = 0;
            }
            cut = -1;
        }
        if (o < 0 && cut >= 0) {        /* a tail below the floor gives way */
            o = cut;
            ph[last_ph[o]].end = p->start - 1;
            ph[last_ph[o]].wrap = 0;
        }
        if (o < 0) {
            if (nout == MAX_TRACKS) goto keep;
            o = nout++; key_src[o] = p->src;
        }
        p->out = o;
        busy[o] = p->end, hard[o] = p->hard, last_ph[o] = i;
        last_out[p->src] = o;
        if (p->pin == 2) { loop_out[p->src] = o; if (wrap_at[p->src] >= 0) reserved[o] = wrap_at[p->src]; }
        if (p->pin == 1) reserved[o] = FOREVER;
        for (b = b0; b <= b1; b++) if (blk_w[b] < o + 1) blk_w[b] = o + 1;
    }
    /* At the end the song jumps back to its loop row (or to the start) and every track keeps sounding what it
     * sounded. One track per channel: each channel goes on with its own sound. Here a sound still going at the
     * end must find, after the jump, nobody else on its track until its channel plays again, and that channel's
     * next phrase on the same track; else the song is left with one track per channel. */
    for (i = 0; i < nph; i++) {
        const Phrase *e = &ph[i];
        int q, next = -1, win_end;
        if (!e->wrap) continue;
        for (q = 0; q < nph; q++)          /* the channel's phrase on or after the loop row */
            if (ph[q].src == e->src && ph[q].end >= loop_row && (next < 0 || ph[q].start < ph[next].start)) next = q;
        if (next >= 0 && ph[next].out != e->out) goto keep;
        win_end = next >= 0 ? (ph[next].start > loop_row ? ph[next].start - 1 : loop_row - 1)
                            : (e->wrap == FOREVER || loop_row + e->wrap - 1 >= rows ? rows - 1 : loop_row + e->wrap - 1);
        for (q = 0; q < nph; q++)
            if (ph[q].out == e->out && ph[q].src != e->src && ph[q].start <= win_end && ph[q].end >= loop_row) goto keep;
    }
    /* each block as wide as its last track with a cell */
    for (i = 0; i < nph; i++)
        for (row = ph[i].start; row <= ph[i].end && row < rows; row++)
            if (cell_used(&grid[(size_t)row * tracks + ph[i].src])) {
                b = block_of_row(bstart, nblocks, row);
                if (width[b] < ph[i].out + 1) width[b] = ph[i].out + 1;
            }
    for (b = 0; b < nblocks; b++) kept += width[b] ? width[b] : 1;
    if (!nout || kept >= (long)tracks * nblocks) goto keep;      /* nothing saved: one track per channel */

    for (k = 0; k < nout; k++) ts[k] = song->track[key_src[k]];
    for (t = 0; t < tracks; t++) src_out[t] = -1;
    for (i = 0; i < nph; i++) if (src_out[ph[i].src] < 0) src_out[ph[i].src] = ph[i].out;
    song_set_tracks(song, nout);
    for (k = 0; k < nout; k++) song->track[k] = ts[k];
    for (b = 0; b < nblocks; b++) block_set_width(song->blocks[b], 0);
    for (row = 0; row < rows; row++)
        for (k = 0; k < nout; k++) memset(cell_at(song, bstart, nblocks, row, k), 0, sizeof(Cell));
    for (i = 0; i < nph; i++)
        for (row = ph[i].start; row <= ph[i].end && row < rows; row++)
            *cell_at(song, bstart, nblocks, row, ph[i].out) = grid[(size_t)row * tracks + ph[i].src];
    for (b = 0; b < nblocks; b++) block_set_width(song->blocks[b], width[b] ? width[b] : 1);   /* after the cells */
    if (*pan) {                             /* the pans go with their phrases */
        int8_t *np = (int8_t *)malloc((size_t)rows * nout);
        if (np) {
            memset(np, PAN_NONE, (size_t)rows * nout);
            for (i = 0; i < nph; i++)
                for (row = ph[i].start; row <= ph[i].end && row < rows; row++)
                    np[(size_t)row * nout + ph[i].out] = (*pan)[(size_t)row * tracks + ph[i].src];
        }
        free(*pan);
        *pan = np;
    }
    free(grid); free(ph); free(blk_w); free(width);
    return nout;
keep:
    free(grid); free(ph); free(blk_w); free(width);
    for (t = 0; t < tracks; t++) src_out[t] = t;
    return tracks;
}

/* pan commands (2E) where a track's sound is not at the track's own pan. The command holds until the next one,
 * also over the jump back to the loop: a track that has any sets its pan again there. A row with both commands
 * taken: the row before if nothing sounds there, else the next one with room */
static void write_pans(Song *song, const int *bstart, int nblocks, int rows, int tracks, int loop_row, const int8_t *pan)
{
    int k, row;
    for (k = 0; k < tracks; k++) {
        int cur = song->track[k].pan, any = 0;
        for (row = 0; row < rows && !any; row++) any = pan[(size_t)row * tracks + k] != PAN_NONE && pan[(size_t)row * tracks + k] != cur;
        if (!any) continue;
        for (row = 0; row < rows; row++) {
            int want = pan[(size_t)row * tracks + k], at = row, b;
            Cell *c;
            if (row == loop_row) cur = PAN_NONE;
            if (want == PAN_NONE || want == cur) continue;
            c = cell_at(song, bstart, nblocks, row, k);
            if ((c->cmd || c->arg) && (c->cmd2 || c->arg2)) {
                if (!row || row == loop_row || pan[(size_t)(row - 1) * tracks + k] != PAN_NONE) continue;
                c = cell_at(song, bstart, nblocks, --at, k);
                if ((c->cmd || c->arg) && (c->cmd2 || c->arg2)) continue;
            }
            b = block_of_row(bstart, nblocks, at);
            if (k >= block_width(song->blocks[b])) { block_set_width(song->blocks[b], k + 1); c = cell_at(song, bstart, nblocks, at, k); }
            if (!c->cmd2 && !c->arg2) { c->cmd2 = 0x2E; c->arg2 = (uint8_t)(int8_t)want; }
            else { c->cmd = 0x2E; c->arg = (uint8_t)(int8_t)want; }
            cur = want;
        }
    }
}

/* SID music happens at the play routine's calls: a row is k of them, a tick is one call (stops and
 * ADSR delays land on ticks). k: asked for (sid_calls, or a row of whole calls), else the most that keeps
 * nine onsets in ten on a row and two notes of a voice in different rows. -1: a row that is not whole calls */
static int sid_calls_of(const Ctx *x, const V2SOptions *o)
{
    double k;
    if (o->sid_calls > 0) return o->sid_calls < 31 ? o->sid_calls : 31;
    if (!o->row_samples || x->sid_per <= 0) return 0;
    k = ila_floor(o->row_samples / x->sid_per + 0.5);
    if (k < 1 || k > 31 || ila_fabs(o->row_samples - k * x->sid_per) > 2.5) return -1;     /* the window's field: 0.1 ms steps */
    return (int)k;
}

static uint32_t sid_grid_row(Ctx *x, const V2SOptions *o, uint32_t *ps, uint32_t e, int *pk)
{
    uint32_t s = *ps, f = first_onset(x), kk, nn, ok, q, u;
    int best = 1, want = sid_calls_of(x, o);
    if (f == 0xFFFFFFFFu) f = s;
    if (want > 0) best = want;
    else for (kk = 8; kk > 1 && best == 1; kk--) {
        static long lastr[V2S_MAX_CHAN];
        uint32_t coll = 0;
        for (q = 0; q < V2S_MAX_CHAN; q++) lastr[q] = -1;
        for (q = 0, nn = ok = 0; q < (uint32_t)x->nnotes; q++) {
            const Note *m = &x->notes[q];
            double fr = (m->t0 + (double)m->dly - (double)f) / x->sid_per;
            long r0 = (long)ila_floor(fr + 0.5);
            if (m->t0 < f) continue;
            nn++;
            if (r0 % (long)kk == 0) ok++;
            if (m->chan < V2S_MAX_CHAN) {      /* two notes of a voice in one row: one is lost */
                if (r0 / (long)kk == lastr[m->chan]) coll++;
                lastr[m->chan] = r0 / (long)kk;
            }
        }
        if (nn && ok * 10 >= nn * 9 && coll * 200 <= nn) best = (int)kk;
    }
    *pk = best;
    while (best * x->sid_per < 2.5 * 44100 / 255 + 1) best++;
    u = (uint32_t)(best * x->sid_per + 0.5);
    while ((e - s) / u >= (uint32_t)MAX_BLOCKS * 64) u += (uint32_t)(x->sid_per + 0.5);
    if (f > s) s += (f - s) % u;
    *ps = s;
    return u;
}

static int analyse_view(const VgmFile *v, const V2SOptions *o, V2SReport *r)
{
    Ctx *x = (Ctx *)calloc(1, sizeof(Ctx));
    uint32_t s, e;
    if (!x) return 0;
    memset(r, 0, sizeof(*r));
    x->v = v; g_ym2149 = (v->ay_type & 0xF0) != 0; x->info = r->chan; x->opt = o;
    range_of(v, o, &s, &e);
    collect(x, v, s, e);
    r->nchan = x->nchan;
    r->notes = x->nnotes;
    if (v->clock[VC_SID] && x->nnotes && sid_calls_of(x, o) >= 0) { int k; r->row_samples = sid_grid_row(x, o, &s, e, &k); }
    else r->row_samples = o->row_samples ? o->row_samples : fine_row(detect_grid(x), e - s, NULL);
    r->pcm_skipped = x->pcm;
    r->instruments = x->npat;
    r->samples = x->nsmp;
    ctx_free(x);
    free(x);
    return 1;
}

int vgm_analyse(const VgmFile *v, const V2SOptions *o, V2SReport *r)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = analyse_view(w, o, r);
    vgm_opl_view_free(w, &opl);
    return ok;
}

/* the row nearest to time t. The grid's phase may start up to a row after the first note: what comes
 * before it goes on the first row (unsigned times: the difference must not wrap) */
static int row_at(uint32_t t, uint32_t s, uint32_t u)
{
    return t + u / 2 <= s ? 0 : (int)((t + u / 2 - s) / u);
}

/* The longest row on which the notes still are: the onsets on average within 12 ms of their row (at most 3% of them
 * over 30 ms away) and at most 4 in 1000 falling on a row their channel has already used. *ph: from t0 to the first
 * row, 0..row-1. 0 = none */
static uint32_t beat_row(const Ctx *x, uint32_t t0, uint32_t *ph)
{
    uint32_t u, first = 0, best = 0, f = first_onset(x);
    double best_err = 1e9;
    if (f == 0xFFFFFFFFu || x->nnotes < 16) return 0;
    for (u = 11025; u >= 1323 && (!first || u > first - first / 64); u--) {
        static int32_t last[V2S_MAX_CHAN];
        int pass, i, n = x->nnotes, far_ = 0, lost = 0, seen = 0;
        int32_t off = 0;
        double sum = 0;
        for (pass = 0; pass < 3; pass++) {           /* the phase, as the mean distance, twice; then the errors */
            int m = pass ? n : n < 64 ? n : 64;
            double d = 0;
            for (i = 0; i < V2S_MAX_CHAN; i++) last[i] = -1;
            for (i = 0; i < m; i++) {
                const Note *q = &x->notes[i];
                int32_t t = (int32_t)(q->t0 - f) - off + (int32_t)(u / 2) + (int32_t)u, row = t / (int32_t)u, e = t - row * (int32_t)u - (int32_t)(u / 2);
                if (pass < 2) { d += e; continue; }
                if (e < 0) e = -e;
                sum += e;
                if (e > 1323) far_++;
                if (last[q->chan] == row) lost++;
                last[q->chan] = row;
                if (++seen == 64 && sum > 64 * 1100.0) break;       /* clearly not */
            }
            if (pass < 2) off += (int32_t)(d / m);
        }
        if (seen < n || sum > n * 529.0 || far_ * 100 > n * 3 || lost * 250 > n) continue;
        if (!first) first = u;
        if (sum < best_err) { best_err = sum; best = u; *ph = (uint32_t)((((int64_t)f + off - t0) % (int64_t)u + u) % u); }
    }
    return best;
}

/* A vibrato: cents of peak depth, Hz. */
typedef struct { double cents, hz; } Vib;

/* what the chip's own LFO does to a voice: vibrato, and the peak depth of its tremolo in dB (at the same rate, or
 * *thz) */
static Vib chip_vibrato(const ChipPatch *p, int bd, double *tdb, double *thz)
{
    Vib b = { 0, 0 };
    *tdb = 0; *thz = 0;
    if (p->chip == CHIP_YM3812) {
        double k = p->clock / 3579545.0;
        const OplOp *last = &p->u.opl.op[p->u.opl.four ? 3 : 1];
        if (last->vib) { b.cents = bd & 0x40 ? 14 : 7; b.hz = 6.07 * k; }
        if (last->am) { *tdb = bd & 0x80 ? 2.4 : 0.5; *thz = 3.7 * k; }
    } else if ((p->chip == CHIP_YM2612 || p->chip == CHIP_YM2610) && p->u.fm.lfo) {
        static const double f[8] = { 3.98, 5.56, 6.02, 6.37, 6.88, 9.63, 48.1, 72.2 }, c[8] = { 0, 3.4, 6.7, 10, 14, 20, 40, 80 }, a[4] = { 0, 0.7, 2.95, 5.9 };
        int hz = (p->u.fm.lfo - 1) & 7;
        if (hz < 6) {                           /* the two fast ones are a buzz, not a vibrato */
            b.hz = *thz = f[hz]; b.cents = c[p->u.fm.pms & 7];
            if (p->u.fm.op[3].am) *tdb = a[p->u.fm.ams & 3];
        }
    }
    return b;
}

/* 04xy / 14xy (a quarter of its depth) that plays v on a cell note; 0 = too small to play. PT: sine 255 * depth >> 7
 * period units, 64 steps of phase a cycle, moved on every tick but a row's first */
static int vib_effect(const Vib *v, int note, int tpl, double row_s, uint8_t *cmd, uint8_t *arg)
{
    double per = 856.0 * ila_exp2(-(note - 1) / 12.0), d = per * (ila_exp2(v->cents / 1200.0) - 1), y = d * 2.0;
    int sp, dp;
    if (tpl < 2 || v->cents <= 0) return 0;
    sp = (int)(v->hz * 64.0 * row_s / (tpl - 1) + 0.5);
    if (sp < 1) sp = 1;
    if (sp > 15) sp = 15;
    if (y < 15.5) { *cmd = 0x14; dp = (int)(y + 0.5); if (dp < 2) return 0; }
    else { *cmd = 0x04; dp = (int)(d / 2.0 + 0.5); if (dp > 15) dp = 15; }
    *arg = (uint8_t)(sp << 4 | dp);
    return 1;
}

/* The vibrato a driver plays by rewriting the frequency of a held note: a pitch that swings to and fro at a steady
 * pace. Gives where it starts and ends, and the pitch it swings around; ev: the note's pitch changes in order */
static int driver_vibrato(const Note *n, const PitchEv *const *ev, int ne, Vib *v, uint32_t *from, uint32_t *to, double *mid)
{
    enum { MAXT = 256 };
    static double tp[MAXT]; static uint32_t tt[MAXT];      /* the turning points */
    int i, nt = 0, dir = 0, ok = 0;
    double lo = n->fp, hi = n->fp, best = n->fp, amp = 0, half, m = 0;
    uint32_t bt = n->t0, be = n->t0;            /* the furthest point of the swing under way, from when to when */
    if (ne < 3) return 0;
    for (i = 0; i < ne; i++) { if (ev[i]->fp < lo) lo = ev[i]->fp; if (ev[i]->fp > hi) hi = ev[i]->fp; }
    for (i = 0; i < ne && nt < MAXT; i++) {
        double p = ev[i]->fp, away = (p - best) * dir;
        if (be == bt) be = ev[i]->t;             /* it stayed there until now */
        if (!dir) { if (ila_fabs(p - n->fp) > 0.4 * (hi - lo)) { dir = p > n->fp ? 1 : -1; best = p; bt = be = ev[i]->t; } }
        else if (away > 0) { best = p; bt = be = ev[i]->t; }
        else if (away < -0.4 * (hi - lo)) {      /* it has really turned */
            tp[nt] = best; tt[nt++] = bt + (be - bt) / 2;
            dir = -dir; best = p; bt = be = ev[i]->t;
        }
    }
    if (nt < 2) return 0;
    half = (double)(tt[nt - 1] - tt[0]) / (nt - 1);
    if (half < 44100 / 2 / 16.0 || half > 44100 / 2 / 2.0) return 0;       /* 2 to 16 Hz */
    for (i = 1; i < nt; i++) { double a = tp[i] - tp[i - 1]; amp += a < 0 ? -a : a; }
    amp /= 2.0 * (nt - 1);
    if (amp > 1.5) return 0;                       /* a trill, an arpeggio */
    for (i = 1; i < nt; i++) {
        double a = ila_fabs(tp[i] - tp[i - 1]) / 2, h = tt[i] - tt[i - 1];
        ok += a > amp * 0.5 && a < amp * 1.7 && h > half * 0.6 && h < half * 1.5;
    }
    if (ok * 4 < (nt - 1) * 3) return 0;
    for (i = 1; i < nt; i++) m += (tp[i] + tp[i - 1]) / 2;
    m /= nt - 1;
    for (i = 1; i < nt; i++) if (ila_fabs((tp[i] + tp[i - 1]) / 2 - m) > amp * 0.8 + 0.1) return 0;      /* it also goes somewhere */
    v->cents = amp * 100; v->hz = 44100 / (2 * half);
    *from = tt[0] > n->t0 + (uint32_t)(half / 2) ? tt[0] - (uint32_t)(half / 2) : n->t0;
    *to = tt[nt - 1] + (uint32_t)(half / 2);
    *mid = m;
    return 1;
}

/* The small module's levels: the samples of each chip use the 8 bits they are stored in (a power of 2 louder, its
 * tracks as much lower), and the mix is brought near full scale. The volumes stay those of the original song against
 * each other. chip[]: the chip of each track */
static void full_scale(Song *s, const uint8_t *chip, int keep_level)
{
    static int32_t pk[MAX_INSTR + 1];
    static uint8_t owner[MAX_INSTR + 1];
    int k[VC_COUNT], t, b, r, i, ins;
    double f[MAX_TRACKS], top = 0, sum, best = 0;
    for (i = 0; i < VC_COUNT; i++) k[i] = 64;
    memset(owner, 255, sizeof owner);
    for (i = 1; i <= MAX_INSTR; i++) {
        uint32_t j;
        pk[i] = 1;
        for (j = 0; j < s->instr[i].smp.length && s->instr[i].smp.data; j++) {
            int32_t q = s->instr[i].smp.data[j];
            if (q < 0) q = -q;
            if (q > pk[i]) pk[i] = q;
        }
    }
    for (b = 0; b < s->num_blocks; b++) for (r = 0; r < s->blocks[b]->rows; r++) for (t = 0; t < s->tracks; t++) {
        const Cell *c = block_cell(s->blocks[b], r, t);
        if (!c->instr) continue;
        owner[c->instr] = chip[t];
        while (k[chip[t]] > 1 && pk[c->instr] * k[chip[t]] > 32767) k[chip[t]] /= 2;
    }
    for (i = 1; i <= MAX_INSTR; i++) {
        uint32_t j;
        int m = owner[i] == 255 ? 1 : k[owner[i]];
        if (s->instr[i].type != INST_SAMPLE || m == 1) continue;
        for (j = 0; j < s->instr[i].smp.length; j++) s->instr[i].smp.data[j] = (int16_t)(s->instr[i].smp.data[j] * m);
        pk[i] *= m;
    }
    for (t = 0; t < s->tracks; t++) { f[t] = (double)s->track[t].volume / k[chip[t]]; if (f[t] > top) top = f[t]; }
    if (top <= 0) return;
    for (t = 0; t < s->tracks; t++) { i = (int)(64 * f[t] / top + 0.5); s->track[t].volume = (int8_t)(i < 1 ? 1 : i); }
    best = s->mix_gain * top / 64;
    s->mix_gain = (uint16_t)(best < 1 ? 1 : best > 800 ? 800 : best + 0.5);
    if (keep_level) return;
    {   /* the loudest row, every voice at its peak; they are never all there together */
        static double lv[MAX_TRACKS];
        static int32_t cur[MAX_TRACKS];
        double m = 0;
        for (t = 0; t < MAX_TRACKS; t++) { lv[t] = 0; cur[t] = 0; }
        for (b = 0; b < s->seq_len; b++) for (r = 0; r < s->blocks[s->seq[b]]->rows; r++) {
            for (sum = 0, t = 0; t < s->tracks; t++) {
                const Cell *c = block_cell(s->blocks[s->seq[b]], r, t);
                if (c->note == NOTE_OFF) lv[t] = 0;
                else if ((ins = c->instr) != 0) { cur[t] = pk[ins]; lv[t] = s->instr[ins].volume; }
                if (c->vol && c->note != NOTE_OFF) lv[t] = c->vol - 1;
                sum += lv[t] * cur[t] * s->track[t].volume / 4096.0;
            }
            if (sum > m) m = sum;
        }
        if (m > 0) { best = 30000 * 100 * 2 / (m * 0.55); s->mix_gain = (uint16_t)(best < 1 ? 1 : best > 800 ? 800 : best); }
    }
}

static int to_song_view(const VgmFile *v, const V2SOptions *o, Song *song, V2SReport *r)
{
    Ctx *x = (Ctx *)calloc(1, sizeof(Ctx));
    uint32_t s, e, u, i;
    int ci, tracks = 0, chan_track[V2S_MAX_CHAN], rows, nblocks, b, k;
    int loop_row = 0, loop_block = -1, sid_grid = 0, sid_k = 0, lim;
    uint32_t beat = 0, beat_ph = 0;
    static float vsum[MAX_INSTR][4];
    int32_t *vfrom = NULL;                 /* notes whose pitch changes are a vibrato, played by an effect */
    uint8_t *stopped = NULL;               /* per row and track: a VolEv's stop, no release tail past it */
    uint32_t *ktime = NULL;                   /* per row and track: key-on + 1, key-off (output samples) */
    uint8_t  *relrow = NULL; uint32_t *relt = NULL;     /* per row and track: a YMF278B release starts (its curve + 1), at this key-off */
    uint8_t *klvl = NULL;                     /* per row and track: a SID note's envelope level + 1 at its gate-on */
    int8_t *pan = NULL;                       /* per row and track: the pan of what sounds there */
    int8_t pan0[V2S_MAX_CHAN];
    uint8_t pgain[V2S_MAX_CHAN];
    int panned = 0;
    static int bstart[MAX_BLOCKS + 1];
    /* instrument candidates: chip patches 0..MAX_INSTR-1, PCM samples MAX_INSTR.. */
#define NCAND (MAX_INSTR + MAX_PCM)
#define CAND(n) ((n)->ins >= 0 ? (n)->ins : MAX_INSTR + (-(n)->ins - 1))
    static int pat_min[NCAND], pat_max[NCAND], pat_used[NCAND], instr_of[NCAND];
    static uint32_t pat_dur[NCAND];
    static int pat_hist[NCAND][128 / 8];
    static uint16_t vol_hist[NCAND][65];
    static int pat_vol[NCAND];
    static uint16_t pat_notes[MAX_INSTR][128];   /* chip voices: how many notes at each MIDI note */
    static uint8_t pat_blk[MAX_INSTR][128];      /* and the block (+1) the original used for it */
    /* render ranges: a chip voice played far from the note it was rendered at changes its sound (an FM timbre and
     * its envelope do not transpose), so a voice becomes one instrument for each octave of notes it plays (one FM
     * sample per octave, never pulled further: more distorts it), rendered near the octave's middle */
    static int cl_k[MAX_INSTR + 1], cl_lo[MAX_INSTR + 1], cl_hi[MAX_INSTR + 1], cl_ins[MAX_INSTR + 1];
    int ncl = 0;
    double row_sec;
    if (!x) return 0;
    memset(r, 0, sizeof(*r));
    x->v = v; g_ym2149 = (v->ay_type & 0xF0) != 0; x->info = r->chan;
    x->opt = o; x->percent = -1;
    report(x, 0);
    range_of(v, o, &s, &e);
    collect(x, v, s, e);
    if (!o->no_pan) panned = pan_setup(x, pan0, pgain);
    report(x, 28);
    r->nchan = x->nchan;
    r->pcm_skipped = x->pcm;
    u = o->row_samples ? o->row_samples : fine_row(detect_grid(x), e - s, NULL);
    if (o->bpm > 0 && o->tpl > 0) u = (uint32_t)(44100 * 5 / 2 * (uint32_t)o->tpl + (uint32_t)o->bpm / 2) / (uint32_t)o->bpm;
    sid_grid = v->clock[VC_SID] && !(o->bpm > 0 && o->tpl > 0) && x->nnotes && sid_calls_of(x, o) >= 0;
    if (sid_grid) u = sid_grid_row(x, o, &s, e, &sid_k);
    if (o->beat_rows && !o->row_samples && !(o->bpm > 0 && o->tpl > 0) && !sid_grid && (beat = beat_row(x, s, &beat_ph)) != 0) {
        /* still on the music's steps, but short enough for the ends of the notes and the fades */
        uint32_t most = (uint32_t)(60 * 44.1);
        u = beat / ((beat + most - 1) / most);
        beat_ph %= u;
    }
    if (u < 64) u = 64;
    /* a row shorter than a tick at the fastest tempo cannot be played: BPM would be clipped
     * and the whole song would run slow */
    while (!(o->bpm > 0 && o->tpl > 0) && u < 2.5 * 44100 / 255 + 1) u *= 2;
    {   /* phase: put the first note exactly on a row; but when more than a tenth of the onsets would move by over
         * 5 ms (a driver whose tick wanders), a shorter row that keeps them within 5 ms, with the phase that suits
         * them all */
        uint32_t f = first_onset(x), ph = 0, cu;
        if (sid_grid) ;
        else if (beat) s += beat_ph;
        else if (!o->row_samples && !o->old_grid && !(o->bpm > 0 && o->tpl > 0) && grid_miss(x, s, u, 220.5, &ph) > 0.10) {
            uint32_t shortest = (uint32_t)(2.5 * 44100 / 255) + 1, best = 0;
            for (cu = u; cu >= shortest && cu >= 300; cu--) {
                if (grid_miss(x, s, cu, 220.5, &ph) <= 0.10) { best = cu; break; }
            }
            if (!best) best = shortest > 300 ? shortest : 300;
            while ((e - s) / best >= (uint32_t)MAX_BLOCKS * 64) best++;
            u = best;
            grid_miss(x, s, u, 220.5, &ph);
            s += ph;
        } else if (f != 0xFFFFFFFFu && f > s) s += (f - s) % u;
    }
    r->row_samples = u;

    /* channels -> tracks */
    for (ci = 0; ci < x->nchan; ci++) chan_track[ci] = -1;
    if (o->use_pick) {
        for (ci = 0; ci < x->nchan && tracks < MAX_TRACKS; ci++) if (o->pick[ci] && x->info[ci].notes) chan_track[ci] = tracks++;
    } else {
        int maxt = o->max_tracks < 1 ? 1 : o->max_tracks > MAX_TRACKS ? MAX_TRACKS : o->max_tracks;
        for (k = 0; k < maxt; k++) {
            int best = -1;
            for (ci = 0; ci < x->nchan; ci++)
                if (chan_track[ci] < 0 && x->info[ci].notes && (best < 0 || x->info[ci].notes > x->info[best].notes)) best = ci;
            if (best < 0) break;
            chan_track[best] = 0;
            tracks++;
        }
        /* number tracks in chip/channel order */
        k = 0;
        for (ci = 0; ci < x->nchan; ci++) if (chan_track[ci] >= 0) chan_track[ci] = k++;
    }
    for (ci = 0; ci < x->nchan; ci++) x->info[ci].track = chan_track[ci];
    if (!tracks) {
        if (v->missing_chips[0]) snprintf(r->msg, sizeof(r->msg), "Nothing to convert: %s not supported", v->missing_chips);
        else snprintf(r->msg, sizeof(r->msg), "No convertible notes found (only PCM?)");
        ctx_free(x); free(x); return 0;
    }

    /* instruments: only patches used on converted tracks, at most lim of them */
    lim = o->max_instr > 0 && o->max_instr < MAX_INSTR ? o->max_instr : MAX_INSTR;
    limit_patches(x, chan_track, lim);
    memset(pat_used, 0, sizeof(pat_used));
    memset(pat_dur, 0, sizeof(pat_dur));
    memset(pat_hist, 0, sizeof(pat_hist));
    memset(pat_notes, 0, sizeof(pat_notes)); memset(pat_blk, 0, sizeof(pat_blk));
    memset(vol_hist, 0, sizeof(vol_hist));
    for (k = 0; k < NCAND; k++) { pat_min[k] = 999; pat_max[k] = -1; instr_of[k] = 0; }
    for (i = 0; i < (uint32_t)x->nnotes; i++) {
        Note *n = &x->notes[i];
        if (chan_track[n->chan] < 0) continue;
        k = CAND(n);
        pat_used[k]++;
        if (n->midi < pat_min[k]) pat_min[k] = n->midi;
        if (n->midi > pat_max[k]) pat_max[k] = n->midi;
        pat_dur[k] += n->t1 - n->t0;
        if (n->midi >= 0 && n->midi < 128) { pat_hist[k][n->midi / 8]++; if (k < MAX_INSTR && pat_notes[k][n->midi] < 65535) pat_notes[k][n->midi]++; if (k < MAX_INSTR && n->blk) pat_blk[k][n->midi] = n->blk; }
        if (n->vol >= 0 && n->vol <= 64) vol_hist[k][n->vol]++;
    }

    song_clear(song);
    snprintf(song->name, sizeof(song->name), "%s", v->title[0] ? v->title : "VGM conversion");
    snprintf(song->author, sizeof(song->author), "%s", v->author);
    song_set_tracks(song, tracks);
    balance_tracks(v, x, chan_track, song);
    if (panned) {
        for (ci = 0; ci < x->nchan; ci++) if (chan_track[ci] >= 0) {
            TrackSettings *t = &song->track[chan_track[ci]];
            int vol = (t->volume * pgain[ci] + 32) / 64;
            t->pan = pan0[ci];
            t->volume = (int8_t)(vol < 1 ? 1 : vol);
        }
    }
    /* a song whose chips move nothing: every track in the middle, as the chip's voices are. The new song's Amiga layout
     * (left, right, right, left, at half) made a mono chip stereo (NES Metroid: FDS, triangle and noise left, the
     * pulses right, +3.2 / -3.9 dB). no_pan (a ProTracker MOD, which has the Amiga's fixed sides) keeps that layout */
    else if (!o->no_pan) for (k = 0; k < tracks; k++) song->track[k].pan = 0;
    song->lpb = o->lpb > 0 ? o->lpb : 4;
    /* tempo: tick = 2.5 / BPM s, row = TPL ticks; pick the TPL whose BPM is closest to an integer */
    row_sec = u / 44100.0;
    {
        int t, best_t = 6;
        double best_err = 1e9;
        for (t = 1; t <= 32; t++) {
            double bpm = 2.5 * t / row_sec, err;
            if (bpm < (o->loop_ms > 0 ? 180 : 32) || bpm > 255) continue;      /* small module: short ticks, its fades are slides */
            err = (bpm - ila_floor(bpm + 0.5)); if (err < 0) err = -err;
            err = err / bpm + (t < 3 ? 0.01 : 0);          /* slight preference for TPL >= 3 */
            if (err < best_err) { best_err = err; best_t = t; }
        }
        if (sid_grid && sid_k) {     /* SID: one tick per play call, as long as a tick can be that short */
            for (t = sid_k; t > 1 && (sid_k % t || row_sec / t < 2.5 / 255); t--) ;
            best_t = t;
        }
        song->tpl = best_t;
        {   /* hundredths of a BPM: rounding to a whole one drifts by many rows over a song */
            int c = (int)ila_floor(250.0 * best_t / row_sec + 0.5);
            if (c < 3200) c = 3200;
            if (c > 25500) c = 25500;
            song->bpm = c / 100;
            song->bpm_frac = c % 100;
        }
    }
    if (o->bpm > 0 && o->tpl > 0) {              /* asked for: exactly these */
        song->bpm = o->bpm; song->bpm_frac = 0; song->tpl = o->tpl;
    }
    r->bpm = 2.5 * song->tpl / row_sec;
    r->tpl = song->tpl;

    extract_pcm(x);
    memset(loop_at, 0, sizeof loop_at);
    {
        int ni = 0, order[NCAND], no = 0, j;
        static uint8_t blk_of[MAX_INSTR + 1];
        /* most used first: at most 63 instruments */
        for (k = 0; k < NCAND; k++) if (pat_used[k] && (k < MAX_INSTR ? k < x->npat : (k - MAX_INSTR < x->nsmp && x->smp[k - MAX_INSTR].data))) order[no++] = k;
        for (k = 1; k < no; k++) { int vk = order[k]; j = k - 1; while (j >= 0 && pat_used[order[j]] < pat_used[vk]) { order[j + 1] = order[j]; j--; } order[j + 1] = vk; }
        if (no > lim) { r->instr_dropped = no - lim; no = lim; }
        /* keep the original order (chip voices, then samples) for numbering */
        for (k = 1; k < no; k++) { int vk = order[k]; j = k - 1; while (j >= 0 && order[j] > vk) { order[j + 1] = order[j]; j--; } order[j + 1] = vk; }
        /* one range per instrument, then the widest chip range split at its largest gap (or its middle note) */
        for (j = 0; j < no; j++) { cl_k[ncl] = order[j]; cl_lo[ncl] = pat_min[order[j]]; cl_hi[ncl] = pat_max[order[j]]; ncl++; }
        int span = o->quality >= 2 || v->clock[VC_SID] ? 23 : 11;      /* compact (and SID music: many programs): one instrument per two octaves */
        while (ncl < lim && !(o->render_ranges < 0)) {
            int w = -1, a, gap = -1, cut = -1, run, tot = 0, half;
            for (a = 0; a < ncl; a++)
                if (cl_k[a] < MAX_INSTR && cl_hi[a] - cl_lo[a] > span && (w < 0 || cl_hi[a] - cl_lo[a] > cl_hi[w] - cl_lo[w])) w = a;
            if (w < 0) break;
            k = cl_k[w];
            for (a = cl_lo[w], run = 0; a <= cl_hi[w]; a++) {          /* the largest gap of unused notes */
                if (pat_notes[k][a]) { if (run > gap && a > cl_lo[w]) { gap = run; cut = a; } run = 0; }
                else run++;
                tot += pat_notes[k][a];
            }
            if (gap < 1) {                                             /* none: at the middle of the notes */
                for (a = cl_lo[w], half = 0; a < cl_hi[w]; a++) { half += pat_notes[k][a]; if (2 * half >= tot) break; }
                cut = a + 1;
                /* half of them on the top note: that note alone (past the top, the range split into an empty one for ever) */
                if (cut > cl_hi[w]) cut = cl_hi[w];
            }
            for (a = cut; a < cl_hi[w] && !pat_notes[k][a]; a++) ;
            cut = a;
            for (a = cut - 1; a > cl_lo[w] && !pat_notes[k][a]; a--) ;
            cl_k[ncl] = k; cl_lo[ncl] = cut; cl_hi[ncl] = cl_hi[w]; cl_hi[w] = a;
            ncl++;
        }
        /* numbering: by voice, then by range */
        for (k = 1; k < ncl; k++) {
            int ck = cl_k[k], cl = cl_lo[k], ch = cl_hi[k];
            j = k - 1;
            while (j >= 0 && (cl_k[j] > ck || (cl_k[j] == ck && cl_lo[j] > cl))) { cl_k[j + 1] = cl_k[j]; cl_lo[j + 1] = cl_lo[j]; cl_hi[j + 1] = cl_hi[j]; j--; }
            cl_k[j + 1] = ck; cl_lo[j + 1] = cl; cl_hi[j + 1] = ch;
        }
        for (j = 0; j < ncl; j++) {
            Instrument *in;
            int tr, lo = cl_lo[j], hi = cl_hi[j];
            report(x, 40 + j * 55 / ncl);
            k = cl_k[j];
            in = &song->instr[++ni];
            cl_ins[j] = ni;
            if (!instr_of[k]) instr_of[k] = ni;
            {   /* the most common note volume becomes the instrument volume */
                int vv, bv = 64;
                for (vv = 0; vv <= 64; vv++) if (vol_hist[k][vv] > vol_hist[k][bv]) bv = vv;
                pat_vol[k] = bv ? bv : 64;
            }
            in->volume = (uint8_t)pat_vol[k];
            if (k < MAX_INSTR) {
                int hb = 0, h;
                in->type = INST_CHIP;
                in->patch = x->pat[k];
                snprintf(in->name, sizeof(in->name), "%s", x->pat[k].name);
                /* rendered at the range's most used note when no note is more than half an octave from it, else at its middle */
                for (h = lo, hb = lo; h <= hi && h < 128; h++) if (h >= 0 && pat_notes[k][h] > pat_notes[k][hb]) hb = h;
                if (hb - lo > (span + 1) / 2 || hi - hb > (span + 1) / 2) hb = (lo + hi + 1) / 2;
                /* small samples: at its highest note. Played lower, the sample fades later than the chip and the volume
                 * column can take it down; played higher it would be over too soon, and nothing brings it back */
                if (o->loop_ms > 0 && chip_info(in->patch.chip)->family == CHIPFAM_FM) hb = hi;
                in->chip_note = (uint8_t)(hb < 12 ? 12 : hb > 96 ? 96 : hb);
                {   /* the block the original used, from the nearest note it played: the key code sets the envelope rates */
                    int d, b = 0;
                    for (d = 0; d < 128 && !b; d++) {
                        if (hb - d >= 0 && pat_blk[k][hb - d]) b = pat_blk[k][hb - d] + (d + 6) / 12;
                        else if (hb + d < 128 && pat_blk[k][hb + d]) b = pat_blk[k][hb + d] - (d + 6) / 12;
                    }
                    in->patch.fblock = (uint8_t)(b >= 1 && b <= 8 ? b : 0);
                    blk_of[ni] = in->patch.fblock;
                }
                if (ncl > no) snprintf(in->name, sizeof(in->name), "%.15s %d-%d", x->pat[k].name, lo, hi);
                {   /* as long as the longest note needs: a sample played higher than it was
                     * rendered is used up faster. A few long notes can hold most of a part's
                     * time, so no percentile; 4 s, or for FM up to 16 (looped if it stands still) */
                    uint32_t q, ms = 120;
                    for (q = 0; q < (uint32_t)x->nnotes; q++) {
                        const Note *m = &x->notes[q];
                        double d;
                        if (chan_track[m->chan] < 0 || CAND(m) != k || m->midi < lo || m->midi > hi) continue;
                        d = (m->t1 - m->t0) * ila_exp2((m->midi - in->chip_note) / 12.0) / 44.1 + 30;
                        if (d > ms) ms = d > 16000 ? 16000u : (uint32_t)d;
                    }
                    if (ms > FM_LOOP_MS) {          /* room for the decay and a loop; the small and non-FM ones as before */
                        if (o->loop_ms > 0 || chip_info(in->patch.chip)->family != CHIPFAM_FM) ms = FM_LOOP_MS;
                        else if (ms < 8000) ms = 8000;
                    }
                    /* a wavetable voice (SCC patch: NES, Game Boy, HuC6280...; Namco WSG) with no macro is one cycle
                     * over and over: a short render holds all of it and loops */
                    if (wave_cycle(in)) ms = WAVE_HOLD_MS;
                    in->chip_hold_ms = (uint16_t)ms;
                }
                in->chip_rel_ms = (uint16_t)(o->rel_ms > 0 && o->rel_ms <= 8000 ? o->rel_ms : 600);
                if (in->patch.chip == CHIP_SID) {   /* the SID's release times (ms to silence), at most 3 s */
                    in->chip_rel_ms = sid_rel_ms[in->patch.u.sid.sr & 15] + 20;
                }
                in->chip_dirty = 1;
            } else {
                PcmSmp *sp = &x->smp[k - MAX_INSTR];
                in->type = INST_SAMPLE;
                instr_set_sample(in, sp->data, sp->len, sp->srate);
                in->smp.bits = (sp->chip == VC_SEGAPCM || sp->chip == VC_QSOUND || sp->chip == VC_YM2612 || sp->chip == VC_K007232 ||
                               (sp->chip == VC_C140 && !(sp->param & 1)) ||
                               (sp->chip == VC_HUC6280 && sp->param == HU_DDA)) ? 8 : 16;
                if (sp->llen && sp->lstart + sp->llen <= sp->len) { in->smp.loop_start = sp->lstart; in->smp.loop_len = sp->llen; }
                /* the DDA's values stay until the next one (about 7 kHz): those steps are its highs (over 4 kHz: 1% of
                 * the sound, nothing once smoothed). Played in steps, as the chip: no bytes more */
                if (sp->chip == VC_HUC6280 && sp->param == HU_DDA) in->steps = 1;
                /* the noise too: recorded at its rate but played at the nearest note and finetune, never quite that rate,
                 * so the mixer smoothed it between its values, and a white noise loses its top (Detana TwinBee 17, the
                 * cymbals: 25% of the noise over 16 kHz on the chip, 4% in the module, «highs clipped») */
                if ((sp->chip == VC_HUC6280 && (sp->param & 0xFF00) == 0x4E00) || (sp->chip == VC_NES && sp->start >= 0x10000u) ||
                    (sp->chip == VC_GAMEBOY && sp->param < 0x100)) in->steps = 1;      /* NES, Game Boy: their noise too */
                snprintf(in->name, sizeof(in->name), "%s smp %d", vgm_chip_name(sp->chip), k - MAX_INSTR + 1);
                if (o->src_vgm > 0 && o->src_vgm <= MAX_VSRC && !(sp->param & SMP_CAP)) {      /* how to make it again from the VGM */
                    InstrSrc *q = &in->src;
                    q->vgm = (uint8_t)o->src_vgm; q->chip = (uint8_t)sp->chip; q->inst = sp->inst;
                    q->start = sp->start; q->end = sp->end; q->loop = sp->loop; q->param = sp->param;
                    q->rate_mhz = (uint32_t)(sp->rate * 1000.0 + 0.5); q->cur_rate = sp->srate;
                    memcpy(q->regs, sp->regs, sizeof q->regs);
                }
            }
            /* tracker range C-1..B-8 = MIDI 36..131: transpose low instruments */
            tr = 0;
            {   /* and the pitches its notes move to: below the tracker's C-1 a pitch change was dropped (Splatterhouse 02,
                 * voice 1: one note whose bass goes 14 semitones down, held at the lowest note) */
                int low = k < MAX_INSTR ? lo : pat_min[k];
                uint32_t q;
                if (k < MAX_INSTR)
                    for (q = 0; q < (uint32_t)x->npits; q++) {
                        const Note *m = &x->notes[x->pits[q].note];
                        int pm = (int)ila_floor(x->pits[q].fp + 0.5);
                        if (pm < low && chan_track[m->chan] >= 0 && CAND(m) == k && m->midi >= lo && m->midi <= hi) low = pm;
                    }
                while (low - 35 + tr < 1 && tr < 48) tr += 12;
            }
            in->transpose = (int8_t)-tr;
            if (k < MAX_INSTR) {
                uint32_t rmax = o->render_rate ? o->render_rate : 22050;
                int bright = 0;
                if (o->loop_ms > 0 && chip_info(in->patch.chip)->family == CHIPFAM_FM) {
                    loop_at[ni] = small_sample(in, o, hi, 0);
                    continue;
                }
                if (wave_cycle(in) && o->quality < 2) {
                    /* the steps of a wavetable are its sound (the PC Engine's edge): at 22 kHz everything over 11 kHz
                     * went, 15-25 dB under the chip; the sample is short, the full rate costs little */
                    in->chip_rate = 44100;
                    instr_render_chip(in, 44100, 1);
                    bright = 1;
                    if (!in->smp.loop_len) {            /* no loop found: as long as the notes need, as before */
                        in->chip_hold_ms = FM_LOOP_MS;
                        instr_render_chip(in, 44100, 1);
                    }
                } else if (rmax >= 22050 && rmax < 44100 && o->quality < 2 && !o->max_instr) {   /* a bright sound keeps its highs */
                    in->chip_rate = 44100;
                    instr_render_chip(in, 44100, 1);
                    bright = smp_needs_more(&in->smp, rmax);
                    if (!bright) in->chip_rate = 0;
                }
                if (!bright) instr_render_chip(in, rmax, 1);
                if (o->quality >= 1 && !bright) {         /* the lowest rate that holds its sound */
                    uint32_t rq = smp_rate_for(&in->smp, rmax, o->quality >= 2 ? 16000 : 22050);
                    if (rq < rmax) { in->chip_rate = rq; instr_render_chip(in, rq, 1); }
                }
                if (in->smp.loop_len) loop_at[ni] = (double)in->smp.loop_start / (in->chip_rate ? in->chip_rate : rmax);
            }
        }
        r->instruments = ni;
        if (o->loop_ms > 0 && o->max_bytes > 0) {       /* too big: shorter samples, first where bytes are many and little heard */
            static uint8_t step[MAX_INSTR + 1];
            static double heard[MAX_INSTR + 1];
            uint64_t tot = 0;
            uint32_t q;
            memset(step, 0, sizeof step); memset(heard, 0, sizeof heard);
            for (q = 0; q < (uint32_t)x->nnotes; q++) {
                const Note *m = &x->notes[q];
                if (chan_track[m->chan] < 0) continue;
                j = ins_of_note(CAND(m), m->midi, cl_k, cl_lo, cl_hi, cl_ins, ncl, instr_of);
                if (j) heard[j] += ((m->t1 - m->t0) / 44100.0 + 0.1) * (m->vol + 1);
            }
            for (j = 1; j <= ni; j++) tot += song->instr[j].smp.length;
            while (tot > (uint64_t)o->max_bytes) {
                double bw = 0;
                int w = -1, c;
                for (c = 0; c < ncl; c++) {
                    double z;
                    j = cl_ins[c];
                    if (cl_k[c] >= MAX_INSTR || step[j] + 1 >= SMALL_STEPS || chip_info(song->instr[j].patch.chip)->family != CHIPFAM_FM) continue;
                    z = song->instr[j].smp.length / (sq(heard[j]) + 0.5) / (1 + step[j]);      /* the same one not always */
                    if (w < 0 || z > bw) { w = c; bw = z; }
                }
                if (w < 0) break;
                j = cl_ins[w];
                tot -= song->instr[j].smp.length;
                song->instr[j].patch = x->pat[cl_k[w]];      /* small_sample() changes it */
                song->instr[j].patch.fblock = blk_of[j];
                loop_at[j] = small_sample(&song->instr[j], o, cl_hi[w], ++step[j]);
                tot += song->instr[j].smp.length;
            }
        }
    }

    report(x, 96);
    /* blocks */
    rows = (int)((e - s + u - 1) / u);
    /* the file's loop: the module jumps back there at its end, so a block starts
     * on the loop row and the loop is a whole number of rows (rounded, not up) */
    if (v->loop_ev >= 0 && v->loop_samples && v->loop_samples < v->total_samples && e == v->total_samples) {
        uint32_t at = v->total_samples - v->loop_samples;
        if (at >= s + u / 2 && at < e) {
            loop_row = (int)((at - s + u / 2) / u);
            rows = loop_row + (int)((v->loop_samples + u / 2) / u);
        } else if (at < s + u / 2) rows = (int)((v->loop_samples + u / 2) / u);
    }
    if (rows < 1) rows = 1;
    if (loop_row >= rows) loop_row = 0;
    /* blocks of 64 rows, cut short before the loop row and at the end */
    {
        int at = 0;
        for (nblocks = 0; nblocks < MAX_BLOCKS && at < rows; nblocks++) {
            int len = rows - at < 64 ? rows - at : 64;
            if (loop_row && at < loop_row && at + len > loop_row) len = loop_row - at;
            if (loop_row && at == loop_row) loop_block = nblocks;
            if (nblocks == 0) block_resize(song->blocks[0], len);
            else if (song_add_block(song, len) < 0) break;
            bstart[nblocks] = at;
            at += len;
        }
        bstart[nblocks] = at;
        rows = at;
    }
    r->rows = rows;
    song->seq_len = nblocks;
    for (b = 0; b < nblocks; b++) song->seq[b] = (uint16_t)b;

#define CELL(row, tr) cell_at(song, bstart, nblocks, (row), (tr))
    /* the instrument of a note: its voice's range that holds the note */
#define INS_OF(n) ins_of_note(CAND(n), (n)->midi, cl_k, cl_lo, cl_hi, cl_ins, ncl, instr_of)
    /* the true key-on and key-off times of the note on each row, for the release model */
    ktime = (uint32_t *)calloc((size_t)rows * tracks * 2 + 1, sizeof(uint32_t));
    if (x->nrelc) { relrow = (uint8_t *)calloc((size_t)rows * tracks + 1, 1); relt = (uint32_t *)calloc((size_t)rows * tracks + 1, sizeof(uint32_t)); }
    if (!relt) { free(relrow); relrow = NULL; }
    klvl = (uint8_t *)calloc((size_t)rows * tracks + 1, 1);
    for (i = 0; i < (uint32_t)x->nnotes; i++) {
        Note *n = &x->notes[i];
        int tr = chan_track[n->chan], row, offrow, note, ft, dtick, cut;
        Instrument *in;
        Cell *c;
        if (tr < 0) continue;
        r->notes++;
        dtick = 0;
        if (n->dly && n->t0 >= s) {     /* SID: the sound starts after the ADSR delay: a later row, or 1Fx0 */
            double tk = (double)u / (song->tpl ? song->tpl : 1), ta = (double)n->t0 + n->dly - s;
            row = (int)(ta / u);
            dtick = (int)ila_floor((ta - (double)row * u) / tk + 0.5);
            if (dtick >= song->tpl) { row++; dtick = 0; }
        } else row = row_at(n->t0, s, u);
        if (row >= rows) { r->notes_dropped++; continue; }
        if (!INS_OF(n)) { r->notes_dropped++; continue; }
        in = &song->instr[INS_OF(n)];
        note = n->midi - 35 - in->transpose;
        if (note < 1 || note > 96) { r->notes_dropped++; continue; }
        ft = (int)ila_floor((n->fp - n->midi) * 8.0 + 0.5);
        if (n->ins < 0 || n->fp == 60) ft = 0;             /* samples: tuned by their rate; drums */
        c = CELL(row, tr);
        if (o->loop_ms > 0 && c->note && c->note != NOTE_OFF) {       /* long rows: two notes on one. The first goes a row back, or this one a row on */
            Cell *q = row ? CELL(row - 1, tr) : NULL, *z = row + 1 < rows ? CELL(row + 1, tr) : NULL;
            if (q && (!q->note || q->note == NOTE_OFF) && !q->cmd && !q->cmd2) {
                *q = *c;
                memset(c, 0, sizeof *c);
                if (ktime) { size_t a = ((size_t)row * tracks + tr) * 2, b2 = a - (size_t)tracks * 2; ktime[b2] = ktime[a]; ktime[b2 + 1] = ktime[a + 1]; }
                if (klvl) klvl[(size_t)(row - 1) * tracks + tr] = klvl[(size_t)row * tracks + tr];
            } else if (z && !z->note) { c = z; row++; }
        }
        if (c->note && c->note != NOTE_OFF) r->notes_dropped++;       /* two notes on one row: keep the later */
        cut = c->note == NOTE_OFF ? 0 : c->cmd == 0x18 ? c->arg : c->cmd2 == 0x18 ? c->arg2 : -1;     /* the stop of the note before, on this row */
        c->note = (uint8_t)note;
        c->cmd = c->arg = 0;
        if (ft) { c->cmd = 0x15; c->arg = (uint8_t)(int8_t)ft; }
        if (dtick > 0 && dtick < 16) {
            /* the delay in the first column (the player looks for 1F there); the old note's stop
             * before it, else the finetune, in the second */
            if (c->cmd && !c->cmd2) { c->cmd2 = c->cmd; c->arg2 = c->arg; }
            c->cmd = 0x1F; c->arg = (uint8_t)(dtick << 4);
            if (cut >= 0 && cut < dtick) { c->cmd2 = 0x18; c->arg2 = (uint8_t)cut; }
        }
        c->instr = (uint8_t)INS_OF(n);
        c->vol = n->vol == pat_vol[CAND(n)] ? 0 : (uint8_t)(n->vol + 1);   /* only when not the default */
        if (ktime) { ktime[((size_t)row * tracks + tr) * 2] = n->t0 + n->dly + 1; ktime[((size_t)row * tracks + tr) * 2 + 1] = n->t1; }
        if (klvl) klvl[(size_t)row * tracks + tr] = n->lvl0;
        offrow = row_at(n->t1, s, u);
        if (n->ins >= 0 && x->pat[n->ins].chip == CHIP_SID && n->t1 >= s
            && (((x->pat[n->ins].u.sid.rctrl & 1) && (!(x->pat[n->ins].u.sid.rctrl & 0xF0) || (x->pat[n->ins].u.sid.rctrl & 0x08)))
                || sid_rel_ms[x->pat[n->ins].u.sid.sr & 15] <= u / 44.1 / (song->tpl ? song->tpl : 1))) {
            /* a SID voice the gate-off silences (test bit, no waveform, a release within a tick): the
             * sound stops there, also inside a row, before the next note's ADSR delay (18xx: stop
             * on that tick) */
            double tk = (double)u / (song->tpl ? song->tpl : 1), ta = (double)n->t1 - s;
            int orow = (int)(ta / u), otick = (int)ila_floor((ta - (double)orow * u) / tk + 0.5);
            if (otick >= song->tpl) { orow++; otick = 0; }
            if (orow > row && orow < rows) {     /* a stop, not a key-off: the chip's release is not heard */
                Cell *o2 = CELL(orow, tr);
                if (!o2->note && !o2->cmd) { o2->cmd = 0x18; o2->arg = (uint8_t)otick; }
                else if (!o2->note && !o2->cmd2) { o2->cmd2 = 0x18; o2->arg2 = (uint8_t)otick; }
            } else if (orow == row && otick > dtick) {
                /* over within its own row: the stop goes with the note (before its finetune, when the
                 * row has no room for both: a note this short is heard more by its length) */
                if (!c->cmd) { c->cmd = 0x18; c->arg = (uint8_t)otick; }
                else if (!c->cmd2) { c->cmd2 = 0x18; c->arg2 = (uint8_t)otick; }
                else if (c->cmd2 == 0x15) { c->cmd2 = 0x18; c->arg2 = (uint8_t)otick; }
                else if (c->cmd == 0x15) { c->cmd = 0x18; c->arg = (uint8_t)otick; }
            }
            continue;
        }
        if (offrow <= row && n->ins >= 0 && n->t1 > n->t0) offrow = row + 1;      /* over within its row: else it would go on until the next note */
        if (offrow > row && offrow < rows && n->rel && relrow) {      /* a fade, written once all the notes are in */
            relrow[(size_t)offrow * tracks + tr] = n->rel; relt[(size_t)offrow * tracks + tr] = n->t1;
        } else if (offrow > row && offrow < rows) {
            Cell *o2 = CELL(offrow, tr);
            if (!o2->note) o2->note = NOTE_OFF;
        }
    }
    /* pitch changes of held notes: the note again without replaying it (0FFD), with its
     * finetune (15xx). Rows with a real note or a stop are left alone */
    vfrom = o->loop_ms > 0 ? (int32_t *)malloc(((size_t)x->nnotes + 1) * sizeof(int32_t)) : NULL;
    if (vfrom) {       /* the small module: vibratos become effects, their pitch rows go */
        const PitchEv **list = (const PitchEv **)malloc(((size_t)x->npits + 1) * sizeof *list);
        uint32_t *at = (uint32_t *)calloc((size_t)x->nnotes + 2, sizeof(uint32_t));
        int bd = 0;
        for (i = 0; i < v->nev; i++) if (IS_OPL(v->ev[i].chip) && v->ev[i].kind == VE_WRITE && (v->ev[i].reg & 255) == 0xBD && v->ev[i].time < e) bd |= v->ev[i].val & 0xC0;
        if (list && at) {
            for (i = 0; i < (uint32_t)x->npits; i++) at[x->pits[i].note + 2]++;
            for (i = 2; i < (uint32_t)x->nnotes + 2; i++) at[i] += at[i - 1];
            for (i = 0; i < (uint32_t)x->npits; i++) list[at[x->pits[i].note + 1]++] = &x->pits[i];
        }
        /* what each voice's vibrato is, for its notes too short to show it: the sums of its longer notes' */
        memset(vsum, 0, sizeof vsum);
        for (i = 0; list && at && i < (uint32_t)x->nnotes; i++) {
            const Note *n = &x->notes[i];
            uint32_t f0, f1;
            double mid;
            Vib vb;
            if (n->ins >= 0 && chan_track[n->chan] >= 0 && driver_vibrato(n, list + at[i], (int)(at[i + 1] - at[i]), &vb, &f0, &f1, &mid)) {
                vsum[n->ins][0] += 1; vsum[n->ins][1] += (float)vb.cents; vsum[n->ins][2] += (float)vb.hz; vsum[n->ins][3] += (float)(mid - n->fp);
            }
        }
        for (i = 0; i < (uint32_t)x->nnotes; i++) {
            const Note *n = &x->notes[i];
            int tr = chan_track[n->chan], row, r0, r1, note, sw = 0;
            uint32_t f0 = n->t0, f1 = n->t1 > n->t0 ? n->t1 : n->t0;
            double tdb = 0, thz = 0, mid = n->fp;
            uint8_t cmd = 0, arg = 0, targ = 0;
            Vib vb = { 0, 0 };
            vfrom[i] = 0;
            if (tr < 0 || n->ins < 0 || !INS_OF(n) || chip_info(x->pat[n->ins].chip)->family != CHIPFAM_FM) continue;
            if (list && at && at[i + 1] > at[i] && driver_vibrato(n, list + at[i], (int)(at[i + 1] - at[i]), &vb, &f0, &f1, &mid)) sw = 1;
            else if (list && at && at[i + 1] > at[i] && vsum[n->ins][0] > 0) {
                const float *q = vsum[n->ins];
                double a = q[1] / q[0] / 100, c0 = n->fp + q[3] / q[0];
                uint32_t k2;
                for (k2 = at[i]; k2 < at[i + 1] && ila_fabs(list[k2]->fp - c0) < a * 1.4 + 0.05; k2++) ;
                if (k2 == at[i + 1]) { sw = 1; vb.cents = a * 100; vb.hz = q[2] / q[0]; mid = c0; f0 = list[at[i]]->t; }
            }
            if (!sw) vb = chip_vibrato(&x->pat[n->ins], bd, &tdb, &thz);
            note = n->midi - 35 - song->instr[INS_OF(n)].transpose;
            if (!vib_effect(&vb, note, song->tpl, u / 44100.0, &cmd, &arg)) cmd = 0;
            if (tdb >= 1 && song->tpl > 1) {           /* 07xy: sine 255 * depth >> 6 of 64 volumes */
                int sp = (int)(thz * 64.0 * (u / 44100.0) / (song->tpl - 1) + 0.5), lv = n->vol > 0 ? n->vol : 1;
                int dp = (int)(lv * (1 - ila_exp2(-tdb / 6.0206)) / 4.0 + 0.5);
                if (dp) targ = (uint8_t)((sp < 1 ? 1 : sp > 15 ? 15 : sp) << 4 | (dp > 15 ? 15 : dp));
            }
            if (sw) vfrom[i] = 1;                      /* its pitch rows go, also when the swing is too small for a note's period */
            if (!cmd && !targ && !sw) continue;
            r0 = row_at(f0, s, u); r1 = row_at(n->t1 > n->t0 ? n->t1 : f1, s, u);
            row = row_at(n->t0, s, u);
            if (r0 < row) r0 = row;
            if (sw && ila_fabs(mid - n->fp) >= 0.09) {      /* it swings around another pitch */
                int q8 = (int)ila_floor(mid * 8.0 + 0.5), nn = (q8 + 4) >> 3, fr = r0 > row ? r0 : row + 1;
                Cell *c = fr < r1 && fr < rows ? CELL(fr, tr) : NULL;
                if (c && !c->note) { c->note = (uint8_t)(nn - 35 - song->instr[INS_OF(n)].transpose); c->cmd = 0x0F; c->arg = 0xFD; c->cmd2 = 0x15; c->arg2 = (uint8_t)(int8_t)(q8 - nn * 8); }
            }
            for (row = r0; row < r1 && row < rows; row++) {
                Cell *c = CELL(row, tr);
                if (row > r0 && (c->note == NOTE_OFF || (c->note && c->instr))) break;
                if (cmd && !c->cmd && !c->arg) { c->cmd = cmd; c->arg = arg; }
                else if (cmd && !c->cmd2 && !c->arg2) { c->cmd2 = cmd; c->arg2 = arg; }
                if (targ && !c->cmd && !c->arg) { c->cmd = 0x07; c->arg = targ; }
                else if (targ && !c->cmd2 && !c->arg2) { c->cmd2 = 0x07; c->arg2 = targ; }
            }
        }
        free(list); free(at);
    }
    for (i = 0; i < (uint32_t)x->npits; i++) {
        const PitchEv *pe = &x->pits[i];
        const Note *n = &x->notes[pe->note];
        int tr = chan_track[n->chan], row, q8, note, ft;
        Cell *c;
        if (tr < 0 || !INS_OF(n) || (vfrom && vfrom[pe->note])) continue;
        row = row_at(pe->t, s, u);
        if (row >= rows || row <= row_at(n->t0, s, u)) continue;
        c = CELL(row, tr);
        if (c->note == NOTE_OFF || (c->note && c->instr)) continue;
        q8 = (int)ila_floor(pe->fp * 8.0 + 0.5);
        note = (q8 + 4) >> 3;
        ft = q8 - note * 8;
        note -= 35 + song->instr[INS_OF(n)].transpose;
        if (note < 1 || note > 96) continue;
        c->note = (uint8_t)note;
        c->cmd = 0x0F; c->arg = 0xFD;
        c->cmd2 = 0x15; c->arg2 = (uint8_t)(int8_t)ft;
    }
    free(vfrom);
    report(x, 99);
    /* volume changes on rows without a note */
    stopped = (uint8_t *)calloc((size_t)rows * tracks + 1, 1);
    for (i = 0; i < (uint32_t)x->nvols; i++) {
        VolEv *ve = &x->vols[i];
        int tr = chan_track[ve->chan], row;
        Cell *c;
        if (tr < 0) continue;
        row = row_at(ve->t, s, u);
        if (row >= rows) continue;
        c = CELL(row, tr);
        if (c->note && c->note != NOTE_OFF && c->instr) {
            /* on the row of its own note: a rise goes into the note (a driver's attack), a fall waits for
             * the next row; left out, the old level would stay until the next change */
            Cell *nx = row + 1 < rows ? CELL(row + 1, tr) : NULL;
            uint32_t kt = ktime ? ktime[((size_t)row * tracks + tr) * 2] : 0;
            int nv = c->vol ? c->vol - 1 : song->instr[c->instr].volume;
            if (!kt || ve->t < kt) continue;                /* before the note (kt: its key-on + 1) */
            if (nx && nx->note) nx = NULL;
            if (ve->vol > nv) { c->vol = (uint8_t)(ve->vol + 1); if (nx && nx->vol) nx->vol = c->vol; }
            else if (nx) { nx->vol = (uint8_t)(ve->vol + 1); if (ve->stop && stopped) stopped[(size_t)(row + 1) * tracks + tr] = 1; }
            continue;
        }
        c->vol = (uint8_t)(ve->vol + 1);
        if (ve->stop && stopped) stopped[(size_t)row * tracks + tr] = 1;
    }
    /* the YMF278B's releases: from the key-off the volume follows the chip's fade, row by row, until it is
     * silent (then the stop) or the next note */
    if (relrow) {
        int tr, row;
        for (tr = 0; tr < tracks; tr++) {
            int vol = 0;
            for (row = 0; row < rows; row++) {
                Cell *c = CELL(row, tr);
                size_t k = (size_t)row * tracks + tr;
                if (c->note && c->note != NOTE_OFF && c->instr) vol = c->vol ? c->vol - 1 : song->instr[c->instr].volume;
                else if (c->vol && c->note != NOTE_OFF) vol = c->vol - 1;
                if (relrow[k]) {
                    const RelCurve *rc = &x->relc[relrow[k] - 1];
                    int r2, last = vol, base = vol;
                    for (r2 = row; r2 < rows; r2++) {
                        Cell *q = CELL(r2, tr);
                        double ms = ((double)s + (double)r2 * u - relt[k]) / 44.1;
                        uint32_t st = ms > 0 ? (uint32_t)(ms / 10) : 0;
                        int nv;
                        if (q->note) break;                                   /* the next note, or a stop */
                        if (st >= rc->n) { if (!q->note) q->note = NOTE_OFF; break; }
                        nv = (int)(base * ila_exp2(-rc->db[st] / 2.0 / 6.0206) + 0.5);
                        if (nv < 1) { if (!q->note) q->note = NOTE_OFF; break; }
                        if (nv != last) { q->vol = (uint8_t)(nv + 1); last = nv; }
                    }
                }
            }
        }
    }
    /* a note held longer than its sample (drivers that key on once and then play by
     * changing the frequency): the sample would run out and stay silent, so the note
     * starts again there. Only for sounds that hold on the chip */
    {
        int tr, row;
        double row_ms = u / 44.1;
        for (tr = 0; tr < tracks; tr++) {
            int ins = 0, note = 0, ft = 0, vol = 0;
            double used = 0;
            for (row = 0; row < rows; row++) {
                Cell *c = CELL(row, tr);
                Instrument *in;
                if (c->note == NOTE_OFF) ins = 0;
                else if (c->note) {
                    note = c->note;
                    ft = c->cmd == 0x15 ? (int8_t)c->arg : c->cmd2 == 0x15 ? (int8_t)c->arg2 : 0;
                    if (c->instr) { ins = c->instr; used = 0; vol = song->instr[ins].volume; }
                }
                if (c->vol && c->note != NOTE_OFF) vol = c->vol - 1;
                {   /* stopped in this row: the note there, unless the stop is the old note's, before its delay */
                    int st = c->cmd == 0x18 ? c->arg : c->cmd2 == 0x18 ? c->arg2 : -1;
                    int dl = c->cmd == 0x1F ? c->arg >> 4 : c->cmd2 == 0x1F ? c->arg2 >> 4 : 0;
                    if (st >= 0 && (!c->note || c->note == NOTE_OFF || st > dl)) { ins = 0; continue; }
                }
                if (!ins || loop_at[ins] > 0 || !holds_on(&song->instr[ins])) continue;      /* (a looping sample never runs out) */
                in = &song->instr[ins];
                if (used >= in->chip_hold_ms && vol > 0) {
                    if (c->cmd == 0x0F && c->arg == 0xFD) { c->cmd = c->cmd2; c->arg = c->arg2; c->cmd2 = c->arg2 = 0; }
                    c->note = (uint8_t)note;
                    c->instr = (uint8_t)ins;
                    if (ft && c->cmd != 0x15 && c->cmd2 != 0x15 && !c->cmd && !c->arg) { c->cmd = 0x15; c->arg = (uint8_t)(int8_t)ft; }
                    if (vol != in->volume) c->vol = (uint8_t)(vol + 1);
                    used = 0;
                }
                used += row_ms * ila_exp2((note + in->transpose + ft / 8.0 - (in->chip_note - 35)) / 12.0);
            }
        }
    }
    /* release: a stop would cut the sound, while an FM chip fades it out. The level of each
     * track's FM voice is followed with the envelope of its instrument (probe_env): the attack
     * from the key-on for as long as the key is held, then the release. A key-on during a
     * release starts its attack from the level still sounding, as the chip does: the sample
     * starts where its own attack is at that level (19xx). Rows after the key-off get the
     * modelled level over the sample's own as volume; the stop comes when it is over. The
     * state follows the true times of the notes, not their rows */
    {
        /* pass 0 only measures: a note that starts inside its sample (19xx) uses up more of it than its
         * length says, so the samples too short for that are rendered again, longer */
        static uint32_t need[MAX_INSTR + 1];
        int tr, pass;
        uint32_t rr0 = o->render_rate ? o->render_rate : 22050, rr = rr0;
        memset(need, 0, sizeof need);
        for (pass = 0; pass < 2; pass++)
        for (tr = 0; tr < tracks; tr++) {
            int row, vol = 0, ins = 0, curv = 0;
            const ProbeEnv *pe = NULL;
            double sp = 1, p0 = 0, q0 = 0;     /* the note: attack position it starts from (s), sample offset (s) */
            double t0 = 0, t1 = -1;            /* its key-on and key-off, in output samples */
            double loff = 0, toff = -1;        /* level at the last key-off and when */
            for (row = 0; row < rows; row++) {
                Cell *c = CELL(row, tr);
                int j;
                if (c->note && c->note != NOTE_OFF && c->instr) {
                    int ft = c->cmd == 0x15 ? (int8_t)c->arg : c->cmd2 == 0x15 ? (int8_t)c->arg2 : 0;
                    size_t kx = ((size_t)row * tracks + tr) * 2;
                    double lnow = 0, nt0 = ktime && ktime[kx] ? ktime[kx] - 1.0 : s + (double)row * u;
                    const ProbeEnv *npe;
                    rr = song->instr[c->instr].chip_rate ? song->instr[c->instr].chip_rate : rr0;
                    npe = probe_env(&song->instr[c->instr], c->instr, rr);
                    if (pe && toff < 0 && t1 < 0) t1 = nt0;          /* no key-off seen: it ended here */
                    if (pe && npe == pe) {                            /* what the voice still sounds */
                        if (toff < 0 && t1 >= t0 && t1 < nt0) { loff = pe_held(pe, p0 + (t1 - t0) / 44100.0); toff = t1; }     /* its key-off had no row of its own */
                        if (toff >= 0 && nt0 >= toff) lnow = loff * pe_rel(pe, (nt0 - toff) / 44100.0);
                        else lnow = pe_held(pe, p0 + (nt0 - t0) / 44100.0);
                    }
                    ins = c->instr; vol = c->vol ? c->vol - 1 : song->instr[ins].volume;
                    sp = ila_exp2((c->note + song->instr[ins].transpose + ft / 8.0 - (song->instr[ins].chip_note - 35)) / 12.0);
                    pe = npe; t0 = nt0; t1 = ktime && ktime[kx] ? (double)ktime[kx + 1] : -1.0; toff = -1; loff = 0;
                    p0 = q0 = 0;
                    if (pe && klvl && klvl[kx / 2])        /* a SID: the level its envelope really was at */
                        lnow = pe->e[pe->peak] * (klvl[kx / 2] - 1) / 255.0;
                    if (pe && lnow > 0 && !(c->cmd && c->cmd2) && song->instr[ins].smp.data) {
                        static const double att_ms[16] = { 2, 8, 16, 24, 38, 56, 68, 80, 100, 250, 500, 800, 1000, 3000, 5000, 8000 };
                        double qf;
                        uint32_t q;
                        if (klvl && klvl[kx / 2] && song->instr[ins].patch.chip == CHIP_SID)    /* the SID's attack is linear */
                            p0 = att_ms[song->instr[ins].patch.u.sid.ad >> 4] / 1000.0 * (klvl[kx / 2] - 1) / 255.0;
                        else p0 = pe_inv(pe, lnow);
                        qf = p0 * rr / 256.0;
                        q = (uint32_t)(qf + 0.5);
                        if (q > 255) q = 255;
                        if (q && (uint64_t)q * 256 < song->instr[ins].smp.length) {
                            if (!pass) ;
                            else if (!c->cmd2) { c->cmd2 = 0x19; c->arg2 = (uint8_t)q; }
                            else { c->cmd = 0x19; c->arg = (uint8_t)q; }
                            q0 = q * 256.0 / rr;
                            if (!pass && t1 > t0 && chip_info(song->instr[ins].patch.chip)->family == CHIPFAM_FM) {
                                double ms = (q0 + (t1 - t0) * sp / 44100.0) * 1000.0 + 30;
                                if (ms > 4000) ms = 4000;                     /* as for the notes' own lengths */
                                if (ms > need[ins]) need[ins] = (uint32_t)ms;
                            }
                        }
                    }
                }
                if (c->vol && c->note != NOTE_OFF) vol = c->vol - 1;
                if (!c->note || (c->note != NOTE_OFF && c->instr)) { if (c->note || c->vol) curv = vol; }
                if (pass && ins && pe && o->loop_ms > 0 && c->note != NOTE_OFF && (t1 < 0 || t1 > s + (double)(row + 1) * u)) {
                    /* held: the chip's level over the sample's (which loops, and is slower on a lower note), where the row
                     * starts, and a slide to what it is where the row ends */
                    double tm = s + (double)row * u - t0, te = tm + u, h, g = 1;
                    int own = c->note && c->instr, nv, ne;
                    if (tm < 0) tm = 0;
                    h = smp_level(pe, ins, q0 + te * sp / 44100.0);
                    h = h > 1 ? pe_held(pe, p0 + te / 44100.0) / h : 1;
                    if (h < 1) {      /* only a fall that lasts: after a quick peak the sample is there a moment later by itself */
                        double h2 = smp_level(pe, ins, q0 + (te + u) * sp / 44100.0);
                        h2 = h2 > 1 ? pe_held(pe, p0 + (te + u) / 44100.0) / h2 : 1;
                        if (h2 > h) h = h2;
                    }
                    if (!own) { g = smp_level(pe, ins, q0 + tm * sp / 44100.0); g = g > 1 ? pe_held(pe, p0 + tm / 44100.0) / g : 1; }
                    if (h > g) g = h;      /* the same for where it starts */
                    nv = own ? vol : (int)(vol * (g > 1 ? 1 : g) + 0.5);
                    ne = (int)(vol * (h > 1 ? 1 : h) + 0.5);
                    if (own) curv = nv;
                    else if (!near_vol(nv, curv) || c->vol) { c->vol = (uint8_t)(nv + 1); curv = nv; }
                    if (!near_vol(ne, curv)) curv -= fade_row(c, curv, ne, song->tpl);
                }
                if (c->note != NOTE_OFF || !ins || !pe) continue;
                {
                    double tk = t1 >= t0 ? t1 : s + (double)row * u;     /* the true key-off */
                    loff = pe_held(pe, p0 + (tk - t0) / 44100.0);
                    toff = tk;
                }
                if (!pass) { ins = 0; continue; }
                if (stopped && stopped[(size_t)row * tracks + tr]) continue;         /* let go where it is silenced: the note-off and volume 0 stand */
                c->note = 0; c->vol = 0;
                for (j = 0; row + j < rows; j++) {
                    Cell *d = CELL(row + j, tr);
                    if (j && stopped && stopped[(size_t)(row + j) * tracks + tr]) { d->note = NOTE_OFF; d->vol = 1; break; }
                    double tr_t = s + (double)(row + j + 1) * u;          /* the end of the row: no row louder than the chip */
                    double lt = loff * pe_rel(pe, (tr_t - toff) / 44100.0);
                    double ls = smp_level(pe, ins, q0 + (tr_t - t0) * sp / 44100.0);
                    double g = ls > 1e-3 ? lt / ls : 0;
                    if (g > 1) g = 1;
                    if (j && d->note && d->instr) break;
                    if (j && d->note == NOTE_OFF) d->note = 0;
                    if (o->loop_ms > 0 && song->tpl > 1) {         /* from the level where the row starts, sliding */
                        double ts = tr_t - u * 0.75, l0 = ts > toff ? loff * pe_rel(pe, (ts - toff) / 44100.0) : loff;
                        double s0 = smp_level(pe, ins, q0 + (ts - t0) * sp / 44100.0), h = s0 > 1e-3 ? l0 / s0 : 0;
                        int a = (int)(vol * (h > 1 ? 1 : h) + 0.5), z = (int)(vol * g + 0.5);
                        if (!j && row && a < curv - 2 && ts > toff) {      /* the key went up in the row before: it fades there, not at once here */
                            Cell *q = CELL(row - 1, tr);
                            uint8_t *y = q->cmd == 0x0D ? &q->arg : q->cmd2 == 0x0D ? &q->arg2 : NULL;
                            if (y && *y < 16) {
                                int n = song->tpl - 1, w = *y + (curv - a + n - 1) / n;
                                if (w > 15) w = 15;
                                curv -= (w - *y) * n; *y = (uint8_t)w;
                            } else if (!y) curv -= fade_row(q, curv, a, song->tpl);
                            if (curv < 0) curv = 0;
                        }
                        if (a < 1 || l0 < pe->e[pe->peak] * 0.002 || (j && curv < 1)) { d->note = NOTE_OFF; d->vol = 0; break; }
                        {   /* a release falls fast, then slowly: the slide goes through the middle of the row, a little
                             * below the end at most (the next row sets its own level) */
                            double tm = tr_t - u / 2.0, l1 = tm > toff ? loff * pe_rel(pe, (tm - toff) / 44100.0) : loff, s1 = smp_level(pe, ins, q0 + (tm - t0) * sp / 44100.0);
                            int m = (int)(vol * (s1 > 1e-3 ? (l1 / s1 > 1 ? 1 : l1 / s1) : 0) + 0.5), y = a - 2 * (a - m);
                            if (y < z - a / 6) y = z - a / 6;
                            if (y < z) z = y;
                        }
                        {
                            int now = near_vol(a, curv) ? curv : a, y = z < now ? fade_row(d, now, z, song->tpl) : 0;
                            if (z < now && !y) now = (now + z + 1) / 2;
                            if (now != curv) d->vol = (uint8_t)(now + 1);
                            curv = now - y;
                        }
                        continue;
                    }
                    if (lt < pe->e[pe->peak] * 0.002 || (int)(vol * g + 0.5) < 1) { d->note = NOTE_OFF; d->vol = 0; break; }
                    d->vol = (uint8_t)((int)(vol * g + 0.5) + 1);
                }
                row += j - 1 > 0 ? j - 1 : 0;
                ins = 0;
            }
            if (!pass && tr == tracks - 1) {
                int k2, again = 0;
                for (k2 = 1; k2 <= MAX_INSTR; k2++) {
                    Instrument *in = &song->instr[k2];
                    if (need[k2] <= in->chip_hold_ms || o->loop_ms > 0) continue;
                    in->chip_hold_ms = (uint16_t)need[k2];
                    instr_render_chip(in, in->chip_rate ? in->chip_rate : rr0, 1);
                    again = 1;
                }
                if (again) free_penv();
            }
        }
        free_penv();
    }
    free(ktime); ktime = NULL;
    free(relrow); free(relt); relrow = NULL; relt = NULL;
    free(stopped);
    free(klvl); klvl = NULL;
    if (o->loop_ms > 0 && song->tpl > 1) {
        /* a volume that goes on moving row after row (a tremolo or a fade the music's driver writes): the ticks in
         * between slide from one level to the next, so it does not move in steps */
        int tr, row, n = song->tpl - 1;
        for (tr = 0; tr < tracks; tr++) {
            int now = -1, moved = 0, slid = 0;      /* slid: the row before has brought the volume here */
            for (row = 0; row < rows; row++) {
                Cell *c = CELL(row, tr), *q = row + 1 < rows ? CELL(row + 1, tr) : NULL;
                int own = c->note && c->note != NOTE_OFF && c->instr, d, y;
                if (c->note == NOTE_OFF) { now = -1; moved = slid = 0; continue; }
                if (own) { now = c->vol ? c->vol - 1 : song->instr[c->instr].volume; moved = 1; }
                else if (c->vol) { moved = c->vol - 1 != now; now = c->vol - 1; }
                else moved = slid;
                slid = 0;
                if (c->cmd == 0x0D || c->cmd == 0x06) { now -= c->arg * n; if (now < 0) now = 0; continue; }
                if (c->cmd2 == 0x0D) { now -= c->arg2 * n; if (now < 0) now = 0; continue; }
                if (!moved || now < 0 || !q || !q->vol || q->note || own) continue;
                d = q->vol - 1 - now;
                y = ((d < 0 ? -d : d) * 2 + n) / (2 * n);
                if (!y) continue;
                if (y > 15) y = 15;
                if (!c->cmd && !c->arg) { c->cmd = 0x0D; c->arg = (uint8_t)(d < 0 ? y : y << 4); }
                else if (!c->cmd2 && !c->arg2) { c->cmd2 = 0x0D; c->arg2 = (uint8_t)(d < 0 ? y : y << 4); }
                else continue;
                now += d < 0 ? -y * n : y * n;
                if (now < 0) now = 0;
                if (now > 64) now = 64;
                if (near_vol(q->vol - 1, now)) {        /* it is there already */
                    int keep = q->vol - 1 != now && now < 12;
                    if (!keep) { q->vol = 0; slid = 1; }
                }
            }
        }
    }
    /* the player's level is volume * track volume / 64, rounded down: with a track turned down (more so for a voice on
     * one side) a quiet note would lose much of its level or fall silent, so it takes the volume that gives the
     * nearest level */
    if (panned) {
        int tr, row;
        for (tr = 0; tr < tracks; tr++) {
            const int tv = song->track[tr].volume;
            if (tv >= 64) continue;
            for (row = 0; row < rows; row++) {
                Cell *c = CELL(row, tr);
                int note = c->note && c->note != NOTE_OFF && c->instr, v, lv, dv = note ? song->instr[c->instr].volume : -1;
                if (c->note == NOTE_OFF || (!note && !c->vol)) continue;
                v = c->vol ? c->vol - 1 : dv;
                lv = (v * tv + 32) / 64;
                if (v && !lv && note) lv = 1;
                if (lv == v * tv / 64) continue;
                v = (lv * 64 + tv - 1) / tv;
                c->vol = v == dv ? 0 : (uint8_t)(v + 1);
            }
        }
    }
    if (panned && (pan = (int8_t *)malloc((size_t)rows * tracks)) != NULL) {
        int tr, row;
        memset(pan, PAN_NONE, (size_t)rows * tracks);
        for (i = 0; i < (uint32_t)x->npans; i++) {
            const PanEv *pe = &x->pans[i];
            row = row_at(pe->t, s, u);
            if ((tr = chan_track[pe->chan]) >= 0 && row < rows) pan[(size_t)row * tracks + tr] = pe->pan;
        }
        for (tr = 0; tr < tracks; tr++) {          /* only where something sounds */
            int on = 0, now = 0;                   /* a voice is in the middle until its chip is told otherwise */
            for (row = 0; row < rows; row++) {
                const Cell *c = CELL(row, tr);
                int8_t *p = &pan[(size_t)row * tracks + tr];
                if (*p != PAN_NONE) now = *p;
                if (c->note == NOTE_OFF || c->vol == 1) on = 0;
                else if (c->vol || (c->note && c->instr)) on = 1;
                *p = on ? (int8_t)now : PAN_NONE;
            }
        }
    }
    if (o->loop_ms > 0) {        /* before the tracks of different chips are joined */
        uint8_t chip[MAX_TRACKS];
        memset(chip, 0, sizeof chip);
        for (k = 1; k <= MAX_INSTR; k++) if (song->instr[k].type == INST_CHIP) song->instr[k].type = INST_SAMPLE;      /* a render would undo them */
        for (ci = 0; ci < x->nchan; ci++) if (chan_track[ci] >= 0) chip[chan_track[ci]] = (uint8_t)x->info[ci].chip;
        full_scale(song, chip, o->keep_tracks);
    }
    if (!o->keep_tracks && tracks > 1) {          /* fewer tracks: see pack_tracks() */
        int src_out[MAX_TRACKS];
        g_floor_db = o->tail_floor_db < 0 ? o->tail_floor_db : -54.0;
        free_envs();
        tracks = pack_tracks(song, bstart, nblocks, rows, tracks, u, loop_row, src_out, &pan);
        free_envs();
        for (ci = 0; ci < x->nchan; ci++) if (chan_track[ci] >= 0) x->info[ci].track = src_out[chan_track[ci]];
    }
    if (pan) { write_pans(song, bstart, nblocks, rows, tracks, loop_row, pan); free(pan); }
    if (loop_block > 0 && loop_block < 256 && tracks) {   /* back to the loop point (0B) */
        int tr, done = 0, w = block_width(song->blocks[block_of_row(bstart, nblocks, rows - 1)]);
        for (tr = 0; tr < tracks && tr < w && !done; tr++) {      /* inside the last block's tracks */
            Cell *c = CELL(rows - 1, tr);
            if (!c->cmd2 && !c->arg2) { c->cmd2 = 0x0B; c->arg2 = (uint8_t)loop_block; done = 1; }
            else if (!c->cmd && !c->arg) { c->cmd = 0x0B; c->arg = (uint8_t)loop_block; done = 1; }
        }
        if (!done) { Cell *c = CELL(rows - 1, 0); c->cmd2 = 0x0B; c->arg2 = (uint8_t)loop_block; }
    }
#undef CELL
    r->samples = x->nsmp;
    snprintf(r->msg, sizeof(r->msg), "%d tracks, %d instruments (%d PCM samples found), %d rows, %.1f BPM (TPL %d)%s%s%s",
             tracks, r->instruments, x->nsmp, rows, r->bpm, r->tpl,
             r->notes_dropped ? ", some notes dropped" : "",
             r->instr_dropped ? ", >255 instruments: least used dropped" : "",
             "");
    if (x->opna_rhythm) {           /* its six drums are in a ROM inside the chip, not in the VGM */
        size_t n = strlen(r->msg);
        snprintf(r->msg + n, sizeof(r->msg) - n, ".\nYM2608 rhythm is not converted (its ROM is not in the VGM)");
    }
    if (v->missing_chips[0]) {
        size_t n = strlen(r->msg);
        snprintf(r->msg + n, sizeof(r->msg) - n, ".\nNOT converted (unsupported): %s", v->missing_chips);
    }
    report(x, 100);
    ctx_free(x);
    free(x);
    return 1;
}

int vgm_to_song(const VgmFile *v, const V2SOptions *o, Song *song, V2SReport *r)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = to_song_view(w, o, song, r);
    vgm_opl_view_free(w, &opl);
    return ok;
}

/* ------------------------------------------------------------------ */
/* the notes alone, for v2s_compact.c                                   */
/* ------------------------------------------------------------------ */
static int notes_view(const VgmFile *v, const V2SOptions *o, V2SReport *r, V2SNotes *out)
{
    Ctx *x = (Ctx *)calloc(1, sizeof(Ctx));
    uint32_t s, e, ph = 0;
    int i;
    memset(out, 0, sizeof *out);
    if (!x) return 0;
    memset(r, 0, sizeof(*r));
    x->v = v; g_ym2149 = (v->ay_type & 0xF0) != 0; x->info = r->chan; x->opt = o; x->percent = -1;
    range_of(v, o, &s, &e);
    collect(x, v, s, e);
    r->nchan = x->nchan; r->notes = x->nnotes;
    out->start = s; out->end = e;
    out->row = o->row_samples ? o->row_samples : beat_row(x, s, &ph);
    if (!out->row) out->row = fine_row(detect_grid(x), e - s, NULL);
    r->row_samples = out->row;
    out->n = (V2SNote *)calloc((size_t)x->nnotes + 1, sizeof *out->n);
    out->p = (V2SPitch *)calloc((size_t)x->npits + 1, sizeof *out->p);
    if (out->n && out->p) {
        for (i = 0; i < x->nnotes; i++) {
            const Note *q = &x->notes[i];
            V2SNote *n = &out->n[i];
            n->t0 = q->t0; n->t1 = q->t1; n->pitch = q->fp; n->chan = q->chan; n->ins = q->ins; n->vol = q->vol;
            /* the OPL's snare, tom, cymbal and hi-hat have no pitch of their own: always the same note, not silence */
            if (IS_OPL(x->info[q->chan].chip) && x->info[q->chan].ch > 9 && !(n->pitch > -60)) n->pitch = 60;
            if (q->ins >= 0) {
                const ChipPatch *p = &x->pat[q->ins];
                if (p->chip == CHIP_YM3812) n->half = p->u.opl.op[0].mul == 0;
                else if (p->chip == CHIP_YM2612 || p->chip == CHIP_YM2151 || p->chip == CHIP_YM2203 || p->chip == CHIP_YM2610) {
                    int k;
                    for (k = 0; k < 4; k++) if (p->u.fm.op[k].tl < 100 && p->u.fm.op[k].mul == 0) n->half = 1;
                }
            }
        }
        /* a frequency of 0 has no pitch: the note takes the first one it is given later, and without any it is silence */
        for (i = 0; i < x->npits; i++) if (x->pits[i].fp > -60) {
            V2SNote *n = &out->n[x->pits[i].note];
            V2SPitch *p = &out->p[out->np++];
            p->t = x->pits[i].t; p->note = x->pits[i].note; p->pitch = x->pits[i].fp;
            if (!(n->pitch > -60)) n->pitch = p->pitch;
        }
        for (i = 0; i < x->nnotes; i++) if (!(out->n[i].pitch > -60)) { out->n[i].pitch = 0; out->n[i].t1 = out->n[i].t0; }
        out->nn = x->nnotes;
    }
    ctx_free(x);
    free(x);
    if (!out->nn) { v2s_notes_free(out); snprintf(r->msg, sizeof r->msg, "No convertible notes found"); return 0; }
    return 1;
}

int v2s_notes(const VgmFile *v, const V2SOptions *o, V2SReport *r, V2SNotes *out)
{
    VgmFile opl;
    const VgmFile *w = vgm_opl_view(v, &opl);
    int ok = notes_view(w, o, r, out);
    vgm_opl_view_free(w, &opl);
    return ok;
}

void v2s_notes_free(V2SNotes *n)
{
    free(n->n); free(n->p);
    memset(n, 0, sizeof *n);
}
