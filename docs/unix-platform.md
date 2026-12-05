# AMIX and Atari System V (M28)

RetroWP on Amiga UNIX (AMIX 2.1, SVR4.0 for the A3000 and A4000) and
Atari System V (ASV, SVR4.0 for the TT030), as ONE program: a static AMIX
executable, which ASV runs through the amx module of its service pack
(github.com/slaapliedje/atari-sysv-sp1). A text version first (curses),
then X11 (R4).

## Building

`make unix-tests` builds the host test suite for it, `bin/unix/wptests`.
It needs three things outside this repository, each with a Makefile
variable:

| | | |
|---|---|---|
| `MANX` | `~/dev/manx` | `toolchain/sysv4-cc` and `sysv4-ld`: m68k-atari-mint-gcc given SVR4's headers and ABI, and the SVR4 linker; their header comments say how and why (4-byte alignment, pointer returns in d0 and a0, no leading underscore). `os/sysv4/sysv_rt.c` is linked in. |
| `ASV_CROSS` | `~/dev/amix/ashnazag/toolchain/amix` | the `m68k-cbm-sysv4` binutils |
| `AMIX_SYSROOT` | `~/opt/amix-sysroot/sysroot` | headers and libraries copied off an AMIX system. **Never in this repository.** |

RetroWP's own code (engine, retroplat's portable half, platform/common,
the transport, the services) compiles there under the project's strict
flags: `-std=c89 -pedantic -Wall -Wextra -Werror`, at `-O1` (that GCC
miscompiled NetHack at `-O2`). The tests are the PC's own, built loosely,
with `host/unix/compat.h` forced in for what they take from later Unixes
(socklen_t, setenv, snprintf; host/unix/harness_unix.c).

## RetroWP on a terminal (T28.2)

`make unix` builds `bin/unix/retrowp`, the word processor itself, static
for AMIX and ASV against SVR4.0's curses (`libtermlib.a`); `make
unix-host` builds the same sources with this machine's cc and ncursesw,
to try a change in a terminal at once. `retrowp sheet.rtf` opens a file.

**It is the DOS shell.** `platform/text/app_shell.c` is what DOS ran as
`platform/dos/app_shell.c`, now written against retroplat's text-cell
seam (`backends/textcell/tcell.h`): cells of a character and a PC
attribute, the cursor, rows kept and put back, and keys as a PC gives
them (character, scan code, shift state). DOS implements it on B800 and
the BIOS (`tcell_dos.c`); Unix on a cell buffer that curses gets when the
shell next waits for a key (`tcell_unix.c`), translating curses's keys
into PC scan codes -- so every keymap, the menus and the dialogs work
unchanged. What else differs is `platform/text/text_sys.h`, given by
`platform/<machine>/sys_<machine>.c` and `text_machine.h`. The cell
metrics, the dialogs, the CP437 table and the PC colours moved from the
DOS backend to `backends/textcell`, shared.

| | DOS | Unix |
|---|---|---|
| screen | 80 x 25 | the terminal's, up to 255 x 100, read again when it changes |
| settings | `C:\RETROWP.CFG` | `~/.retrowp.cfg` (`$RETROWP_HOME/retrowp.cfg` if set) |
| printer | `PRN`, code page 437 | `|lp -s`, code page 1252, when `lpstat -d` names a destination (or LPDEST/PRINTER is set) |
| gateway | `serial:0:9600` | `serial:/dev/tty00:9600` |
| keys | WordStar | WordPerfect |

**The terminal.** Colour where curses has it (eight colours, or sixteen
with the bright ones), else reverse video for a background and bold for
a bright letter -- a VT100 shows the title bar, menus and selection. What
the terminal can show is read from the locale (LC_ALL, LC_CTYPE, LANG)
unless `RETROWP_CHARSET` says (`ascii`, `latin1`, `utf8`): UTF-8 (ncursesw
only), Latin-1, or the nearest plain letter and else '?'. Wide
characters take two cells on UTF-8 and show "[]" otherwise. Box drawing is
curses's line drawing (ACS) where UTF-8 is not there.

**Keys.** Function keys and arrows by terminfo, and where its entry lacks
them (a VT100 has no F5-F10, and xterm sends them anyway) by decoding
`ESC [ ... ~` and `ESC O x` itself, with xterm's modifier parameter
(`ESC [ 1 ; 5 S` is Ctrl+F4). Function keys with Shift, Ctrl or Alt become
the PC's own codes for those chords (Shift+F7 prints; Ctrl+F4 and Alt+F4
are WordPerfect's Move and Block). Alt+key where the terminal sends Alt as
an Esc prefix (60 ms), Alt+F-key as Esc before the key's sequence.

Unix starts in **WordPerfect's keys**, the word processor of Unix
workstations then and of early Linux: F10 saves, F7 leaves, F3 is Help
(as in 5.1, since this scheme has F1 as Undelete), Alt+= lights the menu
bar. A terminal with no Alt key -- a VT100, a serial console -- reaches
the Alt chords by Esc and then the key, at any pace: Esc F the File menu,
Esc = the bar, Esc F4 Block (`TEXT_SYS_ESC_IS_ALT`, the shell's
`tx_esc_prefix`; only under WordPerfect, outside its prompts, since vi and
the dialogs need Esc). ncurses's own wait after Esc is cut from a second
to 60 ms. A UTF-8 terminal types any character (TCELL_SCAN_UNICODE). No
mouse.

**Resizing** is ncurses's KEY_RESIZE: the screen is read again and the
document laid out to the new width (the page's column, or the window's
when narrower). SVR4.0's curses has no such key, and AMIX and ASV
terminals keep their size.

**Seen working, 2026-12-04:** Linux (xterm, ncursesw): typing in UTF-8,
menus, Help, a long path saved, wider and narrower windows reflowed, the
ASCII fallback. Atari System V (telnet into Hatari, as a VT100): the same
in reverse video; F10; a file opened from the command line, saved and
read back; File > Print into a stand-in `lp` that kept the page; Latin-1
shown by SVR4's curses; Ctrl+K Q back to the shell (then under WordStar's
keys; later under WordPerfect's: F3 Help, Esc F, Esc =, Esc F4 marking a
block, F7 back to the shell); recovery offered
after a killed session. AMIX (A4000 in Amiberry, its 9600-baud serial
console): typing, the Format menu, a save read back, the quit. The image
here has no printer configured, so nothing reached a real spooler.

## The backend: retroplat `backends/unix`

- `timer_unix.c`: `times()` in clock ticks, which SVR4.0 has and no one
  sets back; SVR4.0 has no `clock_gettime`.
- `transport_unix.c`: `tcp:` by `gethostbyname` (or a dotted address), a
  non-blocking connect that also takes EAGAIN (System V's streams);
  `serial:` raw 8N1 by hand (no `cfmakeraw`), 9600 to 38400. Ports are not
  listed yet: a port is chosen by typing its device.
- `tcell_unix.c` (the screen and keys, above), `draw_unix.c` (text into
  the cells as Unicode, fills, the placeholder window) and `file_unix.c`
  (stdio, plus a name beginning `|` opened as a pipe: the printer).
- Memory and the clipboard are the host backend's, plain C. The test
  suite still takes the host's drawing and files, which is what the
  tests want.

## Running the tests

**Atari System V**, in Hatari: a copy of `~/dev/asv/vimtest/asv.img` (the
amx module and a `dev` login) under `hatari-asv` with slirp, telnet and
ftp forwarded (`hsh.py`, `hput.py`). The files the tests read go with the
program in a tar: the three Japanese data files, `host/tests/fixtures`,
`clipart`, `docs/help`, `docs/retrowp.cfg`, `services/spell/data`. 2026-12-03:
**790/790 passed, 95 skipped** -- 81 want a gateway (Python, or the PC's
mock), 7 a clock the test can push, 5 the host backend's stand-in serial
ports, one a FIFO and one 127.0.0.1, which that image's loopback lacks
(it carries 192.168.30.2).

**AMIX**, 2026-12-04: **791/791 passed, 94 skipped** (127.0.0.1 is there,
so the hangup test runs), in Amiberry (`~/dev/amix/harness`'s A4000D config, the 53C770
build): a copy of `amix-xsurf.hdf` with `unix.log9` put into its AmigaBoot
partition, on its own display, IPC socket (`XDG_RUNTIME_DIR`) and ports --
never the harness's own `emu6.sh`, which `pkill`s every Amiberry. Its
network does not come up in the emulator (`ifconfig aen0` refuses), so files
go over the serial console (`amixput.py`, about 1 KB/s) as one `compress`
(.Z) file: AMIX has `zcat` and no gzip. Two traps: groups of codes are
counted from where each code width began, not from the file's start (gzip
-d is the check), and AMIX's `tar` will not read a pipe, so `zcat` to a
file first.

## What the first runs found

- The undo fuzz failed on ASV and passed on Linux: SVR4's `rand` drew a
  sequence glibc's never had, and it found a real engine bug (docs/
  editing.md, "Undo of an insert"). Fixed for every machine.
- After a reset AMIX reports POLLERR alone, yet `read` still hands over the
  bytes that came before it; the transport reads on a hang-up or an error
  instead of giving up.
