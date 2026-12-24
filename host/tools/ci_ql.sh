#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# RetroWP on the Sinclair QL (M36 T36.7), bin/ql/retrowp from `make ql`:
#
#   sQLux, Minerva with Toolkit 2 and 2 MB (a Gold Card's memory), WIN1 a
#   host folder: opens the character sheet, checks the summary line the
#   other machines give (ci_charsheet.sh's), types a word on the third
#   line and saves with WordStar's ^KS; then the saved file must hold the
#   word.
#
#   MAME's QL, the JS ROM with a Trump Card 512K (640K in all, the most
#   any of MAME's cards with a floppy gives that starts): RetroWP from a
#   QDOS floppy made with qltools starts and takes a key, and its CI
#   marker is on the floppy afterwards. The sheet needs about 800K
#   (docs/milestones.md, T36.7), so it is not opened here.
#
# Screenshots stay in build/ql-ci/.
#
#   host/tools/ci_ql.sh   (RETROPLAT names retroplat, default ../retroplat,
#       for tools/ql/qlctl.py; SQLUX the emulator if not on PATH, with
#       Minerva_1.98a1.bin and TK236.rom in its roms/ or SQLUX_ROMS; MAME,
#       QLTOOLS and MAME_ROMS (ql.zip, ql_trump512.zip) likewise; Xvfb.
#       A missing emulator skips its half.)
# The emulators draw on this gate's own Xvfb: SDL prefers Wayland when the
# session has one, and then MAME opens on the desktop, unseen, and idles
# until the timeout (2026-12-22).
unset WAYLAND_DISPLAY
export SDL_VIDEODRIVER=x11

set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
cd "$here"
RETROPLAT=${RETROPLAT:-../retroplat}
qlctl=$(cd "$RETROPLAT" && pwd)/tools/ql/qlctl.py
out=$here/build/ql-ci
prog=$here/bin/ql/retrowp
hlp=$here/bin/ql/retrowp_hlp   # the manual, which Help reads from the data directory
sheet=$here/host/tests/fixtures/CHARSHT.RTF
EXPECT="${QL_EXPECT:-doc paras=87 pictures=0 drawings=2 rows=16 frames=1}"   # overridable, to prove the gate can fail
rm -rf "$out"
mkdir -p "$out"
[ -s "$prog" ] || { echo "ci_ql: FAIL: no $prog (make ql)"; exit 1; }
fails=0

# -- sQLux -------------------------------------------------------------------
SQLUX=${SQLUX:-$(command -v sqlux || true)}
if [ -z "$SQLUX" ] || [ ! -x "$SQLUX" ]; then
    echo "ci_ql: no sQLux, skipped"
else
    romdir=${SQLUX_ROMS:-$(dirname "$SQLUX")/../roms}
    for r in Minerva_1.98a1.bin TK236.rom; do
        [ -f "$romdir/$r" ] || { echo "ci_ql: FAIL: no $r in $romdir"; exit 1; }
    done
    run=$out/sqlux
    mkdir -p "$run/win1"
    cp "$prog" "$run/win1/retrowp"
    cp "$hlp" "$run/win1/retrowp_hlp"
    cp "$sheet" "$run/win1/charsht_rtf"
    : > "$run/win1/retrowp_ci"
    cat > "$run/sqlux.ini" <<INI
SYSROM = Minerva_1.98a1.bin
ROMDIR = $romdir/
ROMIM = TK236.rom
RAMTOP = 2048
FAST_STARTUP = 1
SKIP_BOOT = 1
DEVICE = WIN1,$run/win1/,qdos-like
INI
    # EW, not EX: SuperBASIC must wait, or it keeps the keyboard.
    cat > "$run/script.txt" <<SCRIPT
sleep 6
type data_use win1_
key Return
sleep 1
type ew win1_retrowp;"charsht_rtf"
key Return
sleep 45
shot $out/sqlux-open.png
key q ctrl
key r
sleep 3
key Down
key Down
sleep 3
type QLEDIT
sleep 8
shot $out/sqlux-typed.png
key k ctrl
key s
sleep 25
quit
SCRIPT
    timeout 400 python3 -I "$qlctl" "$run" "$run/script.txt" -- \
        "$SQLUX" -f "$run/sqlux.ini" > "$out/sqlux.log" 2>&1
    rc=$?
    got=$(/usr/bin/grep '^doc paras=' "$run/win1/retrowp_alv" 2>/dev/null | tail -1)
    if [ $rc -ne 0 ]; then
        tail -5 "$out/sqlux.log"; echo "ci_ql: FAIL: sQLux: the run stopped"; fails=$((fails + 1))
    elif [ "$got" != "$EXPECT" ]; then
        echo "ci_ql: FAIL: sQLux: opened \"$got\", not \"$EXPECT\""; fails=$((fails + 1))
    elif ! head -c 5 "$run/win1/charsht_rtf" | /usr/bin/grep -q '{\\rtf' ||
         ! /usr/bin/grep -a -q 'QLEDIT' "$run/win1/charsht_rtf"; then
        echo "ci_ql: FAIL: sQLux: the saved sheet has no QLEDIT"; fails=$((fails + 1))
    else
        echo "ci_ql: sQLux: opened \"$got\", edited and saved"
    fi
fi

# -- MAME ----------------------------------------------------------------------
MAME=${MAME:-$(command -v mame || true)}
QLTOOLS=${QLTOOLS:-$(command -v qltools || true)}
roms=${MAME_ROMS:-$HOME/.mame/roms}
skip=""
[ -n "$MAME" ] && [ -x "$MAME" ] || skip="no MAME"
[ -n "$QLTOOLS" ] && [ -x "$QLTOOLS" ] || skip="${skip:-no qltools}"
command -v Xvfb >/dev/null 2>&1 || skip="${skip:-no Xvfb}"
command -v xdotool >/dev/null 2>&1 || skip="${skip:-no xdotool}"
command -v import >/dev/null 2>&1 || skip="${skip:-no ImageMagick import}"
for z in ql ql_trump512; do
    [ -f "$roms/$z.zip" ] || [ -d "$roms/$z" ] || skip="${skip:-no $z ROM set in $roms}"
done
if [ -n "$skip" ]; then
    echo "ci_ql: MAME: $skip, skipped"
else
    run=$out/mame
    mkdir -p "$run/stage" "$run/ini" "$run/snap" "$run/cfg" "$run/nvram"
    # xtc68's trailer: "XTcc" and the dataspace, which a QDOS disk keeps
    # in the directory entry instead.
    trailer=$(tail -c 8 "$prog" | od -An -tx1 | tr -d ' \n')
    [ "${trailer:0:8}" = "58546363" ] || { echo "ci_ql: FAIL: $prog has no XTcc trailer"; exit 1; }
    head -c -8 "$prog" > "$run/stage/retrowp"
    cp "$hlp" "$run/stage/retrowp_hlp"
    : > "$run/stage/retrowp_ci"
    img=$run/flp.img
    dd if=/dev/zero of="$img" bs=1024 count=720 status=none
    "$QLTOOLS" "$img" -fdd RETROWP > /dev/null &&
        ( cd "$run/stage" && "$QLTOOLS" "$img" -W retrowp retrowp_hlp retrowp_ci > /dev/null ) &&
        "$QLTOOLS" "$img" -x retrowp $((16#${trailer:8:8})) > /dev/null ||
        { echo "ci_ql: FAIL: qltools"; exit 1; }
    printf 'skip_warnings 1\n' > "$run/ini/ui.ini"
    # Keyed by emulated seconds: F1 (monitor) once the Trump Card has
    # started, Toolkit 2 switched on (TK2_EXT), then EW. 514K from a
    # floppy took the QL about three minutes, and 520K more than five
    # (2026-12-23), so it is given eight; then one key, so the marker is
    # written.
    cat > "$run/gate.lua" <<'LUA'
local k = manager.machine.natkeyboard
local down = nil
for _, port in pairs(manager.machine.ioport.ports) do
  for name, field in pairs(port.fields) do if name == "\u{2193}" then down = field end end
end
local plan = {
  { 14,  function() k:post_coded("{F1}") end },
  { 24,  function() k:post("tk2_ext\ndata_use flp1_\n") end },
  { 27,  function() k:post("ew flp1_retrowp\n") end },
  { 480, function() manager.machine.video:snapshot() end },
  { 482, function() down:set_value(1) end },
  { 483, function() down:clear_value() end },
  { 495, function() manager.machine.video:snapshot() end },
  { 497, function() manager.machine:exit() end },
}
local i = 1
emu.register_frame_done(function()
  local t = manager.machine.time.seconds
  if plan[i] and t >= plan[i][1] then plan[i][2](); i = i + 1 end
end)
LUA
    d=""
    for n in $(seq 160 199); do
        [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { d=:$n; break; }
    done
    [ -n "$d" ] || { echo "ci_ql: FAIL: no free X display in :160-:199"; exit 1; }
    Xvfb "$d" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 &
    xpid=$!
    trap 'kill $xpid 2>/dev/null' EXIT
    sleep 2
    # The Trump Card's ROMs are marked never properly dumped, so MAME opens
    # on a "known problems" box that waits for a key, and skip_warnings
    # cannot pass a box it has not seen in this (fresh) cfg folder. Press
    # Return while the box -- its flat (15,15,45) inside -- is on the screen,
    # and only then, so the QL itself is never sent a key from here. The
    # point is between the box's lines of text: its top edge has come out
    # at y 410 and at 411 (2026-12-23), so a point near it can miss.
    (
        i=0
        while [ $i -lt 120 ]; do
            sleep 2; i=$((i + 1))
            px=$(DISPLAY=$d import -window root -crop 1x1+600+465 txt:- 2>/dev/null | tail -1)
            case "$px" in
            *"(15,15,45)"*) DISPLAY=$d xdotool mousemove 512 384 key Return 2>/dev/null ;;
            esac
        done
    ) &
    wpid=$!
    ( cd "$run" && DISPLAY=$d timeout -k 10 900 "$MAME" ql -rompath "$roms" -exp trump512k \
        -flop "$img" -video soft -window -sound none -nothrottle -skip_gameinfo \
        -inipath "$run/ini" -cfg_directory "$run/cfg" -nvram_directory "$run/nvram" \
        -snapshot_directory "$run/snap" -seconds_to_run 510 -autoboot_script "$run/gate.lua" ) \
        > "$out/mame.log" 2>&1
    rc=$?
    kill $wpid 2>/dev/null
    kill $xpid 2>/dev/null
    trap - EXIT
    n=0
    for p in $(find "$run/snap" -name '*.png' | sort); do n=$((n + 1)); cp "$p" "$out/mame-$n.png"; done
    alv=$("$QLTOOLS" "$img" -n retrowp_alv 2>/dev/null)
    if [ $rc -ne 0 ]; then
        tail -5 "$out/mame.log"; echo "ci_ql: FAIL: MAME stopped with $rc"; fails=$((fails + 1))
    elif ! printf '%s\n' "$alv" | /usr/bin/grep -q '^doc paras='; then
        echo "ci_ql: FAIL: MAME: no marker on the floppy (screenshots in $out)"; fails=$((fails + 1))
    else
        echo "ci_ql: MAME: started at 640K, \"$(printf '%s\n' "$alv" | /usr/bin/grep '^doc paras=')\""
    fi
fi

[ $fails -eq 0 ] || { echo "ci_ql: FAIL ($fails)"; exit 1; }
echo "ci_ql: PASS"
