/* A tune in two channels (.ilastream) on Paula, AmigaOS 3: from memory, or read from the disk while it plays.
 * ils_fill runs in a vertical blank server; the main program reads the pieces (ils_poll, ils_dos.c) once a frame.
 * The vertical blank is not always PAL's 50 Hz (an RTG system, FamiOS, a 31 kHz screen mode): each fill is told the
 * real time since the one before, read from the E clock (5 colour clocks per tick, PAL and NTSC alike).
 *   build: m68k-amigaos-gcc -noixemul -m68020 -O2 example_stream.c ils.c ils_read.c ils_dos.c -o example_stream
 *          (or ils_play.o, assembled from ils_play.s, instead of ils.c)
 *   run:   example_stream tune.ilastream [mem] [volume]   (Ctrl-C stops it; the tune plays on channels 0 and 1) */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <exec/interrupts.h>
#include <hardware/intbits.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ils.h"
#include "ils_dos.h"

extern struct ExecBase *SysBase;
struct Device *TimerBase;
static Ils s;
static struct Interrupt vbl;
static volatile ULONG frames;
static struct EClockVal last;

static LONG vblank(register APTR data __asm("a1"))
{
    struct EClockVal now;
    ULONG e;
    ReadEClock(&now);                                       /* allowed in an interrupt */
    e = now.ev_lo - last.ev_lo;                             /* E clock ticks since the last fill (the wrap is harmless) */
    last = now;
    if (e > 709379 / 4) e = 709379 / 4;                     /* a quarter of a second at most: a stalled system skips, not more */
    ((Ils *)data)->cck4 = e * 20;                           /* colour clocks x 4 */
    ils_fill((Ils *)data);
    frames++;
    return 0;                                               /* the other servers too */
}

int main(int argc, char **argv)
{
    BPTR f;
    ULONG headl[ILS_HEAD / 4];
    UBYTE *head = (UBYTE *)headl, *file = 0, *slots = 0, *body = 0;
    ULONG fsize = 0, hsize, slot;
    int8_t *rings;
    int32_t *tab = 0;
    IlsDos *d = 0;
    IlsReader r;
    struct timerequest tr;
    ULONG efreq;
    int mem = argc > 2 && !strcmp(argv[2], "mem"), ntsc, rc = 10;
    if (argc < 2) { printf("usage: example_stream tune.ilastream [mem] [volume]\n"); return 5; }
    memset(&tr, 0, sizeof tr);
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)&tr, 0)) { printf("no timer.device\n"); return 10; }
    TimerBase = tr.tr_node.io_Device;
    efreq = ReadEClock(&last);
    ntsc = efreq > 712000;                                  /* 715909 Hz NTSC, 709379 PAL: Paula's clock, whatever the screen */
    f = Open((STRPTR)argv[1], MODE_OLDFILE);
    if (!f) { printf("cannot open %s\n", argv[1]); return 10; }
    if (Read(f, head, ILS_HEAD) != ILS_HEAD || memcmp(head, "ILST", 4)) { printf("not an .ilastream file\n"); Close(f); return 10; }
    /* in memory: the whole file; from the disk: the header and the pieces' table only */
    hsize = mem ? *(ULONG *)(head + 36) + *(ULONG *)(head + 40) : (ULONG)ILS_HEAD + 12 * *(UWORD *)(head + 32);
    slot = *(ULONG *)(head + 44);
    file = (UBYTE *)AllocMem(hsize, 0);
    rings = (int8_t *)AllocMem(2 * ILS_RING, MEMF_CHIP | MEMF_CLEAR);
    if (head[7] & ILS_F_4BIT) tab = (int32_t *)AllocMem(ILS_TAB_BYTES, 0);
    if (!mem) slots = (UBYTE *)AllocMem(ILS_NSLOT * slot, 0);
    if (!file || !rings || ((head[7] & ILS_F_4BIT) && !tab) || (!mem && !slots)) { printf("no memory\n"); goto out; }
    Seek(f, 0, OFFSET_BEGINNING);
    fsize = (ULONG)Read(f, file, (LONG)hsize);
    Close(f); f = 0;
    if (fsize != hsize) { printf("short read\n"); goto out; }
    if (mem) body = file + *(ULONG *)(file + 36);
    else if (!(d = ils_dos_open(argv[1]))) { printf("cannot open %s for the reads\n", argv[1]); goto out; }
    ils_init(&s, rings, 0, 1, (volatile uint16_t *)0xdff000, tab);
    ils_rate(&s, 71051 * 4, ntsc);      /* how far ahead the fill writes: a PAL frame (the vblank server tells it the real time) */
    ils_reader_init(&r, &s, slots, slot, d);
    if (argc > 3) ils_volume(&s, atoi(argv[3]));
    if (!ils_start(&s, file, body)) { printf("not a valid .ilastream\n"); goto out; }
    vbl.is_Node.ln_Type = NT_INTERRUPT;
    vbl.is_Node.ln_Name = (char *)"ils";
    vbl.is_Data = &s;
    vbl.is_Code = (void (*)())vblank;
    ReadEClock(&last);
    AddIntServer(INTB_VERTB, &vbl);                         /* the next vblank is more than 1.1 ms away: Paula starts there */
    printf("playing %s, Ctrl-C to stop\n", mem ? "from memory" : "from the disk");
    while (!(SetSignal(0, 0) & SIGBREAKF_CTRL_C) && s.state != 3) {
        if (d) ils_poll(&r);
        Delay(1);
    }
    SetSignal(0, SIGBREAKF_CTRL_C);     /* spent here: libnix's printf would see it and leave without freeing anything */
    RemIntServer(INTB_VERTB, &vbl);
    ils_stop(&s);
    printf("%lu frames (vertical blank at %lu Hz), %lu pieces read, %lu fills waited for a piece, %lu reads failed\n",
           (unsigned long)frames, (unsigned long)SysBase->VBlankFrequency, (unsigned long)r.reads, (unsigned long)s.waits, (unsigned long)r.errors);
    rc = 0;
out:
    if (f) Close(f);
    if (d) ils_dos_close(d);
    if (slots) FreeMem(slots, ILS_NSLOT * slot);
    if (tab) FreeMem(tab, ILS_TAB_BYTES);
    if (rings) FreeMem(rings, 2 * ILS_RING);
    if (file) FreeMem(file, hsize);
    CloseDevice((struct IORequest *)&tr);
    return rc;
}
