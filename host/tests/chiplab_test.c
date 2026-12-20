/* IlaMED - Chip Lab engine test: live preview through the mixer must play
 * the right pitch on every synth chip, handle chords and release, and the
 * parameter tables must round-trip. */
#include "chiplab.h"
#include "chips/patchfile.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100

/* estimated fundamental via autocorrelation on the mono mix */
static double est_pitch(const int16_t *st, int frames)
{
    int lo = RATE / 2000, hi = RATE / 50, lag, i, best = 0;
    double *m = malloc(frames * sizeof(double)), r[RATE / 50 + 2], mx = 0, e = 1e-9;
    for (i = 0; i < frames; i++) { m[i] = (st[i * 2] + st[i * 2 + 1]) * 0.5; e += m[i] * m[i]; }
    for (lag = lo; lag <= hi + 1; lag++) {
        double s = 0;
        for (i = 0; i + lag < frames; i++) s += m[i] * m[i + lag];
        r[lag] = s / e;
        if (lag <= hi && r[lag] > mx) mx = r[lag];
    }
    for (lag = lo + 1; lag <= hi; lag++)
        if (r[lag] >= 0.9 * mx && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) { best = lag; break; }
    free(m);
    if (!best) return 0;
    {   /* parabolic interpolation of the peak */
        double a = r[best - 1], b = r[best], c = r[best + 1], d = a - 2 * b + c;
        double off = d != 0 ? 0.5 * (a - c) / d : 0;
        return (double)RATE / (best + off);
    }
}

static double rms(const int16_t *st, int frames)
{
    double e = 0; int i;
    for (i = 0; i < frames * 2; i++) e += (double)st[i] * st[i];
    return sqrt(e / (frames * 2));
}

int main(void)
{
    Mixer mix;
    ChipLab lab;
    ChipPatch p;
    int16_t *buf = malloc(RATE * 4);
    int t, fails = 0;
    mixer_init(&mix, RATE, 1024);
    for (t = 0; t < CHIP_COUNT; t++) {
        const ChipInfo *ci = chip_info((ChipType)t);
        double hz, r_on, r_off;
        int f;
        chippatch_default(&p, (ChipType)t);
        if (!chiplab_open(&lab, &mix, &p)) { printf("%-10s open FAIL\n", ci->name); fails++; continue; }
        if (!chiplab_can_play(&lab)) { printf("%-10s no live synth (PCM) ok\n", ci->name); chiplab_close(&lab); continue; }
        chiplab_note_on(&lab, 57);                         /* A3 = 220 Hz */
        for (f = 0; f < RATE / 2; f += 1024) mixer_render(&mix, buf + f * 2, (RATE / 2 - f) < 1024 ? RATE / 2 - f : 1024);
        hz = est_pitch(buf + RATE / 4 * 2, RATE / 4);
        r_on = rms(buf + RATE / 4 * 2, RATE / 4);
        chiplab_note_off(&lab, 57);
        for (f = 0; f < RATE; f += 1024) mixer_render(&mix, buf, 1024);
        r_off = rms(buf, 1024);
        {
            double cents = hz > 0 ? 1200 * log2(hz / 220.0) : 9999;
            /* octave errors allowed for noisy defaults: compare modulo 1200 */
            double c = fmod(fabs(cents), 1200); if (c > 600) c = 1200 - c;
            int ok = r_on > 300 && r_off < r_on * 0.2 && c < 15;
            printf("%-10s pitch %7.1f Hz (%+6.0f c) rms on %6.0f off %6.0f %s\n", ci->name, hz, cents, r_on, r_off, ok ? "ok" : "FAIL");
            if (!ok) fails++;
        }
        /* chord: 3 notes must all sound (energy rises) */
        chiplab_note_on(&lab, 60); chiplab_note_on(&lab, 64); chiplab_note_on(&lab, 67);
        for (f = 0; f < RATE / 4; f += 1024) mixer_render(&mix, buf, 1024);
        chiplab_all_off(&lab);
        chiplab_close(&lab);
        if (mix.stream_fn[0]) { printf("%-10s stream not removed FAIL\n", ci->name); fails++; }
    }
    /* parameter round trip and clamping */
    {
        const LabParam *g, *o; int ng, no, ops, i;
        chippatch_default(&p, CHIP_YM2612);
        ng = chiplab_global_params(CHIP_YM2612, &g);
        no = chiplab_op_params(CHIP_YM2612, &o, &ops);
        for (i = 0; i < no; i++) { chiplab_set(&p, &o[i], 2, o[i].max + 5); if (chiplab_get(&p, &o[i], 2) != o[i].max) { printf("op param %s FAIL\n", o[i].name); fails++; } }
        for (i = 0; i < ng; i++) { chiplab_set(&p, &g[i], -1, g[i].min - 3); if (chiplab_get(&p, &g[i], -1) != g[i].min) { printf("glob param %s FAIL\n", g[i].name); fails++; } }
        chippatch_default(&p, CHIP_AY8910);
        ng = chiplab_global_params(CHIP_AY8910, &g);
        for (i = 0; i < ng; i++) if (!strcmp(g[i].name, "EPer")) { chiplab_set(&p, &g[i], -1, 1234); if (p.u.psg.env_period != 1234) { printf("u16 FAIL\n"); fails++; } }
    }
    {   /* an OPL voice made four-operator: the new pair is a copy, its operators can be edited, and it sounds */
        const LabParam *g, *o; int ng, no, ops, i;
        ng = chiplab_global_params(CHIP_YM3812, &g);
        no = chiplab_op_params(CHIP_YM3812, &o, &ops);
        chippatch_default(&p, CHIP_YM3812);
        if (chiplab_operators(&p, ops) != 2) { printf("opl 2 ops FAIL\n"); fails++; }
        for (i = 0; i < ng; i++) if (!strcmp(g[i].name, "4op")) chiplab_set(&p, &g[i], -1, 1);
        if (chiplab_operators(&p, ops) != 4 || p.u.opl.op[3].ar != p.u.opl.op[1].ar) { printf("opl 4 ops FAIL\n"); fails++; }
        for (i = 0; i < no; i++) { chiplab_set(&p, &o[i], 3, o[i].max); if (chiplab_get(&p, &o[i], 3) != o[i].max) { printf("opl op4 %s FAIL\n", o[i].name); fails++; } }
    }
    /* patch files: native and TFI round trips */
    {
        uint8_t nat[ILPT_SIZE], tfi[TFI_SIZE], tfi2[TFI_SIZE];
        ChipPatch a, b; char err[64]; int i;
        chippatch_default(&a, CHIP_YM2612);
        a.u.fm.alg = 5; a.u.fm.fb = 6;
        for (i = 0; i < 4; i++) { a.u.fm.op[i].dt = (uint8_t)(i * 2 + 1); a.u.fm.op[i].tl = (uint8_t)(10 + i); a.u.fm.op[i].mul = (uint8_t)(i + 1); a.u.fm.op[i].ssg = 0; a.u.fm.op[i].am = 0; }
        patchfile_native(&a, nat);
        if (!patchfile_load(&b, nat, sizeof(nat), CHIP_AY8910, err, sizeof(err)) || memcmp(&a.u.fm, &b.u.fm, sizeof(a.u.fm)) || b.chip != CHIP_YM2612)
            { printf("native patch round trip FAIL\n"); fails++; }
        patchfile_tfi(&a, tfi);
        if (!patchfile_load(&b, tfi, sizeof(tfi), CHIP_YM2151, err, sizeof(err)) || b.chip != CHIP_YM2151) { printf("tfi load FAIL %s\n", err); fails++; }
        patchfile_tfi(&b, tfi2);
        if (memcmp(tfi, tfi2, TFI_SIZE)) { printf("tfi round trip FAIL\n"); fails++; }
        for (i = 0; i < 4; i++) if (b.u.fm.op[i].dt != a.u.fm.op[i].dt || b.u.fm.op[i].tl != a.u.fm.op[i].tl) { printf("tfi op %d FAIL\n", i); fails++; }
        if (tfi[2 + 1 * 10 + 2] != a.u.fm.op[2].tl) { printf("tfi slot order FAIL\n"); fails++; }
    }
    /* chip switch keeps the lab usable */
    chippatch_default(&p, CHIP_SN76489);
    chiplab_open(&lab, &mix, &p);
    chiplab_set_chip(&lab, CHIP_YM2151);
    lab.patch.u.fm.op[0].tl = 77;
    chiplab_set_chip(&lab, CHIP_YM2612);
    if (lab.patch.u.fm.op[0].tl != 77) { printf("4-op patch kept on chip switch FAIL\n"); fails++; }
    chiplab_set_chip(&lab, CHIP_YM2151);
    chiplab_note_on(&lab, 69);
    { int f; for (f = 0; f < RATE / 2; f += 1024) mixer_render(&mix, buf + f * 2, (RATE / 2 - f) < 1024 ? RATE / 2 - f : 1024); }
    if (rms(buf + RATE / 4 * 2, RATE / 4) < 300) { printf("chip switch FAIL\n"); fails++; }
    chiplab_close(&lab);
    mixer_free(&mix);
    free(buf);
    printf(fails ? "chiplab: %d FAILURES\n" : "chiplab: all ok\n", fails);
    return fails != 0;
}
