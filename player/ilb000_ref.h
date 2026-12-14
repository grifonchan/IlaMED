/* The 68000 player (ilb_play000.s) in C, as a reference: the same results byte for byte (host/tests/test000.c checks
 * it on a 68000), used on the PC to hear what an Amiga 500 plays (ilarender a500). Not a player for a game: the
 * assembler one is. Addresses the "hardware" gets are 32-bit: on a 64-bit PC they are virtual (m0_va / m0_ptr). */
#ifndef ILB000_REF_H
#define ILB000_REF_H
#include <stdint.h>
#include "ilb.h"

#define M0_TRACKS 8

typedef struct M0 {
    Ilb p;                                     /* the sequencer: ilb.c */
    int tracks, etype;
    uint32_t e100, ccacc, elen, epos;
    uint16_t timer, mixper, ringlen, spt, wpos;
    uint8_t chmode[4], chn[4], chvol[4], chx[4], chlist[16], vx[M0_TRACKS], shift, mixmask, dmaon, lent;
    uint16_t lastper[M0_TRACKS], lplen[4], stper[4];
    uint32_t step[M0_TRACKS], lploc[4];
    const int8_t *row[M0_TRACKS];
    int8_t *ring[4], *voltab, *eline;
    int8_t t1[256], t2[256];
    const uint8_t *silent, *file;
    int8_t *chip;
    uint32_t fsize, chipsz, file_va, chip_va;   /* the 32-bit addresses Paula gets for the file and the chip buffer */
    uint8_t hw[512];                           /* the custom chip registers it wrote ($000-$1ff) */
    uint16_t dmalog[8];                        /* the DMACON writes since the caller last cleared ndmalog */
    int ndmalog;
} M0;

/* flags: 1 loop, 2 NTSC, 4 no echo, 8 mixing period = mixper */
int      m0_init(M0 *m, const uint8_t *file, uint32_t size, int song, int flags, int mixper);
void     m0_mem(const M0 *m, uint32_t *chip, uint32_t *other);
void     m0_buffers(M0 *m, int8_t *chip, int8_t *other);
uint16_t m0_tick(M0 *m);                       /* -> the CIA timer latch */
uint32_t m0_hw(M0 *m);
void     m0_dmaon(M0 *m);
void     m0_setloop(M0 *m);
void     m0_lend(M0 *m, int mask);              /* the hardware channels the game takes for its effects */
uint32_t m0_hwstart(M0 *m, const uint32_t *ring_addr);
uint32_t m0_va(const M0 *m, const void *p);           /* the address Paula is given for p */
const uint8_t *m0_ptr(const M0 *m, uint32_t va);      /* and back */
#define DMADELAY_CC (800 * 5)                         /* the timer B one-shots, in colour clocks: channels off to on, */
#define LOOPDELAY_CC (576 * 5)                        /* on to the loop's registers */
#endif
