/*
 * IlaMED MIDI plugin for Linux (ALSA sequencer) and Windows (winmm): moves
 * the bytes; IlaMED does the rest (MIDI instruments, commands, timing, note
 * entry; see docs/MANUAL.md).
 *
 * Linux: the clients "IlaMED" (port "MIDI out") and "IlaMED in" (port "MIDI
 * in") appear in the ALSA sequencer. At start the output is connected to the
 * first synth or MIDI port found (not "Midi Through") and every hardware MIDI
 * input is connected to the input; aconnect / qpwgraph can change that, and
 * the Activate button connects the output to the next port.
 * Windows: the output is the first MIDI out device (Activate: the next one);
 * every MIDI in device is opened.
 *
 * Build: make linux / make windows (plugins/hostmidi.so, hostmidi.dll).
 * License: GPL-2.0-or-later
 */
#include "../amiga/ila_plugin.h"
#include <stdio.h>
#include <string.h>

static const IlaHost *H;
static char port_name[160] = "none";
static int init(void);
static void cleanup(void);
static void activate(void);
static void midi_out(const unsigned char *msg, int len);
static const char *midi_port(void) { return port_name; }

static IlaPlugin plugin = {
    ILA_PLUGIN_MAGIC, ILA_PLUGIN_API,
#if defined(_WIN32)
    "MIDI (Windows)", "MIDI in and out through the Windows MIDI devices",
#else
    "MIDI (ALSA)", "MIDI in and out through the ALSA sequencer",
#endif
    init, cleanup, activate, 0, 0, 0,
    midi_out, midi_port
};

ILA_PLUGIN_EXPORT const IlaPlugin *ila_plugin_entry(const IlaHost *host)
{
    if (!host || host->api_version < 2) return 0;      /* needs IlaMED's MIDI (API 2) */
    H = host;
    return &plugin;
}

#if defined(_WIN32)
/* ---------------- Windows: winmm ---------------- */
#include <windows.h>
#include <mmsystem.h>

#define MAX_IN 16
static HMIDIOUT hout;
static HMIDIIN hin[MAX_IN];
static int nin, out_dev = -1;

static void CALLBACK in_cb(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    unsigned char b[3];
    (void)h; (void)inst; (void)p2;
    if (msg != MIM_DATA) return;
    b[0] = (unsigned char)(p1 & 0xFF); b[1] = (unsigned char)((p1 >> 8) & 0x7F); b[2] = (unsigned char)((p1 >> 16) & 0x7F);
    if (b[0] >= 0x80 && b[0] < 0xF0) H->midi_in(b, ((b[0] & 0xF0) == 0xC0 || (b[0] & 0xF0) == 0xD0) ? 2 : 3);
}

static int open_out(int dev)
{
    MIDIOUTCAPSA caps;
    int n = (int)midiOutGetNumDevs();
    if (hout) { midiOutReset(hout); midiOutClose(hout); hout = 0; }
    if (!n) { out_dev = -1; snprintf(port_name, sizeof(port_name), "no MIDI out device"); return 0; }
    out_dev = dev % n;
    if (midiOutOpen(&hout, (UINT)out_dev, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { hout = 0; snprintf(port_name, sizeof(port_name), "cannot open MIDI out %d", out_dev); return 0; }
    if (midiOutGetDevCapsA((UINT_PTR)out_dev, &caps, sizeof(caps)) == MMSYSERR_NOERROR)
        snprintf(port_name, sizeof(port_name), "out: %s, %d inputs", caps.szPname, nin);
    return 1;
}

static int init(void)
{
    int i, n = (int)midiInGetNumDevs();
    for (i = 0; i < n && nin < MAX_IN; i++)
        if (midiInOpen(&hin[nin], (UINT)i, (DWORD_PTR)in_cb, 0, CALLBACK_FUNCTION) == MMSYSERR_NOERROR) { midiInStart(hin[nin]); nin++; }
    open_out(0);
    return 1;
}

static void cleanup(void)
{
    int i;
    for (i = 0; i < nin; i++) { midiInStop(hin[i]); midiInClose(hin[i]); }
    nin = 0;
    if (hout) { midiOutReset(hout); midiOutClose(hout); hout = 0; }
}

static void activate(void) { open_out(out_dev + 1); H->status(port_name); }

static void midi_out(const unsigned char *msg, int len)
{
    if (!hout || len < 1) return;
    if (len <= 3 && msg[0] >= 0x80 && msg[0] < 0xF0)
        midiOutShortMsg(hout, (DWORD)msg[0] | (DWORD)(len > 1 ? msg[1] : 0) << 8 | (DWORD)(len > 2 ? msg[2] : 0) << 16);
    else {
        MIDIHDR h;
        memset(&h, 0, sizeof(h));
        h.lpData = (LPSTR)msg; h.dwBufferLength = (DWORD)len;
        if (midiOutPrepareHeader(hout, &h, sizeof(h)) != MMSYSERR_NOERROR) return;
        if (midiOutLongMsg(hout, &h, sizeof(h)) == MMSYSERR_NOERROR)
            while (!(h.dwFlags & MHDR_DONE)) Sleep(1);
        midiOutUnprepareHeader(hout, &h, sizeof(h));
    }
}

#else
/* ---------------- Linux: ALSA sequencer ---------------- */
#include <alsa/asoundlib.h>
#include <pthread.h>

static snd_seq_t *sout, *sin_;
static int out_port = -1, in_port = -1;
static snd_midi_event_t *enc, *dec;
static pthread_t in_thr;
static volatile int in_run;
static int dest_client = -1, dest_port = -1;

/* a port we may send to: writable, subscribable, not ours, not System / Midi Through */
static int good_dest(snd_seq_port_info_t *pi, snd_seq_client_info_t *ci)
{
    unsigned cap = snd_seq_port_info_get_capability(pi);
    int c = snd_seq_port_info_get_client(pi);
    if (!(cap & SND_SEQ_PORT_CAP_WRITE) || !(cap & SND_SEQ_PORT_CAP_SUBS_WRITE) || (cap & SND_SEQ_PORT_CAP_NO_EXPORT)) return 0;
    if (c == 0 || c == snd_seq_client_id(sout) || c == snd_seq_client_id(sin_)) return 0;
    if (strstr(snd_seq_client_info_get_name(ci), "Midi Through")) return 0;
    return 1;
}

/* connect the output to the next port after (client, port); -1 = the first one */
static void connect_next(void)
{
    snd_seq_client_info_t *ci;
    snd_seq_port_info_t *pi;
    int first_c = -1, first_p = -1, found = 0, pass;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    if (dest_client >= 0) snd_seq_disconnect_to(sout, out_port, dest_client, dest_port);
    for (pass = 0; pass < 1 && !found; pass++) {
        snd_seq_client_info_set_client(ci, -1);
        while (snd_seq_query_next_client(sout, ci) >= 0) {
            int c = snd_seq_client_info_get_client(ci);
            snd_seq_port_info_set_client(pi, c);
            snd_seq_port_info_set_port(pi, -1);
            while (snd_seq_query_next_port(sout, pi) >= 0) {
                int p = snd_seq_port_info_get_port(pi);
                if (!good_dest(pi, ci)) continue;
                if (first_c < 0) { first_c = c; first_p = p; }
                if (dest_client < 0 || c > dest_client || (c == dest_client && p > dest_port)) {
                    if (!found) { found = 1; dest_client = c; dest_port = p; snprintf(port_name, sizeof(port_name), "IlaMED -> %s (%d:%d)", snd_seq_port_info_get_name(pi), c, p); }
                }
            }
        }
    }
    if (!found && first_c >= 0 && dest_client >= 0) {      /* wrap around */
        snd_seq_port_info_t *q;
        snd_seq_port_info_alloca(&q);
        dest_client = first_c; dest_port = first_p; found = 1;
        if (snd_seq_get_any_port_info(sout, first_c, first_p, q) >= 0)
            snprintf(port_name, sizeof(port_name), "IlaMED -> %s (%d:%d)", snd_seq_port_info_get_name(q), first_c, first_p);
    }
    if (!found) { dest_client = dest_port = -1; snprintf(port_name, sizeof(port_name), "IlaMED (no synth or MIDI port found: connect one with aconnect)"); return; }
    if (snd_seq_connect_to(sout, out_port, dest_client, dest_port) < 0) snprintf(port_name, sizeof(port_name), "IlaMED (cannot connect to %d:%d)", dest_client, dest_port);
}

/* every hardware MIDI input goes to our input port */
static void connect_inputs(void)
{
    snd_seq_client_info_t *ci;
    snd_seq_port_info_t *pi;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(sin_, ci) >= 0) {
        int c = snd_seq_client_info_get_client(ci);
        if (c == 0 || c == snd_seq_client_id(sout) || c == snd_seq_client_id(sin_)) continue;
        snd_seq_port_info_set_client(pi, c);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(sin_, pi) >= 0) {
            unsigned cap = snd_seq_port_info_get_capability(pi), type = snd_seq_port_info_get_type(pi);
            if ((cap & SND_SEQ_PORT_CAP_READ) && (cap & SND_SEQ_PORT_CAP_SUBS_READ) && (type & SND_SEQ_PORT_TYPE_HARDWARE))
                snd_seq_connect_from(sin_, in_port, c, snd_seq_port_info_get_port(pi));
        }
    }
}

static void *in_main(void *ud)
{
    (void)ud;
    while (in_run) {
        snd_seq_event_t *ev = NULL;
        struct pollfd pfd[4];
        int n = snd_seq_poll_descriptors(sin_, pfd, 4, POLLIN);
        if (poll(pfd, (nfds_t)n, 100) <= 0) continue;
        while (snd_seq_event_input(sin_, &ev) >= 0 && ev) {
            unsigned char b[16];
            long k = snd_midi_event_decode(dec, b, sizeof(b), ev);
            if (k > 0 && b[0] >= 0x80 && b[0] < 0xF0) H->midi_in(b, (int)(k > 3 ? 3 : k));
            ev = NULL;
        }
    }
    return NULL;
}

static int init(void)
{
    if (snd_seq_open(&sout, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) return 0;
    if (snd_seq_open(&sin_, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) { snd_seq_close(sout); sout = NULL; return 0; }
    snd_seq_set_client_name(sout, "IlaMED");
    snd_seq_set_client_name(sin_, "IlaMED in");
    out_port = snd_seq_create_simple_port(sout, "MIDI out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                          SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    in_port = snd_seq_create_simple_port(sin_, "MIDI in", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                         SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (out_port < 0 || in_port < 0 || snd_midi_event_new(65536, &enc) < 0 || snd_midi_event_new(256, &dec) < 0) { cleanup(); return 0; }
    snd_midi_event_no_status(dec, 1);                      /* full status bytes on every message */
    connect_next();
    connect_inputs();
    in_run = 1;
    if (pthread_create(&in_thr, NULL, in_main, NULL)) in_run = 0;
    return 1;
}

static void cleanup(void)
{
    if (in_run) { in_run = 0; pthread_join(in_thr, NULL); }
    if (enc) { snd_midi_event_free(enc); enc = NULL; }
    if (dec) { snd_midi_event_free(dec); dec = NULL; }
    if (sout) { snd_seq_close(sout); sout = NULL; }
    if (sin_) { snd_seq_close(sin_); sin_ = NULL; }
}

static void activate(void) { connect_next(); H->status(port_name); }

/* IlaMED's MIDI clock thread: one complete message (a 10xx message may hold several, SysEx too) */
static void midi_out(const unsigned char *msg, int len)
{
    long i = 0;
    if (!sout || len < 1) return;
    snd_midi_event_reset_encode(enc);
    while (i < len) {
        snd_seq_event_t ev;
        long k;
        snd_seq_ev_clear(&ev);
        k = snd_midi_event_encode(enc, msg + i, len - i, &ev);
        if (k <= 0) break;
        i += k;
        if (ev.type == SND_SEQ_EVENT_NONE) continue;
        snd_seq_ev_set_source(&ev, out_port);
        snd_seq_ev_set_subs(&ev);
        snd_seq_ev_set_direct(&ev);
        snd_seq_event_output_direct(sout, &ev);
    }
}
#endif
