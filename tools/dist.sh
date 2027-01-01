#!/bin/sh
# IlaMED - build the distribution archives in dist/:
#   IlaMED-<ver>-windows-x64.zip   IlaMED.exe, SDL3.dll, libwinpthread-1.dll, plugins/*.dll
#   IlaMED-<ver>-linux-x86_64.tar.gz   ilamed, plugins/*.so (needs the system SDL3)
#   IlaMED-<ver>-amiga.lha         IlaMED, plugins/*.ilp
#   IlaMED-<ver>-src.tar.gz        the complete source of the committed tree
# Each binary package carries the manual, README, the license and the source
# archive (GPL: whoever gets the programs gets the source with them).
# Run from the repository root after "make amiga plugins linux windows";
# commit first, so that the source archive matches the programs.
# License: GPL-2.0-or-later
set -e
VER=$(sed -n 's/.*ILA_VERSION_STR "\(.*\)".*/\1/p' core/ila_types.h)
OUT=dist
STAGE=build/dist-stage
mkdir -p "$OUT"
rm -rf -- "$STAGE"
mkdir -p "$STAGE"

if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "dist: WARNING - uncommitted changes: the source archive (HEAD) will not match the programs" >&2
fi
SRC="IlaMED-$VER-src.tar.gz"
git archive --format=tar --prefix="IlaMED-$VER-src/" HEAD | gzip -9 > "$OUT/$SRC"

docs() {   # $1 = destination folder
    mkdir -p "$1/docs" "$1/source"
    cp README.md COPYING "$1/"
    mkdir -p "$1/licenses"      # BSD-3 code in the binaries: its notice travels with them
    cp third_party/mame/LICENSE "$1/licenses/MAME-LICENSE.txt"
    cp third_party/ymfm/LICENSE "$1/licenses/ymfm-LICENSE.txt"
    cp docs/MANUAL.md docs/PLUGINS.md docs/chip_supportati.md "$1/docs/"
    cp "$OUT/$SRC" "$1/source/"
}

# Windows
W="$STAGE/IlaMED-$VER-windows-x64"
mkdir -p "$W/plugins"
cp build/windows/IlaMED.exe build/windows/SDL3.dll build/windows/libwinpthread-1.dll "$W/"
cp build/windows/plugins/*.dll "$W/plugins/"
docs "$W"
# licenses of the bundled Windows libraries (zlib for SDL3, MinGW-w64 runtime for winpthreads)
mkdir -p "$W/licenses"
cp deps/sdl3-mingw/SDL3-*/LICENSE.txt "$W/licenses/SDL3-LICENSE.txt"
cp /usr/share/licenses/mingw-w64-winpthreads/COPYING.MinGW-w64-runtime.txt "$W/licenses/winpthreads-COPYING.txt"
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
cp build/amiga/IlaMED amiga/IlaMED.info "$A/"
cp build/amiga/plugins/*.ilp "$A/plugins/"
docs "$A"
rm -f "$OUT/IlaMED-$VER-amiga.lha"
(cd "$STAGE" && /opt/amiga/bin/lha -aq "../../$OUT/IlaMED-$VER-amiga.lha" IlaMED >/dev/null)

ls -l "$OUT"
