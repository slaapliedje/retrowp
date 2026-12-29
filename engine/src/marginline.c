/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A header's or footer's marks and the date's styles; see marginline.h. */
#include "marginline.h"

static u8 g_date_style = WP_DATES_DMY;

static u32 put_num(char *out, u32 n, u32 v, u32 width)
{
    char d[12];
    u32 k = 0;
    do { d[k++] = (char)('0' + v % 10u); v /= 10u; } while (v != 0 && k < sizeof(d));
    while (k < width) d[k++] = '0';
    while (k > 0) out[n++] = d[--k];
    return n;
}

u32 wp_date_text(const plat_datetime *t, u8 style, char *out, u32 cap)
{
    static const char *const months[] = {
        "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December"
    };
    u32 n = 0, m;

    if (cap < 24 || t->month < 1 || t->month > 12) { if (cap > 0) out[0] = '\0'; return 0; }
    if (style == WP_DATES_ISO) {
        n = put_num(out, n, t->year, 4);
        out[n++] = '-';
        n = put_num(out, n, t->month, 2);
        out[n++] = '-';
        n = put_num(out, n, t->day, 2);
    } else if (style == WP_DATES_DMYN || style == WP_DATES_MDYN) {
        n = put_num(out, n, style == WP_DATES_DMYN ? t->day : t->month, 2);
        out[n++] = '/';
        n = put_num(out, n, style == WP_DATES_DMYN ? t->month : t->day, 2);
        out[n++] = '/';
        n = put_num(out, n, t->year, 4);
    } else {
        if (style != WP_DATES_MDY) {
            n = put_num(out, n, t->day, 1);
            out[n++] = ' ';
        }
        for (m = 0; months[t->month - 1][m] != '\0'; m++) out[n++] = months[t->month - 1][m];
        out[n++] = ' ';
        if (style == WP_DATES_MDY) {
            n = put_num(out, n, t->day, 1);
            out[n++] = ',';
            out[n++] = ' ';
        }
        n = put_num(out, n, t->year, 4);
    }
    out[n] = '\0';
    return n;
}

void wp_margin_date_style(u8 style)
{
    g_date_style = style < WP_DATES_COUNT ? style : (u8)WP_DATES_DMY;
}

const char *wp_margin_date_picture(void)
{
    static const char *const pictures[WP_DATES_COUNT] = {
        "d MMMM yyyy", "MMMM d, yyyy", "dd/MM/yyyy", "MM/dd/yyyy", "yyyy-MM-dd"
    };
    return pictures[g_date_style];
}

u32 wp_margin_today(char *out, u32 cap)
{
    plat_datetime t;
    if (cap > 0) out[0] = '\0';
    if (plat_clock_now(&t) != WP_OK) return 0;
    return wp_date_text(&t, g_date_style, out, cap);
}

wp_bool wp_margin_date_at(const u8 *text, u32 len, u32 i)
{
    u8 c;
    if (i + 1u >= len || text[i] != '#' || text[i + 1u] != 'D') return WP_FALSE;
    if (i + 2u >= len) return WP_TRUE;
    c = text[i + 2u];
    return (wp_bool)!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80);
}

u32 wp_margin_parts(const u8 *text, u32 len)
{
    u32 i, parts = 1;
    for (i = 0; i < len && parts < WP_MARGIN_PARTS; i++) if (text[i] == '|') parts++;
    return parts;
}

u32 wp_margin_part(const u8 *text, u32 len, u32 *pos, wp_bool last, u32 page_no, u8 *out, u32 cap)
{
    char mark[24];
    u32 n = 0, k, m;

    while (*pos < len) {
        u8 c = text[*pos];
        if (c == '|' && !last) { (*pos)++; break; }
        if (c == '#') {
            if (wp_margin_date_at(text, len, *pos)) {
                m = wp_margin_today(mark, sizeof(mark));
                *pos += 2u;
            } else {
                m = put_num(mark, 0, page_no, 1);
                (*pos)++;
            }
            for (k = 0; k < m && n < cap; k++) out[n++] = (u8)mark[k];
            continue;
        }
        (*pos)++;
        if (n < cap) out[n++] = c;
    }
    return n;
}
