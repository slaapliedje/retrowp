/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "platform.h"
#include "kanadict.h"

#define KD_PATH_MAX 160

static char g_path[KD_PATH_MAX];
static wp_bool g_failed = WP_FALSE;
static u8 *g_index = NULL;        /* the blocks' first readings, length-prefixed */
static u32 g_index_len = 0;
static u32 g_blocks = 0;
static u32 g_block_size = 0;
static u32 g_data_at = 0;         /* the file offset of block 0 */

static u32 be16(const u8 *p) { return ((u32)p[0] << 8) | p[1]; }
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

void wp_kanadict_release(void)
{
    if (g_index != NULL) mem_free(g_index);
    g_index = NULL;
    g_index_len = 0;
    g_blocks = 0;
}

void wp_kanadict_set_file(const char *native_path)
{
    u32 n = native_path != NULL ? (u32)strlen(native_path) : 0;

    wp_kanadict_release();
    g_failed = WP_FALSE;
    if (n >= KD_PATH_MAX) n = 0;
    memcpy(g_path, native_path != NULL ? native_path : "", n);
    g_path[n] = '\0';
}

static wp_bool read_exact(plat_file *f, u8 *buf, u32 n)
{
    u32 got = 0;
    return (wp_bool)(plat_file_read(f, buf, n, &got) == WP_OK && got == n);
}

/* Reads the index once; WP_FALSE (and no retry until set again) when
   there is no dictionary or it is not one. */
static wp_bool load_index(plat_file *f)
{
    u8 head[16];

    if (g_index != NULL) return WP_TRUE;
    if (!read_exact(f, head, 16) || memcmp(head, "RWKD", 4) != 0 || be16(head + 4) != 1) return WP_FALSE;
    g_block_size = be16(head + 6);
    g_blocks = be32(head + 8);
    g_index_len = be32(head + 12);
    g_data_at = 16 + g_index_len;
    if (g_block_size == 0 || g_blocks == 0 || g_index_len == 0 || g_index_len > 0x10000UL) return WP_FALSE;
    g_index = (u8 *)mem_alloc(g_index_len);
    if (g_index == NULL) return WP_FALSE;
    if (!read_exact(f, g_index, g_index_len)) { wp_kanadict_release(); return WP_FALSE; }
    return WP_TRUE;
}

/* Byte order of a and b (lengths al, bl), as the tool sorted them. */
static int compare(const u8 *a, u32 al, const u8 *b, u32 bl)
{
    u32 i, n = al < bl ? al : bl;

    for (i = 0; i < n; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return al < bl ? -1 : (al > bl ? 1 : 0);
}

/* The last block whose first reading is not after reading, or -1. */
static i32 find_block(const u8 *reading, u32 len)
{
    u32 at = 0, b;
    i32 found = -1;

    for (b = 0; b < g_blocks && at < g_index_len; b++) {
        u32 kl = g_index[at];
        if (at + 1 + kl > g_index_len) break;
        if (compare(g_index + at + 1, kl, reading, len) > 0) break;
        found = (i32)b;
        at += 1 + kl;
    }
    return found;
}

wp_bool wp_kanadict_lookup(const u8 *reading, u32 len, char *out, u32 cap)
{
    plat_file *f = NULL;
    u8 *block = NULL;
    i32 b;
    u32 pos = 0;
    wp_bool hit = WP_FALSE;

    if (cap > 0) out[0] = '\0';
    if (len == 0 || cap < 3 || g_failed || g_path[0] == '\0') return WP_FALSE;
    if (plat_file_open(g_path, PLAT_FILE_READ, &f) != WP_OK) { g_failed = WP_TRUE; return WP_FALSE; }
    if (!load_index(f)) { g_failed = WP_TRUE; plat_file_close(f); return WP_FALSE; }
    b = find_block(reading, len);
    if (b >= 0) block = (u8 *)mem_alloc(g_block_size);
    if (block != NULL &&
        plat_file_seek(f, (i32)(g_data_at + (u32)b * g_block_size), PLAT_SEEK_SET) == WP_OK &&
        read_exact(f, block, g_block_size)) {
        while (pos < g_block_size && block[pos] != '\0') {
            u32 start = pos, sp, end;
            while (pos < g_block_size && block[pos] != '\n' && block[pos] != '\0') pos++;
            end = pos;
            if (pos < g_block_size && block[pos] == '\n') pos++;
            for (sp = start; sp < end && block[sp] != ' '; sp++) {}
            if (sp < end && compare(block + start, sp - start, reading, len) == 0) {
                /* "/c1/c2/..." from after the space; whole candidates only. */
                u32 i, n = 0, last = 0;
                for (i = sp + 1; i < end && n + 1 < cap; i++) {
                    out[n++] = (char)block[i];
                    if (block[i] == '/') last = n;
                }
                out[last] = '\0';
                hit = (wp_bool)(last > 1);
                break;
            }
        }
    }
    if (block != NULL) mem_free(block);
    plat_file_close(f);
    return hit;
}
