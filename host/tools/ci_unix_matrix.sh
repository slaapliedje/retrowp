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
#
# Nothing of either system is in this repository: the disk images, the
# AMIX kernel and sysroot, the Kickstart, the patched emulators and the
# passwords are named by the variables below, and a machine whose pieces
# are missing is SKIPPED with the reason, as the other matrices skip an
# absent toolchain. Each run boots a copy; the image named is never written.
#
# Prints "UNIX MATRIX: N passed, M failed, K skipped"; exits non-zero on a
# failure. UNIX_CI_ONLY=asv|amix runs one machine; UNIX_CI_HOLD=1 keeps
# each machine up after its checks until $WP_UNIX_CI_DIR/release exists,
# to look around in it (unix_ci.py run telnet:127.0.0.1:2454 or serial:5575).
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
SLOT_BYTES=12582912         # /home/rwpci.slot: the files go into it offline
# The C Development Set (ld's start-up files, libc, curses), which the
# package links against as it installs: segment 04 of the AMIX 2.1 tape,
# a cpio archive of the files from /. The stock image has only ld.
AMIX_TAPE="${AMIX_TAPE:-$HOME/dev/amix/media/amix_2.1_tape_part1.tar.bz2}"
AMIX_CDEV_SEG="${AMIX_CDEV_SEG:-Tape_Amiga_Unix_2.1/04}"

PASS=0
FAIL=0
SKIP=0
FAILED=""
ok()   { echo "PASS: $1"; PASS=$((PASS + 1)); }
bad()  {   # one machine counts once, however many of its checks fail
    echo "FAIL: $1 -- $2"
    _bm="${1%-pkg}"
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
# The suite runs in the background (a login may not outlast it) and is
# polled; its last line is "N/M test cases passed (K skipped)".
run_suite() {   # $1 target, $2 dir, $3 label
    _go="cd $2 && rm -f out.txt && (nohup ./wptests > out.txt 2>&1 &) && echo started"
    $TOOL run "$1" 60 "$_go" | grep -q started || $TOOL run "$1" 60 "$_go" | grep -q started || {
        bad "$3" "the suite would not start"; return 1; }
    _end=$(( $(date +%s) + TEST_SECS ))
    _last=""
    while [ "$(date +%s)" -lt "$_end" ]; do
        sleep 30
        _last="$($TOOL run "$1" 60 "tail -1 $2/out.txt" 2>/dev/null | tail -1)"
        case "$_last" in *"test cases passed"*) break ;; esac
        if [ "$($TOOL run "$1" 60 "ps -e | grep -c wptests" 2>/dev/null | tail -1)" = "0" ]; then
            _last="$($TOOL run "$1" 60 "tail -1 $2/out.txt" 2>/dev/null | tail -1)"
            break
        fi
    done
    echo "$3 tests: ${_last:-no result}"
    _n="$(echo "$_last" | sed -n 's#^\([0-9]*\)/\([0-9]*\) test cases passed.*#\1#p')"
    _m="$(echo "$_last" | sed -n 's#^\([0-9]*\)/\([0-9]*\) test cases passed.*#\2#p')"
    if [ -z "$_n" ]; then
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
# started in the background and polled, never did.
pkg_step() {
    $TOOL run "$1" 60 "cd $2 && rm -f pkg.res && echo 'cd $2 && sh platform/unix/pkg/pkgci.sh $3 >pkg.res 2>&1; echo pkgci-end >>pkg.res' | at now >/dev/null 2>&1 && echo queued" \
        | grep -q queued || { echo "at would not take the $3 step"; return; }
    _pe=$(( $(date +%s) + 900 ))
    while [ "$(date +%s)" -lt "$_pe" ]; do
        sleep 10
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
    if ! pkg_step "$1" "$2" add | tee "$CI_DIR/pkg.out" | grep -q '^installed'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgadd did not install it"; return 1
    fi
    $TOOL run "$1" 60 "rm -rf $2/inst; mkdir $2/inst" >/dev/null
    _r=0
    run_app "$1" "$2/inst" "$3-pkg" /usr/bin/retrowp "$2/host/tests/fixtures/CHARSHT.RTF" || _r=1
    if ! pkg_step "$1" "$2" rm | tee "$CI_DIR/pkg.out" | grep -q '^removed'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgrm left files behind"; return 1
    fi
    return $_r
}
run_suite() {   # $1 target, $2 dir, $3 label
    _go="cd $2 && rm -f out.txt && (nohup ./wptests > out.txt 2>&1 &) && echo started"
    $TOOL run "$1" 60 "$_go" | grep -q started || $TOOL run "$1" 60 "$_go" | grep -q started || {
        bad "$3" "the suite would not start"; return 1; }
    _end=$(( $(date +%s) + TEST_SECS ))
    _last=""
    while [ "$(date +%s)" -lt "$_end" ]; do
        sleep 30
        _last="$($TOOL run "$1" 60 "tail -1 $2/out.txt" 2>/dev/null | tail -1)"
        case "$_last" in *"test cases passed"*) break ;; esac
        if [ "$($TOOL run "$1" 60 "ps -e | grep -c wptests" 2>/dev/null | tail -1)" = "0" ]; then
            _last="$($TOOL run "$1" 60 "tail -1 $2/out.txt" 2>/dev/null | tail -1)"
            break
        fi
    done
    echo "$3 tests: ${_last:-no result}"
    _n="$(echo "$_last" | sed -n 's#^\([0-9]*\)/\([0-9]*\) test cases passed.*#\1#p')"
    _m="$(echo "$_last" | sed -n 's#^\([0-9]*\)/\([0-9]*\) test cases passed.*#\2#p')"
    if [ -z "$_n" ]; then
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
run_pkg() {     # $1 target, $2 dir, $3 label
    _s="sh platform/unix/pkg/pkgci.sh"
    if ! $TOOL run "$1" 600 "cd $2 && $_s make" | tee "$CI_DIR/pkg.out" | grep -q '^made'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgmk or pkgtrans failed"; return 1
    fi
    if ! $TOOL run "$1" 600 "cd $2 && $_s add" | tee "$CI_DIR/pkg.out" | grep -q '^installed'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgadd did not install it"; return 1
    fi
    $TOOL run "$1" 60 "rm -rf $2/inst; mkdir $2/inst" >/dev/null
    _r=0
    run_app "$1" "$2/inst" "$3-pkg" /usr/bin/retrowp "$2/host/tests/fixtures/CHARSHT.RTF" || _r=1
    if ! $TOOL run "$1" 600 "cd $2 && $_s rm" | tee "$CI_DIR/pkg.out" | grep -q '^removed'; then
        cat "$CI_DIR/pkg.out"; bad "$3" "pkgrm left files behind"; return 1
    fi
    return $_r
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
        run_suite "$_t" "$_dir" asv || _ok=0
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
    rm -f "$_w/asv.img"
}

# ---- AMIX (Amiberry, A4000D) ---------------------------------------------
# Its network does not come up in Amiberry and its serial console moves
# about 1 KB/s, so the files are written into the image while it is off:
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
cpu_no_unimplemented=true
fpu_no_unimplemented=true
UAE
    mkdir -p "$2/rt"
    _d="$(wp_free_display 680)"
    Xvfb "$_d" -screen 0 1280x1024x24 >/dev/null 2>&1 &
    AMIX_XVFB=$!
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
       python3 -I "$AMIX_UFS1" "$_b" "$AMIX_ROOT_SECTOR" ls /usr/ccs/lib | grep -q " crt1.o"; then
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
    if [ "$_r" -eq 0 ] && python3 -I "$AMIX_UFS1" "$_w/amix.hdf" "$AMIX_ROOT_SECTOR" ls /usr/ccs/lib \
            | grep -q " crt1.o"; then
        mv -f "$_w/amix.hdf" "$_b"
        return 0
    fi
    echo "the C Development Set did not go in"
    rm -f "$_w/amix.hdf"
    return 1
}

run_amix() {
    _gone="$(missing "$AMIX_IMAGE" "$AMIX_KERNEL" "$AMIBERRY" "$AMIX_KICKSTART" "$XDFTOOL" "$AMIX_UFS1" "$AMIX_TAPE")"
    [ -n "$_gone" ] && { skip amix "missing $_gone"; return; }
    for _p in "$AMIX_SERIAL" "$AMIX_RELAY"; do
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
    _t="serial:$AMIX_RELAY"
    _dir=/home/rwpci
    _ok=1
    if ! $TOOL wait "$_t" 600; then
        bad amix "it never offered a login"; _ok=0
    elif ! $TOOL run "$_t" 300 "rm -rf $_dir; mkdir $_dir && cd $_dir && tar xf /home/rwpci.slot && echo unpacked" >/dev/null; then
        bad amix "the files did not unpack"; _ok=0
    else
        run_suite "$_t" "$_dir" amix || _ok=0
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
