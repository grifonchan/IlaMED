/* IlaMED - VGM parser/writer test.
 * usage: vgm_test file.vgm|vgz ...   (parse, round trip, stats) */
#include "vgm/vgm.h"
#include "vgm/inflate.h"
#include "vgm/vgmplay.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Synthetic VGM: SN76489 A4 for 1 s, AY8910 (2nd chip of a dual pair)
 * E5 for 1 s, loop point at the AY part, GD3. Checks parse, round trip,
 * timing, pitch through the player and looping. */
static double pitch(const int16_t *st, int frames, int rate)
{
    int lo = rate / 2000, hi = rate / 60, lag, i, best = 0;
    double mx = 0, e = 1e-9, r[1000];
    for (i = 0; i < frames; i++) e += (double)st[i * 2] * st[i * 2];
    for (lag = lo; lag <= hi + 1 && lag < 1000; lag++) {
        double s = 0;
        for (i = 0; i + lag < frames; i++) s += (double)st[i * 2] * st[(i + lag) * 2];
        r[lag] = s / e;
        if (lag <= hi && r[lag] > mx) mx = r[lag];
    }
    for (lag = lo + 1; lag <= hi; lag++) if (r[lag] >= 0.9 * mx && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) { best = lag; break; }
    if (!best) return 0;
    { double a = r[best - 1], b = r[best], c = r[best + 1], d = a - 2 * b + c; return rate / (best + (d ? 0.5 * (a - c) / d : 0)); }
}

static int synthetic(void)
{
    IlaBuf b, w;
    VgmFile v;
    VgmPlayer p;
    char err[96];
    int fails = 0, n;
    int16_t *out;
    uint32_t loop_pos, gd3_pos;
    static const char *gd3s[] = { "Synthetic", "", "IlaMED test", "", "None", "", "IlaMED", "", "2026", "", "" };
    buf_init(&b);
    buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
    wr_le32(b.data + 0x08, 0x171);
    wr_le32(b.data + 0x0C, 3579545);                   /* SN76489 */
    wr_le32(b.data + 0x74, 1789773 | 0x40000000);      /* AY8910 x2 */
    wr_le32(b.data + 0x34, 0x100 - 0x34);
    /* SN: tone 0 = 3579545 / (32 * 440) = 254 */
    buf_u8(&b, 0x50); buf_u8(&b, 0x80 | (254 & 15)); buf_u8(&b, 0x50); buf_u8(&b, 254 >> 4);
    buf_u8(&b, 0x50); buf_u8(&b, 0x90);               /* ch0 volume max */
    buf_u8(&b, 0x61); buf_le16(&b, 44100);
    buf_u8(&b, 0x50); buf_u8(&b, 0x9F);               /* ch0 off */
    loop_pos = b.size;
    /* 2nd AY: tone A = 1789773 / (16 * 659.26) = 170 */
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 0); buf_u8(&b, 170);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 1); buf_u8(&b, 0);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 7); buf_u8(&b, 0x3E);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 8); buf_u8(&b, 15);
    buf_u8(&b, 0x62); buf_u8(&b, 0x63);               /* 735 + 882 */
    buf_u8(&b, 0x61); buf_le16(&b, 44100 - 735 - 882);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 8); buf_u8(&b, 0);
    buf_u8(&b, 0x66);
    gd3_pos = b.size;
    buf_put(&b, "Gd3 ", 4); buf_le32(&b, 0x100); buf_le32(&b, 0);
    for (n = 0; n < 11; n++) { const char *c = gd3s[n]; while (*c) buf_le16(&b, (uint16_t)*c++); buf_le16(&b, 0); }
    wr_le32(b.data + gd3_pos + 8, b.size - gd3_pos - 12);
    wr_le32(b.data + 0x04, b.size - 4);
    wr_le32(b.data + 0x14, gd3_pos - 0x14);
    wr_le32(b.data + 0x18, 88200);
    wr_le32(b.data + 0x1C, loop_pos - 0x1C);
    wr_le32(b.data + 0x20, 44100);

    if (!vgm_parse(&v, b.data, b.size, err, sizeof(err))) { printf("synthetic parse FAIL: %s\n", err); return 1; }
    buf_init(&w); vgm_write(&v, &w);
    if (w.size != b.size || memcmp(w.data, b.data, b.size)) { printf("synthetic round trip FAIL\n"); fails++; }
    if (v.total_samples != 88200 || v.loop_samples != 44100 || !v.dual[VC_AY8910]) { printf("synthetic header/timing FAIL\n"); fails++; }
    if (strcmp(v.title, "Synthetic") || strcmp(v.author, "IlaMED")) { printf("synthetic GD3 FAIL\n"); fails++; }
    /* play 1 loop + 1 s: SN 440, AY 659, AY again after the loop */
    out = (int16_t *)malloc(44100 * 3 * 4);
    vgmplay_open(&p, &v, 44100);
    vgmplay_start(&p, 0, 1);
    vgmplay_render(&p, out, 44100 * 3);
    {
        double f1 = pitch(out + 11025 * 2, 22050, 44100), f2 = pitch(out + (44100 + 11025) * 2, 22050, 44100);
        double f3 = pitch(out + (88200 + 11025) * 2, 22050, 44100);
        printf("synthetic: SN %.1f Hz (440), AY#2 %.1f Hz (659.3), after loop %.1f Hz\n", f1, f2, f3);
        if (fabs(f1 - 440) > 3 || fabs(f2 - 659.3) > 5 || fabs(f3 - 659.3) > 5) { printf("synthetic pitch/loop FAIL\n"); fails++; }
    }
    /* editing: drop the SN part, times shift, writer stays valid */
    vgm_delete(&v, 0, 5);
    if (v.total_samples != 44100 || v.loop_ev != 0) { printf("synthetic delete FAIL (%lu, loop %ld)\n", (unsigned long)v.total_samples, (long)v.loop_ev); fails++; }
    w.size = 0; vgm_write(&v, &w);
    { VgmFile v2; if (!vgm_parse(&v2, w.data, w.size, err, sizeof(err)) || v2.total_samples != 44100) { printf("synthetic edited reparse FAIL\n"); fails++; } else vgm_free(&v2); }
    vgmplay_close(&p);
    free(out);
    buf_free(&w); buf_free(&b);
    vgm_free(&v);
    return fails;
}

int main(int argc, char **argv)
{
    int i, fails = 0;
    if (argc == 2 && !strcmp(argv[1], "--synthetic")) {
        fails = synthetic();
        printf(fails ? "vgm synthetic: %d FAILURES\n" : "vgm synthetic: all ok\n", fails);
        return fails != 0;
    }
    for (i = 1; i < argc; i++) {
        uint32_t n, rawn;
        uint8_t *d = ila_load_file(argv[i], &n), *raw;
        VgmFile v;
        IlaBuf b;
        char err[96];
        int c, writes = 0, same;
        const char *base = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        if (!d) { printf("%s: cannot read\n", argv[i]); fails++; continue; }
        if (!vgm_parse(&v, d, n, err, sizeof(err))) { printf("%-40.40s PARSE FAIL: %s\n", base, err); fails++; free(d); continue; }
        raw = ila_is_gzip(d, n) ? ila_gunzip(d, n, &rawn) : (rawn = n, d);
        buf_init(&b);
        vgm_write(&v, &b);
        same = b.size == rawn && !memcmp(b.data, raw, rawn);
        if (!same) {
            uint32_t k = 0;
            while (k < b.size && k < rawn && b.data[k] == raw[k]) k++;
            printf("%-40.40s ROUND TRIP DIFF at %lX (sizes %lu/%lu)\n", base, (unsigned long)k, (unsigned long)b.size, (unsigned long)rawn);
            fails++;
        }
        for (c = 0; c < (int)v.nev; c++) writes += v.ev[c].kind == VE_WRITE;
        printf("%-40.40s v%X %6.1fs loop %s ev %7lu wr %7d unsup %4d |", base, v.version,
               v.total_samples / 44100.0, v.loop_ev >= 0 ? "yes" : "no ", (unsigned long)v.nev, writes, v.unsupported);
        for (c = 0; c < VC_COUNT; c++) if (v.clock[c]) printf(" %s%s", vgm_chip_name((VgmChip)c), v.dual[c] ? "x2" : "");
        printf("%s\n", same ? "" : "  <-- diff");
        if (i == 1) printf("    GD3: \"%s\" / \"%s\" / %s / %s\n", v.title, v.game, v.system, v.author);
        if (raw != d) free(raw);
        buf_free(&b);
        vgm_free(&v);
        free(d);
    }
    printf(fails ? "vgm: %d FAILURES\n" : "vgm: all ok\n", fails);
    return fails != 0;
}
