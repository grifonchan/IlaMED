/*
 * IlaMED - ILST reader (ils.h): keeps the slots of a tune read from the disk full, from the main program. The I/O is the
 * back end's (ils_dos.c on AmigaOS). Born as int/strm.i in the port of Chequered Flag. License: GPL-2.0-or-later
 * IlsDisk: one disk for the music, the speech and the game's own loads, one read at a time (ils.h).
 */
#include "ils.h"

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

void ils_reader_init(IlsReader *r, Ils *s, uint8_t *buf, uint32_t slot, void *io)
{
    uint8_t *b = (uint8_t *)r;
    unsigned i;
    for (i = 0; i < sizeof *r; i++) b[i] = 0;
    r->s = s;
    r->buf = buf;
    r->slot = slot;
    r->io = io;
    r->fck = -1;
}

/* the reply to r's read (got bytes): 0 = it failed */
static int reply(IlsReader *r, long got)
{
    Ils *s = r->s;
    IlsSlot *sl;
    r->busy = 0;
    if (r->pgen != r->gen || r->hdr != s->hdr) return 1;     /* for a tune no longer playing: dropped */
    if (got != (long)r->len) { r->err = 1; r->errors++; return 0; }
    r->reads++;
    sl = &s->slot[r->fslot];
    sl->piece = (uint16_t)r->pck;
    sl->gen = r->gen;
    sl->data = r->buf + (uint32_t)r->fslot * r->slot;
    sl->state = 2;                                          /* (written last) */
    r->fslot = (int16_t)((r->fslot + 1) & (ILS_NSLOT - 1));
    r->fck = (int16_t)(r->pck + 1 < be16(r->hdr + 32) ? r->pck + 1 : (int16_t)be16(r->hdr + 34));
    return 1;
}

/* 1 = r has a piece to read now (r->fck into slot r->fslot); a new tune empties its slots first */
static int wants(IlsReader *r)
{
    Ils *s = r->s;
    if ((s->state != 1 && s->state != 2 && s->state != 4) || s->body || !s->hdr) return 0;     /* nothing to read */
    if (s->gen != r->gen || s->hdr != r->hdr) {             /* a new tune, or the same from its start */
        int i;
        r->gen = s->gen;
        r->hdr = s->hdr;
        for (i = 0; i < ILS_NSLOT; i++) s->slot[i].state = 0;
        r->fslot = 0;
        r->fck = 0;
        r->err = be32(r->hdr + 44) > r->slot;              /* pieces larger than the slots: that tune stays silent */
        if (r->err) r->errors++;
    }
    return !r->err && r->fck >= 0 && !s->slot[r->fslot].state;
}

/* send the read wants() found: 1 = sent */
static int send(IlsReader *r)
{
    Ils *s = r->s;
    IlsSlot *sl = &s->slot[r->fslot];
    const uint8_t *t = r->hdr + ILS_HEAD + 12 * r->fck;
    r->len = be16(t + 8) * (be16(r->hdr + 6) & ILS_F_4BIT ? 9u : 16u) * (be16(r->hdr + 6) & ILS_F_MONO ? 1u : 2u);
    r->pck = r->fck;
    r->pgen = r->gen;
    sl->state = 1;
    if (!ils_io_send(r->io, r->base + be32(r->hdr + 36) + be32(t), r->buf + (uint32_t)r->fslot * r->slot, r->len)) {
        sl->state = 0; r->err = 1; r->errors++; return 0;
    }
    r->busy = 1;
    return 1;
}

void ils_poll(IlsReader *r)
{
    int tries;
    for (tries = 0; tries < 4; tries++) {               /* a few reads a frame, when the replies come at once */
        if (r->busy) {
            long got = ils_io_done(r->io);
            if (got == -1) return;                      /* not yet */
            if (!reply(r, got)) return;
        }
        if (!wants(r) || !send(r)) return;
    }
}

/* ---- the disk shared ------------------------------------------------------------------------------------------------ */
void ils_disk_init(IlsDisk *d, IlsReader *music, IlsReader *speech, uint32_t chunk)
{
    d->rd[0] = music;
    d->rd[1] = speech;
    d->load = 0;
    d->chunk = chunk ? chunk : ILS_PIECE;
    d->loaded = d->chunks = 0;
    d->who = -1;
}

int ils_load_begin(IlsDisk *d, IlsLoad *l, void *io, uint32_t offset, void *dst, uint32_t len)
{
    IlsLoad **q = &d->load;
    l->next = 0;
    l->io = io;
    l->dst = (uint8_t *)dst;
    l->offset = offset;
    l->len = len;
    l->got = l->part = 0;
    if (!len) { l->state = 0; return 1; }
    l->state = 1;
    while (*q) q = &(*q)->next;                         /* last in the queue */
    *q = l;
    return 1;
}

static void dequeue(IlsDisk *d, IlsLoad *l)
{
    IlsLoad **q = &d->load;
    while (*q && *q != l) q = &(*q)->next;
    if (*q) *q = l->next;
    l->next = 0;
}

int ils_load_cancel(IlsDisk *d, IlsLoad *l)
{
    if (l->state == -2) return 0;
    if (l->state != 1) return 1;
    if (d->who == ILS_NREAD && d->load == l) { l->state = -2; return 0; }    /* a chunk is coming into its buffer */
    dequeue(d, l);
    l->state = -1;
    return 1;
}

void ils_disk_poll(IlsDisk *d)
{
    int tries;
    for (tries = 0; tries < 8; tries++) {               /* replies that come at once: the next read at once */
        IlsLoad *l;
        int i, best = -1, ab = 0;
        if (d->who >= 0) {
            if (d->who < ILS_NREAD) {
                IlsReader *r = d->rd[(int)d->who];
                long got = ils_io_done(r->io);
                if (got == -1) return;                  /* not yet */
                d->who = -1;
                reply(r, got);
            } else {
                long got;
                l = d->load;
                got = ils_io_done(l->io);
                if (got == -1) return;
                d->who = -1;
                d->chunks++;
                if (got > 0) { l->got += (uint32_t)got; d->loaded += (uint32_t)got; }
                if (l->state == -2 || got != (long)l->part) { dequeue(d, l); l->state = -1; }
                else if (l->got >= l->len) { dequeue(d, l); l->state = 0; }
            }
        }
        for (i = 0; i < ILS_NREAD; i++) {               /* a stream that has a free slot: the one with fewer pieces ahead */
            IlsReader *r = d->rd[i];
            if (r && wants(r)) {
                int k, a = 0;
                for (k = 0; k < ILS_NSLOT; k++) a += r->s->slot[k].state == 2;
                if (best < 0 || a < ab) { best = i; ab = a; }
            }
        }
        if (best >= 0) {
            if (send(d->rd[best])) d->who = (int8_t)best;
            continue;
        }
        if (!(l = d->load)) return;                     /* nothing to read */
        l->part = l->len - l->got < d->chunk ? l->len - l->got : d->chunk;
        if (!ils_io_send(l->io, l->offset + l->got, l->dst + l->got, l->part)) { dequeue(d, l); l->state = -1; continue; }
        d->who = ILS_NREAD;
    }
}
