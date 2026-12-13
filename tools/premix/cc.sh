# the C "compact" command on a Pocket Gal song: cc.sh code "columns" KB seconds -> build/premix/cc
cd /mnt/SSD_1Tb/Claude/IlaMED; R=build/host/ilarender; O=build/premix/cc; mkdir -p $O
$R compact "$(ls build/pocketgal/vgm/$1\ *.vgm)" $O/m$1.ilmd "$2" ${3:-0} && $R bake $O/m$1.ilmd $O/m$1.ilb > $O/m$1.bake && $R a500 $O/m$1.ilb $O/m$1.wav 0 ${4:-105} > /dev/null
