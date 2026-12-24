/* Print's copies and page range (gap analysis step 3, Atari Works' Print
   dialog): the Print summary's "Copies" line, a character printer's
   pages held back (format_prn.h's from_page), and the page printer's
   (pageprint.h's wp_pageprint_range) skipped. */

#include <stdio.h>
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "format_rtf.h"
#include "format_prn.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "window_host.h"

/* Five pages, one word each, a page break between. */
static const char g_pages[] =
    "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}\\f0 "
    "\\pard Alpha\\par\\page\\pard Bravo\\par\\page\\pard Charlie\\par\\page"
    "\\pard Delta\\par\\page\\pard Echo\\par}";

typedef struct { char buf[16384]; u32 len; } pj_sink;

static wp_status pj_write(void *user, const u8 *bytes, u32 len)
{
    pj_sink *k = (pj_sink *)user;
    if (k->len + len + 1 > sizeof(k->buf)) return WP_RANGE;
    memcpy(k->buf + k->len, bytes, len);
    k->len += len;
    k->buf[k->len] = '\0';
    return WP_OK;
}

static u32 count_of(const char *hay, const char *needle)
{
    u32 n = 0;
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) { n++; p++; }
    return n;
}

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

/* Pages 2-3 on a character printer are exactly the whole printout's
   second and third pages: the bytes of the others are held back, the
   printer left as they found it. */
void test_printjob_character_printer_range(void)
{
    static pj_sink all, part;
    wp_document doc;
    wp_prn_options opt;
    u32 pages = 0;
    const char *p2, *p4;

    ASSERT_TRUE(format_rtf_import((const u8 *)g_pages, (u32)strlen(g_pages), &doc) == WP_OK);
    memset(&opt, 0, sizeof(opt));
    opt.driver = WP_PRN_EPSON;
    all.len = 0; part.len = 0;
    ASSERT_TRUE(format_prn_export(&doc, &opt, pj_write, &all, &pages) == WP_OK);
    ASSERT_EQ_U32(5, pages);
    opt.from_page = 2;
    opt.to_page = 3;
    ASSERT_TRUE(format_prn_export(&doc, &opt, pj_write, &part, &pages) == WP_OK);
    ASSERT_EQ_U32(2, pages);
    ASSERT_EQ_U32(2, count_of(part.buf, "\f"));
    ASSERT_TRUE(strstr(part.buf, "Alpha") == NULL && strstr(part.buf, "Delta") == NULL);
    ASSERT_TRUE(strstr(part.buf, "Bravo") != NULL && strstr(part.buf, "Charlie") != NULL);
    /* The whole printout's own pages 2 and 3, between its first and
       third form feeds, and the printer's opening before them. */
    p2 = strchr(all.buf, '\f');
    p4 = p2 != NULL ? strchr(strchr(p2 + 1, '\f') + 1, '\f') : NULL;
    ASSERT_TRUE(p2 != NULL && p4 != NULL);
    if (p2 != NULL && p4 != NULL) {
        u32 lead = (u32)(strstr(all.buf, "Alpha") - all.buf);
        u32 body = (u32)(p4 - p2);   /* page 2 and 3's bytes, ending in the third form feed */
        /* What comes before page 1's text is the printer's set-up. */
        ASSERT_TRUE(lead <= part.len);
        ASSERT_TRUE(memcmp(part.buf + part.len - body, p2 + 1, body) == 0);
    }
    wp_document_free(&doc);
}

static wp_bool no_link(void) { return WP_FALSE; }

/* File > Print with the printer chosen: Copies 2 of pages 2-3, as
   PostScript -- four pages; the next job is one copy of every page
   again. Then pages 4 to the end on a character printer, and a range
   past the end refused. */
void test_printjob_copies_and_pages_action(void)
{
    static const char prn[] = "build/test_printjob.out";
    static char text[65536];
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ASSERT_TRUE(format_rtf_import((const u8 *)g_pages, (u32)strlen(g_pages), &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    (void)remove(prn);
    ctx.ensure_offload = no_link;
    ctx.printer_path = prn;
    ctx.printer_codepage = 437;
    ctx.printer_choosable = WP_TRUE;
    ctx.printer_driver = WP_PRN_POSTSCRIPT;

    /* PostScript's summary: 0 Print, 1 Printer, 2 Two-sided, 3 Booklet, 4 Copies. */
    window_host_next_choice(4);
    window_host_form_edit(0, "2", -1);
    window_host_form_edit(1, "2", -1);
    window_host_form_edit(2, "3", -1);
    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR("Printed 4 pages", window_host_last_title());
    read_whole(prn, text, sizeof(text));
    ASSERT_EQ_U32(4, count_of(text, "%%Page:"));
    ASSERT_EQ_U32(1, count_of(text, "%%EOF"));
    ASSERT_TRUE(strstr(text, "(Alpha)") == NULL && strstr(text, "(Delta)") == NULL);
    ASSERT_EQ_U32(2, count_of(text, "(Bravo)"));

    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR("Printed 5 pages", window_host_last_title());

    /* A character printer's summary: 0 Print, 1 Printer, 2 Copies. */
    ctx.printer_driver = WP_PRN_PLAIN;
    window_host_next_choice(2);
    window_host_form_edit(1, "4", -1);
    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR("Printed 2 pages", window_host_last_title());
    read_whole(prn, text, sizeof(text));
    ASSERT_TRUE(strstr(text, "Charlie") == NULL);
    ASSERT_TRUE(strstr(text, "Delta") != NULL && strstr(text, "Echo") != NULL);

    window_host_next_choice(2);
    window_host_form_edit(1, "9", -1);
    window_host_next_choice(-1);   /* the message's OK */
    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR("Printed 5 pages", window_host_last_title());

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
