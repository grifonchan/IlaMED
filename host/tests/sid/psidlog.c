#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sid/psid.h"
typedef struct { uint64_t cyc; uint8_t sid, reg, val; } W;
static W *ws; static size_t nw, cw;
static void cb(void *ud, uint64_t cyc, int sid, int reg, int val)
{
    (void)ud;
    if (nw == cw) { cw = cw ? cw * 2 : 4096; ws = realloc(ws, cw * sizeof *ws); }
    ws[nw].cyc = cyc; ws[nw].sid = (uint8_t)sid; ws[nw].reg = (uint8_t)reg; ws[nw].val = (uint8_t)val; nw++;
}
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); static uint8_t d[70000]; size_t n = fread(d, 1, sizeof d, f); fclose(f);
    char err[200]; PsidStats st; PsidHeader h;
    int song = atoi(argv[2]); if (!song) song = 0; double secs = atof(argv[3]); double step = atof(argv[4]);
    if (!psid_header(d, n, &h, err, sizeof err)) { printf("ERR %s\n", err); return 1; }
    if (!psid_run(d, (uint32_t)n, song, (uint32_t)(secs + 1), cb, NULL, &st, err, sizeof err)) { printf("ERR %s\n", err); return 1; }
    double total = secs * psid_clock(&h), t; size_t i = 0;
    uint8_t r[2][25]; memset(r, 0, sizeof r);
    FILE *o = fopen(argv[5], "wb");
    for (t = step; t <= total; t += step) {
        while (i < nw && ws[i].cyc < t) { if (ws[i].sid < 2) r[ws[i].sid][ws[i].reg] = ws[i].val; i++; }
        fwrite(r, 1, 50, o);
    }
    fclose(o);
    printf("writes %zu (%.0f/min) calls %u aborted %u bad %u rom %u\n", nw, nw * 60.0 / (secs + 1), st.calls, st.aborted, st.bad_ops, st.rom_calls);
    return 0;
}
