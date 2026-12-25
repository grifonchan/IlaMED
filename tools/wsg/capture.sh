#!/bin/bash
# IlaMED - record the Namco WSG of a MAME machine, and its 52XX (speech samples) and 54XX (noise): a log of their
# writes and MAME's own WAV, then a VGM (commands 0xD8, 0xD9, 0xDA).
#   tools/wsg/capture.sh GAME OUTDIR [SECS [COIN [START]]]
#   ROMPATH=folder of MAME's ROM zips (required)  CMDTAP=cpu:first-last  FIRE=frames  (see wsglog.lua)
#   CHECK=1: two more runs, the 52XX alone (mame52.wav) and the WSG alone (mamewsg.wav), to compare the parts
#   COIN defaults to frame 1200 (20 s: the Namco boards' start-up test is over), START to COIN + 60
# Writes OUTDIR/wsg.log, OUTDIR/mame.wav (44100 Hz), OUTDIR/GAME.vgm. A board with a 54XX is run three more times,
# each with the WSG and the 52XX silenced and one type of the 54XX's sounds (A, B, C) heard: mame54-1/2/5.wav, from
# which wsglog2vgm.py cuts the 54XX's sounds. The game never reads these chips, so every run is the same run (the logs
# are compared). MAME runs without window or sound card, unthrottled, each run its own process: nothing else is
# touched. ROM data: OUTDIR must be under build/ (not in git).
set -e
D="$(cd "$(dirname "$0")" && pwd)"
G="$1"; O="$2"
[ -n "$G" ] && [ -n "$O" ] && [ -n "$ROMPATH" ] || { echo "usage: ROMPATH=romdir $0 GAME OUTDIR [SECS [COIN [START]]]"; exit 1; }
ROMPATH="$(cd "$ROMPATH" && pwd)"
mkdir -p "$O"; cd "$O"
run() {   # run TAG LOG WAV [VAR=value...]
    local tag="$1" log="$2" wav="$3"; shift 3
    env SECS="${SECS:-60}" COIN="${COIN:-1200}" START="${START:-}" OUT="$log" "$@" \
      mame "$G" -rompath "$ROMPATH" -cfg_directory "cfg-$tag" -nvram_directory "nv-$tag" -noreadconfig \
      -video none -sound none -samplerate 44100 -wavwrite "$wav" -nothrottle -skip_gameinfo -autoboot_delay 0 \
      -autoboot_script "$D/wsglog.lua" > "mame-$tag.log" 2>&1 < /dev/null
}
SECS="${3:-60}"; COIN="${4:-1200}"; START="${5:-}"
export SECS COIN START
run main wsg.log mame.wav &
P=$!
N54=""
if [ -n "$(mame -listdevices "$G" 2>/dev/null | grep -i 'namco 54xx' | head -1)" ]; then
    N54=1
    for k in 1 2 5; do run "54-$k" "wsg54-$k.log" "mame54-$k.wav" MUTE=wsg,52 KEEP54=$k & done
fi
if [ -n "$CHECK" ]; then
    run 52 wsg52.log mame52.wav MUTE=wsg,54 &
    run wsg wsgw.log mamewsg.wav MUTE=52,54 &
fi
wait $P
wait
same() { python3 -I "$D/wsglog2vgm.py" --same "$1" "$2"; }
A=()
if [ -n "$N54" ]; then
    for k in 1 2 5; do same wsg.log "wsg54-$k.log"; done
    A=(--n54 mame54-1.wav mame54-2.wav mame54-5.wav)
fi
if [ -n "$CHECK" ]; then same wsg.log wsg52.log; same wsg.log wsgw.log; fi
python3 -I "$D/wsglog2vgm.py" wsg.log "$G.vgm" "${A[@]}"
