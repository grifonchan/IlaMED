#!/bin/sh
# The 68000 player (player/ilb_play000.s) against its C reference (player/ilb000_ref.c, sequencer = ilb.c),
# on a 68000 under vamos:   host/tests/ilb000_check.sh song.ilb [song] [ticks] [mixing period] [flags]
# Needs m68k-amigaos-gcc (AMIGA_PREFIX, default /opt/amiga), vasmm68k_mot and vamos. Exit 0 when identical.
set -e
cd "$(dirname "$0")/../.."
P=${AMIGA_PREFIX:-/opt/amiga}/bin/m68k-amigaos-gcc
V=${VAMOS:-vamos}
O=build/ilb000check; mkdir -p $O
if [ ! -x $O/test000 ] || [ -n "$(find player/ilb_play000.s player/ilb.c player/ilb.h player/ilb000.h player/ilb000_ref.c player/ilb000_ref.h player/test_inv.h host/tests/test000.c -newer $O/test000)" ]; then
    vasmm68k_mot -Fhunk -m68000 -L $O/ilb_play000.lst -o $O/ilb_play000.o player/ilb_play000.s >/dev/null
    # the context's layout from the listing
    D=$(awk '$2 ~ /^E:/ { v = $2; sub("E:", "", v); n[$1] = v } END {
        split("ILB0_CTX_SIZE:CTX_SIZE c_hw:C_HW c_loops:C_LOOPS c_stopped:C_STOPPED c_voices:C_VOICES c_ring:C_RING c_eline:C_ELINE v_size:V_SIZE v_smp:V_SMP v_period:V_PERIOD v_vol:V_VOL v_vout:V_VOUT v_pos:V_POS v_frac:V_FRAC v_swap:V_SWAP", a, " ")
        for (i in a) { split(a[i], kv, ":"); printf "-D%s=0x%s ", kv[2], n[kv[1]] } }' $O/ilb_play000.lst)
    $P -noixemul -m68000 -O2 -Iplayer -c player/ilb.c -o $O/ilb_c.o
    $P -noixemul -m68000 -O2 -Iplayer -c player/ilb000_ref.c -o $O/model.o
    $P -noixemul -m68000 -O2 -Iplayer $D -c host/tests/test000.c -o $O/test000.o
    $P -noixemul -m68000 $O/test000.o $O/model.o $O/ilb_c.o $O/ilb_play000.o -o $O/test000
fi
# the song and the result under this process's own names: checks can run side by side
cp "$1" $O/song$$.ilb
$V -C 68000 -m 12000 -s 256 -V work:$PWD/$O --cwd work: work:test000 song$$.ilb ${2:-0} ${3:-3000} ${4:-0} ${5:-1} 2>&1 | grep -a -E 'identical|DIFFERENT|tracks|not playable|usage|memory|refused' > $O/result$$.txt || true
cat $O/result$$.txt
r=0; grep -q identical $O/result$$.txt || r=1
rm -f -- "${O:?}/song$$.ilb" "${O:?}/result$$.txt"
exit $r
