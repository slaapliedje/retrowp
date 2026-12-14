/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A table of contents (M30 T30.6): Tools > Contents builds one from the
   Heading 1-3 paragraphs at the caret, "text<TAB>page" in Contents 1-3
   (a right tab with dots), one Undo step; again, it brings the same
   paragraphs up to date where they are. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "layout.h"
#include "styles.h"
#include "toc.h"
#include "format_txt.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"

static u32 toc_para_text(wp_document *doc, u32 pi, char *out, u32 cap)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, 0), pi);
    u32 n = 0, k;
    u16 ri;
    for (ri = 0; ri < para->run_count; ri++) {
        wp_run *r = wp_paragraph_run_get(para, ri);
        const u8 *b = wp_strpool_get(&doc->strings, r->text);
        for (k = 0; k < r->text.length && n + 1 < cap; k++) out[n++] = (char)b[k];
    }
    out[n] = '\0';
    return n;
}

static void toc_style(wp_document *doc, u32 pi, const char *name)
{
    u16 id = 0;
    ASSERT_TRUE(wp_style_ensure(doc, (const u8 *)name, (u32)strlen(name), &id) == WP_OK);
    ASSERT_TRUE(wp_style_apply(doc, 0, pi, id) == WP_OK);
}

/* "Two" starts page 2. */
static void toc_page_break(wp_document *doc, u32 pi)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, 0), pi);
    wp_para_style ps = *wp_document_pstyle_get(doc, para->style);
    wp_pstyle h;
    ps.page_break_before = WP_BREAK_PAGE;
    ASSERT_TRUE(wp_document_pstyle_find_or_add(doc, &ps, &h) == WP_OK);
    para->style = h;
}

static const char k_doc[] = "Intro\nOne\nbody\nTwo\nmore\nThree\n";

static void toc_setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    ASSERT_TRUE(format_txt_import((const u8 *)k_doc, (u32)strlen(k_doc), doc) == WP_OK);
    toc_style(doc, 1, "Heading 1");
    toc_style(doc, 3, "Heading 2");
    toc_style(doc, 5, "Heading 3");
    toc_page_break(doc, 3);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_ATARIWORKS, doc, journal);
    ctx->doc_loaded = WP_TRUE;
}

void test_toc_build_and_undo(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_TOOLS_CONTENTS);
    wp_section *sec;
    const wp_para_style *ps;
    char t[64];
    u32 si = 9, pi = 9, n = 0;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_TOOLS && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    toc_setup(&doc, &journal, &ctx);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(6, sec->para_count);

    /* Caret at the start of "Intro": the contents go in ahead of it. */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(9, sec->para_count);
    ASSERT_TRUE(wp_toc_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(0, si); ASSERT_EQ_U32(0, pi); ASSERT_EQ_U32(3, n);
    toc_para_text(&doc, 0, t, sizeof(t)); ASSERT_EQ_STR("One\t1", t);
    toc_para_text(&doc, 1, t, sizeof(t)); ASSERT_EQ_STR("Two\t2", t);
    toc_para_text(&doc, 2, t, sizeof(t)); ASSERT_EQ_STR("Three\t2", t);
    toc_para_text(&doc, 3, t, sizeof(t)); ASSERT_EQ_STR("Intro", t);
    ASSERT_EQ_U32(1, wp_toc_entry_level(&doc, wp_section_paragraph_get(sec, 0)));
    ASSERT_EQ_U32(2, wp_toc_entry_level(&doc, wp_section_paragraph_get(sec, 1)));
    ASSERT_EQ_U32(3, wp_toc_entry_level(&doc, wp_section_paragraph_get(sec, 2)));

    /* Contents 2: indented a level, one right tab with dots at the column's end. */
    ps = wp_document_pstyle_get(&doc, wp_section_paragraph_get(sec, 1)->style);
    ASSERT_EQ_U32(360, (u32)ps->indent_left);
    ASSERT_EQ_U32(1, ps->tab_count);
    ASSERT_EQ_U32(WP_TAB_RIGHT, ps->tab_kind[0]);
    ASSERT_EQ_U32(WP_LEADER_DOTS, ps->tab_leader[0]);
    ASSERT_EQ_U32((u32)wp_section_column_twips(sec), (u32)ps->tab_pos[0]);
    ASSERT_EQ_U32(0, wp_keymap_cursor(&ctx)->paragraph);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    /* One Undo step takes all of it away, Redo brings it back. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(6, sec->para_count);
    ASSERT_TRUE(!wp_toc_find(&doc, &si, &pi, &n));
    toc_para_text(&doc, 0, t, sizeof(t)); ASSERT_EQ_STR("Intro", t);
    ASSERT_TRUE(wp_edit_redo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(9, sec->para_count);
    toc_para_text(&doc, 1, t, sizeof(t)); ASSERT_EQ_STR("Two\t2", t);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_toc_update_in_place(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_TOOLS_CONTENTS);
    wp_section *sec;
    wp_pos at, *cur;
    char t[64];
    u32 si, pi, n;

    if (a == NULL || a->handler == NULL) { ASSERT_TRUE(0); return; }
    toc_setup(&doc, &journal, &ctx);
    sec = wp_document_section_get(&doc, 0);
    /* Built after "Intro" this time: the caret inside its text. */
    cur = wp_keymap_cursor(&ctx);
    cur->offset = 2;
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_toc_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(1, pi); ASSERT_EQ_U32(3, n);
    toc_para_text(&doc, 0, t, sizeof(t)); ASSERT_EQ_STR("Intro", t);

    /* The second heading renamed and the third taken out of its style;
       Contents again, with the caret in the last paragraph. */
    at.section = 0; at.paragraph = 6; at.run = 0; at.offset = 0;   /* "Two" */
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, at, (const u8 *)"Part ", 5, NULL) == WP_OK);
    toc_style(&doc, 8, "Normal");
    cur->section = 0; cur->paragraph = 8; cur->run = 0; cur->offset = 0;
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_toc_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(1, pi); ASSERT_EQ_U32(2, n);
    ASSERT_EQ_U32(8, sec->para_count);
    toc_para_text(&doc, 1, t, sizeof(t)); ASSERT_EQ_STR("One\t1", t);
    toc_para_text(&doc, 2, t, sizeof(t)); ASSERT_EQ_STR("Part Two\t2", t);
    toc_para_text(&doc, 3, t, sizeof(t)); ASSERT_EQ_STR("One", t);
    /* The caret is still on "Three", one paragraph earlier now. */
    ASSERT_EQ_U32(7, cur->paragraph);
    toc_para_text(&doc, cur->paragraph, t, sizeof(t)); ASSERT_EQ_STR("Three", t);

    /* Already up to date: nothing changes, nothing to undo. */
    {
        wp_bool changed = WP_TRUE;
        u32 count = 0;
        ASSERT_TRUE(wp_toc_refresh(&doc, &journal, 0, 0, &count, &changed) == WP_OK);
        ASSERT_EQ_U32(2, count);
        ASSERT_TRUE(!changed);
    }

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_toc_no_headings(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_TOOLS_CONTENTS);
    u32 si, pi, n;

    if (a == NULL || a->handler == NULL) { ASSERT_TRUE(0); return; }
    ASSERT_TRUE(format_txt_import((const u8 *)"a\nb\n", 4, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(2, wp_document_section_get(&doc, 0)->para_count);
    ASSERT_TRUE(!wp_toc_find(&doc, &si, &pi, &n));
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    ASSERT_TRUE(!wp_undo_can_undo(&journal));
    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
