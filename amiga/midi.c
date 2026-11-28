/*
 * IlaMED - MIDI on AmigaOS: the clock process that sends the player's MIDI
 * messages when they are due (core/midiq.h), and MIDI input from the
 * plugins (note entry, preview, Read Volume / Key-Up's, input channel, thru).
 *
 * The MIDI bytes themselves go through a plugin (plugins/camdmidi.c uses
 * camd.library). Without a plugin that has midi_out nothing here runs and
 * MIDI instruments are silent.
 *
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include "midiq.h"
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <devices/timer.h>
#include <dos/dostags.h>
#include <string.h>

struct Device *TimerBase;
static struct timerequest *treq_main;     /* opened by the main task: TimerBase for GetSysTime */
static struct MsgPort *tport_main;

static MidiOut mo;
static struct Process *clock_proc;
static struct Task *main_task;
static volatile int clock_state;          /* 0 starting, 1 running, 2 stopped, -1 failed */
static volatile int clock_busy;           /* sending a message (a long one may point into the song) */
static BYTE sig_new = -1;                 /* clock process: new messages */
static BYTE sig_in = -1;                  /* main task: MIDI input arrived */
static BYTE sig_ready = -1;

static uint32_t now_us(void)
{
    TimeVal_Type tv;
    GetSysTime(&tv);
    return tv.tv_secs * 1000000u + tv.tv_micro;
}

/* ---------------- out ---------------- */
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

void midi_render_begin(ULONG latency_frames)
{
    if (clock_proc) midiout_render_begin(&mo, now_us(), latency_frames);
}

void midi_render_end(void) { if (clock_proc) midiout_render_end(&mo); }

static void clock_body(void)
{
    struct MsgPort *port = CreateMsgPort();
    struct timerequest *tr = port ? (struct timerequest *)CreateIORequest(port, sizeof(*tr)) : NULL;
    BOOL topen = tr && OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)tr, 0) == 0;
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
        int32_t wait;
        ULONG sigs, mask = SIGBREAKF_CTRL_C | (1UL << sig_new);
        clock_busy = 1;
        while (midiout_next(&mo, now_us(), &ev, &wait))
            plugins_midi_out(ev.data ? ev.data : ev.msg, (int)ev.len);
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

/* after plugins_load(), before audio_start() */
void midi_init(void)
{
    main_task = FindTask(NULL);
    sig_in = AllocSignal(-1);
    if (!plugins_midi_count()) return;
    tport_main = CreateMsgPort();
    treq_main = tport_main ? (struct timerequest *)CreateIORequest(tport_main, sizeof(*treq_main)) : NULL;
    if (!treq_main || OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)treq_main, 0)) {
        if (treq_main) DeleteIORequest((struct IORequest *)treq_main);
        treq_main = NULL;
        return;
    }
    TimerBase = treq_main->tr_node.io_Device;
    midiout_init(&mo, app.mix.rate);
    sig_ready = AllocSignal(-1);
    if (sig_ready < 0) return;
    clock_state = 0;
    SetSignal(0, 1UL << sig_ready);
    clock_proc = CreateNewProcTags(NP_Entry, (ULONG)clock_entry, NP_Name, (ULONG)"IlaMED MIDI clock",
                                   NP_Priority, 21, NP_StackSize, 8192, TAG_END);
    if (clock_proc) {
        while (clock_state == 0) Wait(1UL << sig_ready);
        if (clock_state != 1) clock_proc = NULL;
    }
    ila_log("MIDI: %s", clock_proc ? "clock running" : "no clock process");
    app_lock(); midi_attach(); app_unlock();
}

/* wait until the clock has carried out the player's drop (player_stop) and is idle: before freeing
 * a song or one of its messages (10xx messages are sent from the song's memory) */
void midi_sync(BOOL drop)
{
    int n;
    if (!clock_proc) return;
    if (drop) { app_lock(); midiout_flush(&mo); app_unlock(); }     /* e.g. a message is deleted */
    Signal((struct Task *)clock_proc, 1UL << sig_new);
    for (n = 0; n < 50 && (mo.flush_req || mo.flushing || clock_busy); n++) Delay(1);
}

/* stop: OctaMED's "Note Killing": note offs (the player's), or also $Bx 7B 00 on every channel */
void midi_stop_notes(void)
{
    int ch;
    if (!clock_proc || !app.prefs.midi_kill_cc) return;
    app_lock();
    for (ch = 0; ch < 16; ch++) {
        uint8_t m[3] = { (uint8_t)(0xB0 | ch), 0x7B, 0 };
        midiout_player_cb(&mo, m, 3, 0);
    }
    app_unlock();
    Signal((struct Task *)clock_proc, 1UL << sig_new);
}

/* MIDI window: send a message now (data stays valid: deleting a message calls midi_sync first) */
void midi_send_now(const uint8_t *data, int len)
{
    if (!clock_proc || len < 1) return;
    app_lock(); midiout_player_cb(&mo, data, len, 0); app_unlock();
    Signal((struct Task *)clock_proc, 1UL << sig_new);
}

/* MIDI menu: Reset Pitch/Presets, Send MIDI Reset */
void midi_reset(BOOL full)
{
    if (!clock_proc) return;
    app_lock();
    if (full) { static const uint8_t r = 0xFF; midiout_player_cb(&mo, &r, 1, 0); }
    else player_midi_silence(&app.player, 1);
    app_unlock();
    Signal((struct Task *)clock_proc, 1UL << sig_new);
}

void midi_shutdown(void)
{
    if (clock_proc) {
        app_lock(); player_midi_silence(&app.player, 0); app.player.midi_out = NULL; app_unlock();
        Signal((struct Task *)clock_proc, 1UL << sig_new);
        Delay(5);                                    /* let the note offs go */
        Signal((struct Task *)clock_proc, SIGBREAKF_CTRL_C);
        while (clock_state == 1) Wait(1UL << sig_ready);
        clock_proc = NULL;
    }
    if (sig_ready >= 0) { FreeSignal(sig_ready); sig_ready = -1; }
    if (sig_in >= 0) { FreeSignal(sig_in); sig_in = -1; }
    if (treq_main) { CloseDevice((struct IORequest *)treq_main); DeleteIORequest((struct IORequest *)treq_main); treq_main = NULL; }
    if (tport_main) { DeleteMsgPort(tport_main); tport_main = NULL; }
    TimerBase = NULL;
}

/* ---------------- in ---------------- */
#define INQ 256
static uint8_t inq[INQ][3];
static volatile uint32_t in_wr, in_rd;

/* host->midi_in: any task */
void midi_in_put(const unsigned char *msg, int len)
{
    uint32_t w;
    if (len < 1 || msg[0] < 0x80 || msg[0] >= 0xF0) return;     /* system messages: ignored */
    Disable();                                       /* several plugins may feed it */
    w = in_wr;
    if (w - in_rd < INQ) {
        inq[w & (INQ - 1)][0] = msg[0];
        inq[w & (INQ - 1)][1] = len > 1 ? msg[1] : 0;
        inq[w & (INQ - 1)][2] = len > 2 ? msg[2] : 0;
        in_wr = w + 1;
    }
    Enable();
    if (sig_in >= 0) Signal(main_task, 1UL << sig_in);
}

ULONG midi_in_signal(void) { return sig_in >= 0 ? 1UL << sig_in : 0; }

/* main task, on midi_in_signal() */
void midi_in_handle(void)
{
    while (in_rd != in_wr) {
        uint8_t m[3];
        int note, vel, k, len;
        memcpy(m, inq[in_rd & (INQ - 1)], 3);
        in_rd++;
        len = (m[0] & 0xF0) == 0xC0 || (m[0] & 0xF0) == 0xD0 ? 2 : 3;
        if (app.prefs.midi_thru && clock_proc) {    /* Send Out Input */
            app_lock(); midiout_player_cb(&mo, m, len, 0); app_unlock();
            Signal((struct Task *)clock_proc, 1UL << sig_new);
        }
        if (!app.prefs.midi_in_active) continue;
        k = midiin_note(m, len, app.prefs.midi_in_ch, &note, &vel);
        if (k) editor_midi_note(note, midiin_vel_to_vol(vel), k == 1);
    }
}
