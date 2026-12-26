#!/bin/sh
# Builds the release archives from clean: one zip each for the Atari ST,
# Amiga (MUI), Mac and DOS, in build/release/, with SHA256SUMS.
#
#   host/tools/mkrelease.sh
#
# Publishes nothing. It refuses a tree with uncommitted changes, so an
# archive is always some commit's; ALLOW_DIRTY=1 is for trying it out.
# Run the gates (CLAUDE.md, "Testing Baseline") on that commit first.
set -e
cd "$(dirname "$0")/../.."

RETROPLAT="${RETROPLAT:-../retroplat}"
MAC_RETRO68_TOOLCHAIN="${MAC_RETRO68_TOOLCHAIN:-$HOME/opt/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake}"

if [ -z "$ALLOW_DIRTY" ]; then
    for d in . "$RETROPLAT"; do
        if [ -n "$(git -C "$d" status --porcelain)" ]; then
            echo "mkrelease: $d has uncommitted changes" >&2; exit 1
        fi
    done
fi

OUT=build/release
STAGE=$OUT/stage
rm -rf "$OUT" build/atari build/amiga build/dos build/mac
rm -f bin/atari/RETROWP.PRG bin/amiga/RETROWP bin/dos/RETROWP.EXE bin/dos/RETROWP.HLP
mkdir -p "$STAGE"

make atari RETROPLAT="$RETROPLAT"
make amiga-app RETROPLAT="$RETROPLAT"
make dos RETROPLAT="$RETROPLAT"
make build/generated/help_retrowp.h build/WPCJK.FNT build/WPSKK.DIC build/WPJIS.TBL RETROPLAT="$RETROPLAT"
cmake -S host/tools/mac -B build/mac -DCMAKE_TOOLCHAIN_FILE="$MAC_RETRO68_TOOLCHAIN" -G "Unix Makefiles"
cmake --build build/mac
# Runs Rez; without it the disk could carry an old resource fork
# (docs/mac-platform.md).
cmake --build build/mac --target RETROWP_APPL

# pack <machine> <file[=name in the archive]>...
pack() {
    m=$1; shift
    d=$STAGE/$m
    mkdir -p "$d/CLIPART"
    for f in "$@"; do
        src=${f%%=*}; name=${f#*=}
        [ "$name" = "$f" ] && name=$(basename "$src")
        if [ ! -s "$src" ]; then echo "mkrelease: $src is missing or empty" >&2; exit 1; fi
        cp "$src" "$d/$name"
    done
    cp build/WPCJK.FNT build/WPSKK.DIC build/WPJIS.TBL COPYING dist/NOTICE.txt "$d/"
    cp "dist/$m/README.txt" "$d/README.txt"
    cp clipart/*.WMF clipart/CLIPART.TXT "$d/CLIPART/"
    cp clipart/README.txt "$d/CLIPART/README.TXT"
    (cd "$d" && zip -q -X -r "../../retrowp-$m.zip" .)
}

pack atari bin/atari/RETROWP.PRG
pack amiga bin/amiga/RETROWP
pack dos bin/dos/RETROWP.EXE bin/dos/RETROWP.HLP
pack mac build/mac/RETROWP.dsk build/mac/RETROWP.bin=RETROWP.macbinary.bin

(cd "$OUT" && sha256sum retrowp-*.zip > SHA256SUMS && cat SHA256SUMS)
echo "mkrelease: $(git describe --tags --always --dirty) with retroplat $(git -C "$RETROPLAT" describe --tags --always --dirty)"
