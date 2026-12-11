//  IlaMED: the maths reSID asks, the same on every platform IlaMED is built for.
//  exp, log, log10, floor, ceil and fabs come from IlaMED's ila_math.h (plain add / multiply / divide:
//  the 68881 transcendental instructions trap on the 68040 / 68060 and FamiOS has no libm), so
//  the tables reSID builds are the same on the PC, the Amiga and FamiOS. sqrt is the FPU's
//  (exact, and native on every 68k FPU); sin is only asked by the resampling modes IlaMED does not use.
//  License: GPL-2.0-or-later
#ifndef RESID_MATH_H
#define RESID_MATH_H

#include "ila_math.h"

#ifdef ILA_FAMIOS
extern "C" double sin(double x);
extern "C" double sqrt(double x);
#else
#include <math.h>
#endif

namespace reSID {
static inline double resid_exp(double x)   { return x < -1000.0 ? 0.0 : ila_exp2(x * 1.44269504088896340736); }
static inline double resid_log(double x)   { return ila_log2(x) * 0.69314718055994530942; }
static inline double resid_floor(double x) { return ila_floor(x); }
static inline double resid_ceil(double x)  { double f = ila_floor(x); return f < x ? f + 1.0 : f; }
static inline double resid_fabs(double x)  { return x < 0 ? -x : x; }
static inline double resid_log10(double x) { return ila_log2(x) * 0.30102999566398119521; }
}

#define exp(x)   resid_exp(x)
#define log(x)   resid_log(x)
#define floor(x) resid_floor(x)
#define ceil(x)  resid_ceil(x)
#define fabs(x)  resid_fabs(x)
#define log10(x) resid_log10(x)

#endif
