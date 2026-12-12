#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# link.sh OBJECT PROGRAM [motif] -- finish one of RetroWP's relocatable
# objects (`make unix-objs`: bin/unix/retrowp.o, bin/unix/wptests.o;
# `make motif-objs`: bin/unix/retrowp-x.o) into a program with THIS
# machine's linker, start-up files and libraries: its C library, curses
# or (with motif) its Motif, Xt and Xlib, and sockets. So a package carries none of AMIX's or
# Atari System V's own code (dist/NOTICE.txt), and on ASV the program is
# ASV's own rather than an AMIX one through the amx module.
#
# Needs the C Development Set (ld and /usr/ccs/lib); says so and stops
# without it. The package's postinstall runs it; so do the gates.
O=$1
P=$2
[ -n "$O" ] && [ -n "$P" ] || { echo "usage: link.sh OBJECT PROGRAM [motif]"; exit 2; }
L=/usr/ccs/lib
for f in /usr/ccs/bin/ld $L/crt1.o $L/crti.o $L/values-Xa.o $L/crtn.o; do
    if [ ! -f $f ]; then
        echo "RetroWP is linked here, against this system's own libraries,"
        echo "and that needs the C Development Set: $f is missing."
        exit 1
    fi
done
# Curses under either of its SVR4 names; libnsl where the sockets need it.
CURSES=-lcurses
[ -f $L/libcurses.a ] || [ -f /usr/lib/libcurses.a ] || CURSES=-ltermlib
NSL=
[ -f /usr/lib/libnsl.so ] || [ -f $L/libnsl.a ] || [ -f /usr/lib/libnsl.a ] && NSL=-lnsl
# The window version: Motif (amigaux's on AMIX, or Atari System V's own
# 1.1), with Xt and Xlib under it, in place of curses.
UI=$CURSES
XL=
if [ "$3" = motif ]; then
    AMX=/opt/amix/X11R6/lib
    if [ -f $AMX/libXm.so ]; then
        # amigaux's Motif 2.3.8 and X11R6.3 (AMIX, or ASV through apkg),
        # shared libraries outside /usr/lib: their directories go into the
        # program for the run-time linker (LD_RUN_PATH; bin/xretrowp also
        # sets LD_LIBRARY_PATH). Motif 2 takes Xext, Xp, SM and ICE, and
        # amigaux's regex.
        LD_RUN_PATH=$AMX:/opt/amix/lib
        export LD_RUN_PATH
        # amigaux builds them with a current GCC, and this ld cannot read
        # what that writes. So the link is against stubs: native libraries
        # that AMIX's own cc and ld -G build from source dsostub.c writes
        # (every function and data object each library exports, under its
        # soname), in a directory that goes when the link is done. The
        # program names amigaux's libraries, and loads them at run time.
        # Searched first: stock AMIX's own X11R4 libXt and libX11 in
        # /usr/lib would otherwise be taken under amigaux's Motif.
        T=/tmp/rwpstub.$$
        rm -rf $T
        mkdir $T || exit 1
        trap 'rm -rf $T' 0
        CC=/usr/ccs/bin/cc
        [ -x $CC ] || CC=cc
        $CC -o $T/dsostub `dirname $0`/dsostub.c || { echo "dsostub.c did not compile."; exit 1; }
        for l in $AMX/libXm.so $AMX/libXp.so $AMX/libXext.so $AMX/libXt.so \
                 $AMX/libSM.so $AMX/libICE.so $AMX/libX11.so /opt/amix/lib/libregex.so; do
            so=`$T/dsostub $l $T/s.c` || exit 1
            (cd $T && $CC -c s.c) || { echo "the stub for $l did not compile."; exit 1; }
            /usr/ccs/bin/ld -G -h $so -o $T/`basename $l` $T/s.o || exit 1
        done
        XL="-L$T"
        UI="-lXm -lXp -lXext -lXt -lSM -lICE -lX11 -lregex"
    elif [ -f /usr/lib/libXm.so ] || [ -f /usr/lib/libXm.a ] || [ -f /usr/X/lib/libXm.so ]; then
        # The system's own Motif (Atari System V's 1.1). ASV's libXm takes
        # regcmp and regex from libgen, which it does not name itself.
        GEN=
        [ -f /usr/ccs/lib/libgen.a ] || [ -f /usr/lib/libgen.a ] || [ -f /usr/lib/libgen.so ] && GEN=-lgen
        UI="-L/usr/X/lib -lXm -lXt -lX11 $GEN"
    else
        echo "The window version of RetroWP needs Motif (libXm), which is not here."
        exit 1
    fi
fi
# To a new name, then over the program: a link that fails leaves the
# placeholder there, saying what is missing.
rm -f "$P.new"
/usr/ccs/bin/ld -o "$P.new" $L/crt1.o $L/crti.o $L/values-Xa.o "$O" \
    $XL -L$L -L/usr/lib $UI -lsocket $NSL -lc $L/crtn.o || { rm -f "$P.new"; exit 1; }
chmod 755 "$P.new"
mv -f "$P.new" "$P" || exit 1
echo "linked $P"
