/* ILST player tests: a reader back end from memory, with a delay (ils_io_send / ils_io_done for ils_read.c) */
#ifndef ILS_FAKE_H
#define ILS_FAKE_H
#include <string.h>
#include "ils.h"

typedef struct {
    const uint8_t *file;
    int delay, left, busy;              /* polls before a read is done */
    uint32_t off, len;
    void *dst;
} FakeIo;

int ils_io_send(void *io, uint32_t offset, void *dst, uint32_t len)
{
    FakeIo *f = (FakeIo *)io;
    if (f->busy) return 0;
    f->off = offset; f->dst = dst; f->len = len; f->left = f->delay; f->busy = 1;
    return 1;
}

long ils_io_done(void *io)
{
    FakeIo *f = (FakeIo *)io;
    if (!f->busy) return 0;
    if (f->left-- > 0) return -1;
    memcpy(f->dst, f->file + f->off, f->len);
    f->busy = 0;
    return (long)f->len;
}
#endif
