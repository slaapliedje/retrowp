/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include <string.h>
#include "devout.h"
#include "drawpaint.h"
#include "drawing.h"
#include "pageprint.h"
#include "pageview.h"
#include "layout.h"
#include "strpool.h"
#include "paraborder.h"
#include "marginline.h"

static void mark_all_dirty(wp_document *doc)
{
    u32 si, pi;

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);
        for (pi = 0; pi < sec->para_count; pi++) {
            wp_section_paragraph_get(sec, pi)->layout_dirty = WP_TRUE;
        }
    }
}

/* Where a paper position lands on the device: the paper centred on the
   printable area (pageprint.h). */
typedef struct {
    const wp_page_device *dev;
    i32 off_x, off_y;   /* device pixels from the paper's corner to the printable area's */
    i32 org_x, org_y;   /* where the paper's corner is on the device (a page on a screen) */
    i32 zoom;           /* percent: a screen's page view at its zoom; 100 on paper */
    wp_bool screen;     /* a screen's page view (wp_pageprint_page): text in its colours */
    i32 clip_y0, clip_y1;   /* a screen's: only what lies inside is drawn (outside_clip) */
} page_frame;

/* The zoom in force, for the conversions handed to the border and
   drawing painters, which take a bare twips->pixels function. One page
   is drawn at a time, so one zoom at a time. */
static const wp_page_device *g_zdev;
static i32 g_zoom = 100;
static i32 zx(i32 twips) { return g_zdev->x_px(g_zoom == 100 ? twips : (i32)(((long)twips * g_zoom) / 100L)); }
static i32 zy(i32 twips) { return g_zdev->y_px(g_zoom == 100 ? twips : (i32)(((long)twips * g_zoom) / 100L)); }

/* A face at the zoom: the style's size scaled, so a word drawn in it is
   about as wide on screen as the layout made it. Its measures, in
   twips at that size, come back through unzoom. */
static wp_status open_zoomed(wp_document *doc, const wp_char_style *cs, plat_font **out)
{
    wp_char_style z;
    if (g_zoom == 100) return wp_cstyle_font_open(doc, cs, out);
    z = *cs;
    z.size_twips = (i32)(((long)cs->size_twips * g_zoom) / 100L);
    if (z.size_twips < 20) z.size_twips = 20;
    return wp_cstyle_font_open(doc, &z, out);
}
static i32 unzoom(i32 twips) { return g_zoom == 100 ? twips : (i32)(((long)twips * 100L) / g_zoom); }
static i32 unzoom_ink(i32 ink) { return ink < 0 ? ink : unzoom(ink); }

/* At a zoom, where a word goes is measured in the face the layout
   measured it in, the style's own size: a screen without a face as small
   as the zoom asks opens a bigger one, and words advanced by its widths
   would run past their column. The zoomed face only draws. One page at
   a time, so one cached face. */
static plat_font *g_base_font;
static wp_cstyle g_base_style;
static i32 g_base_ascent;

static wp_bool base_open(wp_document *doc, wp_cstyle style)
{
    if (g_base_font == NULL || g_base_style != style) {
        const wp_char_style *cs = wp_document_cstyle_get(doc, style);
        plat_font_metrics fm;
        if (g_base_font != NULL) plat_font_close(g_base_font);
        g_base_font = NULL;
        if (cs == NULL || wp_cstyle_font_open(doc, cs, &g_base_font) != WP_OK) { g_base_font = NULL; return WP_FALSE; }
        g_base_style = style;
        g_base_ascent = plat_font_metrics_get(g_base_font, &fm) == WP_OK ? fm.ascent : -1;
    }
    return WP_TRUE;
}

static i32 base_width(wp_document *doc, wp_cstyle style, const u8 *bytes, u32 len)
{
    i32 w = 0;
    if (!base_open(doc, style)) return 0;
    (void)plat_measure_text(g_base_font, bytes, len, &w);
    return w;
}

/* Where a run's baseline goes below its text's top on a screen's page
   view: the ascent of the face the layout measured it in, so the text
   sits where the layout made room for it. The face drawing it may be
   bigger (a screen with no face as small as the zoom asks -- the ST at
   fit width) and its own ascent would hang the text low in its line, a
   table's labels low in their rows. -1: not known (draw by the face's). */
static i32 base_ascent(wp_document *doc, wp_cstyle style)
{
    return base_open(doc, style) ? g_base_ascent : -1;
}

/* A screen's page view measures its words for screenline.h as draw_line
   draws them: the layout's width in the base face, the screen's in the
   face at the zoom (unzoomed back to twips). A greeked line's words are
   bars their laid-out width, so they keep it. */
typedef struct {
    plat_font *font;
    wp_cstyle style;
    wp_bool have, greek;
    i32 text_height;   /* the line's (greeking is the drawing face's ascent + descent past 5/4 of it) */
} page_measure_fonts;

static wp_bool page_measure(void *user, wp_document *doc, u16 style, const u8 *utf8, u32 len,
                            i32 *paper_w, i32 *ink_w)
{
    page_measure_fonts *pf = (page_measure_fonts *)user;

    if (!pf->have || pf->style != style) {
        const wp_char_style *cs = wp_document_cstyle_get(doc, style);
        plat_font_metrics fm;
        wp_bool paper = plat_metrics_paper();

        if (pf->font != NULL) plat_font_close(pf->font);
        pf->font = NULL;
        pf->have = WP_FALSE;
        if (cs == NULL || open_zoomed(doc, cs, &pf->font) != WP_OK) { pf->font = NULL; return WP_FALSE; }
        plat_metrics_set_paper(WP_FALSE);
        pf->greek = (wp_bool)(plat_font_metrics_get(pf->font, &fm) == WP_OK &&
                              unzoom(fm.ascent) + unzoom(fm.descent) > (pf->text_height * 5) / 4);
        plat_metrics_set_paper(paper);
        pf->style = style;
        pf->have = WP_TRUE;
    }
    *paper_w = 0;
    if (g_zoom != 100) *paper_w = base_width(doc, style, utf8, len);
    else (void)plat_measure_text(pf->font, utf8, len, paper_w);
    *ink_w = -1;
    if (!pf->greek) {
        i32 ink = wp_dev_ink_twips(pf->font, utf8, len);
        if (ink >= 0) *ink_w = unzoom(ink);
    }
    return WP_TRUE;
}

static void page_screenline(wp_screenline *sl, wp_document *doc, wp_paragraph *para,
                            const wp_line *line, u8 align, i32 extra)
{
    page_measure_fonts pf;

    pf.font = NULL;
    pf.style = 0;
    pf.have = WP_FALSE;
    pf.greek = WP_FALSE;
    pf.text_height = line->text_height_twips;
    wp_screenline_build(sl, doc, para, line, align, extra, page_measure, &pf);
    if (pf.font != NULL) plat_font_close(pf.font);
}

void wp_pageprint_screenline(wp_document *doc, i32 zoom, wp_paragraph *para, const wp_line *line,
                             wp_bool last_line, wp_screenline *sl)
{
    const wp_para_style *pstyle = wp_document_pstyle_get(doc, para->style);
    u8 align = (pstyle != NULL) ? pstyle->align : WP_ALIGN_LEFT;
    i32 saved = g_zoom;

    g_zoom = zoom > 0 ? zoom : 100;
    page_screenline(sl, doc, para, line, align,
                    wp_justify_space_extra_twips(doc, para, line, align, last_line, line->avail_twips));
    g_zoom = saved;
}

/* The line draw_line is drawing, placed for a screen. */
static wp_screenline g_page_sl;

static void frame_for(page_frame *fr, const wp_page_device *dev, const wp_section *sec)
{
    fr->dev = dev;
    fr->org_x = fr->org_y = 0;
    fr->zoom = 100;
    fr->screen = WP_FALSE;
    fr->clip_y0 = -32000;
    fr->clip_y1 = 32000;
    g_zdev = dev;
    g_zoom = 100;
    fr->off_x = 0;
    fr->off_y = 0;
    if (dev->device_w_px > 0) {
        i32 d = dev->x_px(sec->page_width) - dev->device_w_px;
        if (d > 0) fr->off_x = d / 2;
    }
    if (dev->device_h_px > 0) {
        i32 d = dev->y_px(sec->page_height) - dev->device_h_px;
        if (d > 0) fr->off_y = d / 2;
    }
}

static i32 at_x(const page_frame *fr, i32 twips) { return fr->org_x + zx(twips) - fr->off_x; }
static i32 at_y(const page_frame *fr, i32 twips) { return fr->org_y + zy(twips) - fr->off_y; }

/* Whether what stands from y0 to y1 (device pixels) is left undrawn: out
   of the rectangle altogether, or partly where the gc would not cut it. */
static wp_bool outside_clip(const page_frame *fr, i32 y0, i32 y1)
{
    if (fr->dev->clips) return (wp_bool)(y1 < fr->clip_y0 || y0 > fr->clip_y1);
    return (wp_bool)(y0 < fr->clip_y0 || y1 > fr->clip_y1);
}

/* A part's font and its metrics at paper size; WP_FALSE, nothing open, on failure. */
static wp_bool open_margin_part(wp_document *doc, wp_cstyle style, const wp_char_style **cs,
                                plat_font **font, plat_font_metrics *fm)
{
    *cs = wp_document_cstyle_get(doc, style != 0 ? style : doc->default_cstyle);
    if (*cs == NULL || open_zoomed(doc, *cs, font) != WP_OK) return WP_FALSE;
    if (plat_font_metrics_get(*font, fm) != WP_OK) { plat_font_close(*font); return WP_FALSE; }
    fm->ascent = unzoom(fm->ascent);
    fm->descent = unzoom(fm->descent);
    return WP_TRUE;
}

/* The header or footer, each part in its own style and all on one
   baseline, where the section puts it: the middle of the margin unless it
   says how far from the paper's edge. */
static void draw_margin_text(wp_document *doc, const page_frame *fr, const wp_section *sec,
                             wp_bool header, u32 page_no)
{
    wp_span span = header ? sec->header : sec->footer;
    const wp_cstyle *style = header ? sec->header_style : sec->footer_style;
    const u8 *text;
    const wp_char_style *cs;
    plat_font *font = NULL;
    plat_font_metrics fm;
    u32 parts, i, pos = 0;
    i32 left, right, baseline, ascent = 0, descent = 0;

    if (span.length == 0) return;
    text = wp_strpool_get(&doc->strings, span);
    if (text == NULL) return;
    parts = wp_margin_parts(text, span.length);
    for (i = 0; i < parts; i++) {   /* the tallest part is the line's height */
        if (i > 0 && style[i] == style[i - 1]) continue;
        if (!open_margin_part(doc, style[i], &cs, &font, &fm)) return;
        plat_font_close(font);
        if (fm.ascent > ascent) ascent = fm.ascent;
        if (fm.descent > descent) descent = fm.descent;
    }

    left = sec->margin_left;
    right = sec->page_width - sec->margin_right;
    baseline = wp_section_margin_line_top(sec, header, ascent + descent) + ascent;
    if (outside_clip(fr, at_y(fr, baseline - ascent), at_y(fr, baseline + descent))) return;   /* off a screen's view */
    for (i = 0; i < parts; i++) {
        u8 buf[256];
        u32 n = wp_margin_part(text, span.length, &pos, (wp_bool)(i == 2), page_no, buf, sizeof(buf));
        i32 w = 0, x;
        /* One part is centred; two are left and right; three left, centre, right. */
        u32 where = (parts == 1) ? 1u : (parts == 2 && i == 1) ? 2u : i;

        if (n == 0) continue;
        if (!open_margin_part(doc, style[i], &cs, &font, &fm)) return;
        (void)plat_measure_text(font, buf, n, &w);
        w = unzoom(w);
        x = (where == 0) ? left : (where == 2) ? right - w : left + (right - left - w) / 2;
        (void)wp_dev_text(fr->dev->gc, font, doc, cs, at_x(fr, x), at_y(fr, baseline),
                          at_x(fr, x + w) - at_x(fr, x),
                          at_y(fr, baseline + fm.descent) - at_y(fr, baseline - fm.ascent),
                          buf, n, cs->color_r, cs->color_g, cs->color_b);
        plat_font_close(font);
    }
}

/* The page a section's first line is on, or (u32)-1 for a section with
   no lines laid out. */
static u32 section_first_page(const wp_section *sec)
{
    u32 pi;
    for (pi = 0; pi < sec->para_count; pi++) {
        const wp_paragraph_layout *layout = (const wp_paragraph_layout *)sec->paras[pi].layout;
        if (layout != NULL && layout->line_count > 0) return layout->lines[0].page;
    }
    return (u32)-1;
}

/* A page's header and footer -- none on a title page, the first of a
   section that asks for one. `page` counts from 0 as wp_line's does;
   page_no is the number shown for '#'. */
static void begin_page(wp_document *doc, const page_frame *fr, const wp_section *sec, u32 page, u32 page_no)
{
    if (sec->title_page && page == section_first_page(sec)) return;
    draw_margin_text(doc, fr, sec, WP_TRUE, page_no);
    draw_margin_text(doc, fr, sec, WP_FALSE, page_no);
}

/* A picture's frame, one device pixel wide. */
static void draw_frame(const page_frame *fr, i32 x, i32 y, i32 w, i32 h)
{
    i32 x0 = at_x(fr, x), y0 = at_y(fr, y);
    i32 x1 = at_x(fr, x + w), y1 = at_y(fr, y + h);
    plat_gc *gc = fr->dev->gc;

    (void)wp_dev_fill_rect(gc, x0, y0, x1 - x0, 1, 0, 0, 0);
    (void)wp_dev_fill_rect(gc, x0, y1 - 1, x1 - x0, 1, 0, 0, 0);
    (void)wp_dev_fill_rect(gc, x0, y0, 1, y1 - y0, 0, 0, 0);
    (void)wp_dev_fill_rect(gc, x1 - 1, y0, 1, y1 - y0, 0, 0, 0);
}

/* Rows of a picture drawn at a time: a band's worth of bits is all a
   picture costs, so a full-page one prints on a 1 MB ST. */
#define PRINT_BAND_ROWS 32

/* An ordered dither: a pixel prints black when its brightness is under
   its cell's threshold, so greys come out as even dot patterns. */
static const u8 g_bayer[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 }
};

/* A picture's pixels, scaled to its box at the device's resolution and
   dithered to black and white -- a printer has two colours, and a
   screen's palette pens are not a printer's -- drawn a band of rows at
   a time through plat_draw_mono. WP_FALSE (nothing drawn) when its
   pixels cannot be read or a buffer cannot be had. */
static wp_bool draw_picture(wp_document *doc, const page_frame *fr, const wp_image_desc *img,
                            i32 x, i32 y, i32 w, i32 h)
{
    char path[256];
    const u8 *path_bytes;
    plat_file *f;
    u32 row_bytes, size, got = 0, row_words;
    u8 *pixels;
    u16 *band, *src_x;
    u8 luma[16];
    i32 x0 = at_x(fr, x), y0 = at_y(fr, y);
    i32 dw = at_x(fr, x + w) - x0, dh = at_y(fr, y + h) - y0;
    i32 dx, by;
    u32 i;

    if (img->blob_path.length == 0 || img->blob_path.length >= sizeof(path)) return WP_FALSE;
    if (img->width_px <= 0 || img->height_px <= 0 || dw <= 0 || dh <= 0) return WP_FALSE;
    path_bytes = wp_strpool_get(&doc->strings, img->blob_path);
    if (path_bytes == NULL) return WP_FALSE;
    memcpy(path, path_bytes, img->blob_path.length);
    path[img->blob_path.length] = '\0';

    row_bytes = ((u32)img->width_px + 1u) / 2u;
    size = row_bytes * (u32)img->height_px;
    if (plat_file_open(path, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    pixels = (u8 *)mem_alloc(size);
    if (pixels == NULL || plat_file_read(f, pixels, size, &got) != WP_OK || got != size) {
        plat_file_close(f);
        if (pixels != NULL) mem_free(pixels);
        return WP_FALSE;
    }
    plat_file_close(f);

    row_words = ((u32)dw + 15u) / 16u;
    band = (u16 *)mem_alloc(row_words * PRINT_BAND_ROWS * (u32)sizeof(u16));
    src_x = (u16 *)mem_alloc((u32)dw * (u32)sizeof(u16));
    if (band == NULL || src_x == NULL) {
        if (band != NULL) mem_free(band);
        if (src_x != NULL) mem_free(src_x);
        mem_free(pixels);
        return WP_FALSE;
    }
    for (dx = 0; dx < dw; dx++) src_x[dx] = (u16)(((u32)dx * (u32)img->width_px) / (u32)dw);
    for (i = 0; i < 16; i++) {
        const u8 *c = img->palette[i < img->palette_count ? i : 0];
        luma[i] = (u8)(((u32)c[0] * 299u + (u32)c[1] * 587u + (u32)c[2] * 114u) / 1000u);
    }

    for (by = 0; by < dh; by += PRINT_BAND_ROWS) {
        i32 rows = (dh - by < PRINT_BAND_ROWS) ? dh - by : PRINT_BAND_ROWS, r;

        memset(band, 0, row_words * (u32)rows * (u32)sizeof(u16));
        for (r = 0; r < rows; r++) {
            i32 dy = by + r;
            const u8 *src = pixels + (((u32)dy * (u32)img->height_px) / (u32)dh) * row_bytes;
            u16 *out = band + (u32)r * row_words;
            const u8 *thr = g_bayer[dy & 3];

            for (dx = 0; dx < dw; dx++) {
                u16 sx = src_x[dx];
                u8 nib = (u8)((sx & 1u) ? (src[sx >> 1] & 0x0F) : (src[sx >> 1] >> 4));
                if (luma[nib] < (u8)(thr[dx & 3] * 16u + 8u)) {
                    out[dx >> 4] = (u16)(out[dx >> 4] | (0x8000u >> (dx & 15)));
                }
            }
        }
        if (fr->dev->draw_mono != NULL) {
            (void)fr->dev->draw_mono(fr->dev->gc, x0, y0 + by, dw, rows, band, row_words, 0, 0, 0);
        } else {
            (void)wp_dev_draw_mono(fr->dev->gc, x0, y0 + by, dw, rows, band, row_words, 0, 0, 0);
        }
    }
    mem_free(src_x);
    mem_free(band);
    mem_free(pixels);
    return WP_TRUE;
}

/* One line's text, the fragment walk every painter makes: a tab moves
   to its stop, a space widens by justify's extra, a word is drawn at
   its baseline. */
static void draw_line(wp_document *doc, const page_frame *fr, wp_paragraph *para,
                      const wp_line *line, wp_bool last_line, i32 left_twips, i32 top_twips,
                      plat_font **font, wp_cstyle *cached, wp_bool *have_font, i32 *ascent,
                      i32 *descent)
{
    const wp_para_style *pstyle = wp_document_pstyle_get(doc, para->style);
    u8 align = (pstyle != NULL) ? pstyle->align : WP_ALIGN_LEFT;
    i32 x = left_twips + line->x_twips;
    i32 text_top = top_twips + line->text_top_twips;
    i32 extra = wp_justify_space_extra_twips(doc, para, line, align, last_line, line->avail_twips);
    i32 x0 = x;   /* the line's origin, where screenline's x count from */
    u16 sl_k = 0;
    wp_line_fragment_iter iter;
    wp_line_fragment frag;

    /* On a screen, where its words go (screenline.h); on paper, where
       the layout put them. */
    if (fr->screen) page_screenline(&g_page_sl, doc, para, line, align, extra);
    else wp_screenline_reset(&g_page_sl);
    wp_line_fragment_iter_init(&iter, line);
    while (wp_line_next_fragment(doc, para, line, &iter, &frag)) {
        wp_run *run = wp_paragraph_run_get(para, (u16)frag.run_index);
        u32 len = frag.byte_end - frag.byte_start;
        const u8 *bytes;
        i32 w = 0;

        if (frag.is_tab) {
            /* Its leader (M30 T30.5), in the face of the text before it. */
            if (frag.leader != (u8)WP_LEADER_NONE && *have_font && *font != NULL) {
                u8 ch = wp_tab_leader_char(frag.leader);
                i32 cw = 0, start = 0;
                u32 n = 0;
                const u8 *fill;
                /* On screen the drawing face's own width (unzoomed),
                   since that is how far apart it draws them. */
                i32 ink = fr->screen ? unzoom_ink(wp_dev_ink_twips(*font, &ch, 1)) : -1;
                if (ink > 0) cw = ink;
                else if (g_zoom != 100) cw = base_width(doc, *cached, &ch, 1);
                else (void)plat_measure_text(*font, &ch, 1, &cw);
                fill = wp_tab_leader_fill(frag.leader, frag.tab_twips, cw, &n, &start);
                if (fill != NULL) {
                    const wp_char_style *tcs = wp_document_cstyle_get(doc, *cached);
                    i32 asc = wp_run_baseline_twips(line, (u16)(tcs != NULL ? tcs->flags : 0), *ascent);
                    u8 r = 0, g = 0, b = 0;
                    if (fr->screen && tcs != NULL) { r = tcs->color_r; g = tcs->color_g; b = tcs->color_b; }
                    (void)wp_dev_text(fr->dev->gc, *font, doc, tcs, at_x(fr, x + start), at_y(fr, text_top + asc),
                                      at_x(fr, x + start + (i32)n * cw) - at_x(fr, x + start),
                                      at_y(fr, text_top + asc + *descent) - at_y(fr, text_top),
                                      fill, n, r, g, b);
                }
            }
            x += frag.tab_twips;
            continue;
        }
        if (run == NULL) continue;
        bytes = wp_strpool_get(&doc->strings, run->text);
        if (bytes == NULL) continue;
        if (!*have_font || run->style != *cached) {
            const wp_char_style *cs = wp_document_cstyle_get(doc, run->style);
            plat_font_metrics fm;

            if (*font != NULL) {
                plat_font_close(*font);
                *font = NULL;
            }
            *have_font = WP_FALSE;
            if (cs != NULL && open_zoomed(doc, cs, font) == WP_OK) {
                /* On a screen, how big the drawing face really is -- with
                   paper metrics on (papermetrics.h) every face answers in
                   paper sizes, and greeking needs the glyphs' own. */
                wp_bool paper = plat_metrics_paper();
                wp_status mst;
                if (fr->screen) plat_metrics_set_paper(WP_FALSE);
                mst = plat_font_metrics_get(*font, &fm);
                if (fr->screen) plat_metrics_set_paper(paper);
                if (mst == WP_OK) {
                    *ascent = unzoom(fm.ascent);
                    *descent = unzoom(fm.descent);
                    *cached = run->style;
                    *have_font = WP_TRUE;
                } else {
                    plat_font_close(*font);
                    *font = NULL;
                }
            }
        }
        if (len == 0 || *font == NULL) continue;
        if (g_zoom != 100) {
            w = base_width(doc, run->style, bytes + frag.byte_start, len);
        } else {
            (void)plat_measure_text(*font, bytes + frag.byte_start, len, &w);
        }
        if (fr->screen && *ascent + *descent > (line->text_height_twips * 5) / 4) {
            /* Greeked: the screen has no face this small (the ST's own
               bitmap fonts stop at a size a page fitted to the window
               is well under), so a word that would overrun its line is
               a grey bar its laid-out width -- what DTP programs show
               for text too small to read. Paper is never greeked. */
            if (!frag.is_space) {
                i32 by = text_top + (line->text_height_twips * 2) / 5;
                i32 bh = at_y(fr, by + line->text_height_twips / 3) - at_y(fr, by);
                (void)wp_dev_fill_shade(fr->dev->gc, at_x(fr, x), at_y(fr, by), at_x(fr, x + w) - at_x(fr, x),
                                        bh > 0 ? bh : 1, 50);
            }
            x += w;
            if (frag.is_space) x += extra;
            continue;
        }
        if (!frag.is_space) {
            /* Black on paper (a mono printer would lose light text); the
               text's own colour on a screen's page view. */
            const wp_char_style *tcs = wp_document_cstyle_get(doc, run->style);
            u8 r = 0, g = 0, b = 0;
            i32 own = *ascent, asc, ink;
            if (fr->screen && tcs != NULL) { r = tcs->color_r; g = tcs->color_g; b = tcs->color_b; }
            if (fr->screen) {
                i32 ba = base_ascent(doc, run->style);
                if (ba >= 0) own = ba;
            }
            /* The line's one baseline (layout.h), whatever this run's size. */
            asc = wp_run_baseline_twips(line, (u16)(tcs != NULL ? tcs->flags : 0), own);
            /* On a screen, held to its laid-out width (devout.h), where
               screenline placed it. */
            {
                const wp_screen_word *sw = fr->screen ? wp_screenline_word(&g_page_sl, &sl_k, frag.run_index,
                                                                          frag.byte_start) : NULL;
                i32 dx = sw != NULL ? x0 + sw->screen_x : x;
                if (sw != NULL) ink = sw->ink_full;
                else ink = fr->screen ? unzoom_ink(wp_dev_ink_twips(*font, bytes + frag.byte_start, len)) : -1;
                (void)wp_dev_text_fit(fr->dev->gc, *font, doc, tcs,
                                      at_x(fr, dx), at_y(fr, text_top + asc), at_x(fr, dx + w) - at_x(fr, dx),
                                      at_y(fr, text_top + asc + *descent) - at_y(fr, text_top),
                                      ink >= 0 ? at_x(fr, dx + ink) - at_x(fr, dx) : 0,
                                      bytes + frag.byte_start, len, r, g, b);
            }
        }
        x += w;
        if (frag.is_space) x += extra;
    }
}

/* One line of page drawn: its row's rules, its border and shading, its
   picture or its text. Twips here; the device's conversion (and a
   screen's zoom) comes after. A table line sits at its row's top plus
   its offset, its cell's left edge in from the column's. */
static void draw_one(wp_document *doc, const page_frame *fr, wp_section *sec, u32 pi,
                     wp_paragraph *para, wp_paragraph_layout *layout, u32 li, i32 y,
                     plat_font **font, wp_cstyle *cached, wp_bool *have_font, i32 *ascent, i32 *descent)
{
    const wp_line *line = &layout->lines[li];
    i32 left = sec->margin_left + line->col_x_twips + line->cell_x0;   /* its column's, its cell's */

    if (line->flags & WP_LINE_ROW_FIRST) {
        wp_border_draw_row(fr->dev->gc, wp_document_trow_get(doc, para->trow), line->row_h_twips,
                           (wp_bool)(pi > 0 && sec->paras[pi - 1].trow != 0 && !line->page_start),
                           at_x(fr, sec->margin_left + line->col_x_twips), at_y(fr, y),
                           zx, zy, -32000, 32000);
    }
    {   /* the paragraph's border and shading, under its text */
        wp_border_slice bs;
        if (wp_line_border_slice(doc, para, line, (wp_bool)(li == 0),
                                 (wp_bool)(li == layout->line_count - 1),
                                 layout->wrap_twips, &bs)) {
            wp_border_draw_slice(fr->dev->gc, &bs, at_x(fr, left), at_y(fr, y),
                                 zx, zy, -32000, 32000);
        }
    }
    if (para->kind == (u8)WP_PARA_IMAGE) {
        const wp_image_desc *img = wp_document_image_get(doc, para->image);
        i32 px = left + line->x_twips, py = y + line->text_top_twips;

        /* A drawing at the printer's own resolution; a bitmap
           dithered to it; an outline where neither can be. */
        if (fr->dev->screen && img != NULL && img->hidden) {
            (void)wp_paint_hidden(fr->dev->gc, doc, img, at_x(fr, px), at_y(fr, py),
                                  at_x(fr, px + line->width_twips) - at_x(fr, px),
                                  at_y(fr, py + line->text_height_twips) - at_y(fr, py));
        } else if (img != NULL && WP_IMAGE_IS_DRAWING(img)) {
            (void)wp_paint_drawing(fr->dev->gc, doc, img, at_x(fr, px), at_y(fr, py),
                                   at_x(fr, px + line->width_twips) - at_x(fr, px),
                                   at_y(fr, py + line->text_height_twips) - at_y(fr, py));
        } else if (img == NULL ||
            !draw_picture(doc, fr, img, px, py, line->width_twips,
                          line->text_height_twips)) {
            draw_frame(fr, px, py, line->width_twips, line->text_height_twips);
        }
    } else {
        draw_line(doc, fr, para, line, (wp_bool)(li == layout->line_count - 1),
                  left, y, font, cached, have_font, ascent, descent);
    }
}

static i32 same_twips(i32 twips) { return twips; }

/* A line's place: section, paragraph, line. */
typedef struct { u32 si, pi, li; } line_at;

/* The first line at or after *at, its section and page; WP_FALSE past
   the last. */
static wp_bool first_line(wp_document *doc, line_at *at, wp_section **sec_out, u32 *page_out)
{
    for (; at->si < doc->section_count; at->si++, at->pi = 0, at->li = 0) {
        wp_section *sec = &doc->sections[at->si];
        for (; at->pi < sec->para_count; at->pi++, at->li = 0) {
            const wp_paragraph_layout *l = (const wp_paragraph_layout *)sec->paras[at->pi].layout;
            if (l == NULL || at->li >= l->line_count) continue;
            *sec_out = sec;
            *page_out = l->lines[at->li].page;
            return WP_TRUE;
        }
    }
    return WP_FALSE;
}

/* Page `page`'s lines from *at, which is its first: walked once per
   stacking pass (pageview.h), each pass drawing only its own -- frames
   behind the text, the text, frames in front. A page's lines are
   together in reading order: a frame's and a note's carry the page of
   the text before them. `clipped` draws only lines wholly inside the
   frame's clip (a toolkit that gives no clip -- MUI's -- would have
   them over the status line). Leaves *at past the page. */
static void draw_page(wp_document *doc, const page_frame *fr, u32 page, line_at *at, wp_bool clipped,
                      plat_font **font, wp_cstyle *cached, wp_bool *have_font, i32 *ascent, i32 *descent)
{
    wp_paint_passes passes;
    line_at end = *at;
    u16 pass;

    wp_paint_passes_init(doc, &passes);
    for (pass = 0; pass < passes.count; pass++) {
        u32 si = at->si, pi = at->pi, li = at->li;
        wp_line_walk walk;
        wp_bool started = WP_FALSE;

        for (; si < doc->section_count; si++, pi = 0, li = 0) {
            wp_section *sec = &doc->sections[si];
            for (; pi < sec->para_count; pi++, li = 0) {
                wp_paragraph *para = &sec->paras[pi];
                wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;
                if (layout == NULL) continue;
                for (; li < layout->line_count; li++) {
                    const wp_line *line = &layout->lines[li];
                    i32 ly;
                    if (line->page > page) goto page_done;
                    if (line->page < page) continue;
                    if (!started) {
                        wp_line_walk_start(&walk, sec->margin_top);
                        walk.paper = WP_TRUE;
                        started = WP_TRUE;
                    }
                    /* Walked whatever; drawn in its own pass. */
                    ly = wp_line_walk_next(&walk, line, same_twips);
                    if (!wp_paint_in_pass(doc, para, &passes, pass)) continue;
                    if (clipped) {
                        /* A row is the height of its rule, its tallest cell. */
                        i32 lh = (line->flags & WP_LINE_ROW_FIRST) ? line->row_h_twips : line->height_twips;
                        if (outside_clip(fr, at_y(fr, ly), at_y(fr, ly + lh))) continue;
                    }
                    draw_one(doc, fr, sec, pi, para, layout, li, ly, font, cached, have_font, ascent, descent);
                }
            }
        }
    page_done:
        end.si = si;
        end.pi = pi;
        end.li = li;
    }
    *at = end;
}

u32 wp_booklet_sides(u32 pages)
{
    return ((pages + 3u) / 4u) * 2u;
}

void wp_booklet_side(u32 pages, u32 side, u32 *left, u32 *right)
{
    u32 m = ((pages + 3u) / 4u) * 4u, sheet = side / 2u, l, r;

    if (m == 0) {
        *left = *right = WP_BOOKLET_BLANK;
        return;
    }
    if (side % 2u == 0) {   /* a front: the last pages left, the first right */
        l = m - 1u - 2u * sheet;
        r = 2u * sheet;
    } else {                /* its back */
        l = 2u * sheet + 1u;
        r = m - 2u - 2u * sheet;
    }
    *left = l < pages ? l : WP_BOOKLET_BLANK;
    *right = r < pages ? r : WP_BOOKLET_BLANK;
}

/* How many pages the laid-out document has: one past the last line's. */
static u32 page_count(const wp_document *doc)
{
    u32 si, pi, n = 0;
    for (si = 0; si < doc->section_count; si++) {
        const wp_section *sec = &doc->sections[si];
        for (pi = 0; pi < sec->para_count; pi++) {
            const wp_paragraph_layout *l = (const wp_paragraph_layout *)sec->paras[pi].layout;
            if (l != NULL && l->line_count > 0 && l->lines[l->line_count - 1].page + 1u > n) {
                n = l->lines[l->line_count - 1].page + 1u;
            }
        }
    }
    return n;
}

/* Page `page`'s first line and its section. */
static wp_bool find_page(wp_document *doc, u32 page, line_at *at, wp_section **sec)
{
    u32 first = 0;
    at->si = at->pi = at->li = 0;
    *sec = NULL;
    while (first_line(doc, at, sec, &first) && first < page) at->li++;
    return (wp_bool)(*sec != NULL && first == page && at->si < doc->section_count);
}

/* The booklet's sides (wp_booklet_side), each on a sheet twice its
   pages' width: the left page at the sheet's corner, the right one a
   page's width across. A page's header, footer and number are its own. */
static wp_status print_booklet(wp_document *doc, const wp_page_device *dev, u32 *printed_out)
{
    u32 n = page_count(doc), sides = wp_booklet_sides(n), side, printed = 0;
    plat_font *font = NULL;
    wp_cstyle cached = 0;
    wp_bool have_font = WP_FALSE;
    i32 ascent = 0, descent = 0;
    wp_status st = WP_OK;
    line_at at;
    wp_section *sec = NULL;

    *printed_out = 0;
    if (n == 0) return WP_OK;
    /* The sheet is the first page's paper twice across. A printer's
       printable width falls short of its paper's by its margins: more
       than an inch short, and the sheet is not on it. */
    if (!find_page(doc, 0, &at, &sec)) return WP_OK;
    if (dev->device_w_px > 0 &&
        dev->x_px(sec->page_width * 2) > dev->device_w_px + dev->x_px(1440)) {
        return WP_RANGE;
    }
    for (side = 0; side < sides && st == WP_OK; side++) {
        u32 lr[2], k;
        wp_section sheet;
        page_frame fr;

        if (dev->booklet == WP_BOOKLET_FRONTS && side % 2u != 0) continue;
        if (dev->booklet == WP_BOOKLET_BACKS && side % 2u == 0) continue;
        wp_booklet_side(n, side, &lr[0], &lr[1]);
        if (printed > 0 && dev->end_page != NULL) {
            st = dev->end_page(dev->user);
            if (st != WP_OK) break;
        }
        printed++;
        /* The sheet's paper: the first page's section, twice as wide. */
        (void)find_page(doc, 0, &at, &sec);
        sheet = *sec;
        sheet.page_width = sec->page_width * 2;
        if (dev->begin_page != NULL) {
            st = dev->begin_page(dev->user, &sheet, printed);
            if (st != WP_OK) break;
        }
        for (k = 0; k < 2; k++) {
            wp_section *psec;
            if (lr[k] == WP_BOOKLET_BLANK || !find_page(doc, lr[k], &at, &psec)) continue;
            frame_for(&fr, dev, &sheet);
            fr.org_x = k == 0 ? 0 : dev->x_px(sec->page_width);
            begin_page(doc, &fr, psec, lr[k], lr[k] + 1u);
            draw_page(doc, &fr, lr[k], &at, WP_FALSE, &font, &cached, &have_font, &ascent, &descent);
        }
    }
    if (font != NULL) plat_font_close(font);
    if (st == WP_OK && printed > 0 && dev->end_page != NULL) st = dev->end_page(dev->user);
    *printed_out = printed;
    return st;
}

static u32 g_range_from, g_range_to;

void wp_pageprint_range(u32 from, u32 to)
{
    g_range_from = from;
    g_range_to = to;
}

/* *at past page `page`'s lines, drawing nothing. */
static void skip_page(wp_document *doc, u32 page, line_at *at)
{
    wp_section *sec;
    u32 p;

    while (first_line(doc, at, &sec, &p) && p == page) at->li++;
}

wp_status wp_pageprint(wp_document *doc, const wp_page_device *dev, u32 *pages_out)
{
    u32 page = 0, pages = 0;
    line_at at;
    wp_section *sec = NULL;
    page_frame fr;
    plat_font *font = NULL;
    wp_cstyle cached = 0;
    wp_bool have_font = WP_FALSE;
    i32 ascent = 0, descent = 0;
    wp_status st = WP_OK;

    if (pages_out != NULL) *pages_out = 0;
    if (doc == NULL || dev == NULL || dev->gc == NULL) return WP_ERR;

    mark_all_dirty(doc);
    (void)wp_pageview_relayout(doc, 0);

    if (dev->booklet != WP_BOOKLET_OFF) {
        st = print_booklet(doc, dev, &pages);
        mark_all_dirty(doc);
        if (pages_out != NULL) *pages_out = pages;
        return st;
    }
    at.si = at.pi = at.li = 0;
    while (st == WP_OK && first_line(doc, &at, &sec, &page)) {
        if (g_range_to != 0 && page + 1u > g_range_to) break;
        if (page + 1u < g_range_from) {
            skip_page(doc, page, &at);
            continue;
        }
        if (pages > 0 && dev->end_page != NULL) {
            st = dev->end_page(dev->user);
            if (st != WP_OK) break;
        }
        pages++;
        frame_for(&fr, dev, sec);
        if (dev->begin_page != NULL) {
            st = dev->begin_page(dev->user, sec, pages);
            if (st != WP_OK) break;
        }
        begin_page(doc, &fr, sec, page, page + 1u);   /* the page's own number, a range or not */
        draw_page(doc, &fr, page, &at, WP_FALSE, &font, &cached, &have_font, &ascent, &descent);
    }
    if (font != NULL) plat_font_close(font);
    if (st == WP_OK && pages > 0 && dev->end_page != NULL) st = dev->end_page(dev->user);

    mark_all_dirty(doc);
    if (pages_out != NULL) *pages_out = pages;
    return st;
}

wp_status wp_pageprint_page(wp_document *doc, const wp_page_device *dev, u32 page,
                            i32 x, i32 y0, i32 zoom, i32 clip_y0, i32 clip_y1)
{
    line_at at;
    wp_section *sec = NULL;
    u32 first = 0;
    page_frame fr;
    plat_font *font = NULL;
    wp_cstyle cached = 0;
    wp_bool have_font = WP_FALSE;
    i32 ascent = 0, descent = 0;

    if (doc == NULL || dev == NULL || dev->gc == NULL || zoom <= 0) return WP_ERR;
    /* The page's first line. */
    at.si = at.pi = at.li = 0;
    while (first_line(doc, &at, &sec, &first) && first < page) at.li++;
    if (sec != NULL && first == page && at.si < doc->section_count) {
        frame_for(&fr, dev, sec);
        fr.org_x = x;
        fr.org_y = y0;
        fr.zoom = zoom;
        fr.screen = WP_TRUE;
        fr.clip_y0 = clip_y0;
        fr.clip_y1 = clip_y1;
        g_zoom = zoom;
        begin_page(doc, &fr, sec, page, page + 1);
        draw_page(doc, &fr, page, &at, WP_TRUE, &font, &cached, &have_font, &ascent, &descent);
    }
    if (font != NULL) plat_font_close(font);
    if (g_base_font != NULL) plat_font_close(g_base_font);
    g_base_font = NULL;
    g_zoom = 100;
    return WP_OK;
}
