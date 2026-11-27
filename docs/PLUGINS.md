# IlaMED plugins (API version 1)

A plugin is an AmigaOS executable with the extension `.ilp`, placed in `PROGDIR:plugins/` (the `plugins` drawer next to IlaMED).

## Loading

- At start-up IlaMED loads every plugin with `LoadSeg()` and calls the code at the start of its first hunk:

  ```c
  const IlaPlugin *ila_plugin_entry(const IlaHost *host);
  ```

- Each plugin that loads gets an item in the **Plugins** menu.
- The full definitions are in [`amiga/ila_plugin.h`](../amiga/ila_plugin.h).
- A complete example is [`plugins/metronome.c`](../plugins/metronome.c). Build it with `make plugins`.

## Linux and Windows

The desktop version uses the same API and the same header. A plugin is a shared library exporting `ila_plugin_entry` (mark it with `ILA_PLUGIN_EXPORT`), placed in the `plugins` folder next to the program or in the settings folder:

    gcc -O2 -fPIC -shared -fvisibility=hidden -o plugins/myplugin.so myplugin.c                 # Linux
    x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o plugins/myplugin.dll myplugin.c         # Windows

The C library may be used there. `on_tick()` runs in the SDL audio thread (same rules: keep it short); `signals` and `on_signal` are not used. Instead of the Plugins menu there is a Plugins window with an Activate button per plugin. `make linux` / `make windows` also build the metronome.

## Writing a plugin (Amiga)

- **Compiler flags**: build with `-nostartfiles -nostdlib -fno-toplevel-reorder`, linking only `-lgcc`. There is no C library and no startup code.
- **Entry point**: put the one-line assembler stub from the example at the top of the file, so the entry is the first code in the hunk.
- **Refusing to load**: return `NULL` from the entry, or `0` from `init()`.
- **Threading**:
  - `on_tick(tick, row)` runs in the **audio process** on every player tick. Keep it short: no DOS calls, no windows, no memory allocation.
  - The host functions `note_on` and `note_off` are safe to call from there.
  - Everything else (`activate`, `on_signal`, `init`, `cleanup` and the other host functions) runs in the GUI task.
- **Signals**: set `signals` to a signal mask you own (for example from a MsgPort). IlaMED adds it to the mask its main loop waits on, and calls `on_signal()` when one of those signals arrives. A future MIDI plugin will use this for camd.library input.
- **Versioning**: check `host->api_version`, and set `api_version` to the version you were built for. New versions only append fields.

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
