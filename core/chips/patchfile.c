/*
 * IlaMED - chip patch files (see patchfile.h)
 *
 * TFI layout: alg, fb, then 4 operators x 10 bytes in register order
 * (S1, S3, S2, S4): mul, dt (0..6, 3 = none), tl, rs, ar, dr, sr, rr, sl, ssg.
 * License: GPL-2.0-or-later
 */
#include "patchfile.h"
#include <stdio.h>
#include <string.h>

static const int tfi_order[4] = { 0, 2, 1, 3 };   /* file slot -> op index */

/* register DT (bit 2 = negative) <-> TFI 0..6 */
static int dt_to_tfi(int dt) { dt &= 7; return dt < 4 ? 3 + dt : 3 - (dt - 4); }
static int tfi_to_dt(int v) { int d = v - 3; if (d > 3) d = 3; if (d < -3) d = -3; return d >= 0 ? d : 4 - d; }

static int is_4op(ChipType t)
{
    return t == CHIP_YM2151 || t == CHIP_YM2612 || t == CHIP_YM2203 || t == CHIP_YM2610;
}

int patchfile_load(ChipPatch *p, const uint8_t *d, uint32_t n, ChipType cur_chip, char *err, int errlen)
{
    if (n >= 4 && !memcmp(d, "ILPT", 4)) {
        if (n < ILPT_SIZE || !chippatch_deserialize(p, d + 4, n - 4)) {
            snprintf(err, errlen, "damaged IlaMED patch");
            return 0;
        }
        return 1;
    }
    if (n == TFI_SIZE) {
        int i;
        chippatch_default(p, is_4op(cur_chip) ? cur_chip : CHIP_YM2612);
        if (d[0] > 7 || d[1] > 7) { snprintf(err, errlen, "not a TFI patch"); return 0; }
        p->u.fm.alg = d[0];
        p->u.fm.fb = d[1];
        for (i = 0; i < 4; i++) {
            const uint8_t *o = d + 2 + i * 10;
            FmOp *op = &p->u.fm.op[tfi_order[i]];
            op->mul = o[0] & 15; op->dt = (uint8_t)tfi_to_dt(o[1]); op->tl = o[2] & 127; op->ks = o[3] & 3;
            op->ar = o[4] & 31; op->dr = o[5] & 31; op->sr = o[6] & 31; op->rr = o[7] & 15;
            op->sl = o[8] & 15; op->ssg = o[9] & 15; op->am = 0; op->dt2 = 0;
        }
        strcpy(p->name, "TFI patch");
        return 1;
    }
    snprintf(err, errlen, "unknown patch format (%lu bytes)", (unsigned long)n);
    return 0;
}

void patchfile_native(const ChipPatch *p, uint8_t out[ILPT_SIZE])
{
    memcpy(out, "ILPT", 4);
    chippatch_serialize(p, out + 4);
}

int patchfile_tfi(const ChipPatch *p, uint8_t out[TFI_SIZE])
{
    int i;
    if (!is_4op(p->chip)) return 0;
    out[0] = p->u.fm.alg & 7;
    out[1] = p->u.fm.fb & 7;
    for (i = 0; i < 4; i++) {
        uint8_t *o = out + 2 + i * 10;
        const FmOp *op = &p->u.fm.op[tfi_order[i]];
        o[0] = op->mul; o[1] = (uint8_t)dt_to_tfi(op->dt); o[2] = op->tl; o[3] = op->ks;
        o[4] = op->ar; o[5] = op->dr; o[6] = op->sr; o[7] = op->rr; o[8] = op->sl; o[9] = op->ssg;
    }
    return 1;
}
