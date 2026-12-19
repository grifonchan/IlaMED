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
step "ProTracker E0x, E3x-E7x, EDx, EEx in the game player"; $B/ptcmd_test 2 60 $O/ptcmd.ilb >$O/ptcmd.txt && ok || ko "(see $O/ptcmd.txt)"
step "the same commands, sound against the editor"; python3 host/tests/make_ptfx_mod.py $O/ptc.mod cmds && $B/ilarender bake $O/ptc.mod $O/ptc.ilb >/dev/null && $B/ilarender ilbplay $O/ptc.ilb $O/ptc_ilb.wav 0 12 >/dev/null && $B/ilarender render $O/ptc.mod $O/ptc.wav 12 >/dev/null && python3 host/tests/compare_wav.py $O/ptc.wav $O/ptc_ilb.wav 0.9 1.3 || fail=1
step "glissando and waveforms, sound against the editor"; for k in 0 1 2 3; do python3 host/tests/make_ptfx_mod.py $O/ptw.mod wave$k && $B/ilarender bake $O/ptw.mod $O/ptw.ilb >/dev/null && $B/ilarender ilbplay $O/ptw.ilb $O/ptw_ilb.wav 0 8 >/dev/null && $B/ilarender render $O/ptw.mod $O/ptw.wav 8 >/dev/null && python3 host/tests/compare_wav.py $O/ptw.wav $O/ptw_ilb.wav 0.9 1.3 || fail=1; done
step "compact: the OPL's rhythm drums are all there"; python3 host/tests/make_opl_drums_vgm.py $O/opldr.vgm && $B/ilarender compact $O/opldr.vgm $O/opldr.ilmd auto 0 | grep -q '^80 notes' && ok || ko "(ilarender compact $O/opldr.vgm: 80 notes expected)"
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
