#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# pkgci.sh make|add|rm -- the package's round trip on AMIX or Atari
# System V, run as root in the directory the gate unpacked into
# (host/tools/ci_unix_matrix.sh). A script because a command typed to an
# SVR4 terminal stops at 256 characters. Prints made, installed or
# removed on success; the tool's own words otherwise.
# admin, beside this, answers pkgadd's and pkgrm's questions (AMIX has no
# nocheck file of its own; Atari System V has).
D=`pwd`
case "$1" in
make)
    rm -rf spool retrowp.pkg
    mkdir spool
    (cd build/unixpkg && pkgmk -o -r $D/build/unixpkg/root -d $D/spool -f prototype) \
        >pkgmk.out 2>&1 || { tail -15 pkgmk.out; exit 1; }
    : >retrowp.pkg          # SVR4.0's pkgtrans takes a name it cannot find as a device
    pkgtrans -s $D/spool $D/retrowp.pkg RetroWP >>pkgmk.out 2>&1 || { tail -15 pkgmk.out; exit 1; }
    chmod 644 retrowp.pkg
    echo made ;;
add)
    # Not -n: AMIX's pkgadd will not run a package's scripts (the
    # postinstall links the program) without asking, whatever the admin
    # file says. The y answers it. (The package has no removal script,
    # so pkgrm -n asks nothing.)
    printf 'y\ny\ny\n' | pkgadd -a $D/platform/unix/pkg/admin -d $D/retrowp.pkg RetroWP >pkgadd.out 2>&1
    if [ -f /opt/RetroWP/lib/retrowp ] && [ -f /usr/bin/retrowp ]; then
        echo installed
    else
        tail -15 pkgadd.out
        ls -l /usr/bin/retrowp /opt/RetroWP /opt/RetroWP/lib 2>&1 | head -20
        grep RetroWP /var/sadm/install/contents | head -5
        exit 1
    fi ;;
rm)
    pkgrm -n -a $D/platform/unix/pkg/admin RetroWP </dev/null >pkgrm.out 2>&1
    if [ -d /opt/RetroWP ] || [ -f /usr/bin/retrowp ]; then
        tail -15 pkgrm.out; exit 1
    fi
    echo removed ;;
*)
    echo "usage: pkgci.sh make|add|rm"; exit 2 ;;
esac
