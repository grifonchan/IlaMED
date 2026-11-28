/*
 * IlaMED MIDI plugin for AmigaOS: camd.library (V40+, Aminet mus/misc/camd40.lha
 * or the one of your MIDI interface) moves the bytes; IlaMED does the rest
 * (MIDI instruments, commands, timing, note entry; see docs/MANUAL.md).
 *
 * Links: MIDI out goes to the camd cluster "out.0", MIDI in comes from "in.0"
 * (the first serial port with camd's standard driver). Other clusters:
 *   SetEnv SAVE IlaMED/camd_out out.1      SetEnv SAVE IlaMED/camd_in in.1
 * Plugins > camd MIDI shows the links in use.
 *
 * Build: see the Makefile target "plugins" (no C library, no startup code).
 * License: GPL-2.0-or-later
 */
#include "../amiga/ila_plugin.h"
#include <exec/execbase.h>
#include <dos/var.h>
#include <midi/camd.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/camd.h>

/* the first code of the first hunk must be the entry point */
__asm__(".text\n\t.globl __ilp_start\n__ilp_start:\n\tjmp _ila_plugin_entry\n");

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *CamdBase;

static const IlaHost *H;
static struct MidiNode *node;
static struct MidiLink *out_link, *in_link;
static BYTE sig = -1;
static char out_loc[32] = "out.0", in_loc[32] = "in.0", port_name[80];

static int init(void);
static void cleanup(void);
static void activate(void);
static void on_signal(ULONG sigs);
static void midi_out(const unsigned char *msg, int len);
static const char *midi_port(void);

static IlaPlugin plugin = {
    ILA_PLUGIN_MAGIC, ILA_PLUGIN_API,
    "camd MIDI", "MIDI in and out through camd.library",
    init, cleanup, activate, 0, 0, on_signal,
    midi_out, midi_port
};

const IlaPlugin *ila_plugin_entry(const IlaHost *host)
{
    SysBase = *(struct ExecBase **)4;
    if (!host || host->api_version < 2) return 0;      /* needs IlaMED's MIDI (API 2) */
    H = host;
    return &plugin;
}

static void copy(char *d, const char *s, int n) { while (--n > 0 && *s) *d++ = *s++; *d = 0; }
static void cat(char *d, const char *s, int n) { while (*d && n > 1) { d++; n--; } copy(d, s, n); }

static int init(void)
{
    char v[32];
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 37);
    CamdBase = OpenLibrary((CONST_STRPTR)"camd.library", 37);
    if (!DOSBase || !CamdBase) { cleanup(); return 0; }
    if (GetVar((CONST_STRPTR)"IlaMED/camd_out", (STRPTR)v, sizeof(v), 0) > 0) copy(out_loc, v, sizeof(out_loc));
    if (GetVar((CONST_STRPTR)"IlaMED/camd_in", (STRPTR)v, sizeof(v), 0) > 0) copy(in_loc, v, sizeof(in_loc));
    sig = AllocSignal(-1);
    if (sig < 0) { cleanup(); return 0; }
    node = CreateMidi(MIDI_Name, (ULONG)"IlaMED", MIDI_RecvSignal, sig, MIDI_MsgQueue, 512,
                      MIDI_SysExSize, 4096, TAG_END);
    if (!node) { cleanup(); return 0; }
    out_link = AddMidiLink(node, MLTYPE_Sender, MLINK_Location, (ULONG)out_loc, MLINK_Name, (ULONG)"IlaMED out", TAG_END);
    in_link = AddMidiLink(node, MLTYPE_Receiver, MLINK_Location, (ULONG)in_loc, MLINK_Name, (ULONG)"IlaMED in", TAG_END);
    if (!out_link && !in_link) { cleanup(); return 0; }
    plugin.signals = 1UL << sig;
    copy(port_name, "camd ", sizeof(port_name));
    cat(port_name, out_link ? out_loc : "-", sizeof(port_name));
    cat(port_name, " / ", sizeof(port_name));
    cat(port_name, in_link ? in_loc : "-", sizeof(port_name));
    if (!out_link) plugin.midi_out = 0;                 /* input only */
    return 1;
}

static void cleanup(void)
{
    if (out_link) { RemoveMidiLink(out_link); out_link = 0; }
    if (in_link) { RemoveMidiLink(in_link); in_link = 0; }
    if (node) { DeleteMidi(node); node = 0; }
    if (sig >= 0) { FreeSignal(sig); sig = -1; }
    if (CamdBase) { CloseLibrary(CamdBase); CamdBase = 0; }
    if (DOSBase) { CloseLibrary((struct Library *)DOSBase); DOSBase = 0; }
}

static void activate(void) { H->status(port_name); }
static const char *midi_port(void) { return port_name; }

/* IlaMED's MIDI clock process: one complete message (a 10xx message may hold several, SysEx too) */
static void midi_out(const unsigned char *msg, int len)
{
    if (!out_link || len < 1) return;
    if (len <= 3 && msg[0] >= 0x80 && msg[0] < 0xF0)
        PutMidi(out_link, ((LONG)msg[0] << 24) | ((LONG)(len > 1 ? msg[1] : 0) << 16) | ((LONG)(len > 2 ? msg[2] : 0) << 8));
    else ParseMidi(out_link, (UBYTE *)msg, (ULONG)len);
}

/* GUI task: what arrived on MIDI in goes to IlaMED (SysEx is skipped) */
static void on_signal(ULONG sigs)
{
    MidiMsg m;
    (void)sigs;
    if (!node) return;
    while (GetMidi(node, &m)) {
        unsigned char b[3];
        if (m.mm_Status == 0xF0) { SkipSysEx(node); continue; }
        b[0] = m.mm_Status; b[1] = m.mm_Data1; b[2] = m.mm_Data2;
        H->midi_in(b, MidiMsgLen(m.mm_Status) > 0 ? MidiMsgLen(m.mm_Status) : 3);
    }
}
