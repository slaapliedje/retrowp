/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_KANADICT_H
#define WP_KANADICT_H

#include "types.h"

/* Kana readings to Kanji (M27 T27.4), from WPSKK.DIC: an SKK dictionary
   (GPL-2.0-or-later) turned by tools/make_kana_dict.py into blocks of
   sorted lines. Searched on disk: only the blocks' first readings stay
   in memory (about 1.2 KB for SKK-JISYO.M), read the first time a
   reading is looked up, and a lookup reads one block (2 KB, allocated
   for it and freed after). The format is in the tool's header. */

/* Where WPSKK.DIC is (a native path; copied); "" or NULL for none.
   Setting it again drops the index. */
void wp_kanadict_set_file(const char *native_path);

/* The candidates for reading (UTF-8, as the dictionary keys it: a whole
   reading, or a stem and its ending's first romaji letter, "かk"), as
   SKK writes them, "/漢字/幹事/", into out (NUL-ended); WP_FALSE when
   the reading is not there, or there is no dictionary. Candidates that
   do not fit in cap are left off. */
wp_bool wp_kanadict_lookup(const u8 *reading, u32 len, char *out, u32 cap);

/* Frees the index; the next lookup reads it again. */
void wp_kanadict_release(void);

#endif /* WP_KANADICT_H */
