# IlaMED for FamiOS: notes

The fourth version of IlaMED, beside the AmigaOS 3.x (`amiga/`) and the Linux and Windows (`desktop/`) ones: the same
portable core (`core/`, compiled from there, unchanged) under FamiOS's shared shell, built with the FamiOS SDK
(version 2026-12-04.1720) and its toolchain (Bartman's m68k-amiga-elf GCC 15.1.0).

**State: runs on FamiOS** (a private copy of an installation, in a headless Amiberry); see "What was tested".

## Building

    export FAMIOS_SDK=/path/to/FamiOS_SDK      # the toolchain is FAMIOS_TOOLCHAIN, or "toolchain" beside the SDK
    make -C famios                             # famios/build/IlaMED, the Amiga executable
    make -C famios conform check-relocs        # the SDK's contract check; no PC-relative relocations
    make -C famios lint                        # the front end once more with warnings on
    sh famios/tests/run_host_tests.sh          # (from famios/) host test of the C library layer, needs gcc -m32

On Linux the SDK's toolchain (Windows .exe files) runs under `wine`; the Makefile uses a wine prefix of its own in
`build/wine` (about 400 MB, made once) unless `WINEPREFIX` is set. Python 3 runs the SDK's two build tools.

The Makefile does what the SDK's `build.ps1` does, with its flags unchanged, in its `FPU881` form: `-m68020-60
-mhard-float -fno-caller-saves` in place of `-m68020 -msoft-float` (an example folder with an `FPU881` file gets
exactly that from build.ps1). Then `emu68_mul_fix.py` on every assembly file, the link with `--gc-sections` (the
program's file, with `PROGRAM()`, first), `elf2hunk` and `hunk_zero_pad.py`. build.ps1 itself is not used because it
writes into the SDK's own `bin` folder, and the SDK is read-only here. Build time: about a minute with `-j8`.

Why the FPU: the core computes notes' pitches and some import/export arithmetic in `double` (song.c, player.c,
fmt_mod.c, fmt_med.c, chippatch.c), exactly as the AmigaOS version, which is built with `-m68881`. The program checks
at its start: on FamiOS Classic it refuses with `machine_refuse(MACHINE_NEEDS_RTG | MACHINE_NEEDS_FPU)` (a 64-track
mixer with sinc interpolation needs an RTG-class CPU), and on an RTG Workbench without an FPU (68LC040, 68LC060)
it says why and ends (machine_refuse never refuses on an RTG Workbench).

## Files

| File | What |
|---|---|
| `ilamed.c` | `PROGRAM()`, Shell arguments, machine checks, `app_begin`, splash, the main window, menus, keys, the loop |
| `windows.c` | a window for each view: open, close, place kept, refresh, the events given to the view; which view `app.window` is |
| `panel.c` | the main window's panel (the AmigaOS version's rows) and status line; values edited where they are shown |
| `audio.c` | the player and the mixer played through `core_asio` (AHI or Paula), under one semaphore as the AmigaOS version does |
| `history.c` | Undo and Redo through `core_undo`: snapshots of the whole song with shared, counted pieces |
| `files.c` | open (requester, drop, second start), Save / Save as through `core_saveas` and `save_whole`, samples, MOD export |
| `panels.c` | the values set in `params_ask` panels: song, block rows, instrument, mix, export |
| `view_block.c` | the block editor, OctaMED's keys, the clipboard as text |
| `clipsound.c` | samples on the shared clipboard: AIFF and 8SVX out, AIFF, 8SVX or a FamiFiles sound file in |
| `view_sequence.c` | the playing sequence and the blocks (`core_list`, names renamed in place) |
| `view_instruments.c` | the instruments, their values and waveform |
| `view_mixer.c` | tracks' volume, pan, mute, solo, meters; master, gain, stereo |
| `ila_libc.c`, `ila_libc.h`, `libc/` | the C library the portable core is written against (see below) |
| `view_chiplab.c` | the Chip Sample Lab view (core `chiplab.c`: live polyphonic preview through the mixer, parameter cells, operator table, waveform and macros drawn with the mouse, render into the instrument as an Undo step) |
| `plugins.c` | the `.ilp` plugins of the AmigaOS version (`amiga/ila_plugin.h`): LoadSeg from PROGDIR:plugins/, Plugins menu, on_tick from the sound process, signals; a plugin with `midi_out` is refused (MIDI is `core_midi`'s) |
| `midi.c` | MIDI through `core_midi` (camd.library): the clock process that sends the player's messages when due (`core/midiq.c`), MIDI in (notes played and written) |
| `view_midi.c` | the MIDI view: input options, instrument MIDI values, controller commands 31-3F, messages 10xx (load, save, send) |
| `view_synth.c` | the Synth Editor view (waveform drawn with the mouse, volume and waveform scripts, core `synthedit.c`; edits are Undo steps via the sample piece) |
| `view_sample.c` | the Sample Editor view (waveform, zoom, range, core `sampleops.c` edits; each edit a step of the program's Undo) |
| `view_vgm.c` | the VGM editor (events, filters, play through the mixer, edit with its own Undo, save .vgm) and the module page (channels, row, rate, Convert, Assisted) |
| `view_finetune.c` | Instrument fine tune (from VGM to module): a conversion's instruments one at a time (loop, rate, delete) before Commit puts the instruments only, or the whole module, into the song |
| `wave.c` | a sample's wave for the Sample Editor and the fine tune view: loop markers dragged, the play line, the audition voice's loop followed live |
| `convert.c` | SNES SPC import, VGM to module, assisted conversion (a `core_worker` process, progress bar) |
| `ila_cxx.cpp`, `cxx/` | what the C++ parts (ymfm, snes_spc, spc2song) need: new/delete, FINTRZ helpers, small headers |
| `tests/` | the host test of `ila_libc.c` |
| `MANUALE.md` | for the user, in Italian: what differs from the other versions |

## How the core is used without forking it

- **C library.** `core/` calls malloc, memcpy, strlen, snprintf, fopen... A FamiOS program has no C library, and the
  core may not be changed, so `ila_libc.c` answers those calls over exec, dos.library and the FamiOS core
  (`bytes_*`, `save_whole`, `core_math`). Its headers (`libc/stdlib.h`, `string.h`, `stdio.h`) are put on the include
  path, before the SDK's own `include/libc` and `include/agent/shim`, only for the core's files; the front end never
  sees them and uses the FamiOS core as the SDK asks. Memory comes from one exec pool, deleted at the end (the core
  never frees its sinc tables, about 230 KB). Files are read with dos.library; a file the core writes (a sample's
  8SVX or WAV) is gathered in memory and written by `save_whole` at `fclose`, so it never loses the old file. It also
  has the 64-bit integer helpers GCC calls (`__muldi3`, `__udivdi3`, `__umoddi3`, `__divdi3`, `__moddi3`,
  `__floatundidf`, `__fixunsdfdi`): the SDK's toolchain has no libgcc (`__floatdidf` and `__fixdfdi` are the SDK's
  own, in core_math.c).
- **C++ (FM chips and SPC).** ymfm, `core/chips/chip_ymfm.cpp`, snes_spc and `core/spc/spc2song.cpp` are built with
  the SDK toolchain's g++ (C++20, no exceptions, no RTTI). The SDK has no C++ standard library, so `cxx/` holds IlaMED's
  own few headers with only what ymfm uses (`<vector>` of plain values, `<array>`, `<memory>`'s `unique_ptr`,
  `<algorithm>`'s min, max, clamp, fill_n, copy_n, `<string>` for debug helpers never called).
- Files compiled from the core: see `ILA_SRC` and `CXX_SRC` in the Makefile. 

## Changes the core would need (described, not made)

1. **A build switch for the FM back end** (`ILA_NO_FM` in `chips/chip.c`, or `chip_ymfm.cpp` behind a weak symbol),
   so that a port without C++ leaves ymfm out without a stub of its own. Or the SDK gains the freestanding C++ headers.
2. **Stopping the voices that use a sample.** `player_stop` stops the tracks' voices but not the four preview (jam)
   voices, and `player_stop_instr` finds voices only by their track's *current* instrument number; a voice still
   playing an instrument's sample after its track's number changed would read freed memory if that sample is
   replaced. The FamiOS front end works round it (`instrument_silence` in audio.c scans the mixer's voices for the
   sample's and the synth waveforms' addresses; a new song stops every voice). Proposed: `player_stop` stopping the
   jam voices too, and a `mixer_stop_data(Mixer *, const int16_t *)` in the core.
3. **`mix_sinc_free()`** in `sinc_tab.c`: the tables are allocated once and never freed (the FamiOS version deletes
   its memory pool at the end, so nothing is lost there, but every port has the same leak).
4. **File I/O through the port.** `ila_load_file` and `ila_save_file` (ila_buf.c) use stdio; a pair of function
   pointers set by the port (or a `#ifdef` per platform) would let a port without stdio write with its own safe save
   and read with its own loader, without a C library layer.
5. **`song_set_tracks` changing every block or none.** It resizes blocks one by one and keeps the old track count
   when one fails, leaving blocks of different widths (safe to play, since `block_cell` checks, but untidy). Front
   end: a failure is still recorded as an Undo step so that it can be undone.

## What is in

- The AmigaOS version's layout: the main window with the panel, the Block Editor under it, and a window each for Sequence &
  Blocks, Instruments, Mixer, the VGM, Sample and Synth editors, MIDI and the Chip Sample Lab (View menu, Ctrl+1 to Ctrl+9),
  with VGM to module and Compact module opened from the VGM Editor. The user asked for it on 2026-12-14, in place of one window
  with nine views.
- On a screen of its own, like FamiOS's (`SCREEN=OWN`, the default); the icon's tooltype `SCREEN=WB` keeps it on the Workbench.
- The FamiOS contract: `PROGRAM`, `args_read` (`FILE,SCREEN/K,PAULA/S`, `-h`), `app_begin` (one copy; a second start
  hands its file to the running one), splash with loading steps, `menubar_attach` (File, Edit, View, Song, Play,
  Instrument, Settings, Help with About), the standard keys, the panel with tooltips, every word
  button with a tooltip, `theme_begin` pens, `font_open`, `window_refresh_tag`, `core_offscreen` for the editor, the
  lists and the waveform, `core_list`, `core_control`, `core_scrollbar`, `core_inplace`, `params_ask`, `ask_yes`,
  `core_asl`, `core_saveas` + `save_whole`, `load_whole`, `core_clip`, `core_drop`, `core_undo`, `core_recent`,
  `core_option` for the program's choices, `core_asio` for the sound.
- No assistant: the user does not want Ask Agent nor the robot sign, so `menubar_attach` is given -1. The SDK's check counts
  that as its one broken rule (`ask-agent`): expected, not to be worked round.
- Songs: IlaMED projects (.ilmd) opened and saved; OctaMED MMD0-MMD3 imported with the core's report; ProTracker MOD
  imported; **SNES SPC** import; **VGM / VGZ** to module, plain or assisted (panel with
  tempo, speed, patterns, size; the .mod saved); the VGM is kept in the project; MOD export (M.K. with channel choice, or multichannel; dither) with the core's report of what was lost.
- Block editor: OctaMED's keys (piano by key position, note off with ` or 1, hex digits, Del, Backspace, Return with
  Shift for all tracks, cursor keys with Shift, Alt, Ctrl, Tab, F1-F5 octaves, F6-F9 transport, keypad Enter), edit
  mode, follow, the second effect and volume columns, mute by clicking a track's name, meters, beats marked, the play
  row marked; tracks scrolled with a scroll bar. Copy, cut and paste of a track or a block as text on the shared
  clipboard (pasting checks the text and refuses what is not IlaMED's).
- Sample editor: Cut and Copy put the range on the shared clipboard as AIFF (16 bits) and 8SVX (8 bits) in one copy
  (`clip_put_parts`); Paste takes AIFF, then 8SVX, then the first sound file copied in FamiFiles (FAMF), read by the
  SDK's `audio_file` (compiled from `include/audio/`, with `audio_track`; `clipsound.c` gives them `audio_alloc`,
  `audio_free` and `audio_progress`), resampled to the sample's rate. The Edit menu's Cut, Copy and Paste act there
  when the sample window is the one in use.
- Transport: play song, play block, continue (with the tempo where it stopped), stop; keyboard preview of the current
  instrument (also of synth instruments' scripts, by the core).
- Sequence and blocks: insert, remove, move up and down, set a position's block, play from a position; new, clone,
  delete (asked) blocks; rows; names renamed in place.
- Instruments: the 255 instruments (S, C, M Cxx as OctaMED), renamed in place; volume, transpose, finetune, C-2 rate,
  loop start and length in a panel; load WAV / IFF 8SVX / raw 8-bit into an instrument (also by dropping it); save as
  IFF 8SVX (8-bit) or WAV (16-bit, by the name's ending); clear; waveform with the loop.
- Mixer: tracks' volume, pan, mute, solo (solo is for listening: the song's own mutes are kept aside, and saved);
  E (track to the echo); master, gain %, stereo; echo (type with SNES, depth, delay; SNES level and feedback), OctaMED separation, OctaMED mix and Halve in Song > Mix
  settings; interpolation (nearest, linear, cubic, sinc) in Settings.
- Undo and Redo of every change to the song: cells, blocks, sequence, song and mix settings, instruments' values,
  names and samples (loaded, cleared). Snapshots share what did not change; samples are not copied while unchanged.
  The history keeps at most 4 MB of its own and 64 steps.
- Settings kept between runs (`core_option`): interpolation, editor letters (topaz 8, FamiMono 13, FamiMono 17),
  the second columns, follow, Paula only.

## What is missing (compared with the AmigaOS and desktop versions)

- **Screen mode** and **screen font** (FamiOS chooses the screen; the editor's
  letters are a setting), the `ASKMODE NOAUDIO LOG= SNAPSHOT= QUIT PLAYSTOP=` arguments.
- MIDI controller definitions (31-3F), MIDI messages and an instrument's MIDI values are edited in the MIDI view but are
  not covered by Undo; the MIDI options are not kept between sessions.
- Opening a project from a Workbench icon (only from the Shell, a drop, the requester or a second start).

## Known limits of this version

- During a conversion the progress window's Stop does not stop it; the SPC conversion has no bar and the window is not
  redrawn until it ends.
- Loading and saving run on the window's task, not in `core_worker`: a large module or a slow disk keeps the window
  from redrawing until it is read (the status line says "Loading" first). The export holds the sound's lock (it lends
  instruments to free slots for a moment), so playing is stopped first.
- Saving turns Solo off (the song's own mutes are what is saved).
- If memory runs out in the middle of an Undo, the song stays as it was but the history counts the step as undone.
- Undo snapshots count only the memory they make themselves against the 4 MB budget; a sample copied because it was
  changed in place is not counted (no in-place sample editing exists in this version yet).
- RAmiga+Shift+C runs "Copy the track" through Intuition's own menu shortcut (it does not see Shift); Ctrl+Shift+C
  copies the block.

## The windows: what to know before touching them

- A view draws and listens through `app.window`, `app.rp` and `app.left`..`app.bottom`. `view_bind(view)` points them at its
  window (NULL while closed), `view_unbind` puts back what was there. The shell binds before every event; a function of a view that
  others call binds itself (`block_draw`, `mixer_draw`...). `VIEW_NONE` is the main window's shell.
- Each window has its own port, all with one signal (a task has sixteen). `core_inplace` waits on its window's signal and may take it
  while other windows have messages: `all_messages` looks again until no port has any.
- FamiOS brings a covered window to the front when the button that clicked it is let go, so over a menu or a panel the press
  opened: a press in a covered window acts at the release (`kept_press`).
- `draw_view` draws the view at work; `views_draw` every window. What changed elsewhere is marked (`views_stale`) and drawn at the
  end of the loop's pass; a view is never closed while it works (`view_close_ask`).
- The menu strip is the main window's, shared: `views_menus(0)` before an item changes, `views_menus(1)` after.
- `view_vgm.c` is three windows with one code: `page` comes from the view at work, and `vged_place()` runs at the start of every
  handler because the buttons' table is one.

## What was tested, and how

Run on this PC, with their real output:

- `make` (Linux, the SDK's toolchain under wine): builds `build/IlaMED`, about 400 KB, no warnings shown (the build's
  `-w`), no errors, no undefined symbols.
- `make conform` (the SDK's `tools/famios_conform.py --name IlaMED`): one rule broken, `ask-agent`, on purpose (see above).
- `make check-relocs`: `No R_68K_PC32, PC16 or PC8 relocation in build/IlaMED.elf`; `_start` is at address 0 and
  is the only `.text.unlikely` section.
- `make lint` (the front end with `-Wall -Wextra -Wshadow`, minus unused parameters and sign comparisons): no
  warnings.
- `tests/run_host_tests.sh`: `ila_libc.c` built 32-bit on the PC against stand-in Amiga headers and compared with the
  PC's C library: 2 million random cases of 64-bit multiply, divide and modulo (signed and unsigned, small and large
  divisors), unsigned 64-bit to and from double, every format the core writes (`%d %lu %s %02X %.4s %x %c` and widths,
  precision, flags, truncation), strings and the memory pool: `libc_host_test: passed (0 failures)`. This checks the
  C, not the 68k code GCC made from it.

Run on FamiOS (a copy of an installation in a headless Amiberry, AmigaOS 3.x, AHI 44100 Hz):

- start, window, menus, tool bar; a project from the command line; F6 plays and the meters move; Mixer view;
- an SPC converted and saved: the .ilmd is byte for byte the PC's (`ilarender spc2ilmd`);
- a VGZ (YM3812) converted: blocks, instruments and song identical to the PC's; the .ilmd also holds the VGM;
- assisted conversion with the proposed values: the .mod is byte for byte the PC's (`ilarender assist`);
- the window redrawn under requesters;
- the VGM view (Stack 4096): a .vgz opened, played (the list follows), a chip chosen, channel mute boxes, the module
  page; Convert from it gives an .ilmd identical to the PC's; Delete then Undo; Save VGM writes a file identical to the
  original; Space plays and stops the VGM.

- the Sample Editor (Stack 4096): a range dragged, Delete (8976 to 7908 frames), Ctrl-Undo (Amiga+Z, right Amiga key)
  restores frames and loop;
- the Synth Editor (Stack 4096): Sample turned into Synth (waveform and script drawn), Add wave, Undo of the type change
  back to the sample. Not run: drawing the waveform, script editing keys, Speeds/Length panels, hybrid, Undo of those;
- more screen tests (2026-12-06, Stack 4096): Sample Editor (a range dragged, Copy + Paste 8976 -> 11122 frames, Normalize,
  the Gain and Resample panels, Undo); Synth Editor (Synth type, the waveform drawn with the mouse, Undo); VGM view
  (Duplicate 4282 -> 4283 events and Undo, the Value... panel, the A and B marks); Chip Lab (Chip + through FM, PSG,
  wave and PCM chips: operator table, macros, 32-step waveform, Codec); SNES conversion with its progress window;
  the Paula/AHI switch and the filter item in Settings. Not run: MIDI with a device, Msg load/save/send, Chip Lab note
  keys and bar drawing, the Synth script keys, Resample's result;
- on the user's A1200 (PiStorm, FamiOS on RTG, 2026-12-14), the version with its windows: the panel (New block, BPM edited in
  place), every window opened by its key, its place and open state found again at the next start, Compact module resized, its Size... panel,
  a compact and a plain conversion to the end, notes typed, F6 with the list following, the menu opened on a covered main
  window, one window closed with Ctrl+W, quitting with changes and several windows open. Not run: the two editors' drawing with the mouse, MIDI,
  dropped files, a small screen;
- plugins (Stack 4096): PROGDIR:plugins/metronome.ilp loaded (a Plugins menu with Metronome), activated from the menu
  ("Metronome ON"), the song played with its tick hook running in the sound process; camdmidi.ilp, in the same folder,
  refused as designed. Not heard; no plugin with signals or put_note tried;
- the Chip Sample Lab (Stack 4096): Ctrl+9 opens it on a YM2612 patch (operator table, Alg, FB...), a cell dragged, Render >
  Instr gives a YM2612 sample with its envelope (the FM chip runs on the 68k), Undo brings the SNES sample back. Not run:
  the live note keys, PSG/wave chips with their bars, Load/Save patch, Codec on a PCM chip, the clock panel. The patch's
  name cannot be edited here (the instrument takes the chip's name, rename it in the Instruments view);
- MIDI (Stack 4096, camd.library with the global variables IlaMED.MidiIn and IlaMED.MidiOut both "ilamed.loop", so what is
  sent comes back): the MIDI view opens ("MIDI: camd.library, in all channels"), an instrument given MIDI channel 1, then in edit
  mode a typed note goes out through the clock and comes back in as a second note written one row down with the volume 0C40
  (Read Volume). Not run: a real MIDI device, Msg load/save/send, controller type and number, Input channel, Note Killing.
- the QSound DSP ROM (the user's own, not in the repository) found in PROGDIR:roms/qsound.zip and unpacked on the 68k:
  the VGM view says "QSound: DSP ROM" and a QSound VGM plays;
- the same with the Shell's stack set to 4096 bytes (a project opened and played, conversions, saving);
- FM: YM3812, YM2612, YM2151 and YM2610 conversions identical to the PC's (YM2203, YM2608, YM3526 not run);
- assisted conversion with the pattern limit lowered to 20: the tempo is refitted in the panel (66 BPM) and the .mod
  is byte for byte the PC's with the same values;
- Mixer E toggle and its Undo; Mix settings with Echo SNES, then the SNES echo panel.

Not verified: the audible output; everything not listed. Still to try:

1. The start: splash, the FPU check, the window on FamiOS's screen, FamiMono letters in the editor.
2. Sound through AHI and through Paula (`PAULA`), with a module playing for minutes; the load core_asio reports.
3. The keys: the piano by position on a non-US keymap, the hex digits, Ctrl+keys, F10, the menus' key column.
4. Undo and Redo after loading a sample, clearing an instrument, deleting a block, changing the tracks.
5. Copy a track, paste it into a text editor and back; paste text that is not IlaMED's.
6. Open a .ilmd made by the AmigaOS version, play it, save it, open it there again; import MED and MOD files; export.
7. A second start from the Shell with a file; a file dropped from FamiFiles; `IlaMED -h`.
8. A screen smaller than 1280 x 720 with several windows open.
