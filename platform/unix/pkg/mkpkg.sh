#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# mkpkg.sh OUTDIR VERSION -- lay out RetroWP's SVR4 package for AMIX and
# Atari System V (M28 T28.3): OUTDIR/pkginfo, OUTDIR/prototype,
# OUTDIR/copyright and OUTDIR/root, the files at the paths they install
# at. Not relocatable: AMIX's pkgadd asks for a base directory however
# an admin file answers it, and the program looks for /opt/RetroWP. The datastream is made on the machine itself by its own
# pkgmk and pkgtrans: pkgci.sh, beside this, as host/tools/ci_unix_matrix.sh
# runs it there (in the directory holding build/unixpkg):
#
#   sh platform/unix/pkg/pkgci.sh make     -> retrowp.pkg
#
# The package carries no program, only RetroWP's relocatable object
# (`make unix-objs`: our code, the m68k start-up glue and gcc's runtime
# support, under its runtime exception) and link.sh. The postinstall links
# the program on the machine, against ITS OWN C library, curses and
# sockets, so the package contains nothing of AMIX's or Atari System V's,
# and on ASV the program is a native one. That needs the C Development
# Set; without it the postinstall says so and pkgadd reports failure.
#
# Installed:
#   /opt/RetroWP/lib/retrowp.o   the object, and link.sh beside it
#   /opt/RetroWP/lib/retrowp     the program, linked by the postinstall over
#                                a placeholder (a volatile file, so pkgrm
#                                removes it); its Japanese files and its
#                                clipart beside it (where it looks)
#   /opt/RetroWP/bin/retrowp     a two-line sh that runs it by that path
#   /usr/bin/retrowp             a symbolic link to the line above
#   /opt/RetroWP/lib/retrowp-x.o the window version's object (`make
#                                motif-objs`), and lib/xretrowp, linked from
#                                it against the machine's Motif when it has
#                                one (Atari System V; AMIX with amigaux's);
#                                bin/xretrowp and /usr/bin/xretrowp as above
#   /opt/RetroWP/doc             COPYING, NOTICE.txt, README.txt, a sample
#                                retrowp.cfg
# Run from the repository's top, after `make unix-objs` and the data files.
set -e
OUT=$1
VERSION=$2
[ -n "$OUT" ] && [ -n "$VERSION" ] || { echo "usage: mkpkg.sh OUTDIR VERSION" >&2; exit 2; }

rm -rf "$OUT/root" "$OUT/preremove"
R="$OUT/root/opt/RetroWP"
mkdir -p "$R/bin" "$R/lib/clipart" "$R/doc"

cp bin/unix/retrowp.o "$R/lib/retrowp.o"
cp platform/unix/pkg/link.sh "$R/lib/link.sh"
cp platform/unix/pkg/dsostub.c "$R/lib/dsostub.c"   # link.sh's, for amigaux's Motif
printf '#!/bin/sh\necho "RetroWP was not linked when it was installed: it needs the C"\necho "Development Set. Install that, then pkgadd RetroWP again."\nexit 1\n' >"$R/lib/retrowp"
# The window version, when it was built (`make motif-objs`, which needs
# Atari System V's X headers): its object, its placeholder and its links.
X=
if [ -f bin/unix/retrowp-x.o ]; then
    X=1
    cp bin/unix/retrowp-x.o "$R/lib/retrowp-x.o"
    printf '#!/bin/sh\necho "The window version of RetroWP needs Motif, which this system did not"\necho "have when RetroWP was installed; retrowp, on a terminal, works without."\nexit 1\n' >"$R/lib/xretrowp"
    # amigaux's X and Motif live outside /usr/lib; harmless where they are not.
    printf '#!/bin/sh\nLD_LIBRARY_PATH=/opt/amix/X11R6/lib:/opt/amix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\nexport LD_LIBRARY_PATH\nexec /opt/RetroWP/lib/xretrowp "$@"\n' >"$R/bin/xretrowp"
    chmod 755 "$R/bin/xretrowp" "$R/lib/xretrowp"
fi
cp build/WPCJK.FNT build/WPSKK.DIC build/WPJIS.TBL "$R/lib/"
cp clipart/*.WMF clipart/CLIPART.TXT clipart/README.txt "$R/lib/clipart/"
printf '#!/bin/sh\nexec /opt/RetroWP/lib/retrowp "$@"\n' >"$R/bin/retrowp"
chmod 755 "$R/bin/retrowp" "$R/lib/link.sh" "$R/lib/retrowp"
cp COPYING dist/NOTICE.txt dist/unix/README.txt docs/retrowp.cfg "$R/doc/"

cat >"$OUT/pkginfo" <<EOF
PKG=RetroWP
NAME=RetroWP word processor
ARCH=m68k
VERSION=$VERSION
CATEGORY=application
VENDOR=The RetroWP authors
CLASSES=none
EOF

# pkgadd shows this before it installs anything.
cat >"$OUT/copyright" <<'EOF'
RetroWP is free software under the GNU General Public License, version 2
or (at your option) any later version, and comes with NO WARRANTY.
Source: https://github.com/slaapliedje/retrowp

/opt/RetroWP/doc/COPYING is the licence; /opt/RetroWP/doc/NOTICE.txt
lists what else the program contains and the terms of each.
EOF

# Link on the machine, over the placeholder. A failed link fails pkgadd,
# which leaves the package partially installed and the placeholder saying
# why: install the C Development Set and pkgadd again. The program is the
# package's own volatile file (v in the prototype), so pkgrm removes it
# with no script of its own: a package with a removal script makes AMIX's
# pkgrm ask about it from a child process that cannot be answered, and
# its stock installf -f dies of a bus error.
# The window version only where there is a Motif to link it against; its
# placeholder says so otherwise, and the terminal version is installed
# either way.
cat >"$OUT/postinstall" <<'EOF'
L=/opt/RetroWP/lib
sh $L/link.sh $L/retrowp.o $L/retrowp || exit 1
[ -f $L/retrowp-x.o ] && { sh $L/link.sh $L/retrowp-x.o $L/xretrowp motif || echo "xretrowp, the window version, is not linked."; }
exit 0
EOF

# The prototype: absolute paths (pkgmk -r finds each under OUTDIR/root),
# owner bin, as SVR4's own packages.
{
    echo "i pkginfo"
    echo "i copyright"
    echo "i postinstall"
    echo "d none /opt/RetroWP 0755 bin bin"
    (cd "$OUT/root" && find opt/RetroWP -mindepth 1 | sort) | while IFS= read -r p; do
        if [ -d "$OUT/root/$p" ]; then
            echo "d none /$p 0755 bin bin"
        elif [ "$p" = opt/RetroWP/lib/retrowp ] || [ "$p" = opt/RetroWP/lib/xretrowp ]; then
            echo "v none /$p 0755 bin bin"
        elif [ -x "$OUT/root/$p" ]; then
            echo "f none /$p 0755 bin bin"
        else
            echo "f none /$p 0644 bin bin"
        fi
    done
    echo "s none /usr/bin/retrowp=/opt/RetroWP/bin/retrowp"
    [ -n "$X" ] && echo "s none /usr/bin/xretrowp=/opt/RetroWP/bin/xretrowp"
} >"$OUT/prototype"
echo "$OUT: RetroWP $VERSION, $(grep -c '^f ' "$OUT/prototype") files"
