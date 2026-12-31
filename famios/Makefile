# IlaMED for FamiOS - build on a Linux (or macOS) PC with the FamiOS SDK's toolchain.
#
#   make                  build/IlaMED, the Amiga executable
#   make conform          the SDK's contract check (tools/famios_conform.py) on the program's own sources
#   make check-relocs     no PC-relative relocation between sections in the ELF (docs/Building.md)
#   make lint             the front end compiled once more with warnings on (nothing is built)
#   make clean            build/ removed, except the wine prefix;  make distclean: all of build/
#
# Needs FAMIOS_SDK (the SDK's folder). The toolchain is FAMIOS_TOOLCHAIN, or "toolchain" beside the SDK, as for the
# SDK's build.ps1. The SDK ships it for Windows: on Linux and macOS its .exe files run under wine (WINE=wine), with a
# wine prefix of its own in build/wine unless WINEPREFIX is set.
#
# The steps are build.ps1's, with its flags unchanged (docs/Building.md: never remove or change them), in its FPU881
# form (an FPU file in an example's folder): -m68020-60 -mhard-float -fno-caller-saves, for every 68020-68060 with an
# FPU, because IlaMED's core computes notes' pitches in double precision:
#   1. every C file compiled to assembly, the program's file (PROGRAM()) first in the link;
#   2. tools/emu68_mul_fix.py over each assembly file (the Emu68 multiply guard);
#   3. linked with --gc-sections; 4. elf2hunk; 5. tools/hunk_zero_pad.py.
# build.ps1 itself cannot be used as it is: it writes into the SDK's own bin folder, and the SDK is read-only here.
#
# License: GPL-2.0-or-later

SDK ?= $(FAMIOS_SDK)
ifeq ($(strip $(SDK)),)
$(error Set FAMIOS_SDK to the FamiOS SDK folder, for example: make FAMIOS_SDK=$$HOME/FamiOS_SDK)
endif
TOOLCHAIN ?= $(if $(FAMIOS_TOOLCHAIN),$(FAMIOS_TOOLCHAIN),$(SDK)/../toolchain)
PYTHON ?= python3

# The toolchain's programs: native ones if there are, else the Windows ones through wine.
ifneq ($(wildcard $(TOOLCHAIN)/opt/bin/m68k-amiga-elf-gcc),)
  EXE :=
  WINE :=
else
  EXE := .exe
  ifeq ($(OS),Windows_NT)
    WINE :=
  else
    WINE ?= wine
    export WINEDEBUG := -all
    WINEPREFIX ?= $(CURDIR)/build/wine
    export WINEPREFIX
    # wine wants a runtime folder; a fresh shell may have none
    XDG_RUNTIME_DIR ?= $(CURDIR)/build/wine-run
    export XDG_RUNTIME_DIR
  endif
endif
CC := $(WINE) $(TOOLCHAIN)/opt/bin/m68k-amiga-elf-gcc$(EXE)
OBJDUMP := $(WINE) $(TOOLCHAIN)/opt/bin/m68k-amiga-elf-objdump$(EXE)
ELF2HUNK := $(WINE) $(TOOLCHAIN)/elf2hunk$(EXE)

PROGRAM := IlaMED
B := build
A := $(B)/asm
ROOT := ..

# build.ps1's flags, the FPU881 form, in its order.
FLAGS := -m68020-60 -mhard-float -O2 -fno-fold-mem-offsets -std=gnu11 -D__stdargs= -fno-optimize-sibling-calls \
         -fomit-frame-pointer -fno-builtin -fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections -w \
         -Wno-incompatible-pointer-types -Wa,--register-prefix-optional -I$(SDK)/include -I$(SDK)/include/agent \
         -I$(SDK)/include/agent/shim -I$(SDK)/include/libc -I$(SDK)/include/ogles3 -nostdlib \
         -Wl,--emit-relocs,--gc-sections,-Ttext=0 -fno-caller-saves
# build.ps1 adds the program's own folder.
PROGRAM_INCLUDE := -I$(CURDIR)
# IlaMED's portable core and its include folders. libc/ is given before the flags, ahead of the SDK's include/libc and
# include/agent/shim (stdio.h, stdlib.h, string.h of their own): see libc/stdlib.h. Only the core's files see it.
LIBC_FIRST := -I$(CURDIR)/libc
ILA_INCLUDE := -I$(ROOT)/core -I$(ROOT)/core/chips -I$(ROOT)/third_party/emu2149 -I$(ROOT)/third_party/emu76489
CORE_INCLUDE := -I$(ROOT)/core -I$(ROOT)/core/chips

# The program's own files: the one with PROGRAM() first.
APP_SRC := ilamed.c windows.c panel.c audio.c history.c files.c clipsound.c panels.c convert.c view_vgm.c view_sample.c view_synth.c midi.c view_midi.c plugins.c view_chiplab.c view_block.c view_sequence.c view_instruments.c view_mixer.c view_finetune.c wave.c
# Every header the core and the third-party code can include: a change in any of them recompiles every file (coarse, but
# make cannot know the real includes of a file compiled to assembly; this is what once left the version number stale).
CORE_HDR := $(wildcard $(ROOT)/core/*.h $(ROOT)/core/*/*.h $(ROOT)/third_party/emu2149/*.h $(ROOT)/third_party/emu76489/*.h \
            $(ROOT)/third_party/ymfm/src/*.h $(ROOT)/third_party/snes_spc/*.h)
APP_HDR := $(wildcard *.h) $(CORE_HDR)
# The C library layer of the portable core, and the FM chips' missing back end (compiled as the core is).
RUNTIME_SRC := ila_libc.c
# IlaMED's portable core, unchanged, compiled from core/ (what the FamiOS version uses; see NOTES.md).
ILA_SRC := core/ila_buf.c core/winsnap.c core/midiq.c core/song.c core/mixer.c core/sinc_tab.c core/player.c core/fmt_ilamed.c core/fmt_mod.c core/fmt_modtick.c player/ilb.c \
           core/fmt_med.c core/fmt_medexp.c core/medsynth.c core/chiplab.c core/synthedit.c core/chips/patchfile.c \
           core/vgm/inflate.c core/vgm/vgm.c core/vgm/vgmplay.c core/vgm/vgm_opl.c core/vgm/vgm_stream.c core/vgm/vgm2song.c core/vgm/v2s_assist.c core/vgm/v2s_batch.c core/vgm/v2s_compact.c core/vgm/v2s_remix.c core/fmt_bake.c core/fmt_stream.c core/sid/psid.c core/fmt_sample.c core/sampleops.c core/resample.c core/chips/chip.c \
           core/chips/chip_psg.c core/chips/chip_wave.c core/chips/chip_gb.c core/chips/chip_nes.c core/chips/chip_pcm.c core/chips/chip_huc6280.c core/chips/chippatch.c \
           third_party/emu2149/emu2149.c third_party/emu76489/emu76489.c
# The whole FamiOS core, as build.ps1 compiles it; the link keeps only what is used.
SDK_CORE := $(sort $(wildcard $(SDK)/include/core/*.c))
# And from its audio part only the sound files in memory (WAV, AIFF, 8SVX) with their track: the clipboard's sound forms.
SDK_AUDIO := $(SDK)/include/audio/audio_file.c $(SDK)/include/audio/audio_track.c

asm_name = $(A)/$(1)_$(subst /,_,$(basename $(2))).s
APP_ASM := $(foreach f,$(APP_SRC),$(call asm_name,app,$(f)))
RUNTIME_ASM := $(foreach f,$(RUNTIME_SRC),$(call asm_name,app,$(f)))
ILA_ASM := $(foreach f,$(ILA_SRC),$(call asm_name,ila,$(f)))
# C++ (the chip emulators and the SPC converter): build.ps1's C++ flags; the missing headers are in cxx/.
CXX := $(WINE) $(TOOLCHAIN)/opt/bin/m68k-amiga-elf-g++$(EXE)
CXXFLAGS := $(filter-out -std=gnu11 -Wno-incompatible-pointer-types,$(FLAGS)) -std=c++20 -fno-exceptions -fno-rtti \
            -fno-threadsafe-statics -fno-use-cxa-atexit -include stdlib.h -include string.h -DILA_FAMIOS
CXX_INCLUDE := -I$(CURDIR)/cxx -I$(CURDIR)/libc -I$(ROOT)/core -I$(ROOT)/core/chips -I$(ROOT)/third_party/ymfm/src \
               -I$(ROOT)/third_party/snes_spc -I$(ROOT)/third_party/resid
CXX_SRC := core/chips/chip_ymfm.cpp $(addprefix third_party/ymfm/src/,ymfm_opm.cpp ymfm_opn.cpp ymfm_opl.cpp \
           ymfm_adpcm.cpp ymfm_ssg.cpp ymfm_pcm.cpp) core/spc/spc2song.cpp \
           $(addprefix third_party/snes_spc/,SNES_SPC.cpp SNES_SPC_misc.cpp SNES_SPC_state.cpp SPC_DSP.cpp) \
           core/chips/chip_sid.cpp $(addprefix third_party/resid/,sid.cpp voice.cpp wave.cpp envelope.cpp filter.cpp dac.cpp \
           extfilt.cpp pot.cpp version.cpp)
CXX_ASM := $(foreach f,$(CXX_SRC),$(call asm_name,cxx,$(f))) $(A)/cxx_run.s
SDK_ASM := $(foreach f,$(SDK_CORE),$(A)/sdk_$(notdir $(basename $(f))).s) $(foreach f,$(SDK_AUDIO),$(A)/sdka_$(notdir $(basename $(f))).s)
ALL_ASM := $(APP_ASM) $(RUNTIME_ASM) $(ILA_ASM) $(CXX_ASM) $(SDK_ASM)

.PHONY: all conform check-relocs lint clean distclean chipdoc
all: chipdoc $(B)/$(PROGRAM)

# docs/chip_supportati.md (see ../tools/chipdoc.py); in a sandbox where only famios/ is writable it is only checked
chipdoc:
	$(PYTHON) $(ROOT)/tools/chipdoc.py --readonly-ok

$(A) $(B)/wine-run:
	@mkdir -p $@

# Compile to assembly, then the Emu68 multiply guard, then put in place (so that a failed step leaves nothing).
# $(1) the source, $(2) include folders after the flags (as build.ps1's -I of the program's folder), $(3) before them.
define compile
	$(CC) $(3) $(FLAGS) $(2) -S $(1) -o $@.tmp
	$(PYTHON) $(SDK)/tools/emu68_mul_fix.py $@.tmp > /dev/null
	@mv $@.tmp $@
endef

$(A)/app_%.s: %.c $(APP_HDR) | $(A) $(B)/wine-run
	$(call compile,$<,$(PROGRAM_INCLUDE) $(CORE_INCLUDE))

# ila_libc.c is the core's C library: it sees libc/ as the core does
$(call asm_name,app,ila_libc.c): ila_libc.c ila_libc.h $(wildcard libc/*.h) $(CORE_HDR) | $(A) $(B)/wine-run
	$(call compile,$<,$(PROGRAM_INCLUDE),$(LIBC_FIRST))
define ila_rule
$(call asm_name,ila,$(1)): $(ROOT)/$(1) $(wildcard libc/*.h) $(CORE_HDR) | $(A) $(B)/wine-run
	$$(call compile,$$<,$(ILA_INCLUDE),$(LIBC_FIRST))
endef
$(foreach f,$(ILA_SRC),$(eval $(call ila_rule,$(f))))

define cxx_rule
$(call asm_name,cxx,$(1)): $(ROOT)/$(1) $(wildcard cxx/*) $(wildcard libc/*.h) $(CORE_HDR) | $(A) $(B)/wine-run
	$$(CXX) $$(CXX_INCLUDE) $$(CXXFLAGS) $(if $(findstring third_party/resid/,$(1)),-fno-strict-aliasing) -S $$< -o $$@.tmp
	$$(PYTHON) $$(SDK)/tools/emu68_mul_fix.py $$@.tmp > /dev/null
	@mv $$@.tmp $$@
endef
$(foreach f,$(CXX_SRC),$(eval $(call cxx_rule,$(f))))
$(A)/cxx_run.s: ila_cxx.cpp $(wildcard cxx/*) $(CORE_HDR) | $(A) $(B)/wine-run
	$(CXX) $(CXX_INCLUDE) $(CXXFLAGS) -S $< -o $@.tmp
	$(PYTHON) $(SDK)/tools/emu68_mul_fix.py $@.tmp > /dev/null
	@mv $@.tmp $@

$(A)/sdk_%.s: $(SDK)/include/core/%.c | $(A) $(B)/wine-run
	$(call compile,$<,$(PROGRAM_INCLUDE))
$(A)/sdka_%.s: $(SDK)/include/audio/%.c | $(A) $(B)/wine-run
	$(call compile,$<,$(PROGRAM_INCLUDE))

# The link, from a response file as build.ps1 does (long command lines); the program's file first.
$(B)/$(PROGRAM).elf: $(ALL_ASM)
	@printf '"%s"\n' $(abspath $(ALL_ASM)) > $(A)/link.rsp
	$(CC) $(FLAGS) @$(A)/link.rsp -o $@

$(B)/$(PROGRAM): $(B)/$(PROGRAM).elf
	@rm -f $@
	$(ELF2HUNK) $< $@ > /dev/null
	@test -s $@ || { echo "elf2hunk refused $<"; rm -f $@; exit 1; }
	$(PYTHON) $(SDK)/tools/hunk_zero_pad.py $< $@
	@ls -l $@

# docs/Building.md: objdump -r on the ELF must show no R_68K_PC32, PC16 or PC8 (elf2hunk breaks them).
check-relocs: $(B)/$(PROGRAM).elf
	@$(OBJDUMP) -r $< > $(A)/relocs.txt
	@if grep -E 'R_68K_PC(32|16|8)' $(A)/relocs.txt > /dev/null; then grep -E 'R_68K_PC(32|16|8)' $(A)/relocs.txt | head; \
	  echo "PC-relative relocations found"; exit 1; else echo "No R_68K_PC32, PC16 or PC8 relocation in $<"; fi

conform:
	$(PYTHON) $(SDK)/tools/famios_conform.py --name $(PROGRAM) $(APP_SRC)

# Warnings for the front end only (build.ps1's -w hides them); compiles to nothing.
lint: | $(B)/wine-run
	@for f in $(APP_SRC); do $(CC) $(filter-out -w,$(FLAGS)) -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
	  -Wno-missing-field-initializers $(PROGRAM_INCLUDE) $(CORE_INCLUDE) -fsyntax-only $$f || exit 1; done

clean:
	rm -rf $(A) $(B)/$(PROGRAM) $(B)/$(PROGRAM).elf $(B)/wine-run

distclean:
	rm -rf $(B)
