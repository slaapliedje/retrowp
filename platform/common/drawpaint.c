/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "devout.h"
#include "drawpaint.h"
#include "drawing.h"

typedef struct {
    plat_gc *gc;
    i32 twips, px;   /* the picture's height on paper, and in the pixels drawn */
} paint_ctx;

static void paint_line(void *user, const i32 *xy, u16 n, i32 width, const u8 *rgb)
{
    (void)wp_dev_draw_polyline(((paint_ctx *)user)->gc, xy, n, width, rgb[0], rgb[1], rgb[2]);
}

static void paint_fill(void *user, const i32 *xy, u16 n, const u8 *rgb)
{
    (void)wp_dev_fill_polygon(((paint_ctx *)user)->gc, xy, n, rgb[0], rgb[1], rgb[2]);
}

#define HATCH_TWIPS 120   /* a hatch's lines, a twelfth of an inch apart */

static i32 hatch_px(i32 px, i32 twips)
{
    while (px > 16000) { px /= 2; twips /= 2; }
    return twips > 0 ? (px * HATCH_TWIPS + twips / 2) / twips : 0;
}

/* Text at its height in pixels, as a font size in twips: the picture's
   own scale, its display height over the pixels it is drawn in. */
static void paint_text(void *user, i32 x, i32 y, i32 height, u16 angle, u8 align, u8 style,
                       u8 family, const u8 *rgb, const u8 *utf8, u16 len)
{
    paint_ctx *c = (paint_ctx *)user;
    i32 size = c->px > 0 ? (height * c->twips + c->px / 2) / c->px : 0;
    (void)wp_dev_draw_text(c->gc, x, y, height, size, angle, align, style, family, rgb, utf8, len);
}

wp_bool wp_paint_drawing(plat_gc *gc, const wp_document *doc, const wp_image_desc *desc,
                         i32 x, i32 y, i32 w, i32 h)
{
    wp_drawing_sink sink;
    paint_ctx c;

    if (desc == NULL || !WP_IMAGE_IS_DRAWING(desc)) return WP_FALSE;
    c.gc = gc;
    c.twips = desc->display_height_twips;
    c.px = h;
    sink.user = &c;
    sink.line = paint_line;
    sink.fill = paint_fill;
    sink.text = paint_text;
    sink.hatch_x = hatch_px(w, desc->display_width_twips);
    sink.hatch_y = hatch_px(h, desc->display_height_twips);
    (void)wp_drawing_render_image(doc, desc, x, y, w, h, &sink);
    return WP_TRUE;
}

#define NAME_TWIPS 200   /* the name in a hidden picture's box: 10 point */

wp_bool wp_paint_hidden(plat_gc *gc, const wp_document *doc, const wp_image_desc *desc,
                        i32 x, i32 y, i32 w, i32 h)
{
    static const u8 black[3] = { 0, 0, 0 };
    plat_font *f = NULL;
    const u8 *name;
    u32 len;
    i32 tw = 0, th;
    wp_bool paper;

    if (desc == NULL || !desc->hidden) return WP_FALSE;
    if (w <= 0 || h <= 0) return WP_TRUE;
    (void)plat_fill_shade(gc, x, y, w, h, 25);   /* not cleared: words under it show through */
    len = desc->source_name.length;
    if (len == 0 || desc->display_height_twips <= 0 || desc->display_width_twips <= 0) return WP_TRUE;
    name = wp_strpool_get(&doc->strings, desc->source_name);
    /* As tall as ten point is at this box's own scale, and as much of
       the name as fits across it. */
    th = NAME_TWIPS;
    while (th > 4 && h > 0x7FFFFFFFL / th) th /= 2;
    th = (h * th) / desc->display_height_twips;
    if (th < 6) th = 6;
    if (th + 1 > h) return WP_TRUE;
    paper = plat_metrics_paper();
    plat_metrics_set_paper(WP_FALSE);
    if (plat_font_open((const u8 *)"", 0, NAME_TWIPS, (u16)(PLAT_FAMILY_SWISS << PLAT_FAMILY_SHIFT), &f) == WP_OK) {
        while (len > 0) {
            if (plat_measure_text(f, name, len, &tw) != WP_OK) len = 0;
            tw = (tw * th + NAME_TWIPS / 2) / NAME_TWIPS;
            if (tw + 4 <= w) break;
            do len--; while (len > 0 && (name[len] & 0xC0u) == 0x80u);
        }
        plat_font_close(f);
    } else {
        len = 0;
    }
    plat_metrics_set_paper(paper);
    if (len == 0) return WP_TRUE;
    (void)wp_dev_draw_text(gc, x + 3, y + 1, th, NAME_TWIPS, 0, WP_DRAW_TEXT_TOP, 0, (u8)PLAT_FAMILY_SWISS, black, name, (u16)len);
    return WP_TRUE;
}
