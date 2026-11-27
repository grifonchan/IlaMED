#!/bin/sh
# IlaMED - build the distribution archives in dist/:
#   IlaMED-<ver>-windows-x64.zip   IlaMED.exe, SDL3.dll, libwinpthread-1.dll, plugins/*.dll
#   IlaMED-<ver>-linux-x86_64.tar.gz   ilamed, plugins/*.so (needs the system SDL3)
#   IlaMED-<ver>-amiga.lha         IlaMED, plugins/*.ilp
# each with the manual, README and the license. Run from the repository root
# after "make amiga plugins linux windows".
# License: GPL-2.0-or-later
set -e
VER=$(sed -n 's/.*ILA_VERSION_STR "\(.*\)".*/\1/p' core/ila_types.h)
OUT=dist
STAGE=build/dist-stage
mkdir -p "$OUT"
rm -rf -- "$STAGE"
mkdir -p "$STAGE"

docs() {   # $1 = destination folder
    mkdir -p "$1/docs"
    cp README.md COPYING "$1/"
    cp docs/MANUAL.md docs/PLUGINS.md "$1/docs/"
}

# Windows
W="$STAGE/IlaMED-$VER-windows-x64"
mkdir -p "$W/plugins"
cp build/windows/IlaMED.exe build/windows/SDL3.dll build/windows/libwinpthread-1.dll "$W/"
cp build/windows/plugins/*.dll "$W/plugins/"
docs "$W"
(cd "$STAGE" && rm -f "../../$OUT/IlaMED-$VER-windows-x64.zip" && zip -qr "../../$OUT/IlaMED-$VER-windows-x64.zip" "IlaMED-$VER-windows-x64")

# Linux
L="$STAGE/IlaMED-$VER-linux-x86_64"
mkdir -p "$L/plugins"
cp build/linux/ilamed "$L/"
strip "$L/ilamed"
cp build/linux/plugins/*.so "$L/plugins/"
docs "$L"
tar -C "$STAGE" -czf "$OUT/IlaMED-$VER-linux-x86_64.tar.gz" "IlaMED-$VER-linux-x86_64"

# Amiga (LhA, as usual on Aminet)
A="$STAGE/IlaMED"
mkdir -p "$A/plugins"
cp build/amiga/IlaMED "$A/"
cp build/amiga/plugins/*.ilp "$A/plugins/"
docs "$A"
rm -f "$OUT/IlaMED-$VER-amiga.lha"
(cd "$STAGE" && /opt/amiga/bin/lha -aq "../../$OUT/IlaMED-$VER-amiga.lha" IlaMED >/dev/null)

ls -l "$OUT"
