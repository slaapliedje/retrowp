/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "tcell_ql.h"
#include "app_ctx.h"
#include "text_sys.h"

/* What the QL gives the text-mode shell (text_sys.h): the screen and
   keys through retroplat's backends/ql, and the program's own files in
   the data directory (DATA_USE), by name with no device. */

void text_sys_open(void)
{
    if (!tcell_ql_open()) {
        tcell_ql_close();
        exit(1);
    }
}

void text_sys_close(void)
{
    tcell_ql_close();
}

/* QDOS answers a device's trouble as an ordinary error from the call. */
const char *text_sys_error(char *buf)
{
    WP_UNUSED(buf);
    return NULL;
}

/* A QL cannot ask a serial printer whether it is there: with the
   handshake lines (ser1h) the output waits for it. */
wp_bool text_sys_printer_ready(void)
{
    return WP_TRUE;
}

const char *text_sys_path(text_sys_file which)
{
    static const char *const names[5] = {
        "retrowp_cfg", "retrowp_rec", "wpspell_dic", "retrowp_ci", "retrowp_alv"
    };

    if ((int)which < 0 || (int)which >= 5) return "";
    return names[which];
}

void text_sys_image_cache_path(char *out, u32 n)
{
    sprintf(out, "wpimg%03u_tmp", (unsigned)(n % 1000u));
}
