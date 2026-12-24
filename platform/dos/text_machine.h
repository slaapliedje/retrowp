/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_DOS_TEXT_MACHINE_H
#define WP_DOS_TEXT_MACHINE_H

/* The text-mode shell on DOS (platform/text/text_sys.h). */
#define TEXT_SYS_MACHINE          "DOS"
/* With no keymap= line, DOS starts in WordStar's keys, the word
   processor of the machine (docs/keymaps-native.md). */
#define TEXT_SYS_KEYMAP           WP_KEYMAP_WORDSTAR
#define TEXT_SYS_PATH_SEP         '\\'
#define TEXT_SYS_CLIPART          "CLIPART\\"
/* COM1 at 9600 baud -- the same "one plausible fixed serial endpoint,
   no device-discovery UI yet" scope platform/atari's own AUX endpoint
   and platform/amiga's own WP_AMIGA_OFFLOAD_ENDPOINT each keep. */
#define TEXT_SYS_OFFLOAD_ENDPOINT "serial:0:9600"
/* DOS's printer device, LPT1 unless MODE says otherwise; a printer on a
   PC takes the PC's own character set. */
#define TEXT_SYS_PRINTER          "PRN"
#define TEXT_SYS_PRINTER_CODEPAGE 437
/* The manual's key under TEXT_SYS_KEYMAP, for the sample document. */
#define TEXT_SYS_HELP_KEY         "F1"
/* The manual is read from this file when Help opens, not carried in the
   program: 30 KB of a 640 KB machine (M30, 2026-12-13; dos-platform.md). */
#define TEXT_SYS_HELP_FILE        "C:\\RETROWP.HLP"
#define TEXT_SYS_HELP_MISSING     "Help is in RETROWP.HLP, which isn't beside RETROWP.EXE."
#define TEXT_SYS_MAX_COLS         80
/* The CI marker carries the free memory (text_sys_heap, sys_dos.c), the
   number M31 watches. */
#define TEXT_SYS_HEAP_REPORT
#define TEXT_SYS_SAMPLE_WHERE \
    "real 16-bit DOS under Open Watcom. Word wrap and on-screen " \
    "rendering are driven entirely through the platform.h metrics seam " \
    "-- the engine itself has never heard of INT 10h or INT 16h."

#endif /* WP_DOS_TEXT_MACHINE_H */
