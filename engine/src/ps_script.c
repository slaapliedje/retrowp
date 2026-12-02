/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "ps_script.h"
#include "glyphrun.h"
#include "utf8.h"

/* The characters taken: the Cyrillic block and its supplement, and the
   numero sign, which Cyrillic text uses and no standard face has. Greek is
   ps_greek.h's (Symbol), so its glyphs are used here only where a
   Cyrillic letter shares one (Г is Gamma, П Pi, Ф Phi, к kappa). */
static wp_bool in_range(u32 cp)
{
    return (wp_bool)((cp >= 0x0400 && cp <= 0x052F) || cp == 0x2116);   /* and № */
}

wp_bool wp_ps_script(u32 cp, u8 *code, u8 *over, u32 *latin)
{
    const rp_gk_char *e;

    if (!in_range(cp)) return WP_FALSE;
    e = rp_gk_find(cp);
    if (e == NULL) return WP_FALSE;
    *code = e->glyph;          /* a glyph number plus one: /WPCyr's byte */
    *over = e->over;
    *latin = e->glyph == 0 ? e->base : 0;
    return WP_TRUE;
}

wp_bool wp_ps_script_in(const u8 *utf8, u32 len)
{
    u32 pos = 0;
    u8 code, over;
    u32 latin;

    while (pos < len) {
        u32 cp = '?';
        u32 n = utf8_decode(utf8 + pos, len - pos, &cp);
        if (n == 0) n = 1;
        else if (wp_ps_script(cp, &code, &over, &latin)) return WP_TRUE;
        pos += n;
    }
    return WP_FALSE;
}

static void put_s(wp_ps_put_fn put, void *user, const char *s)
{
    u32 n = 0;
    while (s[n] != '\0') n++;
    put(user, s, n);
}

static void put_u(wp_ps_put_fn put, void *user, u32 v)
{
    char b[12];
    u32 n = 0, i;
    char t;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v > 0 && n < sizeof(b));
    for (i = 0; i < n / 2; i++) { t = b[i]; b[i] = b[n - 1 - i]; b[n - 1 - i] = t; }
    put(user, b, n);
}

/* Glyph gi's blank columns on the left, and its inked width (0 when it
   has no ink). */
static void ink_of(u8 gi, u32 *left, u32 *width)
{
    u8 all = 0;
    u32 r, l = 0, rt = 0;

    for (r = 0; r < 16; r++) all |= rp_gk_rows16[gi][r];
    if (all == 0) { *left = 0; *width = 0; return; }
    while (!(all & (0x80u >> l))) l++;
    rt = 7;
    while (!(all & (0x80u >> rt))) rt--;
    *left = l;
    *width = rt - l + 1;
}

void wp_ps_script_font(wp_ps_put_fn put, void *user)
{
    static const char hex[] = "0123456789ABCDEF";
    u8 used[256];
    u32 i, gi;

    for (i = 0; i < 256; i++) used[i] = 0;
    for (i = 0; i < rp_gk_char_count; i++) {
        const rp_gk_char *e = &rp_gk_chars[i];
        if (!in_range(e->cp)) continue;
        if (e->glyph != 0) used[e->glyph] = 1;
        if (e->over != 0) used[e->over] = 1;
        if (e->pre != 0) used[e->pre] = 1;
    }
    /* code -> /gN in Encoding; CP: /gN [advance {<rows>}]. BuildChar:
       the glyph's advance, its box (2 pixels below the baseline to 14
       above), and its rows as an imagemask, row 0 at the top. */
    put_s(put, user, "/WPCyr 8 dict dup begin /FontType 3 def /FontMatrix [0.06 0 0 0.06 0 0] def\n"
                     "/FontBBox [0 -2 8 14] def /Encoding 256 array def"
                     " 0 1 255 { Encoding exch /.notdef put } for\n");
    for (i = 1; i < 256; i++) {
        if (!used[i]) continue;
        put_s(put, user, "Encoding ");
        put_u(put, user, i);
        put_s(put, user, " /g");
        put_u(put, user, i);
        put_s(put, user, " put\n");
    }
    put_s(put, user, "/CP 128 dict def CP begin /.notdef [8 {<>}] def\n");
    for (i = 1; i < 256; i++) {
        u32 left, width, adv, r;
        char row[2];
        if (!used[i]) continue;
        gi = i - 1;
        ink_of((u8)gi, &left, &width);
        if (rp_gk_advance[gi] == 0 || width == 0) { left = 0; adv = 8; }   /* an accent: its cell */
        else adv = width + 1;
        put_s(put, user, "/g");
        put_u(put, user, i);
        put_s(put, user, " [");
        put_u(put, user, adv);
        put_s(put, user, " {<");
        for (r = 0; r < 16; r++) {
            u8 b = (u8)(rp_gk_rows16[gi][r] << left);
            row[0] = hex[b >> 4];
            row[1] = hex[b & 15u];
            put(user, row, 2);
        }
        put_s(put, user, ">}] def\n");
    }
    put_s(put, user, "end /BuildChar { exch begin Encoding exch get CP exch get aload pop exch"
                     " 0 0 -2 8 14 setcachedevice 8 16 true [1 0 0 -1 0 14] 5 -1 roll imagemask end }"
                     " bind def end definefont pop /WPCyrO /WPCyr RO\n");
}
