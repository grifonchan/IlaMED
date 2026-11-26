/*
 * IlaMED - small math helpers that avoid libm.
 *
 * On 68040/68060 the 68881 transcendental instructions (FLOGN, FETOX,
 * FINT...) are unimplemented and trap to 68040/060.library. libm881 uses
 * them, so we implement exp2/log2 with plain add/mul/div only.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_MATH_H
#define ILA_MATH_H

static inline double ila_floor(double x)
{
    long i = (long)x;               /* truncation via fmove.l (native) */
    double d = (double)i;
    return (d > x) ? d - 1.0 : d;
}

static inline double ila_fabs(double x) { return x < 0 ? -x : x; }

/* 2^x, |rel err| < 1e-9 on normal ranges */
static inline double ila_exp2(double x)
{
    double fi = ila_floor(x), f = x - fi, r, p;
    long i = (long)fi;
    /* 2^f for f in [0,1): 2^f = e^(f ln2), Taylor to 12 terms */
    double y = f * 0.69314718055994530942;
    double term = 1.0;
    int k;
    r = 1.0;
    for (k = 1; k < 14; k++) { term *= y / k; r += term; }
    p = 1.0;
    if (i > 0) while (i--) p *= 2.0;
    else while (i++ < 0) p *= 0.5;
    return r * p;
}

/* log2(x) for x > 0 */
static inline double ila_log2(double x)
{
    double e = 0, z, z2, s, term;
    int k;
    if (x <= 0) return -1e30;
    while (x >= 2.0) { x *= 0.5; e += 1.0; }
    while (x < 1.0) { x *= 2.0; e -= 1.0; }
    /* ln(x) = 2 atanh((x-1)/(x+1)), x in [1,2) -> z in [0,1/3) */
    z = (x - 1.0) / (x + 1.0);
    z2 = z * z;
    s = 0; term = z;
    for (k = 1; k < 40; k += 2) { s += term / k; term *= z2; }
    return e + 2.0 * s * 1.44269504088896340736;
}

static inline double ila_pow2_semis(double semis) { return ila_exp2(semis / 12.0); }

#endif
