/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_TEXT_SYS_H
#define WP_TEXT_SYS_H

#include "types.h"

/* The text-mode shell (platform/text/app_shell.c) runs on DOS and on
   Unix (M28). The screen and the keys reach it through retroplat's
   text-cell seam (tcell.h); what else differs between the machines is
   here: each one's text_machine.h, beside its main.c, gives the
   constants, and its sys_<machine>.c the functions. */
#include "text_machine.h"

/* What text_machine.h defines:
     TEXT_SYS_MACHINE          the machine's name in the settings ("DOS")
     TEXT_SYS_KEYMAP           the keys with no keymap= line (wp_keymap_id)
     TEXT_SYS_PATH_SEP         the path separator
     TEXT_SYS_CLIPART          the bundled clipart's folder, beside the program
     TEXT_SYS_OFFLOAD_ENDPOINT the gateway's link by default
     TEXT_SYS_PRINTER          where a printout goes (printer_path, app_ctx.h)
     TEXT_SYS_PRINTER_CODEPAGE the printer's character set
     TEXT_SYS_HELP_KEY         the manual's key under TEXT_SYS_KEYMAP ("F1")
     TEXT_SYS_MAX_COLS         the widest screen the shell lays out
     TEXT_SYS_ESC_IS_ALT       if defined, Esc then a key is Alt with it
                               under WordPerfect (a terminal with no Alt)
     TEXT_SYS_SAMPLE_WHERE     the rest of the sample document's first
                               sentence: where it is running */

/* Before anything is drawn, and as the program leaves: DOS sets its text
   mode and takes Ctrl+Break and the critical-error handler; Unix starts
   curses and ends it. */
void text_sys_open(void);
#ifdef TEXT_SYS_HEAP_REPORT
/* What a machine whose memory is tight has left for the document: free
   bytes in all, and the largest one block (the most one mem_alloc can
   be given). For the CI marker; DOS only (M31). */
void text_sys_heap(u32 *free_bytes, u32 *largest);
#endif
void text_sys_close(void);

/* The sentence for a device error the machine kept while an action ran
   (DOS's "Drive A: is not ready."), written into buf (64 bytes), or
   NULL if there was none. */
const char *text_sys_error(char *buf);

/* Whether a printout can go now (app_ctx.h printer_ready). */
wp_bool text_sys_printer_ready(void);

/* The program's own files: DOS keeps them at the root of C:, Unix in
   the user's home. */
typedef enum {
    TEXT_SYS_CONFIG,      /* the settings (RETROWP.CFG) */
    TEXT_SYS_RECOVERY,    /* what autosave writes (recovery.h) */
    TEXT_SYS_SPELL_DICT,  /* the spelling dictionary when none is set */
    TEXT_SYS_CI_TRIGGER,  /* present: the gates are running the program */
    TEXT_SYS_CI_ALIVE     /* the gates' marker, rewritten after each event */
} text_sys_file;
const char *text_sys_path(text_sys_file which);

/* An inserted picture's pixel cache, the n-th of the session (0-999),
   into out (WP_APP_PATH_MAX bytes). */
void text_sys_image_cache_path(char *out, u32 n);

#endif /* WP_TEXT_SYS_H */
