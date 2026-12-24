/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The Style menu (gap analysis step 4): Atari Works' letters menu --
   Plain Text, Bold, Italic, Underline, Outline, Superscript, Subscript,
   then Size, Font and Type Macros -- in every menu built from the
   action table, and what Plain Text, Superscript and Subscript do. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "format_txt.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"
#include "menucheck.h"

static const wp_char_style *style_at(wp_document *doc, u32 byte)
{
    wp_section *sec = wp_document_section_get(doc, 0);
    wp_paragraph *para = wp_section_paragraph_get(sec, 0);
    u32 at = 0;
    u16 i;

    for (i = 0; i < para->run_count; i++) {
        if (byte < at + para->runs[i].text.length) return wp_document_cstyle_get(doc, para->runs[i].style);
        at += para->runs[i].text.length;
    }
    return NULL;
}

static void run(wp_app_ctx *ctx, wp_action_id id)
{
    const wp_action *a = wp_action_find(id);
    ASSERT_TRUE(a != NULL && a->handler != NULL);
    ASSERT_TRUE(a->handler(ctx) == WP_OK);
}

/* "Hello" of "Hello world" selected. */
static void open_hello(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_key_event k;
    u32 i;

    ASSERT_TRUE(format_txt_import((const u8 *)"Hello world\n", 12, doc) == WP_OK);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_ATARIWORKS, doc, journal);
    ctx->doc_loaded = WP_TRUE;
    memset(&k, 0, sizeof(k));
    k.special = (u16)WP_KEY_RIGHT;
    k.mods = (u8)WP_MOD_SHIFT;
    for (i = 0; i < 5; i++) (void)wp_keymap_feed_key(ctx, k, 0);
}

static void close_hello(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_keymap_free(ctx);
    wp_undo_journal_free(journal);
    wp_document_free(doc);
}

void test_stylemenu_order(void)
{
    static const wp_action_id want[] = {
        WP_ACT_STYLE_PLAIN, WP_ACT_FORMAT_BOLD, WP_ACT_FORMAT_ITALIC, WP_ACT_FORMAT_UNDERLINE,
        WP_ACT_FORMAT_OUTLINE, WP_ACT_STYLE_SUPER, WP_ACT_STYLE_SUB, WP_ACT_FORMAT_SIZE,
        WP_ACT_FORMAT_FONT, WP_ACT_FORMAT_TYPEMACROS
    };
    const u32 n = (u32)(sizeof(want) / sizeof(want[0]));
    const wp_action *a;
    u32 i, got = 0;

    for (i = 0; i < (u32)WP_ACT_COUNT && (a = wp_action_menu_order(i)) != NULL; i++) {
        if (a->group != WP_MENU_STYLE) continue;
        ASSERT_TRUE(got < n);
        if (got < n) ASSERT_EQ_U32((u32)want[got], (u32)a->id);
        got++;
    }
    ASSERT_EQ_U32(n, got);
    ASSERT_TRUE(wp_menu_model_selfcheck());
}

void test_stylemenu_super_and_sub_exclude_each_other(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_char_style *cs;

    open_hello(&doc, &journal, &ctx);
    run(&ctx, WP_ACT_STYLE_SUPER);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(WP_STYLE_SUPER, cs->flags);
    cs = style_at(&doc, 6);
    ASSERT_TRUE(cs != NULL && cs->flags == 0);

    run(&ctx, WP_ACT_STYLE_SUB);                 /* Subscript turns Superscript off */
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(WP_STYLE_SUB, cs->flags);

    run(&ctx, WP_ACT_STYLE_SUB);                 /* and again turns itself off */
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL && cs->flags == 0);

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(WP_STYLE_SUPER, cs->flags);   /* each one its own undo step */
    close_hello(&doc, &journal, &ctx);
}

void test_stylemenu_plain_text_clears_the_letters(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_char_style *cs;

    open_hello(&doc, &journal, &ctx);
    run(&ctx, WP_ACT_FORMAT_BOLD);
    run(&ctx, WP_ACT_FORMAT_UNDERLINE);
    run(&ctx, WP_ACT_STYLE_SUPER);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32((u32)(WP_STYLE_BOLD | WP_STYLE_UNDERLINE | WP_STYLE_SUPER), cs->flags);

    run(&ctx, WP_ACT_STYLE_PLAIN);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL && cs->flags == 0);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32((u32)(WP_STYLE_BOLD | WP_STYLE_UNDERLINE | WP_STYLE_SUPER), cs->flags);
    close_hello(&doc, &journal, &ctx);
}

void test_stylemenu_without_a_selection_sets_what_is_typed(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ASSERT_TRUE(format_txt_import((const u8 *)"Hello\n", 6, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    run(&ctx, WP_ACT_STYLE_SUPER);
    ASSERT_EQ_U32((u32)WP_STYLE_SUPER, (u32)(ctx.style_flags & (WP_STYLE_SUPER | WP_STYLE_SUB)));
    run(&ctx, WP_ACT_STYLE_SUB);
    ASSERT_EQ_U32((u32)WP_STYLE_SUB, (u32)(ctx.style_flags & (WP_STYLE_SUPER | WP_STYLE_SUB)));
    run(&ctx, WP_ACT_FORMAT_BOLD);
    run(&ctx, WP_ACT_STYLE_PLAIN);
    ASSERT_EQ_U32(0u, (u32)(ctx.style_flags & (WP_STYLE_BOLD | WP_STYLE_SUPER | WP_STYLE_SUB)));

    close_hello(&doc, &journal, &ctx);
}

/* Atari Works' Normal, ^L, is Style > Plain Text. */
void test_stylemenu_control_l_is_plain_text(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_key_event k;
    wp_keymap_outcome out;

    open_hello(&doc, &journal, &ctx);
    memset(&k, 0, sizeof(k));
    k.codepoint = 'l';
    k.mods = (u8)WP_MOD_CTRL;
    out = wp_keymap_feed_key(&ctx, k, 0);
    ASSERT_EQ_U32((u32)WP_KEYMAP_RESULT_ACTION, out.kind);
    ASSERT_EQ_U32((u32)WP_ACT_STYLE_PLAIN, out.action_id);
    close_hello(&doc, &journal, &ctx);
}
