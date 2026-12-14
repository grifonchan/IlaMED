/* A song with 23Fy changes the loops inside its file. The log of player/test_paula.c ends with the checksum of the file after
 * the song has played on a real Amiga and after it has been started again: are they what the C player makes here?
 *   gcc -Iplayer host/tests/inv_ticks.c player/ilb.c -o build/inv_ticks; build/inv_ticks song.ilb amiga.log */
#include "ilb.h"
#include <stdio.h>
#include <stdlib.h>
static uint32_t sum(const uint8_t *d, long n) { uint32_t h = (uint32_t)n; while (n--) h = h * 31 + *d++; return h; }
int main(int argc, char **argv)
{
    static Ilb p;
    uint8_t *d; long n, at = -1; FILE *f; char l[80]; unsigned long a, b, want = 0, again = 0; uint32_t first, h = 0; int t, off = 99, changes = 0;
    if (argc < 3 || !(f = fopen(argv[2], "r"))) return 2;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%lu %lu", &a, &b) == 2) { if (a == 50) at = (long)b; if (a == 51) want = b; if (a == 52) again = b; }
    fclose(f);
    if (at < 0 || !(f = fopen(argv[1], "rb"))) return 2;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f); d = malloc((size_t)n);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    first = sum(d, n);
    if (!ilb_open(&p, d, (uint32_t)n) || !ilb_start(&p, 0, 1, 0)) return 2;
    for (t = 0; t <= at + 2; t++) {                                 /* (the 68000 player is a tick ahead) */
        uint32_t k = sum(d, n);
        if (t && k != h) changes++;
        h = k;
        if (t >= at - 2 && k == want && abs(t - (int)at) < abs(off)) off = t - (int)at;
        ilb_tick(&p);
    }
    printf("%ld ticks, the file changed in %d of them: %s", at, changes, off == 99 ? "DIFFERENT" : "the same bytes");
    if (off != 99) printf(" (%+d)", off);
    printf("; started again: %s\n", again == first ? "as it was written" : "NOT as it was written");
    return off == 99 || again != first;
}
