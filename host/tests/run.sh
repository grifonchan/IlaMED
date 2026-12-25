#!/bin/sh
# IlaMED host test suite. Run from the repo root after `make host`.
set -e
B=build/host
O=host/tests/out
mkdir -p $O
fail=0
step() { printf '%-44s' "$1"; }
ok() { echo OK; }
ko() { echo "FAIL $1"; fail=1; }

step "chip smoke (pitch of 9 synth chips)";  $B/chip_smoke >$O/chip_smoke.txt && ok || ko "(see $O/chip_smoke.txt)"
step "chip lab live preview (pitch, chords)"; $B/chiplab_test >$O/chiplab.txt && ok || ko "(see $O/chiplab.txt)"
step "sample editing operations";              $B/sampleops_test >$O/sampleops.txt && ok || ko "(see $O/sampleops.txt)"
step "player commands (0FFx, 20xx, 2F)";      $B/playfx_test >$O/playfx.txt && ok || ko "(see $O/playfx.txt)"
step "synth editor and synth preview";        $B/synthed_test >$O/synthed.txt && ok || ko "(see $O/synthed.txt)"
step "several songs in one project (.ilmd, merge)"; $B/multisong_test >$O/multisong.txt && ok || ko "(see $O/multisong.txt)"
step "MOD export, one row per tick"; $B/modtick_test >$O/modtick.txt && ok || ko "(see $O/modtick.txt)"
step "baked game music (ILBK converter and C player)"; $B/ilb_test $O/fx8.ilb $O/echo >$O/ilb.txt && ok || ko "(see $O/ilb.txt)"
step "stream for games (.ilastream: writer, C player, reader)"; $B/ils_test >$O/ils.txt && ok || ko "(see $O/ils.txt)"
step "stream + speech + game loads on one disk"; $B/ils_test -mix >$O/ils_mix.txt && ok || ko "(see $O/ils_mix.txt)"
step "speech for games (ilarender speech, streamplay)"
python3 -c 'import wave,math,struct,sys
w=wave.open(sys.argv[1],"wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050)
w.writeframes(b"".join(struct.pack("<h",int(12000*math.sin(i*0.07)*max(0,math.sin(i*0.0006)))) for i in range(33075))); w.close()' $O/voice.wav &&
$B/ilarender speech $O/voice.wav $O/voice.ilastream 4 8000 >$O/speech.txt && grep -q 'mono, 4 bits, 1.50 s at 8007 Hz' $O/speech.txt &&
$B/ilarender streamplay $O/voice.ilastream $O/voice_play.wav | grep -q '1.50 s at 8007 Hz, mono' && ok || ko "(see $O/speech.txt)"
step "ProTracker E0x, E3x-E7x, EDx, EEx in the game player"; $B/ptcmd_test 2 60 $O/ptcmd.ilb >$O/ptcmd.txt && ok || ko "(see $O/ptcmd.txt)"
step "the same commands, sound against the editor"; python3 host/tests/make_ptfx_mod.py $O/ptc.mod cmds && $B/ilarender bake $O/ptc.mod $O/ptc.ilb >/dev/null && $B/ilarender ilbplay $O/ptc.ilb $O/ptc_ilb.wav 0 12 >/dev/null && $B/ilarender render $O/ptc.mod $O/ptc.wav 12 >/dev/null && python3 host/tests/compare_wav.py $O/ptc.wav $O/ptc_ilb.wav 0.9 1.3 || fail=1
step "glissando and waveforms, sound against the editor"; for k in 0 1 2 3; do python3 host/tests/make_ptfx_mod.py $O/ptw.mod wave$k && $B/ilarender bake $O/ptw.mod $O/ptw.ilb >/dev/null && $B/ilarender ilbplay $O/ptw.ilb $O/ptw_ilb.wav 0 8 >/dev/null && $B/ilarender render $O/ptw.mod $O/ptw.wav 8 >/dev/null && python3 host/tests/compare_wav.py $O/ptw.wav $O/ptw_ilb.wav 0.9 1.3 || fail=1; done
step "compact: the rhythm drums of every OPL are all there, a YM3526 and a Y8950 as the YM3812"
r=ok
for c in ym3812 ym3526 y8950 ymf262 ym2413; do
    python3 host/tests/make_opl_drums_vgm.py $O/opl-$c.vgm $c && $B/ilarender compact $O/opl-$c.vgm $O/opl-$c.ilmd auto 0 | grep -q '^80 notes' &&
    $B/ilarender bake $O/opl-$c.ilmd $O/opl-$c.ilb > /dev/null || r="ko: $c"
done
cmp -s $O/opl-ym3812.ilb $O/opl-ym3526.ilb && cmp -s $O/opl-ym3812.ilb $O/opl-y8950.ilb || r="ko: not the same module"
[ "$r" = ok ] && ok || ko "($r)"
step "OPL3, Y8950 and YM2413: what a conversion sees sounds as the chip; ADPCM notes converted"
r=ok
python3 host/tests/make_opl_ext_vgm.py opl3 $O/opl3.vgm && python3 host/tests/make_opl_ext_vgm.py adpcm $O/adpcm.vgm && python3 host/tests/make_opl_ext_vgm.py opll $O/opll.vgm && python3 host/tests/make_opl_ext_vgm.py opl3x2 $O/opl3x2.vgm || r="ko: make"
for f in opl3 opl3x2 adpcm opll; do
    min=0.999; [ $f = opll ] && min=0.95                   # its 9-bit DAC is not there
    $B/ilarender vgm $O/$f.vgm $O/$f.chip.wav > /dev/null && ILA_VGM_VIEW=1 $B/ilarender vgm $O/$f.vgm $O/$f.view.wav > /dev/null &&
    python3 host/tests/opl_view.py $O/$f.chip.wav $O/$f.view.wav $min > /dev/null || r="ko: $f sounds different"
done
$B/ilarender compact $O/opl3.vgm $O/opl3.ilmd auto 0 | grep -q '^16 notes' || r="ko: opl3 notes"
$B/ilarender compact $O/opl3x2.vgm $O/opl3x2.ilmd auto 0 | grep -q '^32 notes' || r="ko: two opl3 notes"
$B/ilarender compact $O/adpcm.vgm $O/adpcm.ilmd auto 0 | grep -q '^8 notes' || r="ko: adpcm notes"
# YMF278B: a wave in the RAM at 2 MB heard, and its eight notes converted with the chip's own sound of the wave
python3 host/tests/make_opl_ext_vgm.py opl4 $O/opl4.vgm && $B/ilarender vgm $O/opl4.vgm $O/opl4.wav > /dev/null &&
    python3 -c "import sys,wave,array; w=wave.open(sys.argv[1]); a=array.array('h',w.readframes(w.getnframes())); sys.exit(0 if max(map(abs,a))>1000 else 1)" $O/opl4.wav || r="ko: opl4 silent"
$B/ilarender compact $O/opl4.vgm $O/opl4.ilmd auto 0 | grep -q '^8 notes' || r="ko: opl4 notes"
python3 host/tests/make_opl_ext_vgm.py opl4rel $O/opl4rel.vgm && $B/ilarender vgm $O/opl4rel.vgm $O/opl4rel.wav > /dev/null &&
    $B/ilarender vgm2ilmd $O/opl4rel.vgm $O/opl4rel.ilmd > /dev/null 2>&1 && $B/ilarender render $O/opl4rel.ilmd $O/opl4relm.wav > /dev/null 2>&1 &&
    python3 host/tests/gaps.py $O/opl4rel.wav $O/opl4relm.wav > /dev/null || r="ko: opl4 release"
# the FM part of a YMF278B: seen as an OPL3 at its own rate and level (the view sounds as the chip), its four notes converted
python3 host/tests/make_opl_ext_vgm.py opl4fm $O/opl4fm.vgm && $B/ilarender vgm $O/opl4fm.vgm $O/opl4fm.wav > /dev/null &&
    ILA_VGM_VIEW=1 $B/ilarender vgm $O/opl4fm.vgm $O/opl4fmv.wav > /dev/null && python3 host/tests/opl_view.py $O/opl4fm.wav $O/opl4fmv.wav 0.6 > /dev/null || r="ko: opl4 fm view"
$B/ilarender vgm2ilmd $O/opl4fm.vgm $O/opl4fm.ilmd 2>&1 | grep -q 'YMF278B FM ch1 *notes *4 ' || r="ko: opl4 fm notes"
[ "$r" = ok ] && ok || ko "($r)"
step "YM2608 ADPCM: block and RAM, heard, 8 notes"
r=ok
for m in adpcm adpcmram; do
    python3 host/tests/make_opna_vgm.py $m $O/opna-$m.vgm && $B/ilarender vgm $O/opna-$m.vgm $O/opna-$m.wav > /dev/null &&
        python3 -c "import sys,wave,array; w=wave.open(sys.argv[1]); a=array.array('h',w.readframes(w.getnframes())); sys.exit(0 if max(map(abs,a))>1000 else 1)" $O/opna-$m.wav || r="ko: $m silent"
    $B/ilarender vgm2ilmd $O/opna-$m.vgm $O/opna-$m.ilmd 2>&1 | grep -q 'YM2608 ADPCM *notes *8 ' || r="ko: $m notes"
    $B/ilarender compact $O/opna-$m.vgm $O/opna-$m-c.ilmd auto 0 | grep -q '^8 notes' || r="ko: $m compact"
done
[ "$r" = ok ] && ok || ko "($r)"
step "Namco WSG (0xD8): pitch, sound off, conversion at the chip's level (3 and 8 voices)"; r=ok
for m in 3 15xx; do
    python3 host/tests/make_wsg_vgm.py $O/wsg$m.vgm $m && $B/vgm_test $O/wsg$m.vgm > /dev/null && $B/ilarender vgm $O/wsg$m.vgm $O/wsg$m.wav > /dev/null &&
    $B/ilarender vgm2ilmd $O/wsg$m.vgm $O/wsg$m.ilmd 2>&1 | grep -q 'NamcoWSG ch1 *notes *8 ' && $B/ilarender render $O/wsg$m.ilmd $O/wsg${m}m.wav > /dev/null 2>&1 &&
    python3 host/tests/wsg_check.py $O/wsg$m.wav $O/wsg${m}m.wav > $O/wsg$m.txt || r="ko: $m (see $O/wsg$m.txt)"
done
[ "$r" = ok ] && ok || ko "($r)"
step "Namco 52XX (0xD9), 54XX (0xDA), 15XX speech: heard, converted (5 samples), at the chip's level"
python3 host/tests/make_namco_vgm.py $O/namco.vgm && $B/vgm_test $O/namco.vgm > /dev/null && $B/ilarender vgm $O/namco.vgm $O/namco.wav > /dev/null &&
    $B/ilarender vgm2ilmd $O/namco.vgm $O/namco.ilmd > $O/namco.txt 2>&1 && grep -q '(5 PCM samples found)' $O/namco.txt &&
    $B/ilarender render $O/namco.ilmd $O/namcom.wav > /dev/null 2>&1 &&
    python3 host/tests/namco_check.py $O/namco.wav $O/namcom.wav >> $O/namco.txt && ok || ko "(see $O/namco.txt)"
step "Namco WSG waves from a ROM zip (Chip Lab ROM waves...): the PROM found, 8 instruments"
w=$(python3 host/tests/make_wsg_zip.py $O/wsg.zip) && $B/ilarender wsgrom $O/wsg.zip $O/wsgrom.ilmd > $O/wsgrom.txt &&
    grep -qx "$w" $O/wsgrom.txt && grep -q '8 chip instruments' $O/wsgrom.txt && ok || ko "(see $O/wsgrom.txt)"
step "Game Boy: envelope, length, sweep, retriggers, wave RAM, noise, NR51 (DMG and CGB)"
r=ok
for m in dmg cgb; do
    python3 host/tests/make_gb_vgm.py $O/gb-$m.vgm $m && $B/ilarender vgm $O/gb-$m.vgm $O/gb-$m.chip.wav > /dev/null 2>&1 &&
    $B/ilarender vgm2ilmd $O/gb-$m.vgm $O/gb-$m.ilmd > $O/gb-$m.txt 2>&1 && $B/ilarender render $O/gb-$m.ilmd $O/gb-$m.wav > /dev/null 2>&1 &&
    python3 host/tests/gb_check.py $O/gb-$m.chip.wav $O/gb-$m.wav $O/gb-$m.txt > $O/gb-$m.check.txt || r="ko: $m, see $O/gb-$m.check.txt"
done
[ "$r" = ok ] && ok || ko "($r)"
step "NES APU and FDS: heard, the DMC from its RAM block, converted"
r=ok
python3 host/tests/make_nes_vgm.py apu $O/nes.vgm && python3 host/tests/make_nes_vgm.py fds $O/nesfds.vgm &&
    python3 host/tests/make_nes_vgm.py apu $O/nesdmc.vgm dmc || r="ko: make"
loud='import sys,wave,array; w=wave.open(sys.argv[1]); a=array.array("h",w.readframes(w.getnframes())); sys.exit(0 if (sum(v*v for v in a)/len(a))**0.5>float(sys.argv[2]) else 1)'
$B/ilarender vgm $O/nesdmc.vgm $O/nesdmc.wav > /dev/null && python3 -c "$loud" $O/nesdmc.wav 300 || r="ko: DMC silent"
for f in nes nesfds; do
    $B/ilarender vgm $O/$f.vgm $O/$f.chip.wav > /dev/null && python3 -c "$loud" $O/$f.chip.wav 500 || r="ko: $f silent"
    $B/ilarender vgm2ilmd $O/$f.vgm $O/$f.ilmd > $O/$f.txt 2>&1 && $B/ilarender render $O/$f.ilmd $O/$f.wav > /dev/null &&
        python3 host/tests/compare_wav.py $O/$f.chip.wav $O/$f.wav 0.75 1.3 > /dev/null || r="ko: $f converted sounds different"
done
for c in "pulse 1:5" "pulse 2:3" "triangle:4" "noise:4" "DMC:3"; do
    grep -q "NES ${c%%:*} *notes *${c##*:} " $O/nes.txt || r="ko: NES ${c%%:*} notes"
done
grep -q 'NES FDS *notes *4 ' $O/nesfds.txt || r="ko: FDS notes"
[ "$r" = ok ] && ok || ko "($r)"
step "DAC streams: OKIM6258 and the YM2612 DAC"
# an OKIM6258 fed by a stream (two dividers, one side), heard and converted (one sample, two notes); the YM2612 DAC fed
# by a stream sounds as the same bytes written with 0x8n, and converts to the same module
r=ok
T=host/tests/make_dac_stream_vgm.py
python3 $T oki $O/oki.vgm && python3 $T ym8n $O/ym8n.vgm && python3 $T ymstream $O/yms.vgm || r="ko: make"
$B/ilarender vgm $O/oki.vgm $O/oki.wav > /dev/null && python3 $T check oki $O/oki.wav > /dev/null || r="ko: okim6258 heard"
$B/ilarender vgm2ilmd $O/oki.vgm $O/oki.ilmd 2>&1 | grep -q 'OKIM6258 *notes *2 ' && [ "$($B/ilarender info $O/oki.ilmd | grep -c 'OKIM6258 smp')" = 1 ] &&
    $B/ilarender render $O/oki.ilmd $O/okim.wav > /dev/null 2>&1 && python3 $T check oki $O/okim.wav > /dev/null || r="ko: okim6258 converted"
$B/ilarender vgm $O/ym8n.vgm $O/ym8n.wav > /dev/null && $B/ilarender vgm $O/yms.vgm $O/yms.wav > /dev/null &&
    python3 host/tests/compare_wav.py $O/ym8n.wav $O/yms.wav 0.99 1.05 > /dev/null 2>&1 || r="ko: ym2612 stream heard"
$B/ilarender vgm2ilmd $O/ym8n.vgm $O/ym8n.ilmd > /dev/null 2>&1 && $B/ilarender vgm2ilmd $O/yms.vgm $O/yms.ilmd > /dev/null 2>&1 &&
    $B/ilarender render $O/ym8n.ilmd $O/ym8nm.wav > /dev/null 2>&1 && $B/ilarender render $O/yms.ilmd $O/ymsm.wav > /dev/null 2>&1 &&
    python3 host/tests/compare_wav.py $O/ym8nm.wav $O/ymsm.wav 0.99 1.05 > /dev/null 2>&1 || r="ko: ym2612 stream converted"
[ "$r" = ok ] && ok || ko "($r)"
step "FM note held 12 s: the faithful conversion keeps it sounding"
python3 host/tests/make_opl_long_vgm.py $O/long.vgm && $B/ilarender vgm2ilmd $O/long.vgm $O/long.ilmd > /dev/null 2>&1 && $B/ilarender render $O/long.ilmd $O/long.wav > /dev/null &&
python3 -c 'import array,sys,wave
w=wave.open(sys.argv[1]); r=w.getframerate()*w.getnchannels(); d=array.array("h",w.readframes(w.getnframes()))
p=lambda s: sum(v*v for v in d[s*r:(s+1)*r])
sys.exit(0 if p(10) > p(2)/2 > 0 else 1)' $O/long.wav && ok || ko
step "OPL3 four operators keyed at once: heard, and converted at the chip's level"
python3 host/tests/make_opl_four_vgm.py $O/four.vgm && $B/ilarender vgm $O/four.vgm $O/four.chip.wav > /dev/null && $B/ilarender vgm2ilmd $O/four.vgm $O/four.ilmd > /dev/null 2>&1 && $B/ilarender render $O/four.ilmd $O/four.wav > /dev/null &&
python3 -c 'import array,math,sys,wave
def m(p):
    d=array.array("h",wave.open(p).readframes(88200)); return math.sqrt(sum(v*v for v in d)/len(d))
a,b=m(sys.argv[1]),m(sys.argv[2]); sys.exit(0 if a>1000 and 0.8<b/a<1.4 else 1)' $O/four.chip.wav $O/four.wav && ok || ko
step "YM2413 rest written as frequency 0: converted to silence"
python3 host/tests/make_opll_rest_vgm.py $O/rest.vgm && $B/ilarender vgm2ilmd $O/rest.vgm $O/rest.ilmd > /dev/null 2>&1 && $B/ilarender render $O/rest.ilmd $O/rest.wav > /dev/null &&
python3 -c 'import array,sys,wave
w=wave.open(sys.argv[1]); r=w.getframerate()*w.getnchannels(); d=array.array("h",w.readframes(w.getnframes()))
p=lambda a,b: sum(v*v for v in d[int(a*r):int(b*r)])
sys.exit(0 if p(1.2,1.9)*1000 < p(0.2,0.9) else 1)' $O/rest.wav && ok || ko
step "HuC6280: waves, CPU DDA, DAC stream, noise"
r=ok
python3 host/tests/make_huc6280_vgm.py $O/huc.vgm && $B/ilarender vgm $O/huc.vgm $O/huc.chip.wav > /dev/null &&
    $B/ilarender vgm2ilmd $O/huc.vgm $O/huc.ilmd > $O/huc.txt 2>&1 && $B/ilarender render $O/huc.ilmd $O/huc.wav > /dev/null 2>&1 || r="ko: convert"
for l in 'HuC6280 ch1 *notes *6 ' 'HuC6280 DDA 2 *notes *3 ' 'HuC6280 DDA 3 *notes *2 ' 'HuC6280 noise 5 *notes *3 ' '(3 PCM samples found)'; do
    grep -q "$l" $O/huc.txt || r="ko: $l"
done
python3 -c 'import array,math,sys,wave
def m(p, c):
    w=wave.open(p); d=array.array("h",w.readframes(w.getnframes())); d=d[c::2]; return math.sqrt(sum(v*v for v in d)/len(d))
a,b=m(sys.argv[1],0)+m(sys.argv[1],1),m(sys.argv[2],0)+m(sys.argv[2],1)
sys.exit(0 if a>1000 and 0.7<b/a<1.4 and m(sys.argv[1],0)>1.2*m(sys.argv[1],1) and m(sys.argv[2],0)>1.2*m(sys.argv[2],1) else 1)' $O/huc.chip.wav $O/huc.wav 2>/dev/null || r="ko: level"
python3 host/tests/gaps.py $O/huc.chip.wav $O/huc.wav 6 > /dev/null 2>&1 || r="ko: notes cut"     # 6: the note ends on the rows
[ "$r" = ok ] && ok || ko "($r)"
step "ProTracker instruments without a note, sound against the editor"; for k in "1 4" "2 4" "3 8" "4 8"; do python3 host/tests/make_swap_mod.py $O/sw.mod $k && $B/ilarender bake $O/sw.mod $O/sw.ilb >/dev/null && $B/ilarender ilbplay $O/sw.ilb $O/sw_ilb.wav 0 20 >/dev/null && $B/ilarender render $O/sw.mod $O/sw.wav 20 >/dev/null && python3 host/tests/compare_wav.py $O/sw.wav $O/sw_ilb.wav 0.95 1.1 || fail=1; done
step "MIDI out, messages, preview, .ilmd";      $B/midi_test >$O/midi.txt && ok || ko "(see $O/midi.txt)"
step "VGM synthetic (parse, pitch, loop, edit)"; $B/vgm_test --synthetic >$O/vgm_synth.txt && ok || ko "(see $O/vgm_synth.txt)"
step "SID music (PSID, wrapper, 0xD7 VGM, reSID)"; $B/sid_test >$O/sid.txt && ok || ko "(see $O/sid.txt)"
if ls testdata/vgm/x/*/*.vg[mz] >/dev/null 2>&1; then
  step "VGM real files round trip (testdata)"; $B/vgm_test testdata/vgm/x/*/*.vg[mz] >$O/vgm_real.txt && ok || ko "(see $O/vgm_real.txt)"
fi
step "demo song build";                      $B/ilarender demo $O/demo.ilmd >/dev/null && ok || ko
step ".ilmd round trip byte-identical";      $B/ilarender toilmd $O/demo.ilmd $O/demo_rt.ilmd && cmp -s $O/demo.ilmd $O/demo_rt.ilmd && ok || ko
step "render .ilmd";                         $B/ilarender render $O/demo.ilmd $O/demo.wav 60 >/dev/null && ok || ko
step "Export > WAV: the song once, as rendered"; $B/ilarender wav $O/demo.ilmd $O/demo_x.wav >/dev/null && python3 -c "
import sys,wave
a,b=wave.open(sys.argv[1]),wave.open(sys.argv[2])
n=b.getnframes(); x,y=a.readframes(n),b.readframes(n)
sys.exit(not(b.getframerate()==44100 and b.getnchannels()==2 and 18*44100<n<21*44100 and x==y))" $O/demo.wav $O/demo_x.wav && ok || ko
step "assisted conversion: the song's voices packed on the channels asked"
python3 host/tests/make_opl_ext_vgm.py opl3 $O/as.vgm && $B/ilarender assist $O/as.vgm $O/as1.mod 0 0 100 0 1 | grep -q 'done: .* 1 channels' &&
    $B/ilarender assist $O/as.vgm $O/as2.mod 0 0 100 0 | grep -q 'proposed: .* channels 2' && ok || ko

step "Export > WAV: a song of one block ends where it starts over"; python3 -c "
import struct,sys
h=b'empty'.ljust(20,b'\\0')+(bytes(22)+struct.pack('>HBBHH',0,0,0,0,1))*31+bytes([1,127])+bytes(128)+b'M.K.'+bytes(1024)
open(sys.argv[1],'wb').write(h)" $O/onepat.mod && $B/ilarender wav $O/onepat.mod $O/onepat.wav | grep -q ' 7.68 s, .*goes back to 0.00 s at 7.68 s' && ok || ko
step "export MOD (M.K.)";                    $B/ilarender tomod $O/demo.ilmd $O/demo.mod mk4 >$O/modwarn.txt && ok || ko
step "export MOD (8CHN)";                    $B/ilarender tomod $O/demo.ilmd $O/demo8.mod 8chn >/dev/null && ok || ko
step "render exported MOD (ours)";           $B/ilarender render $O/demo.mod $O/demo_mod_ila.wav 60 >/dev/null && ok || ko
if command -v openmpt123 >/dev/null; then
  openmpt123 -q --render --no-float --samplerate 44100 --force $O/demo.mod >/dev/null 2>&1
  openmpt123 -q --render --no-float --samplerate 44100 --force $O/demo8.mod >/dev/null 2>&1
  step "player vs OpenMPT on same MOD";      python3 host/tests/compare_wav.py $O/demo_mod_ila.wav $O/demo.mod.wav 0.95 || fail=1
  step ".ilmd vs exported MOD (OpenMPT)";    python3 host/tests/compare_wav.py $O/demo.wav $O/demo.mod.wav 0.75 || fail=1
  step "PT effect quirks vs OpenMPT (ptfx.mod)"; python3 host/tests/make_ptfx_mod.py $O/ptfx.mod && $B/ilarender render $O/ptfx.mod $O/ptfx_ila.wav 6 >/dev/null && openmpt123 -q --render --no-float --samplerate 44100 --force $O/ptfx.mod >/dev/null 2>&1 && python3 host/tests/compare_wav.py $O/ptfx_ila.wav $O/ptfx.mod.wav 0.9 || fail=1
  step "MOD export, 40 instruments (composites)"; $B/ilarender demo40 $O/d40.ilmd >/dev/null && $B/ilarender render $O/d40.ilmd $O/d40.wav 60 >/dev/null && $B/ilarender tomod $O/d40.ilmd $O/d40.mod mk4 >/dev/null && openmpt123 -q --render --no-float --samplerate 44100 --force $O/d40.mod >/dev/null 2>&1 && python3 host/tests/compare_wav.py $O/d40.wav $O/d40.mod.wav 0.95 || fail=1
  step "8CHN export vs M.K. export";         python3 host/tests/compare_wav.py $O/demo8.mod.wav $O/demo.mod.wav 0.95 || fail=1
fi
step "pitch and slides vs OctaMED 1.03c (measured)"; python3 host/tests/octamed_ref.py $B/ilarender || fail=1
step "MIDI out vs OctaMED 1.03c (captured)"; python3 host/tests/midi_ref.py $B/ilarender || fail=1
step "ProTracker E9x, ECx, 3xx on a first note: the game player"; python3 host/tests/make_e9_mod.py $O/e9.mod && $B/ilarender render $O/e9.mod $O/e9.wav 8 >/dev/null && $B/ilarender bake $O/e9.mod $O/e9.ilb >/dev/null && $B/ilarender ilbplay $O/e9.ilb $O/e9p.wav 0 8 >/dev/null && python3 host/tests/compare_wav.py $O/e9.wav $O/e9p.wav 0.98 || fail=1
if command -v openmpt123 >/dev/null; then
  step "the same vs OpenMPT"; openmpt123 -q --render --no-float --samplerate 44100 --force $O/e9.mod >/dev/null 2>&1 && python3 host/tests/compare_wav.py $O/e9.wav $O/e9.mod.wav 0.98 || fail=1
fi
step "ProTracker EEx and a jump, loops that do not fit"; python3 host/tests/make_delay_mod.py $O/dl.mod && $B/ilarender render $O/dl.mod $O/dl.wav 3 >/dev/null && $B/ilarender bake $O/dl.mod $O/dl.ilb >/dev/null && $B/ilarender ilbplay $O/dl.ilb $O/dlp.wav 0 3 >/dev/null && python3 host/tests/compare_wav.py $O/dl.wav $O/dlp.wav 0.98 || fail=1
if command -v openmpt123 >/dev/null; then
  step "the same vs OpenMPT"; openmpt123 -q --render --no-float --samplerate 44100 --end-time 3 --force $O/dl.mod >/dev/null 2>&1 && python3 host/tests/compare_wav.py $O/dl.wav $O/dl.mod.wav 0.98 || fail=1
fi
step "ProTracker EFx, notes after a 9xx"; python3 host/tests/make_inv_mod.py $O/iv.mod && $B/ilarender render $O/iv.mod $O/iv.wav 15 >/dev/null && $B/ilarender bake $O/iv.mod $O/iv.ilb >/dev/null && $B/ilarender ilbplay $O/iv.ilb $O/ivp.wav 0 15 >/dev/null && python3 host/tests/compare_wav.py $O/iv.wav $O/ivp.wav 0.98 || fail=1
step "the same, 8 tracks"; python3 host/tests/make_inv_mod.py $O/iv8.mod 8 && $B/ilarender render $O/iv8.mod $O/iv8.wav 15 >/dev/null && $B/ilarender bake $O/iv8.mod $O/iv8.ilb >/dev/null && $B/ilarender ilbplay $O/iv8.ilb $O/iv8p.wav 0 15 >/dev/null && python3 host/tests/compare_wav.py $O/iv8.wav $O/iv8p.wav 0.98 || fail=1
if command -v openmpt123 >/dev/null; then
  step "the same vs OpenMPT"; openmpt123 -q --render --no-float --samplerate 44100 --end-time 15 --force $O/iv.mod >/dev/null 2>&1 && python3 host/tests/compare_wav.py $O/iv.wav $O/iv.mod.wav 0.98 || fail=1
fi
if { command -v "${VAMOS:-vamos}" >/dev/null; } && [ -x "${AMIGA_PREFIX:-/opt/amiga}/bin/m68k-amigaos-gcc" ] && command -v vasmm68k_mot >/dev/null; then
  step "ILBK assembler players, ProTracker commands"
  $B/ptcmd_test 3 1 $O/ptcmd3.ilb >/dev/null && sh host/tests/ilb_asm_check.sh $O/ptcmd.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/ptcmd.ilb 0 3000 >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/ptcmd3.ilb 0 3000 >/dev/null 2>&1 && ok || ko "(the same checks on $O/ptcmd.ilb)"
  step "ILBK assembler players, tremolo and vibrato"
  sh host/tests/ilb_asm_check.sh $O/fx8.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/fx8.ilb 0 1500 >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/fx8.ilb 0 1500 0 17 >/dev/null 2>&1 && ok || ko "(sh host/tests/ilb_asm_check.sh, ilb000_check.sh on $O/fx8.ilb)"
  step "68020 player: interpolation, echo, separation"
  l=0; for k in "fx8 44100" "fx8 3000" "sw 5000" "iv8 4000" "echo1 44100" "echo1 3000" "echo2 11374" "echo3 44100" "echo3 3000"; do LINEAR=1 sh host/tests/ilb_asm_check.sh $O/${k% *}.ilb 0 ${k#* } >/dev/null 2>&1 || { l=1; echo "different: $k"; }; done
  for k in 1 2 3; do sh host/tests/ilb_asm_check.sh $O/echo$k.ilb 0 11374 >/dev/null 2>&1 || { l=1; echo "different: echo$k"; }; done
  [ $l = 0 ] && ok || ko "(LINEAR=1 sh host/tests/ilb_asm_check.sh on the files above)"
  step "68k players: instruments without a note, E9x, EFx, 4 and 8 tracks"; python3 host/tests/make_swap_mod.py $O/sw4.mod 5 4 && $B/ilarender bake $O/sw4.mod $O/sw4.ilb >/dev/null && sh host/tests/ilb_asm_check.sh $O/sw4.ilb >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/e9.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/e9.ilb 0 2000 >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/dl.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/dl.ilb 0 1000 >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/sw.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/sw4.ilb 0 2000 0 17 >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/sw.ilb 0 2000 >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/iv.ilb >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/iv8.ilb >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/iv8.ilb 0 11374 >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/sw.ilb 0 5000 >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/iv.ilb 0 2000 >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/iv8.ilb 0 2000 >/dev/null 2>&1 && ok || ko "(sh host/tests/ilb_asm_check.sh, ilb000_check.sh on $O/sw4.ilb and $O/sw.ilb)"
  step "68k players: moving loops (ILB_F_WAVE), 4 and 8 tracks"; l=0; for k in sw sw4 iv iv8; do python3 host/tests/make_wave_ilb.py $O/$k.ilb $O/wv_$k.ilb >/dev/null && sh host/tests/ilb_asm_check.sh $O/wv_$k.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/wv_$k.ilb 0 2000 >/dev/null 2>&1 || { l=1; echo "different: wv_$k"; }; done; [ $l = 0 ] && ok || ko "(sh host/tests/ilb_asm_check.sh, ilb000_check.sh on $O/wv_*.ilb)"
  step "stream player: 68020 identical to C, fill by fill"
  sh host/tests/ils_asm_check.sh >$O/ils_asm.txt 2>&1 && ok || ko "(see $O/ils_asm.txt)"
  step "Paula drivers: C and 68020 write the same registers (needs machine68k, vamos' venv)"
  VPY="$(dirname "$(readlink -f "$(command -v "${VAMOS:-vamos}")")")/python3"
  if "$VPY" -c 'import machine68k' 2>/dev/null; then l=0; for k in sw4 wv_sw4 iv wv_iv; do "$VPY" host/tests/paula_regs.py $O/$k.ilb 2000 >>$O/paula_regs.txt 2>&1 || l=1; done; [ $l = 0 ] && ok || ko "(see $O/paula_regs.txt)"; else echo "skipped"; fi
fi
# OctaMED modules: testdata/med is not in the repository (copyrighted songs); skipped when absent
MED="testdata/med/OctaMED Soundstudio"
if [ -d "$MED" ]; then
  step "OctaMED import, every file in testdata/med"
  n=0; bad=0
  for f in "$MED"/*.med "$MED"/*/*.med; do
    [ -f "$f" ] || continue
    n=$((n+1))
    $B/ilarender toilmd "$f" $O/med_rt.ilmd >/dev/null 2>&1 && $B/ilarender info $O/med_rt.ilmd >/dev/null 2>&1 || { bad=$((bad+1)); echo "  failed: $f" >>$O/med_fail.txt; }
  done
  [ $bad = 0 ] && echo "OK ($n files)" || ko "($bad of $n, see $O/med_fail.txt)"
  for t in "Universal Death" "Beat-Sweet-Baby" "Superstitious" "The Seven Spoons"; do        # the baked file played by the C player against the editor's own render
    f=$(find testdata/med -name "$t*.med" | head -1); [ -n "$f" ] || continue
    step "baked ILBK vs the editor: $t"
    $B/ilarender bake "$f" $O/bk.ilb >/dev/null 2>&1 && $B/ilarender ilbplay $O/bk.ilb $O/bk_ilb.wav 0 20 >/dev/null 2>&1
    $B/ilarender render "$f" $O/bk_ref.wav 20 >/dev/null 2>&1
    python3 host/tests/compare_wav.py $O/bk_ref.wav $O/bk_ilb.wav 0.9 1.25 || fail=1
  done
  for t in "Cyril" "-3 Degrees"; do                 # OctaMED export (MMD3, MMD2, MMD1): read back by IlaMED and by OpenMPT
    f=$(find testdata/med -name "$t.med" | head -1); [ -n "$f" ] || continue
    $B/ilarender render "$f" $O/mx_ref.wav 20 >/dev/null 2>&1
    for v in 3 2 1; do
      [ $v = 1 ] && [ "$t" = "Cyril" ] && continue   # 8 tracks: MMD1 is OctaMED's 8-channel mode, ten fixed tempos (reported)
      lv=1.3; [ $v = 1 ] && lv=2.5                  # MMD1 has no volume adjust / mix halving: louder, as reported
      step "OctaMED export MMD$v of $t, read back by IlaMED"
      $B/ilarender tomed "$f" $O/mx.med $v >/dev/null 2>&1 && $B/ilarender render $O/mx.med $O/mx_back.wav 20 >/dev/null 2>&1 && python3 host/tests/compare_wav.py $O/mx_ref.wav $O/mx_back.wav 0.95 $lv || fail=1
      if command -v openmpt123 >/dev/null; then
        step "OctaMED export MMD$v of $t, read by OpenMPT"
        rm -f $O/mx.med.wav; openmpt123 -q --render --no-float --samplerate 44100 --force --end-time 20 $O/mx.med >/dev/null 2>&1
        python3 host/tests/compare_wav.py $O/mx_ref.wav $O/mx.med.wav 0.85 || fail=1
      fi
    done
  done
  if { command -v "${VAMOS:-vamos}" >/dev/null; } && [ -x "${AMIGA_PREFIX:-/opt/amiga}/bin/m68k-amigaos-gcc" ] && command -v vasmm68k_mot >/dev/null; then
    f=$(find testdata/med -name "Universal Death.med" | head -1)
    if [ -n "$f" ]; then
      step "ILBK assembler player (68k, vamos) identical to the C player"
      $B/ilarender bake "$f" $O/bk68.ilb >/dev/null 2>&1 && sh host/tests/ilb_asm_check.sh $O/bk68.ilb >/dev/null 2>&1 && ok || ko "(sh host/tests/ilb_asm_check.sh)"
    fi
    # the 68000 player against its C reference, tick by tick: 8 mixed tracks, a hybrid song, echo, cross echo
    for t in "No Retarger Activated" "Wasteland 2021" "Murderer Of The Techno" "Lotec"; do
      f=$(find testdata/med -name "$t.med" | head -1)
      [ -n "$f" ] || continue
      step "ILBK 68000 player (vamos) identical to its reference: $t"
      $B/ilarender bake "$f" $O/bk000.ilb >/dev/null 2>&1 && sh host/tests/ilb000_check.sh $O/bk000.ilb 0 800 >/dev/null 2>&1 && ok || ko "(sh host/tests/ilb000_check.sh)"
    done
  fi
  if command -v openmpt123 >/dev/null; then
    for t in "Ekg" "A Jig For Ben" "Hypno House" "Space Station" "Moods-Yeah" "Ready For Release"; do   # the last three: synth and hybrid instruments
      cp "$MED/$t.med" $O/medref.med
      step "OctaMED vs OpenMPT: $t"
      $B/ilarender render $O/medref.med $O/medref_ila.wav 20 >/dev/null 2>&1
      openmpt123 -q --render --no-float --samplerate 44100 --force --end-time 20 $O/medref.med >/dev/null 2>&1
      python3 host/tests/compare_wav.py $O/medref_ila.wav $O/medref.med.wav 0.85 || fail=1
    done
  fi
fi
[ $fail = 0 ] && echo "ALL TESTS PASSED" || { echo "SOME TESTS FAILED"; exit 1; }
