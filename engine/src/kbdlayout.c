/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "kbdlayout.h"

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

/* The Cyrillic layouts: for each printable ASCII character (0x21-0x7E),
   what the key that types it on a US keyboard types on the layout; 0
   where it is the same. Taken from X11's ru(winkeys) and ua(winkeys). */
static const u16 k_russian[94] = {
    0x0000, 0x042D, 0x2116, 0x003B, 0x0000, 0x003F, 0x044D, 0x0000,   /* !"#$%&'( */
    0x0000, 0x0000, 0x0000, 0x0431, 0x0000, 0x044E, 0x002E, 0x0000,   /* )*+,-./0 */
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,   /* 12345678 */
    0x0000, 0x0416, 0x0436, 0x0411, 0x0000, 0x042E, 0x002C, 0x0022,   /* 9:;<=>?@ */
    0x0424, 0x0418, 0x0421, 0x0412, 0x0423, 0x0410, 0x041F, 0x0420,   /* ABCDEFGH */
    0x0428, 0x041E, 0x041B, 0x0414, 0x042C, 0x0422, 0x0429, 0x0417,   /* IJKLMNOP */
    0x0419, 0x041A, 0x042B, 0x0415, 0x0413, 0x041C, 0x0426, 0x0427,   /* QRSTUVWX */
    0x041D, 0x042F, 0x0445, 0x0000, 0x044A, 0x003A, 0x0000, 0x0451,   /* YZ[\]^_` */
    0x0444, 0x0438, 0x0441, 0x0432, 0x0443, 0x0430, 0x043F, 0x0440,   /* abcdefgh */
    0x0448, 0x043E, 0x043B, 0x0434, 0x044C, 0x0442, 0x0449, 0x0437,   /* ijklmnop */
    0x0439, 0x043A, 0x044B, 0x0435, 0x0433, 0x043C, 0x0446, 0x0447,   /* qrstuvwx */
    0x043D, 0x044F, 0x0425, 0x002F, 0x042A, 0x0401    /* yz{|}~ */
};

static const u16 k_ukrainian[94] = {
    0x0000, 0x0404, 0x2116, 0x003B, 0x0000, 0x003F, 0x0454, 0x0000,   /* !"#$%&'( */
    0x0000, 0x0000, 0x0000, 0x0431, 0x0000, 0x044E, 0x002E, 0x0000,   /* )*+,-./0 */
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,   /* 12345678 */
    0x0000, 0x0416, 0x0436, 0x0411, 0x0000, 0x042E, 0x002C, 0x0022,   /* 9:;<=>?@ */
    0x0424, 0x0418, 0x0421, 0x0412, 0x0423, 0x0410, 0x041F, 0x0420,   /* ABCDEFGH */
    0x0428, 0x041E, 0x041B, 0x0414, 0x042C, 0x0422, 0x0429, 0x0417,   /* IJKLMNOP */
    0x0419, 0x041A, 0x0406, 0x0415, 0x0413, 0x041C, 0x0426, 0x0427,   /* QRSTUVWX */
    0x041D, 0x042F, 0x0445, 0x0491, 0x0457, 0x003A, 0x0000, 0x0027,   /* YZ[\]^_` */
    0x0444, 0x0438, 0x0441, 0x0432, 0x0443, 0x0430, 0x043F, 0x0440,   /* abcdefgh */
    0x0448, 0x043E, 0x043B, 0x0434, 0x044C, 0x0442, 0x0449, 0x0437,   /* ijklmnop */
    0x0439, 0x043A, 0x0456, 0x0435, 0x0433, 0x043C, 0x0446, 0x0447,   /* qrstuvwx */
    0x043D, 0x044F, 0x0425, 0x0490, 0x0407, 0x0000    /* yz{|}~ */
};

static u32 greek_letter(u32 cp)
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

    if (dead == WP_KBD_TONOS) {
        for (i = 0; i < 14; i++) {
            if (k_tonos[i][0] == letter) return k_tonos[i][1];
        }
        return 0;
    }
    if (dead == WP_KBD_DIALYTIKA) {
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
    if (dead == WP_KBD_TONOS) return 0x0384;
    if (dead == WP_KBD_DIALYTIKA) return 0x00A8;
    return 0x0385;
}

u32 wp_kbdlayout_letter(wp_kbd_layout layout, u32 cp)
{
    const u16 *t;

    switch (layout) {
    case WP_KBD_GREEK:     return greek_letter(cp);
    case WP_KBD_RUSSIAN:   t = k_russian; break;
    case WP_KBD_UKRAINIAN: t = k_ukrainian; break;
    default:               return cp;
    }
    if (cp < 0x21 || cp > 0x7E || t[cp - 0x21] == 0) return cp;
    return t[cp - 0x21];
}

void wp_kbdlayout_init(wp_kbdlayout *kb)
{
    kb->on = 0;
    kb->layout = (u8)WP_KBD_GREEK;
    wp_kbdlayout_drop(kb);
}

void wp_kbdlayout_drop(wp_kbdlayout *kb)
{
    kb->dead = 0;
    wp_romaji_init(&kb->ro);
}

void wp_kbdlayout_pending(const wp_kbdlayout *kb, char *buf, u32 cap)
{
    u32 i, n = 0;

    if (cap == 0) return;
    if (kb->on && (kb->layout == (u8)WP_KBD_HIRAGANA || kb->layout == (u8)WP_KBD_KATAKANA)) {
        for (i = 0; i < kb->ro.n && n + 1 < cap; i++) buf[n++] = (char)kb->ro.pend[i];
    }
    buf[n] = '\0';
}

void wp_kbdlayout_set(wp_kbdlayout *kb, wp_bool on)
{
    kb->on = (u8)(on ? 1 : 0);
    wp_kbdlayout_drop(kb);
}

void wp_kbdlayout_choose(wp_kbdlayout *kb, wp_kbd_layout layout)
{
    if (layout != WP_KBD_LATIN && layout < WP_KBD_COUNT) kb->layout = (u8)layout;
    wp_kbdlayout_set(kb, (wp_bool)(layout != WP_KBD_LATIN));
}

wp_kbd_layout wp_kbdlayout_current(const wp_kbdlayout *kb)
{
    return kb->on ? (wp_kbd_layout)kb->layout : WP_KBD_LATIN;
}

const char *wp_kbdlayout_name(wp_kbd_layout layout)
{
    switch (layout) {
    case WP_KBD_GREEK:     return "Greek";
    case WP_KBD_RUSSIAN:   return "Russian";
    case WP_KBD_UKRAINIAN: return "Ukrainian";
    case WP_KBD_HIRAGANA:  return "Japanese (hiragana)";
    case WP_KBD_KATAKANA:  return "Japanese (katakana)";
    default:               return "Latin";
    }
}

const char *wp_kbdlayout_mark(wp_kbd_layout layout)
{
    switch (layout) {
    case WP_KBD_GREEK:     return "\xCE\x95\xCE\x9B";          /* ΕΛ */
    case WP_KBD_RUSSIAN:   return "\xD0\xA0\xD0\xA3";          /* РУ */
    case WP_KBD_UKRAINIAN: return "\xD0\xA3\xD0\x9A";          /* УК */
    case WP_KBD_HIRAGANA:  return "\xE3\x81\x82";              /* あ */
    case WP_KBD_KATAKANA:  return "\xE3\x82\xA2";              /* ア */
    default:               return "";
    }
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

/* Japanese: romaji into kana (romaji.h). */
static u32 feed_romaji(wp_kbdlayout *kb, wp_key_event in, wp_bool typing, wp_key_event out[WP_KBD_OUT])
{
    u32 cps[WP_ROMAJI_OUT], n, i;
    wp_bool kata = (wp_bool)(kb->layout == (u8)WP_KBD_KATAKANA);

    if (!typing) {
        if (in.special == (u16)WP_KEY_BACKSPACE && in.mods == 0 && wp_romaji_backspace(&kb->ro)) return 0;
        n = wp_romaji_flush(&kb->ro, kata, cps);
        for (i = 0; i < n; i++) out[i] = typed(cps[i]);
        out[n] = in;
        return n + 1;
    }
    n = wp_romaji_feed(&kb->ro, in.codepoint, kata, cps);
    for (i = 0; i < n; i++) out[i] = typed(cps[i]);
    return n;
}

u32 wp_kbdlayout_feed(wp_kbdlayout *kb, wp_key_event in, wp_key_event out[WP_KBD_OUT])
{
    u8 key_dead = 0;
    u32 letter, acc;
    /* Shift alone is typing: the character already carries it. */
    wp_bool typing = (wp_bool)(in.special == (u16)WP_KEY_NONE &&
                               (in.mods & ~(u8)WP_MOD_SHIFT) == 0 && in.codepoint >= 0x20);

    if (kb->on && (kb->layout == (u8)WP_KBD_HIRAGANA || kb->layout == (u8)WP_KBD_KATAKANA)) {
        return feed_romaji(kb, in, typing, out);
    }
    if (!kb->on || !typing) {
        kb->dead = 0;
        out[0] = in;
        return 1;
    }

    /* Cyrillic has no dead keys: every key is its table's character. */
    if (kb->layout != (u8)WP_KBD_GREEK) {
        out[0] = typed(wp_kbdlayout_letter((wp_kbd_layout)kb->layout, in.codepoint));
        return 1;
    }

    if (in.codepoint == ';') key_dead = (u8)WP_KBD_TONOS;
    else if (in.codepoint == ':') key_dead = (u8)WP_KBD_DIALYTIKA;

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
        out[0] = typed(greek_letter(in.codepoint));
        return 1;
    }

    /* An accent was waiting. A space types it on its own. */
    if (in.codepoint == ' ') {
        out[0] = typed(spacing(kb->dead));
        kb->dead = 0;
        return 1;
    }
    letter = greek_letter(in.codepoint);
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
