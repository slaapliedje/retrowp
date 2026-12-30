/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PAGEPRINT_H
#define WP_PAGEPRINT_H

#include "types.h"
#include "docmodel.h"
#include "platform.h"
#include "screenline.h"

/* The document drawn page by page onto a printer's own drawing surface
   -- the ST's GDOS printer workstation, and any other machine whose
   printing is drawing (a Mac's printer port, an Amiga's graphics
   printing) -- with the fonts, sizes and styles the screen shows, where
   format_prn can only send a character printer its fixed-pitch grid.

   It lays the document out again first, at the full text column, so the
   caller must already have pointed font measuring at the printer: line
   breaks measured with the screen's fonts would be the wrong length on
   paper (the ST sizes its screen fonts to GEM's own system font, not to
   points). Every layout is marked dirty again afterwards, so the next
   paint lays the document out for the screen once the caller has pointed
   measuring back at it.

   Each page: the section's header and footer in the middle of its top
   and bottom margins ('|' parts left, centre and right, '#' the page
   number, as format_prn and the PDF print them), then its lines where
   the layout put them -- alignment, indents, tabs, justified gaps --
   in black. A picture prints scaled to its box at the device's
   resolution, dithered to black and white (its frame when its pixels
   cannot be read).

   platform/common rules apply: engine headers and platform.h only. */

typedef i32 (*wp_page_px_fn)(i32 twips);

typedef struct {
    plat_gc *gc;
    wp_page_px_fn x_px;         /* twips across the paper -> device pixels */
    wp_page_px_fn y_px;         /* twips down the paper -> device pixels */
    /* The printable area in device pixels, 0 for the whole paper. A
       printer cannot reach its paper's edges and its pixel 0 is the
       printable area's corner, so the paper is centred on it: a margin
       measured from the paper's edge lands there on the page. */
    i32 device_w_px;
    i32 device_h_px;
    /* A screen's page view: the gc cuts what is drawn to the rectangle
       being painted, so a line partly in it is drawn. Without, only a
       line wholly inside is: a toolkit with no clip of its own (MUI)
       would have it over the status line. */
    wp_bool clips;
    /* A screen: a picture hidden there is its grey box (drawpaint.h). */
    wp_bool screen;
    /* How a band of a picture's black-and-white pixels is drawn:
       plat_draw_mono when NULL. A printer whose driver ignores raster
       copies -- SpeedoGDOS's do -- gives plat_mono_by_runs, which draws
       each row's runs as filled rectangles. */
    wp_status (*draw_mono)(plat_gc *gc, i32 x, i32 y, i32 w, i32 h,
                           const u16 *rows, u32 row_words, u8 r, u8 g, u8 b);
    /* Prints the page drawn so far and starts a clean one. */
    wp_status (*end_page)(void *user);
    /* Before anything is drawn on a page: its section (its paper) and
       its number, from 1. May be NULL; a device writing a page language
       (psdev.h) starts each page here. */
    wp_status (*begin_page)(void *user, const wp_section *sec, u32 page_no);
    void *user;
    /* A booklet (M30 T30.10): WP_BOOKLET_OFF prints page after page.
       Otherwise each sheet is twice the page's width, two pages side by
       side in folding order (wp_booklet_side), and begin_page is told a
       section whose paper is that sheet. Both sides prints every side,
       front then back, for a two-sided printer; fronts only, then backs
       only, put a booklet through a printer that prints one side. */
    u8 booklet;
} wp_page_device;

#define WP_BOOKLET_OFF    0
#define WP_BOOKLET_BOTH   1
#define WP_BOOKLET_FRONTS 2
#define WP_BOOKLET_BACKS  3
#define WP_BOOKLET_BLANK  ((u32)-1)

/* How many sides a booklet of `pages` pages prints on: the pages made up
   to a multiple of four, two to a side -- 0 for none. */
u32 wp_booklet_sides(u32 pages);

/* Side `side` of a booklet of `pages` pages, in the order printed (sheet
   1's front, its back, sheet 2's front, ...): the page on its left and on
   its right, 0-based, or WP_BOOKLET_BLANK for a page past the last.
   Folded, the sheets read 1, 2, 3 ... with the outermost first: an
   eight-page booklet's sheet 1 is 8|1 and 2|7, sheet 2 is 6|3 and 4|5. */
void wp_booklet_side(u32 pages, u32 side, u32 *left, u32 *right);

/* Draws every page of doc onto dev. *pages_out (may be NULL) is the
   number printed -- 0 for a document with no lines, which draws nothing
   and ends no page. A failing end_page stops the printout and is
   returned. A booklet (dev->booklet) counts the sides it printed, and is
   WP_RANGE, printing nothing, when its sheet is plainly wider than the
   device's paper (a GDOS printer in portrait). */
wp_status wp_pageprint(wp_document *doc, const wp_page_device *dev, u32 *pages_out);

/* The pages wp_pageprint prints from now on: from..to, 1-based and as
   the status line numbers them, either 0 for no limit that way; 0, 0 is
   every page. A page outside is skipped, not drawn; headers and footers
   keep the page's own number. A booklet prints every page. */
void wp_pageprint_range(u32 from, u32 to);

/* One page drawn onto a screen, for page view (pagecanvas.h): page
   `page` (0-based, as wp_line.page) with its paper's top-left corner at
   (x, y) on dev->gc, at `zoom` percent -- dev's conversions are the
   screen's at 100%, and a word is drawn in a face of the zoomed size at
   its laid-out place. Nothing is laid out again (the layouts must be
   current, at the page's column: wp_pageview_relayout(doc, 0)), nothing
   but the page's text and pictures is drawn (not its paper), and no
   page is begun or ended. Only what lies wholly between device rows
   clip_y0 and clip_y1 is drawn (a toolkit may give no clip of its own). */
wp_status wp_pageprint_page(wp_document *doc, const wp_page_device *dev, u32 page,
                            i32 x, i32 y, i32 zoom, i32 clip_y0, i32 clip_y1);

/* Where a line's words fall on a screen's page view at `zoom` percent
   (screenline.h), measured as wp_pageprint_page draws them -- for the
   caret, the selection and a click (pagecanvas.c). */
void wp_pageprint_screenline(wp_document *doc, i32 zoom, wp_paragraph *para, const wp_line *line,
                             wp_bool last_line, wp_screenline *sl);

#endif /* WP_PAGEPRINT_H */
