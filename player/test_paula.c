/* The Paula drivers on a real Amiga: plays a song of 4 tracks or fewer and writes when each channel reloads its pointer and
 * length (Paula raises the channel's bit in INTREQ) and every change of the filter bit. host/tests/paula_log.py compares
 * the log with what ilarender a500 expects. AmigaOS stays alive; the channels are taken from audio.device.
 *   C driver       m68k-amigaos-gcc -noixemul -m68020 -O2 -Iplayer player/test_paula.c player/ilb.c player/ilb_paula.c player/ilb_cia.c
 *   68020 driver   the same with ilb_play.o (vasm) in place of ilb.c and ilb_paula.c
 *   68000 driver   -DTEST000, with ilb_play000.o and ilb_cia.c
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
static int started;
static ULONG latch = 14188;
static void wait576(void) { struct EClockVal a, b; ReadEClock(&a); do ReadEClock(&b); while (b.ev_lo - a.ev_lo < 576); }
int  ilb_open(Ilb *p, const uint8_t *f, uint32_t n) { return ilb0_init(p, (void *)f, n, 0, ILB0_LOOP, 0); }
int  ilb_start(Ilb *p, int s, int l, uint32_t r) { (void)p; (void)s; (void)l; (void)r; return 1; }
void ilb_tick(Ilb *p) { latch = ilb0_tick(p) & 0xFFFF; }
uint32_t ilb_tick_hz100(const Ilb *p) { (void)p; return 70937900u / latch; }
void ilb_paula_init(void) { }
void ilb_paula_off(void) { *(volatile UWORD *)0xDFF096 = 15; }
void ilb_paula_update(Ilb *p)
{
    if (!started) { ilb0_hwstart(p); started = 1; } else ilb0_hw(p);
    wait576(); ilb0_dmaon(p); wait576(); ilb0_setloop(p);
}
#endif

int main(int argc, char **argv)
{
    static UBYTE all[1] = { 15 };
    struct MsgPort *mp = CreateMsgPort();
    struct IOAudio *io = (struct IOAudio *)CreateIORequest(mp, sizeof *io);
    struct timerequest *tr = (struct timerequest *)CreateIORequest(mp, sizeof *tr);
    struct EClockVal t0, t;
    ULONG hz, n = 0, secs, i;
    LONG size;
    UBYTE *data, led, was;
    BPTR f;
    FILE *o;
    if (argc < 4) { printf("usage: test_paula song.ilb seconds log.txt\n"); return 5; }
    secs = (ULONG)atoi(argv[2]);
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
    if (!ilb_cia_start((Ilb *)player)) { printf("the CIA timer is taken\n"); return 10; }
    hz = ReadEClock(&t0);
    SetTaskPri(FindTask(0), 4);                  /* (over the programs, under the system) */
    do {
        UWORD r = INTREQR & 0x0780;
        ReadEClock(&t); t.ev_lo -= t0.ev_lo;
        if (r) {
            INTREQ = r;
            for (i = 0; i < 4; i++) if ((r & (0x80 << i)) && n < MAXLOG) { lg[2 * n] = i; lg[2 * n + 1] = t.ev_lo; n++; }
        }
        if ((CIAAPRA & 2) != led && n < MAXLOG) { led ^= 2; lg[2 * n] = led ? 8 : 9; lg[2 * n + 1] = t.ev_lo; n++; }     /* 8 off, 9 on */
    } while (t.ev_lo < secs * hz);
    SetTaskPri(FindTask(0), 0);
    ilb_cia_stop();
    ilb_paula_off();
    if (was) CIAAPRA |= 2; else CIAAPRA &= (UBYTE)~2;
    CloseDevice((struct IORequest *)io);
    o = fopen(argv[3], "w");
    fprintf(o, "hz %lu ticks %lu events %lu\n", (unsigned long)hz, (unsigned long)ilb_cia_ticks, (unsigned long)n);
    for (i = 0; i < n; i++) fprintf(o, "%lu %lu\n", (unsigned long)lg[2 * i], (unsigned long)lg[2 * i + 1]);
    fclose(o);
    FreeMem(data, (ULONG)size); FreeMem(lg, MAXLOG * 8);
    CloseDevice((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)io); DeleteIORequest((struct IORequest *)tr); DeleteMsgPort(mp);
    printf("ok, %lu events\n", (unsigned long)n);
    return 0;
}
