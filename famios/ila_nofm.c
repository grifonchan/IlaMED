/* IlaMED for FamiOS - the FM chips' back end, absent.
 *
 * core/chips/chip.c creates the Yamaha FM chips (YM2151, YM2612, YM2203, YM2610, YM3812) through ymfm_create, which
 * is core/chips/chip_ymfm.cpp over ymfm (third_party/ymfm, C++). ymfm needs the C++ standard library (<vector>,
 * <string>, <algorithm>, <memory>, <array>), which the FamiOS SDK's toolchain does not have (docs/Cpp.md: "The C++
 * standard library ... is left out"). Until the SDK has it, the FamiOS version answers "no chip" here: chip_create
 * then returns NULL, chippatch_render NULL, and instr_render_chip leaves the instrument as it is (core/song.c). An FM
 * chip instrument loaded from a .ilmd keeps playing the sample frozen in the file; it cannot be rendered again.
 * See NOTES.md. License: GPL-2.0-or-later */
#include "chip.h"

void *ymfm_create(ChipType t, uint32_t clock, uint32_t *rate, const ChipVTable **vt)
{
    (void)t, (void)clock, (void)rate, (void)vt;
    return 0;
}
