/* Edit > Go to Page... (gap analysis step 3, Atari Works' ^G): the caret
   to the first line of a page, as the status line counts pages. */

#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "layout.h"
#include "format_txt.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "pageview.h"
#include "window_host.h"

/* 150 one-line paragraphs: several pages on Letter paper. */
static void long_doc(wp_document *doc)
{
    static char text[150 * 12];
    u32 i, n = 0;

    for (i = 0; i < 150; i++) {
        memcpy(text + n, "Line ", 5); n += 5;
        text[n++] = (char)('0' + (i / 100) % 10);
        text[n++] = (char)('0' + (i / 10) % 10);
        text[n++] = (char)('0' + i % 10);
        text[n++] = '\n';
    }
    ASSERT_TRUE(format_txt_import((const u8 *)text, n, doc) == WP_OK);
}

static void lay_out(wp_document *doc)
{
    wp_pagination pg;

    ASSERT_TRUE(wp_document_paginate(doc, &pg) == WP_OK);
    wp_pagination_free(&pg);
    (void)wp_document_mark_pages(doc);
}

void test_gotopage_moves_to_the_page_start(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_EDIT_GOTO_PAGE);
    const wp_paragraph_layout *l;
    wp_pos *cur, before;
    u32 pages = 0, page;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_EDIT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    long_doc(&doc);
    lay_out(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    (void)wp_pageview_cursor_page(&doc, wp_keymap_cursor(&ctx), &pages);
    ASSERT_TRUE(pages >= 3);

    window_host_form_edit(0, "3", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Go to Page", window_host_last_title());
    cur = wp_keymap_cursor(&ctx);
    page = wp_pageview_cursor_page(&doc, cur, NULL);
    ASSERT_EQ_U32(3, page);
    l = (const wp_paragraph_layout *)doc.sections[cur->section].paras[cur->paragraph].layout;
    ASSERT_TRUE(l != NULL && l->lines[0].page_start);   /* the page's first line */
    ASSERT_EQ_U32(0, cur->offset);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    /* No such page, and not a number: the caret stays where it is. */
    before = *cur;
    window_host_form_edit(0, "99", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("No such page", window_host_last_title());
    ASSERT_EQ_U32(before.paragraph, wp_keymap_cursor(&ctx)->paragraph);
    window_host_form_edit(0, "2x", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(before.paragraph, wp_keymap_cursor(&ctx)->paragraph);

    /* Page 1 is the document's start. */
    window_host_form_edit(0, " 1 ", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(0, wp_keymap_cursor(&ctx)->paragraph);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
