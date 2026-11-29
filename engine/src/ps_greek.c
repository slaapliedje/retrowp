/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "ps_greek.h"

/* Made from Python's unicodedata (each letter's canonical decomposition)
   and Adobe's Symbol encoding; sorted by code point. */
static const struct { u16 cp; u8 sym; u8 acc; } g_psgk[] = {
    { 0x0386, 0x41, 5 },   /* greek capital letter alpha with tonos */
    { 0x0388, 0x45, 5 },   /* greek capital letter epsilon with tonos */
    { 0x0389, 0x48, 5 },   /* greek capital letter eta with tonos */
    { 0x038A, 0x49, 5 },   /* greek capital letter iota with tonos */
    { 0x038C, 0x4F, 5 },   /* greek capital letter omicron with tonos */
    { 0x038E, 0x55, 5 },   /* greek capital letter upsilon with tonos */
    { 0x038F, 0x57, 5 },   /* greek capital letter omega with tonos */
    { 0x0390, 0x69, 3 },   /* greek small letter iota with dialytika and tonos */
    { 0x0391, 0x41, 0 },   /* greek capital letter alpha */
    { 0x0392, 0x42, 0 },   /* greek capital letter beta */
    { 0x0393, 0x47, 0 },   /* greek capital letter gamma */
    { 0x0394, 0x44, 0 },   /* greek capital letter delta */
    { 0x0395, 0x45, 0 },   /* greek capital letter epsilon */
    { 0x0396, 0x5A, 0 },   /* greek capital letter zeta */
    { 0x0397, 0x48, 0 },   /* greek capital letter eta */
    { 0x0398, 0x51, 0 },   /* greek capital letter theta */
    { 0x0399, 0x49, 0 },   /* greek capital letter iota */
    { 0x039A, 0x4B, 0 },   /* greek capital letter kappa */
    { 0x039B, 0x4C, 0 },   /* greek capital letter lamda */
    { 0x039C, 0x4D, 0 },   /* greek capital letter mu */
    { 0x039D, 0x4E, 0 },   /* greek capital letter nu */
    { 0x039E, 0x58, 0 },   /* greek capital letter xi */
    { 0x039F, 0x4F, 0 },   /* greek capital letter omicron */
    { 0x03A0, 0x50, 0 },   /* greek capital letter pi */
    { 0x03A1, 0x52, 0 },   /* greek capital letter rho */
    { 0x03A3, 0x53, 0 },   /* greek capital letter sigma */
    { 0x03A4, 0x54, 0 },   /* greek capital letter tau */
    { 0x03A5, 0x55, 0 },   /* greek capital letter upsilon */
    { 0x03A6, 0x46, 0 },   /* greek capital letter phi */
    { 0x03A7, 0x43, 0 },   /* greek capital letter chi */
    { 0x03A8, 0x59, 0 },   /* greek capital letter psi */
    { 0x03A9, 0x57, 0 },   /* greek capital letter omega */
    { 0x03AA, 0x49, 6 },   /* greek capital letter iota with dialytika */
    { 0x03AB, 0x55, 6 },   /* greek capital letter upsilon with dialytika */
    { 0x03AC, 0x61, 1 },   /* greek small letter alpha with tonos */
    { 0x03AD, 0x65, 1 },   /* greek small letter epsilon with tonos */
    { 0x03AE, 0x68, 1 },   /* greek small letter eta with tonos */
    { 0x03AF, 0x69, 1 },   /* greek small letter iota with tonos */
    { 0x03B0, 0x75, 3 },   /* greek small letter upsilon with dialytika and tonos */
    { 0x03B1, 0x61, 0 },   /* greek small letter alpha */
    { 0x03B2, 0x62, 0 },   /* greek small letter beta */
    { 0x03B3, 0x67, 0 },   /* greek small letter gamma */
    { 0x03B4, 0x64, 0 },   /* greek small letter delta */
    { 0x03B5, 0x65, 0 },   /* greek small letter epsilon */
    { 0x03B6, 0x7A, 0 },   /* greek small letter zeta */
    { 0x03B7, 0x68, 0 },   /* greek small letter eta */
    { 0x03B8, 0x71, 0 },   /* greek small letter theta */
    { 0x03B9, 0x69, 0 },   /* greek small letter iota */
    { 0x03BA, 0x6B, 0 },   /* greek small letter kappa */
    { 0x03BB, 0x6C, 0 },   /* greek small letter lamda */
    { 0x03BC, 0x6D, 0 },   /* greek small letter mu */
    { 0x03BD, 0x6E, 0 },   /* greek small letter nu */
    { 0x03BE, 0x78, 0 },   /* greek small letter xi */
    { 0x03BF, 0x6F, 0 },   /* greek small letter omicron */
    { 0x03C0, 0x70, 0 },   /* greek small letter pi */
    { 0x03C1, 0x72, 0 },   /* greek small letter rho */
    { 0x03C2, 0x56, 0 },   /* greek small letter final sigma */
    { 0x03C3, 0x73, 0 },   /* greek small letter sigma */
    { 0x03C4, 0x74, 0 },   /* greek small letter tau */
    { 0x03C5, 0x75, 0 },   /* greek small letter upsilon */
    { 0x03C6, 0x66, 0 },   /* greek small letter phi */
    { 0x03C7, 0x63, 0 },   /* greek small letter chi */
    { 0x03C8, 0x79, 0 },   /* greek small letter psi */
    { 0x03C9, 0x77, 0 },   /* greek small letter omega */
    { 0x03CA, 0x69, 2 },   /* greek small letter iota with dialytika */
    { 0x03CB, 0x75, 2 },   /* greek small letter upsilon with dialytika */
    { 0x03CC, 0x6F, 1 },   /* greek small letter omicron with tonos */
    { 0x03CD, 0x75, 1 },   /* greek small letter upsilon with tonos */
    { 0x03CE, 0x77, 1 },   /* greek small letter omega with tonos */
    { 0x03D1, 0x4A, 0 },   /* greek theta symbol */
    { 0x03D2, 0xA1, 0 },   /* greek upsilon with hook symbol */
    { 0x03D5, 0x6A, 0 },   /* greek phi symbol */
    { 0x03D6, 0x76, 0 },   /* greek pi symbol */
    { 0x2126, 0x57, 0 },   /* ohm sign */
};

wp_bool wp_ps_greek(u32 cp, u8 *sym, u8 *accents)
{
    u32 lo = 0, hi = (u32)(sizeof(g_psgk) / sizeof(g_psgk[0]));

    if (cp < 0x0386u || cp > 0x2126u) return WP_FALSE;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2u;
        if ((u32)g_psgk[mid].cp == cp) {
            *sym = g_psgk[mid].sym;
            *accents = g_psgk[mid].acc;
            return WP_TRUE;
        }
        if ((u32)g_psgk[mid].cp < cp) lo = mid + 1u; else hi = mid;
    }
    return WP_FALSE;
}
