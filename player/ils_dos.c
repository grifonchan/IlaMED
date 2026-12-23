/*
 * IlaMED - ILST reader's back end on AmigaOS (ils.h): asynchronous reads with DOS packets. One packet at a time, sent to
 * the file system and not waited for (SendPkt); ils_io_done looks for the reply with GetMsg. A seek only when the next
 * piece is not the one after the last (the tune's start, the loop). The file handle is ours alone: nothing else may read
 * it (Read() would not know where the packets left it). From int/strm.i of the Chequered Flag port. License: GPL-2.0-or-later
 *   IlsDos *d = ils_dos_open("music.ilastream");   ils_reader_init(&r, &s, slots, slot_bytes, d);
 *   ...once a frame: ils_poll(&r);  ...at the end, the sound stopped: ils_dos_close(d);
 * The system must run beside the game while it reads: not in Forbid/Disable, the disk's interrupts (level 2: IDE, CIA-A;
 * level 6 for some controllers) the system's, and a game task priority that leaves the file system its time.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "ils.h"
#include "ils_dos.h"

struct IlsDos {
    BPTR fh;
    struct DosPacket *pkt;
    struct MsgPort *port;
    ULONG pos;                          /* where the file system has the file now (-1 = not known) */
    ULONG want, len;
    APTR dst;
    UBYTE busy;                         /* 0 none, 1 seek under way, 2 read under way */
};

IlsDos *ils_dos_open(const char *name)
{
    IlsDos *d = (IlsDos *)AllocMem(sizeof(IlsDos), MEMF_PUBLIC | MEMF_CLEAR);
    if (!d) return 0;
    d->fh = Open((STRPTR)name, MODE_OLDFILE);
    d->pkt = (struct DosPacket *)AllocDosObject(DOS_STDPKT, NULL);
    d->port = CreateMsgPort();
    d->pos = 0;
    if (!d->fh || !d->pkt || !d->port) { ils_dos_close(d); return 0; }
    return d;
}

void ils_dos_close(IlsDos *d)
{
    if (!d) return;
    if (d->busy) { WaitPort(d->port); GetMsg(d->port); }      /* the packet sent first */
    if (d->port) DeleteMsgPort(d->port);
    if (d->pkt) FreeDosObject(DOS_STDPKT, d->pkt);
    if (d->fh) Close(d->fh);
    FreeMem(d, sizeof(IlsDos));
}

static void send(IlsDos *d, LONG action, LONG a2, LONG a3)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(d->fh);
    d->pkt->dp_Type = action;
    d->pkt->dp_Arg1 = fh->fh_Arg1;
    d->pkt->dp_Arg2 = a2;
    d->pkt->dp_Arg3 = a3;
    SendPkt(d->pkt, fh->fh_Type, d->port);
}

int ils_io_send(void *io, uint32_t offset, void *dst, uint32_t len)
{
    IlsDos *d = (IlsDos *)io;
    if (d->busy) return 0;
    d->want = offset; d->dst = dst; d->len = len;
    if (d->pos != offset) { d->busy = 1; send(d, ACTION_SEEK, (LONG)offset, OFFSET_BEGINNING); }
    else { d->busy = 2; send(d, ACTION_READ, (LONG)dst, (LONG)len); }
    return 1;
}

long ils_io_done(void *io)
{
    IlsDos *d = (IlsDos *)io;
    LONG res;
    if (!d->busy || !GetMsg(d->port)) return d->busy ? -1 : 0;
    res = d->pkt->dp_Res1;
    if (d->busy == 1) {
        if (res == -1) { d->busy = 0; d->pos = (ULONG)-1; return 0; }  /* the seek failed */
        d->pos = d->want;
        d->busy = 2;
        send(d, ACTION_READ, (LONG)d->dst, (LONG)d->len);
        return -1;
    }
    d->busy = 0;
    if (res < 0) { d->pos = (ULONG)-1; return 0; }
    d->pos += (ULONG)res;
    return res;
}
