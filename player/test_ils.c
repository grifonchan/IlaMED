/* 68k check of ils_play.s: the assembler player against the C one (ils.c) on the same files, fill by fill: rings, Paula's
 * registers and the context must be identical. From memory and from the disk (the reader ils_read.c with a back end
 * that reads from memory, slowly or at once), and another tune started while the slots are full.
 *   host/tests/ils_asm_check.sh       (run on the 68k: vamos or a real Amiga) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ils.h"
#include "ils_fake.h"

extern void a_init(Ils *, int8_t *, int, int, volatile uint16_t *, int32_t *) __asm__("ils_init");
extern void a_rate(Ils *, uint32_t, int) __asm__("ils_rate");
extern int  a_start(Ils *, const uint8_t *, const uint8_t *) __asm__("ils_start");
extern void a_fill(Ils *) __asm__("ils_fill");
extern void a_volume(Ils *, int) __asm__("ils_volume");
extern void a_stop(Ils *) __asm__("ils_stop");

static uint16_t cus[2][0x100];
static int8_t ring[2][2 * ILS_RING];
static int32_t tab[2][16 * 256];
static uint8_t slots[2][ILS_NSLOT * ILS_PIECE];
static Ils s[2];
static IlsReader rd[2];
static FakeIo io[2];

static uint8_t *load(const char *name, uint32_t *n)
{
    FILE *f = fopen(name, "rb");
    uint8_t *d;
    long k;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); k = ftell(f); fseek(f, 0, SEEK_SET);
    d = (uint8_t *)malloc((size_t)k);
    if (d && fread(d, 1, (size_t)k, f) != (size_t)k) { free(d); d = NULL; }
    fclose(f);
    *n = (uint32_t)k;
    return d;
}

static uint32_t body(const uint8_t *f) { return (uint32_t)f[36] << 24 | (uint32_t)f[37] << 16 | (uint32_t)f[38] << 8 | f[39]; }

static int differ(int fill)
{
    const Ils *c = &s[0], *a = &s[1];
    int i;
#define F(x) if (c->x != a->x) { printf("DIFFERENT at fill %d: %s %ld against %ld\n", fill, #x, (long)c->x, (long)a->x); return 1; }
    F(rem4) F(n) F(loop) F(pos) F(cstart) F(cend) F(waits) F(lp) F(lv) F(rp) F(rv) F(per) F(vol) F(wpos) F(lead) F(zero)
    F(ck) F(cslot) F(pslot) F(gen) F(state) F(bits4) F(bpf) F(mono)
    if ((c->cl - c->body) != (a->cl - a->body) && c->body) { printf("DIFFERENT at fill %d: the piece in hand\n", fill); return 1; }
    for (i = 0; i < ILS_NSLOT; i++) if (c->slot[i].state != a->slot[i].state) { printf("DIFFERENT at fill %d: slot %d\n", fill, i); return 1; }
    if (memcmp(ring[0], ring[1], sizeof ring[0])) { printf("DIFFERENT at fill %d: the rings\n", fill); return 1; }
    for (i = 0x96 / 2; i < 0xe0 / 2; i++)
        if ((i < 0xa0 / 2 || (i & 7) >= 2) && cus[0][i] != cus[1][i]) { printf("DIFFERENT at fill %d: register $%03x\n", fill, i * 2); return 1; }
    for (i = 0; i < 4; i++) {           /* the rings' addresses: each its own */
        uint32_t lc0 = (uint32_t)cus[0][0x50 + 8 * i] << 16 | cus[0][0x51 + 8 * i], lc1 = (uint32_t)cus[1][0x50 + 8 * i] << 16 | cus[1][0x51 + 8 * i];
        if ((lc0 ? lc0 - (uint32_t)ring[0] : 0) != (lc1 ? lc1 - (uint32_t)ring[1] : 0)) { printf("DIFFERENT at fill %d: AUD%dLC\n", fill, i); return 1; }
    }
    return 0;
}

/* both players through the same fills; restart: at that fill, b starts */
static int run(const uint8_t *a, const uint8_t *b, int disk, int delay, int fills, int restart, int ntsc, const char *what)
{
    int k, i;
    memset(cus, 0, sizeof cus);
    memset(ring, 0x55, sizeof ring);
    ils_init(&s[0], ring[0], 0, 3, cus[0], tab[0]);
    a_init(&s[1], ring[1], 0, 3, cus[1], tab[1]);
    if (memcmp(tab[0], tab[1], sizeof tab[0])) { printf("DIFFERENT: the 4-bit table\n"); return 1; }
    ils_rate(&s[0], ntsc ? 239330 : 71051 * 4, ntsc);
    a_rate(&s[1], ntsc ? 239330 : 71051 * 4, ntsc);
    for (k = 0; k < 2; k++) {
        io[k].file = a; io[k].delay = delay; io[k].busy = 0;
        ils_reader_init(&rd[k], &s[k], slots[k], ILS_PIECE, &io[k]);
    }
    if (ils_start(&s[0], a, disk ? NULL : a + body(a)) != a_start(&s[1], a, disk ? NULL : a + body(a))) { printf("DIFFERENT: start\n"); return 1; }
    for (i = 0; i < fills; i++) {
        for (k = 0; k < 2 && disk; k++) ils_poll(&rd[k]);
        if (i == restart) {
            for (k = 0; k < 2; k++) { while (io[k].busy) ils_poll(&rd[k]); io[k].file = b; }
            ils_start(&s[0], b, NULL);
            a_start(&s[1], b, NULL);
        }
        if (i % 97 == 50) { ils_volume(&s[0], i % 65); a_volume(&s[1], i % 65); }
        ils_fill(&s[0]);
        a_fill(&s[1]);
        if (differ(i)) { printf("  in: %s\n", what); return 1; }
    }
    ils_stop(&s[0]); a_stop(&s[1]);
    if (differ(fills)) return 1;
    printf("%-40s identical over %d fills (%lu waits)\n", what, fills, (unsigned long)s[0].waits);
    return 0;
}

int main(int argc, char **argv)
{
    static const char *names[7] = { "a4.ilastream", "b4.ilastream", "a8.ilastream", "b8.ilastream", "once.ilastream",
                                    "sp4.ilastream", "sp8.ilastream" };
    uint8_t *f[7];
    uint32_t n;
    int i, bad = 0;
    for (i = 0; i < 7; i++) if (!(f[i] = load(names[i], &n))) { printf("no such file: %s\n", names[i]); return 2; }
    for (i = 0; i < 2; i++) {
        const uint8_t *a = f[2 * i], *b = f[2 * i + 1];
        printf("%d bits\n", i ? 8 : 4);
        bad |= run(a, a, 0, 0, 600, -1, 0, "from memory");
        bad |= run(a, a, 0, 0, 300, -1, 1, "from memory, NTSC");
        bad |= run(a, a, 1, 0, 600, -1, 0, "from the disk at once");
        bad |= run(a, a, 1, 90, 600, -1, 0, "from the disk, slow reads");
        bad |= run(a, a, 1, 3, 400, 150, 0, "started again while reading");
        bad |= run(a, b, 1, 3, 400, 20, 0, "another tune, the slots full");
    }
    bad |= run(f[4], f[4], 1, 2, 200, -1, 0, "played once");
    for (i = 5; i < 7; i++) {                         /* speech: mono, its own period, small pieces, played once */
        printf("speech, %d bits\n", i == 5 ? 4 : 8);
        bad |= run(f[i], f[i], 0, 0, 200, -1, 0, "from memory");
        bad |= run(f[i], f[i], 0, 0, 200, -1, 1, "from memory, NTSC");
        bad |= run(f[i], f[i], 1, 0, 200, -1, 0, "from the disk at once");
        bad |= run(f[i], f[i], 1, 40, 200, -1, 0, "from the disk, slow reads");
        bad |= run(f[i], f[i], 1, 3, 200, 60, 0, "started again while it speaks");
    }
    printf(bad ? "SOME DIFFERENT\n" : "all identical\n");
    return bad;
}
