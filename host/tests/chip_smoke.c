/* M0 smoke test: render A4 on every synth chip, check pitch and level */
#include "../../core/chips/chippatch.h"
#include <stdio.h>
#include <stdlib.h>
#include "../../core/ila_math.h"
#include <string.h>

static void write_wav(const char *fn, const int16_t *s, uint32_t n, uint32_t rate)
{
    FILE *f = fopen(fn, "wb");
    uint8_t h[44] = "RIFF____WAVEfmt ";
    if (!f) return;
    wr_le32(h + 4, 36 + n * 2); wr_le32(h + 16, 16); wr_le16(h + 20, 1); wr_le16(h + 22, 1);
    wr_le32(h + 24, rate); wr_le32(h + 28, rate * 2); wr_le16(h + 32, 2); wr_le16(h + 34, 16);
    memcpy(h + 36, "data", 4); wr_le32(h + 40, n * 2);
    fwrite(h, 1, 44, f); fwrite(s, 2, n, f); fclose(f);
}

int main(int argc, char **argv)
{
    int t, fails = 0;
    uint32_t rate = 44100;
    const char *outdir = argc > 1 ? argv[1] : NULL;
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("chip_smoke start\n");
    for (t = 0; t < CHIP_COUNT; t++) {
        const ChipInfo *ci = chip_info((ChipType)t);
        ChipPatch p;
        uint32_t len = 0, i, a = rate / 4, b = rate / 2, cross = 0, first = 0, last = 0;
        int16_t *s;
        int peak = 0;
        double hz;
        if (ci->family == CHIPFAM_PCM) continue;
        chippatch_default(&p, (ChipType)t);
        printf("%s...", ci->name);
        s = chippatch_render(&p, 69, rate, 600, 300, &len);
        if (!s) { printf("%-10s RENDER FAILED\n", ci->name); fails++; continue; }
        for (i = a; i < b && i + 1 < len; i++) {
            if (abs(s[i]) > peak) peak = abs(s[i]);
            if (s[i] <= 0 && s[i + 1] > 0) { if (!cross) first = i; last = i; cross++; }
        }
        hz = cross > 1 ? (double)(cross - 1) * rate / (last - first) : 0;
        {
            /* FM patches may have harmonics: accept octave multiples */
            double r = hz / 440.0, cents = r > 0 ? 1200 * ila_log2(r) : 9999;
            double a0 = ila_fabs(cents) + 600, oc = a0 - 1200 * ila_floor(a0 / 1200) - 600;
            int ok = peak > 500 && ila_fabs(oc) < 25;
            printf("%-10s len=%6u peak=%5d pitch=%5ld.%ld Hz  %s\n", ci->name, (unsigned)len, peak, (long)hz, (long)(hz * 10) % 10, ok ? "OK" : "FAIL");
            if (!ok) fails++;
        }
        if (outdir) { char fn[256]; snprintf(fn, sizeof fn, "%s/%s.wav", outdir, ci->name); write_wav(fn, s, len, rate); }
        free(s);
    }
    printf(fails ? "%d FAILURES\n" : "ALL OK\n", fails);
    return fails != 0;
}
