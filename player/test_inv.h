/* for test_asm.c and host/tests/test000.c: two players on the same file. A song with 23Fy changes its samples while it plays,
 * so each player must find the file as it left it: inv_turn() puts its loops in place and keeps the other's. */
static uint32_t inv_be(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint8_t *inv_kept[2];
static int inv_now;
static unsigned long inv_total;

static void inv_copy(uint8_t *file, const uint8_t *tab, uint8_t *keep, int out)
{
    for (; inv_be(tab); tab += 16) {
        int k;
        for (k = 0; k < 2; k++) {
            uint32_t at = inv_be(tab + 12 * k), n = inv_be(tab + 8);
            if (k && !at) break;
            if (out) memcpy(keep, file + at, n); else memcpy(file + at, keep, n);
            keep += n;
        }
    }
}

/* after both have started: the file is as it should be for the two of them */
static int inv_begin(uint8_t *file, int song)
{
    uint32_t at = inv_be(file + inv_be(file + inv_be(file + 8) + 4 * (uint32_t)song) + 28);
    const uint8_t *t;
    inv_total = 0; inv_now = 1;
    if (!at) return 1;
    for (t = file + at; inv_be(t); t += 16) inv_total += inv_be(t + 8) * (inv_be(t + 12) ? 2 : 1);
    inv_kept[0] = (uint8_t *)malloc(inv_total); inv_kept[1] = (uint8_t *)malloc(inv_total);
    if (!inv_kept[0] || !inv_kept[1]) return 0;
    inv_copy(file, file + at, inv_kept[0], 1);
    inv_copy(file, file + at, inv_kept[1], 1);
    return 1;
}

static void inv_turn(uint8_t *file, int song, int who)
{
    const uint8_t *tab = file + inv_be(file + inv_be(file + inv_be(file + 8) + 4 * (uint32_t)song) + 28);
    if (!inv_total || who == inv_now) return;
    inv_copy(file, tab, inv_kept[inv_now], 1);
    inv_copy(file, tab, inv_kept[who], 0);
    inv_now = who;
}

/* 1 when the two players have changed the loops in the same way */
static int inv_same(uint8_t *file, int song)
{
    if (!inv_total) return 1;
    inv_turn(file, song, !inv_now);
    inv_turn(file, song, !inv_now);
    return !memcmp(inv_kept[0], inv_kept[1], inv_total);
}
