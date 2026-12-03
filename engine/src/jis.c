/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "jis.h"
#include "platform.h"
#include "utf8.h"

#define JIS_PATH_MAX 160
#define JIS_BYTES (94u * 94u * 2u)

static char g_path[JIS_PATH_MAX];
static u8 *g_table = NULL;

void wp_jis_set_file(const char *native_path)
{
    u32 n = native_path != NULL ? (u32)strlen(native_path) : 0;

    wp_jis_close();
    if (n >= JIS_PATH_MAX) n = 0;
    memcpy(g_path, native_path != NULL ? native_path : "", n);
    g_path[n] = '\0';
}

wp_bool wp_jis_open(void)
{
    plat_file *f = NULL;
    u8 head[8];
    u32 got = 0;
    wp_bool ok = WP_FALSE;

    if (g_table != NULL) return WP_TRUE;
    if (g_path[0] == '\0' || plat_file_open(g_path, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    if (plat_file_read(f, head, 8, &got) == WP_OK && got == 8 && memcmp(head, "RWJT\0\1\0\136", 8) == 0) {
        g_table = (u8 *)mem_alloc(JIS_BYTES);
        if (g_table != NULL) ok = (wp_bool)(plat_file_read(f, g_table, JIS_BYTES, &got) == WP_OK && got == JIS_BYTES);
    }
    plat_file_close(f);
    if (!ok) wp_jis_close();
    return ok;
}

void wp_jis_close(void)
{
    if (g_table != NULL) mem_free(g_table);
    g_table = NULL;
}

/* Row and cell, each 1 to 94. */
static u32 jis_cp(u32 row, u32 cell)
{
    const u8 *p;

    if (g_table == NULL || row < 1 || row > 94 || cell < 1 || cell > 94) return 0;
    p = g_table + ((row - 1u) * 94u + cell - 1u) * 2u;
    return ((u32)p[0] << 8) | p[1];
}

wp_bool wp_jis_sjis_lead(u8 b)
{
    return (wp_bool)((b >= 0x81u && b <= 0x9Fu) || (b >= 0xE0u && b <= 0xFCu));
}

static wp_bool sjis_trail(u8 b)
{
    return (wp_bool)(b >= 0x40u && b <= 0xFCu && b != 0x7Fu);
}

u32 wp_jis_sjis(u8 lead, u8 trail)
{
    u32 row;

    if (!wp_jis_sjis_lead(lead) || !sjis_trail(trail)) return 0;
    row = (u32)(lead >= 0xE0u ? lead - 0xC1u : lead - 0x81u) * 2u + 1u;
    if (trail >= 0x9Fu) return jis_cp(row + 1u, trail - 0x9Eu);
    return jis_cp(row, trail - 0x3Fu - (trail >= 0x80u ? 1u : 0u));
}

u16 wp_jis_guess(const u8 *bytes, u32 len)
{
    u32 i, sj = 0, sj_kana = 0, sj_half = 0, eu = 0, eu_kana = 0, high = 0;
    wp_bool sj_ok = WP_TRUE, eu_ok = WP_TRUE;

    for (i = 0; i < len; i++) {
        if (bytes[i] >= 0x80u) high++;
        if (bytes[i] == 0x1Bu && i + 2 < len && bytes[i + 1] == '$'
            && (bytes[i + 2] == 'B' || bytes[i + 2] == '@') && high == 0) return (u16)WP_CP_2022JP;
    }
    if (high == 0) return 0;
    for (i = 0; i < len && sj_ok; i++) {
        u8 b = bytes[i];
        if (b < 0x80u) continue;
        if (b >= 0xA1u && b <= 0xDFu) { sj_half++; continue; }
        if (!wp_jis_sjis_lead(b) || i + 1 >= len || !sjis_trail(bytes[i + 1])) { sj_ok = WP_FALSE; break; }
        sj++;
        if ((b == 0x82u && bytes[i + 1] >= 0x9Fu && bytes[i + 1] <= 0xF1u)
            || (b == 0x83u && bytes[i + 1] <= 0x96u)) sj_kana++;
        i++;
    }
    for (i = 0; i < len && eu_ok; i++) {
        u8 b = bytes[i];
        if (b < 0x80u) continue;
        if (b == 0x8Fu && i + 2 < len && bytes[i + 1] >= 0xA1u && bytes[i + 2] >= 0xA1u) { eu++; i += 2; continue; }
        if (!(b >= 0xA1u && b <= 0xFEu) && b != 0x8Eu) { eu_ok = WP_FALSE; break; }
        if (i + 1 >= len || bytes[i + 1] < 0xA1u || bytes[i + 1] == 0xFFu) { eu_ok = WP_FALSE; break; }
        eu++;
        if (b == 0xA4u || b == 0xA5u) eu_kana++;
        i++;
    }
    /* Japanese is a good part kana; another script's bytes that happen to
       pair up are not. EUC's bytes are Shift-JIS's halfwidth kana too, so
       a file in both shapes is EUC when its pairs read as kana. */
    if (eu_ok && eu_kana >= 2 && eu_kana * 8u >= eu) return (u16)WP_CP_EUCJP;
    if (sj_ok && sj_kana >= 2 && sj_kana * 8u >= sj && sj * 2u >= sj_half) return (u16)WP_CP_SJIS;
    return 0;
}

u32 wp_jis_to_utf8(u16 set, const u8 *bytes, u32 len, u8 *out)
{
    u32 i = 0, n = 0;
    u8 mode = 'B';                 /* ISO-2022-JP: ASCII, '$' JIS, 'I' kana */

    while (i < len) {
        u8 b = bytes[i];
        u32 cp = b, used = 1, k;

        if (set == WP_CP_2022JP) {
            if (b == 0x1Bu && i + 2 < len && bytes[i + 1] == '$') { mode = '$'; i += 3; continue; }
            if (b == 0x1Bu && i + 2 < len && bytes[i + 1] == '(') {
                mode = bytes[i + 2] == 'I' ? 'I' : 'B';
                i += 3;
                continue;
            }
            if (b == '\n' || b == '\r') { cp = b; if (mode == '$') mode = 'B'; }
            else if (mode == '$' && i + 1 < len) { cp = jis_cp(b - 0x20u, bytes[i + 1] - 0x20u); used = 2; }
            else if (mode == 'I' && b >= 0x21u && b <= 0x5Fu) cp = 0xFF40u + b;
        } else if (b >= 0x80u) {
            cp = 0;
            if (set == WP_CP_SJIS) {
                if (b >= 0xA1u && b <= 0xDFu) cp = 0xFEC0u + b;
                else if (wp_jis_sjis_lead(b) && i + 1 < len) { cp = wp_jis_sjis(b, bytes[i + 1]); used = 2; }
            } else {
                if (b == 0x8Eu && i + 1 < len) { cp = 0xFEC0u + bytes[i + 1]; used = 2; }
                else if (b == 0x8Fu && i + 2 < len) used = 3;        /* JIS X 0212: not in the table */
                else if (i + 1 < len) { cp = jis_cp(b - 0xA0u, bytes[i + 1] - 0xA0u); used = 2; }
            }
        }
        k = cp != 0 ? utf8_encode(cp, out + n) : 0;
        if (k == 0) out[n++] = '?';
        else n += k;
        i += used;
    }
    return n;
}
