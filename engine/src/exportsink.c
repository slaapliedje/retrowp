/* SPDX-License-Identifier: GPL-2.0-or-later */
/* exportsink.h's staging buffer. */
#include "exportsink.h"

#include <string.h>

#define WP_SINK_CHUNK 512u

static u8 g_chunk[WP_SINK_CHUNK];
static u32 g_fill;
static wp_export_write_fn g_fn;
static void *g_user;
static wp_status g_st;

static void flush(void)
{
    if (g_fill > 0 && g_st == WP_OK) g_st = g_fn(g_user, g_chunk, g_fill);
    g_fill = 0;
}

void wp_sink_begin(wp_export_write_fn fn, void *user)
{
    g_fn = fn;
    g_user = user;
    g_fill = 0;
    g_st = (fn != NULL) ? WP_OK : WP_ERR;
}

void wp_sink_put(const u8 *bytes, u32 n)
{
    while (n > 0 && g_st == WP_OK) {
        u32 room = WP_SINK_CHUNK - g_fill;
        u32 k = (n < room) ? n : room;

        memcpy(g_chunk + g_fill, bytes, k);
        g_fill += k;
        bytes += k;
        n -= k;
        if (g_fill == WP_SINK_CHUNK) flush();
    }
}

wp_status wp_sink_end(void)
{
    flush();
    g_fn = NULL;
    g_user = NULL;
    return g_st;
}
