/* IlaMED for FamiOS - MIDI, through FamiOS's own shared part (core_midi: camd.library, any CAMD driver, clusters that
 * link programs). Out: the player's messages are stamped with the time they will be heard (core/midiq.h) and a process of
 * its own, the clock, sends each when it is due. In: what arrives wakes the window's task with core_midi's signal; notes
 * are played and, in edit mode, written (Input Active, Read Volume, Read Key-Up's, Send Out Input).
 *
 * The clusters are CAMD's usual in.0 and out.0 unless the global variables IlaMED.MidiIn and IlaMED.MidiOut name others
 * (a cluster of one program can be linked to another's, or the out one to the in one, with no hardware).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <dos/var.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include "core/core.h"
#include "core/core_midi.h"
#include "ilamed.h"
#include "midiq.h"

struct Device *TimerBase;
static struct timerequest *main_request;
static struct MsgPort *main_port;

static struct Midi midi;
static int midi_ok;                      /* core_midi opened a node */
static MidiOut mo;
static struct Process *clock_proc;
static struct Task *main_task;
static volatile int clock_state;         /* 0 starting, 1 running, 2 ended, -1 failed */
static volatile int clock_busy;
static BYTE sig_new = -1, sig_ready = -1;

int midi_in_active, midi_read_vol, midi_read_keyups, midi_thru, midi_kill_cc, midi_in_ch;

static ULONG now_us(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return (ULONG)tv.tv_secs * 1000000u + (ULONG)tv.tv_micro;
}

static void send_message(const UBYTE *m, int len)
{
    if (!midi_ok) return;
    if (m[0] == 0xf0) midi_send_sysex(&midi, m);
    else if (len <= 3) midi_send(&midi, m[0], len > 1 ? m[1] : 0, len > 2 ? m[2] : 0);
}

/* ---------------------------------------------------------------- out */
static void player_cb(void *ud, const uint8_t *msg, int len, uint32_t frame)
{
    midiout_player_cb(ud, msg, len, frame);
    if (clock_proc && sig_new >= 0) Signal((struct Task *)clock_proc, 1UL << sig_new);
}

void midi_attach(void)
{
    app.player.midi_out = clock_proc ? player_cb : NULL;
    app.player.midi_ud = &mo;
}

void midi_render_begin(ULONG latency_frames) { if (clock_proc) midiout_render_begin(&mo, now_us(), latency_frames); }
void midi_render_end(void) { if (clock_proc) midiout_render_end(&mo); }

static void clock_body(void)
{
    struct MsgPort *const port = CreateMsgPort();
    struct timerequest *const tr = port ? (struct timerequest *)CreateIORequest(port, sizeof *tr) : NULL;
    const int topen = tr && OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)tr, 0) == 0;
    sig_new = AllocSignal(-1);
    if (!topen || sig_new < 0) {
        clock_state = -1;
        Signal(main_task, 1UL << sig_ready);
        goto out;
    }
    clock_state = 1;
    Signal(main_task, 1UL << sig_ready);
    for (;;) {
        MidiQEv ev;
        LONG wait;
        ULONG sigs;
        const ULONG mask = SIGBREAKF_CTRL_C | (1UL << sig_new);
        clock_busy = 1;
        while (midiout_next(&mo, now_us(), &ev, &wait)) send_message(ev.data ? ev.data : ev.msg, (int)ev.len);
        clock_busy = 0;
        if (wait >= 0) {
            if (wait < 500) wait = 500;
            if (wait > 20000) wait = 20000;
            tr->tr_node.io_Command = TR_ADDREQUEST;
            tr->tr_time.tv_secs = 0;
            tr->tr_time.tv_micro = (ULONG)wait;
            SendIO((struct IORequest *)tr);
            sigs = Wait(mask | (1UL << port->mp_SigBit));
            if (!CheckIO((struct IORequest *)tr)) AbortIO((struct IORequest *)tr);
            WaitIO((struct IORequest *)tr);
        } else sigs = Wait(mask);
        if (sigs & SIGBREAKF_CTRL_C) break;
    }
out:
    if (topen) CloseDevice((struct IORequest *)tr);
    if (tr) DeleteIORequest((struct IORequest *)tr);
    if (port) DeleteMsgPort(port);
    if (sig_new >= 0) { FreeSignal(sig_new); sig_new = -1; }
    Forbid();
    if (clock_state != -1) clock_state = 2;
    Signal(main_task, 1UL << sig_ready);
}

static void clock_entry(void)
{
    ((struct Process *)FindTask(NULL))->pr_WindowPtr = (APTR)-1;
    clock_body();
}

static const char *cluster(const char *variable, char *room, LONG size)
{
    return GetVar((CONST_STRPTR)variable, (STRPTR)room, size, 0) > 0 ? room : NULL;
}

/* After the window and before the sound: CAMD opened, then the clock. Without camd.library nothing runs and MIDI
 * instruments are silent, as before. */
void midi_init(void)
{
    static char in_name[40], out_name[40];
    main_task = FindTask(NULL);
    midi_in_active = 1, midi_read_vol = 1, midi_kill_cc = 0;
    midi_ok = midi_open(&midi, PROGRAM_NAME, cluster("IlaMED.MidiIn", in_name, sizeof in_name),
                        cluster("IlaMED.MidiOut", out_name, sizeof out_name)) != 0;
    if (!midi_ok) return;
    main_port = CreateMsgPort();
    main_request = main_port ? (struct timerequest *)CreateIORequest(main_port, sizeof *main_request) : NULL;
    if (!main_request || OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)main_request, 0)) {
        if (main_request) DeleteIORequest((struct IORequest *)main_request);
        main_request = NULL;
        return;
    }
    TimerBase = main_request->tr_node.io_Device;
    midiout_init(&mo, app.mix.rate ? app.mix.rate : 44100);
    sig_ready = AllocSignal(-1);
    if (sig_ready < 0) return;
    clock_state = 0;
    SetSignal(0, 1UL << sig_ready);
    clock_proc = CreateNewProcTags(NP_Entry, (ULONG)clock_entry, NP_Name, (ULONG)"IlaMED MIDI clock", NP_Priority, 21,
                                   NP_StackSize, 8192, TAG_END);
    if (clock_proc) {
        while (clock_state == 0) Wait(1UL << sig_ready);
        if (clock_state != 1) clock_proc = NULL;
    }
    audio_lock();
    midi_attach();
    audio_unlock();
}

int midi_active(void) { return clock_proc != NULL; }
const char *midi_why(void) { return midi_ok ? NULL : midi.why ? midi.why : "MIDI is not available."; }

/* Before a song or one of its messages is freed (10xx messages are sent from the song's memory): the clock has
 * done the drop and is idle. */
void midi_sync(int drop)
{
    int n;
    if (!clock_proc) return;
    if (drop) { audio_lock(); midiout_flush(&mo); audio_unlock(); }
    Signal((struct Task *)clock_proc, 1UL << sig_new);
    for (n = 0; n < 50 && (mo.flush_req || mo.flushing || clock_busy); ++n) Delay(1);
}

/* Stop: OctaMED's Note Killing, also Bx 7B 00 on every channel. */
void midi_stop_notes(void)
{
    int ch;
    if (!clock_proc || !midi_kill_cc) return;
    audio_lock();
    for (ch = 0; ch < 16; ++ch) {
        const uint8_t m[3] = {(uint8_t)(0xb0 | ch), 0x7b, 0};
        midiout_player_cb(&mo, m, 3, 0);
    }
    audio_unlock();
    Signal((struct Task *)clock_proc, 1UL << sig_new);
}

void midi_send_now(const UBYTE *data, int len)
{
    if (!clock_proc || len < 1) return;
    audio_lock();
    midiout_player_cb(&mo, data, len, 0);
    audio_unlock();
    Signal((struct Task *)clock_proc, 1UL << sig_new);
}

/* Reset pitch and presets, or the full reset ($FF). */
void midi_reset(int full)
{
    if (!clock_proc) return;
    audio_lock();
    if (full) {
        static const uint8_t r = 0xff;
        midiout_player_cb(&mo, &r, 1, 0);
    } else player_midi_silence(&app.player, 1);
    audio_unlock();
    Signal((struct Task *)clock_proc, 1UL << sig_new);
}

void midi_shutdown(void)
{
    if (clock_proc) {
        audio_lock();
        player_midi_silence(&app.player, 0);
        app.player.midi_out = NULL;
        audio_unlock();
        Signal((struct Task *)clock_proc, 1UL << sig_new);
        Delay(5);                                   /* the note offs go */
        Signal((struct Task *)clock_proc, SIGBREAKF_CTRL_C);
        while (clock_state == 1) Wait(1UL << sig_ready);
        clock_proc = NULL;
    }
    if (sig_ready >= 0) { FreeSignal(sig_ready); sig_ready = -1; }
    if (midi_ok) { midi_close(&midi); midi_ok = 0; }
    if (main_request) { CloseDevice((struct IORequest *)main_request); DeleteIORequest((struct IORequest *)main_request); main_request = NULL; }
    if (main_port) { DeleteMsgPort(main_port); main_port = NULL; }
    TimerBase = NULL;
}

/* ---------------------------------------------------------------- in */
ULONG midi_in_signal(void) { return midi_ok && midi.signal_bit >= 0 ? 1UL << midi.signal_bit : 0; }

/* On the signal: every event that arrived. */
void midi_in_handle(void)
{
    struct MidiEvent e;
    while (midi_ok && midi_next(&midi, &e)) {
        UBYTE m[3];
        int note, vel, k, len;
        m[0] = e.status, m[1] = e.data1, m[2] = e.data2;
        if (e.status < 0x80 || e.status >= 0xf0) continue;           /* system messages: not used */
        len = (m[0] & 0xf0) == 0xc0 || (m[0] & 0xf0) == 0xd0 ? 2 : 3;
        if (midi_thru) midi_send_now(m, len);                         /* Send Out Input */
        if (!midi_in_active) continue;
        k = midiin_note(m, len, midi_in_ch, &note, &vel);
        if (k) block_midi_note(note, midiin_vel_to_vol(vel), k == 1);
    }
}
