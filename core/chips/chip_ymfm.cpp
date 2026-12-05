/*
 * IlaMED - Yamaha FM chips via ymfm (BSD-3, Aaron Giles)
 * YM2151, YM2612, YM2203, YM2610, YM3812
 * License of this file: GPL-2.0-or-later
 */
#include "chip.h"
#include "ymfm_opm.h"
#include "ymfm_opn.h"
#include "ymfm_opl.h"
#include <new>
#include <stdlib.h>
#include <string.h>

namespace {

class IlaYmIntf : public ymfm::ymfm_interface {
public:
    ChipRom rom[3];
    IlaYmIntf() { memset(rom, 0, sizeof(rom)); }
    ~IlaYmIntf() { for (int i = 0; i < 3; i++) chiprom_free(&rom[i]); }
    uint8_t ymfm_external_read(ymfm::access_class type, uint32_t address) override
    {
        switch (type) {
        case ymfm::ACCESS_ADPCM_A: return chiprom_rd(&rom[CHIPROM_ADPCM_A], address);
        case ymfm::ACCESS_ADPCM_B: return chiprom_rd(&rom[CHIPROM_ADPCM_B], address);
        default: return 0;
        }
    }
};

struct YmBase {
    ChipType type;
    IlaYmIntf intf;
    virtual ~YmBase() {}
    virtual void reset() = 0;
    virtual void write(int port, uint32_t reg, uint32_t val) = 0;
    virtual void render(int16_t *out, uint32_t frames) = 0;
};

static inline int16_t c16(int32_t v) { return clip16(v); }

/* Chips with an address/data pair at offsets 0/1 (and 2/3 for the second bank) */
template <class Chip>
struct YmChip : YmBase {
    Chip chip;
    YmChip() : chip(intf) {}
    void reset() override { chip.reset(); }
    void write(int port, uint32_t reg, uint32_t val) override
    {
        uint32_t base = port ? 2 : 0;
        chip.write(base + 0, (uint8_t)reg);
        chip.write(base + 1, (uint8_t)val);
    }
    void render(int16_t *out, uint32_t frames) override;
};

template <>
void YmChip<ymfm::ym2151>::render(int16_t *out, uint32_t frames)
{
    ymfm::ym2151::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        *out++ = c16(o.data[0]);
        *out++ = c16(o.data[1]);
    }
}
template <>
void YmChip<ymfm::ym2612>::render(int16_t *out, uint32_t frames)
{
    ymfm::ym2612::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        /* ymfm OPN2 output is ~14 bit; scale up a bit */
        *out++ = c16(o.data[0] * 2);
        *out++ = c16(o.data[1] * 2);
    }
}
template <>
void YmChip<ymfm::ym2203>::render(int16_t *out, uint32_t frames)
{
    ymfm::ym2203::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        int32_t m = o.data[0] + (o.data[1] + o.data[2] + o.data[3]) / 2;
        int16_t s = c16(m);
        *out++ = s; *out++ = s;
    }
}
template <>
void YmChip<ymfm::ym2610>::render(int16_t *out, uint32_t frames)
{
    ymfm::ym2610::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        int32_t ssg = (o.data[2] * 89) >> 8;    /* SSG level vs FM, calibrated on libvgm */
        *out++ = c16(o.data[0] + ssg);
        *out++ = c16(o.data[1] + ssg);
    }
}
template <>
void YmChip<ymfm::ym2608>::render(int16_t *out, uint32_t frames)
{
    ymfm::ym2608::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        int32_t ssg = (o.data[2] * 89) >> 8;    /* as the YM2610 */
        *out++ = c16(o.data[0] + ssg);
        *out++ = c16(o.data[1] + ssg);
    }
}
/* the rhythm voices play from a ROM inside the chip, which IlaMED does not have, and the ADPCM
 * channel is not supported: their key-on / control writes are dropped */
template <>
void YmChip<ymfm::ym2608>::write(int port, uint32_t reg, uint32_t val)
{
    uint32_t base = port ? 2 : 0;
    if (!port && reg == 0x10) return;
    if (port && reg == 0x00) return;
    chip.write(base + 0, (uint8_t)reg);
    chip.write(base + 1, (uint8_t)val);
}
template <>
void YmChip<ymfm::ym3812>::render(int16_t *out, uint32_t frames)
{
    ymfm::ym3812::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        int16_t s = c16(o.data[0]);
        *out++ = s; *out++ = s;
    }
}

/* C vtable trampolines */
void v_destroy(void *p) { delete static_cast<YmBase *>(p); }
void v_reset(void *p) { static_cast<YmBase *>(p)->reset(); }
void v_write(void *p, int port, uint32_t reg, uint32_t val) { static_cast<YmBase *>(p)->write(port, reg, val); }
void v_render(void *p, int16_t *out, uint32_t frames) { static_cast<YmBase *>(p)->render(out, frames); }
void v_write_rom(void *p, ChipRomType rt, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len)
{
    YmBase *b = static_cast<YmBase *>(p);
    if ((unsigned)rt < 3) chiprom_write(&b->intf.rom[rt], rom_size, start, data, len);
}

const ChipVTable g_vt = { v_destroy, v_reset, v_write, v_render, v_write_rom, NULL };

} // namespace

extern "C" void *ymfm_create(ChipType t, uint32_t clock, uint32_t *rate, const ChipVTable **vt)
{
    YmBase *b = NULL;
    switch ((int)t) {
    case CHIP_COUNT + 1: { auto *c = new (std::nothrow) YmChip<ymfm::ym2608>(); if (c) { c->chip.set_fidelity(ymfm::OPN_FIDELITY_MIN); c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_YM2151: { auto *c = new (std::nothrow) YmChip<ymfm::ym2151>(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_YM2612: { auto *c = new (std::nothrow) YmChip<ymfm::ym2612>(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_YM2203: { auto *c = new (std::nothrow) YmChip<ymfm::ym2203>(); if (c) { c->chip.set_fidelity(ymfm::OPN_FIDELITY_MIN); c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_YM2610: { auto *c = new (std::nothrow) YmChip<ymfm::ym2610>(); if (c) { c->chip.set_fidelity(ymfm::OPN_FIDELITY_MIN); c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_YM3812: { auto *c = new (std::nothrow) YmChip<ymfm::ym3812>(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    default: return NULL;
    }
    if (!b) return NULL;
    b->type = t;
    *vt = &g_vt;
    return b;
}
