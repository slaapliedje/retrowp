/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_JIS_H
#define WP_JIS_H

#include "types.h"

/* Japanese's old character sets (M27 T27.7): Shift-JIS (code page 932),
   EUC-JP and ISO-2022-JP, all JIS X 0208 differently packed. The table
   from JIS to Unicode is a file, WPJIS.TBL (tools/make_jis_table.py,
   18 KB), in memory only while something is being read: too big to
   build in, and the same for all three. */

#define WP_CP_SJIS  932u
#define WP_CP_EUCJP 51932u
#define WP_CP_2022JP 50220u

/* Where WPJIS.TBL is (a native path; copied); "" or NULL for none. */
void wp_jis_set_file(const char *native_path);

/* The table into memory, and out of it. WP_FALSE when there is none. */
wp_bool wp_jis_open(void);
void wp_jis_close(void);

/* A Shift-JIS pair's character, 0 for none (or the table not open). */
u32 wp_jis_sjis(u8 lead, u8 trail);
wp_bool wp_jis_sjis_lead(u8 b);

/* Which of the three bytes are in, by their structure and their kana; 0
   for none. Needs no table. */
u16 wp_jis_guess(const u8 *bytes, u32 len);

/* bytes in that set as UTF-8 into out, which holds 3 * len; answers how
   many. A character the table lacks is '?'. The table must be open. */
u32 wp_jis_to_utf8(u16 set, const u8 *bytes, u32 len, u8 *out);

#endif /* WP_JIS_H */
