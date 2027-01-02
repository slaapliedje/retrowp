/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "drawshape.h"
#include "drawing.h"
#include "editing.h"
#include "actions.h"
#include "keymap.h"
#include "layout.h"
#include "pagecanvas.h"

#define SHAPE_LEAST  144      /* a box still big enough to pick up, as a picture's */
#define SHAPE_MOST   32000    /* the records' numbers are 16 bits */
#define SHAPE_CORNER 480      /* a rounded box's, a third of an inch */
#define PEN_HAIR     5        /* a quarter of a point */

static wp_bool g_armed = WP_FALSE;
static u8  g_tool = (u8)WP_SHAPE_BOX;
static i32 g_pen = 20;        /* a point */
static i32 g_fill = -1;       /* none; wp_draw_set_pattern's */

/* ---- Reading and making one ------------------------------------------ */

static i32 rd16(const u8 *p) { return (i32)(i16)(((u16)p[0] << 8) | p[1]); }

/* v units of `ext` on a side `size` twips long. */
static i32 scaled(i32 v, i32 size, i32 ext)
{
    if (ext <= 0 || size == ext) return v;
    while (size > 60000L || ext > 60000L) { size /= 2; ext /= 2; }
    return ext > 0 && v < 32768L ? (v * size + ext / 2) / ext : v;
}

wp_bool wp_shape_read(const wp_document *doc, const wp_image_desc *desc, wp_shape *out)
{
    const u8 *p;
    u32 len, pos = 0;

    if (desc == NULL || !WP_IMAGE_IS_DRAWING(desc)) return WP_FALSE;
    p = wp_strpool_get(&doc->strings, desc->drawing);
    len = desc->drawing.length;
    if (p == NULL || len > 40u) return WP_FALSE;   /* a pen, a brush, one shape */
    memset(out, 0, sizeof(*out));
    out->w = desc->display_width_twips;
    out->h = desc->display_height_twips;
    out->pen = PEN_HAIR;                   /* drawing.h's, until told */
    out->filled = 1;
    memset(out->fill_rgb, 255, 3);
    while (pos < len) {
        u8 op = p[pos++];
        const u8 *v = p + pos;
        u32 left = len - pos;

        if (op == WP_DRAW_PEN && left >= 6u) {
            i32 units = (i32)(((u16)v[1] << 8) | v[2]);
            out->pen = v[0] ? scaled(units, out->w, desc->width_px) : 0;
            if (v[0] && out->pen < PEN_HAIR) out->pen = PEN_HAIR;
            memcpy(out->pen_rgb, v + 3, 3);
            pos += 6u;
        } else if (op == WP_DRAW_BRUSH && left >= 4u) {
            out->filled = (u8)(v[0] > WP_DRAW_HATCH_LAST ? WP_DRAW_SOLID : v[0]);
            memcpy(out->fill_rgb, v + 1, 3);
            pos += 4u;
        } else if (op == WP_DRAW_LINE && left == 10u && rd16(v) == 2) {
            i32 x0 = rd16(v + 2), y0 = rd16(v + 4), x1 = rd16(v + 6), y1 = rd16(v + 8);
            out->kind = (u8)WP_SHAPE_LINE;
            out->way = (u8)(y0 == y1 ? WP_SHAPE_FLAT : x0 == x1 ? WP_SHAPE_UPRIGHT : 0);
            out->up = (u8)((x0 < x1) == (y0 > y1));
            return WP_TRUE;
        } else if ((op == WP_DRAW_RECT || op == WP_DRAW_ELLIPSE) && left == 8u) {
            out->kind = (u8)(op == WP_DRAW_RECT ? WP_SHAPE_BOX : WP_SHAPE_OVAL);
            return WP_TRUE;
        } else if (op == WP_DRAW_RRECT && left == 12u) {
            out->kind = (u8)WP_SHAPE_ROUND;
            out->corner = scaled(rd16(v + 8), out->w, desc->width_px);
            return WP_TRUE;
        } else {
            return WP_FALSE;
        }
    }
    return WP_FALSE;
}

wp_status wp_shape_desc(wp_document *doc, const wp_shape *s, wp_image_desc *out)
{
    wp_drawing_builder b;
    i32 w = s->w, h = s->h, in = s->pen / 2, least;
    i16 v[6];
    wp_status st;
    u16 i;

    if (w > SHAPE_MOST) w = SHAPE_MOST;
    if (h > SHAPE_MOST) h = SHAPE_MOST;
    if (w < SHAPE_LEAST) w = SHAPE_LEAST;
    if (h < SHAPE_LEAST) h = SHAPE_LEAST;
    least = w < h ? w : h;
    if (in > least / 4) in = least / 4;    /* the line inside the box */
    v[0] = (i16)in;
    v[1] = (i16)in;
    v[2] = (i16)(w - in);
    v[3] = (i16)(h - in);

    wp_drawing_builder_init(&b);
    wp_drawing_pen(&b, (u8)(s->pen > 0), (u16)s->pen, s->pen_rgb[0], s->pen_rgb[1], s->pen_rgb[2]);
    wp_drawing_brush(&b, (u8)(s->kind == (u8)WP_SHAPE_LINE ? 0 : s->filled),
                     s->fill_rgb[0], s->fill_rgb[1], s->fill_rgb[2]);
    if (s->kind == (u8)WP_SHAPE_LINE) {
        if (s->up) { v[1] = (i16)(h - in); v[3] = (i16)in; }
        if (s->way == WP_SHAPE_FLAT) v[1] = v[3] = (i16)(h / 2);
        if (s->way == WP_SHAPE_UPRIGHT) v[0] = v[2] = (i16)(w / 2);
        wp_drawing_poly(&b, (u8)WP_DRAW_LINE, v, 2);
    } else if (s->kind == (u8)WP_SHAPE_ROUND) {
        i32 corner = s->corner > 0 ? s->corner : SHAPE_CORNER;
        if (corner > least) corner = least;
        v[4] = v[5] = (i16)corner;
        wp_drawing_shape(&b, (u8)WP_DRAW_RRECT, v);
    } else {
        wp_drawing_shape(&b, (u8)(s->kind == (u8)WP_SHAPE_BOX ? WP_DRAW_RECT : WP_DRAW_ELLIPSE), v);
    }
    st = b.error;
    memset(out, 0, sizeof(*out));
    out->width_px = out->display_width_twips = w;
    out->height_px = out->display_height_twips = h;
    /* The same shape drawn before keeps its place in the pool. */
    for (i = 1; st == WP_OK && i < doc->image_count; i++) {
        const wp_image_desc *d = &doc->images[i];
        if (d->drawing.length == b.length && d->width_px == w && d->height_px == h &&
            memcmp(wp_strpool_get(&doc->strings, d->drawing), b.bytes, b.length) == 0) {
            out->drawing = d->drawing;
            break;
        }
    }
    if (st == WP_OK && out->drawing.length == 0)
        st = wp_strpool_append(&doc->strings, b.bytes, b.length, &out->drawing);
    wp_drawing_builder_free(&b);
    return st;
}

/* A shape's fill as wp_draw_set_pattern says it, and back. */
static i32 fill_of(const wp_shape *s)
{
    return s->filled == 0 ? -1 : s->filled >= WP_DRAW_HATCH ? WP_FILL_HATCH(s->filled) : s->fill_rgb[1];
}

static void set_fill(wp_shape *s, i32 fill)
{
    wp_bool hatched = (wp_bool)(fill >= WP_FILL_HATCH(0));
    s->filled = (u8)(fill < 0 ? 0 : hatched ? fill - WP_FILL_HATCH(0) : WP_DRAW_SOLID);
    s->fill_rgb[0] = s->fill_rgb[1] = s->fill_rgb[2] = (u8)(fill < 0 ? 255 : hatched ? 0 : fill);
}

/* ---- Under the mouse ------------------------------------------------- */

wp_bool wp_shape_hit(const wp_document *doc, const wp_image_desc *desc, i32 x, i32 y, i32 slop)
{
    wp_shape s;
    i32 reach;

    if (!wp_shape_read(doc, desc, &s)) return WP_TRUE;
    reach = slop + s.pen;
    if (s.kind == (u8)WP_SHAPE_LINE) {
        i32 at;
        if (s.way == WP_SHAPE_FLAT) at = y - s.h / 2;
        else if (s.way == WP_SHAPE_UPRIGHT) at = x - s.w / 2;
        else if (s.w >= s.h) {   /* how far above or below it, or beside a steep one */
            at = s.w > 0 ? ((x / 4) * (s.h / 4)) / (s.w / 16 > 0 ? s.w / 16 : 1) : 0;
            at = y - (s.up ? s.h - at : at);
        } else {
            at = ((y / 4) * (s.w / 4)) / (s.h / 16 > 0 ? s.h / 16 : 1);
            at = x - (s.up ? s.w - at : at);
        }
        return (wp_bool)(at <= reach && at >= -reach);
    }
    if (s.filled) return WP_TRUE;
    if (s.kind == (u8)WP_SHAPE_OVAL) {
        /* Between the oval a little larger and the one a little smaller. */
        i32 rx = s.w / 2, ry = s.h / 2, k;
        i32 d[2];
        for (k = 0; k < 2; k++) {
            i32 a = k == 0 ? rx + reach : rx - reach, b = k == 0 ? ry + reach : ry - reach, u, v;
            if (a <= 0 || b <= 0) { d[k] = 0x7FFFFFFFL; continue; }
            u = ((x - rx) * 1024L) / a;
            v = ((y - ry) * 1024L) / b;
            if (u < 0) u = -u;
            if (v < 0) v = -v;
            if (u > 4096) u = 4096;
            if (v > 4096) v = 4096;
            d[k] = u * u + v * v;
        }
        return (wp_bool)(d[0] <= 1024L * 1024L && d[1] >= 1024L * 1024L);
    }
    return (wp_bool)(x <= reach || y <= reach || x >= s.w - reach || y >= s.h - reach);
}

/* ---- Drawing one ----------------------------------------------------- */

wp_bool wp_draw_armed(void) { return g_armed; }
wp_shape_kind wp_draw_tool(void) { return (wp_shape_kind)g_tool; }

void wp_draw_arm(wp_shape_kind kind)
{
    g_tool = (u8)kind;
    g_armed = WP_TRUE;
}

wp_bool wp_draw_choose(wp_app_ctx *ctx)
{
    static const char *const labels[] = { "Line", "Box", "Rounded Box", "Oval" };
    u32 picked = 0;

    g_armed = WP_FALSE;   /* cancelled, it is put away */
    if (!wp_action_choose(ctx, "Draw, by dragging on the page", labels, 4, g_tool, &picked)) return WP_FALSE;
    wp_draw_arm((wp_shape_kind)picked);
    return WP_TRUE;
}

/* Where in the document a shape on canvas page `page` goes: a frame is on
   the page of the text it follows, so before the first ordinary
   paragraph that follows some of that page's text -- never inside a
   table, or between a paragraph and its notes. After the section's last
   paragraph, or before the document's first, where there is no such. */
wp_bool wp_draw_anchor(wp_app_ctx *ctx, u32 page, u32 *si_out, u32 *pi_out)
{
    u32 si = ctx->canvas.pages[page].section, s, i, now = 0;
    const wp_section *sec;
    wp_bool end = WP_FALSE;

    if (si >= ctx->doc->section_count) return WP_FALSE;
    for (s = 0; s <= si; s++) {
        sec = &ctx->doc->sections[s];
        for (i = 0; i <= sec->para_count; i++) {
            const wp_paragraph *next = i < sec->para_count ? &sec->paras[i] : NULL;
            const wp_paragraph_layout *l;
            if (s == si && i > 0 && now == page) {
                const wp_paragraph *prev = &sec->paras[i - 1];
                *si_out = si;
                *pi_out = i;
                if (next == NULL) { end = WP_TRUE; break; }
                if (next->frame == 0 && next->note == 0 && !(prev->trow != 0 && next->trow != 0)) return WP_TRUE;
            }
            if (next == NULL) break;
            l = (const wp_paragraph_layout *)next->layout;
            if (l != NULL && l->line_count > 0 && next->frame == 0 && next->note == 0)
                now = l->lines[l->line_count - 1].page;
        }
    }
    if (page == 0) {   /* one paragraph: before it, so its end is still the document's */
        *si_out = *pi_out = 0;
        return WP_TRUE;
    }
    return end;
}

wp_bool wp_draw_place(wp_app_ctx *ctx, u32 page, i32 x0, i32 y0, i32 x1, i32 y1)
{
    const wp_pagecanvas *c = &ctx->canvas;
    const wp_section *sec;
    wp_shape s;
    wp_image_desc desc;
    wp_frame_desc fd;
    wp_frame frame = 0;
    wp_pos at;
    wp_status st;
    i32 x, y;
    u32 si = 0, pi = 0;

    g_armed = WP_FALSE;
    if (page >= c->page_count) return WP_FALSE;
    if (!wp_draw_anchor(ctx, page, &si, &pi)) {
        wp_action_tell(ctx, "One paragraph fills this page: break it to draw here");
        return WP_FALSE;
    }
    sec = &ctx->doc->sections[si];
    x0 = sec->margin_left + wp_pagecanvas_snap(c, x0 - sec->margin_left);
    x1 = sec->margin_left + wp_pagecanvas_snap(c, x1 - sec->margin_left);
    y0 = sec->margin_top + wp_pagecanvas_snap(c, y0 - sec->margin_top);
    y1 = sec->margin_top + wp_pagecanvas_snap(c, y1 - sec->margin_top);

    memset(&s, 0, sizeof(s));
    s.kind = g_tool;
    s.pen = g_pen;
    set_fill(&s, g_fill);
    s.up = (u8)((x0 < x1) == (y0 > y1));
    x = x0 < x1 ? x0 : x1;
    y = y0 < y1 ? y0 : y1;
    s.w = x0 < x1 ? x1 - x0 : x0 - x1;
    s.h = y0 < y1 ? y1 - y0 : y0 - y1;
    if (s.kind == (u8)WP_SHAPE_LINE) {
        /* A line, always seen; nearly straight, meant straight: its box
           is then as deep as there is to pick up, the line down its middle. */
        if (s.pen <= 0) s.pen = PEN_HAIR;
        if (s.h <= s.w / 24 || s.h < 30) {
            s.way = WP_SHAPE_FLAT;
            s.h = s.pen > SHAPE_LEAST ? s.pen : SHAPE_LEAST;
            y = y0 - s.h / 2;
        } else if (s.w <= s.h / 24 || s.w < 30) {
            s.way = WP_SHAPE_UPRIGHT;
            s.w = s.pen > SHAPE_LEAST ? s.pen : SHAPE_LEAST;
            x = x0 - s.w / 2;
        }
    }
    if (s.w < SHAPE_LEAST) s.w = SHAPE_LEAST;
    if (s.h < SHAPE_LEAST) s.h = SHAPE_LEAST;
    if (s.w > sec->page_width) s.w = sec->page_width;
    if (s.h > sec->page_height) s.h = sec->page_height;
    if (x > sec->page_width - s.w) x = sec->page_width - s.w;
    if (y > sec->page_height - s.h) y = sec->page_height - s.h;

    memset(&fd, 0, sizeof(fd));
    fd.x = x > 0 ? x : 0;
    fd.y = y > 0 ? y : 0;
    fd.w = s.w;
    fd.xref = (u8)WP_FRAME_X_PAGE;
    fd.yref = (u8)WP_FRAME_Y_PAGE;
    fd.behind = 1;                       /* the words over a shape are read, not hidden */
    st = wp_shape_desc(ctx->doc, &s, &desc);
    if (st == WP_OK) st = wp_document_frame_find_or_add(ctx->doc, &fd, &frame);
    if (st == WP_OK) st = wp_edit_add_image(ctx->doc, ctx->journal, si, pi, &desc, frame);
    if (st != WP_OK) {
        wp_action_tell(ctx, "Not enough memory to draw that");
        return WP_FALSE;
    }
    memset(&at, 0, sizeof(at));
    at.section = si;
    at.paragraph = pi;
    wp_keymap_click(ctx, at, WP_FALSE);  /* selected */
    return WP_TRUE;
}

/* ---- Its line and fill ----------------------------------------------- */

static wp_bool chosen_shape(wp_app_ctx *ctx, wp_shape *s)
{
    const wp_pos *cur = wp_keymap_cursor(ctx);
    const wp_section *sec;

    if (cur->section >= ctx->doc->section_count) return WP_FALSE;
    sec = &ctx->doc->sections[cur->section];
    if (cur->paragraph >= sec->para_count || sec->paras[cur->paragraph].kind != (u8)WP_PARA_IMAGE) return WP_FALSE;
    return wp_shape_read(ctx->doc, wp_document_image_get(ctx->doc, sec->paras[cur->paragraph].image), s);
}

wp_bool wp_draw_set_pattern(wp_app_ctx *ctx, i32 pen, i32 fill)
{
    const wp_pos *cur = wp_keymap_cursor(ctx);
    wp_shape s;
    wp_image_desc desc;
    wp_status st;

    if (pen <= 0 && fill < 0) pen = PEN_HAIR;   /* neither would be nothing at all */
    g_pen = pen;
    g_fill = fill;
    if (!chosen_shape(ctx, &s)) return WP_FALSE;
    s.pen = pen > 0 ? pen : s.kind == (u8)WP_SHAPE_LINE ? PEN_HAIR : 0;
    set_fill(&s, fill);
    st = wp_shape_desc(ctx->doc, &s, &desc);
    if (st == WP_OK) {
        const wp_image_desc *old = wp_document_image_get(ctx->doc,
            ctx->doc->sections[cur->section].paras[cur->paragraph].image);
        desc.hidden = old->hidden;
        desc.source_name = old->source_name;
        st = wp_edit_set_image(ctx->doc, ctx->journal, cur->section, cur->paragraph, &desc);
    }
    if (st != WP_OK) wp_action_tell(ctx, "Not enough memory to change that");
    return (wp_bool)(st == WP_OK);
}

void wp_draw_pattern(wp_app_ctx *ctx)
{
    static const char *const lines[] = { "No line", "Hairline", "1 point", "2 points", "4 points", "8 points" };
    static const i32 pens[] = { 0, PEN_HAIR, 20, 40, 80, 160 };
    static const char *const fills[] = { "No fill", "White", "Light grey", "Grey", "Dark grey", "Black",
                                         "Hatched..." };
    static const i32 greys[] = { -1, 255, 192, 128, 64, 0 };
    static const char *const hatches[] = { "Lines across", "Lines down", "Falling lines \\\\\\",
                                           "Rising lines ///", "Squares", "Diamonds" };
    i32 pen = g_pen, now = g_fill;
    u32 line = 0, fill = 0, hatch = 0, i;
    wp_shape s;
    wp_bool one = chosen_shape(ctx, &s);

    if (one) {
        pen = s.pen;
        now = fill_of(&s);
    }
    for (i = 0; i < 6; i++) {
        if (pen >= pens[i]) line = i;
        if (now >= 0 && i > 0 && now <= greys[i]) fill = i;
    }
    if (now >= WP_FILL_HATCH(WP_DRAW_HATCH)) {
        fill = 6;
        hatch = (u32)(now - WP_FILL_HATCH(WP_DRAW_HATCH));
    }
    if (!wp_action_choose(ctx, one ? "The shape's line" : "Line", lines, 6, line, &line)) return;
    if (!one || s.kind != (u8)WP_SHAPE_LINE) {
        if (!wp_action_choose(ctx, one ? "The shape's fill" : "Fill", fills, 7, fill, &fill)) return;
        if (fill == 6 && !wp_action_choose(ctx, "Hatched with", hatches, 6, hatch, &hatch)) return;
    }
    (void)wp_draw_set_pattern(ctx, pens[line], fill == 6 ? WP_FILL_HATCH(WP_DRAW_HATCH + (i32)hatch) : greys[fill]);
}
