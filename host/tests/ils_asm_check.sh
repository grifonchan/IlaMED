#!/bin/sh
# The assembler ILST player (player/ils_play.s) against the C one (ils.c), on the 68k under vamos (amitools):
#   host/tests/ils_asm_check.sh          (after make host; VAMOS=/path/to/vamos if it is not in the PATH)
# Needs m68k-amigaos-gcc (AMIGA_PREFIX, default /opt/amiga) and vasmm68k_mot. Exit 0 when everything is identical.
# Also builds player/example_stream.c with each player (built, not run: it needs Paula and a disk).
set -e
cd "$(dirname "$0")/../.."
P=${AMIGA_PREFIX:-/opt/amiga}/bin/m68k-amigaos-gcc
V=${VAMOS:-vamos}
O=build/ilscheck; mkdir -p $O
F="-noixemul -m68020 -O2 -Wall -Wextra -Wno-unused-parameter -Iplayer -Ihost/tests"
build/host/ils_test $O >/dev/null
R="-Dils_init=c_ils_init -Dils_rate=c_ils_rate -Dils_start=c_ils_start -Dils_fill=c_ils_fill -Dils_volume=c_ils_volume -Dils_stop=c_ils_stop"
vasmm68k_mot -quiet -Fhunk -m68020 -o $O/ils_play.o player/ils_play.s
$P $F $R -c player/ils.c -o $O/ils_c.o
$P $F $R -c player/test_ils.c -o $O/test_ils.o
$P $F -c player/ils_read.c -o $O/ils_read.o
$P -noixemul -m68020 $O/test_ils.o $O/ils_c.o $O/ils_read.o $O/ils_play.o -o $O/test_ils
$P $F player/example_stream.c player/ils.c player/ils_read.c player/ils_dos.c -o $O/example_stream
$P $F player/example_stream.c $O/ils_play.o player/ils_read.c player/ils_dos.c -o $O/example_stream020
$V -C 68040 -m 12000 -s 512 -V work:$PWD/$O --cwd work: work:test_ils 2>&1 | tee $O/result.txt
grep -q 'all identical' $O/result.txt
