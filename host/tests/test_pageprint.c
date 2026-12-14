/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "glyphrun.h"
#include "pageprint.h"
#include "format_txt.h"
#include "strpool.h"
#include "draw_host.h"
#include "psdev.h"
#include "pageview.h"
#include "metrics_host.h"

/* wp_pageprint against the host backend: device pixels are twips, and
   the host font is 12 pt = 240 twips ascent, 60 descent, 120 a
   character, so a line is 300 twips. */

static i32 same(i32 twips) { return twips; }

static u32 g_ends;
static wp_status count_end(void *user)
{
    WP_UNUSED(user);
    g_ends++;
    return WP_OK;
}

/* Four one-word paragraphs on pages of three lines: margins 500 across,
   600 down, the header "Left|#". */
static void make_doc(wp_document *doc)
{
    static const char text[] = "One\nTwo\nThree\nFour\n";
    wp_section *sec;

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), doc) == WP_OK);
    sec = wp_document_section_get(doc, 0);
    sec->page_width = 4000;
    sec->margin_left = sec->margin_right = 500;
    sec->margin_top = sec->margin_bottom = 600;
    sec->page_height = 600 + 3 * 300 + 600;
    ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)"Left|#", 6, &sec->header) == WP_OK);
}

static void expect_text(u32 index, const char *text, i32 x, i32 y)
{
    i32 gx = 0, gy = 0;
    const char *got = draw_host_text_at(index, &gx, &gy);

    ASSERT_TRUE(got != NULL);
    if (got == NULL) return;
    ASSERT_EQ_STR(got, text);
    ASSERT_EQ_U32((u32)gx, (u32)x);
    ASSERT_EQ_U32((u32)gy, (u32)y);
}

/* Two pages: each starts with its header -- "Left" at the left margin,
   the page number against the right one, both on the top margin's
   middle line -- then its lines at the left margin, a line's baseline
   its ascent below its top. Each page ends, and the layouts are left
   dirty for the screen. */
void test_pageprint_pages(void)
{
    wp_document doc;
    wp_page_device dev;
    u32 pages = 0;
    plat_gc *gc = (plat_gc *)&dev;   /* the host ignores it; it only must not be NULL */

    make_doc(&doc);                  /* format_txt_import initialises doc */
    memset(&dev, 0, sizeof(dev));
    dev.gc = gc;
    dev.x_px = same;
    dev.y_px = same;
    dev.end_page = count_end;
    g_ends = 0;
    draw_host_reset_text();

    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_U32(pages, 2);
    ASSERT_EQ_U32(g_ends, 2);
    ASSERT_EQ_U32(draw_host_text_count(), 8);
    expect_text(0, "Left", 500, 390);        /* 300 - (240 + 60) / 2 + 240 */
    expect_text(1, "1", 3500 - 120, 390);
    expect_text(2, "One", 500, 840);         /* 600 + 240 */
    expect_text(3, "Two", 500, 1140);
    expect_text(4, "Three", 500, 1440);
    expect_text(5, "Left", 500, 390);
    expect_text(6, "2", 3380, 390);
    expect_text(7, "Four", 500, 840);
    ASSERT_TRUE(wp_document_section_get(&doc, 0)->paras[0].layout_dirty);
    wp_document_free(&doc);
}

/* A title page (M30 T30.4): page 1 has no header; page 2 has it, its
   number still 2. */
void test_pageprint_title_page(void)
{
    wp_document doc;
    wp_page_device dev;
    u32 pages = 0;
    plat_gc *gc = (plat_gc *)&dev;

    make_doc(&doc);
    wp_document_section_get(&doc, 0)->title_page = 1;
    memset(&dev, 0, sizeof(dev));
    dev.gc = gc;
    dev.x_px = same;
    dev.y_px = same;
    dev.end_page = count_end;
    g_ends = 0;
    draw_host_reset_text();

    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_U32(pages, 2);
    ASSERT_EQ_U32(draw_host_text_count(), 6);
    expect_text(0, "One", 500, 840);
    expect_text(1, "Two", 500, 1140);
    expect_text(2, "Three", 500, 1440);
    expect_text(3, "Left", 500, 390);
    expect_text(4, "2", 3380, 390);
    expect_text(5, "Four", 500, 840);
    wp_document_free(&doc);
}

/* A printable area 200 smaller than the paper each way: the paper is
   centred on it, so everything lands 100 up and to the left. An empty
   document prints nothing and ends no page. */
void test_pageprint_printable_area(void)
{
    wp_document doc;
    wp_page_device dev;
    u32 pages = 9;

    make_doc(&doc);                  /* format_txt_import initialises doc */
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&dev;
    dev.x_px = same;
    dev.y_px = same;
    dev.device_w_px = 4000 - 200;
    dev.device_h_px = 2100 - 200;
    dev.end_page = count_end;
    g_ends = 0;
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    expect_text(2, "One", 400, 740);
    wp_document_free(&doc);

    ASSERT_TRUE(wp_document_init(&doc) == WP_OK);
    g_ends = 0;
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_U32(pages, 0);
    ASSERT_EQ_U32(g_ends, 0);
    ASSERT_EQ_U32(draw_host_text_count(), 0);
    wp_document_free(&doc);
}

/* A picture prints its pixels: 2x2, a black column and a white one, in
   a box 300 twips square -- 30 device pixels at a tenth of a twip each.
   One band of 30 rows goes to plat_draw_mono, and each row's black is
   one run (the host draws a run as one fill): 30 black fills, and none
   of the white column, which the dither never darkens. Unreadable
   pixels print the frame instead. */
static i32 tenth(i32 twips) { return twips / 10; }

/* A one-picture document: a 2x2 picture, black over white columns,
   shown 300 twips square, its pixels in the file at path. */
static void make_picture_doc(wp_document *doc, const char *path)
{
    static const u8 pixels[2] = { 0x01, 0x01 };   /* nibbles: black, white */
    wp_image_desc desc;
    wp_image handle;
    wp_section *sec;
    wp_paragraph *para;
    plat_file *f;
    u32 si, pi;

    ASSERT_TRUE(plat_file_open(path, PLAT_FILE_WRITE, &f) == WP_OK);
    ASSERT_TRUE(plat_file_write(f, pixels, 2) == WP_OK);
    plat_file_close(f);

    ASSERT_TRUE(wp_document_init(doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(doc, &si) == WP_OK);
    sec = wp_document_section_get(doc, si);
    ASSERT_TRUE(wp_section_paragraph_add(sec, &pi) == WP_OK);
    memset(&desc, 0, sizeof(desc));
    desc.width_px = 2;
    desc.height_px = 2;
    desc.display_width_twips = 300;
    desc.display_height_twips = 300;
    desc.palette_count = 2;
    desc.palette[1][0] = desc.palette[1][1] = desc.palette[1][2] = 255;
    ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)path, (u32)strlen(path),
                                  &desc.blob_path) == WP_OK);
    ASSERT_TRUE(wp_document_image_add(doc, &desc, &handle) == WP_OK);
    para = wp_section_paragraph_get(sec, pi);
    para->kind = (u8)WP_PARA_IMAGE;
    para->image = handle;
    para->style = doc->default_pstyle;
}

void test_pageprint_picture(void)
{
    static const char path[] = "build/test_pageprint_pic.bin";
    wp_document doc;
    wp_page_device dev;
    u32 pages = 0;

    make_picture_doc(&doc, path);
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&dev;
    dev.x_px = tenth;
    dev.y_px = tenth;
    draw_host_reset_fills();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_U32(pages, 1);
    ASSERT_EQ_U32(draw_host_mono_calls(), 1);
    ASSERT_EQ_U32(draw_host_grey_fills(0), 30);

    (void)remove(path);
    draw_host_reset_fills();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_U32(draw_host_mono_calls(), 0);
    ASSERT_EQ_U32(draw_host_grey_fills(0), 4);   /* the frame's four sides */
    wp_document_free(&doc);
}

typedef struct { char buf[32768]; u32 n; } ps_sink;
static ps_sink g_sink;
static wp_status sink_put(void *user, const u8 *b, u32 n)
{
    ps_sink *o = (ps_sink *)user;
    if (o->n + n < sizeof(o->buf)) { memcpy(o->buf + o->n, b, n); o->n += n; }
    return WP_OK;
}

/* To PostScript (psdev.h) the same picture prints as imagemask bands of
   its dithered pixels -- 300 twips is 150 tenths of a point, so five
   bands of up to 32 rows -- and nothing reaches the platform: the page
   is the device's own. Without its pixels, the frame as rectangles. */
void test_pageprint_picture_postscript(void)
{
    static const char path[] = "build/test_pageprint_pic_ps.bin";
    wp_document doc;
    u32 pages = 0, bands = 0;
    const char *p;

    make_picture_doc(&doc, path);
    draw_host_reset_fills();
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 0, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    ASSERT_EQ_U32(pages, 1);
    for (p = g_sink.buf; (p = strstr(p, "imagemask")) != NULL; p++) bands++;
    ASSERT_EQ_U32(bands, 5);
    ASSERT_TRUE(strstr(g_sink.buf, "150 32 true [150 0 0 32 0 0]") != NULL);
    ASSERT_EQ_U32(draw_host_mono_calls(), 0);
    ASSERT_EQ_U32(draw_host_grey_fills(0), 0);

    (void)remove(path);
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 2, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    ASSERT_TRUE(strstr(g_sink.buf, "imagemask") == NULL);
    ASSERT_TRUE(strstr(g_sink.buf, "true DPX") != NULL);   /* two-sided, short edge */
    ASSERT_TRUE(strstr(g_sink.buf, " R\n") != NULL);       /* the frame */
    ASSERT_EQ_U32(draw_host_grey_fills(0), 0);
    wp_document_free(&doc);
}

/* Greek prints in the printer's Symbol font, its accents the text
   face's own: a line with Greek is a TM run, an accented small letter
   alone with its accent after it, a capital's tonos before it. The
   PostScript is left in build/ for Ghostscript (docs/formats/postscript). */
void test_pageprint_greek_postscript(void)
{
    static const char text[] = "Hi \xce\x9a\xce\xb1\xce\xbb\xce\xb7\xce\xbc\xce\xad\xcf\x81\xce\xb1 "
                               "\xce\x86\xce\xbb\xcf\x86\xce\xb1 \xce\x90\n"
                               "Latin only\n";
    wp_document doc;
    wp_section *sec;
    u32 pages = 0;
    FILE *f;

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 4000;
    sec->page_height = 3000;
    sec->margin_left = sec->margin_right = sec->margin_top = sec->margin_bottom = 500;
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 0, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    ASSERT_EQ_U32(pages, 1);
    /* Hi, then Kalhm bare, e alone and its acute over it, ra bare */
    ASSERT_TRUE(strstr(g_sink.buf, "(Hi) 133 /F4 T\n") != NULL);       /* no Greek: T, as before */
    /* Kalhm bare, e alone with its acute over it, ra bare */
    ASSERT_TRUE(strstr(g_sink.buf, "[ (Kalhm) /Symbol 0 (e) /Symbol 0 (\\264) /F4 1 (ra) /Symbol 0 ] 133 TM\n") != NULL);
    ASSERT_TRUE(strstr(g_sink.buf, "[ (\\264) /F4 4 (A) /Symbol 0 (lfa) /Symbol 0 ] 133 TM\n") != NULL);
    ASSERT_TRUE(strstr(g_sink.buf, "[ (i) /Symbol 0 (\\250) /F4 1 (\\264) /F4 2 ] 133 TM\n") != NULL);
    f = fopen("build/test_pageprint_greek.ps", "wb");
    if (f != NULL) { (void)fwrite(g_sink.buf, 1, g_sink.n, f); (void)fclose(f); }
    wp_document_free(&doc);
}

/* A /WPCyr byte as psdev writes it into a string literal. */
static void cyr_esc(char *out, u8 c)
{
    if (c == '(' || c == ')' || c == '\\') { out[0] = '\\'; out[1] = (char)c; out[2] = '\0'; }
    else if (c < 0x20 || c >= 0x7F) sprintf(out, "\\%03o", (unsigned)c);
    else { out[0] = (char)c; out[1] = '\0'; }
}

/* Cyrillic (M26 T26.4) prints in /WPCyr, RetroWP's bitmap Type 3 font,
   defined in the prolog when the document has Cyrillic and not when it
   has none; a Latin-shaped letter is the text face's (о, а; м is not
   Latin m, so it is /WPCyr's), and ё is
   the face's e alone with /WPCyr's dieresis centred over it. The
   PostScript is left in build/ for Ghostscript. */
void test_pageprint_cyrillic_postscript(void)
{
    static const char text[] = "Hi \xd0\x94\xd0\xbe\xd0\xbc \xd1\x91\xd0\xbb\xd0\xba\xd0\xb0\n"
                               "Latin only\n";
    wp_document doc;
    wp_section *sec;
    u32 pages = 0;
    char want[160], d[6], m[6], ov[6], l[6], k[6];
    const char *prolog_end;
    FILE *f;

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 4000;
    sec->page_height = 3000;
    sec->margin_left = sec->margin_right = sec->margin_top = sec->margin_bottom = 500;
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 0, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    f = fopen("build/test_pageprint_cyrillic.ps", "wb");
    if (f != NULL) { (void)fwrite(g_sink.buf, 1, g_sink.n, f); (void)fclose(f); }
    ASSERT_EQ_U32(pages, 1);
    prolog_end = strstr(g_sink.buf, "%%EndProlog");
    ASSERT_TRUE(prolog_end != NULL);
    ASSERT_TRUE(strstr(g_sink.buf, "/WPCyr 8 dict") != NULL && strstr(g_sink.buf, "/WPCyr 8 dict") < prolog_end);
    ASSERT_TRUE(strstr(g_sink.buf, "/WPCyrO /WPCyr RO") != NULL);
    ASSERT_TRUE(strstr(strstr(g_sink.buf, "/WPCyr 8 dict") + 1, "/WPCyr 8 dict") == NULL);   /* once */
    cyr_esc(d, rp_gk_find(0x0414)->glyph);
    cyr_esc(m, rp_gk_find(0x043C)->glyph);
    cyr_esc(ov, rp_gk_find(0x0451)->over);
    cyr_esc(l, rp_gk_find(0x043B)->glyph);
    cyr_esc(k, rp_gk_find(0x043A)->glyph);
    sprintf(want, "[ (%s) /WPCyr 0 (o) /F4 0 (%s) /WPCyr 0 ] 133 TM\n", d, m);   /* Д о м */
    ASSERT_TRUE(strstr(g_sink.buf, want) != NULL);
    sprintf(want, "[ (e) /F4 0 (%s) /WPCyr 1 (%s%s) /WPCyr 0 (a) /F4 0 ] 133 TM\n", ov, l, k);
    ASSERT_TRUE(strstr(g_sink.buf, want) != NULL);
    wp_document_free(&doc);

    /* No Cyrillic, no font. */
    ASSERT_TRUE(format_txt_import((const u8 *)"Latin only\n", 11, &doc) == WP_OK);
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 0, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    ASSERT_TRUE(strstr(g_sink.buf, "WPCyr") == NULL);
    wp_document_free(&doc);
}

/* Page view at a zoom the screen has no face for -- asked 7.2 pt, the
   smallest face 8 pt, as the ST's bitmap fonts stop -- keeps each line's
   baseline where the layout put it (its own face's ascent below the
   text's top), not the bigger face's ascent lower down, which hung a
   table's labels low in their rows. */
void test_pageprint_page_baseline_at_zoom(void)
{
    wp_page_device dev;
    wp_document doc;
    u32 i, n;
    i32 gx = 0, gy = -1;

    make_doc(&doc);
    wp_document_section_get(&doc, 0)->header.length = 0;
    (void)wp_pageview_relayout(&doc, 0);
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&dev;
    dev.x_px = same;
    dev.y_px = same;
    metrics_host_set_min_size(160);
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint_page(&doc, &dev, 0, 0, 0, 60, -32000, 32000) == WP_OK);
    metrics_host_set_min_size(0);
    n = draw_host_text_count();
    for (i = 0; i < n; i++) {
        const char *t = draw_host_text_at(i, &gx, &gy);
        if (t != NULL && strcmp(t, "One") == 0) break;
    }
    ASSERT_TRUE(i < n);
    ASSERT_EQ_U32((u32)gy, (u32)(((600 + 240) * 60) / 100));   /* 504, not the 8 pt face's 519 */
    wp_document_free(&doc);
}

/* Japanese (M27 T27.6): the document's characters, and only those, in
   the prolog as Type 3 fonts by 256s (ps_wide.h), each once; the text
   shows them beside the face's own. A document with none has none. */
#include "wideglyph.h"
void test_pageprint_japanese_postscript(void)
{
    static const char text[] =
        "\xe5\x90\xbe\xe8\xbc\xa9\xe3\x81\xaf\xe7\x8c\xab\xe3\x81\xa7\xe3\x81\x82\xe3\x82\x8b\xe3\x80\x82"   /* 吾輩は猫である。 */
        "\xe5\x90\x8d\xe5\x89\x8d\xe3\x81\xaf\xe3\x81\xbe\xe3\x81\xa0\xe7\x84\xa1\xe3\x81\x84\xe3\x80\x82 RetroWP \xea\xb0\x80\n";
    wp_document doc;
    wp_section *sec;
    u32 pages = 0, n = 0;
    const char *prolog_end, *p;
    FILE *f;

    rp_wide_set_file("build/WPCJK.FNT");
    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 5000;
    sec->page_height = 3000;
    sec->margin_left = sec->margin_right = sec->margin_top = sec->margin_bottom = 400;
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 0, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    f = fopen("build/test_pageprint_japanese.ps", "wb");
    if (f != NULL) { (void)fwrite(g_sink.buf, 1, g_sink.n, f); (void)fclose(f); }
    prolog_end = strstr(g_sink.buf, "%%EndProlog");
    ASSERT_TRUE(prolog_end != NULL);
    for (p = g_sink.buf; (p = strstr(p, "/WPJ30 JN 16#6F <")) != NULL; p++) n++;
    ASSERT_EQ_U32(n, 1);                                             /* は, twice in the text */
    ASSERT_TRUE(strstr(g_sink.buf, "/WPJ54 JN 16#3E <") < prolog_end);   /* 吾 */
    ASSERT_TRUE(strstr(g_sink.buf, "/WPJ54 JN 16#3E <") != NULL);
    ASSERT_TRUE(strstr(g_sink.buf, "(>) /WPJ54 0 ") != NULL);        /* 吾 is U+543E */
    ASSERT_TRUE(strstr(g_sink.buf, "/WPJAC JN \n") != NULL);          /* 가: a font, no glyph: the box */
    wp_document_free(&doc);

    ASSERT_TRUE(format_txt_import((const u8 *)"Latin only\n", 11, &doc) == WP_OK);
    g_sink.n = 0;
    ASSERT_TRUE(wp_ps_print(&doc, sink_put, &g_sink, 0, &pages) == WP_OK);
    g_sink.buf[g_sink.n] = '\0';
    ASSERT_TRUE(strstr(g_sink.buf, "WPJ") == NULL);
    wp_document_free(&doc);
    rp_wide_release();
}
