/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PS_WIDE_H
#define WP_PS_WIDE_H

#include "types.h"
#include "ps_script.h"

/* Japanese in PostScript (M27 T27.6): the wide characters (utf8.h's
   utf8_east_asian_wide) as Type 3 fonts drawn from WPCJK.FNT (retroplat's
   wideglyph.h), one font for each 256 codepoints, /WPJ4E for U+4E00-4EFF
   and /WPJ4EO its oblique, a character's byte its low 8 bits. A glyph is
   an em wide, 14 of its 16 rows above the baseline. Only the characters
   a job uses are written, about 80 bytes each: the document's in the
   prolog, any other (a merged record's) before the text that has it. One
   the file lacks, or past U+FFFF, is an empty box. */

/* Whether utf8 has a wide character. */
wp_bool wp_ps_wide_in(const u8 *utf8, u32 len);

/* What a job has written so far: 8 KB, allocated by the first use. */
typedef struct { u8 *done; wp_bool prolog; } wp_ps_wide;
void wp_ps_wide_init(wp_ps_wide *w);
void wp_ps_wide_free(wp_ps_wide *w);

/* Writes what utf8's wide characters need and the job lacks, the
   procedures first (which need the prolog's RO). With no memory for the
   record, characters may be written twice: longer, not wrong. */
void wp_ps_wide_need(wp_ps_wide *w, const u8 *utf8, u32 len, wp_ps_put_fn put, void *user);

/* cp's font, "/WPJ4E " or "/WPJ4EO ", into out (10 bytes). */
void wp_ps_wide_font(u32 cp, wp_bool oblique, char *out);

#endif /* WP_PS_WIDE_H */
