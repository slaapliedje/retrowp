/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "picdrag.h"
#include "actions.h"
#include "keymap.h"
#include "drawshape.h"
#include <string.h>

#define PD_HANDLE 7   /* a handle's side, pixels */
#define PD_SLOP   3   /* a press may wander this far and be a click */

/* The picture the caret is on, where it lies on the canvas. */
static wp_bool selected(wp_app_ctx *ctx, wp_pagecanvas_picture *pic, u32 *si, u32 *pi)
{
    const wp_pos *cur;

    if (!ctx->doc_loaded || !ctx->page_view) return WP_FALSE;
    cur = wp_keymap_cursor(ctx);
    *si = cur->section;
    *pi = cur->paragraph;
    return wp_pagecanvas_picture_rect(&ctx->canvas, ctx->doc, *si, *pi, pic);
}

/* Handle k (WP_PICDRAG_WIDTH ...): its centre. */
static void handle_at(const wp_pagecanvas_picture *p, int k, i32 *x, i32 *y)
{
    *x = k == WP_PICDRAG_HEIGHT ? p->cx + p->cw / 2 : p->cx + p->cw - 1;
    *y = k == WP_PICDRAG_WIDTH ? p->cy + p->ch / 2 : p->cy + p->ch - 1;
}

wp_bool wp_picdrag_begin(wp_app_ctx *ctx, i32 cx, i32 cy, wp_picdrag *d)
{
    u32 si, pi;
    int k, kind = -1;

    memset(d, 0, sizeof(*d));
    if (!ctx->doc_loaded || !ctx->page_view) return WP_FALSE;
    if (wp_draw_armed()) {
        for (pi = 0; pi < ctx->canvas.page_count; pi++) {
            if (!wp_pagecanvas_page_rect(&ctx->canvas, pi, &d->x, &d->y, &d->w, &d->h) ||
                cx < d->x || cx >= d->x + d->w || cy < d->y || cy >= d->y + d->h) continue;
            d->kind = (u8)WP_PICDRAG_DRAW;
            d->section = pi;
            d->press_x = d->nx = cx;
            d->press_y = d->ny = cy;
            return WP_TRUE;
        }
        return WP_FALSE;   /* off the paper */
    }
    if (selected(ctx, &d->pic, &si, &pi)) {
        /* The corner first: on a small picture they lie close. */
        for (k = WP_PICDRAG_BOTH; k >= WP_PICDRAG_WIDTH; k--) {
            i32 hx, hy;
            handle_at(&d->pic, k, &hx, &hy);
            if (cx >= hx - PD_HANDLE / 2 - 1 && cx <= hx + PD_HANDLE / 2 + 1 &&
                cy >= hy - PD_HANDLE / 2 - 1 && cy <= hy + PD_HANDLE / 2 + 1) { kind = k; break; }
        }
    }
    if (kind < 0) {
        wp_pos at;
        if (!wp_pagecanvas_picture_at(&ctx->canvas, ctx->doc, cx, cy, &si, &pi) ||
            !wp_pagecanvas_picture_rect(&ctx->canvas, ctx->doc, si, pi, &d->pic)) return WP_FALSE;
        memset(&at, 0, sizeof(at));
        at.section = si;
        at.paragraph = pi;
        wp_keymap_click(ctx, at, WP_FALSE);
        kind = WP_PICDRAG_MOVE;
    }
    d->kind = (u8)kind;
    d->section = si;
    d->paragraph = pi;
    d->press_x = cx;
    d->press_y = cy;
    d->x = d->nx = d->pic.cx;
    d->y = d->ny = d->pic.cy;
    d->w = d->nw = d->pic.cw;
    d->h = d->nh = d->pic.ch;
    return WP_TRUE;
}

static void outline(const wp_picdrag *d, wp_pagecanvas_rect_fn invert, void *user)
{
    if (d->kind == (u8)WP_PICDRAG_DRAW) {
        i32 x0 = d->press_x, y0 = d->press_y, x1 = d->nx, y1 = d->ny;
        if (wp_draw_tool() == WP_SHAPE_LINE) {
            /* Dots along it: there is only a rectangle to draw with. */
            i32 n = x1 > x0 ? x1 - x0 : x0 - x1, m = y1 > y0 ? y1 - y0 : y0 - y1, k;
            if (m > n) n = m;
            n = n / 6 + 1;
            if (n > 60) n = 60;
            for (k = 0; k <= n; k++) invert(user, x0 + ((x1 - x0) * k) / n, y0 + ((y1 - y0) * k) / n, 2, 2);
            return;
        }
        if (x1 < x0) { x0 = d->nx; x1 = d->press_x; }
        if (y1 < y0) { y0 = d->ny; y1 = d->press_y; }
        invert(user, x0, y0, x1 - x0 + 1, 1);
        if (y1 > y0) invert(user, x0, y1, x1 - x0 + 1, 1);
        if (y1 > y0 + 1) {
            invert(user, x0, y0 + 1, 1, y1 - y0 - 1);
            if (x1 > x0) invert(user, x1, y0 + 1, 1, y1 - y0 - 1);
        }
        return;
    }
    if (d->nw < 3 || d->nh < 3) { invert(user, d->nx, d->ny, d->nw, d->nh); return; }
    invert(user, d->nx, d->ny, d->nw, 1);
    invert(user, d->nx, d->ny + d->nh - 1, d->nw, 1);
    invert(user, d->nx, d->ny + 1, 1, d->nh - 2);
    invert(user, d->nx + d->nw - 1, d->ny + 1, 1, d->nh - 2);
}

void wp_picdrag_move(wp_app_ctx *ctx, wp_picdrag *d, i32 cx, i32 cy,
                     wp_pagecanvas_rect_fn invert, void *user)
{
    i32 dx = cx - d->press_x, dy = cy - d->press_y;
    i32 nx = d->x, ny = d->y, nw = d->w, nh = d->h;

    WP_UNUSED(ctx);
    if (!d->moved && dx <= PD_SLOP && dx >= -PD_SLOP && dy <= PD_SLOP && dy >= -PD_SLOP) return;
    /* A table's or a note's picture stays where its text is. */
    if (d->kind == (u8)WP_PICDRAG_MOVE && !d->pic.movable) return;
    d->moved = WP_TRUE;
    if (d->kind == (u8)WP_PICDRAG_DRAW) {   /* to where the mouse is, on its page */
        nx = cx < d->x ? d->x : cx >= d->x + d->w ? d->x + d->w - 1 : cx;
        ny = cy < d->y ? d->y : cy >= d->y + d->h ? d->y + d->h - 1 : cy;
        nw = d->nw;
        nh = d->nh;
    } else if (d->kind == (u8)WP_PICDRAG_MOVE) {
        nx += dx;
        ny += dy;
    } else if (d->kind == (u8)WP_PICDRAG_WIDTH) {
        nw += dx;
    } else if (d->kind == (u8)WP_PICDRAG_HEIGHT) {
        nh += dy;
    } else {
        /* In proportion, by whichever way it was pulled further. */
        i32 by_h = d->h > 0 ? (dy * d->w) / d->h : 0;
        i32 g = (dx < 0 ? -dx : dx) >= (by_h < 0 ? -by_h : by_h) ? dx : by_h;
        nw += g;
        if (nw < 2) nw = 2;
        nh = d->w > 0 ? (nw * d->h) / d->w : nh;
    }
    if (d->kind != (u8)WP_PICDRAG_DRAW) {
        if (nw < 2) nw = 2;
        if (nh < 2) nh = 2;
    }
    if (d->shown && nx == d->nx && ny == d->ny && nw == d->nw && nh == d->nh) return;
    if (d->shown) outline(d, invert, user);
    d->nx = nx;
    d->ny = ny;
    d->nw = nw;
    d->nh = nh;
    outline(d, invert, user);
    d->shown = WP_TRUE;
}

wp_bool wp_picdrag_end(wp_app_ctx *ctx, wp_picdrag *d, wp_pagecanvas_rect_fn invert, void *user)
{
    const wp_pagecanvas *c = &ctx->canvas;
    const wp_section *sec;

    if (d->shown) outline(d, invert, user);
    d->shown = WP_FALSE;
    if (d->cancelled) return WP_FALSE;
    if (d->kind == (u8)WP_PICDRAG_DRAW) {
        i32 x0 = wp_pagecanvas_tx(c, d->press_x - d->x), y0 = wp_pagecanvas_ty(c, d->press_y - d->y);
        /* A click, not a drag: a shape of a size to start from. */
        i32 x1 = d->moved ? wp_pagecanvas_tx(c, d->nx - d->x) : x0 + 2160;
        i32 y1 = d->moved ? wp_pagecanvas_ty(c, d->ny - d->y) : wp_draw_tool() == WP_SHAPE_LINE ? y0 : y0 + 1440;
        return wp_draw_place(ctx, d->section, x0, y0, x1, y1);
    }
    if (!d->moved || d->section >= ctx->doc->section_count) return WP_FALSE;
    sec = &ctx->doc->sections[d->section];
    if (d->kind == (u8)WP_PICDRAG_MOVE) {
        /* Its box's corner, moved as far as the picture was; the grid
           is counted from the margins. */
        i32 x = d->pic.box_x + wp_pagecanvas_tx(c, d->nx - d->x);
        i32 y = d->pic.box_y + wp_pagecanvas_ty(c, d->ny - d->y);
        i32 mx = d->nx + d->nw / 2, my = d->ny + d->nh / 2;
        i32 px = 0, py = 0, pw = 0, ph = 0, qx = 0, qy = 0;
        u32 p;
        /* Its middle over another page's paper: it goes there. */
        for (p = 0; p < c->page_count; p++) {
            if (p == d->pic.page || !wp_pagecanvas_page_rect(c, p, &px, &py, &pw, &ph) ||
                mx < px || mx >= px + pw || my < py || my >= py + ph) continue;
            (void)wp_pagecanvas_page_rect(c, d->pic.page, &qx, &qy, &pw, &ph);
            sec = &ctx->doc->sections[c->pages[p].section];
            /* From that paper's corner, as it lay from its own. */
            x = d->pic.box_x + wp_pagecanvas_tx(c, (d->nx - px) - (d->x - qx));
            y = d->pic.box_y + wp_pagecanvas_ty(c, (d->ny - py) - (d->y - qy));
            x = sec->margin_left + wp_pagecanvas_snap(c, x - sec->margin_left);
            y = sec->margin_top + wp_pagecanvas_snap(c, y - sec->margin_top);
            return wp_action_picture_to_page(ctx, d->section, d->paragraph, p, x, y);
        }
        x = sec->margin_left + wp_pagecanvas_snap(c, x - sec->margin_left);
        y = sec->margin_top + wp_pagecanvas_snap(c, y - sec->margin_top);
        return wp_action_picture_place(ctx, d->section, d->paragraph, x, y);
    }
    {
        i32 w = d->pic.w, h = d->pic.h;
        if (d->kind != (u8)WP_PICDRAG_HEIGHT) w = wp_pagecanvas_snap(c, w + wp_pagecanvas_tx(c, d->nw - d->w));
        if (d->kind == (u8)WP_PICDRAG_HEIGHT) h = wp_pagecanvas_snap(c, h + wp_pagecanvas_ty(c, d->nh - d->h));
        /* From the size it had, not the pixels', which round. */
        if (d->kind == (u8)WP_PICDRAG_BOTH && d->pic.w > 0) h = 0;
        return wp_action_picture_size(ctx, d->section, d->paragraph, w, h);
    }
}

/* A black (or white) rectangle, inside the clip. */
static void box(plat_gc *gc, i32 x, i32 y, i32 w, i32 h, i32 cx, i32 cy, i32 cw, i32 ch, u8 v)
{
    i32 x1 = x + w, y1 = y + h;
    if (x < cx) x = cx;
    if (y < cy) y = cy;
    if (x1 > cx + cw) x1 = cx + cw;
    if (y1 > cy + ch) y1 = cy + ch;
    if (x1 > x && y1 > y) (void)plat_fill_rect(gc, x, y, x1 - x, y1 - y, v, v, v);
}

void wp_picdrag_paint(wp_app_ctx *ctx, plat_gc *gc, i32 win_x, i32 win_y,
                      i32 clip_x, i32 clip_y, i32 clip_w, i32 clip_h)
{
    wp_pagecanvas_picture p;
    u32 si, pi;
    i32 x, y;
    int k;

    if (!selected(ctx, &p, &si, &pi)) return;
    x = win_x + p.cx - ctx->canvas.scroll_x;
    y = win_y + p.cy - ctx->canvas.scroll_y;
    box(gc, x, y, p.cw, 1, clip_x, clip_y, clip_w, clip_h, 0);
    box(gc, x, y + p.ch - 1, p.cw, 1, clip_x, clip_y, clip_w, clip_h, 0);
    box(gc, x, y, 1, p.ch, clip_x, clip_y, clip_w, clip_h, 0);
    box(gc, x + p.cw - 1, y, 1, p.ch, clip_x, clip_y, clip_w, clip_h, 0);
    for (k = WP_PICDRAG_WIDTH; k <= WP_PICDRAG_BOTH; k++) {
        i32 hx, hy;
        handle_at(&p, k, &hx, &hy);
        hx += win_x - ctx->canvas.scroll_x - PD_HANDLE / 2;
        hy += win_y - ctx->canvas.scroll_y - PD_HANDLE / 2;
        /* Black in white, so it shows on a dark picture too. */
        box(gc, hx - 1, hy - 1, PD_HANDLE + 2, PD_HANDLE + 2, clip_x, clip_y, clip_w, clip_h, 255);
        box(gc, hx, hy, PD_HANDLE, PD_HANDLE, clip_x, clip_y, clip_w, clip_h, 0);
    }
}
