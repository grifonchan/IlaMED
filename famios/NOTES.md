# IlaMED for FamiOS: notes

The fourth version of IlaMED, beside the AmigaOS 3.x (`amiga/`) and the Linux and Windows (`desktop/`) ones: the same
portable core (`core/`, compiled from there, unchanged) under FamiOS's shared shell, built with the FamiOS SDK
(version 2026-12-04.1720) and its toolchain (Bartman's m68k-amiga-elf GCC 15.1.0).

**State: built, checked statically, never run.** Nothing in this folder has been run on FamiOS, WinUAE, Amiberry or a
real Amiga: no Kickstart ROM is on the PC it was written on, and FamiOS was not available. See "What was tested".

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
| `ilamed.c` | `PROGRAM()`, Shell arguments, machine checks, `app_begin`, splash, window, menus, tool bar, the song's line, keys, the loop |
| `audio.c` | the player and the mixer played through `core_asio` (AHI or Paula), under one semaphore as the AmigaOS version does |
| `history.c` | Undo and Redo through `core_undo`: snapshots of the whole song with shared, counted pieces |
| `files.c` | open (requester, drop, second start), Save / Save as through `core_saveas` and `save_whole`, samples, MOD export |
| `panels.c` | the values set in `params_ask` panels: song, block rows, instrument, mix, export |
| `view_block.c` | the block editor, OctaMED's keys, the clipboard as text |
| `view_sequence.c` | the playing sequence and the blocks (`core_list`, names renamed in place) |
| `view_instruments.c` | the instruments, their values and waveform |
| `view_mixer.c` | tracks' volume, pan, mute, solo, meters; master, gain, stereo |
| `ila_libc.c`, `ila_libc.h`, `libc/` | the C library the portable core is written against (see below) |
| `ila_nofm.c` | `ymfm_create` answering "no chip" (see below) |
| `Skills/IlaMED.md` | the agent's skill, for `SYS:FamiOS/Skills/` |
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
- **FM chips.** `core/chips/chip.c` creates the Yamaha FM chips through `ymfm_create`, in `chip_ymfm.cpp` over ymfm,
  which needs `<vector>`, `<string>`, `<algorithm>`, `<memory>` and `<array>`. The SDK has no C++ standard library
  (docs/Cpp.md says it is left out), so `ila_nofm.c` answers NULL: `chip_create` fails, `chippatch_render` returns
  NULL and `instr_render_chip` leaves the instrument as it was. An FM chip instrument loaded from a project keeps
  playing the sample frozen in the file. This is an SDK gap, reported here rather than worked round with a private
  copy of the standard library.
- Files compiled from the core: `ila_buf song mixer sinc_tab player fmt_ilamed fmt_mod fmt_med medsynth fmt_sample
  sampleops chips/chip chips/chip_psg chips/chip_wave chips/chip_pcm chips/chippatch` and `third_party/emu2149`,
  `emu76489`. Not compiled: `chiplab.c`, `synthedit.c`, `midiq.c`, `chips/patchfile.c`, `vgm/*`, `spc/*` (C++),
  ymfm and snes_spc (C++).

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

- One window (FamiOS programs have one), the AmigaOS version's windows as four views: Block editor, Sequence and
  blocks, Instruments, Mixer (View menu, Ctrl+1 to Ctrl+4, the tool bar's last four icons).
- The FamiOS contract: `PROGRAM`, `args_read` (`FILE,SCREEN/K,PAULA/S`, `-h`), `app_begin` (one copy; a second start
  hands its file to the running one), splash with loading steps, `menubar_attach` (File, Edit, View, Song, Play,
  Instrument, Settings, Help with About and Ask Agent), the standard keys, tool bar icons with tooltips, every word
  button with a tooltip, `theme_begin` pens, `font_open`, `window_refresh_tag`, `core_offscreen` for the editor, the
  lists and the waveform, `core_list`, `core_control`, `core_scrollbar`, `core_inplace`, `params_ask`, `ask_yes`,
  `core_asl`, `core_saveas` + `save_whole`, `load_whole`, `core_clip`, `core_drop`, `core_undo`, `core_recent`,
  `core_option` for the program's choices, `agent_ask`, `core_asio` for the sound.
- Songs: IlaMED projects (.ilmd) opened and saved; OctaMED MMD0-MMD3 imported with the core's report; ProTracker MOD
  imported; MOD export (M.K. with channel choice, or multichannel; dither) with the core's report of what was lost.
- Block editor: OctaMED's keys (piano by key position, note off with ` or 1, hex digits, Del, Backspace, Return with
  Shift for all tracks, cursor keys with Shift, Alt, Ctrl, Tab, F1-F5 octaves, F6-F9 transport, keypad Enter), edit
  mode, follow, the second effect and volume columns, mute by clicking a track's name, meters, beats marked, the play
  row marked; tracks scrolled with a scroll bar. Copy, cut and paste of a track or a block as text on the shared
  clipboard (pasting checks the text and refuses what is not IlaMED's).
- Transport: play song, play block, continue (with the tempo where it stopped), stop; keyboard preview of the current
  instrument (also of synth instruments' scripts, by the core).
- Sequence and blocks: insert, remove, move up and down, set a position's block, play from a position; new, clone,
  delete (asked) blocks; rows; names renamed in place.
- Instruments: the 255 instruments (S, C, M Cxx as OctaMED), renamed in place; volume, transpose, finetune, C-2 rate,
  loop start and length in a panel; load WAV / IFF 8SVX / raw 8-bit into an instrument (also by dropping it); save as
  IFF 8SVX (8-bit) or WAV (16-bit, by the name's ending); clear; waveform with the loop.
- Mixer: tracks' volume, pan, mute, solo (solo is for listening: the song's own mutes are kept aside, and saved);
  master, gain %, stereo; echo (type, depth, delay), OctaMED separation, OctaMED mix and Halve in Song > Mix
  settings; interpolation (nearest, linear, cubic, sinc) in Settings.
- Undo and Redo of every change to the song: cells, blocks, sequence, song and mix settings, instruments' values,
  names and samples (loaded, cleared). Snapshots share what did not change; samples are not copied while unchanged.
  The history keeps at most 4 MB of its own and 64 steps.
- Settings kept between runs (`core_option`): interpolation, editor letters (topaz 8, FamiMono 13, FamiMono 17),
  the second columns, follow, Paula only.

## What is missing (compared with the AmigaOS and desktop versions)

- **Chip Sample Lab**, and rendering FM chip instruments (no ymfm: see above). PSG, wavetable and PCM chip
  instruments without a frozen sample are rendered before playing, as the AmigaOS version does, but the patches cannot
  be edited.
- **VGM editor, VGM to module conversion, SNES SPC import**: a VGM/VGZ or SPC file is refused with a word saying which
  versions open it.
- **Sample Editor** (selection, cut/copy/paste of frames, reverse, normalize, fades, gain, resample, 8-bit...): the
  core's `sampleops.c` is there, the view is not written.
- **Synth Editor**: synth and hybrid instruments are imported, played, kept by Undo and saved, but not edited.
- **MIDI**: MIDI instruments are silent (as the other versions are without a MIDI plugin); no MIDI menu, no MIDI
  window, no MIDI input. FamiOS's `core_midi` would carry it; the player's timed MIDI output (midiq) is not wired.
- **Plugins** (.ilp): IlaMED's own plugin API is not loaded; FamiOS's plugins are a different API.
- **The Amiga's low-pass filter** button, **screen mode** and **screen font** (FamiOS chooses the screen; the editor's
  letters are a setting), saved window positions, the `ASKMODE NOAUDIO LOG= SNAPSHOT= QUIT PLAYSTOP=` arguments,
  the QSound DSP ROM (only VGM playback and the Chip Lab use it).
- MIDI controller definitions (31-3F) and MIDI messages of a song are kept when an .ilmd is opened and saved, but not
  shown or edited; Undo does not cover them (nothing here changes them).
- Opening a project from a Workbench icon (only from the Shell, a drop, the requester or a second start).

## Known limits of this version

- Loading and saving run on the window's task, not in `core_worker`: a large module or a slow disk keeps the window
  from redrawing until it is read (the status line says "Loading" first). The export holds the sound's lock (it lends
  instruments to free slots for a moment), so playing is stopped first.
- Saving turns Solo off (the song's own mutes are what is saved).
- If memory runs out in the middle of an Undo, the song stays as it was but the history counts the step as undone.
- Undo snapshots count only the memory they make themselves against the 4 MB budget; a sample copied because it was
  changed in place is not counted (no in-place sample editing exists in this version yet).
- RAmiga+Shift+C runs "Copy the track" through Intuition's own menu shortcut (it does not see Shift); Ctrl+Shift+C
  copies the block.

## What was tested, and how

Run on this PC, with their real output:

- `make` (Linux, the SDK's toolchain under wine): builds `build/IlaMED`, about 400 KB, no warnings shown (the build's
  `-w`), no errors, no undefined symbols.
- `make conform` (the SDK's `tools/famios_conform.py --name IlaMED` on the nine front-end files):
  `IlaMED: 0 rule(s) broken` / `1 program(s), 0 finding(s), 1 program(s) conforming`.
- `make check-relocs`: `No R_68K_PC32, PC16 or PC8 relocation in build/IlaMED.elf`; `_start` is at address 0 and
  is the only `.text.unlikely` section.
- `make lint` (the front end with `-Wall -Wextra -Wshadow`, minus unused parameters and sign comparisons): no
  warnings.
- `tests/run_host_tests.sh`: `ila_libc.c` built 32-bit on the PC against stand-in Amiga headers and compared with the
  PC's C library: 2 million random cases of 64-bit multiply, divide and modulo (signed and unsigned, small and large
  divisors), unsigned 64-bit to and from double, every format the core writes (`%d %lu %s %02X %.4s %x %c` and widths,
  precision, flags, truncation), strings and the memory pool: `libc_host_test: passed (0 failures)`. This checks the
  C, not the 68k code GCC made from it.

Not tested: nothing was run on an Amiga, in WinUAE, in Amiberry or in FamiOS. Every item of the SDK's list in
AGENTS.md ("Checks", 1 to 8) is still to try. Worth trying first, as the places most likely to be wrong:

1. The start: splash, the FPU check, the window on FamiOS's screen, FamiMono letters in the editor.
2. Sound through AHI and through Paula (`PAULA`), with a module playing for minutes; the load core_asio reports.
3. The keys: the piano by position on a non-US keymap, the hex digits, Ctrl+keys, F10, the menus' key column.
4. Undo and Redo after loading a sample, clearing an instrument, deleting a block, changing the tracks.
5. Copy a track, paste it into a text editor and back; paste text that is not IlaMED's.
6. Open a .ilmd made by the AmigaOS version, play it, save it, open it there again; import MED and MOD files; export.
7. A second start from the Shell with a file; a file dropped from FamiFiles; `IlaMED -h`.
8. Resizing the window small (620 x 380) and large; covering and uncovering it.
