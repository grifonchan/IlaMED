/* IlaMED - lowering the rate of a sample (see resample.h). License: GPL-2.0-or-later */
#include "resample.h"
#include "ila_math.h"
#include <stdlib.h>

#define PI 3.14159265358979323846
#define ZC 16                    /* zero crossings of the sinc on each side */
#define CUT 0.92                 /* cutoff, of half the new rate: the transition ends just above that half */

static double sin_(double x)     /* any x: reduced to [-pi, pi], Taylor series */
{
    double t, s, x2;
    int k;
    x -= 2 * PI * ila_floor(x / (2 * PI) + 0.5);
    x2 = x * x; t = x; s = x;
    for (k = 1; k < 13; k++) { t *= -x2 / ((2 * k) * (2 * k + 1)); s += t; }
    return s;
}

static double window_(double r2) /* Kaiser, beta 7, at r^2 (0 middle .. 1 end): I0(beta sqrt(1 - r2)) / I0(beta) */
{
    double s = 1, t = 1, q = 49.0 * (1 - r2) / 4;
    int k;
    if (r2 >= 1) return 0;
    for (k = 1; k < 40; k++) { t *= q / ((double)k * k); s += t; if (t < 1e-12 * s) break; }
    return s / 168.593908510289;
}

int ila_downsample(const int16_t *in, uint32_t len, uint32_t ls, uint32_t ll, uint64_t step16, int16_t *out, uint32_t nout)
{
    double step = step16 / 65536.0, low = step < 1 ? 1 : step;      /* going up, the old rate sets the filter */
    int half = (int)(ZC * low) + 1, taps = 2 * half, phases, p, k;
    uint32_t j, end = ll ? ls + ll : len;
    int16_t *tab;
    if (ll && (end > len || ls >= end)) { ll = 0; end = len; }
    phases = (step16 & 0xffff) == 0 ? 1 : step < 4 ? 256 : 64;
    tab = (int16_t *)malloc((size_t)phases * taps * sizeof(int16_t));
    if (!tab) return 0;
    for (p = 0; p < phases; p++) {               /* every phase sums to 1 (16384) */
        int16_t *h = tab + (size_t)p * taps;
        double c = CUT / low, sum = 0;
        int isum = 0;
        int pass;
        for (pass = 0; pass < 2; pass++)
            for (k = 0; k < taps; k++) {
                double x = k - (half - 1) - (double)p / phases, a = PI * c * x;
                double v = (!p && k == half - 1 ? 1 : sin_(a) / a) * window_(x * x / ((double)half * half));     /* the middle, x = 0: told by whole numbers (vamos compares a zero wrongly) */
                if (!pass) sum += v;
                else { h[k] = (int16_t)ila_floor(v / sum * 16384 + 0.5); isum += h[k]; }
            }
        h[half - 1] = (int16_t)(h[half - 1] + 16384 - isum);
    }
    for (j = 0; j < nout; j++) {
        uint64_t at = j * step16;
        uint32_t ip = (uint32_t)(at >> 16);
        const int16_t *h = tab + (size_t)(((at & 0xffff) * phases) >> 16) * taps;
        int64_t acc = 0;
        int32_t v;
        if (ip + 1 >= (uint32_t)half && ip + half < end) {
            const int16_t *s = in + (ip + 1 - half);
            for (k = 0; k < taps; k++) acc += (int32_t)s[k] * h[k];
        } else for (k = 0; k < taps; k++) {
            int64_t i = (int64_t)ip + k - (half - 1);
            if (i < 0) continue;
            if (i >= end) { if (!ll) break; i = ls + (i - end) % ll; }
            acc += (int32_t)in[i] * h[k];
        }
        v = (int32_t)((acc + 8192) >> 14);
        out[j] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
    }
    free(tab);
    return 1;
}
