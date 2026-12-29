/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_FORMAT_STD_H
#define WP_FORMAT_STD_H

#include "types.h"
#include "merge.h"

/* An Atari Works database (.STD) as mail merge data: its fields' names
   and every record, each value as text the way its field shows it there
   -- two decimals, dollars, a percentage, "Saturday, January 2, 1993",
   "2:05 PM". docs/formats/atariworks.md, "Databases". */

/* Whether bytes are one: its fields and cells walked to the end. */
wp_bool format_std_looks_like(const u8 *bytes, u32 len);

/* Read into *out as wp_merge_data_read's (which calls this). A record
   with nothing in it -- Atari Works always saves one after the last --
   is left out. */
wp_status format_std_read(const u8 *bytes, u32 len, wp_merge_data *out);

#endif /* WP_FORMAT_STD_H */
