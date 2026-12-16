/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Booklets (M30 T30.10; pageprint.h): the folding order, the sides a
   booklet prints, each page where it goes on its sheet, fronts and backs
   apart, a sheet too wide for the printer, PostScript, and File > Print's
   Booklet line. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "pageprint.h"
#include "psdev.h"
#include "format_prn.h"
#include "draw_host.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "window_host.h"

/* Five Letter pages, "P1" to "P5". */
static const char g_five[] =
    "{\\rtf1\\ansi P1\\par\\page P2\\par\\page P3\\par\\page P4\\par\\page P5\\par}";

void test_booklet_order(void)
{
    static const u32 want8[4][2] = { { 7, 0 }, { 1, 6 }, { 5, 2 }, { 3, 4 } };
    u32 l, r, s;

    ASSERT_EQ_U32(wp_booklet_sides(0), 0);
    ASSERT_EQ_U32(wp_booklet_sides(1), 2);
    ASSERT_EQ_U32(wp_booklet_sides(4), 2);
    ASSERT_EQ_U32(wp_booklet_sides(5), 4);
    ASSERT_EQ_U32(wp_booklet_sides(8), 4);
    for (s = 0; s < 4; s++) {
        wp_booklet_side(8, s, &l, &r);
        ASSERT_EQ_U32(l, want8[s][0]);
        ASSERT_EQ_U32(r, want8[s][1]);
    }
    /* Six pages: the last two places blank, on the first sheet. */
    wp_booklet_side(6, 0, &l, &r);
    ASSERT_EQ_U32(l, WP_BOOKLET_BLANK);
    ASSERT_EQ_U32(r, 0);
    wp_booklet_side(6, 1, &l, &r);
    ASSERT_EQ_U32(l, 1);
    ASSERT_EQ_U32(r, WP_BOOKLET_BLANK);
    wp_booklet_side(6, 3, &l, &r);
    ASSERT_EQ_U32(l, 3);
    ASSERT_EQ_U32(r, 4);
    wp_booklet_side(0, 0, &l, &r);
    ASSERT_EQ_U32(l, WP_BOOKLET_BLANK);
    ASSERT_EQ_U32(r, WP_BOOKLET_BLANK);
}

static i32 tw(i32 t) { return t; }
static u32 g_ends;
static i32 g_sheet_w[8];
static u32 g_begins;
static wp_status count_end(void *user) { WP_UNUSED(user); g_ends++; return WP_OK; }
static wp_status note_begin(void *user, const wp_section *sec, u32 page_no)
{
    WP_UNUSED(user);
    WP_UNUSED(page_no);
    if (g_begins < 8) g_sheet_w[g_begins] = sec->page_width;
    g_begins++;
    return WP_OK;
}

static void device(wp_page_device *dev, u8 booklet)
{
    memset(dev, 0, sizeof(*dev));
    dev->gc = (plat_gc *)dev;
    dev->x_px = tw;
    dev->y_px = tw;
    dev->end_page = count_end;
    dev->begin_page = note_begin;
    dev->booklet = booklet;
    g_ends = g_begins = 0;
    draw_host_reset_text();
}

/* Five pages make two sheets, four sides: P1 alone on the right of the
   first front, P2 on the left of its back, P3 right, then P4 | P5. Each
   sheet is twice a Letter page across; a right page starts a page's
   width in. */
void test_booklet_prints_sides_in_folding_order(void)
{
    static const char *const want[] = { "P1", "P2", "P3", "P4", "P5" };
    static const int right[] = { 1, 0, 1, 0, 1 };
    wp_document doc;
    wp_page_device dev;
    u32 sides = 0, i;
    i32 x, y;

    ASSERT_TRUE(format_rtf_import((const u8 *)g_five, (u32)strlen(g_five), &doc) == WP_OK);
    device(&dev, WP_BOOKLET_BOTH);
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &sides) == WP_OK);
    ASSERT_EQ_U32(sides, 4);
    ASSERT_EQ_U32(g_ends, 4);
    ASSERT_EQ_U32(g_begins, 4);
    ASSERT_EQ_U32((u32)g_sheet_w[0], 2u * 12240u);
    ASSERT_EQ_U32(draw_host_text_count(), 5);
    for (i = 0; i < 5 && i < draw_host_text_count(); i++) {
        ASSERT_EQ_STR(draw_host_text_at(i, &x, &y), want[i]);
        ASSERT_EQ_U32((u32)(x >= 12240), (u32)right[i]);
    }

    /* Fronts only, then backs only: the same pages, between them. */
    device(&dev, WP_BOOKLET_FRONTS);
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &sides) == WP_OK);
    ASSERT_EQ_U32(sides, 2);
    ASSERT_EQ_U32(draw_host_text_count(), 2);
    ASSERT_EQ_STR(draw_host_text_at(0, &x, &y), "P1");
    ASSERT_EQ_STR(draw_host_text_at(1, &x, &y), "P3");
    device(&dev, WP_BOOKLET_BACKS);
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &sides) == WP_OK);
    ASSERT_EQ_U32(sides, 2);
    ASSERT_EQ_U32(draw_host_text_count(), 3);
    ASSERT_EQ_STR(draw_host_text_at(0, &x, &y), "P2");
    ASSERT_EQ_STR(draw_host_text_at(1, &x, &y), "P4");
    ASSERT_EQ_STR(draw_host_text_at(2, &x, &y), "P5");

    /* Off: page after page, as ever. */
    device(&dev, WP_BOOKLET_OFF);
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &sides) == WP_OK);
    ASSERT_EQ_U32(sides, 5);
    ASSERT_EQ_U32((u32)g_sheet_w[0], 12240u);
    wp_document_free(&doc);
}

/* A printer whose paper is a portrait Letter page cannot take a sheet of
   two: nothing is printed and the reason is the answer. */
void test_booklet_too_wide_for_the_printer(void)
{
    wp_document doc;
    wp_page_device dev;
    u32 sides = 9;

    ASSERT_TRUE(format_rtf_import((const u8 *)g_five, (u32)strlen(g_five), &doc) == WP_OK);
    device(&dev, WP_BOOKLET_BOTH);
    dev.device_w_px = 12000;
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &sides) == WP_RANGE);
    ASSERT_EQ_U32(sides, 0);
    ASSERT_EQ_U32(draw_host_text_count(), 0);
    ASSERT_EQ_U32(g_ends, 0);
    /* Landscape paper twice the page's width takes it. */
    device(&dev, WP_BOOKLET_BOTH);
    dev.device_w_px = 24000;
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &sides) == WP_OK);
    ASSERT_EQ_U32(sides, 4);
    wp_document_free(&doc);
}

static wp_bool no_link(void) { return WP_FALSE; }

static void read_whole(const char *path, char *buf, u32 cap)
{
    FILE *f = fopen(path, "rb");
    size_t n = 0;
    buf[0] = '\0';
    if (f == NULL) return;
    n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    fclose(f);
}

static u32 count_of(const char *hay, const char *needle)
{
    u32 n = 0;
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) { n++; p++; }
    return n;
}

/* File > Print, where the printer is chosen: PostScript; Booklet, Both
   sides; Print. Four sides, each a 17 x 11 inch sheet (1224 x 792
   points); the status line counts sides. The next print is a booklet
   still -- it is the session's -- and Off puts it back. */
void test_booklet_print_action_postscript(void)
{
    static const char prn[] = "build/test_booklet.ps";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    static char text[65536];

    ASSERT_TRUE(format_rtf_import((const u8 *)g_five, (u32)strlen(g_five), &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    (void)remove(prn);
    ctx.ensure_offload = no_link;
    ctx.printer_path = prn;
    ctx.printer_codepage = 437;
    ctx.printer_choosable = WP_TRUE;
    ctx.printer_driver = WP_PRN_POSTSCRIPT;

    /* Summary for PostScript: 0 Print, 1 Printer, 2 Two-sided, 3 Booklet. */
    window_host_next_choice(3); window_host_next_choice(1);   /* Booklet: Both sides */
    window_host_next_choice(0);                               /* Print */
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.print_booklet, WP_BOOKLET_BOTH);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 4 booklet sides");
    read_whole(prn, text, sizeof(text));
    ASSERT_EQ_U32(count_of(text, "%%Page:"), 4);
    ASSERT_TRUE(strstr(text, "1224 792 PSZ") != NULL);

    window_host_next_choice(3); window_host_next_choice(0);   /* Booklet: Off */
    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 5 pages");
    read_whole(prn, text, sizeof(text));
    ASSERT_EQ_U32(count_of(text, "%%Page:"), 5);
    ASSERT_TRUE(strstr(text, "1224 792") == NULL);

    /* A character printer has no Booklet line: 0 Print, 1 Printer. */
    ctx.print_booklet = WP_BOOKLET_BOTH;
    ctx.printer_driver = WP_PRN_PLAIN;
    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 5 pages");

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
