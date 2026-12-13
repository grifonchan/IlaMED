#!/bin/sh
# Builds player/test_paula.c with the three Paula drivers: build/paula/tp_c, tp_020, tp_000 (to run on a real Amiga:
# tp_000 song.ilb 20 amiga.log; then A500_LOG=pc.log ilarender a500 song.ilb x.wav 0 20; host/tests/paula_log.py amiga.log pc.log)
set -e
cd "$(dirname "$0")/../.."
P=${AMIGA_PREFIX:-/opt/amiga}/bin/m68k-amigaos-gcc; O=build/paula; F="-noixemul -m68020 -O2 -Wall -Iplayer"; mkdir -p $O
vasmm68k_mot -quiet -Fhunk -m68020 -opt-branch -o $O/p020.o player/ilb_play.s
vasmm68k_mot -quiet -Fhunk -m68000 -L $O/p000.lst -o $O/p000.o player/ilb_play000.s
D=$(awk '$2 ~ /^E:/ && $1 ~ /^c_(wpos|ringlen|spt|ring)$/ { v = $2; sub("E:", "", v); printf "-D%s=0x%s ", toupper($1), v }' $O/p000.lst)
$P $F player/test_paula.c player/ilb.c player/ilb_paula.c player/ilb_cia.c -o $O/tp_c
$P $F player/test_paula.c player/ilb_cia.c $O/p020.o -o $O/tp_020
$P $F -DTEST000 -DILB_TIMER=latch $D player/test_paula.c player/ilb_cia.c $O/p000.o -o $O/tp_000
