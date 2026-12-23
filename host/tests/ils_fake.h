/* ILST player tests: a reader back end from memory (ils_io_send / ils_io_done for ils_read.c). Either a read is done after
 * `delay` polls, or (rate set) the back end is a simulated disk: a read takes lat_us + its bytes at rate bytes a second,
 * plus seek_us when it does not go on from where the disk's last read ended; the test moves fake_now_us on. */
#ifndef ILS_FAKE_H
#define ILS_FAKE_H
#include <string.h>
#include "ils.h"

typedef struct {
    const uint8_t *file;
    int delay, left, busy;              /* polls before a read is done */
    uint32_t off, len;
    void *dst;
    uint32_t rate, lat_us, seek_us;     /* a simulated disk (rate 0: the delay in polls) */
    uint64_t ready;
} FakeIo;

static uint64_t fake_now_us, fake_free_us;
static const uint8_t *fake_last_file;
static uint32_t fake_last_end;
static uint32_t fake_seeks;

int ils_io_send(void *io, uint32_t offset, void *dst, uint32_t len)
{
    FakeIo *f = (FakeIo *)io;
    if (f->busy) return 0;
    f->off = offset; f->dst = dst; f->len = len; f->left = f->delay; f->busy = 1;
    if (f->rate) {
        uint64_t t = fake_now_us > fake_free_us ? fake_now_us : fake_free_us;
        t += f->lat_us + (uint64_t)len * 1000000u / f->rate;
        if (f->file != fake_last_file || offset != fake_last_end) { t += f->seek_us; fake_seeks++; }
        fake_last_file = f->file; fake_last_end = offset + len;
        f->ready = fake_free_us = t;
    }
    return 1;
}

long ils_io_done(void *io)
{
    FakeIo *f = (FakeIo *)io;
    if (!f->busy) return 0;
    if (f->rate ? fake_now_us < f->ready : f->left-- > 0) return -1;
    memcpy(f->dst, f->file + f->off, f->len);
    f->busy = 0;
    return (long)f->len;
}
#endif
