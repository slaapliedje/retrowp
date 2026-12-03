/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_KANACONV_H
#define WP_KANACONV_H

#include "types.h"

/* Kana into Kanji (M27 T27.4): the hiragana typed since the last
   conversion (the reading), looked up in WPSKK.DIC (kanadict.h), and its
   candidates offered one at a time. The editing and the keys -- Space
   for the next, Enter to keep, Escape to go back to the kana -- are
   platform/common/keymap.c's; this is the state and the lookup. */

#define WP_IME_READING 24     /* kana in a reading at most */
#define WP_IME_CANDS   320    /* bytes of candidates kept ("/a/b/") */

typedef struct {
    u32 reading[WP_IME_READING];
    u8  rlen;                 /* kana in the reading */
    u8  converting;           /* wp_bool: a candidate is in the text */
    u8  okuri;                /* the reading's last kana each candidate keeps (書+く) */
    u8  shown;                /* code points of what is in the text now */
    u16 index, count;         /* the candidate shown, of how many */
    char cands[WP_IME_CANDS];
} wp_ime;

void wp_ime_reset(wp_ime *ime);

/* Adds a typed kana to the reading; one that does not fit starts it
   again. Answers whether cp is a kana a reading takes (hiragana, ー). */
wp_bool wp_ime_add(wp_ime *ime, u32 cp);

/* Looks the reading up: whole, else as a stem and an ending of up to
   three kana (たべる as たb, 食 + べる; うつくしい as うつくs, 美 + しい),
   the longest stem first.
   WP_TRUE with the candidates and their count set, index 0. */
wp_bool wp_ime_lookup(wp_ime *ime);

/* Candidate k (0-based) with its ending, as code points into out;
   answers how many. */
u32 wp_ime_candidate(const wp_ime *ime, u16 k, u32 *out, u32 cap);

/* The romaji letters SKK keys an ending starting with kana cp by
   (か k; じ z, j; っ t; い i); "" for one no ending starts with. */
const char *wp_ime_okuri_letters(u32 cp);

#endif /* WP_KANACONV_H */
