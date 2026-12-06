RetroWP for AMIX and Atari System V
===================================

One package for both, with two programs: retrowp runs on a terminal
through curses (the console, a serial terminal, or telnet, as a VT100 or
better), and xretrowp in a window under X, with Motif's menus and
dialogs and the mouse.

Installing
----------
As root:

    pkgadd -d retrowp.pkg RetroWP

It goes into /opt/RetroWP, with /usr/bin/retrowp and /usr/bin/xretrowp
to start it.
`pkgrm RetroWP` takes it out again.

The package is linked as it installs, against your system's own C
library, curses and sockets, so it needs the C Development Set (ld and
/usr/ccs/lib). Without it pkgadd stops and says so; install that set
from your system's media and run pkgadd again.

xretrowp is linked against your system's Motif, Xt and Xlib: Atari
System V's own Motif, or on AMIX the Motif package from amigaux.org
(AMIX 2.1 as Commodore shipped it has no Motif). Without one the
package still installs, retrowp works, and xretrowp says what it needs.

Using it
--------
    retrowp                 the sample document
    retrowp letter.rtf      opens a file
    xretrowp letter.rtf     the same, in a window (X's -display and
                            -geometry work too)

The keys are WordPerfect 5.1's, the word processor of Unix in its day:
F3 Help, F10 Save, F7 Exit, Alt+F4 Block, Ctrl+F4 Move, F2 Search,
F6 Bold, F8 Underline. In xretrowp Alt and a menu's letter opens it
(Alt+F for File). On a terminal Alt+= lights the menu bar. A terminal with no Alt key
takes Esc and then the key instead: Esc =, Esc F, Esc F4. keymap= in
~/.retrowp.cfg chooses another scheme (WordStar, vi, Emacs, ...);
/opt/RetroWP/doc/retrowp.cfg is a sample with every setting.

Your settings, the recovery file autosave writes and a spelling
dictionary of your own are kept in your home directory, as
.retrowp.cfg, .retrowp.rec and .wpspell.dic. RETROWP_HOME names another
directory for them.

Printing goes to the spooler (lp). Greek, Cyrillic and Japanese text is
kept, read and written; the terminal shows what it can and the nearest
plain letter for the rest.

The offload gateway (a Raspberry Pi; grammar, the big dictionary,
thesaurus, ODT and PDF) is reached on /dev/tty00 at 9600 baud unless
offload= in the settings names another link, such as tcp:host:port.

Licence
-------
GPL-2.0-or-later. /opt/RetroWP/doc/COPYING is the licence and
/opt/RetroWP/doc/NOTICE.txt lists the other things the program contains.
None of your system's own code is in the package: it is joined to it
on your machine, when it installs.
Source: https://github.com/slaapliedje/retrowp
