S=/mnt/SSD_1Tb/Claude/IlaMED/build/premix; W=$S/abw; cd /mnt/SSD_1Tb/Claude/IlaMED; ok=0
for f in /mnt/Giochi/AmigaShare/VGM/Cadash_vgm/*.vgm build/pocketgal/vgm/2[1-4]*.vgm build/pocketgal/vgm/31*.vgm; do for q in 0 2; do
ILA_V2S_QUALITY=$q $S/head060/build/host/ilarender vgm2ilmd "$f" $W/sa.ilmd >/dev/null; ILA_V2S_QUALITY=$q build/host/ilarender vgm2ilmd "$f" $W/sb.ilmd >/dev/null
if cmp -s $W/sa.ilmd $W/sb.ilmd; then ok=$((ok+1)); else echo "diverso q$q $f"; fi; done; done; echo "identici: $ok"
