/*
 * IlaMED - Yamaha FM chips via ymfm (BSD-3, Aaron Giles)
 * YM2151, YM2612, YM2203, YM2608, YM2610, YM3812, Y8950, YMF262, YMF278B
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

/* the OPL4's memory: ROM from 0, RAM from 2 MB (after a bigger ROM, from its end), as on the MoonSound. The MSX files
 * address their waves there (headers in bank 4, at 2 MB). libvgm, without the MoonSound's ROM (yrw801), puts the RAM at 0
 * and plays these files wrong: on them it is no reference */
static const uint32_t OPL4_MEM = 0x400000;

class IlaYmIntf : public ymfm::ymfm_interface {
public:
    ChipRom rom[3];
    ChipRom ram;                 /* OPL4 */
    uint32_t ram_cap = 0;
    bool adpcm_ram = false;      /* YM2608: the CPU can write its ADPCM memory */
    IlaYmIntf() { memset(rom, 0, sizeof(rom)); memset(&ram, 0, sizeof ram); }
    ~IlaYmIntf() { for (int i = 0; i < 3; i++) chiprom_free(&rom[i]); chiprom_free(&ram); }
    uint32_t ram_base() const { return rom[CHIPROM_MAIN].size > 0x200000 ? rom[CHIPROM_MAIN].size : 0x200000; }
    /* RAM grows in 64 KB steps as it is written (the MoonSound's software loads it a byte at a time) */
    uint8_t *ram_at(uint32_t a)
    {
        if (a >= OPL4_MEM) return NULL;
        if (a >= ram_cap) {
            uint32_t n = (a + 0x10000) & ~0xFFFFu;
            uint8_t *d = (uint8_t *)realloc(ram.data, n);
            if (!d) return NULL;
            memset(d + ram_cap, 0, n - ram_cap);
            ram.data = d; ram_cap = n;
        }
        if (a >= ram.size) ram.size = a + 1;
        return ram.data + a;
    }
    uint8_t ymfm_external_read(ymfm::access_class type, uint32_t address) override
    {
        switch (type) {
        case ymfm::ACCESS_ADPCM_A: return chiprom_rd(&rom[CHIPROM_ADPCM_A], address);
        case ymfm::ACCESS_ADPCM_B: return chiprom_rd(&rom[CHIPROM_ADPCM_B], address);
        case ymfm::ACCESS_PCM: {
            uint32_t b = ram_base();
            return address < b ? chiprom_rd(&rom[CHIPROM_MAIN], address) : chiprom_rd(&ram, address - b);
        }
        default: return 0;
        }
    }
    void ymfm_external_write(ymfm::access_class type, uint32_t address, uint8_t data) override
    {
        uint32_t b = ram_base();
        uint8_t *p;
        if (type == ymfm::ACCESS_PCM && address >= b && (p = ram_at(address - b)) != NULL) *p = data;
        /* YM2608: its ADPCM RAM written through the registers (port 1, 0x08), grown in 64 KB steps, up to 2 MB */
        if (type == ymfm::ACCESS_ADPCM_B && adpcm_ram && address < 0x200000) {
            ChipRom *r = &rom[CHIPROM_ADPCM_B];
            if (address >= r->size) chiprom_write(r, (address | 0xFFFF) + 1, 0, NULL, 0);
            if (address < r->size) r->data[address] = data;
        }
    }
};

struct YmBase {
    ChipType type;
    IlaYmIntf intf;
    int32_t ssg_gain = 256;     /* the OPN's SSG against its FM (chip_set_part_gain), 256 = as calibrated */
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
        /* FM at twice ymfm's output: alone against libvgm it was 5.9 dB under (Super Othello, Ark Area, Butasan, Witch,
         * Extermination), the SSG alone exact (Terra Cresta), 31-12-2026 */
        int32_t m = o.data[0] * 2 + (o.data[1] + o.data[2] + o.data[3]) * ssg_gain / 512;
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
        int32_t ssg = (o.data[2] * 89 * ssg_gain) >> 16;    /* SSG level vs FM, calibrated on libvgm */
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
        int32_t ssg = (o.data[2] * 89 * ssg_gain) >> 16;    /* as the YM2610 */
        *out++ = c16(o.data[0] + ssg);
        *out++ = c16(o.data[1] + ssg);
    }
}
/* the rhythm voices play from a ROM inside the chip (8 KB), which IlaMED does not have: their key-ons are dropped
 * (an empty ROM would not be silent). The ADPCM voice plays from the RAM the VGM loads (block 0x81, or the registers) */
template <>
void YmChip<ymfm::ym2608>::write(int port, uint32_t reg, uint32_t val)
{
    uint32_t base = port ? 2 : 0;
    if (!port && reg == 0x10) return;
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

template <>
void YmChip<ymfm::y8950>::render(int16_t *out, uint32_t frames)
{
    ymfm::y8950::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        int16_t s = c16(o.data[0]);
        *out++ = s; *out++ = s;
    }
}
/* outputs A and B are left and right; C and D are not connected on the sound cards */
template <>
void YmChip<ymfm::ymf262>::render(int16_t *out, uint32_t frames)
{
    ymfm::ymf262::output_data o;
    for (uint32_t i = 0; i < frames; i++) {
        chip.generate(&o, 1);
        *out++ = c16(o.data[0]);
        *out++ = c16(o.data[1]);
    }
}

static void pair_now(ymfm::ymf262 &chip)
{
    std::vector<uint8_t> buf;
    ymfm::ymf262::output_data o;
    ymfm::ymfm_saved_state save(buf, true);
    chip.save_restore(save);
    chip.generate(&o, 1);
    ymfm::ymfm_saved_state back(buf, false);
    chip.save_restore(back);
}

/* ymfm gives operators 3 and 4 to a four-operator voice only at the next sample: a key-on written straight after the
 * switch (a chip patch, a VGM that sets everything at once) left them silent. The chip does it at once: a sample is
 * clocked on the switch, and the state put back */
struct Opl3 : YmChip<ymfm::ymf262> {
    uint32_t addr = 0;
    uint8_t four = 0;
    void reset() override { four = 0; YmChip<ymfm::ymf262>::reset(); }
    void write(int port, uint32_t reg, uint32_t val) override
    {
        YmChip<ymfm::ymf262>::write(port, reg, val);
        if ((port & 1) && (reg & 0xFF) == 0x04 && (val & 0x3F) != four) {
            four = val & 0x3F;
            pair_now(chip);
        }
    }
};

/* one bank of an OPL3 behind the OPL2's one-bank registers */
struct Opl3Bank : YmBase {
    ymfm::ymf262 chip;
    uint8_t four = 0;
    Opl3Bank() : chip(intf) {}
    void put(int port, uint32_t reg, uint32_t val)
    {
        chip.write(port ? 2 : 0, (uint8_t)reg);
        chip.write(port ? 3 : 1, (uint8_t)val);
    }
    void reset() override
    {
        chip.reset();
        four = 0;
        put(1, 0x05, 0x01);
        for (int i = 0; i < 9; i++) put(0, 0xC0 + i, 0x30);      /* heard on both sides until told otherwise */
    }
    void write(int port, uint32_t reg, uint32_t val) override
    {
        (void)port;
        if (reg == 0x03) {
            put(1, 0x04, val & 7);
            if ((val & 7) != four) { four = val & 7; pair_now(chip); }           /* see Opl3 */
            return;
        }
        if (reg < 0x08 && reg != 0x01) return;             /* timers */
        /* a voice told no output at all is heard on both sides; one sent to C or D only (an OPL4's voice kept silent,
         * vgm_opl.c) stays off A and B, the two this bank gives */
        if (reg >= 0xC0 && reg <= 0xC8 && !(val & 0xF0)) val |= 0x30;
        put(0, reg, val);
    }
    void render(int16_t *out, uint32_t frames) override
    {
        ymfm::ymf262::output_data o;
        for (uint32_t i = 0; i < frames; i++) {
            chip.generate(&o, 1);
            *out++ = c16(o.data[0]);
            *out++ = c16(o.data[1]);
        }
    }
};

/* the OPLL: its registers, its DAC, melody and drums on two outputs */
struct Opll : YmBase {
    ymfm::ym2413 chip;
    Opll(int vrc7) : chip(intf, vrc7 ? ymfm::ds1001::s_default_instruments : NULL) {}
    void reset() override { chip.reset(); }
    void write(int port, uint32_t reg, uint32_t val) override { (void)port; chip.write(0, (uint8_t)reg); chip.write(1, (uint8_t)val); }
    void render(int16_t *out, uint32_t frames) override
    {
        ymfm::ym2413::output_data o;
        for (uint32_t i = 0; i < frames; i++) {
            chip.generate(&o, 1);
            int16_t s = c16(o.data[0] + o.data[1]);
            *out++ = s; *out++ = s;
        }
    }
};

/* the OPL4: FM and wavetable mixed as the chip mixes them on its DO2 output (the one the sound cards use) */
struct Opl4 : YmBase {
    ymfm::ymf278b chip;
    Opl4() : chip(intf) {}
    void reset() override { chip.reset(); }
    void write(int port, uint32_t reg, uint32_t val) override
    {
        int a = port == 2 ? 4 : port ? 2 : 0;
        chip.write(a, (uint8_t)reg);
        chip.write(a + 1, (uint8_t)val);
    }
    void render(int16_t *out, uint32_t frames) override
    {
        ymfm::ymf278b::output_data o;
        for (uint32_t i = 0; i < frames; i++) {
            chip.generate(&o, 1);
            *out++ = c16(o.data[4]);
            *out++ = c16(o.data[5]);
        }
    }
};

/* C vtable trampolines */
void v_destroy(void *p) { delete static_cast<YmBase *>(p); }
void v_reset(void *p) { static_cast<YmBase *>(p)->reset(); }
void v_write(void *p, int port, uint32_t reg, uint32_t val) { static_cast<YmBase *>(p)->write(port, reg, val); }
void v_render(void *p, int16_t *out, uint32_t frames) { static_cast<YmBase *>(p)->render(out, frames); }
void v_write_rom(void *p, ChipRomType rt, uint32_t rom_size, uint32_t start, const uint8_t *data, uint32_t len)
{
    YmBase *b = static_cast<YmBase *>(p);
    if ((unsigned)rt < 3) chiprom_write(&b->intf.rom[rt], rom_size, start, data, len);
    else if (rt == CHIPROM_RAM && len && start < OPL4_MEM && b->intf.ram_at(start + len - 1)) memcpy(b->intf.ram.data + start, data, len);
}

void v_set_part_gain(void *p, int part, int gain) { if (part == 1) static_cast<YmBase *>(p)->ssg_gain = gain; }

const ChipVTable g_vt = { v_destroy, v_reset, v_write, v_render, v_write_rom, NULL, v_set_part_gain };

} // namespace

extern "C" const uint8_t *ila_opll_rom(int vrc7)
{
    return vrc7 ? ymfm::ds1001::s_default_instruments : ymfm::ym2413::s_default_instruments;
}

extern "C" void *ymfm_create(ChipType t, uint32_t clock, uint32_t *rate, const ChipVTable **vt)
{
    YmBase *b = NULL;
    switch ((int)t) {
    case CHIP_COUNT + 5: { auto *c = new (std::nothrow) Opll(clock >> 31); if (c) { c->reset(); *rate = c->chip.sample_rate(clock & 0x3fffffff); } b = c; break; }
    case CHIP_COUNT + 6: { auto *c = new (std::nothrow) Opl4(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_COUNT + 2: { auto *c = new (std::nothrow) Opl3(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_COUNT + 3: { auto *c = new (std::nothrow) YmChip<ymfm::y8950>(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_COUNT + 4: { auto *c = new (std::nothrow) Opl3Bank(); if (c) { c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
    case CHIP_COUNT + 1: { auto *c = new (std::nothrow) YmChip<ymfm::ym2608>(); if (c) { c->intf.adpcm_ram = true; c->chip.set_fidelity(ymfm::OPN_FIDELITY_MIN); c->reset(); *rate = c->chip.sample_rate(clock); } b = c; break; }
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
