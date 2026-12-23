/*
 * IlaMED - ILST: a tune as two ready-made channels for Paula, read from memory or from the disk while it plays
 *
 * The tune is already mixed (on the PC, by IlaMED): a left side and a right side at a Paula rate (period 323 PAL, 10981
 * Hz). The Amiga mixes nothing: the player copies the two sides into two rings in chip RAM, which two Paula channels
 * play by themselves. In 4 bits (the "compressed" option) it takes 9 bytes for 16 samples, a little more than half of
 * 8 bits; the player decodes while it copies. The tune is cut in pieces of 16 KB at most: a game with little memory
 * keeps only 4 of them (64 KB) however long the tune, reading the next ones from the disk while it plays (ils_dos.c).
 * Born in the port of Chequered Flag (12-2026): docs/STREAM_DA_MAME.md.
 *
 * File (.ilastream), big-endian, every offset from the file's start:
 *    0 "ILST"
 *    4 u16 version (1; 2 for the mono files)   6 u16 flags: ILS_F_4BIT, ILS_F_MONO
 *    8 u16 Paula period, PAL   10 u16 Paula period, NTSC (the same rate: 323 / 326)
 *   12 u32 samples a side (a multiple of 16)
 *   16 i32 loop start in samples (a multiple of 16), -1 = played once
 *   20 u32 peak of the source (65536 = its full scale): the 8 bits were stretched to it. Paula volume 64 * peak / 65536
 *          gives the source's level against a full-scale 8-bit sample at volume 64
 *   24 i16 x 4 the 4-bit decoders' state (p, v) at the loop start: left, right (0 in 8 bits)
 *   32 u16 pieces              34 i16 the loop's first piece (-1 = none)
 *   36 u32 where the pieces start (a multiple of 4)   40 u32 their bytes   44 u32 bytes of the largest piece (a slot)
 *   48 the pieces' table, 12 bytes each: u32 offset from the pieces' start, u32 first block, u16 blocks, u16 0
 * A block is 16 samples of a side: 16 bytes in 8 bits, 9 in 4 bits. A piece is its blocks of the left side, then the same
 * blocks of the right. The intro's pieces end at the loop's start: the loop goes back to the start of a piece.
 * Mono (ILS_F_MONO, version 2: a player from before this one (0.68 and older) refuses the file instead of playing it as two sides): one
 * side only, a piece is its blocks; any Paula period (speech: ilarender speech, about 8 kHz), pieces of a few KB. The
 * player writes one ring, and both its channels play it (chl == chr: one channel, on one side of the stereo).
 * 4 bits, a block: filter << 4 | step, then 16 signed nibbles, the high one first. p = the last sample, v = the last change
 * (p minus the one before): filter 0 predicts p, 1 p + v, 2 p + (v >> 1) (arithmetic); sample = prediction + nibble x
 * STEP[step], STEP = 1 2 3 4 5 6 8 10 12 14 16 20 24 28 32 40; then v = sample - p, p = sample. The encoder makes sure that
 * every sample stays in -128..127: the player never clamps. Both sides start from p = v = 0.
 *
 * Use (C; the same calls in 68020 assembler: ils_play.s):
 *   static Ils s;                                    in any RAM; the rings (2 x ILS_RING bytes) in chip RAM
 *   ils_init(&s, rings, 0, 1, (volatile uint16_t *)0xdff000, tab);   left on channel 0, right on 1; tab: ILS_TAB_BYTES
 *                                                    of any RAM for the 4-bit files (NULL if there are none)
 *   ils_rate(&s, colour clocks between two ils_fill x 4, ntsc)  PAL vblank: 71051 * 4; NTSC vblank: 59832.5 * 4 = 239330
 *   ils_start(&s, file, body)   file: the header (at least 48 + 12 x pieces bytes); body: the pieces in memory (usually
 *                               file + its offset at 36), or NULL to have them read from the disk into the slots
 *   ils_fill(&s)                at a steady rate (a vblank server, a CIA timer), the first one at least 1.1 ms after
 *                               ils_start: it starts Paula, then keeps both rings full in front of it
 *   ils_volume(&s, 0..64)   ils_stop(&s)
 * s.waits counts the fills that found the next piece not read yet: the tune waits in silence there, it never skips.
 * ils_start leaves Paula's channels off for one whole fill (state 4), the time Paula needs to see them off (1.1 ms), so it
 * can be called at any moment. On a context that plays, call it with the interrupts off (Disable/Enable, or from the fill's
 * own level) and after ils_rate, which says how far ahead to write (a fill server that sets cck4 to the real time changes it).
 *
 * Speech beside the music: a second context on the free channels, with a mono file (one ring of ILS_RING bytes), filled by
 * the same server: ils_init(&v, ring, 3, 2, custom, tab) (centred: channel 3 left, 2 right, the same ring) or (.., 3, 3, ..)
 * (one channel), then ils_start(&v, ...) whenever a line is to be said: it ends by itself (state 3, its channels off).
 *
 * The disk shared by the music, the speech and the game's own loads: IlsDisk (ils_read.c), below.
 */
#ifndef ILS_H
#define ILS_H
#include <stdint.h>

#define ILS_MAGIC     0x494C5354u      /* "ILST" */
#define ILS_F_4BIT    1
#define ILS_F_MONO    2                /* one side (version 2) */
#define ILS_HEAD      48
#define ILS_BLOCK     16               /* samples a block */
#define ILS_PIECE     16384            /* most bytes of a piece (both sides) */
#define ILS_NSLOT     4                /* pieces read from the disk ahead (a power of 2) */
#define ILS_RING      1024             /* bytes of a side's ring in chip RAM (a power of 2, a multiple of 16) */
#define ILS_SLACK     80               /* bytes written in front of Paula besides one fill's */
#define ILS_TAB_BYTES (16 * 256 * 4)   /* the 4-bit decoder's table */

/* a slot, filled by the reader (main program) and emptied by the player (interrupt): state written last when filling */
typedef struct {
    volatile uint8_t state;            /* 0 free, 1 being read, 2 read */
    uint8_t  pad;
    uint16_t piece, gen, pad2;
    const uint8_t *data;
} IlsSlot;                             /* 12 bytes */

typedef struct {
    const uint8_t *hdr, *body;         /* body NULL: the pieces come from the slots */
    volatile uint16_t *custom;         /* $dff000 */
    int8_t  *ring;                     /* left ring, the right one ILS_RING after it */
    int32_t *tab;                      /* 4 bits: for each step 256 longs, the byte's two nibbles x step (high << 16 | low) */
    uint32_t cck4;                     /* colour clocks x 4 between two fills */
    uint32_t rem4;                     /* colour clocks x 4 played and not a whole byte yet */
    uint32_t n, loop, pos;             /* samples a side, loop start (-1), where the next write starts */
    uint32_t cstart, cend;             /* the piece in hand, in samples */
    const uint8_t *cl, *cr;            /* ... its sides, as if the whole tune were there (cl + block * bpb is right) */
    uint32_t waits;                    /* fills that waited for a piece */
    int16_t  lp, lv, rp, rv;           /* the 4-bit decoders */
    uint16_t per, vol;
    uint16_t wpos, lead, zero;         /* next byte of the rings to write, bytes written ahead of Paula, zeros in a row */
    int16_t  ck, cslot, pslot;         /* the piece in hand, the slot of the next one, the slot of the one in hand (-1) */
    uint16_t gen;                      /* a new one at every ils_start: the reader drops what it was reading */
    uint8_t  chl, chr, state, bits4;   /* channels; state 0 quiet, 1 to start at the next fill, 2 plays, 3 played out,
                                          4 started: Paula's channels kept off until the next fill */
    uint16_t ntsc, bpf, mono;          /* bpf: bytes Paula plays between two fills; mono: one ring for both channels */
    IlsSlot  slot[ILS_NSLOT];
} Ils;

/* The reader (ils_read.c): from the main program, once a frame, never from an interrupt. It keeps the slots of the tune
 * that plays full, one read at a time, without waiting: the reads go through a back end, ils_dos.c on AmigaOS
 * (asynchronous DOS packets) or the caller's own (ils_io_send / ils_io_done). The system has to run beside the game. */
typedef struct {
    Ils     *s;
    uint8_t *buf;                      /* ILS_NSLOT slots of `slot` bytes (the header's u32 at 44), any RAM */
    uint32_t slot;
    uint32_t base;                     /* where the .ilastream starts in the file (0, or its place in a pack of files):
                                          set it before ils_start */
    uint32_t len, reads, errors;       /* bytes of the read under way; reads done; reads that failed (that tune is silent) */
    const uint8_t *hdr;
    void    *io;                       /* the back end's */
    uint16_t gen, pgen;                /* the tune it reads for; the one the read under way is for */
    int16_t  fck, pck, fslot;          /* next piece to read (-1 none), the one under way, its slot */
    uint8_t  busy, err;
} IlsReader;

/* The disk shared (ils_read.c): one read at a time for the whole disk, for up to ILS_NREAD readers (the music, the speech)
 * and the game's own loads, from the main program once a frame (ils_disk_poll, in place of every ils_poll). A reader
 * with a free slot goes first (the one with fewer pieces read ahead first); when none needs a piece, the first load in
 * the queue reads its next chunk (at most `chunk` bytes). A reader keeps up to 4 pieces ahead, so the music is never
 * more than one chunk away from its next read; the loads take whatever the streams leave.
 *   IlsDisk d;  ils_disk_init(&d, &music_reader, &speech_reader, 16384);      (either reader may be NULL)
 *   IlsLoad l;  ils_load_begin(&d, &l, io, offset, buffer, bytes);            the game's file: its own io (ils_dos_open) or
 *                                                                            the same as a stream's (one pack of files)
 *   ...once a frame: ils_disk_poll(&d);   l.state: 1 under way, 0 done, -1 failed (l.got bytes arrived)
 *   ils_load_cancel(&d, &l): 1 = out of the queue, the buffer free; 0 = a chunk is still coming into it, poll and ask again */
#define ILS_NREAD     2

typedef struct IlsLoad {
    struct IlsLoad *next;
    void    *io;
    uint8_t *dst;
    uint32_t offset, len, got;         /* got: bytes read so far */
    uint32_t part;                     /* bytes of the chunk under way */
    volatile int8_t state;             /* 1 queued or being read, 0 done, -1 failed or cancelled, -2 being cancelled */
    uint8_t  pad[3];
} IlsLoad;

typedef struct {
    IlsReader *rd[ILS_NREAD];
    IlsLoad  *load;                    /* the queue: the first one is being read */
    uint32_t chunk;                    /* most bytes of a load's read */
    uint32_t loaded, chunks;           /* bytes and reads done for the loads */
    int8_t   who;                      /* the read under way: -1 none, 0.. a reader, ILS_NREAD a load */
    uint8_t  pad[3];
} IlsDisk;

#ifdef __cplusplus
extern "C" {
#endif
void ils_disk_init(IlsDisk *d, IlsReader *music, IlsReader *speech, uint32_t chunk);  /* chunk 0 = ILS_PIECE */
void ils_disk_poll(IlsDisk *d);
int  ils_load_begin(IlsDisk *d, IlsLoad *l, void *io, uint32_t offset, void *dst, uint32_t len);   /* 1 = queued */
int  ils_load_cancel(IlsDisk *d, IlsLoad *l);
void ils_reader_init(IlsReader *r, Ils *s, uint8_t *buf, uint32_t slot, void *io);
void ils_poll(IlsReader *r);
int  ils_io_send(void *io, uint32_t offset, void *dst, uint32_t len);  /* start reading: 1 = sent */
long ils_io_done(void *io);                                            /* -1 not yet, else the bytes read */
void ils_init(Ils *s, int8_t *rings, int chl, int chr, volatile uint16_t *custom, int32_t *tab);
void ils_rate(Ils *s, uint32_t cck4, int ntsc);
int  ils_start(Ils *s, const uint8_t *file, const uint8_t *body);   /* 0: not an ILST file, or 4 bits without a table */
void ils_fill(Ils *s);
void ils_volume(Ils *s, int vol);
void ils_stop(Ils *s);
#ifdef __cplusplus
}
#endif
#endif
