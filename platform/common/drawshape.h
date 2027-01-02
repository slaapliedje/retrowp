/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_DRAWSHAPE_H
#define WP_DRAWSHAPE_H

#include "app_ctx.h"
#include "docmodel.h"

/* Shapes drawn on the page (M40 T40.3): a line, a box, a rounded box, an
   oval. Each is a drawing (drawing.h) of one primitive with its pen and
   brush, in twips, in a picture paragraph at a place on its page -- so
   what moves, sizes, stacks, prints and saves a picture does the same
   for it. Known by its contents, not a mark, so one read back from a
   file is still a shape: sized, its line stays as thick as it was, and
   Draw Pattern changes its line and fill.

   Not built where there is no page view (WP_NO_PAGE_CANVAS). */

typedef enum { WP_SHAPE_LINE = 0, WP_SHAPE_BOX, WP_SHAPE_ROUND, WP_SHAPE_OVAL } wp_shape_kind;

#define WP_SHAPE_FLAT    1   /* a line straight across its box's middle */
#define WP_SHAPE_UPRIGHT 2   /* or straight down it */

typedef struct {
    u8  kind;              /* wp_shape_kind */
    u8  up;                /* a line from the bottom left, not the top left */
    u8  way;               /* 0, WP_SHAPE_FLAT or WP_SHAPE_UPRIGHT */
    u8  filled;            /* BRUSH's style (drawing.h): 0, solid or a hatch */
    u8  pen_rgb[3], fill_rgb[3];
    i32 pen;               /* its line's thickness, twips; 0 none */
    i32 corner;            /* a rounded box's corners, twips across */
    i32 w, h;              /* its box, twips */
} wp_shape;

/* WP_FALSE for a picture that is not one shape. */
wp_bool   wp_shape_read(const wp_document *doc, const wp_image_desc *desc, wp_shape *out);
/* The picture that draws it; one the document has is used again. */
wp_status wp_shape_desc(wp_document *doc, const wp_shape *s, wp_image_desc *out);
/* Whether (x, y), twips from the picture's corner, is on what it draws,
   `slop` twips either side: a shape with no fill is its line alone.
   WP_TRUE for any other picture. */
wp_bool   wp_shape_hit(const wp_document *doc, const wp_image_desc *desc, i32 x, i32 y, i32 slop);

/* Edit > Draw...: a shape chosen, which the next press in page view
   draws (picdrag.h). WP_FALSE when cancelled. */
wp_bool   wp_draw_choose(wp_app_ctx *ctx);
wp_bool   wp_draw_armed(void);
wp_shape_kind wp_draw_tool(void);
void      wp_draw_arm(wp_shape_kind kind);

/* Where in the document a frame on canvas page `page` goes, by the
   layout there is now. WP_FALSE when one paragraph fills the page. */
wp_bool   wp_draw_anchor(wp_app_ctx *ctx, u32 page, u32 *section, u32 *paragraph);

/* The armed shape on canvas page `page`, between two points in twips
   from the paper's corner; the tool is then put away. It is selected,
   behind the text, and one undo step. */
wp_bool   wp_draw_place(wp_app_ctx *ctx, u32 page, i32 x0, i32 y0, i32 x1, i32 y1);

/* Edit > Draw Pattern...: a line and a fill, for the selected shape, or
   for the ones drawn from now on. */
void      wp_draw_pattern(wp_app_ctx *ctx);
/* The same without the dialogs: thickness in twips (0 none); the fill a
   grey, 0 black to 255 white, or -1 none, or a hatch in black,
   WP_FILL_HATCH(WP_DRAW_HATCH ..). */
#define WP_FILL_HATCH(style) (256L + (style))
wp_bool   wp_draw_set_pattern(wp_app_ctx *ctx, i32 pen, i32 fill);

#endif /* WP_DRAWSHAPE_H */
