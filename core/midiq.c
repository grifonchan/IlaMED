/* IlaMED - MIDI out timing and MIDI in parsing (see midiq.h). License: GPL-2.0-or-later */
#include "midiq.h"
#include <string.h>

void midiq_init(MidiQ *q) { memset(q, 0, sizeof(*q)); }

int midiq_put(MidiQ *q, uint32_t due, const uint8_t *msg, int len)
{
    uint32_t w = q->wr;
    MidiQEv *e;
    if (len < 1) return 0;
    if (w - q->rd >= MIDIQ_SIZE) { q->dropped++; return 0; }
    e = &q->ev[w & (MIDIQ_SIZE - 1)];
    e->due = due; e->len = (uint32_t)len;
    if (len <= 3) { memcpy(e->msg, msg, (size_t)len); e->data = NULL; }
    else e->data = msg;
    q->wr = w + 1;                   /* publish after the data (one writer at a time) */
    return 1;
}

int midiq_get(MidiQ *q, uint32_t now, MidiQEv *out)
{
    uint32_t r = q->rd;
    const MidiQEv *e;
    if (r == q->wr) return 0;
    e = &q->ev[r & (MIDIQ_SIZE - 1)];
    if ((int32_t)(now - e->due) < 0) return 0;
    *out = *e;
    q->rd = r + 1;
    return 1;
}

int32_t midiq_wait(const MidiQ *q, uint32_t now)
{
    int32_t d;
    if (q->rd == q->wr) return -1;
    d = (int32_t)(q->ev[q->rd & (MIDIQ_SIZE - 1)].due - now);
    return d < 0 ? 0 : d;
}

void midiout_init(MidiOut *o, uint32_t rate)
{
    memset(o, 0, sizeof(*o));
    o->rate = rate ? rate : 44100;
}

void midiout_render_begin(MidiOut *o, uint32_t now_us, uint32_t latency_frames)
{
    o->base_us = now_us + (uint32_t)((uint64_t)latency_frames * 1000000u / o->rate);
    o->in_render = 1;
}

void midiout_render_end(MidiOut *o) { o->in_render = 0; }

void midiout_player_cb(void *ud, const uint8_t *msg, int len, uint32_t frame)
{
    MidiOut *o = (MidiOut *)ud;
    if (!msg || len < 1) { midiout_flush(o); return; }     /* the player's "drop what is pending" */
    if (o->in_render) midiq_put(&o->timed, o->base_us + (uint32_t)((uint64_t)frame * 1000000u / o->rate), msg, len);
    else midiq_put(&o->now, 0, msg, len);
}

/* the writer marks how far to drop (what is queued now); the reader carries it out */
void midiout_flush(MidiOut *o) { o->flush_end = o->timed.wr; o->flush_req = 1; }

static int is_note_off(const MidiQEv *e)
{
    return e->len == 3 && !e->data && ((e->msg[0] & 0xF0) == 0x80 || ((e->msg[0] & 0xF0) == 0x90 && !e->msg[2]));
}

int midiout_next(MidiOut *o, uint32_t now_us, MidiQEv *ev, int32_t *wait_us)
{
    if (o->flush_req) { o->flushing = 1; o->flush_req = 0; }
    if (o->flushing) {
        /* what was not sent yet goes, except the note offs: they go now (no hanging notes) */
        while (o->timed.rd != o->flush_end) {
            const MidiQEv *e = &o->timed.ev[o->timed.rd & (MIDIQ_SIZE - 1)];
            o->timed.rd++;
            if (is_note_off(e)) { *ev = *e; return 1; }
        }
        o->flushing = 0;
    }
    if (o->now.rd != o->now.wr) { *ev = o->now.ev[o->now.rd & (MIDIQ_SIZE - 1)]; o->now.rd++; return 1; }
    if (midiq_get(&o->timed, now_us, ev)) return 1;
    *wait_us = midiq_wait(&o->timed, now_us);
    return 0;
}

int midiin_note(const uint8_t *msg, int len, int in_ch, int *note, int *vel)
{
    int st, ch;
    if (len < 3 || msg[0] < 0x80 || msg[0] >= 0xF0) return 0;
    st = msg[0] & 0xF0; ch = msg[0] & 15;
    if (in_ch && ch != in_ch - 1) return 0;
    if (st != 0x90 && st != 0x80) return 0;
    *note = (msg[1] & 0x7F) + 1;
    *vel = msg[2] & 0x7F;
    return st == 0x90 && *vel ? 1 : 2;
}

int midiin_vel_to_vol(int vel)
{
    int v = (vel + 1) / 2;
    return v < 1 ? 1 : v > 64 ? 64 : v;
}
