# IlaMED

An OctaMED SoundStudio-style module tracker for AmigaOS 3.x, made for
PiStorm + Emu68. It runs on its own RTG screen and turns the sound
chips of classic arcade boards into instruments.

![Block editor on an RTG screen](docs/screenshots/rtg_playing.png)

Also available for **Linux and Windows** (SDL3): the same engine and the
same windows, drawn in the same style (see the manual, section 19).

## Features (work in progress)

- **Screen and windows**: its own public screen. RTG (P96/CGX) is preferred; native AGA and ECS also work. Windows can be moved, and their positions are remembered.
- **Editing**: up to 64 tracks and blocks of 1–256 rows. Keys and effect commands follow OctaMED.
- **OctaMED import**: MMD0–MMD3 modules (MED, OctaMED, OctaMED SoundStudio), with tempo modes, echo, 16-bit and stereo samples, and synth/hybrid instruments (waveforms and volume/waveform tables).
- **Audio output**: AHI, or Paula (8-bit) when AHI is not available. A **Filter** button switches the Amiga's low-pass filter.
- **Formats**:
  - The native format `.ilmd` is an IFF `FORM ILMD` file.
  - MOD files can be imported.
  - ProTracker export offers M.K. with 4 channels or multichannel (6CHN … 32CH), with a report of what was lost in the conversion.
- **Chip Sample Lab**: chip patches can be edited and played live, then frozen into samples.
  - Yamaha FM: YM2151, YM2612, YM2203, YM2610, YM3812.
  - SID 6581/8580 (played, no editor).
  - PSG: AY-3-8910, SN76489.
  - Wavetable: Namco WSG, Konami SCC.
  - PCM: OKI MSM6295, SegaPCM, QSound, Konami K007232, YMF278B (OPL4, FM e wavetable).
  - The full list is in `docs/chip_supportati.md`, written by the build.
  - Patches are saved as `.ilpatch`; TFI files can be imported and exported.
- **VGM/VGZ**: native VGM editor, with playback through IlaMED's own chip cores.
  - Unmodified files are saved byte-identical.
  - Mix levels are calibrated against libvgm, the vgmrips reference player.
- **VGM → module conversion**:
  - Notes and FM/PSG voices become chip instruments.
  - PCM samples (DAC, OKI, SegaPCM, QSound, ADPCM) are extracted as sample instruments.
  - Up to 255 instruments.
- **Plugins**: a plugin API with MIDI drivers (camd.library on the Amiga, ALSA on Linux, winmm on Windows); see [docs/PLUGINS.md](docs/PLUGINS.md).
- **MIDI**: MIDI instruments, OctaMED's MIDI commands, MIDI input.

**User manual (Italian): [docs/MANUAL.md](docs/MANUAL.md).**

**Converting chip music to modules, what we learned (Italian): [docs/CONVERSIONI.md](docs/CONVERSIONI.md).**

## Optional: QSound DSP ROM (`dl-1425.bin`)

QSound is the sound chip of Capcom's CPS2 boards (Super Street Fighter II and
others). Its pan tables and "3D" (Q1) filters live inside the chip's internal
DSP ROM, `dl-1425.bin`. That ROM is Capcom's copyrighted material, so it is
**not included** in this repository and must not be added to it or
distributed with IlaMED.

- **With the ROM**, QSound playback matches the libvgm reference closely: spectral similarity about 0.98, with the original wide stereo image.
- **Without it**, IlaMED falls back to an approximation: about 0.88 similarity, with a narrower stereo image and no Q1 filtering.

To use it, copy MAME's `qsound.zip` (or the `dl-1425.bin` inside it) to one
of these places. IlaMED checks them in this order at startup:

1. `PROGDIR:roms/qsound.zip`
2. `PROGDIR:roms/dl-1425.bin`
3. `PROGDIR:qsound.zip`
4. `PROGDIR:dl-1425.bin`

`PROGDIR:` is the directory that contains the IlaMED executable. The
*Project > About* box shows whether the ROM was found. With the host tools,
set `ILA_QSOUND_DSP=/path/to/qsound.zip` (or `dl-1425.bin`).

## Building

You need the [bebbo m68k-amigaos-gcc](https://github.com/bebbo/amiga-gcc) toolchain in `/opt/amiga`.

```
make amiga      # build/amiga/IlaMED  (-m68020-60 -m68881, libnix)
make test       # host build + test suite (needs python3/numpy, openmpt123 optional)
make linux      # build/linux/ilamed      (SDL3)
make windows    # build/windows/IlaMED.exe (mingw-w64 + SDL3 mingw package, see docs/BUILD.md)
make dist       # dist/: Windows zip, Linux tar.gz, Amiga lha
```

`host/tests/amiga_run.py` runs the Amiga binary in an isolated, headless
Amiberry. It can drive the program over IPC (keys, mouse, screenshots).

### VGM fidelity checks

`python3 host/tests/v2s_ab.py build/host/ilarender <workdir> files.vgz...`
checks the VGM → module conversion channel by channel: each channel of the
original against the same track of the converted module.

VGM playback is compared with [libvgm](https://github.com/ValleyBell/libvgm)'s
`vgm2wav`. Build it yourself; it is not part of this repository. The checks:

- each chip is isolated from real VGM files with `vgm_test --isolate`;
- the same file is rendered with both players;
- the two renders are compared for level per frequency band, spectral
  similarity and waveform correlation.

The per-chip gains in `core/vgm/vgmplay.c` come from these measurements.
Test VGMs and ROMs go in `testdata/`, which is ignored by git.

## Third-party code

- [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles, BSD-3-Clause.
- emu2149 and emu76489 by Mitsutaka Okazaki, MIT.
- snes_spc by Shay Green (blargg), LGPL-2.1-or-later, with the small changes listed in
  `third_party/snes_spc/ILAMED.txt`.
- Desktop version: [SDL3](https://libsdl.org) (zlib license), linked dynamically. The Windows
  package also contains `SDL3.dll` and `libwinpthread-1.dll` (MinGW-w64 runtime license);
  their license texts are in the package's `licenses` folder.
- The built-in desktop fonts are the X11 "misc-fixed" bitmap fonts, public domain.

The license of each is in `third_party/`.

## License

GPL-2.0-or-later. See `COPYING`.

### Source code

IlaMED is free software: whoever receives the programs is entitled to their
complete source code. Every package built with `make dist` (Windows `.zip`,
Linux `.tar.gz`, Amiga `.lha`) therefore contains, in its `source` folder,
`IlaMED-<version>-src.tar.gz`: the source of exactly the version the programs
were built from (`tools/dist.sh` creates it from the committed tree with
`git archive` and warns if there are uncommitted changes). The same archive is
also written next to the packages in `dist/`.

If you pass the programs on, pass the source archive with them (GPL-2.0,
section 3). Test files, ROMs and music in `testdata/` are not part of IlaMED
and are not included.
