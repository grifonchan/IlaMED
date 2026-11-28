/*
 * IlaMED desktop - MIDI: the clock thread that sends the player's MIDI
 * messages when they are due (core/midiq.h) and MIDI input from the plugins
 * (note entry, preview, Read Volume / Key-Up's, input channel, thru).
 * The bytes go through a plugin (plugins/hostmidi.c: ALSA sequencer on
 * Linux, winmm on Windows). Same behaviour as amiga/midi.c.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "midiq.h"
#include <string.h>

static MidiOut mo;
static SDL_Thread *clock_thr;
static SDL_Semaphore *sem_new;
static SDL_AtomicInt quit_clock, clock_busy;
static SDL_Mutex *in_lock;

static uint32_t now_us(void) { return (uint32_t)(SDL_GetTicksNS() / 1000); }
static void wake(void) { if (sem_new) SDL_SignalSemaphore(sem_new); }

static void player_cb(void *ud, const uint8_t *msg, int len, uint32_t frame)
{
    midiout_player_cb(ud, msg, len, frame);
    wake();
}

void midi_attach(void)
{
    app.player.midi_out = clock_thr ? player_cb : NULL;
    app.player.midi_ud = &mo;
}

void midi_render_begin(uint32_t latency_frames) { if (clock_thr) midiout_render_begin(&mo, now_us(), latency_frames); }
void midi_render_end(void) { if (clock_thr) midiout_render_end(&mo); }

static int SDLCALL clock_main(void *ud)
{
    (void)ud;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    while (!SDL_GetAtomicInt(&quit_clock)) {
        MidiQEv ev;
        int32_t wait = -1;
        SDL_SetAtomicInt(&clock_busy, 1);
        while (midiout_next(&mo, now_us(), &ev, &wait)) plugins_midi_out(ev.data ? ev.data : ev.msg, (int)ev.len);
        SDL_SetAtomicInt(&clock_busy, 0);
        if (wait < 0) SDL_WaitSemaphoreTimeout(sem_new, 100);
        else if (wait > 2000) SDL_WaitSemaphoreTimeout(sem_new, (wait - 1000) / 1000);
        else SDL_DelayPrecise((Uint64)wait * 1000);
    }
    return 0;
}

/* after plugins_load(), before audio_open() */
void midi_init(void)
{
    in_lock = SDL_CreateMutex();
    if (!plugins_midi_count()) return;
    midiout_init(&mo, app.rate);
    sem_new = SDL_CreateSemaphore(0);
    SDL_SetAtomicInt(&quit_clock, 0);
    if (sem_new) clock_thr = SDL_CreateThread(clock_main, "IlaMED MIDI clock", NULL);
    app_lock(); midi_attach(); app_unlock();
}

void midi_sync(int drop)
{
    int n;
    if (!clock_thr) return;
    if (drop) { app_lock(); midiout_flush(&mo); app_unlock(); }     /* e.g. a message is deleted */
    wake();
    for (n = 0; n < 100 && (mo.flush_req || mo.flushing || SDL_GetAtomicInt(&clock_busy)); n++) SDL_Delay(1);
}

void midi_stop_notes(void)
{
    int ch;
    if (!clock_thr || !app.midi_kill_cc) return;
    app_lock();
    for (ch = 0; ch < 16; ch++) { uint8_t m[3] = { (uint8_t)(0xB0 | ch), 0x7B, 0 }; midiout_player_cb(&mo, m, 3, 0); }
    app_unlock();
    wake();
}

void midi_reset(int full)
{
    if (!clock_thr) return;
    app_lock();
    if (full) { static const uint8_t r = 0xFF; midiout_player_cb(&mo, &r, 1, 0); }
    else player_midi_silence(&app.player, 1);
    app_unlock();
    wake();
}

void midi_send_now(const uint8_t *data, int len)
{
    if (!clock_thr || len < 1) return;
    app_lock(); midiout_player_cb(&mo, data, len, 0); app_unlock();
    wake();
}

int midi_active(void) { return clock_thr != NULL; }

void midi_shutdown(void)
{
    if (clock_thr) {
        app_lock(); player_midi_silence(&app.player, 0); app.player.midi_out = NULL; app_unlock();
        wake();
        SDL_Delay(20);                                /* let the note offs go */
        SDL_SetAtomicInt(&quit_clock, 1);
        wake();
        SDL_WaitThread(clock_thr, NULL);
        clock_thr = NULL;
    }
    if (sem_new) { SDL_DestroySemaphore(sem_new); sem_new = NULL; }
}

/* ---------------- in ---------------- */
#define INQ 256
static uint8_t inq[INQ][3];
static uint32_t in_wr, in_rd;

/* host->midi_in: any thread */
void midi_in_put(const unsigned char *msg, int len)
{
    if (len < 1 || msg[0] < 0x80 || msg[0] >= 0xF0 || !in_lock) return;
    SDL_LockMutex(in_lock);
    if (in_wr - in_rd < INQ) {
        inq[in_wr & (INQ - 1)][0] = msg[0];
        inq[in_wr & (INQ - 1)][1] = len > 1 ? msg[1] : 0;
        inq[in_wr & (INQ - 1)][2] = len > 2 ? msg[2] : 0;
        in_wr++;
    }
    SDL_UnlockMutex(in_lock);
}

/* main loop, every frame */
void midi_in_handle(void)
{
    for (;;) {
        uint8_t m[3];
        int note, vel, k, len, got = 0;
        if (!in_lock) return;
        SDL_LockMutex(in_lock);
        if (in_rd != in_wr) { memcpy(m, inq[in_rd & (INQ - 1)], 3); in_rd++; got = 1; }
        SDL_UnlockMutex(in_lock);
        if (!got) return;
        len = (m[0] & 0xF0) == 0xC0 || (m[0] & 0xF0) == 0xD0 ? 2 : 3;
        if (app.midi_thru) midi_send_now(m, len);            /* Send Out Input (copied: len <= 3) */
        if (!app.midi_in_active) continue;
        k = midiin_note(m, len, app.midi_in_ch, &note, &vel);
        if (k) editor_midi_note(note, midiin_vel_to_vol(vel), k == 1);
    }
}
