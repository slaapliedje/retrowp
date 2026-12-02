/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_ROMAJI_H
#define WP_ROMAJI_H

#include "types.h"

/* Typing Japanese kana by romaji (M27 T27.3), as SKK and most Japanese
   input methods take it: Hepburn and kunrei both (shi or si, tsu or tu,
   ja or zya), x or l before a kana for its small form (xa, ltu, xya),
   a doubled consonant for the small tsu (kka -> っか), and n:
   nn or n' types ん, and so does an n before a consonant other than y
   (kanji -> かんじ; konnnichiha -> こんにちは). The table is
   tools/make_romaji_table.py's.

   Letters are held until they make a kana (at most four, "xtsu"), so
   the caller shows them pending rather than typing them; a letter that
   can start nothing is typed as it is. The punctuation keys type
   Japanese's: - ー  , 、  . 。  [ 「  ] 」  / ・  ~ 〜  ! ！  ? ？, and
   the space bar the ideographic space. Katakana is the same, each kana
   its katakana. */

#define WP_ROMAJI_PENDING 4     /* letters held at most */
#define WP_ROMAJI_OUT     8     /* code points one key may type at most */

typedef struct {
    u8 pend[WP_ROMAJI_PENDING];
    u8 n;                       /* how many are held */
} wp_romaji;

void wp_romaji_init(wp_romaji *r);

/* Feeds one typed ASCII character; writes what it types to out[] and
   answers how many (0 while letters are held). A character past ASCII
   types the held letters as they are, then itself. */
u32 wp_romaji_feed(wp_romaji *r, u32 cp, wp_bool katakana, u32 out[WP_ROMAJI_OUT]);

/* Types what is held: a lone n as ん, other letters as they are. */
u32 wp_romaji_flush(wp_romaji *r, wp_bool katakana, u32 out[WP_ROMAJI_OUT]);

/* Backspace: drops the last held letter; WP_FALSE when none was held,
   so the key is the document's. */
wp_bool wp_romaji_backspace(wp_romaji *r);

#endif /* WP_ROMAJI_H */
