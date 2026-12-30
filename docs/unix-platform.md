# AMIX and Atari System V (M28)

RetroWP on Amiga UNIX (AMIX 2.1, SVR4.0 for the A3000 and A4000) and
Atari System V (ASV, SVR4.0 for the TT030), as ONE program: a static AMIX
executable, which ASV runs through the amx module of its service pack
(github.com/slaapliedje/atari-sysv-sp1). A text version (curses),
and a window version on Motif 1.1 and X11R4.

## Building

`make unix-tests` builds the host test suite for it, `bin/unix/wptests`.
It needs three things outside this repository, each with a Makefile
variable:

| | | |
|---|---|---|
| `MANX` | `~/dev/manx` | `toolchain/sysv4-cc` and `sysv4-ld`: m68k-atari-mint-gcc given SVR4's headers and ABI, and the SVR4 linker; their header comments say how and why (4-byte alignment, pointer returns in d0 and a0, no leading underscore). The run-time pieces they leave out are `platform/unix/sysv_rt.c`, here. |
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

## RetroWP in a window: Motif (T28.4)

`make motif-host` builds `bin/motifhost/retrowp` with this machine's cc
and Open Motif 2.3.8 (Arch's `openmotif`), to try a change at once;
`make motif-objs` builds `bin/unix/retrowp-x.o` for AMIX and ASV, one
relocatable object as the terminal version's is, which the machine links
against its own Motif, Xt and Xlib: `sh link.sh retrowp-x.o retrowp motif`
(`platform/unix/pkg/link.sh`). X's own options work (`-display`,
`-geometry`); what follows them is a document to open.

**The API is Motif 1.1's and X11R4's, nothing later** -- what Atari System
V ships (its `libXm` has no 1.2 call in it: no tear-off menus, no drag and
drop, no `XmStringCreateLocalized`), and what every later Motif still
takes. So the m68k object is compiled against ASV's own headers, copied
off an ASV system into `ASV_X11_INC` (default `~/opt/asv-motif/include`:
`X11/` from `/home/rootshadow/include`, `Xm/` from `/home/X-distr/includeXm`)
and **never put in this repository**. Compiling against them is what
caught the keypad's `XK_KP_*` names, which came with X11R6. Where 1.1 and
2.x declare a type differently (the clipboard's ids, `int` then `long`)
`motif_internal.h` keeps both.

| | Motif |
|---|---|
| Atari System V | its own 1.1, with mwm (`/usr/lib/libXm.so`; Xt and Xlib under `/home/X-distr/ulib`) |
| AMIX 2.1 with amigaux | amigaux's Motif 2.3.8 package; installable on ASV too, through apkg |
| stock AMIX 2.1 | none (Commodore shipped Open Look): the terminal version |
| Linux | Open Motif 2.3.8 |

**The shell**, `platform/motif/app_shell.c`, follows the Mac's step for
step -- both are windows of square pixels with a point to the pixel. A
main window: the menu bar, built from the shared registry by
`wp_menubar_build` (menubar.h), so every title and item has the same
letter it has on DOS and the terminal, here Motif's mnemonic (Alt and the
letter); Help sits at the right, where Motif puts it. Beside each item the
key that does it under the scheme in use, as the terminal shell shows them.
Under it a drawing area the document is painted into, through a pixmap
copied to the window whole (no flicker on a TT's monochrome screen), with
the window's scroll bars at the right and the bottom; the ruler bar, the
ruler, page view and the status line are the shared ones. The keys are
WordPerfect's, as on the terminal: F3 is Help (WordPerfect's F1 is
Undelete), F7 Exit, and F10 -- which posts a Motif menu bar -- is left to
WordPerfect's Save under that scheme (`XmNmenuAccelerator` is cleared while
the scheme claims F10). The settings are the terminal version's files
(`~/.retrowp.cfg`, or `retrowp.cfg` in `RETROWP_HOME`), so the two share
them.

**The backends**, in retroplat: `backends/x11` draws and measures through
Xlib -- core fonts by XLFD name in ISO-8859-1, a point to the pixel, the
nearest bitmap size of a family or a scalable one at the size asked for, a
missing bold drawn twice a pixel apart, Greek, Cyrillic and Japanese from
retroplat's own glyphs (glyphrun.h), greys as stipples on a one-bit screen.
`backends/motif` adds the seam's dialogs (form dialogs, application-modal:
the question and a button per answer; a form of text fields and option
menus; focus starts on the default answer, since Space presses the focused
button and Motif 1.1 has no `XmNinitialFocus`) and the clipboard, through
Motif's own (`XmClipboard*`, STRING, so it pastes to and from an xterm),
keeping the UTF-8 for a paste back into RetroWP. Files, the timer and the
transport are `backends/unix`'s.

Tried on this PC under mwm on Xvfb (24-bit TrueColor and 8-bit
PseudoColor): the menus by mouse and by Alt, typing, the unsaved-changes
question, the Settings form, Help, and the character sheet with its
tables, frames and banner. On Atari System V (Hatari, TT030): linked there
by `link.sh ... motif`, dynamic against ASV's `libXm.so`, `libXt.so`,
`libX11.so`, `libsocket`, `libnsl` and `libc.so.1`, and run with its
display on an Xvfb here over the emulated network (`DISPLAY=192.168.30.1:N`,
the slirp host): the window was up 4 seconds after it started, in Motif
1.1's own colours, and took a click and keys. ASV's `libXm.so` takes
`regcmp` and `regex` from `libgen` without naming it, so the link adds
`-lgen` where there is one.

The package carries both versions: `retrowp` on a terminal, and `xretrowp`
in a window, which the postinstall links only where there is a Motif (its
placeholder says so otherwise, and pkgadd still succeeds).

The gate's xapp check (below) does the same unattended on ASV, from the
installed package.

**On AMIX** the window version uses amigaux 1.1's Motif 2.3.8 and X11R6.3
(the packages `motif`, `x11r6.3`, `regex` and `amixrt`, under
`/opt/amix/X11R6/lib` and `/opt/amix/lib`); stock AMIX 2.1 has no Motif.
Four things were needed:

- **The link.** amigaux builds with GCC 14, and AMIX 2.1's 1990 `ld`
  cannot read those libraries ("unknown section type"; with the sections
  retyped, "libelf error: elf_ndxscn"). So `link.sh` links against stubs
  instead: `platform/unix/pkg/dsostub.c`, compiled there by AMIX's own cc,
  reads each library's dynamic symbol table and writes C with a function
  for every function it exports and a zeroed array of the right size for
  every variable (the size matters: a program copies the variables it
  uses into itself). AMIX's cc and `ld -G -h SONAME` make each stub a
  shared library with the real one's name, so the program records the
  real libraries and gets them when it runs, through the run path
  (`LD_RUN_PATH`) and, as a fallback, `LD_LIBRARY_PATH` in the
  `xretrowp` wrapper. The stubs are never run, and are deleted after the
  link. Names the linker makes itself (`_end`, `_etext`, `_edata`,
  `_DYNAMIC`, `_GLOBAL_OFFSET_TABLE_`, ...) are left out of them.
- **The display.** AMIX's network does not come up in Amiberry, so the
  window is on AMIX's own screen: its X11R4 server `Xdmi` on `:0`,
  monochrome (`X` is the A2410 card's). That server's local connection is
  an SVR4 pipe X11R6.3's libX11 cannot use, so xretrowp connects over TCP
  loopback, `DISPLAY=127.0.0.1:0`.
- **Access.** The server refuses loopback unless `/etc/X0.hosts` names it
  (`localhost`, `127.0.0.1`), and it rereads that file, forgetting any
  `xhost`, whenever its last client leaves.
- **twm** (AMIX's window manager) waits for the user to place each new
  window with the mouse, a click Amiberry will not take from xdotool;
  `/.twmrc` with `RandomPlacement` (and `NoGrabServer`) stops it.

`pkgci.sh xamix` does all of that and starts xretrowp; `xstop` ends it.
Tried by hand and then by the gate: the character sheet in Motif under
twm, on AMIX's screen in Amiberry.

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

## The gate (T28.3)

`host/tools/ci_unix_matrix.sh` does all of the above unattended, beside
the other emulator matrices, and prints `UNIX MATRIX: N passed, M failed,
K skipped`. On each machine:

- **tests**: `wptests`, every case passing and at least
  `WP_UNIX_MIN_CASES` (780) of them run;
- **app**: `retrowp` opens the character sheet on a VT100, takes three
  keys, quits on F7, and its CI marker must name the same document as on
  the other machines (`doc paras=87 pictures=0 drawings=2 rows=16
  frames=1`), with the title bar seen on the terminal;
- **pkg**: the package (below) made by the machine's own pkgmk and
  pkgtrans, installed by pkgadd, the app check again as
  `/usr/bin/retrowp`, and pkgrm leaving nothing behind;
- **xapp**, inside pkg: on ASV, `/usr/bin/xretrowp`, which the postinstall
  linked against ASV's own Motif, opens the character sheet in a window on
  an Xvfb here under mwm (ASV reaches it as `192.168.30.1:N`, the slirp
  host; Liberation's faces under the core names Times, Helvetica and
  Courier, `X_FONTS_SRC`). Its CI marker must name the same document, it
  must take a click and End, and quit on F7; the window is kept as
  `$WP_UNIX_CI_DIR/asv-x-xretrowp.png`. Run only when the package has the
  window version (ASV's X headers at `ASV_X11_INC` when it was built).
  On AMIX, against amigaux's Motif, on AMIX's own screen (`pkgci.sh
  xamix`, above): the same marker, End and F7 typed through Amiberry,
  and Amiberry's window kept as `amix-x-xretrowp.png`. Run only when
  amigaux's packages are at `AMIX_MOTIF_PKGS` (default
  `~/opt/amigaux-pkgs`, kept out of git): the gate's base copy of AMIX
  then gets a third boot that installs them with pkgadd
  (`platform/unix/pkg/motifinst.sh`), through a placeholder file grown
  to 40 MB to carry them.

`host/tools/unix_ci.py` is the hands: telnet and serial-console logins,
ftp both ways, the app check (`unix_ci.py app local DIR FILE` tries it in
a pty here). Every outside piece -- the images, the AMIX kernel, the
Kickstart, the patched Hatari and Amiberry, xdftool, ufs1.py, ASV's
password files -- is a variable at the top of the script, and a machine
missing one is skipped with its name. Each run boots a copy; the work
goes in `WP_UNIX_CI_DIR` (`build/unixci`, about 800 MB).

Files reach ASV by ftp. AMIX's logins are telnet (2026-12-12): the gate's
Amiberry has an X-Surf 100 (`xsurf100z3_rom_file=:ENABLED`) and forwards
`AMIX_TELNET` (the serial port + 2) to the guest's port 23 through slirp
(`slirp_redir=tcp:PORT:23:10.0.2.15`). Two things make that work:

- AMIX must speak first. slirp learns the guest's address only from a
  packet the guest sends, so until then the forward accepts and goes
  nowhere. The base copy's `/etc/inet/network-config` ends with
  `/usr/sbin/ping 10.0.2.2 2`, added in its first boot. The MiSTer
  session found this.
- Amiberry's slirp binds a forward to every interface, and AMIX's root
  has no password, so a stock Amiberry would hand the LAN a root shell
  for the length of a run. The Amiberry the gate runs is a local build
  whose `src/slirp/socket.cpp` (`solisten`) binds loopback instead. Never
  point `AMIBERRY` at a stock one.

AMIX's telnetd ends a line CR NUL, and `unix_ci.py` drops the NULs. A
telnet login is a process of its own, so the 30-second spacing the
serial console needs (below) is not needed: logins come 10 s apart
(`gap` in the script). The run after the base image now takes about
7 minutes.

The files still go in through the image, as before, so the gate keeps a
base copy of it, made with boots over the serial console (again when the image or kernel is newer,
or the copy lacks either piece): the kernel in AmigaBoot, a 12 MB
`/home/rwpci.slot` that AMIX wrote itself, and the C Development Set,
which the stock image lacks (it has `ld` alone) and the package needs to
link: segment 04 of the AMIX 2.1 tape (`AMIX_TAPE`), a cpio archive of the
files from `/`, written over the slot and unpacked by AMIX. Each run then
writes the tar over the slot's blocks while the image is off
(`ufs1.py replace`) and AMIX untars it.

What the runs taught:

- An SVR4 terminal takes 256 characters to a line, so longer steps are
  scripts (`platform/unix/pkg/pkgci.sh`), not typed.
- SVR4.0's pkgtrans takes an output name it cannot find for a device, so
  the file is made empty first.
- AMIX has no `nocheck` admin file, so the package brings its own
  (`platform/unix/pkg/admin`), and its pkgadd asks before running a
  package's scripts whatever that file says (pkgci.sh answers y).
- Amiberry drops its serial port's carrier whenever the TCP client goes.
  That hangs AMIX's line up: the shell dies, init restarts the console's
  ttymon, which is hung up in turn while nobody is connected, and after
  enough of that init gives up on the line ("Command is respawning too
  rapidly") and nothing answers it for minutes. `host/tools/serial_hold.py`
  holds the port open for the whole run and relays it to each command
  (`AMIX_RELAY`, the serial port + 1), so the shell lives from one to the
  next.
- AMIX's serial login is init's (`/etc/inittab`'s `ser`, a `ttymon -g`
  init respawns; the port monitor's own `ser` is disabled), and every
  command the gate sends is a login of its own, whose logout ends that
  ttymon. Restarted more than about ten times in two minutes, init gives
  up on it for minutes ("Command is respawning too rapidly", on AMIX's
  screen) and nothing answers the line. The package step polled every
  10 s while pkgadd ran, and so turned the console off -- which looked,
  for a while, like pkgadd breaking the line. It polls every 30 s, as the
  suite always did. pkgadd and pkgrm still run from `at` (nothing holds a
  login open while they work), queued for the next minute: SVR4.0's `at`
  takes `now` as the start of the current minute and answers "too late".
  Where `at` refuses, ASV runs the step directly on its telnet login; AMIX
  fails. Found by holding the machine (UNIX_CI_HOLD=1) and logging in on
  its own screen, where the console still answered. Only the base image's
  boots use the serial console now.

### A crash on emulated ASV that depends on where code lands

On 2026-12-25 the suite died on ASV of a segmentation fault, three runs
out of three, in `drawing_arc_quarter`; the same binary passes on AMIX,
and the same objects linked 1 KB further on pass on ASV. It is Hatari's
68030, not this code and not ASV. The core shows one argument pushed
twice: in prefetch mode, an instruction with a `-(An)` or `(An)+` whose
fetch-ahead touches a page not yet in memory adjusts its register twice.
`fill_icache030` drops that fault, as it should, but `mmu030_page_fault`
has already changed the register. A second fault in the same code undid a
user program's stack adjustment on the kernel's stack pointer, which
could halt the whole machine.

A program of nothing but pushes across page boundaries, its pages pushed
out of memory first, halted the machine under the unfixed Hatari both
times and is right in every case under the fixed one. The Hatari the gate
runs has the fix since 2026-12-26 (and WinUAE took it, its pull request
776). Exit code 139 from the ASV suite under another Hatari, in a test
that passes elsewhere, is probably this: point `HATARI_ASV` at a fixed
build.

A third fault of the same family turned up on 2026-12-29: exit code 138
(Bus Error), three runs out of three, in `msword_find_jumps_to_match`.
The core stopped at an `rts` just past a page boundary, after a
`movem.l (sp)+` at the page's end. Hatari wrote the new stack pointer
before the instruction's last prefetch; when that prefetch faulted, the
instruction started again from the beginning and moved the pointer a
second time. With the pointer written after the prefetch the same binary
passes, 916 of 916. The gate's Hatari has this fix since 2026-12-29.

## The package

`make unix-pkg` lays out an SVR4 package in `build/unixpkg`
(`platform/unix/pkg/mkpkg.sh`): `pkginfo` (PKG=RetroWP), `prototype`, the
`copyright` pkgadd shows, and the files, at fixed paths -- AMIX's pkgadd
would not take a relocatable one without asking for a base directory,
whatever its admin file said:

| | |
|---|---|
| `/opt/RetroWP/lib/retrowp.o`, `link.sh` | RetroWP as one relocatable object (`make unix-objs`: our objects, `sysv_rt.o` and libgcc, by `ld -r`), and the script that links it |
| `/opt/RetroWP/lib/retrowp` | the program, made by the postinstall, with WPCJK.FNT, WPSKK.DIC, WPJIS.TBL and `clipart/` beside it, where it looks |
| `/opt/RetroWP/bin/retrowp` | `exec /opt/RetroWP/lib/retrowp "$@"` |
| `/opt/RetroWP/lib/retrowp-x.o`, `dsostub.c` | the window version as one object, and the stub writer AMIX needs to link it (above); the postinstall makes `/opt/RetroWP/lib/xretrowp` where there is a Motif |
| `/opt/RetroWP/bin/xretrowp`, `/usr/bin/xretrowp` | the wrapper, which adds amigaux's library directories to `LD_LIBRARY_PATH`, and its link |
| `/usr/bin/retrowp` | a symbolic link to that |
| `/opt/RetroWP/doc` | COPYING, NOTICE.txt, `dist/unix/README.txt`, a sample retrowp.cfg |

The program is linked as the package installs: the postinstall runs
`link.sh`, which finishes the object with the machine's own `/usr/ccs/bin/ld`,
start-up files (`crt1.o`, `crti.o`, `values-Xa.o`, `crtn.o`), curses (or
termlib), sockets and C library, over a placeholder the package lists as
a volatile file, so `pkgrm` removes it with no script (AMIX's pkgrm cannot
be answered about a removal script, and its stock `installf -f` dies of a
bus error). So the package holds none of AMIX's or Atari System V's code
(dist/NOTICE.txt), and on ASV the program is a native ASV one -- dynamic
against ASV's `libc.so.1`, `libsocket`, `libnsl` -- not an AMIX one through
the amx module. Linked that way on ASV the suite passed 790/790 and the app
check opened the character sheet. It needs the C Development Set; without it
`link.sh` says so and pkgadd fails, leaving the package partly installed
until the set is added and pkgadd run again. The stock AMIX test image has
`ld` but not the rest of that set.

The datastream is made on the machine, by its own tools, as the gate
does: `sh platform/unix/pkg/pkgci.sh make` in a directory holding
`build/unixpkg`; `pkgadd -d retrowp.pkg RetroWP` installs it. The gate
brings ASV's copy back as `$WP_UNIX_CI_DIR/retrowp.pkg`, which is the
file released (v0.40.1 on).

## What the first runs found

- The undo fuzz failed on ASV and passed on Linux: SVR4's `rand` drew a
  sequence glibc's never had, and it found a real engine bug (docs/
  editing.md, "Undo of an insert"). Fixed for every machine.
- After a reset AMIX reports POLLERR alone, yet `read` still hands over the
  bytes that came before it; the transport reads on a hang-up or an error
  instead of giving up.
