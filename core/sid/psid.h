/*
 * IlaMED - C64 SID music files (PSID): the header, and a small C64 that runs the tune's own
 * player (a 6510 with 64 KB of RAM, the CIA 1 timer and the raster counter, no ROMs) and
 * reports every write to the SID chips with its cycle.
 *
 * The header and the environment follow HVSC's DOCUMENTS/SID_file_format.txt.
 * RSID files (which need a whole C64) are recognised but not played.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_PSID_H
#define ILA_PSID_H
#include "../ila_types.h"
#ifdef __cplusplus
extern "C" {
#endif

#define PSID_PAL_CLOCK   985248u
#define PSID_NTSC_CLOCK  1022727u

typedef struct {
    int       rsid;             /* 1 = RSID */
    int       version;          /* 1-4 */
    uint16_t  load, init, play; /* effective addresses (load from the data when the header has 0) */
    int       songs, start;     /* 1..256, 1..songs */
    uint32_t  speed;
    uint16_t  flags;
    char      name[33], author[33], released[33];
    int       ntsc;             /* 1 = NTSC machine (clock field says NTSC only) */
    int       model[3];         /* 6581 or 8580 per SID (8580 only when the header says so) */
    int       nsid;             /* 1-3 */
    uint16_t  sid_addr[3];      /* $D400, then the 2nd and 3rd SID */
    const uint8_t *data;        /* the C64 data, without its load address */
    uint32_t  data_len;
} PsidHeader;

/* 1 when d starts like a PSID or RSID file */
int psid_probe(const uint8_t *d, uint32_t n);
/* reads the header; 0 with a message when it is not a valid file */
int psid_header(const uint8_t *d, uint32_t n, PsidHeader *h, char *err, int errlen);
uint32_t psid_clock(const PsidHeader *h);
/* 1 when song (1..songs) is timed by the CIA 1 timer instead of the vertical blank */
int psid_song_cia(const PsidHeader *h, int song);

/* every write to a SID register (reg 0-0x18): its cycle from the start of init */
typedef void (*PsidWrite)(void *ud, uint64_t cycle, int sid, int reg, int val);

typedef struct {
    uint32_t calls;             /* play calls made */
    uint32_t aborted;           /* calls stopped by the cycle limit (code that does not return) */
    uint32_t bad_ops;           /* stopped on a JAM opcode or a BRK */
    uint32_t rom_calls;         /* JSR/JMP into a ROM area the C64 has (answered with a RTS) */
} PsidStats;

/* Runs song (1..songs, 0 = the start song) for seconds of C64 time. Returns 1, or 0 with a message
 * (an RSID file, init that never returns, no play routine). */
int psid_run(const uint8_t *d, uint32_t n, int song, uint32_t seconds, PsidWrite w, void *ud,
             PsidStats *st, char *err, int errlen);

#ifdef __cplusplus
}
#endif
#endif
