/* A tune in two channels (.ilastream) on Paula, AmigaOS 3: from memory, or read from the disk while it plays; optionally
 * a line of speech (a mono .ilastream, ilarender speech) said again and again on the free channels 3 and 2, and a file
 * loaded again and again meanwhile, as a game loads its levels: the three share the disk (IlsDisk, ils_read.c).
 * ils_fill runs in a vertical blank server; the main program does the disk (ils_disk_poll, ils_dos.c) once a tick.
 * The vertical blank is not always PAL's 50 Hz (an RTG system, FamiOS, a 31 kHz screen mode): each fill is told the
 * real time since the one before, read from the E clock (5 colour clocks per tick, PAL and NTSC alike).
 *   build: m68k-amigaos-gcc -noixemul -m68020 -O2 example_stream.c ils.c ils_read.c ils_dos.c -o example_stream
 *          (or ils_play.o, assembled from ils_play.s, instead of ils.c)
 *   run:   example_stream tune.ilastream [mem] [volume] [speech=voice.ilastream] [load=file]
 *          (Ctrl-C stops it; the tune plays on channels 0 and 1) */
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
static Ils s, v;                                            /* the music; the speech */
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
    s.cck4 = v.cck4 = e * 20;                               /* colour clocks x 4 */
    ils_fill(&s);
    ils_fill(&v);                                           /* (state 0: nothing) */
    frames++;
    (void)data;
    return 0;                                               /* the other servers too */
}

static const char *key(const char *arg, const char *k)      /* "speech=x" -> "x", whatever the case */
{
    while (*k) { if ((*arg | 32) != *k) return 0; arg++; k++; }
    return arg;
}

/* the header and the pieces' table of a file (the whole of it with all = 1): AllocMem'd, *size its bytes */
static UBYTE *head(const char *name, int all, ULONG *size)
{
    ULONG h[ILS_HEAD / 4];
    UBYTE *b = 0;
    BPTR f = Open((STRPTR)name, MODE_OLDFILE);
    if (!f) return 0;
    if (Read(f, h, ILS_HEAD) == ILS_HEAD && !memcmp(h, "ILST", 4)) {
        *size = all ? h[9] + h[10] : (ULONG)ILS_HEAD + 12 * ((UWORD *)h)[16];
        if ((b = (UBYTE *)AllocMem(*size, 0))) {
            Seek(f, 0, OFFSET_BEGINNING);
            if (Read(f, b, (LONG)*size) != (LONG)*size) { FreeMem(b, *size); b = 0; }
        }
    }
    Close(f);
    return b;
}

int main(int argc, char **argv)
{
    UBYTE *file = 0, *slots = 0, *body = 0, *vhead = 0, *vslots = 0, *lbuf = 0;
    ULONG hsize = 0, slot = 0, vsize = 0, vslot = 0, lsize = 0, efreq, lines = 0, loads = 0, lbytes = 0, lticks = 0;
    const char *speech = 0, *load = 0, *k;
    int8_t *rings = 0, *vring = 0;
    int32_t *tab = 0;
    IlsDos *d = 0, *dv = 0, *dl = 0;
    IlsReader r, rv;
    IlsDisk disk;
    IlsLoad ld;
    struct timerequest tr;
    struct EClockVal t0;
    int mem = 0, vol = -1, ntsc, rc = 10, i, pause = 0;
    if (argc < 2) { printf("usage: example_stream tune.ilastream [mem] [volume] [speech=voice.ilastream] [load=file]\n"); return 5; }
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "mem")) mem = 1;
        else if ((k = key(argv[i], "speech="))) speech = k;
        else if ((k = key(argv[i], "load="))) load = k;
        else if (argv[i][0] >= '0' && argv[i][0] <= '9') vol = atoi(argv[i]);
    }
    memset(&tr, 0, sizeof tr);
    memset(&ld, 0, sizeof ld);
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)&tr, 0)) { printf("no timer.device\n"); return 10; }
    TimerBase = tr.tr_node.io_Device;
    efreq = ReadEClock(&last);
    ntsc = efreq > 712000;                                  /* 715909 Hz NTSC, 709379 PAL: Paula's clock, whatever the screen */
    /* in memory: the whole file; from the disk: the header and the pieces' table only */
    if (!(file = head(argv[1], mem, &hsize))) { printf("cannot read %s, or not an .ilastream\n", argv[1]); goto out; }
    slot = *(ULONG *)(file + 44);
    rings = (int8_t *)AllocMem(2 * ILS_RING, MEMF_CHIP | MEMF_CLEAR);
    if (!mem) slots = (UBYTE *)AllocMem(ILS_NSLOT * slot, 0);
    if (speech) {
        if (!(vhead = head(speech, 0, &vsize)) || !(vhead[7] & ILS_F_MONO)) { printf("%s: not a mono .ilastream\n", speech); goto out; }
        vslot = *(ULONG *)(vhead + 44);
        vring = (int8_t *)AllocMem(ILS_RING, MEMF_CHIP | MEMF_CLEAR);   /* mono: one ring */
        vslots = (UBYTE *)AllocMem(ILS_NSLOT * vslot, 0);
        if (!vring || !vslots || !(dv = ils_dos_open(speech))) { printf("no memory, or cannot open %s\n", speech); goto out; }
    }
    if (load) {                                             /* its size, then a buffer as large */
        BPTR f = Open((STRPTR)load, MODE_OLDFILE);
        if (f) { Seek(f, 0, OFFSET_END); lsize = (ULONG)Seek(f, 0, OFFSET_BEGINNING); Close(f); }
        if (!lsize || !(lbuf = (UBYTE *)AllocMem(lsize, 0)) || !(dl = ils_dos_open(load))) { printf("cannot load %s\n", load); goto out; }
    }
    if ((file[7] & ILS_F_4BIT) || (vhead && (vhead[7] & ILS_F_4BIT))) tab = (int32_t *)AllocMem(ILS_TAB_BYTES, 0);
    if (!rings || (!tab && ((file[7] & ILS_F_4BIT) || (vhead && (vhead[7] & ILS_F_4BIT)))) || (!mem && !slots)) { printf("no memory\n"); goto out; }
    if (mem) body = file + *(ULONG *)(file + 36);
    else if (!(d = ils_dos_open(argv[1]))) { printf("cannot open %s for the reads\n", argv[1]); goto out; }
    ils_init(&s, rings, 0, 1, (volatile uint16_t *)0xdff000, tab);
    ils_init(&v, vring, 3, 2, (volatile uint16_t *)0xdff000, tab);  /* centred: channel 3 left, 2 right, the same ring */
    ils_rate(&s, 71051 * 4, ntsc);      /* how far ahead the fill writes: a PAL frame (the vblank server tells it the real time) */
    ils_reader_init(&r, &s, slots, slot, d);
    ils_reader_init(&rv, &v, vslots, vslot, dv);
    ils_disk_init(&disk, d ? &r : 0, dv ? &rv : 0, 16384);
    if (vol >= 0) ils_volume(&s, vol);
    if (!ils_start(&s, file, body)) { printf("not a valid .ilastream\n"); goto out; }
    vbl.is_Node.ln_Type = NT_INTERRUPT;
    vbl.is_Node.ln_Name = (char *)"ils";
    vbl.is_Code = (void (*)())vblank;
    ReadEClock(&last);
    AddIntServer(INTB_VERTB, &vbl);
    printf("playing %s%s%s, Ctrl-C to stop\n", mem ? "from memory" : "from the disk", speech ? ", with speech" : "", load ? ", loading" : "");
    while (!(SetSignal(0, 0) & SIGBREAKF_CTRL_C) && s.state != 3) {
        ils_disk_poll(&disk);
        if (vhead && frames > 100 && (v.state == 0 || (v.state == 3 && ++pause >= 50))) {   /* a line, 1 s after the last */
            Disable();                                      /* the fill must not see it half started */
            ils_rate(&v, 71051 * 4, ntsc);
            ils_start(&v, vhead, 0);
            Enable();
            pause = 0;
            lines++;
        }
        if (lbuf && frames > 150 && ld.state != 1) {        /* the file again, as soon as it has come */
            struct EClockVal now;
            ReadEClock(&now);
            if (loads) { lticks += now.ev_lo - t0.ev_lo; lbytes += ld.got; }
            if (ld.state < 0) printf("load %lu failed after %lu bytes\n", (unsigned long)loads, (unsigned long)ld.got);
            t0 = now;
            ils_load_begin(&disk, &ld, dl, 0, lbuf, lsize);
            loads++;
        }
        Delay(1);
    }
    SetSignal(0, SIGBREAKF_CTRL_C);     /* spent here: libnix's printf would see it and leave without freeing anything */
    RemIntServer(INTB_VERTB, &vbl);
    ils_stop(&s);
    ils_stop(&v);
    while (!ils_load_cancel(&disk, &ld)) { ils_disk_poll(&disk); Delay(1); }   /* the chunk on its way into lbuf */
    printf("%lu frames (vertical blank at %lu Hz), %lu pieces read, %lu fills waited for a piece, %lu reads failed\n",
           (unsigned long)frames, (unsigned long)SysBase->VBlankFrequency, (unsigned long)r.reads, (unsigned long)s.waits, (unsigned long)r.errors);
    if (vhead) printf("speech: %lu lines, %lu pieces read, %lu fills waited, %lu reads failed\n",
                      (unsigned long)lines, (unsigned long)rv.reads, (unsigned long)v.waits, (unsigned long)rv.errors);
    if (lbuf && lticks) printf("loads: %lu of %lu bytes, %lu KB/s beside the streams\n", (unsigned long)(loads - 1), (unsigned long)lsize,
                               (unsigned long)(lbytes / (lticks / (efreq / 1000) + 1) * 1000 / 1024));   /* (no floats) */
    rc = 0;
out:
    if (d) ils_dos_close(d);
    if (dv) ils_dos_close(dv);
    if (dl) ils_dos_close(dl);
    if (lbuf) FreeMem(lbuf, lsize);
    if (vslots) FreeMem(vslots, ILS_NSLOT * vslot);
    if (vring) FreeMem(vring, ILS_RING);
    if (vhead) FreeMem(vhead, vsize);
    if (slots) FreeMem(slots, ILS_NSLOT * slot);
    if (tab) FreeMem(tab, ILS_TAB_BYTES);
    if (rings) FreeMem(rings, 2 * ILS_RING);
    if (file) FreeMem(file, hsize);
    CloseDevice((struct IORequest *)&tr);
    return rc;
}
