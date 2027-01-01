/*
 * IlaMED - the C64's SID (MOS 6581 / 8580) via reSID 1.0 (Dag Lem, GPL-2.0-or-later)
 *
 * CHIP_SID: SID music and SID instruments. Clock bit 31 asks for
 * the 8580, else the 6581. Writes are the SID's registers 0-0x18; the output is mono, given on
 * both sides, at the mixer's rate (reSID's own interpolation).
 *
 * SID music is timed to the cycle: a hard restart (gate off, then on, a few cycles apart) sounds
 * different when its writes land together on a sample boundary. So a write comes ahead of its time
 * with its time in the port: (44.1 kHz sample << 5) | the SID cycle in that sample. The core keeps
 * it and makes it at that cycle, whatever the output rate. Port -1: "your present cycle is the
 * 44.1 kHz time val" (the player says it after a seek or a loop); port -2: a write made now.
 *
 * License of this file: GPL-2.0-or-later
 */
#include "chip.h"
#include "sid.h"
#include <new>
#include <stdlib.h>
#include <string.h>

namespace {

struct Pend { uint64_t at; uint8_t reg, val; };

struct SidCore {
    reSID::SID sid;
    uint32_t   clock, rate;
    double     cyc_per_frame;
    uint64_t   cyc;               /* SID cycles run */
    int64_t    base;              /* the cycle of 44.1 kHz time 0 */
    reSID::chip_model model;
    int        npend;
    Pend       pend[256];         /* writes waiting for their cycle */
    short      buf[512];
};

static void sid_destroy(void *p) { SidCore *s = (SidCore *)p; s->~SidCore(); free(s); }

static void sid_reset(void *p)
{
    SidCore *s = (SidCore *)p;
    s->sid.reset();
    s->npend = 0; s->cyc = 0; s->base = 0;
}

/* the first SID cycle of a 44.1 kHz sample */
static uint64_t cycle_of(const SidCore *s, uint32_t t) { return ((uint64_t)t * s->clock + 44099) / 44100; }

static void sid_write(void *p, int port, uint32_t reg, uint32_t val)
{
    SidCore *s = (SidCore *)p;
    uint64_t at;
    if (port == -1) { s->base = (int64_t)s->cyc - (int64_t)cycle_of(s, val); return; }
    if (reg > 0x18) return;
    if (port < 0) at = s->cyc;
    else {
        int64_t a = s->base + (int64_t)cycle_of(s, (uint32_t)port >> 5) + (port & 31);
        at = a < (int64_t)s->cyc ? s->cyc : (uint64_t)a;
    }
    if (s->npend && at < s->pend[s->npend - 1].at) at = s->pend[s->npend - 1].at;
    if (at <= s->cyc && !s->npend) { s->sid.write((reSID::reg8)reg, (reSID::reg8)val); return; }
    if (s->npend >= 256) {              /* no room (never in practice): make the waiting ones now */
        for (int i = 0; i < s->npend; i++) s->sid.write(s->pend[i].reg, s->pend[i].val);
        s->npend = 0;
        s->sid.write((reSID::reg8)reg, (reSID::reg8)val);
        return;
    }
    s->pend[s->npend].at = at; s->pend[s->npend].reg = (uint8_t)reg; s->pend[s->npend].val = (uint8_t)val;
    s->npend++;
}

/* up to n samples of at most dt cycles; returns the samples made, dt is left with the cycles not run */
static int run(SidCore *s, int16_t *out, reSID::cycle_count &dt, int n)
{
    reSID::cycle_count d0 = dt;
    int got = s->sid.clock(dt, s->buf, n);
    if (got < 0) got = 0;
    s->cyc += (uint64_t)(d0 - dt);
    for (int i = 0; i < got; i++) out[2 * i] = out[2 * i + 1] = s->buf[i];
    return got;
}

static void sid_render(void *p, int16_t *out, uint32_t frames)
{
    SidCore *s = (SidCore *)p;
    if (s->npend) {                     /* the writes at their cycles first */
        int i;
        for (i = 0; i < s->npend; i++) {
            while (s->pend[i].at > s->cyc && frames) {
                reSID::cycle_count dt = (reSID::cycle_count)(s->pend[i].at - s->cyc);
                int n = frames > 512 ? 512 : (int)frames, got = run(s, out, dt, n);
                out += 2 * got; frames -= (uint32_t)got;
            }
            if (s->pend[i].at > s->cyc) break;      /* no samples left in this render: the rest waits */
            s->sid.write(s->pend[i].reg, s->pend[i].val);
        }
        if (i < s->npend) {
            memmove(s->pend, s->pend + i, (size_t)(s->npend - i) * sizeof(Pend));
            s->npend -= i;
            return;
        }
        s->npend = 0;
    }
    while (frames) {
        int n = frames > 512 ? 512 : (int)frames;
        reSID::cycle_count dt = (reSID::cycle_count)(n * s->cyc_per_frame) + 64;    /* reSID stops at n samples */
        int got = run(s, out, dt, n);
        if (got <= 0) { memset(out, 0, frames * 4); return; }
        out += 2 * got; frames -= (uint32_t)got;
    }
}

/* bit 3 of reSID's mask is EXT IN, off as in reSID's own default */
static void sid_mute(void *p, uint32_t mask) { ((SidCore *)p)->sid.set_voice_mask((reSID::reg4)(~mask & 0x07)); }

static const ChipVTable sid_vt = { sid_destroy, sid_reset, sid_write, sid_render, NULL, sid_mute, NULL };

} // namespace

extern "C" void *sid_create(uint32_t clock, uint32_t out_rate, uint32_t *rate, const ChipVTable **vt)
{
    SidCore *s = (SidCore *)malloc(sizeof(SidCore));
    if (!s) return NULL;
    new (s) SidCore();
    s->model = (clock & 0x80000000u) ? reSID::MOS8580 : reSID::MOS6581;
    clock &= 0x3fffffff;
    if (!clock) clock = 985248;
    if (!reSID::Filter::build_model(s->model)) { sid_destroy(s); return NULL; }     /* no memory for its tables */
    s->sid.set_chip_model(s->model);
    s->clock = clock;
    s->rate = out_rate;
    s->cyc = 0; s->base = 0;
    if (!s->sid.set_sampling_parameters(clock, reSID::SAMPLE_INTERPOLATE, out_rate)) { sid_destroy(s); return NULL; }
    s->cyc_per_frame = (double)clock / out_rate;
    s->npend = 0;
    s->sid.reset();
    *rate = out_rate;
    *vt = &sid_vt;
    return s;
}

/* ------------------------------------------------------------------ */
/* The envelopes of a SID's three voices alone (reSID's own envelope generators), for the converter:
 * how long a hard restart keeps a new note silent (the rate counter's wrap, the "ADSR delay"), and
 * where an envelope is. Cheap: no oscillators, no filter. */
struct Env : reSID::EnvelopeGenerator { int level() const { return envelope_counter; } };
struct SidEnv { Env e[3]; };

extern "C" void *sidenv_new(int is8580)
{
    SidEnv *s = (SidEnv *)malloc(sizeof(SidEnv));
    if (!s) return NULL;
    new (s) SidEnv();
    for (int i = 0; i < 3; i++) { s->e[i].set_chip_model(is8580 ? reSID::MOS8580 : reSID::MOS6581); s->e[i].reset(); }
    return s;
}

extern "C" void *sidenv_copy(const void *p)
{
    SidEnv *s = (SidEnv *)malloc(sizeof(SidEnv));
    if (!s) return NULL;
    new (s) SidEnv(*(const SidEnv *)p);
    return s;
}

extern "C" void sidenv_free(void *p) { if (p) { ((SidEnv *)p)->~SidEnv(); free(p); } }

/* a SID register write (only the voices' control, attack/decay and sustain/release matter) */
extern "C" void sidenv_write(void *p, int reg, int val)
{
    SidEnv *s = (SidEnv *)p;
    if (reg < 0 || reg >= 21) return;
    switch (reg % 7) {
    case 4: s->e[reg / 7].writeCONTROL_REG((reSID::reg8)val); break;
    case 5: s->e[reg / 7].writeATTACK_DECAY((reSID::reg8)val); break;
    case 6: s->e[reg / 7].writeSUSTAIN_RELEASE((reSID::reg8)val); break;
    default: break;
    }
}

extern "C" void sidenv_clock(void *p, uint32_t cycles)
{
    SidEnv *s = (SidEnv *)p;
    for (int i = 0; i < 3; i++) s->e[i].clock((reSID::cycle_count)cycles);
}

/* the voice's envelope level, 0-255 */
extern "C" int sidenv_level(void *p, int voice) { return ((SidEnv *)p)->e[voice].level(); }
