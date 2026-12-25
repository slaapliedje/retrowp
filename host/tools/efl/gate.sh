#!/bin/bash
# Run by host/tools/ci_efl.sh, in its container: builds RetroWP for EFL and
# drives it with the mouse and the keyboard, under openbox on Xvfb.
set -uo pipefail
RP=$1 OUT=$2
make -C "$RP" check-efl || exit 1
FLAGS=(RETROPLAT="$RP" EFL_BUILD=build/efl)
BIN=bin/efl/eretrowp
if [[ -n $EFL_ASAN ]]; then
    FLAGS=(RETROPLAT="$RP" EFL_BUILD=build/efl-asan BIN=build/efl-asan/bin CC="gcc -fsanitize=address,undefined")
    BIN=build/efl-asan/bin/efl/eretrowp
    export ASAN_OPTIONS=detect_leaks=0   # EFL and fontconfig keep theirs
fi
make -j"$(nproc)" "${FLAGS[@]}" efl >"$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log"; echo "EFL: FAILED (build)"; exit 1; }

export DISPLAY=:7 LANG=C.UTF-8 ELM_ACCEL=none ELM_ENGINE=x11 HOME=/tmp/home XDG_RUNTIME_DIR=/tmp/run
mkdir -p $HOME $XDG_RUNTIME_DIR; chmod 700 $XDG_RUNTIME_DIR
export DBUS_SESSION_BUS_ADDRESS=unix:path=$XDG_RUNTIME_DIR/bus
dbus-daemon --session --nofork --address=$DBUS_SESSION_BUS_ADDRESS >/dev/null 2>&1 &
Xvfb $DISPLAY -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
sleep 1
openbox >/dev/null 2>&1 &
sleep 1
export RETROWP_HOME=$HOME/rwp; mkdir -p $RETROWP_HOME; touch $RETROWP_HOME/retrowp.ci

bad=0
# The result first: "$(...)" in the text would replace $? before it was read.
check() { if [[ $2 == 0 ]]; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi; }
shot() { import -window root "$OUT/$1.png"; }
key() { xdotool key --delay 60 "$@"; sleep 0.5; }
type_() { xdotool type --delay 30 "$1"; sleep 0.5; }
click() { xdotool mousemove $((X + $1)) $((Y + $2)) click 1; sleep 0.7; }
doc() { sed -n 2p $RETROWP_HOME/retrowp.alv 2>/dev/null; }
start() {
    rm -f $RETROWP_HOME/retrowp.alv
    "$BIN" "$@" >>"$OUT/app.log" 2>&1 & A=$!
    for _ in $(seq 60); do [[ -s $RETROWP_HOME/retrowp.alv ]] && break; sleep 0.25; done
    sleep 1
    W=$(xdotool search --name '^RetroWP' | tail -1)
    eval "$(xdotool getwindowgeometry --shell "$W")"
}
quits() { for _ in $(seq 20); do kill -0 $A 2>/dev/null || { wait $A; return; }; sleep 0.25; done; kill $A; return 1; }

cp host/tests/fixtures/CHARSHT.RTF $HOME/
start $HOME/CHARSHT.RTF
[[ $(doc) == "doc paras=87 pictures=0 drawings=2 rows=16 frames=1" ]]; r=$?; check "the character sheet opens: $(doc)" $r
shot 1-sheet
click 40 12; shot 2-menu                       # File, by mouse
key Escape
key alt+v Down Return; shot 3-message          # View, Page View, by keyboard
key Return; shot 4-pageview
xdotool windowsize $W 560 500; sleep 1; shot 5-small
xdotool windowsize $W 740 600; sleep 1
key ctrl+q; quits; check "Ctrl+Q leaves, with nothing to save" $?

printf 'One\n' >$HOME/a.txt
start $HOME/a.txt
key ctrl+End; type_ 'Two & <3>'; key eacute Greek_alpha
key shift+Home ctrl+c End ctrl+v
key ctrl+o; shot 6-open                        # no question: the document stays open
key Escape
click 40 12; key s                             # the menu still answers after a dialog; its S is Save
# (the line's own letters: Shift+Home takes them all, and paste doubles them)
grep -q '<3>éα.*<3>éα' $HOME/a.txt; r=$?; check "typed, copied, pasted, saved from the menu: $(tr '\n' '|' <$HOME/a.txt)" $r
key ctrl+o; sleep 1.5; shot 7-open
[[ -n $(xdotool search --name '^Open$') ]]; check "the file selector opens" $?
key Escape
type_ x; key ctrl+q; key Escape; kill -0 $A 2>/dev/null; check "Escape at the question stays" $?
xdotool search --name '^RetroWP' >/dev/null; key ctrl+z ctrl+s ctrl+q; quits; check "and Ctrl+Q leaves once saved" $?

name() { xdotool getwindowname $W; }
start $HOME/a.txt                              # several open documents
key ctrl+n; type_ 'Second'
[[ $(name) == *Untitled* ]]; r=$?; check "Ctrl+N gives another document: $(name)" $r
key alt+f d; shot 8-documents         # short names: in a row
key Left Return
[[ $(name) == *a.txt* ]]; r=$?; check "Documents goes back to the first: $(name)" $r
key ctrl+q; shot 9-lose; key Escape
kill -0 $A 2>/dev/null; check "Quit asks about the other one" $?
key alt+f d; key Right Return
[[ $(name) == *Untitled* ]]; r=$?; check "and on to the second: $(name)" $r
key ctrl+z ctrl+z ctrl+w; shot 10-close        # its question; the first answer discards
key Left Return
[[ $(name) == *a.txt* ]]; r=$?; check "Close brings back the first: $(name)" $r
key ctrl+q; quits; check "then nothing is left to ask" $?

# A picture by hand, in page view: made bigger by its corner, then moved.
cp host/tests/fixtures/PICTURE.RTF $HOME/p.rtf
start $HOME/p.rtf
shot 11-picture                                # page view, kept from the first run
drag() { xdotool mousemove $((X + $1)) $((Y + $2)) mousedown 1; sleep 0.3
         xdotool mousemove $((X + ($1 + $3) / 2)) $((Y + ($2 + $4) / 2)); sleep 0.2
         xdotool mousemove $((X + $3)) $((Y + $4)); sleep 0.3; shot "$5"; xdotool mouseup 1; sleep 0.7; }
click 120 218; shot 12-selected                # selected: its handles show
drag 149 238 229 298 13-size
drag 150 230 350 380 14-move
shot 15-moved
key ctrl+s; sleep 0.5
goal=$(grep -a -o 'picwgoal[0-9]*' $HOME/p.rtf | tr -dc 0-9); high=$(grep -a -o 'pichgoal[0-9]*' $HOME/p.rtf | tr -dc 0-9)
(( ${goal:-0} > 1500 && ${high:-0} * 4 / 3 >= goal - 20 && ${high:-0} * 4 / 3 <= goal + 20 )); r=$?
check "dragged by its corner, bigger in proportion: $goal by $high twips, was 960 by 720" $r
at=$(grep -a -o -E 'pos[xy][0-9]+' $HOME/p.rtf | tr '\n' ' ')
grep -a -q -E 'phpg.*posx[0-9]+' $HOME/p.rtf; r=$?; check "and moved to a place on the page: $at" $r
key ctrl+z ctrl+z ctrl+s; sleep 0.5
grep -a -q picwgoal960 $HOME/p.rtf && ! grep -a -q posx $HOME/p.rtf; r=$?; check "two Undos put it back" $r
key ctrl+q; quits; check "and it leaves, saved" $?

# Shapes by hand (page view is still on): a box dragged out, then given a
# thick line and a grey fill, saved; then deleted, the text left alone.
printf '{\\rtf1\\ansi One\\par Two\\par Three\\par}' >$HOME/s.rtf
start $HOME/s.rtf
key alt+e; shot 16-editmenu; key d; shot 17-draw; key Return                     # Box: the one offered
drag 200 320 420 460 18-drawing
shot 19-drawn
key alt+e Up Return; shot 20-line; key Down Down Return; shot 21-fill; key Down Down Down Return
shot 22-pattern; key ctrl+s; sleep 0.5
n=$(grep -a -c wmetafile $HOME/s.rtf); at=$(grep -a -o -E '(pos[xy]|absw|pichgoal|rwpstack ?)[0-9]+' $HOME/s.rtf | tr '\n' ' ')
[[ $n == 1 && $at == *posx*posy* ]]; r=$?; check "a box drawn on the page: $at" $r
# The metafile's pen and brush records: 80 twips thick, solid grey 128.
tr -d '\r\n ' <$HOME/s.rtf | grep -a -q -i fa02000050000000000000 && tr -d '\r\n ' <$HOME/s.rtf | grep -a -q -i fc02000080808000; r=$?
check "with a 4 point line and a grey fill" $r
key Delete ctrl+s; sleep 0.5
! grep -a -q wmetafile $HOME/s.rtf && ! grep -a -q posx $HOME/s.rtf && grep -a -q Two $HOME/s.rtf; r=$?
check "Delete takes it and leaves the text" $r
key ctrl+z ctrl+s; sleep 0.5; grep -a -q wmetafile $HOME/s.rtf && grep -a -q posx $HOME/s.rtf; r=$?; check "Undo puts it back" $r
key ctrl+q; quits; check "and it leaves" $?

if grep -qE 'ERROR: AddressSanitizer|runtime error' "$OUT/app.log"; then
    grep -E -m5 'ERROR: AddressSanitizer|runtime error' "$OUT/app.log"; bad=1
fi
if [[ $bad == 0 ]]; then echo "EFL: PASSED"; else echo "EFL: FAILED (see build/eflgate)"; tail -5 "$OUT/app.log"; fi
exit $bad
