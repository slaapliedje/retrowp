/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PSDEV_H
#define WP_PSDEV_H

#include "platform.h"
#include "docmodel.h"

/* PostScript that matches the screen (M16 follow-up): the page printer
   (pageprint.h) draws the document -- laid out as this machine lays it
   out, line for line -- onto a device that writes PostScript instead of
   pixels (devout.h). Borders, shading, tables, frames and drawings are
   paths; pictures are dithered bands (imagemask); each word is set in
   the standard PostScript face its style asks for (Times, Helvetica or
   Courier, bold and italic; Greek in Symbol, ps_greek.h, and Cyrillic in
   a bitmap font of RetroWP's own, ps_script.h), stretched or narrowed to
   the width this
   machine measured, so the line breaks are the screen's. Coordinates
   are tenths of a point. Language level 1; the paper size and
   duplex are asked of setpagedevice where there is one.

   `write` takes the PostScript as it is made. `sides` is a
   wp_prn_sides (format_prn.h). *pages_out gets the pages written. */
typedef wp_status (*wp_ps_write_fn)(void *user, const u8 *bytes, u32 len);

wp_status wp_ps_print(wp_document *doc, wp_ps_write_fn write, void *user, u8 sides,
                      u32 *pages_out);

/* The same in parts, for several documents in one job -- a mail merge
   printed a record at a time: begin (the prolog), a document's pages
   for each, end (the trailer, *pages_out the job's pages). begin's doc,
   when given, is looked through for Cyrillic, whose font (ps_script.h)
   then goes in the prolog; text with it that begin did not see gets the
   font where it first appears. */
wp_status wp_ps_begin(wp_ps_write_fn write, void *user, u8 sides, const wp_document *doc);
wp_status wp_ps_document(wp_document *doc, u32 *pages_out);
/* The next wp_ps_document's booklet mode (WP_BOOKLET_*, pageprint.h),
   until changed: each sheet then twice a page wide, its PageSize said. */
void wp_ps_booklet(u8 mode);
wp_status wp_ps_end(u32 *pages_out);

#endif /* WP_PSDEV_H */
