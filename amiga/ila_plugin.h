/*
 * IlaMED plugin API (version 2)
 *
 * A plugin is an AmigaOS executable placed in PROGDIR:plugins/ with the
 * extension ".ilp". IlaMED loads it with LoadSeg() and calls the function
 * at the start of its first hunk:
 *
 *     const IlaPlugin *ila_plugin_entry(const IlaHost *host);
 *
 * (build with -nostartfiles so that this function is the first code in
 * the file; see plugins/metronome.c). Returning NULL refuses to load.
 *
 * Threading: on_tick() runs in the AUDIO process (keep it short, never
 * call dos.library or open windows there); every other callback runs in
 * the GUI task. Host functions marked [audio ok] may be called from
 * on_tick(); the others only from the GUI task.
 *
 * The API is versioned: a plugin must check host->api_version >= the
 * version it needs, and fill IlaPlugin.api_version with the version it
 * was written for. Future versions only append fields.
 *
 * Linux / Windows: the same API, built as a shared library (plugins/NAME.so
 * or NAME.dll next to the program) that exports ila_plugin_entry
 * (ILA_PLUGIN_EXPORT). There on_tick() runs in the SDL audio thread and
 * signals/on_signal are not used.
 *
 * MIDI (version 2): IlaMED itself plays MIDI instruments and handles MIDI
 * input (note entry, recording, Read Volume / Key-Up's, input channel); a
 * MIDI plugin is only the driver that moves bytes:
 *  - midi_out(msg, len): IlaMED calls it with one complete MIDI message
 *    (running status never used) at the time it must be sent. It runs in
 *    IlaMED's MIDI clock process / thread (not the GUI task, not the audio
 *    process): send the bytes and return, no windows, no DOS.
 *  - host->midi_in(msg, len): the plugin passes each received message
 *    (any task or thread; IlaMED queues it for the GUI task).
 * plugins/camdmidi.c (Amiga, camd.library) and plugins/hostmidi.c (Linux
 * ALSA sequencer, Windows winmm) are the drivers shipped with IlaMED.
 *
 * License: GPL-2.0-or-later (plugins are separate programs; they may use
 * any license compatible with being loaded by a GPL host)
 */
#ifndef ILA_PLUGIN_H
#define ILA_PLUGIN_H

#if defined(__amigaos__) || defined(AMIGA) || defined(__AMIGA__)
#include <exec/types.h>
#define ILA_PLUGIN_EXPORT
#else
#include <stdint.h>
#if defined(_WIN32)
typedef unsigned long ULONG;               /* 32 bits, the same as <windows.h> (plugins may include it) */
#define ILA_PLUGIN_EXPORT __declspec(dllexport)
#else
typedef uint32_t ULONG;
#define ILA_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif
#endif

#define ILA_PLUGIN_API 2
#define ILA_PLUGIN_MAGIC 0x494C5047UL      /* 'ILPG' */

struct IlaSongInfo {                       /* read-only snapshot */
    const char *name;
    int  tracks, bpm, tpl, lpb;
    int  cur_block, cur_row, cur_track, cur_instr, octave;
    int  playing;                          /* 0 stopped, 1 song, 2 block */
    int  play_block, play_row;
};

typedef struct IlaHost {
    ULONG api_version;
    /* [audio ok] play a note on preview voice 0-3 (instrument 1-255, note 1-96 C-1..B-8, volume 0-64) */
    void (*note_on)(int voice, int instr, int note, int volume);
    void (*note_off)(int voice);                                  /* [audio ok] */
    /* GUI task only */
    void (*status)(const char *text);
    void (*song_info)(struct IlaSongInfo *out);
    /* write a cell of the current block (row, track); note 0 = empty,
     * 0x80 = note off; returns 0 if out of range */
    int  (*put_note)(int row, int track, int note, int instr, int cmd, int arg);
    void (*refresh)(void);                 /* redraw the editor after put_note */
    void (*play)(int song);                /* 1 = song, 0 = block */
    void (*stop)(void);
    /* ---- version 2 ---- */
    /* [any task] a message received from MIDI in (note on/off, controllers...;
     * system messages are ignored) */
    void (*midi_in)(const unsigned char *msg, int len);
} IlaHost;

typedef struct IlaPlugin {
    ULONG magic;                           /* ILA_PLUGIN_MAGIC */
    ULONG api_version;                     /* ILA_PLUGIN_API the plugin was built for */
    const char *name;                      /* shown in the Plugins menu */
    const char *description;
    int  (*init)(void);                    /* after loading; 0 = failed (plugin is unloaded) */
    void (*cleanup)(void);                 /* before unloading */
    void (*activate)(void);                /* menu item chosen (toggle, open a window...) */
    void (*on_tick)(int tick, int row);    /* AUDIO process: every player tick while playing */
    ULONG signals;                         /* optional signal mask the GUI task should wait on */
    void (*on_signal)(ULONG sigs);         /* called by the GUI task when one of them arrives */
    /* ---- version 2 (read only if api_version >= 2) ---- */
    /* MIDI clock process / thread: send one MIDI message now; NULL = no MIDI out */
    void (*midi_out)(const unsigned char *msg, int len);
    const char *(*midi_port)(void);        /* GUI task: name of the port in use (shown in the MIDI window), may be NULL */
} IlaPlugin;

typedef const IlaPlugin *(*IlaPluginEntry)(const IlaHost *host);

#endif
