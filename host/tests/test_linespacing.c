/* Format > Line Spacing... (gap analysis step 4, Atari Works' Line
   Spacing): Single, 1.5 and Double, any multiple, or at least a height
   in points, on the paragraphs the selection covers. */

#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "format_txt.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "window_host.h"
#include "styles.h"
#include "platform.h"
#include "timer_host.h"

#define ASSERT_EQ_I32(a, b) ASSERT_EQ_U32((u32)(i32)(a), (u32)(i32)(b))

static i32 spacing_of(wp_document *doc, u32 para)
{
    const wp_para_style *ps =
        wp_document_pstyle_get(doc, doc->sections[0].paras[para].style);
    return ps != NULL ? ps->line_spacing : 12345;
}

void test_linespacing_typed_values(void)
{
    ASSERT_EQ_I32(300, wp_action_typed_spacing("1.25", WP_FALSE));
    ASSERT_EQ_I32(360, wp_action_typed_spacing("1,5", WP_FALSE));
    ASSERT_EQ_I32(480, wp_action_typed_spacing(" 2 ", WP_FALSE));
    ASSERT_EQ_I32(276, wp_action_typed_spacing("1.15", WP_FALSE));
    ASSERT_EQ_I32(120, wp_action_typed_spacing("0.5", WP_FALSE));
    ASSERT_EQ_I32(1200, wp_action_typed_spacing("5", WP_FALSE));
    ASSERT_EQ_I32(0, wp_action_typed_spacing("1", WP_FALSE));      /* single */
    ASSERT_EQ_I32(0, wp_action_typed_spacing("0.4", WP_FALSE));    /* out of range */
    ASSERT_EQ_I32(0, wp_action_typed_spacing("5.5", WP_FALSE));
    ASSERT_EQ_I32(0, wp_action_typed_spacing("x", WP_FALSE));
    ASSERT_EQ_I32(0, wp_action_typed_spacing("", WP_FALSE));
    ASSERT_EQ_I32(-280, wp_action_typed_spacing("14", WP_TRUE));
    ASSERT_EQ_I32(-270, wp_action_typed_spacing("13.5 pt", WP_TRUE));
    ASSERT_EQ_I32(-20, wp_action_typed_spacing("1", WP_TRUE));
    ASSERT_EQ_I32(-2880, wp_action_typed_spacing("144", WP_TRUE));
    ASSERT_EQ_I32(0, wp_action_typed_spacing("145", WP_TRUE));
    ASSERT_EQ_I32(0, wp_action_typed_spacing("0.5", WP_TRUE));
}

void test_linespacing_dialog_sets_the_paragraphs(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_PARA_SPACING);
    wp_pos from, to;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_FORMAT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)"One\nTwo\nThree\n", 14, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    /* Double, on the caret's paragraph only. */
    window_host_next_choice(2);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Line Spacing", window_host_last_title());
    ASSERT_EQ_I32(480, spacing_of(&doc, 0));
    ASSERT_EQ_I32(0, spacing_of(&doc, 1));

    /* Lines..., 1.25, over a selection of the first two. */
    from.section = 0; from.paragraph = 0; from.offset = 0;
    to.section = 0;   to.paragraph = 1;   to.offset = 2;
    wp_keymap_set_selection(&ctx, from, to);
    window_host_next_choice(3);
    window_host_form_edit(0, "1.25", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_I32(300, spacing_of(&doc, 0));
    ASSERT_EQ_I32(300, spacing_of(&doc, 1));
    ASSERT_EQ_I32(0, spacing_of(&doc, 2));

    /* At least..., 18 pt. */
    window_host_next_choice(4);
    window_host_form_edit(0, "18", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_I32(-360, spacing_of(&doc, 1));

    /* A bad number changes nothing and says why. */
    window_host_next_choice(3);
    window_host_form_edit(0, "9", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Give a number of lines from 0.5 to 5, as 1.25", window_host_last_title());
    ASSERT_EQ_I32(-360, spacing_of(&doc, 1));

    /* Lines... 1 is single. */
    window_host_next_choice(3);
    window_host_form_edit(0, "1", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_I32(0, spacing_of(&doc, 1));

    /* Cancel changes nothing. */
    window_host_next_choice(WINDOW_HOST_CANCEL);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_I32(0, spacing_of(&doc, 1));

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* Format > Delete Style... (Atari Works' Delete Format): the style goes,
   its paragraphs keep their look in no style, and the styles after it
   keep theirs under their new numbers. */
void test_deletestyle_keeps_the_look(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_FORMAT_DELETESTYLE);
    u16 quote, note;
    const wp_para_style *ps;
    i32 before;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_FORMAT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)"One\nTwo\nThree\n", 14, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    /* Nothing to delete yet. */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("This document has no styles to delete", window_host_last_title());

    ASSERT_TRUE(wp_style_ensure(&doc, (const u8 *)"Quotation", 9, &quote) == WP_OK);
    ASSERT_TRUE(wp_style_ensure(&doc, (const u8 *)"Heading 1", 9, &note) == WP_OK);
    ASSERT_TRUE(note > quote);
    ASSERT_TRUE(wp_style_apply(&doc, 0, 0, quote) == WP_OK);
    ASSERT_TRUE(wp_style_apply(&doc, 0, 2, note) == WP_OK);
    before = doc.pstyles[doc.sections[0].paras[0].style].indent_left;
    ASSERT_EQ_I32(720, before);

    /* The first of the document's styles is Quotation. */
    window_host_next_choice(0);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Delete Style", window_host_last_title());
    ASSERT_EQ_U32(0, wp_style_find(&doc, (const u8 *)"Quotation", 9));
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[0].style);
    ASSERT_EQ_U32(0, ps->style_id);
    ASSERT_EQ_I32(before, ps->indent_left);                     /* the look stays */
    note = wp_style_find(&doc, (const u8 *)"Heading 1", 9);
    ASSERT_TRUE(note != 0);
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[2].style);
    ASSERT_EQ_U32(note, ps->style_id);                          /* renumbered with it */
    ASSERT_TRUE(wp_document_is_modified(&doc));

    /* Cancel deletes nothing: the backend's, and the list's own (the
       last item, there even when one style is left). */
    window_host_next_choice(WINDOW_HOST_CANCEL);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_style_find(&doc, (const u8 *)"Heading 1", 9) != 0);
    window_host_next_choice(1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_style_find(&doc, (const u8 *)"Heading 1", 9) != 0);
    ASSERT_TRUE(wp_style_delete(&doc, 0) == WP_ERR);
    ASSERT_TRUE(wp_style_delete(&doc, doc.named_count) == WP_ERR);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* Atari Works' ^K Copy Format and ^Y Paste Format are Define Style...
   and Style... under that keymap. */
void test_atariworks_copy_and_paste_format_keys(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_key_event k;
    wp_keymap_outcome out;

    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    memset(&k, 0, sizeof(k));
    k.mods = (u8)WP_MOD_CTRL;
    k.codepoint = 'k';
    out = wp_keymap_feed_key(&ctx, k, 0);
    ASSERT_EQ_U32((u32)WP_KEYMAP_RESULT_ACTION, out.kind);
    ASSERT_EQ_U32((u32)WP_ACT_FORMAT_DEFINESTYLE, out.action_id);
    k.codepoint = 'y';
    out = wp_keymap_feed_key(&ctx, k, 0);
    ASSERT_EQ_U32((u32)WP_KEYMAP_RESULT_ACTION, out.kind);
    ASSERT_EQ_U32((u32)WP_ACT_FORMAT_STYLE, out.action_id);
    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

static void para_text(wp_document *doc, u32 index, char *out)
{
    wp_section *sec = wp_document_section_get(doc, 0);
    wp_paragraph *para = wp_section_paragraph_get(sec, index);
    u16 i;
    u32 n = 0;

    for (i = 0; i < para->run_count; i++) {
        memcpy(out + n, wp_strpool_get(&doc->strings, para->runs[i].text), para->runs[i].text.length);
        n += para->runs[i].text.length;
    }
    out[n] = '\0';
}

/* Edit > Insert Date and Insert Time (Atari Works' Shift^D, Shift^T):
   the machine's clock as text at the caret, one Undo; a machine with no
   clock says so and types nothing. */
void test_insert_date_and_time(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    plat_datetime t;
    char text[24], buf[64];
    const wp_action *d = wp_action_find(WP_ACT_EDIT_INSERTDATE);
    const wp_action *tm = wp_action_find(WP_ACT_EDIT_INSERTTIME);
    wp_key_event k;
    wp_keymap_outcome out;

    memset(&t, 0, sizeof(t));
    t.year = 1992; t.month = 3; t.day = 7; t.hour = 9; t.minute = 5; t.second = 30;
    ASSERT_EQ_U32(12, wp_action_date_text(&t, 0, text, sizeof(text)));
    ASSERT_EQ_STR("7 March 1992", text);
    ASSERT_EQ_U32(5, wp_action_time_text(&t, text, sizeof(text)));
    ASSERT_EQ_STR("09:05", text);
    t.month = 13;
    ASSERT_EQ_U32(0, wp_action_date_text(&t, 0, text, sizeof(text)));
    t.month = 12; t.day = 24; t.year = 2026; t.hour = 23; t.minute = 59;

    ASSERT_TRUE(d != NULL && d->group == WP_MENU_EDIT && tm != NULL && tm->group == WP_MENU_EDIT);
    if (d == NULL || tm == NULL) return;
    /* Set before anything is allocated: where the clock can't be set
       (the Unix machines' harness) this skips the rest, and must leave
       nothing behind for the tests after it. */
    timer_host_set_clock(&t);
    ASSERT_TRUE(format_txt_import((const u8 *)"On \n", 4, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    wp_keymap_cursor(&ctx)->offset = 3;

    ASSERT_TRUE(d->handler(&ctx) == WP_OK);
    ASSERT_TRUE(tm->handler(&ctx) == WP_OK);
    para_text(&doc, 0, buf);
    ASSERT_EQ_STR("On 24 December 202623:59", buf);

    /* Shift^D and Shift^T under the Atari Works keys. */
    memset(&k, 0, sizeof(k));
    k.mods = (u8)(WP_MOD_CTRL | WP_MOD_SHIFT);
    k.codepoint = 'D';
    out = wp_keymap_feed_key(&ctx, k, 0);
    ASSERT_EQ_U32((u32)WP_KEYMAP_RESULT_ACTION, out.kind);
    ASSERT_EQ_U32((u32)WP_ACT_EDIT_INSERTDATE, out.action_id);
    k.codepoint = 'T';
    out = wp_keymap_feed_key(&ctx, k, 0);
    ASSERT_EQ_U32((u32)WP_ACT_EDIT_INSERTTIME, out.action_id);

    /* No clock: told so, nothing typed. */
    t.year = 0;
    timer_host_set_clock(&t);
    ASSERT_TRUE(d->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("This machine has no clock to ask", window_host_last_title());
    para_text(&doc, 0, buf);
    ASSERT_EQ_STR("On 24 December 202623:59", buf);
    timer_host_set_clock(NULL);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
