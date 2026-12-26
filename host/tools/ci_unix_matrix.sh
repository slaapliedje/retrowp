#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# RetroWP on Unix, in emulators (M28 T28.3): Atari System V on a TT030 in
# Hatari, and AMIX on an A4000 in Amiberry. On each machine, the one static
# AMIX build (docs/unix-platform.md):
#   tests  bin/unix/wptests, the host suite, every case passing and at
#          least WP_UNIX_MIN_CASES of them run
#   app    bin/unix/retrowp opens the character sheet on a VT100, takes
#          three keys, paints, quits on F7, and its CI marker says what it
#          opened (host/tools/unix_ci.py, the app check)
#   pkg    the machine's own pkgmk and pkgtrans make retrowp.pkg from
#          `make unix-pkg`'s files; pkgadd installs it, the app check runs
#          again as /usr/bin/retrowp, and pkgrm takes it all out. ASV's
#          copy comes back as $CI_DIR/retrowp.pkg (never released from
#          here: dist/NOTICE.txt, AMIX's C library)
#   xapp   on ASV, inside pkg: /usr/bin/xretrowp, the Motif version the
#          postinstall linked against ASV's own Motif, opens the character
#          sheet in a window on an Xvfb here (ASV reaches it over the
#          emulated network as 192.168.30.1:N), its CI marker names the
#          same document, it takes a click and End, and quits on F7; the
#          window is kept as $CI_DIR/asv-xretrowp.png. Only when the
#          package has the window version (Atari System V's X headers at
#          ASV_X11_INC when it was built).
#
# Nothing of either system is in this repository: the disk images, the
# AMIX kernel and sysroot, the Kickstart, the patched emulators and the
# passwords are named by the variables below, and a machine whose pieces
# are missing is SKIPPED with the reason, as the other matrices skip an
# absent toolchain. Each run boots a copy; the image named is never written.
#
# Prints "UNIX MATRIX: N passed, M failed, K skipped"; exits non-zero on a
# failure. UNIX_CI_ONLY=asv|amix runs one machine; UNIX_CI_SKIP_TESTS=1
# leaves out the suite (to look at the other checks); UNIX_CI_HOLD=1 keeps
# each machine up after its checks until $WP_UNIX_CI_DIR/release exists,
# to look around in it (unix_ci.py run telnet:127.0.0.1:2454 for ASV,
# telnet:127.0.0.1:5577 for AMIX).
set -u

cd "$(dirname "$0")/../.."
. host/tools/display_lib.sh
REPO="$(pwd)"
TOOL="python3 -I $REPO/host/tools/unix_ci.py"

# ---- where things are ---------------------------------------------------
CI_DIR="${WP_UNIX_CI_DIR:-$REPO/build/unixci}"   # two disk images' worth (~800 MB)
EXPECT="${UNIX_CI_EXPECT:-doc paras=87 pictures=0 drawings=2 rows=16 frames=1}"
MIN_CASES="${WP_UNIX_MIN_CASES:-780}"
TEST_SECS="${WP_UNIX_TEST_SECS:-5400}"

# Atari System V: a disk image with the service pack's amx module and a
# dev login, a Hatari with the TT fixes, and the pack's launcher.
ASV_IMAGE="${ASV_IMAGE:-$HOME/dev/asv/vimtest/asv.img}"
HATARI_ASV="${HATARI_ASV:-$HOME/dev/hatari-asv/build/src/hatari}"
ASV_LAUNCH="${ASV_LAUNCH:-$HOME/dev/asv/sp1/tools/hatari-asv.sh}"
ASV_TELNET="${ASV_TELNET:-2454}"
ASV_FTP="${ASV_FTP:-2451}"
export UNIX_CI_ROOT_PASS="${UNIX_CI_ROOT_PASS:-$HOME/dev/asv/.asvpass}"
export UNIX_CI_DEV_PASS="${UNIX_CI_DEV_PASS:-$HOME/dev/asv/.asvpass-dev}"
# xretrowp's display: Liberation's faces under the core X names the
# document asks for (Times, Helvetica, Courier).
X_FONTS_SRC="${X_FONTS_SRC:-/usr/share/fonts/liberation}"

# AMIX: an image that boots with AMIX_KERNEL in its AmigaBoot partition,
# the 53C770-patched Amiberry, an A4000 Kickstart, amitools' xdftool (to
# put the kernel there) and ufs1.py (to put the files on the UFS root).
AMIX_IMAGE="${AMIX_IMAGE:-$HOME/dev/amix/images/amix-xsurf.hdf}"
AMIX_KERNEL="${AMIX_KERNEL:-$HOME/dev/amix/images/unix.log9}"
AMIBERRY="${AMIBERRY:-$HOME/dev/amix/amiberry-src/build/amiberry}"
AMIX_KICKSTART="${AMIX_KICKSTART:-$HOME/Amiberry/ROMs/A4000.47.115.rom}"
XDFTOOL="${XDFTOOL:-$HOME/dev/amix/venv/bin/xdftool}"
AMIX_UFS1="${AMIX_UFS1:-$HOME/dev/amix/tools/ufs1.py}"
AMIX_ROOT_SECTOR="${AMIX_ROOT_SECTOR:-1024}"
AMIX_SERIAL="${AMIX_SERIAL:-5575}"
# serial_hold.py holds Amiberry's port open (its carrier drops whenever
# the client goes, which hangs AMIX's line up) and relays it here.
AMIX_RELAY="${AMIX_RELAY:-$((AMIX_SERIAL + 1))}"
# AMIX's telnet, forwarded by Amiberry's slirp from 127.0.0.1 (its
# X-Surf 100 and the ping in /etc/inet/network-config, below). Amiberry's
# own slirp listens on every interface, and AMIX's root has no password:
# the Amiberry this gate runs binds its forwards to loopback (a local
# change to src/slirp/socket.cpp's solisten), never a stock one.
AMIX_TELNET="${AMIX_TELNET:-$((AMIX_SERIAL + 2))}"
SLOT_BYTES=41943040         # /home/rwpci.slot: the files go into it offline (40 MB:
                            # amigaux's X11R6.3 and Motif packages pass through it)
# The C Development Set (ld's start-up files, libc, curses), which the
# package links against as it installs: segment 04 of the AMIX 2.1 tape,
# a cpio archive of the files from /. The stock image has only ld.
AMIX_TAPE="${AMIX_TAPE:-$HOME/dev/amix/media/amix_2.1_tape_part1.tar.bz2}"
AMIX_CDEV_SEG="${AMIX_CDEV_SEG:-Tape_Amiga_Unix_2.1/04}"
# For xretrowp on AMIX: amigaux's packages (https://amigaux.org, the 1.1
# repository), amixrt, regex, x11r63 and motif, put in the base image by
# a third boot. Without them AMIX has no Motif and its window check is
# skipped. Never in this repository.
AMIX_MOTIF_PKGS="${AMIX_MOTIF_PKGS:-$HOME/opt/amigaux-pkgs}"

PASS=0
FAIL=0
SKIP=0
FAILED=""
ok()   { echo "PASS: $1"; PASS=$((PASS + 1)); }
bad()  {   # one machine counts once, however many of its checks fail
    echo "FAIL: $1 -- $2"
    _bm="${1%-pkg}"; _bm="${_bm%-x}"
    case " $FAILED " in *" $_bm "*) ;; *) FAIL=$((FAIL + 1)); FAILED="$FAILED $_bm" ;; esac
}
skip() { echo "SKIP: $1 -- $2"; SKIP=$((SKIP + 1)); }
only() { [ -z "${UNIX_CI_ONLY:-}" ] || [ "$UNIX_CI_ONLY" = "$1" ]; }
hold() {
    [ "${UNIX_CI_HOLD:-0}" = 1 ] || return 0
    rm -f "$CI_DIR/release"
    echo "$1: held; touch $CI_DIR/release to go on"
    while [ ! -e "$CI_DIR/release" ]; do sleep 5; done
}

# The first of the named files that is missing, or nothing.
missing() {
    for _m in "$@"; do [ -e "$_m" ] || { echo "$_m"; return; }; done
}

port_busy() { ss -ltn 2>/dev/null | grep -q ":$1 "; }

finish() {
    echo "=================================="
    echo "UNIX MATRIX: $PASS passed, $FAIL failed, $SKIP skipped"
    if [ "$FAIL" -ne 0 ]; then
        echo "Failed:$FAILED"
        exit 1
    fi
    exit 0
}

# ---- the build -----------------------------------------------------------
MANX="${MANX:-$HOME/dev/manx}"
ASV_CROSS="${ASV_CROSS:-$HOME/dev/amix/ashnazag/toolchain/amix}"
AMIX_SYSROOT="${AMIX_SYSROOT:-$HOME/opt/amix-sysroot/sysroot}"
_gone="$(missing "$MANX/toolchain/sysv4-cc" "$ASV_CROSS/bin/m68k-cbm-sysv4-as" "$AMIX_SYSROOT")"
if [ -n "$_gone" ]; then
    skip asv "no SVR4 toolchain ($_gone)"
    skip amix "no SVR4 toolchain ($_gone)"
    finish
fi
mkdir -p "$CI_DIR"
if ! make MANX="$MANX" ASV_CROSS="$ASV_CROSS" AMIX_SYSROOT="$AMIX_SYSROOT" \
        unix-tests unix unix-pkg >"$CI_DIR/build.log" 2>&1; then
    tail -20 "$CI_DIR/build.log"
    echo "UNIX MATRIX: build failed"
    exit 1
fi

# What the tests read, by the paths they read it at, and the two programs.
TAR="$CI_DIR/rwpci.tar"
tar --format=ustar --owner=0 --group=0 -cf "$TAR" \
    build/WPCJK.FNT build/WPSKK.DIC build/WPJIS.TBL host/tests/fixtures clipart \
    docs/retrowp.cfg docs/help services/spell/data build/unixpkg platform/unix/pkg -C bin/unix wptests retrowp

# ---- on a machine with a root shell at $1, files in directory $2 ----------
# gap $1 target: the pause between two logins. AMIX's serial login is
# init's respawned ttymon, which a logout ends: more than about ten in two
# minutes and init switches it off ("respawning too rapidly"), so 30 s
# there. A telnet login is a new process each time: 10 s.
gap() {
    case "$1" in serial:*) sleep 30 ;; *) sleep 10 ;; esac
}

# The suite runs in the background (a login may not outlast it) and is
# polled; its last line is "N/M test cases passed (K skipped)".
run_suite() {   # $1 target, $2 dir, $3 label
    _go="cd $2 && rm -f out.txt rc.txt core && (nohup sh -c './wptests; echo \$? > rc.txt' > out.txt 2>&1 &) && echo started"
    $TOOL run "$1" 60 "$_go" | grep -q started || $TOOL run "$1" 60 "$_go" | grep -q started || {
        bad "$3" "the suite would not start"; return 1; }
    _end=$(( $(date +%s) + TEST_SECS ))
    _last=""
    _gone=0
    while [ "$(date +%s)" -lt "$_end" ]; do
        gap "$1"
        _prev="$_last"
        _last="$($TOOL run "$1" 60 "tail -1 $2/out.txt" 2>/dev/null | tail -1)"
        case "$_last" in *"test cases passed"*) break ;; esac
        # Gone twice running, not once, and only while out.txt has stopped
        # growing: a ps that fails (no memory to fork in, mid-suite) also
        # counts 0. So ps's listing must be written whole before it counts:
        # a ps that could not run says nothing, not 0. (ASV suites that
        # ended early at one test, 2026-12-25 and perhaps the days before,
        # had crashed, a Hatari bug: docs/unix-platform.md, "A crash on emulated ASV".)
        if [ "$_last" = "$_prev" ] &&
           [ "$($TOOL run "$1" 60 "ps -e > /tmp/wpps 2>/dev/null && test -s /tmp/wpps && grep -c wptests /tmp/wpps; rm -f /tmp/wpps" 2>/dev/null | tail -1)" = "0" ]; then
            _gone=$((_gone + 1))
        else
            _gone=0
        fi
        if [ "$_gone" -ge 2 ]; then
            _last="$($TOOL run "$1" 60 "tail -1 $2/out.txt" 2>/dev/null | tail -1)"
            echo "$3: wptests not running, and out.txt unchanged, twice"
            break
        fi
    done
    echo "$3 tests: ${_last:-no result}"
    _n="$(echo "$_last" | sed -n 's#^\([0-9]*\)/\([0-9]*\) test cases passed.*#\1#p')"
    _m="$(echo "$_last" | sed -n 's#^\([0-9]*\)/\([0-9]*\) test cases passed.*#\2#p')"
    if [ -z "$_n" ]; then
        # An exit code says the suite ended (over 128, by a signal); none,
        # that it was still running, or that its shell went with it.
        echo "$3: $($TOOL run "$1" 60 "if test -f $2/rc.txt; then echo exit code; cat $2/rc.txt; else echo no exit code; fi; ls -l $2/core; ps -e | grep wptests; tail -3 $2/out.txt" 2>/dev/null)"
        bad "$3" "the suite stopped or ran past $TEST_SECS s without a result"
        return 1
    fi
    if [ "$_n" != "$_m" ]; then
        $TOOL run "$1" 60 "grep FAIL $2/out.txt | head -20"
        bad "$3" "$_n of $_m cases passed"
        return 1
    fi
    if [ "$_m" -lt "$MIN_CASES" ]; then
        bad "$3" "only $_m cases ran (at least $MIN_CASES expected)"
        return 1
    fi
    return 0
}

run_app() {     # $1 target, $2 dir, $3 label, [$4 program, $5 document]
    _out="$($TOOL app "$1" "$2" "${5:-host/tests/fixtures/CHARSHT.RTF}" ${4:+"$4"} 2>&1)"
    _st=$?
    echo "$_out" | sed "s#^#$3 #"
    _got="$(echo "$_out" | grep '^doc paras=' | tail -1)"
    if [ "$_st" -ne 0 ]; then
        bad "$3" "RetroWP did not come up, take keys and quit"
        return 1
    fi
    if [ "$_got" != "$EXPECT" ]; then
        bad "$3" "it opened \"$_got\""
        return 1
    fi
    return 0
}

# The package, made, installed, run and removed on the machine.
# pkg_step $1 target, $2 dir, add|rm: the step's output. pkgadd and
# pkgrm run from at(1), with no terminal: run on AMIX's serial console
# they leave the line broken (output garbled, input never read, the
# console's ttymon hung up until init gives up on it), where the suite,
# started in the background and polled, never did. When at refuses, its
# words are shown; on ASV (a telnet login, which pkgadd does not break) the
# step then runs directly, on AMIX it fails.
pkg_step() {
    _q="$($TOOL run "$1" 60 "cd $2 && sh platform/unix/pkg/pkgci.sh queue $3" 2>&1)"
    case "$_q" in
    *queued*) ;;
    *)
        echo "(at would not take the $3 step:" >&2
        echo "$_q" | sed 's/^/    /' >&2
        if [ "${4:-}" = direct ]; then
            echo " run directly)" >&2
            $TOOL run "$1" 900 "cd $2 && sh platform/unix/pkg/pkgci.sh $3"
        else
            echo ")" >&2
        fi
        return ;;
    esac
    # Every poll is a login, and on AMIX's serial console every logout
    # ends the ttymon init runs there (inittab's "ser", respawn); restarted
    # more than about ten times in two minutes, init gives up on it for
    # minutes ("Command is respawning too rapidly") and nothing answers.
    # Polling every 10 s did exactly that while pkgadd ran -- what looked
    # like pkgadd breaking the line. Every 30 s there (gap), as the suite polls.
    _pe=$(( $(date +%s) + 900 ))
    while [ "$(date +%s)" -lt "$_pe" ]; do
        gap "$1"
        _po="$($TOOL run "$1" 60 "cat $2/pkg.res 2>/dev/null" 2>/dev/null)"
        case "$_po" in *pkgci-end*) echo "$_po"; return ;; esac
    done
    echo "the $3 step did not finish in 900 s"
}

run_pkg() {     # $1 target, $2 dir, $3 label
    _s="sh platform/unix/pkg/pkgci.sh"
    if ! $TOOL run "$1" 600 "cd $2 && $_s make" | tee "$CI_DIR/pkg.out" | grep -q '^made'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgmk or pkgtrans failed"; return 1
    fi
    _how=""
    case "$3" in asv*) _how=direct ;; esac
    if ! pkg_step "$1" "$2" add $_how | tee "$CI_DIR/pkg.out" | grep -q '^installed'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgadd did not install it"; return 1
    fi
    $TOOL run "$1" 60 "rm -rf $2/inst; mkdir $2/inst" >/dev/null
    _r=0
    # A package with the window version must link it where there is Motif
    # (pkgci.sh add says xunlinked, with pkgadd's words, when it did not).
    if grep -q '^xunlinked' "$CI_DIR/pkg.out"; then
        cat "$CI_DIR/pkg.out"; bad "$3-x" "the postinstall did not link xretrowp"; _r=1
    elif grep -q '^xlinked' "$CI_DIR/pkg.out"; then
        echo "$3-x: xretrowp linked at install"
    fi
    run_app "$1" "$2/inst" "$3-pkg" /usr/bin/retrowp "$2/host/tests/fixtures/CHARSHT.RTF" || _r=1
    run_xapp "$1" "$2" "$3-x" || _r=1
    if ! pkg_step "$1" "$2" rm $_how | tee "$CI_DIR/pkg.out" | grep -q '^removed'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgrm left files behind"; return 1
    fi
    return $_r
}

# ---- xretrowp, the window version, on an X display here -------------------
# make_x_fonts: $CI_DIR/x11fonts, Liberation by the core names; 1 if the
# faces are not there.
make_x_fonts() {
    _f="$CI_DIR/x11fonts"
    [ -f "$_f/fonts.dir" ] && return 0
    [ -f "$X_FONTS_SRC/LiberationSerif-Regular.ttf" ] || return 1
    mkdir -p "$_f"
    for _t in Serif Sans Mono; do
        for _s in Regular Bold Italic BoldItalic; do
            ln -sf "$X_FONTS_SRC/Liberation$_t-$_s.ttf" "$_f/Liberation$_t-$_s.ttf"
        done
    done
    cat >"$_f/fonts.scale" <<'EOF'
12
LiberationSerif-Regular.ttf -misc-times-medium-r-normal--0-0-0-0-p-0-iso8859-1
LiberationSerif-Bold.ttf -misc-times-bold-r-normal--0-0-0-0-p-0-iso8859-1
LiberationSerif-Italic.ttf -misc-times-medium-i-normal--0-0-0-0-p-0-iso8859-1
LiberationSerif-BoldItalic.ttf -misc-times-bold-i-normal--0-0-0-0-p-0-iso8859-1
LiberationSans-Regular.ttf -misc-helvetica-medium-r-normal--0-0-0-0-p-0-iso8859-1
LiberationSans-Bold.ttf -misc-helvetica-bold-r-normal--0-0-0-0-p-0-iso8859-1
LiberationSans-Italic.ttf -misc-helvetica-medium-o-normal--0-0-0-0-p-0-iso8859-1
LiberationSans-BoldItalic.ttf -misc-helvetica-bold-o-normal--0-0-0-0-p-0-iso8859-1
LiberationMono-Regular.ttf -misc-courier-medium-r-normal--0-0-0-0-m-0-iso8859-1
LiberationMono-Bold.ttf -misc-courier-bold-r-normal--0-0-0-0-m-0-iso8859-1
LiberationMono-Italic.ttf -misc-courier-medium-o-normal--0-0-0-0-m-0-iso8859-1
LiberationMono-BoldItalic.ttf -misc-courier-bold-o-normal--0-0-0-0-m-0-iso8859-1
EOF
    cp "$_f/fonts.scale" "$_f/fonts.dir"
}

# X_NUM / X_HOST: the display the machine draws on (its number, as the
# machine reaches it over slirp) and its name here; empty, no window check.
X_NUM=""
X_HOST=""

# run_xapp $1 target, $2 dir, $3 label: after pkgadd.
# amix_key KEY: one key into Amiberry, held long enough for it to sample.
amix_key() {
    DISPLAY="$AMIX_XD" xdotool keydown "$1"; sleep 0.15; DISPLAY="$AMIX_XD" xdotool keyup "$1"
}

# run_xapp_amix $1 target, $2 dir, $3 label: AMIX draws xretrowp on its own
# screen (pkgci.sh xamix starts its X server and twm), so the gate sees it
# in Amiberry's window and types through Amiberry (Down, then F7). Logins
# are a gap apart (30 s on the serial console, which AMIX switches off when
# they come faster).
run_xapp_amix() {
    gap "$1"
    if ! $TOOL run "$1" 60 "test -f /opt/RetroWP/lib/retrowp-x.o && echo has" | grep -q has; then
        echo "$3: the package has no window version"; return 0
    fi
    gap "$1"
    if ! $TOOL run "$1" 60 "test -f /opt/amix/X11R6/lib/libXm.so.4 && echo has" | grep -q has; then
        echo "$3: no amigaux Motif on this AMIX, the window check is not run"; return 0
    fi
    gap "$1"
    _h="$2/xinst"
    $TOOL run "$1" 300 "cd $2 && sh platform/unix/pkg/pkgci.sh xamix" >"$CI_DIR/x.out" 2>&1
    grep -q started "$CI_DIR/x.out" || { cat "$CI_DIR/x.out"; bad "$3" "AMIX's X or xretrowp would not start"; return 1; }
    _a=""
    _xe=$(( $(date +%s) + 600 ))
    while [ "$(date +%s)" -lt "$_xe" ]; do
        gap "$1"
        _a="$($TOOL run "$1" 60 "cat $_h/retrowp.alv 2>/dev/null" 2>/dev/null)"
        case "$_a" in *"doc paras="*) break ;; esac
    done
    _got="$(echo "$_a" | grep '^doc paras=' | tail -1)"
    if [ -z "$_got" ]; then
        gap "$1"; $TOOL run "$1" 60 "tail -5 $_h/x.log $_h/twm.log $_h/xs.log"
        bad "$3" "xretrowp opened no window in 600 s"; return 1
    fi
    echo "$3 window: $_got"
    _ev0="$(echo "$_a" | sed -n '1s/ .*//p')"
    _win="$(DISPLAY="$AMIX_XD" xdotool search --pid "$AMIX_EMU" 2>/dev/null | tail -1)"
    # The Amiga's keyboard has no End, so Down. A nudge of the mouse first:
    # the window opened under a pointer that has not moved, and twm gives
    # the keys to a window only when the pointer enters it.
    for _i in 1 2 3; do
        DISPLAY="$AMIX_XD" xdotool mousemove_relative -- 8 8; sleep 0.5
    done
    sleep 2
    amix_key Down
    sleep 1
    amix_key Down
    sleep 20
    [ -n "$_win" ] && DISPLAY="$AMIX_XD" import -window "$_win" "$CI_DIR/$3-xretrowp.png" 2>/dev/null
    sleep 10
    _a="$($TOOL run "$1" 60 "cat $_h/retrowp.alv 2>/dev/null" 2>/dev/null)"
    _ev1="$(echo "$_a" | sed -n '1s/ .*//p')"
    amix_key F7
    _gone=0
    _xe=$(( $(date +%s) + 150 ))
    while [ "$(date +%s)" -lt "$_xe" ]; do
        gap "$1"
        if [ "$($TOOL run "$1" 60 "ps -e | grep -c xretrowp" 2>/dev/null | tail -1)" = "0" ]; then
            _gone=1; break
        fi
    done
    gap "$1"
    $TOOL run "$1" 60 "cd $2 && sh platform/unix/pkg/pkgci.sh xstop" >/dev/null 2>&1
    gap "$1"
    echo "$3 window: events $_ev0 -> ${_ev1:-?}, $CI_DIR/$3-xretrowp.png"
    if [ "$_got" != "$EXPECT" ]; then
        bad "$3" "xretrowp opened \"$_got\""; return 1
    fi
    if [ -z "$_ev1" ] || [ "$_ev1" -le "${_ev0:-0}" ]; then
        bad "$3" "xretrowp took no input"; return 1
    fi
    if [ "$_gone" -ne 1 ]; then
        bad "$3" "xretrowp did not quit on F7"; return 1
    fi
    return 0
}

run_xapp() {
    case "$3" in amix*) run_xapp_amix "$@"; return $? ;; esac
    [ -n "$X_NUM" ] || { echo "$3: no X display here, the window check is not run"; return 0; }
    if ! $TOOL run "$1" 60 "test -f /opt/RetroWP/lib/retrowp-x.o && echo has" | grep -q has; then
        echo "$3: the package has no window version (no ASV_X11_INC when it was built)"
        return 0
    fi
    _h="$2/xinst"
    $TOOL run "$1" 60 "cd $2 && sh platform/unix/pkg/pkgci.sh xstart $X_NUM" \
        | grep -q started || { bad "$3" "xretrowp would not start"; return 1; }
    _a=""
    _xe=$(( $(date +%s) + 300 ))
    while [ "$(date +%s)" -lt "$_xe" ]; do
        sleep 10
        _a="$($TOOL run "$1" 60 "cat $_h/retrowp.alv 2>/dev/null" 2>/dev/null)"
        case "$_a" in *"doc paras="*) break ;; esac
    done
    _got="$(echo "$_a" | grep '^doc paras=' | tail -1)"
    if [ -z "$_got" ]; then
        $TOOL run "$1" 60 "cat $_h/x.log"
        bad "$3" "xretrowp opened no window in 300 s"; return 1
    fi
    echo "$3 window: $_got"
    _ev0="$(echo "$_a" | sed -n '1s/ .*//p')"
    _win="$(DISPLAY="$X_HOST" xdotool search --name '^RetroWP' 2>/dev/null | head -1)"
    if [ -z "$_win" ]; then
        bad "$3" "its window is not on $X_HOST"; return 1
    fi
    DISPLAY="$X_HOST" xdotool mousemove --window "$_win" 300 300 click 1
    sleep 5
    DISPLAY="$X_HOST" xdotool key End
    sleep 15
    DISPLAY="$X_HOST" import -window root "$CI_DIR/$3-xretrowp.png" 2>/dev/null
    _a="$($TOOL run "$1" 60 "cat $_h/retrowp.alv 2>/dev/null" 2>/dev/null)"
    _ev1="$(echo "$_a" | sed -n '1s/ .*//p')"
    DISPLAY="$X_HOST" xdotool key F7
    _gone=0
    _xe=$(( $(date +%s) + 120 ))
    while [ "$(date +%s)" -lt "$_xe" ]; do
        sleep 10
        if [ "$($TOOL run "$1" 60 "ps -e | grep -c xretrowp" 2>/dev/null | tail -1)" = "0" ]; then
            _gone=1; break
        fi
    done
    echo "$3 window: events $_ev0 -> ${_ev1:-?}, $CI_DIR/$3-xretrowp.png"
    if [ "$_got" != "$EXPECT" ]; then
        bad "$3" "xretrowp opened \"$_got\""; return 1
    fi
    if [ -z "$_ev1" ] || [ "$_ev1" -le "${_ev0:-0}" ]; then
        bad "$3" "xretrowp took no input"; return 1
    fi
    if [ "$_gone" -ne 1 ]; then
        bad "$3" "xretrowp did not quit on F7"; return 1
    fi
    return 0
}

# ---- Atari System V (Hatari, TT030) --------------------------------------
run_asv() {
    _gone="$(missing "$ASV_IMAGE" "$HATARI_ASV" "$ASV_LAUNCH")"
    [ -n "$_gone" ] && { skip asv "missing $_gone"; return; }
    for _p in "$ASV_TELNET" "$ASV_FTP"; do
        port_busy "$_p" && { bad asv "port $_p is in use"; return; }
    done
    _w="$CI_DIR/asv"
    mkdir -p "$_w/home"
    cp --reflink=auto "$ASV_IMAGE" "$_w/asv.img"
    _d="$(wp_free_display 640)"
    Xvfb "$_d" -screen 0 1024x768x24 >/dev/null 2>&1 &
    _xvfb=$!
    sleep 1
    # The display xretrowp draws on: TCP, open to the emulated network,
    # with mwm when there is one (focus, and Motif as it is meant to look).
    _xs=""
    _wm=""
    if make_x_fonts; then
        X_HOST="$(wp_free_display 700)"
        # ASV's Xlib is big-endian; X servers from 2023 on refuse such
        # clients unless told otherwise (this host's Xvfb 26.1, 2026-12-22).
        # An older Xvfb has no such option and does not need it.
        _swap=""
        Xvfb -help 2>&1 | grep -q byteswappedclients && _swap="+byteswappedclients"
        Xvfb "$X_HOST" -listen tcp -ac $_swap -screen 0 1024x768x24 -fp "built-ins,$CI_DIR/x11fonts" \
            >"$_w/xvfb-x.log" 2>&1 &
        _xs=$!
        sleep 1
        X_NUM="${X_HOST#:}"
        if command -v mwm >/dev/null 2>&1; then
            DISPLAY="$X_HOST" mwm >/dev/null 2>&1 &
            _wm=$!
        fi
    else
        echo "asv: no Liberation fonts at $X_FONTS_SRC, the window check is not run"
    fi
    DISPLAY="$_d" HOME="$_w/home" HATARI="$HATARI_ASV" SDL_AUDIODRIVER=dummy \
        sh "$ASV_LAUNCH" "$_w/asv.img" 16 --scsi-net \
        "4=slirp,net=192.168.30.0/24,host=192.168.30.1,guest=192.168.30.20,hostfwd=tcp:127.0.0.1:$ASV_TELNET-:23,hostfwd=tcp:127.0.0.1:$ASV_FTP-:21" \
        >"$_w/hatari.log" 2>&1 &
    _emu=$!
    _t="telnet:127.0.0.1:$ASV_TELNET"
    _dir=/home/dev/rwpci
    _ok=1
    if ! $TOOL wait "$_t" 600; then
        bad asv "it never offered a login"; _ok=0
    elif ! $TOOL run "$_t" 60 "rm -rf $_dir; mkdir $_dir && chown dev $_dir && echo made" >/dev/null; then
        bad asv "could not make $_dir"; _ok=0
    elif ! $TOOL put "$ASV_FTP" "$TAR" rwpci/rwpci.tar; then
        bad asv "the ftp upload failed"; _ok=0
    elif ! $TOOL run "$_t" 300 "cd $_dir && tar xf rwpci.tar && rm -f rwpci.tar && chown -R dev . && echo unpacked" >/dev/null; then
        bad asv "the files did not unpack"; _ok=0
    else
        [ "${UNIX_CI_SKIP_TESTS:-0}" = 1 ] || run_suite "$_t" "$_dir" asv || _ok=0
        run_app "$_t" "$_dir" asv || _ok=0
        if run_pkg "$_t" "$_dir" asv; then
            $TOOL get "$ASV_FTP" rwpci/retrowp.pkg "$CI_DIR/retrowp.pkg" && \
                echo "asv pkg: $CI_DIR/retrowp.pkg, $(wc -c <"$CI_DIR/retrowp.pkg") bytes"
        else
            _ok=0
        fi
        [ "$_ok" -eq 1 ] && ok asv
    fi
    hold asv
    kill "$_emu" 2>/dev/null; wait "$_emu" 2>/dev/null
    kill "$_xvfb" 2>/dev/null; wait "$_xvfb" 2>/dev/null
    # The X server first: mwm ignores SIGTERM, and goes with its display.
    [ -n "$_xs" ] && { kill "$_xs" 2>/dev/null; wait "$_xs" 2>/dev/null; }
    [ -n "$_wm" ] && { kill -9 "$_wm" 2>/dev/null; wait "$_wm" 2>/dev/null; }
    X_NUM=""
    X_HOST=""
    rm -f "$_w/asv.img"
}

# ---- AMIX (Amiberry, A4000D) ---------------------------------------------
# Logins are telnet, through an X-Surf 100 and Amiberry's slirp: the
# system pings slirp's gateway at boot, or slirp never learns its address
# and the forward stays dead. The serial console (about 1 KB/s) is kept
# for the base image's boots. The files are written into the image while
# it is off:
# a base copy (made once, and again when the image or kernel is newer)
# holds the kernel, the C Development Set from the tape and a 12 MB
# /home/rwpci.slot made by the system itself;
# each run's copy has the tar written over the slot's blocks (ufs1.py
# replaces a file's contents in place) and the system untars it.
amix_start() {  # $1 hdf, $2 work dir
    cat >"$2/run.uae" <<UAE
use_gui=no
kickstart_rom_file=$AMIX_KICKSTART
chipset=aga
chipset_compatible=A4000
ntsc=true
cpu_model=68060
fpu_model=68060
mmu_model=68060
cpu_compatible=false
cpu_24bit_addressing=false
cpu_speed=max
cachesize=0
chipmem_size=4
fastmem_size=0
z3mem_size=0
cpuboard_type=CyberStormPPC
ppc_model=automatic
ppc_implementation=auto
cpuboardmem1_size=128
a3000mem_size=16
bogomem_size=0
mediator_rom_file=:ENABLED
mediator_rom_options=subtype=4000mkii
gfxcard_type=V3_3000
gfxcard_size=16
hardfile2=rw,DH0:$1,0,0,0,512,0,,scsi0_cpuboard,0
serial_port=TCP://127.0.0.1:$AMIX_SERIAL
serial_direct=true
xsurf100z3_rom_file=:ENABLED
slirp_redir=tcp:$AMIX_TELNET:23:10.0.2.15
cpu_no_unimplemented=true
fpu_no_unimplemented=true
UAE
    mkdir -p "$2/rt"
    _d="$(wp_free_display 680)"
    Xvfb "$_d" -screen 0 1280x1024x24 >/dev/null 2>&1 &
    AMIX_XVFB=$!
    AMIX_XD="$_d"
    sleep 1
    (cd "$2" && XDG_RUNTIME_DIR="$2/rt" DISPLAY="$_d" SDL_AUDIODRIVER=dummy \
        exec "$AMIBERRY" --log -G -f "$2/run.uae") >"$2/amiberry.log" 2>&1 &
    AMIX_EMU=$!
    python3 -I "$REPO/host/tools/serial_hold.py" "$AMIX_SERIAL" "$AMIX_RELAY" >"$2/serial_hold.log" 2>&1 &
    AMIX_HOLD=$!
}
amix_stop() {
    kill "$AMIX_HOLD" 2>/dev/null; wait "$AMIX_HOLD" 2>/dev/null
    kill "$AMIX_EMU" 2>/dev/null; wait "$AMIX_EMU" 2>/dev/null
    kill "$AMIX_XVFB" 2>/dev/null; wait "$AMIX_XVFB" 2>/dev/null
}

amix_base() {   # makes $CI_DIR/amix-base.hdf if it is missing or stale
    _b="$CI_DIR/amix-base.hdf"
    if [ -f "$_b" ] && [ ! "$AMIX_IMAGE" -nt "$_b" ] && [ ! "$AMIX_KERNEL" -nt "$_b" ] &&
       python3 -I "$AMIX_UFS1" "$_b" "$AMIX_ROOT_SECTOR" ls /home | grep -q " $SLOT_BYTES rwpci.slot" &&
       python3 -I "$AMIX_UFS1" "$_b" "$AMIX_ROOT_SECTOR" ls /usr/ccs/lib | grep -q " crt1.o" &&
       python3 -I "$AMIX_UFS1" "$_b" "$AMIX_ROOT_SECTOR" cat /etc/inet/network-config | grep -q "ping 10.0.2.2" &&
       { ! amix_motif_pkgs || python3 -I "$AMIX_UFS1" "$_b" "$AMIX_ROOT_SECTOR" ls /opt/amix/X11R6/lib 2>/dev/null | grep -q " libXm.so.4"; }; then
        return 0
    fi
    echo "amix: making the base image (one boot)"
    _w="$CI_DIR/amixbase"
    mkdir -p "$_w"
    cp --reflink=auto "$AMIX_IMAGE" "$_w/amix.hdf"
    "$XDFTOOL" "$_w/amix.hdf" open part=AmigaBoot + delete unix + write "$AMIX_KERNEL" unix \
        >"$_w/xdftool.log" 2>&1 || { echo "xdftool failed"; return 1; }
    amix_start "$_w/amix.hdf" "$_w"
    _r=1
    _t="serial:$AMIX_RELAY"
    if $TOOL wait "$_t" 600 && \
       $TOOL run "$_t" 60 "grep 'ping 10.0.2.2' /etc/inet/network-config >/dev/null || echo '/usr/sbin/ping 10.0.2.2 2 >/dev/null 2>&1' >>/etc/inet/network-config; echo net" | grep -q net && \
       $TOOL run "$_t" 300 "rm -f /home/rwpci.slot; dd if=/dev/zero of=/home/rwpci.slot bs=8192 count=$((SLOT_BYTES / 8192)) && sync && sync && echo slot"; then
        $TOOL run "$_t" 20 "uadmin 2 0" >/dev/null 2>&1   # halt: the file system is left clean
        sleep 10
        _r=0
    fi
    amix_stop
    if [ "$_r" -ne 0 ] || ! python3 -I "$AMIX_UFS1" "$_w/amix.hdf" "$AMIX_ROOT_SECTOR" ls /home \
            | grep -q " $SLOT_BYTES rwpci.slot"; then
        echo "the slot is not on the image"
        rm -f "$_w/amix.hdf"
        return 1
    fi
    # A second boot puts the C Development Set in, through the slot.
    echo "amix: adding the C Development Set from the tape (a second boot)"
    tar xjf "$AMIX_TAPE" -O "$AMIX_CDEV_SEG" >"$_w/slot" 2>/dev/null || { echo "no $AMIX_CDEV_SEG on $AMIX_TAPE"; rm -f "$_w/amix.hdf" "$_w/slot"; return 1; }
    [ "$(wc -c <"$_w/slot")" -le "$SLOT_BYTES" ] || { echo "the Cdev segment outgrew the slot"; rm -f "$_w/amix.hdf" "$_w/slot"; return 1; }
    truncate -s "$SLOT_BYTES" "$_w/slot"
    python3 -I "$AMIX_UFS1" "$_w/amix.hdf" "$AMIX_ROOT_SECTOR" replace /home/rwpci.slot "$_w/slot" >/dev/null
    rm -f "$_w/slot"
    amix_start "$_w/amix.hdf" "$_w"
    _r=1
    if $TOOL wait "$_t" 600 && \
       $TOOL run "$_t" 900 "cd / && cpio -idmu </home/rwpci.slot >/dev/null 2>&1; ls /usr/ccs/lib/crt1.o /usr/ccs/lib/libc.a >/dev/null && sync && sync && echo cdev"; then
        $TOOL run "$_t" 20 "uadmin 2 0" >/dev/null 2>&1
        sleep 10
        _r=0
    fi
    amix_stop
    if [ "$_r" -ne 0 ] || ! python3 -I "$AMIX_UFS1" "$_w/amix.hdf" "$AMIX_ROOT_SECTOR" ls /usr/ccs/lib \
            | grep -q " crt1.o"; then
        echo "the C Development Set did not go in"
        rm -f "$_w/amix.hdf"
        return 1
    fi
    # A third boot, when there are amigaux's packages: X11R6.3 and Motif,
    # which xretrowp links against, by pkgadd (platform/unix/pkg/motifinst.sh).
    if amix_motif_pkgs; then
        echo "amix: adding amigaux's X11R6.3 and Motif (a third boot)"
        tar --format=ustar --owner=0 --group=0 -cf "$_w/slot" -C "$AMIX_MOTIF_PKGS" \
            $(cd "$AMIX_MOTIF_PKGS" && ls amixrt-*.pkg regex-*.pkg x11r63-*.pkg motif-*.pkg) \
            -C "$REPO/platform/unix/pkg" admin motifinst.sh
        [ "$(wc -c <"$_w/slot")" -le "$SLOT_BYTES" ] || { echo "amigaux's packages outgrew the slot"; rm -f "$_w/amix.hdf" "$_w/slot"; return 1; }
        truncate -s "$SLOT_BYTES" "$_w/slot"
        python3 -I "$AMIX_UFS1" "$_w/amix.hdf" "$AMIX_ROOT_SECTOR" replace /home/rwpci.slot "$_w/slot" >/dev/null
        rm -f "$_w/slot"
        amix_start "$_w/amix.hdf" "$_w"
        _r=1
        if $TOOL wait "$_t" 600 && \
           $TOOL run "$_t" 3600 "rm -rf /home/rwpx; mkdir /home/rwpx && cd /home/rwpx && tar xf /home/rwpci.slot && sh motifinst.sh" | tee "$_w/motif.out" | grep -q '^motif'; then
            $TOOL run "$_t" 60 "cd / && rm -rf /home/rwpx && sync && sync && echo clean" >/dev/null 2>&1
            $TOOL run "$_t" 20 "uadmin 2 0" >/dev/null 2>&1
            sleep 10
            _r=0
        fi
        amix_stop
        if [ "$_r" -ne 0 ]; then
            cat "$_w/motif.out" 2>/dev/null | tail -20
            echo "amigaux's X11R6.3 and Motif did not go in"
            rm -f "$_w/amix.hdf"
            return 1
        fi
    fi
    mv -f "$_w/amix.hdf" "$_b"
    return 0
}

# amix_motif_pkgs: true when AMIX_MOTIF_PKGS holds the four packages.
amix_motif_pkgs() {
    for _p in amixrt regex x11r63 motif; do
        ls "$AMIX_MOTIF_PKGS"/$_p-*.pkg >/dev/null 2>&1 || return 1
    done
    return 0
}

run_amix() {
    _gone="$(missing "$AMIX_IMAGE" "$AMIX_KERNEL" "$AMIBERRY" "$AMIX_KICKSTART" "$XDFTOOL" "$AMIX_UFS1" "$AMIX_TAPE")"
    [ -n "$_gone" ] && { skip amix "missing $_gone"; return; }
    for _p in "$AMIX_SERIAL" "$AMIX_RELAY" "$AMIX_TELNET"; do
        port_busy "$_p" && { bad amix "port $_p is in use"; return; }
    done
    amix_base || { bad amix "could not make the base image"; return; }
    _sz="$(wc -c <"$TAR")"
    [ "$_sz" -le "$SLOT_BYTES" ] || { bad amix "the tar ($_sz bytes) outgrew the slot"; return; }
    _w="$CI_DIR/amix"
    mkdir -p "$_w"
    cp --reflink=auto "$CI_DIR/amix-base.hdf" "$_w/amix.hdf"
    cp "$TAR" "$_w/slot"
    truncate -s "$SLOT_BYTES" "$_w/slot"     # zeros after the archive end it
    python3 -I "$AMIX_UFS1" "$_w/amix.hdf" "$AMIX_ROOT_SECTOR" replace /home/rwpci.slot "$_w/slot" >/dev/null
    rm -f "$_w/slot"
    amix_start "$_w/amix.hdf" "$_w"
    _t="telnet:127.0.0.1:$AMIX_TELNET"
    _dir=/home/rwpci
    _ok=1
    if ! $TOOL wait "$_t" 600; then
        bad amix "it never offered a login"; _ok=0
    elif ! $TOOL run "$_t" 300 "rm -rf $_dir; mkdir $_dir && cd $_dir && tar xf /home/rwpci.slot && echo unpacked" >/dev/null; then
        bad amix "the files did not unpack"; _ok=0
    else
        [ "${UNIX_CI_SKIP_TESTS:-0}" = 1 ] || run_suite "$_t" "$_dir" amix || _ok=0
        run_app "$_t" "$_dir" amix || _ok=0
        run_pkg "$_t" "$_dir" amix || _ok=0
        [ "$_ok" -eq 1 ] && ok amix
    fi
    hold amix
    amix_stop
    rm -f "$_w/amix.hdf"
}

only asv && run_asv
only amix && run_amix
finish
