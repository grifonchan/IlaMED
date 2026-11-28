/*
 * IlaMED - MIDI out timing and MIDI in parsing, shared by the Amiga and desktop front ends.
 *
 * The player produces MIDI messages inside player_render(), a whole audio
 * buffer ahead of what is heard; each message carries its frame offset in
 * that buffer. MidiOut stamps them with the time the buffer will be heard
 * (now + output latency + offset / rate) and queues them; the front end's MIDI
 * clock process / thread takes them out when due (midiout_next) and hands
 * them to the MIDI plugin. Messages produced outside player_render (keyboard
 * preview, stop) go to a second queue that is sent at once.
 *
 * Writers: the player callbacks, which always run under the front end's
 * player lock, so there is one writer at a time. Reader: the clock process.
 * Each index is only advanced by its owner; midiout_flush (on stop) only sets
 * a request that the reader carries out.
 *
 * License: GPL-2.0-or-later
 */
#ifndef ILA_MIDIQ_H
#define ILA_MIDIQ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIDIQ_SIZE 1024              /* power of two */

typedef struct {
    uint32_t due;                    /* host clock, microseconds (wraps) */
    uint32_t len;
    uint8_t  msg[3];
    const uint8_t *data;             /* len > 3: the song's message (10xx), sent from here */
} MidiQEv;

typedef struct {
    MidiQEv ev[MIDIQ_SIZE];
    volatile uint32_t wr, rd;
    volatile uint32_t dropped;       /* full queue */
} MidiQ;

void midiq_init(MidiQ *q);
int  midiq_put(MidiQ *q, uint32_t due, const uint8_t *msg, int len);   /* 0 = full; len > 3: msg is kept by pointer */
int  midiq_get(MidiQ *q, uint32_t now, MidiQEv *out);                  /* the next message due at or before now */
int32_t midiq_wait(const MidiQ *q, uint32_t now);                      /* us until the next one (-1 = empty, 0 = due) */

typedef struct {
    MidiQ    timed, now;
    uint32_t base_us;                /* when frame 0 of the buffer being rendered is heard */
    uint32_t rate;
    volatile int in_render;
    volatile int flush_req, flushing;
    volatile uint32_t flush_end;     /* timed.wr when the flush was asked */
} MidiOut;

void midiout_init(MidiOut *o, uint32_t rate);
/* around player_render: now_us = host clock, latency = frames between now and when this buffer is heard */
void midiout_render_begin(MidiOut *o, uint32_t now_us, uint32_t latency_frames);
void midiout_render_end(MidiOut *o);
/* Player.midi_out callback (ud = the MidiOut); msg NULL = midiout_flush */
void midiout_player_cb(void *ud, const uint8_t *msg, int len, uint32_t frame);
/* drop the messages queued so far and not sent yet, except the note offs (sent at once); the
 * player asks for it (msg NULL) in player_stop / player_start before its note offs. Writer side:
 * call it under the player lock */
void midiout_flush(MidiOut *o);
/* clock side: the next message to send now (1), or 0 and *wait_us = time to sleep (-1 = until new messages) */
int  midiout_next(MidiOut *o, uint32_t now_us, MidiQEv *ev, int32_t *wait_us);

/* MIDI in: a note message on input channel in_ch (1-16, 0 = all)? 1 = note on, 2 = note off
 * (note on with velocity 0 too), 0 = anything else. *note is the tracker note (MIDI 0 = C-1 = 1). */
int  midiin_note(const uint8_t *msg, int len, int in_ch, int *note, int *vel);
/* velocity 1-127 -> volume 1-64, the inverse of the player's 2 * vol - 1 */
int  midiin_vel_to_vol(int vel);

#ifdef __cplusplus
}
#endif

#endif
