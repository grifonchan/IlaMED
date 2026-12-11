# SID checks (by hand, not in `make test`)

Tools used to check IlaMED's SID music against libsidplayfp (reSIDfp) and against reSID
itself. They need HVSC or other `.sid` files (kept in `build/hvsc/`, never committed) and,
for the reference ones, libsidplayfp (`/usr/include/sidplayfp`).

Build them from the repository root:

    g++ -O2 -o build/sidref  host/tests/sid/sidref.cpp -lsidplayfp
    g++ -O2 -o build/sidwav  host/tests/sid/sidwav.cpp -lsidplayfp
    gcc -O2 -Icore -o build/psidlog host/tests/sid/psidlog.c core/sid/psid.c
    g++ -O2 -fno-strict-aliasing -std=c++14 -Icore -Ithird_party/resid -o build/sid_direct \
        host/tests/sid/direct.cpp core/sid/psid.c third_party/resid/*.cpp

- **The 6502 and the C64 around it** (`core/sid/psid.c`): `sidref file song secs step ref.bin`
  and `psidlog file song secs step mine.bin` dump the 25 SID registers every `step` cycles
  (sidref prints the step it really used: give that one to psidlog); `cmp.py ref.bin mine.bin`
  gives the best offset and how often all registers, the control registers and the
  frequencies are the same. 2026-12-11, 300 HVSC tunes + the user's: 272 of 314 at 95% or more
  for all registers, 305 of 314 for control and frequency.
- **IlaMED's chain** (events at 44.1 kHz with their cycle, the player, the SID core):
  `sid_direct file secs out.raw` feeds reSID straight from the 6502 at the exact cycles;
  `pair.py ilamed.wav out.raw` correlates it sample by sample with
  `ilarender vgm file ilamed.wav secs`. 2026-12-11: 1.0000 on 60 of 60 tunes (44.1 kHz).
  At other output rates the player hands each SID write to the core ahead of its time, with
  that time: a trace of the cycle each write was made at (Teen_Spirit_1_main_guitar, 5125
  writes) matched the 6502's cycles exactly at 11025, 22050, 28000, 44100, 48000 and 96000 Hz.
- **Against reSIDfp**: `sidwav file song secs ref.raw`, then `envcmp.py ilamed.wav ref.raw`
  (20 ms loudness correlation, level, spectral centroid). Median 0.90 on 60 tunes, measured
  2026-12-11 before the cycle-exact timing. Many low ones are 6581 tunes using the filter
  (reSID and reSIDfp model it differently), but not all: Brian_Bloodaxe and Subz use no filter.
- **68k** (vamos, `build/amiga/ilarender vgm`): output identical to the host's for an 8580 tune
  and for a 6581 tune using the filter (Teen_Spirit_1_main_guitar, 5 s).
