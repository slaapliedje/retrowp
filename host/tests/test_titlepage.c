/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Title page (M30 T30.4): a section's first page without its header and
   footer. Kept by RTF (\titlepg), set by Format > Title Page with Undo;
   the printers' and the page view's side is in test_format_prn.c and
   test_pageprint.c. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"

void test_titlepage_rtf_round_trip(void)
{
    /* Section 1 a title page; section 2 carries it on (\sect alone);
       section 3 \sectd puts it back to none. */
    static const char rtf[] = "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}\\titlepg"
                              "{\\header Head}\\f0 One\\par\\sect Two\\par\\sect\\sectd Three\\par}";
    wp_document doc, doc2;
    u8 buf[4096];
    u32 needed = 0;
    const char *at;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    ASSERT_EQ_U32(3, doc.section_count);
    ASSERT_EQ_U32(1, wp_document_section_get(&doc, 0)->title_page);
    ASSERT_EQ_U32(1, wp_document_section_get(&doc, 1)->title_page);
    ASSERT_EQ_U32(0, wp_document_section_get(&doc, 2)->title_page);

    ASSERT_TRUE(format_rtf_export(&doc, buf, sizeof(buf) - 1, &needed) == WP_OK);
    ASSERT_TRUE(needed < sizeof(buf));
    buf[needed] = 0;
    at = strstr((const char *)buf, "\\titlepg");
    ASSERT_TRUE(at != NULL);
    ASSERT_TRUE(format_rtf_import(buf, needed, &doc2) == WP_OK);
    ASSERT_EQ_U32(3, doc2.section_count);
    ASSERT_EQ_U32(1, wp_document_section_get(&doc2, 0)->title_page);
    ASSERT_EQ_U32(1, wp_document_section_get(&doc2, 1)->title_page);
    ASSERT_EQ_U32(0, wp_document_section_get(&doc2, 2)->title_page);
    wp_document_free(&doc2);
    wp_document_free(&doc);

    /* \titlepg0 turns it off. */
    {
        static const char off[] = "{\\rtf1\\ansi\\titlepg\\titlepg0 x\\par}";
        ASSERT_TRUE(format_rtf_import((const u8 *)off, (u32)strlen(off), &doc) == WP_OK);
        ASSERT_EQ_U32(0, wp_document_section_get(&doc, 0)->title_page);
        wp_document_free(&doc);
    }
}

void test_titlepage_action_and_undo(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_FORMAT_TITLEPAGE);

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_FORMAT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)"Cover\n", 6, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(1, wp_document_section_get(&doc, 0)->title_page);
    ASSERT_TRUE(wp_document_is_modified(&doc));
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(0, wp_document_section_get(&doc, 0)->title_page);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(1, wp_document_section_get(&doc, 0)->title_page);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(0, wp_document_section_get(&doc, 0)->title_page);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
