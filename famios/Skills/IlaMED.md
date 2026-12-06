---
name: IlaMED
summary: An OctaMED SoundStudio-style tracker: opens IlaMED projects, OctaMED and ProTracker modules, plays and edits them.
---

# IlaMED

IlaMED is a music tracker in the style of OctaMED SoundStudio (GPL-2.0-or-later). A song is made of blocks (patterns
of 1 to 256 rows, up to 64 tracks), a playing sequence of blocks, and up to 255 instruments (samples).

## How the user works with it

One window with nine views: Block editor (Ctrl+1), Sequence and blocks (Ctrl+2), Instruments (Ctrl+3), Mixer (Ctrl+4), VGM (Ctrl+5), Chip Sample Lab (Ctrl+9: chip patches edited and played live, rendered into the instrument as an Undo step), MIDI (Ctrl+8: camd.library via core_midi; input options, instrument channel, controllers 31-3F, messages 10xx), Synth (Ctrl+7: synth and hybrid tables and waveforms, an Undo step each), Sample (Ctrl+6: waveform, range, cut/copy/paste/delete/crop/reverse/normalize/fades/gain/resample, each an Undo step).
F6 plays the song, F7 the block, F8 continues, F9 or Space stops; Space when stopped turns edit mode on, and the
keyboard is a piano (Z to M, Q to P). Songs are saved as IlaMED projects (.ilmd); File > Export ProTracker MOD writes
a .mod. Files dropped on the window open: a song, or a sample into the current instrument.

## Shell commands

Install this file as `SYS:FamiOS/Skills/IlaMED.md`. These are the only commands IlaMED handles:

- `IlaMED` opens the window (or brings the running IlaMED to the front).
- `IlaMED <file>` opens an IlaMED project (.ilmd), an OctaMED module (MMD0-MMD3) or a ProTracker module (.mod); a
  WAV or IFF 8SVX sample goes into the current instrument. With IlaMED running, the running copy opens it (it asks
  first when the song in it has unsaved changes).
- `IlaMED SCREEN=WB`, `SCREEN=OWN` or `SCREEN=<public screen>` chooses the screen for this start.
- `IlaMED PAULA` plays the sound straight through Paula this time, without AHI.
- `IlaMED -h` prints the help.

Its port answers FamiOS's shared words (core_app): `SHOW`, `SHOW OPEN="<file>"`, `QUIT` (asks about unsaved work as
File > Quit does), `HELP`, `INFO`. It has no other commands: it cannot be told to play, save or export from the Shell.

## Converting

Opening a .spc (SNES music) converts it to a song. Opening a .vgm or .vgz loads it in the VGM view: events listed, played, edited (own Undo), saved; "To module..."
chooses channels, row and rate, then Convert, or Assisted (tempo, speed, patterns and size set in a panel, then a
ProTracker .mod saved). Mixer: E sends a track to the echo; Song > Mix
settings... with Echo SNES also asks its level and feedback.

Plugins: the AmigaOS version's .ilp plugins in PROGDIR:plugins/ are loaded and listed in the Plugins menu; MIDI driver plugins (midi_out) are not loaded, MIDI is FamiOS's own.
