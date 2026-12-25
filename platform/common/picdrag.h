/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PICDRAG_H
#define WP_PICDRAG_H

#include "app_ctx.h"
#include "pagecanvas.h"

/* Pictures by hand (M40 T40.2), in page view. The selected picture is
   the one the caret is on -- so a click, the arrow keys, Undo and
   Edit > Arrange all agree about it, and there is nothing else to keep.
   It shows an outline and three handles: the right edge's (width), the
   bottom edge's (height) and the corner's (both, in proportion).

   A shell gives a press in its page view to wp_picdrag_begin first. When
   that takes it, the shell sends every mouse position to _move and the
   release to _end; otherwise the press is the text's. Positions are
   canvas pixels. The outline being dragged is drawn and taken away
   through the shell's own inverting rectangle, as the selection is. */

typedef enum {
    WP_PICDRAG_MOVE = 0,
    WP_PICDRAG_WIDTH,
    WP_PICDRAG_HEIGHT,
    WP_PICDRAG_BOTH,
    WP_PICDRAG_DRAW            /* a new shape (drawshape.h) */
} wp_picdrag_kind;

typedef struct {
    u8      kind;              /* wp_picdrag_kind */
    wp_bool moved;             /* went past the few pixels a click wanders */
    wp_bool shown;             /* the outline is on the screen */
    wp_bool cancelled;         /* a shell sets it before _end: nothing is to change */
    u32     section, paragraph;
    i32     press_x, press_y;
    i32     x, y, w, h;        /* the picture, canvas pixels */
    i32     nx, ny, nw, nh;    /* where the outline is */
    wp_pagecanvas_picture pic; /* and on the paper, twips */
    /* For a new shape: section is its page, x y w h that page's paper,
       nx ny where the mouse is. */
} wp_picdrag;

/* A press at canvas (cx, cy): WP_TRUE when it is on the selected
   picture's handle or on a picture, which is then selected; or, with
   Edit > Draw... chosen, anywhere on a page: a shape begins there. */
wp_bool wp_picdrag_begin(wp_app_ctx *ctx, i32 cx, i32 cy, wp_picdrag *d);

/* The mouse is there now, the button still down. */
void    wp_picdrag_move(wp_app_ctx *ctx, wp_picdrag *d, i32 cx, i32 cy,
                        wp_pagecanvas_rect_fn invert, void *user);

/* The button is up: the outline goes and the change is made, one undo
   step. WP_TRUE when the document changed. */
wp_bool wp_picdrag_end(wp_app_ctx *ctx, wp_picdrag *d, wp_pagecanvas_rect_fn invert, void *user);

/* The selected picture's outline and handles, over a page view painted
   with wp_pagecanvas_paint's own arguments. */
void    wp_picdrag_paint(wp_app_ctx *ctx, plat_gc *gc, i32 win_x, i32 win_y,
                         i32 clip_x, i32 clip_y, i32 clip_w, i32 clip_h);

#endif /* WP_PICDRAG_H */
