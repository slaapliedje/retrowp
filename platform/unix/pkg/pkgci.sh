#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# pkgci.sh make|add|rm|queue STEP|xstart N -- the package's round trip on AMIX or Atari
# System V, run as root in the directory the gate unpacked into
# (host/tools/ci_unix_matrix.sh). A script because a command typed to an
# SVR4 terminal stops at 256 characters. Prints made, installed or
# removed on success; the tool's own words otherwise. queue STEP hands
# STEP to at(1), to run with no terminal, its output in pkg.res ending
# pkgci-end; prints queued, or at's words. For the next minute: SVR4.0's
# at takes `now' as the start of this one, and says "too late". xstart N starts the
# installed xretrowp on the character sheet, in the background, drawing on
# display N of the slirp host (192.168.30.1), with xinst/ as its home and
# CI marker; prints started.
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
queue)
    rm -f pkg.res
    echo "cd $D && sh $D/platform/unix/pkg/pkgci.sh $2 >$D/pkg.res 2>&1; echo pkgci-end >>$D/pkg.res" \
        | at now + 1 minute >at.out 2>&1
    st=$?
    if [ $st -eq 0 ]; then echo queued; else echo "at: exit $st"; cat at.out; ls -l /usr/lib/cron 2>&1 | head; ps -e | grep cron; fi ;;
xstart)
    rm -rf xinst
    mkdir xinst && : >xinst/retrowp.ci || exit 1
    DISPLAY=192.168.30.1:$2 RETROWP_HOME=$D/xinst
    export DISPLAY RETROWP_HOME
    (cd xinst && nohup /usr/bin/xretrowp $D/host/tests/fixtures/CHARSHT.RTF >x.log 2>&1 &)
    echo started ;;
*)
    echo "usage: pkgci.sh make|add|rm|queue STEP|xstart N"; exit 2 ;;
esac
