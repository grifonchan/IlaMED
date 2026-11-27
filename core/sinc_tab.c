/* IlaMED - windowed-sinc tables for the mixer (see sinc_tab.h).
 * License: GPL-2.0-or-later */
#include "sinc_tab.h"
#include "ila_math.h"
#include <stdlib.h>

#define BETA 7.0
#define PI   3.14159265358979323846

const uint32_t mix_sinc_bound[MIX_SINC_TABLES] = {
    0x10000u, 0x14000u, 0x19999u, 0x20000u, 0x28000u, 0x33333u, 0x40000u   /* 1, 1.25, 1.6, 2, 2.5, 3.2, 4 */
};
int16_t (*mix_sinc)[MIX_SINC_PHASES][MIX_SINC_TAPS];

/* sin(x) for any x: reduce to [-pi, pi], Taylor series */
static double sin_(double x)
{
    double t, s, x2;
    int k;
    x -= 2 * PI * ila_floor(x / (2 * PI) + 0.5);
    x2 = x * x; t = x; s = x;
    for (k = 1; k < 13; k++) { t *= -x2 / ((2 * k) * (2 * k + 1)); s += t; }
    return s;
}

static double sqrt_(double x)
{
    double r = x > 1 ? x : 1;
    int k;
    if (x <= 0) return 0;
    for (k = 0; k < 60; k++) r = 0.5 * (r + x / r);
    return r;
}

static double bessel_i0(double x)
{
    double s = 1, t = 1;
    int k;
    for (k = 1; k < 60; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; if (t < 1e-15 * s) break; }
    return s;
}

int mix_sinc_init(void)
{
    double ib = bessel_i0(BETA), c[MIX_SINC_TAPS];
    int k, ph, j;
    if (mix_sinc) return 1;
    mix_sinc = (int16_t (*)[MIX_SINC_PHASES][MIX_SINC_TAPS])malloc(sizeof(*mix_sinc) * MIX_SINC_TABLES);
    if (!mix_sinc) return 0;
    for (k = 0; k < MIX_SINC_TABLES; k++) {
        /* up to step 1 the cutoff is the sample's own Nyquist frequency: phase 0 is the
         * identity, the original sample values pass unchanged; above, 1/step with a margin */
        double fc = k == 0 ? 1.0 : 0.97 * 65536.0 / mix_sinc_bound[k];
        for (ph = 0; ph < MIX_SINC_PHASES; ph++) {
            double f = (double)ph / MIX_SINC_PHASES, tot = 0;
            int sum = 0, q[MIX_SINC_TAPS];
            for (j = 0; j < MIX_SINC_TAPS; j++) {
                double x = (j - MIX_SINC_HALF) - f, r = x / (MIX_SINC_TAPS / 2);
                double w = bessel_i0(BETA * sqrt_(1 - r * r > 0 ? 1 - r * r : 0)) / ib;
                double s = ila_fabs(x) < 1e-12 ? fc : sin_(PI * fc * x) / (PI * x);
                c[j] = s * w; tot += c[j];
            }
            for (j = 0; j < MIX_SINC_TAPS; j++) {
                double v = c[j] / tot * (1 << MIX_SINC_SHIFT);
                q[j] = (int)(v < 0 ? v - 0.5 : v + 0.5);
                sum += q[j];
            }
            q[MIX_SINC_HALF + (f >= 0.5)] += (1 << MIX_SINC_SHIFT) - sum;   /* exact unity DC gain */
            for (j = 0; j < MIX_SINC_TAPS; j++) mix_sinc[k][ph][j] = (int16_t)q[j];
        }
    }
    return 1;
}
