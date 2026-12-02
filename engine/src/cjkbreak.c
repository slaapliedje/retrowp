/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "cjkbreak.h"
#include "utf8.h"

/* Closing brackets, stops and commas, small kana, the prolonged-sound
   and iteration marks; and their ASCII forms, which a Japanese text puts
   after a Kanji as readily. Sorted, for the search. */
static const u16 k_no_start[] = {
    0x0021, 0x0025, 0x0029, 0x002C, 0x002E, 0x003A, 0x003B, 0x003F,
    0x005D, 0x007D, 0x00BB, 0x2010, 0x2013, 0x2019, 0x201D, 0x203C,
    0x2047, 0x2048, 0x2049, 0x3001, 0x3002, 0x3005, 0x3009, 0x300B,
    0x300D, 0x300F, 0x3011, 0x3015, 0x3017, 0x3019, 0x301C, 0x301F,
    0x303B, 0x3041, 0x3043, 0x3045, 0x3047, 0x3049, 0x3063, 0x3083,
    0x3085, 0x3087, 0x308E, 0x3095, 0x3096, 0x309D, 0x309E, 0x30A0,
    0x30A1, 0x30A3, 0x30A5, 0x30A7, 0x30A9, 0x30C3, 0x30E3, 0x30E5,
    0x30E7, 0x30EE, 0x30F5, 0x30F6, 0x30FB, 0x30FC, 0x30FD, 0x30FE,
    0xFF01, 0xFF05, 0xFF09, 0xFF0C, 0xFF0E, 0xFF1A, 0xFF1B, 0xFF1F,
    0xFF3D, 0xFF5D, 0xFF60, 0xFF61, 0xFF63, 0xFF64
};

/* Opening brackets and quotes. */
static const u16 k_no_end[] = {
    0x0028, 0x005B, 0x007B, 0x00AB, 0x2018, 0x201C, 0x3008, 0x300A,
    0x300C, 0x300E, 0x3010, 0x3014, 0x3016, 0x3018, 0x301D, 0xFF08,
    0xFF3B, 0xFF5B, 0xFF5F, 0xFF62
};

static wp_bool in(const u16 *set, u32 n, u32 cp)
{
    u32 lo = 0, hi = n;

    if (cp > 0xFFFF) return WP_FALSE;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (set[mid] == cp) return WP_TRUE;
        if (set[mid] < cp) lo = mid + 1; else hi = mid;
    }
    return WP_FALSE;
}

wp_bool wp_cjk_no_start(u32 cp)
{
    /* Small Katakana for Ainu, U+31F0-31FF, too. */
    if (cp >= 0x31F0 && cp <= 0x31FF) return WP_TRUE;
    return in(k_no_start, (u32)(sizeof(k_no_start) / sizeof(k_no_start[0])), cp);
}

wp_bool wp_cjk_no_end(u32 cp)
{
    return in(k_no_end, (u32)(sizeof(k_no_end) / sizeof(k_no_end[0])), cp);
}

wp_bool wp_cjk_break_between(u32 a, u32 b)
{
    if (!utf8_east_asian_wide(a) && !utf8_east_asian_wide(b)) return WP_FALSE;
    /* The ideographic space is a space: the line breaks after it, as at
       any blank, never before. */
    if (b == 0x3000) return WP_FALSE;
    return (wp_bool)(!wp_cjk_no_start(b) && !wp_cjk_no_end(a));
}
