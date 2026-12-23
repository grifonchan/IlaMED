/*
 * IlaMED - ILST reader (ils.h): keeps the slots of a tune read from the disk full, from the main program. The I/O is the
 * back end's (ils_dos.c on AmigaOS). Born as int/strm.i in the port of Chequered Flag. License: GPL-2.0-or-later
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

void ils_poll(IlsReader *r)
{
    Ils *s = r->s;
    int tries;
    for (tries = 0; tries < 4; tries++) {               /* a few reads a frame, when the replies come at once */
        IlsSlot *sl;
        const uint8_t *t;
        if (r->busy) {
            long got = ils_io_done(r->io);
            if (got == -1) return;                      /* not yet */
            r->busy = 0;
            if (r->pgen == r->gen && r->hdr == s->hdr) {
                if (got != (long)r->len) { r->err = 1; r->errors++; return; }
                r->reads++;
                sl = &s->slot[r->fslot];
                sl->piece = (uint16_t)r->pck;
                sl->gen = r->gen;
                sl->data = r->buf + (uint32_t)r->fslot * r->slot;
                sl->state = 2;                          /* (written last) */
                r->fslot = (int16_t)((r->fslot + 1) & (ILS_NSLOT - 1));
                r->fck = (int16_t)(r->pck + 1 < be16(r->hdr + 32) ? r->pck + 1 : (int16_t)be16(r->hdr + 34));
            }
        }
        if ((s->state != 1 && s->state != 2) || s->body || !s->hdr) return;     /* nothing to read */
        if (s->gen != r->gen || s->hdr != r->hdr) {     /* a new tune, or the same from its start */
            int i;
            r->gen = s->gen;
            r->hdr = s->hdr;
            for (i = 0; i < ILS_NSLOT; i++) s->slot[i].state = 0;
            r->fslot = 0;
            r->fck = 0;
            r->err = be32(r->hdr + 44) > r->slot;      /* pieces larger than the slots: that tune stays silent */
            if (r->err) r->errors++;
        }
        if (r->err || r->fck < 0) return;
        sl = &s->slot[r->fslot];
        if (sl->state) return;                          /* the slots are full */
        t = r->hdr + ILS_HEAD + 12 * r->fck;
        r->len = 2u * be16(t + 8) * (be16(r->hdr + 6) & ILS_F_4BIT ? 9 : 16);
        r->pck = r->fck;
        r->pgen = r->gen;
        sl->state = 1;
        if (!ils_io_send(r->io, r->base + be32(r->hdr + 36) + be32(t), r->buf + (uint32_t)r->fslot * r->slot, r->len)) {
            sl->state = 0; r->err = 1; r->errors++; return;
        }
        r->busy = 1;
    }
}
