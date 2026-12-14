/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Outline text (M30 T30.3): the style kept by RTF (\outl) and by style
   sheets ('o'), Atari Works' Control+E, and Format > Outline placed
   right after Underline in every menu built from the action table. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "stylefile.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"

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

void test_outline_rtf_round_trip(void)
{
    static const char rtf[] = "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}\\f0\\fs24 plain {\\outl hollow}\\par}";
    wp_document doc, doc2;
    u8 buf[4096];
    u32 needed = 0;
    const wp_char_style *cs;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL && (cs->flags & WP_STYLE_OUTLINE) == 0);
    cs = style_at(&doc, 6);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(WP_STYLE_OUTLINE, cs->flags);

    ASSERT_TRUE(format_rtf_export(&doc, buf, sizeof(buf), &needed) == WP_OK);
    ASSERT_TRUE(needed < sizeof(buf));
    buf[needed] = 0;
    ASSERT_TRUE(strstr((const char *)buf, "\\outl") != NULL);
    ASSERT_TRUE(format_rtf_import(buf, needed, &doc2) == WP_OK);
    cs = style_at(&doc2, 6);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(WP_STYLE_OUTLINE, cs->flags);
    cs = style_at(&doc2, 0);
    ASSERT_TRUE(cs != NULL && (cs->flags & WP_STYLE_OUTLINE) == 0);
    wp_document_free(&doc2);
    wp_document_free(&doc);
}

void test_outline_style_sheet_letter(void)
{
    static const char sheet[] = "style=Hollow|size=14|styles=bo\n";
    wp_document doc;
    u8 out[1024];
    u32 defined = 0, len = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)"x\n", 2, &doc) == WP_OK);
    ASSERT_TRUE(wp_stylefile_read(&doc, (const u8 *)sheet, (u32)strlen(sheet), &defined) == WP_OK);
    ASSERT_EQ_U32(1, defined);
    ASSERT_TRUE(wp_stylefile_format(&doc, out, (u32)sizeof(out) - 1, &len) == WP_OK);
    out[len] = 0;
    ASSERT_TRUE(strstr((const char *)out, "styles=bo") != NULL);
    wp_document_free(&doc);
}

void test_outline_control_e_in_atari_works(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_key_event k;
    wp_keymap_outcome out;
    const wp_char_style *cs;
    u32 i;

    ASSERT_TRUE(format_txt_import((const u8 *)"Hello world\n", 12, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    memset(&k, 0, sizeof(k));
    k.special = (u16)WP_KEY_RIGHT;
    k.mods = (u8)WP_MOD_SHIFT;
    for (i = 0; i < 5; i++) (void)wp_keymap_feed_key(&ctx, k, 0);
    memset(&k, 0, sizeof(k));
    k.codepoint = 'e';
    k.mods = (u8)WP_MOD_CTRL;
    out = wp_keymap_feed_key(&ctx, k, 0);
    ASSERT_EQ_U32((u32)WP_KEYMAP_RESULT_ACTION, out.kind);
    ASSERT_EQ_U32((u32)WP_ACT_FORMAT_OUTLINE, out.action_id);
    ASSERT_TRUE(wp_action_find((wp_action_id)out.action_id)->handler(&ctx) == WP_OK);

    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(WP_STYLE_OUTLINE, cs->flags);
    cs = style_at(&doc, 6);
    ASSERT_TRUE(cs != NULL && (cs->flags & WP_STYLE_OUTLINE) == 0);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL && (cs->flags & WP_STYLE_OUTLINE) == 0);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_outline_menu_follows_underline(void)
{
    u32 i, under = 0, outl = 0, seen = 0;
    const wp_action *a;

    for (i = 0; (a = wp_action_menu_order(i)) != NULL && i < (u32)WP_ACT_COUNT; i++) {
        if (a->id == WP_ACT_FORMAT_UNDERLINE) under = i;
        if (a->id == WP_ACT_FORMAT_OUTLINE) { outl = i; seen++; }
    }
    ASSERT_EQ_U32(1, seen);
    ASSERT_EQ_U32(under + 1, outl);
    a = wp_action_find(WP_ACT_FORMAT_OUTLINE);
    ASSERT_TRUE(a != NULL && a->group == WP_MENU_FORMAT && a->handler != NULL);
}
