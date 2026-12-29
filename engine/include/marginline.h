/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_MARGINLINE_H
#define WP_MARGINLINE_H

/* What a header or footer says (docmodel.h, wp_section): its text in up
 * to three parts between '|', '#' the page number and '#D' the date.
 * The page view, every printer and every format read it through here.
 *
 * '#D' is the date only where no letter or digit follows the D, so that
 * "#Draft" is still a page number and a word. */

#include "types.h"
#include "platform.h"

#define WP_MARGIN_PARTS 3u

typedef enum { WP_DATES_DMY = 0, WP_DATES_MDY, WP_DATES_DMYN, WP_DATES_MDYN, WP_DATES_ISO, WP_DATES_COUNT } wp_date_style;

/* A date in one of the styles, NUL-ended; its length, 0 for no date.
   cap must be 24 or more. */
u32 wp_date_text(const plat_datetime *t, u8 style, char *out, u32 cap);

/* The style '#D' is written in (Preferences' own; dmy until set). */
void wp_margin_date_style(u8 style);
/* Today in it, from plat_clock_now; 0, and nothing, with no clock. */
u32 wp_margin_today(char *out, u32 cap);
/* The style as Word's date fields write one, "d MMMM yyyy". */
const char *wp_margin_date_picture(void);

/* Whether text[i] is the '#' of a '#D'. */
wp_bool wp_margin_date_at(const u8 *text, u32 len, u32 i);
/* How many parts it has, 1 to 3: a fourth '|' on is text. */
u32 wp_margin_parts(const u8 *text, u32 len);
/* The next part from *pos (0 for the first), marks replaced, into out;
   `last` for the third, whose '|'s are text. Its length. */
u32 wp_margin_part(const u8 *text, u32 len, u32 *pos, wp_bool last, u32 page_no, u8 *out, u32 cap);

#endif
