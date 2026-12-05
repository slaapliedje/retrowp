#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# link.sh OBJECT PROGRAM -- finish one of RetroWP's relocatable objects
# (`make unix-objs`: bin/unix/retrowp.o, bin/unix/wptests.o) into a
# program with THIS machine's linker, start-up files and libraries: its
# C library, curses and sockets. So a package carries none of AMIX's or
# Atari System V's own code (dist/NOTICE.txt), and on ASV the program is
# ASV's own rather than an AMIX one through the amx module.
#
# Needs the C Development Set (ld and /usr/ccs/lib); says so and stops
# without it. The package's postinstall runs it; so do the gates.
O=$1
P=$2
[ -n "$O" ] && [ -n "$P" ] || { echo "usage: link.sh OBJECT PROGRAM"; exit 2; }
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
/usr/ccs/bin/ld -o "$P" $L/crt1.o $L/crti.o $L/values-Xa.o "$O" \
    -L$L -L/usr/lib $CURSES -lsocket $NSL -lc $L/crtn.o || exit 1
chmod 755 "$P"
echo "linked $P"
