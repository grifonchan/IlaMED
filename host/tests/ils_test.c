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

/* one fill, then what Paula plays until the next one (from s's rings: a mono file has one, for both channels) */
static void step(Ils *s, Heard *h, uint32_t *ppos, uint64_t *cc, int *on)
{
    const int8_t *L = s->ring, *R = s->ring + (s->mono ? 0 : ILS_RING);
    uint32_t a, b;
    ils_fill(s);
    if (!*on && s->state == 2) { *on = 1; *ppos = 0; *cc = 0; }
    if (!*on) return;
    a = (uint32_t)(*cc / (4u * s->per));
    *cc += s->cck4;
    b = (uint32_t)(*cc / (4u * s->per));
    for (; a < b && h->got < h->n; a++, h->got++) {
        h->l[h->got] = L[*ppos];
        h->r[h->got] = R[*ppos];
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
    return loop < 0 ? j >= ns : j > 0;                  /* played once: all of it */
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
    FakeIo io;
    Heard h;
    uint32_t i, ppos = 0, gaps;
    uint64_t cc = 0;
    int on = 0;
    memset(&io, 0, sizeof io);
    io.file = f; io.delay = delay;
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
    CHECK(custom[0xa4 / 2] == ILS_RING / 2 && custom[0xa6 / 2] == (f[8] << 8 | f[9]) && custom[0xb6 / 2] == (f[8] << 8 | f[9]) &&
          ((uint32_t)custom[0xa0 / 2] << 16 | custom[0xa2 / 2]) == (uint32_t)(uintptr_t)rings &&
          ((uint32_t)custom[0xb0 / 2] << 16 | custom[0xb2 / 2]) == (uint32_t)(uintptr_t)(rings + (s.mono ? 0 : ILS_RING)), "%s: Paula's registers", what);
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

/* made-up speech at 22050 Hz: syllables of a buzz at 110-150 Hz through two formants, hisses between them, pauses */
static int16_t *voice(uint32_t frames)
{
    int16_t *t = (int16_t *)malloc(frames * 2);
    uint32_t i, seed = 7;
    double ph = 0, f1 = 0, f2 = 0, b1 = 0, b2 = 0;
    for (i = 0; i < frames; i++) {
        double x = i / 22050.0, syl = fmod(x * 4.3, 1.0), env = syl < 0.7 ? sin(M_PI * syl / 0.7) : 0, src, y;
        int hiss = ((int)(x * 4.3)) % 3 == 2;
        seed = seed * 1103515245 + 12345;
        ph += (120 + 30 * sin(2 * M_PI * 0.7 * x)) / 22050.0;
        src = hiss ? ((seed >> 16) % 2000 - 1000) / 1000.0 : (ph - floor(ph)) * 2 - 1;
        f1 = 0.85 * f1 + 0.15 * src;                 /* two crude resonances */
        b1 += 0.2 * (f1 - b1);
        f2 = 0.6 * f2 + 0.4 * (src - b1);
        b2 = 0.7 * b2 + 0.3 * f2;
        y = (hiss ? 0.5 * f2 : 1.2 * b1 + 0.6 * b2) * env * (x > 2.2 ? 0 : 1);
        t[i] = (int16_t)(y > 1 ? 32767 : y < -1 ? -32767 : y * 32767);
    }
    return t;
}

/* ---- the music, the speech and the game's loads on one simulated disk ----------------------------------------------- */
typedef struct { const char *name; uint32_t rate, lat_us, seek_us, load; } Disk;

typedef struct {                                     /* one played line of speech, heard */
    Ils *s;
    Heard h;
    uint32_t ppos, w0, started, first;
    uint64_t cc;
    int on, marked;
} Voice;

static void voice_fill(Voice *v, uint32_t frame)
{
    step(v->s, &v->h, &v->ppos, &v->cc, &v->on);
    if (!v->marked && v->s->pos > 0) { v->marked = 1; v->w0 = v->s->waits; v->first = frame - v->started; }
}

/* the music (a), speech lines (sp, one after the other with a pause), two loads and one cancelled; strict: no waits once a
 * stream has started, everything in time. -> the load's bytes a second */
static double mix(const Disk *dk, uint32_t chunk, const Tune *a, int music, const Tune *sp, int speech, int strict, const char *what)
{
    static Ils m, v;
    static IlsReader rm, rv;
    static IlsDisk d;
    static IlsLoad l1, l2, l3, l4;
    static uint8_t dst4[100064];
    static uint8_t slm[ILS_NSLOT * ILS_PIECE], slv[ILS_NSLOT * ILS_PIECE];
    static int8_t ringm[2 * ILS_RING], ringv[2 * ILS_RING];
    static uint16_t cm[0x100], cv[0x100];
    const uint32_t gsize = dk->load, frames = 1500;
    uint8_t *game = (uint8_t *)malloc(gsize), *dst = (uint8_t *)malloc(gsize + 64);
    FakeIo im, iv, ig;
    Voice vm, vv;
    uint32_t i, lines = 0, maxfirst = 0, sumfirst = 0, pause = 0, t0 = 30, t1 = 0, latew = 0, gaps, phase = 0;
    double kbs;
    unsigned k;
    memset(&im, 0, sizeof im); memset(&iv, 0, sizeof iv); memset(&ig, 0, sizeof ig);
    im.file = a->f; iv.file = sp->f; ig.file = game;
    im.rate = iv.rate = ig.rate = dk->rate; im.lat_us = iv.lat_us = ig.lat_us = dk->lat_us; im.seek_us = iv.seek_us = ig.seek_us = dk->seek_us;
    fake_now_us = fake_free_us = 0; fake_last_file = NULL; fake_last_end = 0; fake_seeks = 0;
    for (i = 0; i < gsize; i++) game[i] = (uint8_t)(i * 2654435761u >> 13);
    memset(dst, 0xA5, gsize + 64);
    memset(ringv, 0x55, sizeof ringv);
    ils_init(&m, ringm, 0, 1, cm, tab);
    ils_init(&v, ringv, 3, 2, cv, tab);               /* centred: channel 3 left, 2 right, one ring */
    ils_rate(&m, 71051 * 4, 0); ils_rate(&v, 71051 * 4, 0);
    ils_reader_init(&rm, &m, slm, ILS_PIECE, &im);
    ils_reader_init(&rv, &v, slv, 4096, &iv);
    ils_disk_init(&d, music ? &rm : NULL, speech ? &rv : NULL, chunk);
    memset(&vm, 0, sizeof vm); memset(&vv, 0, sizeof vv);
    vm.s = &m; vm.h.n = frames * 300; vm.h.l = (int8_t *)malloc(vm.h.n); vm.h.r = (int8_t *)malloc(vm.h.n);
    vv.s = &v; vv.h.n = frames * 300; vv.h.l = (int8_t *)malloc(vv.h.n); vv.h.r = (int8_t *)malloc(vv.h.n);
    if (music) ils_start(&m, a->f, NULL);
    for (i = 0; i < frames; i++) {
        fake_now_us = (uint64_t)i * 20000;
        if (i == t0) {
            ils_load_begin(&d, &l1, &ig, 5, dst, gsize / 2 + 1);                  /* not a multiple of the chunk */
            ils_load_begin(&d, &l2, &ig, gsize / 2 + 100, dst + gsize / 2 + 1, gsize / 2 - 164);
        }
        if (i == t0 + 2) ils_load_begin(&d, &l3, &ig, 0, dst + gsize, 64);       /* cancelled at once, or while it reads */
        if (i >= t0 + 2 && l3.state < 0 && l3.state != -1) CHECK(0, "%s: cancel state", what);
        if (i == t0 + 2) { int k; for (k = 0; k < 50 && !ils_load_cancel(&d, &l3); k++) ils_disk_poll(&d); CHECK(l3.state == -1, "%s: not cancelled", what); }
        ils_disk_poll(&d);
        if (!t1 && i > t0 && l1.state <= 0 && l2.state <= 0) t1 = i;
        if (t1 && i == t1 + 5 && i < frames - 300) {       /* a load cancelled while a chunk comes into its buffer */
            memset(dst4, 0xA5, sizeof dst4);
            ils_load_begin(&d, &l4, &ig, 1000, dst4, 100000);
            phase = 1;
        }
        if (phase == 1 && d.who == ILS_NREAD && d.load == &l4) {
            CHECK(!ils_load_cancel(&d, &l4) && l4.state == -2, "%s: cancelled while it reads: not refused", what);
            phase = 2;
        } else if (phase == 2 && ils_load_cancel(&d, &l4)) {
            CHECK(l4.state == -1 && !d.load && l4.got <= d.chunk && !memcmp(dst4, game + 1000, l4.got), "%s: cancelled while it reads", what);
            for (k = l4.got; k < sizeof dst4; k++) if (dst4[k] != 0xA5) { CHECK(0, "%s: the cancelled load wrote on", what); break; }
            phase = 3;
        }
        if (speech) {
            if (i == 60 || (i > 60 && (v.state == 3) && ++pause == 10)) {
                if (lines) {                                  /* the line before: all of it heard */
                    CHECK(same(&vv.h, sp->l, sp->l, sp->ns, -1, &gaps), "%s: speech line %u is not the speech", what, lines);
                    if (vv.s->waits != vv.w0) latew++;
                    if (vv.first > maxfirst) maxfirst = vv.first;
                    sumfirst += vv.first;
                }
                pause = 0;
                ils_rate(&v, 71051 * 4, 0);
                ils_start(&v, sp->f, NULL);
                vv.h.got = 0; vv.on = 0; vv.marked = 0; vv.started = i; vv.cc = 0;
                lines++;
            }
            voice_fill(&vv, i);
        }
        if (music) voice_fill(&vm, i);
    }
    kbs = (l1.got + l2.got) / ((t1 ? t1 : frames) - t0) / 0.02 / 1024;
    CHECK(!strict || (t1 && l1.state == 0 && l2.state == 0 && l1.got == gsize / 2 + 1), "%s: the loads did not end (%d %d)", what, l1.state, l2.state);
    CHECK(l1.state >= 0 && l2.state >= 0 && !memcmp(dst, game + 5, l1.got) && !memcmp(dst + gsize / 2 + 1, game + gsize / 2 + 100, l2.got), "%s: the loaded bytes differ", what);
    for (i = gsize - 163; i < gsize + 64; i++) if (dst[i] != 0xA5) { CHECK(0, "%s: a load wrote past its buffer, or the cancelled one wrote", what); break; }
    CHECK(!phase || phase == 3, "%s: the cancel while reading did not end (%u)", what, phase);
    for (i = ILS_RING; i < 2 * ILS_RING; i++) if (ringv[i] != 0x55) { CHECK(0, "%s: the mono player wrote a right ring", what); break; }
    CHECK(rm.errors == 0 && rv.errors == 0, "%s: reads failed", what);
    if (music) CHECK(same(&vm.h, a->l, a->r, a->ns, a->loop, &gaps), "%s: the music is not the tune", what);
    if (speech) CHECK(cv[0xc6 / 2] == stream_speech_period(0, 0) && cv[0xd6 / 2] == stream_speech_period(0, 0) &&
                      ((uint32_t)cv[0xc0 / 2] << 16 | cv[0xc2 / 2]) == (uint32_t)(uintptr_t)ringv &&
                      ((uint32_t)cv[0xd0 / 2] << 16 | cv[0xd2 / 2]) == (uint32_t)(uintptr_t)ringv && !cv[0xa6 / 2] && !cv[0xb6 / 2], "%s: the speech channels", what);
    if (strict) {
        CHECK(!music || m.waits == vm.w0, "%s: the music waited %u times after it started", what, (unsigned)(m.waits - vm.w0));
        CHECK(!speech || latew == 0, "%s: %u speech lines waited after they started", what, latew);
    }
    printf("%-26s chunk %5u: load %4.0f KB/s%s; music %s %u; speech %s %u lines waited (of %u), start %4.1f / %2u frames; %u seeks%s\n",
           what, (unsigned)chunk, kbs, t1 ? "" : " (not finished)", music ? "waits after start" : "off", music ? (unsigned)(m.waits - vm.w0) : 0,
           speech ? "on:" : "off", latew, lines ? lines - 1 : 0, lines > 1 ? (double)sumfirst / (lines - 1) : 0.0, maxfirst, (unsigned)fake_seeks,
           phase == 3 ? "; a load cancelled while reading" : "");
    free(game); free(dst); free(vm.h.l); free(vm.h.r); free(vv.h.l); free(vv.h.r);
    return kbs;
}

static void mixes(void)
{
    static const Disk disks[3] = {
        { "hard disk 400 KB/s", 400 * 1024, 2000, 12000, 720000 },     /* about Chequered Flag's IDE: 16 KB in 2-3 frames */
        { "slow disk 100 KB/s", 100 * 1024, 3000, 20000, 400000 },
        { "floppy-like 20 KB/s", 20 * 1024, 0, 120000, 60000 },
    };
    static const uint32_t chunks[3] = { 4096, 16384, 65536 };
    const uint32_t frames = 44100 * 9;
    int16_t *t = tune(frames), *x = voice(22050 * 5 / 2);
    uint8_t *f[2], *fs;
    uint32_t size, ssize;
    int8_t *l, *r, *sl, *l8, *r8;
    StreamReport rep, srep;
    Tune a, a8, sp;
    int k, c;
    CHECK(stream_make(t, frames, 44100, 44100 * 37 / 10, 1, &f[0], &size, &rep) && stream_decode(f[0], size, &l, &r, &a.ns), "make the music");
    a.f = f[0]; a.l = l; a.r = r; a.loop = (int32_t)rep.loop;
    CHECK(stream_make(t, frames, 44100, 44100 * 37 / 10, 0, &f[1], &size, &rep) && stream_decode(f[1], size, &l8, &r8, &a8.ns), "make the music, 8 bits");
    a8.f = f[1]; a8.l = l8; a8.r = r8; a8.loop = (int32_t)rep.loop;
    CHECK(stream_make_mono(x, 22050 * 5 / 2, 22050, 0, 0, 1, &fs, &ssize, &srep) && stream_decode_mono(fs, ssize, &sl, &sp.ns), "make the speech");
    sp.f = fs; sp.l = sl; sp.r = sl; sp.loop = -1;
    printf("music 4 bits %.0f bytes/s, 8 bits %.0f; speech 4 bits at %u Hz %.0f bytes/s (pieces of %u bytes, %.2f s)\n",
           3546895.0 / STREAM_PER_PAL * 2 * 9 / 16, 3546895.0 / STREAM_PER_PAL * 2, (unsigned)(3546895.0 / stream_speech_period(0, 0) + 0.5),
           3546895.0 / stream_speech_period(0, 0) * 9 / 16, (unsigned)srep.slot, srep.slot / 9 * 16 / (3546895.0 / stream_speech_period(0, 0)));
    for (k = 0; k < 3; k++) {
        mix(&disks[k], 16384, &a, 0, &sp, 0, 0, disks[k].name);
        mix(&disks[k], 16384, &a, 1, &sp, 0, k == 0, disks[k].name);
        for (c = 0; c < 3; c++) mix(&disks[k], chunks[c], &a, 1, &sp, 1, k == 0, disks[k].name);
        mix(&disks[k], 16384, &a8, 1, &sp, 1, 0, k ? disks[k].name : "hard disk, music 8 bits");
    }
    free(t); free(x); free(f[0]); free(f[1]); free(fs); free(l); free(r); free(l8); free(r8); free(sl);
}

/* speech alone: the writer (mono, its rate, small pieces) and the player from memory and the disk */
static void speech(const char *dir)
{
    int16_t *x = voice(22050 * 5 / 2);
    int bits;
    for (bits = 4; bits <= 8; bits += 4) {
        uint8_t *f;
        uint32_t size, ns, per = stream_speech_period(0, 0);
        int8_t *m, *l2, *r2;
        StreamReport rep;
        Tune a;
        char w[80];
        CHECK(stream_make_mono(x, 22050 * 5 / 2, 22050, 0, 0, bits == 4, &f, &size, &rep), "speech %d bits: make", bits);
        if (!stream_decode_mono(f, size, &m, &ns)) { printf("FAIL: speech %d bits not decoded\n", bits); fails++; free(f); continue; }
        CHECK(!stream_decode(f, size, &l2, &r2, &ns), "speech: the stereo decoder must refuse a mono file");
        CHECK(f[5] == 2 && (f[7] & ILS_F_MONO) && (uint32_t)(f[8] << 8 | f[9]) == per && (uint32_t)(f[10] << 8 | f[11]) == stream_speech_period(0, 1) &&
              rep.slot <= STREAM_SPEECH_PIECE && rep.pieces > 2, "speech %d bits: header (period %u, slot %u)", bits, (unsigned)per, (unsigned)rep.slot);
        CHECK(ns / (3546895.0 / per) > 2.4 && ns / (3546895.0 / per) < 2.6, "speech %d bits: %u samples", bits, (unsigned)ns);
        if (bits == 4) CHECK(rep.snr_l > 20, "speech 4 bits: %.1f dB", rep.snr_l);
        a.f = f; a.l = m; a.r = m; a.ns = ns; a.loop = -1;
        if (dir) save(dir, bits == 4 ? "sp4.ilastream" : "sp8.ilastream", f, size);
        snprintf(w, sizeof w, "speech %d bits, from memory", bits);
        play(&a, 0, 0, 200, 0, &a, w);
        snprintf(w, sizeof w, "speech %d bits, from the disk, slow reads", bits);
        play(&a, 1, 30, 200, 0, &a, w);
        free(m); free(f);
    }
    free(x);
}

/* ils_test [dir]: with a folder, the made-up tunes are left there too (for the 68k check, host/tests/ils_asm_check.sh) */
int main(int argc, char **argv)
{
    const uint32_t frames = 44100 * 9;
    int16_t *t;
    int bits;
    if (argc > 1 && !strcmp(argv[1], "-mix")) {      /* the music, the speech and the game's loads on one disk */
        mixes();
        printf(fails ? "%d FAILED\n" : "all passed\n", fails);
        return fails != 0;
    }
    t = tune(frames);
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
    speech(argc > 1 ? argv[1] : NULL);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
