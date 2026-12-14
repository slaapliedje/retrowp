/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_STYLEFILE_H
#define WP_STYLEFILE_H

#include "types.h"
#include "docmodel.h"

/* A document's named styles (styles.h) as lines of text, for a style
   sheet file (M30 T30.2) -- Atari Works' .FMT, which kept a writer's
   paragraph formats apart from any one document. One line a style:

     style=Heading 1|font=Helvetica|size=14|styles=b|align=left|before=240|after=60

   After the name, key=value fields in any order; a missing one is 0
   (left, single spaced, no tabs, no border), an unknown one is skipped,
   so a later RetroWP may add fields an older one ignores. Measurements
   are twips except size, which is points (10.5 allowed); `first` may be
   negative. tabs= is stops like L720,C2880,R4320,D5040. Other lines --
   blank, # comments, the type macros' macroN= -- are not this module's
   and are passed over. A '|' in a style's name is written as '/'. */

/* Every named style of `doc` as style= lines into out (cap bytes, no
   NUL), *len the bytes written. WP_RANGE if they do not fit. */
wp_status wp_stylefile_format(const wp_document *doc, u8 *out, u32 cap, u32 *len);

/* Each style= line of bytes defined in `doc` (wp_style_define: added,
   or an existing style of that name given the line's look and every
   paragraph in it restyled). *defined counts them. A line with no name
   is skipped; WP_NOMEM if the document could not grow. */
wp_status wp_stylefile_read(wp_document *doc, const u8 *bytes, u32 len, u32 *defined);

#endif /* WP_STYLEFILE_H */
