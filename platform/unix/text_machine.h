/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_UNIX_TEXT_MACHINE_H
#define WP_UNIX_TEXT_MACHINE_H

/* The text-mode shell on a Unix terminal (platform/text/text_sys.h):
   AMIX and Atari System V first (M28), any curses after. */
#define TEXT_SYS_MACHINE          "UNIX"
/* WordPerfect's keys: WordPerfect was the word processor on Unix
   workstations of the day, SCO's and the rest, and early Linux. Its
   chords are F-keys with Shift, Ctrl and Alt; on a terminal without Alt
   Esc stands in for it (app_shell.c's tx_esc_prefix). */
#define TEXT_SYS_KEYMAP           WP_KEYMAP_WORDPERFECT
#define TEXT_SYS_ESC_IS_ALT       1
#define TEXT_SYS_PATH_SEP         '/'
#define TEXT_SYS_CLIPART          "clipart/"
/* The first serial port, as SVR4 names it; the settings choose another. */
#define TEXT_SYS_OFFLOAD_ENDPOINT "serial:/dev/tty00:9600"
/* The spooler, through a pipe (backends/unix/file_unix.c), in Western
   8-bit text, which a line printer of the day or the spooler's filter
   takes. Its messages would land across the screen: asked first
   (text_sys_printer_ready), then quiet. */
#define TEXT_SYS_PRINTER          "|lp -s 2>/dev/null"
#define TEXT_SYS_PRINTER_CODEPAGE 1252
/* The manual's key under TEXT_SYS_KEYMAP, for the sample document. */
#define TEXT_SYS_HELP_KEY         "F3"
#define TEXT_SYS_MAX_COLS         255
#define TEXT_SYS_SAMPLE_WHERE \
    "a Unix terminal, through curses. Word wrap and on-screen " \
    "rendering are driven entirely through the platform.h metrics seam " \
    "-- the engine itself has never heard of curses or termcap."

#endif /* WP_UNIX_TEXT_MACHINE_H */
