# RetroWP on the Enlightenment libraries (M39)

`eretrowp`, RetroWP for a Linux desktop made of EFL, first of all
ResurrectionE (Enlightenment DR13.3 brought back). It has no theme code:
its menus, scroll bar, dialogs and file selector are plain Elementary
widgets and wear whatever theme the desktop does.

    make efl       bin/efl/eretrowp; needs elementary, freetype2, fontconfig
    make efl-ci    builds it and drives it in a container; needs only podman

Clipart and the Japanese files are looked for beside the program. The
settings, recovery file and picture cache are the terminal version's
(`~/.retrowp.cfg`), so the two share them. With no scheme chosen there the
keys are Word's (Ctrl+S, Ctrl+C, Ctrl+Z, F1 for Help), which is what a
Linux desktop's programs use.

## How it is put together

`platform/efl/app_shell.c` follows the Motif shell. Under it are two
retroplat backends, plus `backends/unix` for files, the timer and the
transport:

- **`backends/ft`** draws into a buffer of 32-bit pixels: letters by
  FreeType, found through fontconfig, shapes by FreeType's rasteriser. It
  knows nothing of EFL and would serve any toolkit that shows a bitmap. A
  character the chosen font lacks comes from one that has it, so Greek,
  Cyrillic and Japanese need no glyphs of ours. Letters stand on quarter
  pixels, which is what keeps page view readable at odd zooms.
- **`backends/efl`** has the seam's dialogs, a file selector and the
  clipboard.

The document is one Evas image inside Elementary's scroller, as tall as
the whole document but with a picture on it only as big as what shows,
moved to wherever the scroller is looking. So the scroll bar and the wheel
are the toolkit's own. In the flowing view the scroller counts in lines
(`line_step()` pixels each), in page view in pixels.

EFL's callbacks only note down what happened; the main loop acts on it. A
dialog waits by running the main loop, and that is safe only from outside
a callback (`efl_internal.h`).

An inch is 96 pixels times Elementary's own scale setting.

## What EFL 1.29 does that the code works round

- **Menus are mouse only**, and nothing tells which one is down. So the bar
  holds titles alone, and each opens a menu of its own under it, which the
  arrows, Return, Escape and the items' letters work (the letters are the
  ones on every other port). Elementary's menus have no column for a key,
  so it stands in brackets after the label.
- **`elm_win_modal_set` disables the menu bar for good**: the window sends
  "block" to the menu, and "unblock" under another event's name. It is not
  used; the shell ignores its own window while a dialog is up.
- **A window made smaller** lays its contents out as if it had no menu
  bar, until something in the frame changes. `look_round()` sets the title
  again, which is enough.
- **An accented letter with no input method** arrives as a Latin-1 byte
  where UTF-8 is promised.
- **The focus** did not come back from a closed dialog under E13 when the
  pointer had not moved, and with it no clicks arrived either. The backend
  asks for it (`elm_win_activate`).

## Fonts

A document that names no font is drawn in the fixed-pitch face in the
flowing view, as on every port, and in page view as it prints, in a Times.
"Times" is Liberation Serif, Nimbus or TeX Gyre where one is installed;
their letters are as wide as the printer's. Without one the desktop's
serif stands in, and its words are drawn closer together to fit.

## Tried, and not

The gate (`host/tools/ci_efl.sh`, X11, openbox, Elementary's default
theme) opens the character sheet, whose marker must match the other
ports', works a menu by mouse and one by keyboard, page view, a resize,
typing, copy and paste, Save and the questions. It has also been run with
the address and undefined-behaviour sanitizers (`EFL_ASAN=1`). By hand,
under E13 with its DEFAULT and DEFAULT_small themes: the same, and
Settings, the wheel, dragging the scroll bar, selecting with the mouse.

Not tried: Wayland; a scaled desktop; an input method (there is no
pre-edit, so Japanese goes through RetroWP's own keyboard); printing from
it; the Pi link. There is no package or desktop file yet.
