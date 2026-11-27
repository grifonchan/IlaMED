/*
 * IlaMED example plugin: metronome.
 * Plugins > Metronome toggles it. While the song plays it clicks on every
 * beat (LPB rows) with the current instrument, accenting the first beat
 * of each bar of 4.
 *
 * Build (see Makefile target "plugins"):
 *   m68k-amigaos-gcc -noixemul -nostartfiles -nostdlib -fno-toplevel-reorder \
 *       -O2 -m68020-60 -o metronome.ilp metronome.c -lgcc
 * The entry function must stay the first function of the file.
 * Linux/Windows: built as plugins/metronome.so / metronome.dll (make linux / windows).
 * License: GPL-2.0-or-later
 */
#include "../amiga/ila_plugin.h"

/* the first code of the first hunk must be the entry point: a jump to it
 * (constant data may otherwise be placed before the function) */
#if defined(__amigaos__) || defined(AMIGA) || defined(__AMIGA__)
__asm__(".text\n\t.globl __ilp_start\n__ilp_start:\n\tjmp _ila_plugin_entry\n");
#endif

static const IlaHost *H;
static volatile int on, lpb = 4, instr = 1;

static void activate(void);
static void on_tick(int tick, int row);

static const IlaPlugin plugin = {
    ILA_PLUGIN_MAGIC, ILA_PLUGIN_API,
    "Metronome", "Clicks on every beat while playing (current instrument)",
    0, 0, activate, on_tick, 0, 0
};

ILA_PLUGIN_EXPORT const IlaPlugin *ila_plugin_entry(const IlaHost *host)
{
    if (!host || host->api_version < 1) return 0;
    H = host;
    return &plugin;
}

static void activate(void)
{
    struct IlaSongInfo si;
    H->song_info(&si);
    lpb = si.lpb > 0 ? si.lpb : 4;
    instr = si.cur_instr > 0 ? si.cur_instr : 1;
    on = !on;
    H->status(on ? "Metronome ON (current instrument)" : "Metronome OFF");
}

static void on_tick(int tick, int row)
{
    if (!on || tick != 0 || row % lpb) return;
    H->note_on(0, instr, (row / lpb) % 4 ? 25 : 37, (row / lpb) % 4 ? 40 : 64);
}
