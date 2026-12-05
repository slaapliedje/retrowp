/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "tcell_unix.h"
#include "app_ctx.h"
#include "text_sys.h"

/* What Unix gives the text-mode shell (text_sys.h): curses, through the
   backend's cells, and the program's own files in the user's home --
   or in RETROWP_HOME, which the gates set, each file then without the
   leading dot. */

void text_sys_open(void)
{
    if (!tcell_unix_open()) {
        tcell_unix_close();
        fputs("retrowp: not enough memory for the screen\n", stderr);
        exit(1);
    }
}

void text_sys_close(void)
{
    tcell_unix_close();
}

/* Unix answers a device's trouble as an ordinary error from the call. */
const char *text_sys_error(char *buf)
{
    WP_UNUSED(buf);
    return NULL;
}

FILE *popen(const char *command, const char *mode);
int pclose(FILE *stream);

/* Whether the spooler has somewhere to send a printout: LPDEST or
   PRINTER naming one, or a default destination. lp with none says so
   across the screen and prints nothing, and lpstat answers 0 either
   way, so its words are read: "system default destination: NAME". */
wp_bool text_sys_printer_ready(void)
{
    const char *e = getenv("LPDEST");
    char line[160];
    wp_bool ready = WP_FALSE;
    FILE *p;

    if (e == NULL || e[0] == '\0') e = getenv("PRINTER");
    if (e != NULL && e[0] != '\0') return WP_TRUE;
    p = popen("lpstat -d 2>/dev/null", "r");
    if (p == NULL) return WP_FALSE;
    while (fgets(line, (int)sizeof(line), p) != NULL) {
        if (strstr(line, "destination:") != NULL) ready = WP_TRUE;
    }
    (void)pclose(p);
    return ready;
}

static void in_home(const char *name, char *out, size_t cap)
{
    const char *dir = getenv("RETROWP_HOME");
    wp_bool dot = WP_FALSE;

    if (dir == NULL || dir[0] == '\0') {
        dir = getenv("HOME");
        dot = WP_TRUE;
        if (dir == NULL || dir[0] == '\0') dir = ".";
    }
    if (strlen(dir) + strlen(name) + 3 > cap) { out[0] = '\0'; return; }
    strcpy(out, dir);
    strcat(out, dot ? "/." : "/");
    strcat(out, name);
}

const char *text_sys_path(text_sys_file which)
{
    static char path[5][WP_APP_PATH_MAX];
    static const char *const names[5] = {
        "retrowp.cfg", "retrowp.rec", "wpspell.dic", "retrowp.ci", "retrowp.alv"
    };

    if ((int)which < 0 || (int)which >= 5) return "";
    if (path[which][0] == '\0') in_home(names[which], path[which], sizeof(path[which]));
    return path[which];
}

void text_sys_image_cache_path(char *out, u32 n)
{
    char name[16];

    sprintf(name, "wpimg%03u.tmp", (unsigned)(n % 1000u));
    in_home(name, out, WP_APP_PATH_MAX);
}
