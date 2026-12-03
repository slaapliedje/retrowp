/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "ps_wide.h"
#include "platform.h"
#include "utf8.h"
#include "wideglyph.h"

static const char k_hex[] = "0123456789ABCDEF";

wp_bool wp_ps_wide_in(const u8 *utf8, u32 len)
{
    u32 pos = 0;

    while (pos < len) {
        u32 cp, n = utf8_decode(utf8 + pos, len - pos, &cp);
        if (n == 0) { pos++; continue; }
        if (utf8_east_asian_wide(cp)) return WP_TRUE;
        pos += n;
    }
    return WP_FALSE;
}

void wp_ps_wide_init(wp_ps_wide *w)
{
    w->done = NULL;
    w->prolog = WP_FALSE;
}

void wp_ps_wide_free(wp_ps_wide *w)
{
    if (w->done != NULL) mem_free(w->done);
    wp_ps_wide_init(w);
}

void wp_ps_wide_font(u32 cp, wp_bool oblique, char *out)
{
    u32 page = cp > 0xFFFFu ? 0u : cp >> 8;   /* page 0 holds none: its boxes */
    u32 n = 0;

    memcpy(out, "/WPJ", 4);
    n = 4;
    out[n++] = k_hex[page >> 4];
    out[n++] = k_hex[page & 15u];
    if (oblique) out[n++] = 'O';
    out[n++] = ' ';
    out[n] = '\0';
}

static void put_s(wp_ps_put_fn put, void *user, const char *s)
{
    put(user, s, (u32)strlen(s));
}

void wp_ps_wide_need(wp_ps_wide *w, const u8 *utf8, u32 len, wp_ps_put_fn put, void *user)
{
    u32 pos = 0;

    if (!wp_ps_wide_in(utf8, len)) return;
    if (!w->prolog) {
        w->prolog = WP_TRUE;
        w->done = (u8 *)mem_alloc(8192);
        if (w->done != NULL) memset(w->done, 0, 8192);
        /* /Font JN: makes it and its oblique unless they are there. code
           <rows> /Font JC: gives it a glyph. CP is the font's own array,
           shared by the oblique, so a later glyph reaches both. */
        put_s(put, user,
            "/JB { exch /CP get exch get dup null eq\n"
            " { pop 16 0 0 -2 16 14 setcachedevice 1 setlinewidth 2.5 0.5 moveto 11 0 rlineto 0 11 rlineto"
            " -11 0 rlineto closepath stroke }\n"
            " { 16 0 0 -2 16 14 setcachedevice 1 array astore cvx 16 16 true [1 0 0 -1 0 14] 5 -1 roll imagemask }"
            " ifelse } bind def\n");
        put_s(put, user,
            "/JN { dup FontDirectory exch known { pop } { 8 dict begin /FontType 3 def"
            " /FontMatrix [0.0625 0 0 0.0625 0 0] def /FontBBox [0 -2 16 14] def\n"
            " /Encoding 256 array def 0 1 255 { Encoding exch /.notdef put } for"
            " /CP 256 array def /BuildChar { JB } def dup currentdict end definefont pop\n");
        put_s(put, user,
            " dup dup length 1 add string dup 0 4 -1 roll dup length string cvs putinterval"
            " dup dup length 1 sub (O) putinterval cvn exch RO } ifelse } bind def\n"
            "/JC { findfont /CP get 3 1 roll put } bind def\n");
    }
    while (pos < len) {
        u32 cp, n = utf8_decode(utf8 + pos, len - pos, &cp);
        char font[12];

        if (n == 0) { pos++; continue; }
        pos += n;
        if (!utf8_east_asian_wide(cp)) continue;
        if (cp > 0xFFFFu) cp = 0;                       /* a box, of page 0's font */
        if (w->done != NULL) {
            if (w->done[cp >> 3] & (0x80u >> (cp & 7u))) continue;
            w->done[cp >> 3] |= (u8)(0x80u >> (cp & 7u));
        }
        wp_ps_wide_font(cp, WP_FALSE, font);
        put_s(put, user, font);
        put_s(put, user, "JN ");
        if (cp != 0) {
            const u16 *rows = rp_wide_rows(cp);
            if (rows != NULL) {
                char c[3 + 5];
                u32 r;
                c[0] = '1'; c[1] = '6'; c[2] = '#';
                c[3] = k_hex[(cp >> 4) & 15u]; c[4] = k_hex[cp & 15u]; c[5] = ' '; c[6] = '<'; c[7] = '\0';
                put_s(put, user, c);
                for (r = 0; r < 16; r++) {
                    char h[4];
                    h[0] = k_hex[rows[r] >> 12]; h[1] = k_hex[(rows[r] >> 8) & 15u];
                    h[2] = k_hex[(rows[r] >> 4) & 15u]; h[3] = k_hex[rows[r] & 15u];
                    put(user, h, 4);
                }
                put_s(put, user, "> ");
                put_s(put, user, font);
                put_s(put, user, "JC");
            }
        }
        put_s(put, user, "\n");
    }
}
