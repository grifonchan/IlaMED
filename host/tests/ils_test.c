/* ILST (.ilastream): the writer (core/fmt_stream.c) and the C player (player/ils.c, ils_read.c) on a made-up tune.
 * Paula is simulated: after each fill it plays from the rings what its period lets it, as the hardware would. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fmt_stream.h"
#include "ils.h"
#include "ils_fake.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint16_t custom[0x100];
static int8_t rings[2 * ILS_RING];
static int32_t tab[16 * 256];

/* the made-up tune: chords, a sweep, noise bursts and a full-scale square (the 4 bits' range is pushed to its ends) */
static int16_t *tune(uint32_t frames)
{
    int16_t *t = (int16_t *)malloc(frames * 4);
    uint32_t i, seed = 1;
    for (i = 0; i < frames; i++) {
        double x = i / 44100.0, l, r;
        seed = seed * 1103515245 + 12345;
        l = 0.3 * sin(2 * M_PI * 220 * x) + 0.2 * sin(2 * M_PI * (300 + 200 * x) * x);
        r = 0.3 * sin(2 * M_PI * 330 * x) + 0.2 * sin(2 * M_PI * 1500 * x);
        if (((int)(x * 4)) % 5 == 2) r += ((seed >> 16) % 2000 - 1000) / 2000.0;
        if (((int)(x * 3)) % 7 == 4) l = sin(2 * M_PI * 110 * x) > 0 ? 1 : -1;
        t[2 * i] = (int16_t)(l > 1 ? 32767 : l < -1 ? -32767 : l * 32767);
        t[2 * i + 1] = (int16_t)(r > 1 ? 32767 : r < -1 ? -32767 : r * 32767);
    }
    return t;
}

typedef struct { int8_t *l, *r; uint32_t n, got; } Heard;

/* one fill, then what Paula plays until the next one */
static void step(Ils *s, Heard *h, uint32_t *ppos, uint64_t *cc, int *on)
{
    uint32_t a, b;
    ils_fill(s);
    if (!*on && s->state == 2) { *on = 1; *ppos = 0; *cc = 0; }
    if (!*on) return;
    a = (uint32_t)(*cc / (4u * s->per));
    *cc += s->cck4;
    b = (uint32_t)(*cc / (4u * s->per));
    for (; a < b && h->got < h->n; a++, h->got++) {
        h->l[h->got] = rings[*ppos];
        h->r[h->got] = rings[ILS_RING + *ppos];
        *ppos = (*ppos + 1) & (ILS_RING - 1);
    }
}

/* heard against the tune (intro, then the loop over and over): equal, with silences put in where a piece was late */
static int same(const Heard *h, const int8_t *l, const int8_t *r, uint32_t ns, int32_t loop, uint32_t *gaps)
{
    uint32_t i = 0, j = 0;
    *gaps = 0;
    while (i < h->got) {
        uint32_t k = j < ns ? j : (uint32_t)loop + (j - ns) % (ns - (uint32_t)loop);
        if (loop < 0 && j >= ns) { if (h->l[i] || h->r[i]) return 0; i++; continue; }
        if (h->l[i] == l[k] && h->r[i] == r[k]) { i++; j++; continue; }
        if (!h->l[i] && !h->r[i]) { (*gaps)++; i++; continue; }
        printf("  differs at %u (tune %u): %d %d against %d %d\n", (unsigned)i, (unsigned)k, h->l[i], h->r[i], l[k], r[k]);
        return 0;
    }
    return j > 0;
}

typedef struct { const uint8_t *f; const int8_t *l, *r; uint32_t ns; int32_t loop; } Tune;

/* fills of a tune; at fill `restart` (0 = never) tune b starts (from the disk) while a is being read */
static void play(const Tune *a, int from_disk, int delay, uint32_t fills, int restart, const Tune *b, const char *what)
{
    const uint8_t *f = a->f;
    const int8_t *l = b->l, *r = b->r;
    uint32_t ns = b->ns;
    int32_t loop = b->loop;
    static Ils s;
    static IlsReader rd;
    static uint8_t slots[ILS_NSLOT * ILS_PIECE];
    FakeIo io = { f, delay, 0, 0, 0, 0, 0 };
    Heard h;
    uint32_t i, ppos = 0, gaps;
    uint64_t cc = 0;
    int on = 0;
    h.n = fills * 300; h.got = 0;
    h.l = (int8_t *)malloc(h.n); h.r = (int8_t *)malloc(h.n);
    ils_init(&s, rings, 0, 1, custom, tab);
    ils_rate(&s, 71051 * 4, 0);
    ils_reader_init(&rd, &s, slots, ILS_PIECE, &io);
    io.file = a->f;
    CHECK(ils_start(&s, f, from_disk ? NULL : f + (f[36] << 24 | f[37] << 16 | f[38] << 8 | f[39])), "%s: start", what);
    for (i = 0; i < fills; i++) {
        if (from_disk) ils_poll(&rd);
        if (restart && i == (uint32_t)restart) {                  /* the same tune again from its start: the old slots must not play */
            while (io.busy) ils_poll(&rd);              /* (the fake back end reads one file: a's last read lands first) */
            io.file = b->f;
            ils_start(&s, b->f, NULL);                  /* and a fill comes before the reader sees it */
            on = 0; h.got = 0;
        }
        step(&s, &h, &ppos, &cc, &on);
    }
    CHECK(custom[0xa4 / 2] == ILS_RING / 2 && custom[0xa6 / 2] == STREAM_PER_PAL, "%s: Paula's registers", what);
    CHECK(same(&h, l, r, ns, loop, &gaps), "%s: what Paula played is not the tune", what);
    CHECK(!delay ? s.waits == 0 && gaps == 0 : delay < 40 || s.waits > 0, "%s: %u waits, %u samples of silence", what, (unsigned)s.waits, (unsigned)gaps);
    CHECK(rd.errors == 0, "%s: reads failed", what);
    CHECK(loop >= 0 ? s.state == 2 : s.state == 3 && custom[0x96 / 2] == 3, "%s: state %d at the end", what, s.state);
    printf("%-46s %6u samples heard, %3u fills waited, %u reads\n", what, (unsigned)h.got, (unsigned)s.waits, (unsigned)rd.reads);
    free(h.l); free(h.r);
}

static void save(const char *dir, const char *name, const uint8_t *f, uint32_t n)
{
    char p[512];
    FILE *o;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if ((o = fopen(p, "wb"))) { fwrite(f, 1, n, o); fclose(o); }
}

/* ils_test [dir]: with a folder, the made-up tunes are left there too (for the 68k check, host/tests/ils_asm_check.sh) */
int main(int argc, char **argv)
{
    const uint32_t frames = 44100 * 9;
    int16_t *t = tune(frames);
    int bits;
    for (bits = 4; bits <= 8; bits += 4) {
        uint8_t *f, *f2;
        uint32_t size, size2;
        int8_t *l, *r, *l2, *r2;
        StreamReport rep, rep2;
        Tune a, b;
        char w[80];
        CHECK(stream_make(t, frames, 44100, 44100 * 37 / 10, bits == 4, &f, &size, &rep), "make %d bits", bits);
        if (!stream_decode(f, size, &l, &r, &a.ns)) { printf("FAIL: %d bits: not decoded (a sample out of 8 bits, or the loop's state wrong)\n", bits); return 1; }
        a.f = f; a.l = l; a.r = r; a.loop = (int32_t)rep.loop;
        CHECK(a.loop % 16 == 0 && a.ns % 16 == 0 && a.loop > 0 && rep.pieces > 2, "%d bits: blocks, loop at %d", bits, a.loop);
        if (bits == 4) CHECK(rep.snr_l > 20 && rep.snr_r > 20, "4 bits: %.1f / %.1f dB", rep.snr_l, rep.snr_r);
        {   /* the loop's seam: the end goes on into the start without a jump bigger than the tune's own */
            int big = 0, d;
            uint32_t i;
            for (i = 1; i < a.ns; i++) { d = abs(l[i] - l[i - 1]); if (d > big) big = d; }
            d = abs(l[a.loop] - l[a.ns - 1]);
            CHECK(d <= big, "%d bits: the loop jumps by %d (the tune at most %d)", bits, d, big);
        }
        /* another tune: the same sound from 2 s on, looping elsewhere */
        CHECK(stream_make(t + 2 * 88200, frames - 88200, 44100, 44100, bits == 4, &f2, &size2, &rep2), "make the other tune");
        if (!stream_decode(f2, size2, &l2, &r2, &b.ns)) { printf("FAIL: the other tune not decoded\n"); return 1; }
        b.f = f2; b.l = l2; b.r = r2; b.loop = (int32_t)rep2.loop;
        if (argc > 1) { save(argv[1], bits == 4 ? "a4.ilastream" : "a8.ilastream", f, size); save(argv[1], bits == 4 ? "b4.ilastream" : "b8.ilastream", f2, size2); }
        snprintf(w, sizeof w, "%d bits, from memory", bits);
        play(&a, 0, 0, 1200, 0, &a, w);
        snprintf(w, sizeof w, "%d bits, from the disk at once", bits);
        play(&a, 1, 0, 1200, 0, &a, w);
        snprintf(w, sizeof w, "%d bits, from the disk, slow reads", bits);
        play(&a, 1, 90, 1200, 0, &a, w);
        snprintf(w, sizeof w, "%d bits, started again while reading", bits);
        play(&a, 1, 3, 1200, 150, &a, w);
        snprintf(w, sizeof w, "%d bits, another tune, the slots full", bits);
        play(&a, 1, 3, 1200, 20, &b, w);
        free(l); free(r); free(f); free(l2); free(r2); free(f2);
    }
    {   /* played once: silence after it, and the channels off */
        uint8_t *f;
        uint32_t size;
        int8_t *l, *r;
        StreamReport rep;
        Tune a;
        CHECK(stream_make(t, 44100, 44100, -1, 1, &f, &size, &rep) && stream_decode(f, size, &l, &r, &a.ns), "make, no loop");
        a.f = f; a.l = l; a.r = r; a.loop = -1;
        if (argc > 1) save(argv[1], "once.ilastream", f, size);
        play(&a, 1, 2, 200, 0, &a, "4 bits, no loop");
        free(l); free(r); free(f);
    }
    free(t);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
