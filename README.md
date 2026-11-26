# IlaMED

An OctaMED SoundStudio-style module tracker for AmigaOS 3.x, made for
PiStorm + Emu68. It runs on its own RTG screen and turns the sound
chips of classic arcade boards into instruments.

![Block editor on an RTG screen](docs/screenshots/rtg_playing.png)

## Features (work in progress)

- **Screen and windows**: its own public screen. RTG (P96/CGX) is preferred; native AGA and ECS also work. Windows can be moved, and their positions are remembered.
- **Editing**: up to 8 tracks and blocks of 1–256 rows. Keys and effect commands follow OctaMED.
- **Audio output**: AHI, or Paula (8-bit) when AHI is not available.
- **Formats**:
  - The native format `.ilmd` is an IFF `FORM ILMD` file.
  - MOD files can be imported.
  - ProTracker export offers M.K. with 4 channels or 8CHN, with a report of what was lost in the conversion.
- **Chip Sample Lab**: chip patches can be edited and played live, then frozen into samples.
  - Yamaha FM: YM2151, YM2612, YM2203, YM2610, YM3812.
  - PSG: AY-3-8910, SN76489.
  - Wavetable: Namco WSG, Konami SCC.
  - PCM: OKI MSM6295, SegaPCM, QSound.
  - Patches are saved as `.ilpatch`; TFI files can be imported and exported.
- **Planned**:
  - VGM/VGZ import, a native VGM editor, and VGM-to-module conversion.
  - A plugin API, intended for MIDI.

## Building

You need the [bebbo m68k-amigaos-gcc](https://github.com/bebbo/amiga-gcc) toolchain in `/opt/amiga`.

```
make amiga      # build/amiga/IlaMED  (-m68020-60 -m68881, libnix)
make test       # host build + test suite (needs python3/numpy, openmpt123 optional)
```

`host/tests/amiga_run.py` runs the Amiga binary in an isolated, headless
Amiberry. It can drive the program over IPC (keys, mouse, screenshots).

## Third-party code

- [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles, BSD-3-Clause.
- emu2149 and emu76489 by Mitsutaka Okazaki, MIT.

The license of each is in `third_party/`.

## License

GPL-2.0-or-later. See `COPYING`.
