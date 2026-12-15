#!/bin/bash
# DOS printing gate (M31 follow-up, 2026-12-15).
#
# Opens the character sheet in bin/dos/RETROWP.EXE under DOSBox-X with
# LPT1 captured to a file, prints it once with each printer language
# (WordPerfect keys: Shift+F7, 2 = Printer, then the language, Enter),
# and checks what reached the port:
#
#   Plain text  CP437 box lines and the title, no escape codes
#   Epson       starts ESC @, the title in ESC E ... ESC F (emphasised)
#   HP PCL      starts ESC E (reset), the title in ESC (s3B
#   PostScript  a DSC header, %%Pages: 1, and Ghostscript renders it
#
# then once more with LPT1 disabled, where RetroWP must say the printer
# isn't ready (INT 17h) instead of DOS's Abort, Retry, Fail; the gate
# checks nothing was captured and keeps the screen as noprn.png.
#
# Why DOSBox-X and not the DOSBox of ci_dos.sh: plain DOSBox has no
# parallel port to capture. Why it matters: the print path crosses the
# overlay boundary (format_prn is overlaid, pageprint/psdev resident;
# docs/dos-platform.md, "Overlays"), and nothing else prints from DOS.
#
# Usage: host/tools/ci_dos_print.sh   (after make dos-app)
set -u
cd "$(dirname "$0")/../.."
. host/tools/display_lib.sh

for t in dosbox-x Xvfb xdotool; do
    command -v $t >/dev/null || { echo "dos-print: SKIP ($t not installed)"; exit 0; }
done
[ -f bin/dos/RETROWP.EXE ] || { echo "dos-print: FAIL (bin/dos/RETROWP.EXE missing; make dos-app)"; exit 1; }

FIX=host/tests/fixtures/CHARSHT.RTF
WORK="$(mktemp -d "${TMPDIR:-/tmp}/wp-dosprint.XXXXXX")"
OUT="build/dosprint"; mkdir -p "$OUT"
fail=0

# run <name> <parallel1 setting> <xdotool keys...>
run() {
    local name="$1" par="$2"; shift 2
    local D="$WORK/$name" d X P WID k
    mkdir -p "$D/c"
    cp bin/dos/RETROWP.EXE bin/dos/RETROWP.HLP "$FIX" "$D/c/"
    echo ci > "$D/c/RETROWP.CI"
    printf 'keymap=wordperfect\r\n' > "$D/c/RETROWP.CFG"
    [ "$par" = file ] && par="file file:$D/lpt1.prn"
    cat > "$D/x.conf" <<C
[sdl]
output=surface
[dosbox]
machine=svga_s3
memsize=16
[parallel]
parallel1=$par
[autoexec]
MOUNT C "$D/c"
C:
RETROWP.EXE CHARSHT.RTF
C
    d="$(wp_free_display $((400 + ($$ % 100))))"
    Xvfb "$d" -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 & X=$!
    sleep 2
    HOME="$D" DISPLAY="$d" SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy \
        dosbox-x -conf "$D/x.conf" -nopromptfolder >"$D/log" 2>&1 & P=$!
    for _ in $(seq 1 60); do [ -s "$D/c/RETROWP.ALV" ] && break; sleep 1; done
    sleep 2
    WID=$(DISPLAY="$d" xdotool search --pid $P 2>/dev/null | tail -1)
    for k in "$@"; do
        case "$k" in
            wait:*) sleep "${k#wait:}" ;;
            *) DISPLAY="$d" xdotool key --window "$WID" "$k" 2>/dev/null; sleep 1 ;;
        esac
    done
    DISPLAY="$d" import -window root "$OUT/$name.png" 2>/dev/null
    kill -9 $P 2>/dev/null; wait $P 2>/dev/null
    kill $X 2>/dev/null; wait $X 2>/dev/null
    [ -f "$D/lpt1.prn" ] && cp "$D/lpt1.prn" "$OUT/$name.prn"
    head -2 "$D/c/RETROWP.ALV" 2>/dev/null | tail -1 > "$OUT/$name.alv"
}

check() { # <name> <description> <test...>
    local name="$1" what="$2"; shift 2
    if "$@"; then echo "dos-print: $name: ok ($what)"
    else echo "dos-print: $name: FAIL ($what)"; fail=1; fi
}
run plain file shift+F7 wait:2 Return wait:30
run epson file shift+F7 wait:2 2 wait:1 2 wait:2 Return wait:40
run pcl   file shift+F7 wait:2 2 wait:1 3 wait:2 Return wait:40
run ps    file shift+F7 wait:2 2 wait:1 4 wait:2 Return wait:40
run noprn disabled shift+F7 wait:2 Return wait:10

check plain "title, CP437 box line, no escapes" \
    bash -c "has() { LC_ALL=C /usr/bin/grep -q -a -F -e \"\$1\" '$OUT/plain.prn'; }; has \"ADVENTURER'S RECORD\" && has \$'\xc4\xc4\xc4' && ! has \$'\033'"
check epson "ESC @ then emphasised title" bash -c "[ \"\$(head -c 2 '$OUT/epson.prn')\" = \$'\033@' ] && LC_ALL=C /usr/bin/grep -q -a -F -e \$'\033'\"EADVENTURER'S RECORD\"\$'\033F' '$OUT/epson.prn'"
check pcl "ESC E reset then bold title" bash -c "[ \"\$(head -c 2 '$OUT/pcl.prn')\" = \$'\033E' ] && LC_ALL=C /usr/bin/grep -q -a -F -e \$'\033'\"(s3BADVENTURER'S RECORD\" '$OUT/pcl.prn'"
check ps "DSC header and one page" bash -c "head -1 '$OUT/ps.prn' | /usr/bin/grep -q '^%!PS-Adobe' && /usr/bin/grep -q '^%%Pages: 1' '$OUT/ps.prn'"
if command -v gs >/dev/null; then
    check ps "Ghostscript renders 1 page" bash -c "gs -q -dSAFER -dBATCH -dNOPAUSE -sDEVICE=png16m -r60 -sOutputFile='$OUT/ps_page%d.png' '$OUT/ps.prn' >/dev/null 2>&1 && [ -f '$OUT/ps_page1.png' ] && [ ! -f '$OUT/ps_page2.png' ]"
fi
check noprn "no port: nothing captured (screen kept as noprn.png)" \
    bash -c "[ ! -f '$OUT/noprn.prn' ] && /usr/bin/grep -q 'paras=' '$OUT/noprn.alv'"

rm -rf "$WORK"
[ $fail = 0 ] && echo "dos-print: PASS" || echo "dos-print: FAIL (captures and screens in $OUT/)"
exit $fail
