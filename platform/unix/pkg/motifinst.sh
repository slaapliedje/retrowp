#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# motifinst.sh -- on AMIX, as root, in a directory holding amigaux's
# packages (amixrt, regex, x11r63, motif: https://amigaux.org) and this
# repository's pkgadd admin file: installs them in that order, which is
# their dependency order, for xretrowp to link against
# (host/tools/ci_unix_matrix.sh, the AMIX base image's third boot).
# A script because a command typed to an SVR4 terminal stops at 256
# characters. Prints motif when /opt/amix/X11R6/lib/libXm.so.4 is there.
D=`pwd`
: >inst.log
for p in amixrt regex x11r63 motif; do
    f=`ls $p-*.pkg 2>/dev/null | head -1`
    [ -n "$f" ] || { echo "no $p package"; exit 1; }
    # AMIX's pkgadd asks before running a package's scripts (the class
    # action scripts of x11r63 and motif), whatever the admin file says.
    printf 'y\ny\ny\ny\n' | pkgadd -a $D/admin -d $D/$f all >>inst.log 2>&1
done
if [ -f /opt/amix/X11R6/lib/libXm.so.4 ]; then
    echo motif
else
    tail -20 inst.log
    exit 1
fi
