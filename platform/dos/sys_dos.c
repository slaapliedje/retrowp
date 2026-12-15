/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <i86.h>
#include <dos.h>
#include <stdlib.h>   /* _osmajor, _osminor */
#include <string.h>
#include "platform.h"
#include "metrics_dos_internal.h"
#include "text_sys.h"

/* What DOS keeps for itself under the text-mode shell (text_sys.h):
   the video mode, Ctrl+Break and the critical-error handler, the
   printer port, and where the program's files go. Moved here from the
   DOS shell (platform/dos/app_shell.c until M28), whose comments these
   are. */

static void set_text_mode(void)
{
    union REGS regs;

    regs.h.ah = 0x00;
    regs.h.al = 0x03;  /* 80x25, 16-color text */
    int86(0x10, &regs, &regs);
}

/* BIOS INT 17h AH=02h, LPT1's status: ready when not busy (bit 7) and
   selected (bit 4), with no paper-out (5), I/O error (3) or time-out
   (0). Without asking, DOS's own "Not ready writing device PRN, Abort,
   Retry, Fail?" would come up over the screen for a printout to a port
   with no printer on it. A MODE redirection of LPT1 answers this for
   the port it redirects to. */
wp_bool text_sys_printer_ready(void)
{
    union REGS regs;

    regs.h.ah = 0x02;
    regs.x.dx = 0;
    int86(0x17, &regs, &regs);
    return (wp_bool)((regs.h.ah & 0x90) == 0x90 && (regs.h.ah & 0x29) == 0);
}

/* DOS's BREAK setting (INT 21h AX=3300h/3301h), off while RetroWP runs
   and put back as the writer had it: with it on, DOS treats a Ctrl+C --
   RetroWP's Copy -- typed during any DOS call as "terminate the program",
   and the document goes with it. */
static u8 g_dos_break_was = 0xFF;

static void dos_break_off(void)
{
    union REGS regs;

    regs.x.ax = 0x3300;
    int86(0x21, &regs, &regs);
    g_dos_break_was = regs.h.dl;
    regs.x.ax = 0x3301;
    regs.h.dl = 0;
    int86(0x21, &regs, &regs);
}

static void dos_break_restore(void)
{
    union REGS regs;

    if (g_dos_break_was == 0xFF) return;
    regs.x.ax = 0x3301;
    regs.h.dl = g_dos_break_was;
    int86(0x21, &regs, &regs);
}

/* M20 T20.5: DOS's own critical-error handler (INT 24h) asks "Abort,
   Retry, Fail?" across the editor's screen, and Abort ends the program
   with the document unsaved -- the answer a user with no floppy in A:
   is most likely to give. RetroWP's handler answers Fail instead, so the
   DOS call in progress fails, the file layer sees an ordinary error and
   the document stays open; what went wrong is kept for the main loop to
   say once the action has unwound. Fail exists from DOS 3.1; before
   that the only answer that keeps the program is Ignore, and the
   message is all the warning there is that the operation went wrong.

   Only DOS functions 01h-0Ch and 59h may be called from inside the
   handler, so it records and returns, nothing more. DOS puts INT 23h
   and 24h back from the PSP when the program ends.

   INT 23h (Ctrl-C/Ctrl-Break) is answered with an IRET, which tells DOS
   to carry on: BREAK OFF (dos_break_off) only narrows the checks, and a
   Ctrl-C seen during console I/O would otherwise end the program too. */
static volatile unsigned g_dos_crit_deverr;
static volatile unsigned g_dos_crit_errcode;
static volatile wp_bool g_dos_crit_pending = WP_FALSE;

static int __far dos_crit_handler(unsigned deverr, unsigned errcode, unsigned __far *devhdr)
{
    WP_UNUSED(devhdr);
    g_dos_crit_deverr = deverr;
    g_dos_crit_errcode = errcode;
    g_dos_crit_pending = WP_TRUE;
    if (_osmajor > 3 || (_osmajor == 3 && _osminor >= 10)) return _HARDERR_FAIL;
    return _HARDERR_IGNORE;
}

static void __interrupt __far dos_ctrl_c_handler(void)
{
}

static void dos_crit_install(void)
{
    _harderr(dos_crit_handler);
    _dos_setvect(0x23, dos_ctrl_c_handler);
}

/* The sentence for the last critical error, or NULL if none. */
const char *text_sys_error(char *buf)
{
    static const char *const why[] = {
        "is write-protected", "is not known to DOS", "is not ready",
        "did not understand a command", "had a data error (CRC)",
        "had a bad request", "could not find the track",
        "has an unknown disk type", "could not find the sector",
        "is out of paper", "could not be written", "could not be read",
        "failed"
    };
    unsigned code;

    if (!g_dos_crit_pending) return NULL;
    g_dos_crit_pending = WP_FALSE;
    code = g_dos_crit_errcode & 0xFFu;
    if (code >= sizeof(why) / sizeof(why[0])) code = sizeof(why) / sizeof(why[0]) - 1;
    if ((g_dos_crit_deverr & 0x8000u) == 0) {
        strcpy(buf, "Drive A: ");
        buf[6] = (char)('A' + (g_dos_crit_deverr & 0xFFu));
    } else {
        strcpy(buf, "The device ");
    }
    strcat(buf, why[code]);
    strcat(buf, ".");
    return buf;
}

void text_sys_open(void)
{
    set_text_mode();
    dos_break_off();
    dos_crit_install();
}

void text_sys_close(void)
{
    dos_codepage_reset();      /* DOS gets its own font back */
    dos_break_restore();
}

/* The settings and the recovery file at the root of C:, beside each
   other: what autosave writes, and what the next start offers after a
   crash or a power cut. */
const char *text_sys_path(text_sys_file which)
{
    switch (which) {
    case TEXT_SYS_CONFIG:     return "C:\\RETROWP.CFG";
    case TEXT_SYS_RECOVERY:   return "C:\\RETROWP.REC";
    case TEXT_SYS_SPELL_DICT: return "C:\\WPSPELL.DIC";
    case TEXT_SYS_CI_TRIGGER: return "C:\\RETROWP.CI";
    case TEXT_SYS_CI_ALIVE:   return "C:\\RETROWP.ALV";
    default:                  return "";
    }
}

/* "C:\WPIMG###.TMP" -- 8.3-safe, counter-suffixed so a second Insert
   Image in one session can't silently overwrite the first image's
   still-referenced pixel cache file underneath it. Wraps at 1000, a
   real, accepted session-scope limit. */
void text_sys_image_cache_path(char *out, u32 n)
{
    memcpy(out, "C:\\WPIMG", 8);
    out[8] = (char)('0' + (n / 100u) % 10u);
    out[9] = (char)('0' + (n / 10u) % 10u);
    out[10] = (char)('0' + n % 10u);
    memcpy(out + 11, ".TMP", 5); /* includes NUL */
}

/* The free memory a document could still have (M31), found the way a
   document would find it: the largest block malloc will give, taken,
   and again, until nothing of 16 bytes is left; then all given back. The
   heap's own free entries and what DOS has not yet given it are both
   counted, as only malloc knows how they combine. (_fheapwalk answers
   _HEAPBADBEGIN at once under this build, so the heap is not walked.) */
static u32 largest_malloc(void)
{
    u32 lo = 0, hi = 65520uL;   /* mem_dos.c's DOS_ALLOC_MAX */
    void *p;

    while (hi - lo > 16) {
        u32 mid = lo + (hi - lo) / 2;
        p = malloc((size_t)mid);
        if (p != NULL) { free(p); lo = mid; } else hi = mid;
    }
    return lo;
}

void text_sys_heap(u32 *free_bytes, u32 *largest)
{
    void *head = NULL;
    u32 total = 0, first = 0, n;

    for (;;) {
        void *p;
        n = largest_malloc();
        if (n < sizeof(void *) + 16) break;
        p = malloc((size_t)n);
        if (p == NULL) break;
        if (first == 0) first = n;
        total += n;
        *(void **)p = head;
        head = p;
    }
    while (head != NULL) {
        void *next = *(void **)head;
        free(head);
        head = next;
    }
    *free_bytes = total;
    *largest = first;
}
