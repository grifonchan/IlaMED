/* The Paula drivers on a real Amiga: plays a song and writes when each channel reloads its pointer and
 * length (Paula raises the channel's bit in INTREQ) and every change of the filter bit. host/tests/paula_log.py compares
 * the log with what ilarender a500 expects. AmigaOS stays alive; the channels are taken from audio.device.
 * host/tests/paula_build.sh builds it with the three drivers (tp_c, tp_020, tp_000). With the 68000 one (-DTEST000) songs of up to
 * 8 tracks: of each mixed channel it also writes a checksum of every block mixed, and how far the mixer has written when
 * Paula comes back to the start of the ring.
 *   run: test_paula song.ilb seconds log.txt */
#include <exec/types.h>
#include <exec/execbase.h>
#include <devices/audio.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <stdio.h>
#include <stdlib.h>
#include "ilb.h"

#define INTREQR (*(volatile UWORD *)0xDFF01E)
#define INTREQ  (*(volatile UWORD *)0xDFF09C)
#define CIAAPRA (*(volatile UBYTE *)0xBFE001)
#define MAXLOG  400000

struct Device *TimerBase;
extern volatile ULONG ilb_cia_ticks;
static ULONG player[6000];                       /* the C player's structure or the assembler's context */
static ULONG *lg;

#ifdef TEST000
#include "ilb000.h"
ULONG latch = 14188;                             /* ilb_cia.c reads it (-DILB_TIMER=latch) */
static int nosum;                                /* a fourth argument: no checksums, which keep the program from listening (a few ms a tick) */
static void *bufs[2];
static ULONG *cs, ncs;                           /* checksums: channel, value */
#define CTX(off, type) (*(volatile type *)((UBYTE *)player + (off)))
static void wait_e(ULONG n) { struct EClockVal a, b; ReadEClock(&a); do ReadEClock(&b); while (b.ev_lo - a.ev_lo < n); }
static void next_tick(Ilb *p)                    /* C_WPOS...: the context's layout, from the assembler's listing */
{
    ULONG w = CTX(C_WPOS, UWORD), len = CTX(C_RINGLEN, UWORD), c, i, k, n;
    latch = ilb0_tick(p) & 0xFFFF;
    n = CTX(C_SPT, UWORD);
    for (c = 0; c < 4; c++) {
        const BYTE *r = (const BYTE *)CTX(C_RING + 4 * c, ULONG);
        ULONG h = n;
        if (!r || nosum || ncs >= MAXLOG / 4) continue;
        for (i = 0, k = w; i < n; i++) { h = h * 31 + (UBYTE)r[k]; if (++k >= len) k = 0; }
        cs[2 * ncs] = c; cs[2 * ncs + 1] = h; ncs++;
    }
}
int  ilb_open(Ilb *p, const uint8_t *f, uint32_t n)
{
    unsigned long chip, other;
    if (!ilb0_init(p, (void *)f, n, 0, ILB0_LOOP, 0)) return 0;
    ilb0_mem(p, &chip, &other);
    cs = (ULONG *)AllocVec(MAXLOG * 2, MEMF_ANY);
    if (!cs) return 0;
    if (chip) {
        void *a = AllocVec(chip, MEMF_CHIP | MEMF_CLEAR), *b = AllocVec(other, MEMF_ANY | MEMF_CLEAR);
        bufs[0] = a; bufs[1] = b;
        if (!a || !b) return 0;
        ilb0_buffers(p, a, b);
    }
    return 1;
}
int  ilb_start(Ilb *p, int s, int l, uint32_t r) { (void)s; (void)l; (void)r; next_tick(p); return 1; }
void ilb_tick(Ilb *p) { (void)p; }
uint32_t ilb_tick_hz100(const Ilb *p) { (void)p; return 5000; }
void ilb_paula_init(void) { }
void ilb_paula_off(void) { *(volatile UWORD *)0xDFF096 = 15; }
/* as ilb0_install's interrupts: the registers of the tick already made, the starts, then the next tick */
void ilb_paula_update(Ilb *p) { ilb0_hw(p); wait_e(800); ilb0_dmaon(p); wait_e(576); ilb0_setloop(p); next_tick(p); }
static int start(Ilb *p)
{
    ilb0_hwstart(p);
    if (!ilb_cia_start(p)) return 0;
    wait_e(800); ilb0_dmaon(p); wait_e(576); ilb0_setloop(p);
    next_tick(p);
    *(volatile UBYTE *)0xBFD400 = (UBYTE)latch; *(volatile UBYTE *)0xBFD500 = (UBYTE)(latch >> 8);
    return 1;
}
#define WPOS CTX(C_WPOS, UWORD)
#else
#define start ilb_cia_start
#define WPOS 0
#endif

/* 23Fy changes the loops inside the file: host/tests/inv_ticks.c says after which tick the file has this checksum */
static ULONG file_sum(const UBYTE *d, LONG n) { ULONG h = n; while (n--) h = h * 31 + *d++; return h; }

int main(int argc, char **argv)
{
    static UBYTE all[1] = { 15 };
    struct MsgPort *mp = CreateMsgPort();
    struct IOAudio *io = (struct IOAudio *)CreateIORequest(mp, sizeof *io);
    struct timerequest *tr = (struct timerequest *)CreateIORequest(mp, sizeof *tr);
    struct EClockVal t0, t;
    ULONG hz, n = 0, secs, i;
    LONG size;
    ULONG played, again;
    ULONG seen = 0, gap = 0;                     /* the longest time without listening */
    UBYTE *data, led, was;
    BPTR f;
    FILE *o;
    if (argc < 4) { printf("usage: test_paula song.ilb seconds log.txt\n"); return 5; }
    secs = (ULONG)atoi(argv[2]);
#ifdef TEST000
    nosum = argc > 4;
#endif
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)tr, 0)) { printf("no timer\n"); return 10; }
    TimerBase = tr->tr_node.io_Device;
    io->ioa_Request.io_Message.mn_Node.ln_Pri = 127;
    io->ioa_Request.io_Flags = ADIOF_NOWAIT; io->ioa_Request.io_Command = ADCMD_ALLOCATE;
    io->ioa_Data = all; io->ioa_Length = 1;
    if (OpenDevice((STRPTR)AUDIONAME, 0, (struct IORequest *)io, 0)) { printf("the audio channels are in use\n"); return 10; }
    f = Open((STRPTR)argv[1], MODE_OLDFILE);
    if (!f) { printf("cannot open %s\n", argv[1]); return 10; }
    Seek(f, 0, OFFSET_END); size = Seek(f, 0, OFFSET_BEGINNING);
    data = (UBYTE *)AllocMem((ULONG)size, MEMF_CHIP);
    lg = (ULONG *)AllocMem(MAXLOG * 8, MEMF_ANY);
    if (!data || !lg || Read(f, data, size) != size) { printf("no memory\n"); return 10; }
    Close(f);
    CacheClearU();
    if (!ilb_open((Ilb *)player, data, (uint32_t)size) || !ilb_start((Ilb *)player, 0, 1, 0)) { printf("cannot play it\n"); return 10; }
    was = led = CIAAPRA & 2;
    ilb_paula_init();
    INTREQ = 0x0780;
    if (!start((Ilb *)player)) { printf("the CIA timer is taken\n"); return 10; }
    hz = ReadEClock(&t0);
    SetTaskPri(FindTask(0), 4);                  /* (over the programs, under the system) */
    do {
        UWORD r = INTREQR & 0x0780;
        ReadEClock(&t); t.ev_lo -= t0.ev_lo;
        if (t.ev_lo - seen > gap) gap = t.ev_lo - seen;
        seen = t.ev_lo;
        if (r) {
            INTREQ = r;
            ULONG w = WPOS;
            for (i = 0; i < 4; i++) if ((r & (0x80 << i)) && n < MAXLOG) { lg[2 * n] = i | w << 8; lg[2 * n + 1] = t.ev_lo; n++; }
        }
        if ((CIAAPRA & 2) != led && n < MAXLOG) { led ^= 2; lg[2 * n] = led ? 8 : 9; lg[2 * n + 1] = t.ev_lo; n++; }     /* 8 off, 9 on */
    } while (t.ev_lo < secs * hz);
    SetTaskPri(FindTask(0), 0);
    ilb_cia_stop();
    ilb_paula_off();
    CacheClearU();
    played = file_sum(data, size);
    if (was) CIAAPRA |= 2; else CIAAPRA &= (UBYTE)~2;
    CloseDevice((struct IORequest *)io);
#ifdef TEST000
    ilb0_init((Ilb *)player, data, (uint32_t)size, 0, ILB0_LOOP, 0);       /* a new start puts the loops back */
#else
    ilb_start((Ilb *)player, 0, 1, 0);
#endif
    again = file_sum(data, size);
    o = fopen(argv[3], "w");
    fprintf(o, "hz %lu ticks %lu events %lu\n", (unsigned long)hz, (unsigned long)ilb_cia_ticks, (unsigned long)n);
    for (i = 0; i < n; i++) {
        fprintf(o, "%lu %lu\n", (unsigned long)(lg[2 * i] & 255), (unsigned long)lg[2 * i + 1]);
        if (lg[2 * i] >> 8) fprintf(o, "%lu %lu\n", (unsigned long)(lg[2 * i] & 255) + 10, (unsigned long)(lg[2 * i] >> 8));      /* 10 + channel: the mixer's place */
    }
#ifdef TEST000
    for (i = 0; i < ncs; i++) fprintf(o, "%lu %lu\n", (unsigned long)cs[2 * i] + 20, (unsigned long)cs[2 * i + 1]);                /* 20 + channel: a block's checksum */
#endif
    fprintf(o, "50 %lu\n51 %lu\n52 %lu\n", (unsigned long)ilb_cia_ticks, (unsigned long)played, (unsigned long)again);       /* for inv_ticks.c */
    fclose(o);
#ifdef TEST000
    FreeVec(cs); FreeVec(bufs[0]); FreeVec(bufs[1]);
#endif
    FreeMem(data, (ULONG)size); FreeMem(lg, MAXLOG * 8);
    CloseDevice((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)io); DeleteIORequest((struct IORequest *)tr); DeleteMsgPort(mp);
    printf("ok, %lu events, at most %lu E clocks without listening\n", (unsigned long)n, (unsigned long)gap);
    return 0;
}
