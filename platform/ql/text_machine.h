/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_QL_TEXT_MACHINE_H
#define WP_QL_TEXT_MACHINE_H

/* The text-mode shell on the Sinclair QL (platform/text/text_sys.h),
   M36 T36.7: retroplat's backends/ql, 64 columns by 25 rows. */
#define TEXT_SYS_MACHINE          "QL"
/* WordStar's keys until Quill's exist: Quill, the QL's own word
   processor, has no keymap here yet (docs/keymaps-native.md). */
#define TEXT_SYS_KEYMAP           WP_KEYMAP_WORDSTAR
/* QDOS joins a device and directories with underscores:
   "win1_letters_draft_rtf". A name with no device is in the data
   directory (DATA_USE). */
#define TEXT_SYS_PATH_SEP         '_'
#define TEXT_SYS_CLIPART          "clipart_"
/* SER2, the port a QL's modem or Pi goes on; SER1 is the printer's. */
#define TEXT_SYS_OFFLOAD_ENDPOINT "serial:ser2:9600"
/* The printer on SER1, with the handshake lines, which is how QL
   printers were wired; in Western 8-bit text. */
#define TEXT_SYS_PRINTER          "ser1h"
#define TEXT_SYS_PRINTER_CODEPAGE 1252
#define TEXT_SYS_HELP_KEY         "F1"
/* The manual is a file in the data directory, read when Help opens, as
   DOS's RETROWP.HLP: carried in the program it was 30 KB of a 640K QL,
   and one more feature's worth stopped the program starting there in
   MAME (2026-12-23). */
#define TEXT_SYS_HELP_FILE        "retrowp_hlp"
#define TEXT_SYS_HELP_MISSING     "Help is in retrowp_hlp, which isn't in the data directory."
#define TEXT_SYS_MAX_COLS         80
#define TEXT_SYS_SAMPLE_WHERE \
    "a Sinclair QL, built with C68. Word wrap and on-screen " \
    "rendering are driven entirely through the platform.h metrics seam " \
    "-- the engine itself has never heard of QDOS."

#endif /* WP_QL_TEXT_MACHINE_H */
