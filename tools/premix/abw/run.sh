# run.sh LABEL songs... : ILBK size and whole-mix distance of the ILBK player's output from the original
cd /mnt/SSD_1Tb/Claude/IlaMED; S=/mnt/SSD_1Tb/Claude/IlaMED/build/premix; R=build/host/ilarender; W=$S/abw; l=$1; shift
export ILA_V2S_BEAT=${ILA_V2S_BEAT-1} ILA_V2S_QUALITY=2 ILA_V2S_LOOPS=${LOOPS:-200,998,22050}
for n in "$@"; do case $n in p*) f=$(sed -n ${n#p}p $S/pg.txt); o=$W/o$n.wav; [ -f $o ] || $R vgm "$f" $o 60 >/dev/null;; *) f=$(ls /mnt/Giochi/AmigaShare/VGM/Cadash_vgm/$n*.vgm); o=$S/cadash/o$n.wav;; esac
$R vgm2ilmd "$f" $W/$n$l.ilmd >/dev/null; $R bake $W/$n$l.ilmd $W/$n$l.ilb >/dev/null; $R ilbplay $W/$n$l.ilb $W/$n$l.wav 0 60 >/dev/null; echo "$(stat -c %s $W/$n$l.ilb) $(python3 $W/mix.py $o $W/$n$l.wav)"; done
