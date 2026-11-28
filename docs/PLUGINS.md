# IlaMED plugins (API version 2)

A plugin is an AmigaOS executable with the extension `.ilp`, placed in `PROGDIR:plugins/` (the `plugins` drawer next to IlaMED).

## Loading

- At start-up IlaMED loads every plugin with `LoadSeg()` and calls the code at the start of its first hunk:

  ```c
  const IlaPlugin *ila_plugin_entry(const IlaHost *host);
  ```

- Each plugin that loads gets an item in the **Plugins** menu.
- The full definitions are in [`amiga/ila_plugin.h`](../amiga/ila_plugin.h).
- A complete example is [`plugins/metronome.c`](../plugins/metronome.c); the MIDI driver [`plugins/camdmidi.c`](../plugins/camdmidi.c) is another. Build them with `make plugins`.

## Linux and Windows

The desktop version uses the same API and the same header. A plugin is a shared library exporting `ila_plugin_entry` (mark it with `ILA_PLUGIN_EXPORT`), placed in the `plugins` folder next to the program or in the settings folder:

    gcc -O2 -fPIC -shared -fvisibility=hidden -o plugins/myplugin.so myplugin.c                 # Linux
    x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o plugins/myplugin.dll myplugin.c         # Windows

The C library may be used there. `on_tick()` runs in the SDL audio thread (same rules: keep it short); `signals` and `on_signal` are not used. Instead of the Plugins menu there is a Plugins window with an Activate button per plugin. `make linux` / `make windows` also build the metronome and the MIDI driver (`hostmidi`).

## Writing a plugin (Amiga)

- **Compiler flags**: build with `-nostartfiles -nostdlib -fno-toplevel-reorder`, linking only `-lgcc`. There is no C library and no startup code.
- **Entry point**: put the one-line assembler stub from the example at the top of the file, so the entry is the first code in the hunk.
- **Refusing to load**: return `NULL` from the entry, or `0` from `init()`.
- **Threading**:
  - `on_tick(tick, row)` runs in the **audio process** on every player tick. Keep it short: no DOS calls, no windows, no memory allocation.
  - The host functions `note_on` and `note_off` are safe to call from there.
  - Everything else (`activate`, `on_signal`, `init`, `cleanup` and the other host functions) runs in the GUI task.
- **Signals**: set `signals` to a signal mask you own (for example from a MsgPort). IlaMED adds it to the mask its main loop waits on, and calls `on_signal()` when one of those signals arrives. The camd plugin uses this for MIDI input.
- **Versioning**: check `host->api_version`, and set `api_version` to the version you were built for. New versions only append fields: IlaMED reads the version 2 fields of a plugin only when its `api_version` is 2 or more, so version 1 plugins keep working.

## Host functions (v1)

| Function | Context | Purpose |
|---|---|---|
| `note_on(voice, instr, note, vol)` | any | Plays a note on preview voice 0-3. |
| `note_off(voice)` | any | Stops a preview voice. |
| `status(text)` | GUI | Writes a message in the status line. |
| `song_info(&info)` | GUI | Fills a snapshot: tempo, cursor, current instrument, octave, play state. |
| `put_note(row, track, note, instr, cmd, arg)` | GUI | Writes a cell of the current block. |
| `refresh()` | GUI | Redraws the windows after edits. |
| `play(song)` / `stop()` | GUI | Transport control. |
| `midi_in(msg, len)` (v2) | any task / thread | Passes one message received from MIDI in. IlaMED queues it for the GUI task and does the rest (Input Active, input channel, note entry, Read Volume, Read Key-Up's, Send Out Input). System messages and SysEx are ignored. |

## MIDI (version 2)

IlaMED plays MIDI instruments itself (notes, OctaMED's MIDI commands, program changes, note offs, timing) and handles MIDI input. A MIDI plugin is only the driver that moves bytes. Two fields are appended to `IlaPlugin`:

| Field | Context | Purpose |
|---|---|---|
| `midi_out(msg, len)` | IlaMED's MIDI clock process / thread | Sends one complete message now. Running status is never used. A message from a `10xx` command may be longer: SysEx, or several messages in a row. Send it and return: no windows, no DOS, no waiting for the user. Leave it NULL for an input-only plugin. |
| `midi_port()` | GUI | Optional: the name of the port in use, shown in the MIDI window. |

IlaMED calls `midi_out` when each message is due: it is stamped with the time its audio buffer will be heard, and the clock process sends it then, at priority 21 on the Amiga. If several plugins have `midi_out`, each one gets every message.

Drivers shipped with IlaMED (also examples):

- `plugins/camdmidi.c` — Amiga, camd.library: `PutMidi` / `ParseMidi` on the `out.0` cluster, `GetMidi` on `in.0` through `signals` / `on_signal`. Override the clusters with `SetEnv SAVE IlaMED/camd_out out.1` and `IlaMED/camd_in in.1`.
- `plugins/hostmidi.c` — Linux (ALSA sequencer, input on its own thread) and Windows (winmm, input through its callback). Built by `make linux` / `make windows`.
