/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_CJKBREAK_H
#define WP_CJKBREAK_H

#include "types.h"

/* Where a line may break in text without spaces -- Japanese (M27
   T27.2). Between two characters of which either is wide (utf8.h's
   utf8_east_asian_wide: kana, Kanji, the CJK punctuation, fullwidth
   forms), a line may break, unless the kinsoku rules (JIS X 4051's,
   the common subset Japanese word processors keep) forbid it: no line
   starts with a closing bracket, a stop, a comma, a small kana, a
   prolonged-sound mark or an iteration mark; none ends with an opening
   bracket. Between two narrow characters it is never a break here:
   Latin text breaks at its spaces, as it always has. */

/* Whether a line may break between a and b (a before b). */
wp_bool wp_cjk_break_between(u32 a, u32 b);

/* Whether cp may not start a line (。、」ー っ and their kind). */
wp_bool wp_cjk_no_start(u32 cp);

/* Whether cp may not end a line (「（ and their kind). */
wp_bool wp_cjk_no_end(u32 cp);

#endif /* WP_CJKBREAK_H */
