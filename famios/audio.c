/* IlaMED for FamiOS - the sound: IlaMED's player and mixer (core/) played through core_asio, FamiOS's one sound
 * output (AHI at 16 bits, or the Amiga's Paula straight when AHI is not there or does not answer).
 *
 * core_asio calls render() in a sound process of its own for every block. render() takes the same semaphore the
 * window takes to change the song, as the AmigaOS version's audio process does, and tells the window (a signal)
 * when the play position moved, so that the editor follows it.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include <proto/exec.h>
#include "core/core.h"
#include "core/core_asio.h"
#include "ilamed.h"
#include "ila_libc.h"

enum { BLOCK_FRAMES = 1024, MIX_CHUNK = 1024, ASKED_RATE = 44100, SOUND_STACK = 32768 };

static struct Asio asio;
static struct SignalSemaphore lock;
static volatile int ready;               /* the mixer and the player are set: render may call them */
static int started;
static struct Task *window_task;
static LONG position_bit = -1;
static int last_row = -1, last_block = -1, last_seq = -1;   /* the sound process's own */
static char words[96];

static void render(WORD *to, ULONG frames, void *data)
{
    (void)data;
    if (!ready) {
        bytes_fill(to, 0, frames * 4);
        return;
    }
    ObtainSemaphore(&lock);
    while (frames) {
        const ULONG n = frames > MIX_CHUNK ? MIX_CHUNK : frames;
        midi_render_begin(frames);                       /* heard after the block now playing */
        player_render(&app.player, (int16_t *)to, n);
        midi_render_end();
        to += n * 2;
        frames -= n;
    }
    ReleaseSemaphore(&lock);
    if (app.player.vis_row != last_row || app.player.vis_block != last_block || app.player.vis_seq != last_seq) {
        last_row = app.player.vis_row, last_block = app.player.vis_block, last_seq = app.player.vis_seq;
        if (window_task && position_bit >= 0) Signal(window_task, 1UL << position_bit);
    }
}

/* The sound output, the mixer and what hangs on them: also what audio_switch starts again. */
static int audio_up(int paula_only, const char **why)
{
    ULONG rate = ASKED_RATE;
    char *p;
    *why = NULL;
    bytes_fill(&asio, 0, sizeof asio);
    asio.stack = SOUND_STACK;
    if (asio_start(&asio, ASKED_RATE, BLOCK_FRAMES, paula_only ? ASIO_PAULA_ONLY : 0, render, NULL)) {
        started = 1;
        rate = asio.rate;
    } else *why = asio.why ? asio.why : "No sound output could be opened.";
    /* The mixer at the rate the sound plays at (Paula's is lower than the one asked). */
    if (!mixer_init(&app.mix, rate, MIX_CHUNK)) {
        if (started) asio_stop(&asio);
        started = 0;
        *why = "There is not enough memory for the mixer.";
        return 0;
    }
    player_init(&app.player, app.song, &app.mix);
    midi_init();
    plugins_attach();
    ready = 1;
    if (!started) p = add_text(words, "No sound");
    else {
        p = add_text(words, asio.output == ASIO_PAULA ? "Paula, " : "AHI, ");
        p = add_text(add_number(p, asio.rate), " Hz");
    }
    return 1;
}

static void audio_down(void)
{
    chiplab_leave();                 /* the lab's stream leaves the mixer */
    midi_shutdown();                 /* the note offs go, then the clock ends */
    if (started) asio_stop(&asio);
    started = 0;
    if (ready) {
        ready = 0;
        mixer_free(&app.mix);
    }
}

int audio_begin(int paula_only, const char **why)
{
    InitSemaphore(&lock);
    window_task = FindTask(NULL);
    position_bit = AllocSignal(-1);
    return audio_up(paula_only, why);
}

/* Paula or AHI from now on, without a restart: playing stops, the sound ends and starts again on the other output
 * (the rate is not the same), the mixer's settings are given back. Returns the reason when it did not work. */
const char *audio_switch(int paula_only, int interp)
{
    const char *why;
    play_stop();
    audio_down();
    if (!audio_up(paula_only, &why)) return why;
    app.mix.interp = interp;
    audio_song_mix();
    return started ? NULL : why;
}

void audio_end(void)
{
    audio_down();
    if (position_bit >= 0) FreeSignal(position_bit);
    position_bit = -1;
}

void audio_lock(void) { ObtainSemaphore(&lock); }
void audio_unlock(void) { ReleaseSemaphore(&lock); }
ULONG audio_signal(void) { return position_bit >= 0 ? 1UL << position_bit : 0; }
int audio_running(void) { return started && asio.running; }

const char *audio_words(void)
{
    /* core_asio may leave AHI for Paula by itself while playing: said as it is now */
    if (started) {
        char *p = add_text(words, asio.output == ASIO_PAULA ? "Paula, " : "AHI, ");
        add_text(add_number(p, asio.rate), " Hz");
    }
    return words;
}

void audio_song_mix(void)
{
    Song *const s = app.song;
    audio_lock();
    app.mix.master = s->master_vol;
    app.mix.gain = s->mix_gain ? s->mix_gain : 100;
    mixer_set_echo_levels(&app.mix, s->echo_level, s->echo_fb, s->echo_fir);
    mixer_set_echo(&app.mix, s->echo_type, s->echo_depth, s->echo_ms);
    mixer_set_med_sep(&app.mix, s->med_sep);
    audio_unlock();
}

void instrument_silence(LONG i)
{
    const Instrument *const in = &app.song->instr[i];
    LONG v, w;
    player_stop_instr(&app.player, (int)i);
    for (v = 0; v < MIX_VOICES; ++v) {
        const int16_t *const data = app.mix.v[v].data;
        if (!app.mix.v[v].active || !data) continue;
        if (data == in->smp.data) mixer_stop(&app.mix, (int)v);
        else if (in->synth)
            for (w = 1; w < in->synth->nwaves && w < MEDSYN_MAX_WAVES; ++w)
                if (data == in->synth->wave[w]) { mixer_stop(&app.mix, (int)v); break; }
    }
}

/* Another song of the project: the player stops and starts again on it (the blocks, the sequence and the settings
 * are swapped under the lock; the instruments are the same). */
int audio_select_song(int idx)
{
    LONG v;
    int ok;
    midi_sync(0);
    audio_lock();
    player_stop(&app.player);
    for (v = 0; v < MIX_VOICES; ++v) mixer_stop(&app.mix, (int)v);
    ok = song_select(app.song, idx);
    player_init(&app.player, app.song, &app.mix);
    midi_attach();
    plugins_attach();
    audio_unlock();
    return ok;
}

void audio_set_song(Song *song)
{
    LONG v;
    midi_sync(0);                    /* the MIDI clock no longer points into the old song */
    audio_lock();
    player_stop(&app.player);
    for (v = 0; v < MIX_VOICES; ++v) mixer_stop(&app.mix, (int)v);   /* the preview's voices too */
    app.song = song;
    player_init(&app.player, song, &app.mix);
    midi_attach();
    plugins_attach();
    audio_unlock();
}

/* Play Song starts from the beginning; the Sequence view's Play from the selected position (play_from) */
static void play_at(PlayMode mode, int position)
{
    vged_stop();
    freeze_chip_instruments();
    audio_lock();
    if (mode == PLAY_SONG) player_start(&app.player, PLAY_SONG, position, 0, 0);
    else player_start(&app.player, PLAY_BLOCK, 0, (int)app.cur_block, 0);
    audio_unlock();
    say(mode == PLAY_SONG ? "Playing the song." : "Playing the block.");
    if (!started) say2("Playing without sound: ", words);
    draw_tools();
}

void play(PlayMode mode) { play_at(mode, 0); }
void play_from(int position) { play_at(PLAY_SONG, position); }

/* From where Stop left off, keeping the tempo; from the cursor when nothing was stopped (OctaMED's Continue). */
void play_continue(void)
{
    if (app.player.mode != PLAY_STOP) return;
    freeze_chip_instruments();
    audio_lock();
    if (!player_continue(&app.player)) player_start(&app.player, PLAY_SONG, (int)app.cur_seq, 0, (int)app.cur_row);
    audio_unlock();
    say("Playing on from where it stopped.");
    draw_tools();
}

/* The block in the editor in a loop, from the cursor's row (OctaMED's Cont Block). */
void play_continue_block(void)
{
    vged_stop();
    freeze_chip_instruments();
    audio_lock();
    player_start(&app.player, PLAY_BLOCK, 0, (int)app.cur_block, (int)app.cur_row);
    audio_unlock();
    say("Playing the block from the cursor's row.");
    draw_tools();
}

void play_stop(void)
{
    vged_stop();
    audio_lock();
    player_stop(&app.player);
    player_jam_silence(&app.player);      /* the notes of the keys too, which play on until Stop */
    audio_unlock();
    midi_stop_notes();
    say("Stopped.");
    draw_tools();
}

int playing(void) { return app.player.mode != PLAY_STOP; }

void jam_note(LONG voice, LONG note)
{
    audio_lock();
    player_jam(&app.player, MIX_JAM + (int)voice, (int)app.cur_instr, (int)note);
    audio_unlock();
}

/* A note key let go: its note stops only with Keys play like a synth; else it plays on to its end, or in its loop */
void jam_off(LONG voice)
{
    audio_lock();
    player_jam_release(&app.player, MIX_JAM + (int)voice);
    audio_unlock();
}

int preview_sounding(void)
{
    LONG v;
    for (v = MIX_JAM; v < MIX_JAM + 4; ++v) if (app.mix.v[v].active) return 1;      /* the keys' voices and the audition */
    return 0;
}

void preview_stop(void)
{
    audio_lock();
    player_jam_silence(&app.player);
    audio_unlock();
}

/* A chip instrument plays its sample; one without it (or with its patch changed) is rendered first, as the AmigaOS
 * version does before playing. The render runs outside the lock, into a copy, and is put in place under it. */
void freeze_chip_instruments(void)
{
    static Instrument copy;
    LONG i;
    for (i = 1; i <= MAX_INSTR; ++i) {
        Instrument *const in = &app.song->instr[i];
        if (in->type != INST_CHIP || (!in->chip_dirty && in->smp.data)) continue;
        copy = *in;
        copy.smp.data = NULL;          /* the render must not free the live sample */
        copy.synth = NULL;
        if (!instr_render_chip(&copy, app.mix.rate, 1)) continue;  
        history_drop_sample(i);
        audio_lock();
        instrument_silence(i);
        ila_free(in->smp.data);
        in->smp = copy.smp;
        in->chip_dirty = 0;
        audio_unlock();
        history_settle(CHANGED_SAMPLE, i);
    }
}
