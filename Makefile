# IlaMED build
#   make host    -> Linux tools + tests (build/host)
#   make amiga   -> AmigaOS 3.x executable (build/amiga/IlaMED)
#   make famios  -> FamiOS executable (famios/build/IlaMED; FAMIOS_SDK = the SDK's folder)
#   make test    -> run host tests

AMIGA_PREFIX ?= /opt/amiga
AMIGA_CC  = $(AMIGA_PREFIX)/bin/m68k-amigaos-gcc
AMIGA_CXX = $(AMIGA_PREFIX)/bin/m68k-amigaos-g++
AMIGA_CPU ?= -m68020-60 -m68881   # 68881 FPU ISA only: runs on Emu68 (PiStorm) and 030/040/060+FPU
AMIGA_LDFLAGS = -noixemul -mcpu=68020 -m68881   # selects the FPU libm (no mathieee libs)
# Bebbo's optimisations without the pass 'z': it turns "clr.w dN; move.l dN,X" into "clr.l X", which loses the
# upper half (FM samples came out as a constant, Resample too: docs/CONVERSIONI.md)
AMIGA_BBB = -fbbb=abcefhilmnprs0
AMIGA_FLAGS = -noixemul $(AMIGA_CPU) -O2 $(AMIGA_BBB) -fomit-frame-pointer -fno-common -Wall -Wno-unused-function -DILA_AMIGA -MMD -MP

HOST_CC  ?= gcc
HOST_CXX ?= g++
HOST_FLAGS = -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -MMD -MP

INC = -Icore -Icore/chips -Ithird_party/ymfm/src -Ithird_party/emu2149 -Ithird_party/emu76489 -Ithird_party/snes_spc -Ithird_party/resid

CORE_C = core/ila_buf.c core/song.c core/mixer.c core/sinc_tab.c core/player.c core/fmt_ilamed.c core/fmt_mod.c core/fmt_modtick.c core/fmt_med.c core/fmt_medexp.c core/fmt_bake.c core/fmt_stream.c player/ilb.c player/ils.c core/medsynth.c core/synthedit.c core/midiq.c core/fmt_sample.c core/winsnap.c \
         core/chips/chip.c core/chips/chip_psg.c core/chips/chip_wave.c core/chips/chip_gb.c core/chips/chip_nes.c core/chips/chip_pcm.c core/chips/chip_huc6280.c \
         core/sampleops.c core/resample.c core/chips/chippatch.c core/chips/patchfile.c core/chiplab.c core/vgm/inflate.c core/vgm/vgm.c core/vgm/vgmplay.c core/vgm/vgm_opl.c core/vgm/vgm_stream.c core/vgm/vgm2song.c core/vgm/v2s_assist.c core/vgm/v2s_batch.c core/vgm/v2s_compact.c core/vgm/v2s_remix.c core/sid/psid.c \
         third_party/emu2149/emu2149.c third_party/emu76489/emu76489.c
CORE_CXX = core/chips/chip_ymfm.cpp \
         third_party/ymfm/src/ymfm_opm.cpp third_party/ymfm/src/ymfm_opn.cpp \
         third_party/ymfm/src/ymfm_opl.cpp third_party/ymfm/src/ymfm_adpcm.cpp \
         third_party/ymfm/src/ymfm_ssg.cpp third_party/ymfm/src/ymfm_misc.cpp third_party/ymfm/src/ymfm_pcm.cpp \
         core/spc/spc2song.cpp third_party/snes_spc/SNES_SPC.cpp third_party/snes_spc/SNES_SPC_misc.cpp \
         third_party/snes_spc/SNES_SPC_state.cpp third_party/snes_spc/SPC_DSP.cpp \
         core/chips/chip_sid.cpp $(addprefix third_party/resid/,sid.cpp voice.cpp wave.cpp envelope.cpp filter.cpp dac.cpp extfilt.cpp pot.cpp version.cpp)

AMIGA_C = amiga/main.c amiga/prefs.c amiga/screen.c amiga/winmgr.c amiga/editor.c \
          amiga/audio_ahi.c amiga/audio_paula.c amiga/requesters.c amiga/plugins.c amiga/midi.c \
          amiga/gui/win_main.c amiga/gui/win_tracker.c amiga/gui/win_instr.c amiga/gui/win_export.c amiga/gui/win_chiplab.c amiga/gui/win_vgm.c amiga/gui/win_v2s.c amiga/gui/win_seq.c amiga/gui/win_mixer.c amiga/gui/win_sample.c amiga/gui/win_synth.c amiga/gui/win_midi.c amiga/gui/win_finetune.c amiga/gui/wave.c

H = build/host
A = build/amiga
HOST_OBJS  = $(patsubst %.c,$(H)/%.o,$(CORE_C)) $(patsubst %.cpp,$(H)/%.o,$(CORE_CXX))
AMIGA_CORE = $(patsubst %.c,$(A)/%.o,$(CORE_C)) $(patsubst %.cpp,$(A)/%.o,$(CORE_CXX))
AMIGA_OBJS = $(AMIGA_CORE) $(patsubst %.c,$(A)/%.o,$(AMIGA_C))

.PHONY: all host amiga famios test clean linux windows dist chipdoc

# distribution archives in dist/ (Windows zip, Linux tar.gz, Amiga lha)
dist: chipdoc amiga plugins linux windows
	sh tools/dist.sh

# ---- desktop front end (SDL3): Linux and Windows ----
DESKTOP_C = desktop/main.c desktop/ui.c desktop/win.c desktop/editor.c desktop/win_instr.c desktop/win_sample.c desktop/wave.c desktop/win_finetune.c desktop/win_synth.c desktop/win_midi.c desktop/midi.c desktop/win_export.c desktop/win_chiplab.c desktop/win_vgm.c desktop/plugins.c desktop/menu.c desktop/font_data.c
L = build/linux
linux: chipdoc $(L)/ilamed $(L)/plugins/metronome.so $(L)/plugins/hostmidi.so

$(L)/plugins/hostmidi.so: plugins/hostmidi.c amiga/ila_plugin.h
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -Wall -fPIC -shared -fvisibility=hidden -o $@ $< -lasound -lpthread

$(L)/plugins/metronome.so: plugins/metronome.c amiga/ila_plugin.h
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -Wall -fPIC -shared -fvisibility=hidden -o $@ $<

$(L)/%.o: desktop/%.c desktop/dapp.h desktop/font_data.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_FLAGS) $(INC) -Idesktop $$(pkg-config --cflags sdl3) -c $< -o $@

$(L)/ilamed: $(patsubst desktop/%.c,$(L)/%.o,$(DESKTOP_C)) $(H)/libilacore.a
	$(HOST_CXX) $^ -o $@ $$(pkg-config --libs sdl3) -lm

# Windows: cross-compiled with mingw-w64; SDL3 from the official mingw
# development package unpacked in deps/ (see docs/BUILD.md)
WIN_CC  = x86_64-w64-mingw32-gcc
WIN_CXX = x86_64-w64-mingw32-g++
WIN_AR  = x86_64-w64-mingw32-ar
WIN_SDL ?= deps/sdl3-mingw/SDL3-3.4.20/x86_64-w64-mingw32
WIN_FLAGS = -O2 -Wall -Wno-unused-function -MMD -MP
W = build/windows
WIN_CORE = $(patsubst %.c,$(W)/%.o,$(CORE_C)) $(patsubst %.cpp,$(W)/%.o,$(CORE_CXX))
windows: chipdoc $(W)/IlaMED.exe $(W)/SDL3.dll $(W)/libwinpthread-1.dll $(W)/plugins/metronome.dll $(W)/plugins/hostmidi.dll

$(W)/plugins/hostmidi.dll: plugins/hostmidi.c amiga/ila_plugin.h
	@mkdir -p $(dir $@)
	$(WIN_CC) -O2 -Wall -shared -static-libgcc -o $@ $< -lwinmm

$(W)/plugins/metronome.dll: plugins/metronome.c amiga/ila_plugin.h
	@mkdir -p $(dir $@)
	$(WIN_CC) -O2 -Wall -shared -static-libgcc -o $@ $<

$(W)/libwinpthread-1.dll: /usr/x86_64-w64-mingw32/bin/libwinpthread-1.dll
	@mkdir -p $(dir $@)
	cp $< $@

$(W)/core/%.o: core/%.c
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_FLAGS) $(INC) -c $< -o $@
$(W)/core/%.o: core/%.cpp
	@mkdir -p $(dir $@)
	$(WIN_CXX) $(WIN_FLAGS) -std=c++14 $(INC) -c $< -o $@
$(W)/player/%.o: player/%.c
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_FLAGS) $(INC) -c $< -o $@
$(W)/third_party/%.o: third_party/%.c
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_FLAGS) $(INC) -c $< -o $@
$(W)/third_party/%.o: third_party/%.cpp
	@mkdir -p $(dir $@)
	$(WIN_CXX) $(WIN_FLAGS) -std=c++14 $(INC) -c $< -o $@
$(W)/libilacore.a: $(WIN_CORE)
	$(WIN_AR) rcs $@ $^
$(W)/desktop/%.o: desktop/%.c desktop/dapp.h desktop/font_data.h
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_FLAGS) $(INC) -Idesktop -I$(WIN_SDL)/include -c $< -o $@
$(W)/IlaMED.exe: $(patsubst desktop/%.c,$(W)/desktop/%.o,$(DESKTOP_C)) $(W)/libilacore.a
	$(WIN_CXX) $^ -o $@ -L$(WIN_SDL)/lib -lSDL3 -mwindows -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic
$(W)/SDL3.dll: $(WIN_SDL)/bin/SDL3.dll
	@mkdir -p $(dir $@)
	cp $< $@

amiga: chipdoc $(A)/IlaMED

# phony: there is a famios folder, and without this rule "make famios" did nothing and said so as if it were done
FAMIOS_SDK ?= $(HOME)/.local/share/AmiMate/Dev/FamiOS_SDK
famios:
	$(MAKE) -C famios FAMIOS_SDK=$(FAMIOS_SDK)

$(A)/IlaMED: $(patsubst %.c,$(A)/%.o,$(AMIGA_C)) $(A)/libilacore.a
	$(AMIGA_CXX) $(AMIGA_LDFLAGS) -Wl,-u,___stkswap $^ -o $@

# reSID with -fno-strict-aliasing: built by the Amiga gcc 6.5 without it, Filter::build_model (as IlaMED changed it)
# writes past the end of memory; reSID's own filter.cc does not, and no fault was found in the source. With the flag
# the 68k output is the same as the PC's for both chip models (vamos). The same flag everywhere.
$(H)/third_party/resid/%.o: HOST_FLAGS += -fno-strict-aliasing
$(A)/third_party/resid/%.o: AMIGA_FLAGS += -fno-strict-aliasing
$(W)/third_party/resid/%.o: WIN_FLAGS += -fno-strict-aliasing

all: host

# docs/chip_supportati.md, from the code and tools/chipdoc.ini: every build keeps it up to date
PYTHON ?= python3
chipdoc:
	$(PYTHON) tools/chipdoc.py

host: chipdoc $(H)/chip_smoke $(H)/ilarender $(H)/chiplab_test $(H)/vgm_test $(H)/sampleops_test $(H)/playfx_test $(H)/synthed_test $(H)/midi_test $(H)/multisong_test $(H)/ilb_test $(H)/modtick_test $(H)/ptcmd_test $(H)/sid_test $(H)/ils_test

$(H)/%.o: %.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_FLAGS) -std=gnu99 $(INC) -c $< -o $@
$(H)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(HOST_FLAGS) -std=c++14 $(INC) -c $< -o $@
$(H)/libilacore.a: $(HOST_OBJS)
	ar rcs $@ $^
$(H)/chip_smoke: $(H)/host/tests/chip_smoke.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/multisong_test: $(H)/host/tests/multisong_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/host/tests/ils_test.o $(H)/player/ils_read.o: HOST_FLAGS += -Iplayer -Ihost/tests
$(H)/ils_test: $(H)/host/tests/ils_test.o $(H)/player/ils_read.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/sid_test: $(H)/host/tests/sid_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/ptcmd_test: $(H)/host/tests/ptcmd_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/modtick_test: $(H)/host/tests/modtick_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/ilb_test: $(H)/host/tests/ilb_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/chiplab_test: $(H)/host/tests/chiplab_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/sampleops_test: $(H)/host/tests/sampleops_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/synthed_test: $(H)/host/tests/synthed_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/playfx_test: $(H)/host/tests/playfx_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/midi_test: $(H)/host/tests/midi_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/vgm_test: $(H)/host/tests/vgm_test.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(H)/ilarender: $(H)/host/ilarender.o $(H)/host/a500.o $(H)/player/ilb000_ref.o $(H)/libilacore.a
	$(HOST_CXX) $^ -lm -o $@

$(A)/%.o: %.c
	@mkdir -p $(dir $@)
	$(AMIGA_CC) $(AMIGA_FLAGS) -std=gnu99 $(INC) -Iamiga -c $< -o $@
$(A)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(AMIGA_CXX) $(AMIGA_FLAGS) -std=c++14 -fno-exceptions -fno-rtti $(INC) -c $< -o $@
$(A)/libilacore.a: $(AMIGA_CORE)
	$(AMIGA_PREFIX)/bin/m68k-amigaos-ar rcs $@ $^

plugins: $(A)/plugins/metronome.ilp $(A)/plugins/camdmidi.ilp

$(A)/plugins/metronome.ilp: plugins/metronome.c amiga/ila_plugin.h
	@mkdir -p $(dir $@)
	$(AMIGA_CC) -noixemul -nostartfiles -nostdlib -fno-toplevel-reorder -O2 $(AMIGA_BBB) $(AMIGA_CPU) -o $@ $< -lgcc

$(A)/plugins/camdmidi.ilp: plugins/camdmidi.c amiga/ila_plugin.h
	@mkdir -p $(dir $@)
	$(AMIGA_CC) -noixemul -nostartfiles -nostdlib -fno-toplevel-reorder -O2 $(AMIGA_BBB) $(AMIGA_CPU) -o $@ $< -lgcc

test: host
	sh host/tests/run.sh

clean:
	rm -rf build

# the strict check of a candidate module against its chip: make strict SRC=tune.vgm ILB=tune.ilb COLS="1;2,3;4;5" (SPC: SEC=110)
strict: host
	python3 tools/premix/strict.py build/host/ilarender "$(SRC)" "$(ILB)" "$(COLS)" $(if $(SEC),--seconds $(SEC))

# 68k build of the CLI renderer: run it with vamos (amitools) to check that
# the core gives the same output on the 68k as on the host
$(A)/ilarender: $(A)/host/ilarender.o $(A)/host/a500.o $(A)/player/ilb000_ref.o $(A)/libilacore.a
	$(AMIGA_CXX) $(AMIGA_LDFLAGS) $^ -o $@

$(A)/chip_smoke: $(A)/host/tests/chip_smoke.o $(A)/libilacore.a
	$(AMIGA_CXX) $(AMIGA_LDFLAGS) $^ -o $@

-include $(shell find build -name '*.d' 2>/dev/null)
