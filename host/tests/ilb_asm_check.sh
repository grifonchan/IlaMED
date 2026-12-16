#!/bin/sh
# The assembler player (player/ilb_play.s) against the C player, on the 68k under vamos (amitools):
#   [LINEAR=1] host/tests/ilb_asm_check.sh song.ilb [song [rate]]      VAMOS=/path/to/vamos if it is not in the PATH
# Needs m68k-amigaos-gcc (AMIGA_PREFIX, default /opt/amiga) and vasmm68k_mot. Exit 0 when the outputs are identical.
set -e
cd "$(dirname "$0")/../.."
P=${AMIGA_PREFIX:-/opt/amiga}/bin/m68k-amigaos-gcc
V=${VAMOS:-vamos}
O=build/ilbcheck; mkdir -p $O
R="-Dilb_open=c_ilb_open -Dilb_start=c_ilb_start -Dilb_stop=c_ilb_stop -Dilb_set_master=c_ilb_set_master -Dilb_set_track_volume=c_ilb_set_track_volume -Dilb_tick=c_ilb_tick -Dilb_tick_hz100=c_ilb_tick_hz100 -Dilb_mix=c_ilb_mix -Dilb_set_linear=c_ilb_set_linear -Dilb_echo_frames=c_ilb_echo_frames -Dilb_set_echo_buffer=c_ilb_set_echo_buffer"
$P -noixemul -m68020 -O2 $R -Iplayer -c player/ilb.c -o $O/ilb_c.o
$P -noixemul -m68020 -O2 $R -Iplayer -c player/test_asm.c -o $O/test_asm.o
vasmm68k_mot -Fhunk -m68020 -opt-branch -o $O/ilb_play.o player/ilb_play.s >/dev/null
$P -noixemul -m68020 $O/test_asm.o $O/ilb_c.o $O/ilb_play.o -o $O/test_asm
cp "$1" $O/song.ilb
$V -C 68040 -m 12000 -s 512 -V work:$PWD/$O --cwd work: work:test_asm song.ilb ${2:-0} ${3:-${LINEAR:+44100}} ${LINEAR:+linear} 2>&1 | grep -a -E 'identical|DIFFERENT|not an ILBK|usage|no such' | tee $O/result.txt
grep -q 'identical over [0-9]\{5,\}' $O/result.txt
# the registers a C caller counts on
vasmm68k_mot -quiet -Fhunk -m68000 -o $O/regs68.o host/tests/regs68.s
vasmm68k_mot -quiet -Fhunk -m68000 -o $O/ilb_play000.o player/ilb_play000.s
$P -noixemul -m68020 -O2 -Wall host/tests/regs_test.c $O/regs68.o $O/ilb_play.o $O/ilb_play000.o -o $O/regs_test
$V -C 68040 -m 12000 -s 512 -V work:$PWD/$O --cwd work: work:regs_test song.ilb 2>&1 | grep -a -E 'registers kept|changes' | tee $O/result.txt
grep -q 'registers kept' $O/result.txt
