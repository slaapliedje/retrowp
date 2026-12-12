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
# CI marker; prints started. xamix does the same on AMIX's own screen
# (starting its X server and twm first); xstop ends them.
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
        # The window version, when the package has it: linked, or still
        # the placeholder that says it needs Motif (and why, from pkgadd).
        if [ -f /opt/RetroWP/lib/retrowp-x.o ]; then
            # (No `!': AMIX's sh has none.)
            if [ ! -f /opt/RetroWP/lib/xretrowp ] ||
               grep 'needs Motif' /opt/RetroWP/lib/xretrowp >/dev/null 2>&1; then
                echo xunlinked; tail -25 pkgadd.out
            else
                echo xlinked
            fi
        fi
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
xamix)
    # AMIX draws on its own screen: its X11R4 server, Xdmi, on :0. amigaux's
    # X11R6.3 clients cannot use the R4 server's local pipe, so xretrowp
    # goes over TCP loopback, which the server refuses unless X0.hosts names
    # it (and it rereads that file whenever its last client leaves). twm
    # must place windows itself: it would wait for a click Amiberry cannot
    # send. -geometry +0+0 puts the window under the pointer, which starts
    # mid-screen, so twm gives it the keys.
    rm -rf xinst
    mkdir xinst && : >xinst/retrowp.ci || exit 1
    grep 127.0.0.1 /etc/X0.hosts >/dev/null 2>&1 || printf 'localhost\n127.0.0.1\n' >>/etc/X0.hosts
    printf 'RandomPlacement\nNoGrabServer\n' >/.twmrc
    (nohup /usr/bin/X11/Xdmi :0 >xinst/xs.log 2>&1 &)
    n=0
    until /usr/bin/X11/xdpyinfo -display :0 >/dev/null 2>&1; do
        n=`expr $n + 1`
        [ $n -lt 40 ] || { echo "Xdmi did not answer"; tail -5 xinst/xs.log; exit 1; }
        sleep 3
    done
    (HOME=/ DISPLAY=:0 nohup /usr/bin/X11/twm >xinst/twm.log 2>&1 &)
    sleep 10
    DISPLAY=127.0.0.1:0 RETROWP_HOME=$D/xinst
    export DISPLAY RETROWP_HOME
    (cd xinst && nohup /usr/bin/xretrowp -geometry +0+0 $D/host/tests/fixtures/CHARSHT.RTF >x.log 2>&1 &)
    echo started ;;
xstop)
    # Ends what xamix started (xretrowp may already be gone).
    for p in xretrowp twm Xdmi; do
        ps -e | grep " $p\$" | awk '{print $1}' | while read i; do kill $i; done
    done
    echo stopped ;;
*)
    echo "usage: pkgci.sh make|add|rm|queue STEP|xstart N|xamix|xstop"; exit 2 ;;
esac
