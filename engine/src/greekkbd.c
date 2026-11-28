/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "greekkbd.h"

/* a..z on the Greek layout, lower case (X11 "gr", IBM 319). 'q' is the
   Greek question mark, which Unicode folds to ';' and keyboards type as
   ';'. Upper case is the same letter less 0x20, except where noted. */
static const u16 k_lower[26] = {
    0x03B1, 0x03B2, 0x03C8, 0x03B4, 0x03B5, 0x03C6, 0x03B3, 0x03B7, /* a-h */
    0x03B9, 0x03BE, 0x03BA, 0x03BB, 0x03BC, 0x03BD, 0x03BF, 0x03C0, /* i-p */
    0x003B, 0x03C1, 0x03C3, 0x03C4, 0x03B8, 0x03C9, 0x03C2, 0x03C7, /* q-x */
    0x03C5, 0x03B6                                                  /* y-z */
};

/* A vowel and the same vowel with tonos. */
static const u16 k_tonos[14][2] = {
    { 0x03B1, 0x03AC }, { 0x03B5, 0x03AD }, { 0x03B7, 0x03AE }, { 0x03B9, 0x03AF },
    { 0x03BF, 0x03CC }, { 0x03C5, 0x03CD }, { 0x03C9, 0x03CE },
    { 0x0391, 0x0386 }, { 0x0395, 0x0388 }, { 0x0397, 0x0389 }, { 0x0399, 0x038A },
    { 0x039F, 0x038C }, { 0x03A5, 0x038E }, { 0x03A9, 0x038F }
};

u32 wp_greekkbd_letter(u32 cp)
{
    if (cp >= 'a' && cp <= 'z') return k_lower[cp - 'a'];
    if (cp >= 'A' && cp <= 'Z') {
        if (cp == 'Q') return ':';
        if (cp == 'W') return 0x03A3;   /* no capital final sigma: Sigma */
        return (u32)k_lower[cp - 'A'] - 0x20u;
    }
    return cp;
}

/* `letter` carrying the accents in `dead`, or 0 when Greek has no such
   character. */
static u32 accented(u32 letter, u8 dead)
{
    u32 i;

    if (dead == WP_GREEKKBD_TONOS) {
        for (i = 0; i < 14; i++) {
            if (k_tonos[i][0] == letter) return k_tonos[i][1];
        }
        return 0;
    }
    if (dead == WP_GREEKKBD_DIALYTIKA) {
        switch (letter) {
        case 0x03B9: return 0x03CA;
        case 0x03C5: return 0x03CB;
        case 0x0399: return 0x03AA;
        case 0x03A5: return 0x03AB;
        default:     return 0;
        }
    }
    switch (letter) {               /* both */
    case 0x03B9: return 0x0390;
    case 0x03C5: return 0x03B0;
    default:     return 0;
    }
}

/* The accent on its own: tonos, dialytika, or the two together. */
static u32 spacing(u8 dead)
{
    if (dead == WP_GREEKKBD_TONOS) return 0x0384;
    if (dead == WP_GREEKKBD_DIALYTIKA) return 0x00A8;
    return 0x0385;
}

void wp_greekkbd_init(wp_greekkbd *kb)
{
    kb->on = 0;
    kb->dead = 0;
}

void wp_greekkbd_set(wp_greekkbd *kb, wp_bool on)
{
    kb->on = (u8)(on ? 1 : 0);
    kb->dead = 0;
}

static wp_key_event typed(u32 cp)
{
    wp_key_event ev;

    ev.codepoint = cp;
    ev.special = (u16)WP_KEY_NONE;
    ev.mods = 0;
    ev._pad = 0;
    return ev;
}

u32 wp_greekkbd_feed(wp_greekkbd *kb, wp_key_event in, wp_key_event out[2])
{
    u8 key_dead = 0;
    u32 letter, acc;

    /* Shift alone is typing: the character already carries it. */
    if (!kb->on || in.special != (u16)WP_KEY_NONE ||
        (in.mods & ~(u8)WP_MOD_SHIFT) != 0 || in.codepoint < 0x20) {
        kb->dead = 0;
        out[0] = in;
        return 1;
    }

    if (in.codepoint == ';') key_dead = (u8)WP_GREEKKBD_TONOS;
    else if (in.codepoint == ':') key_dead = (u8)WP_GREEKKBD_DIALYTIKA;

    if (key_dead != 0) {
        if (kb->dead == 0 || (kb->dead & key_dead) == 0) {
            /* The first accent, or the other one: tonos and dialytika
               together make the iota and upsilon with both. */
            kb->dead = (u8)(kb->dead | key_dead);
            return 0;
        }
        /* The same accent twice: it is typed, once. */
        out[0] = typed(spacing(kb->dead));
        kb->dead = 0;
        return 1;
    }

    if (kb->dead == 0) {
        out[0] = typed(wp_greekkbd_letter(in.codepoint));
        return 1;
    }

    /* An accent was waiting. A space types it on its own. */
    if (in.codepoint == ' ') {
        out[0] = typed(spacing(kb->dead));
        kb->dead = 0;
        return 1;
    }
    letter = wp_greekkbd_letter(in.codepoint);
    acc = accented(letter, kb->dead);
    if (acc != 0) {
        out[0] = typed(acc);
        kb->dead = 0;
        return 1;
    }
    out[0] = typed(spacing(kb->dead));
    out[1] = typed(letter);
    kb->dead = 0;
    return 2;
}
