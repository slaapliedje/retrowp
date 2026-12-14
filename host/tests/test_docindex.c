/* SPDX-License-Identifier: GPL-2.0-or-later */
/* An index from marked entries (M30 T30.7): Tools > Mark Index Entry
   marks the selection (docindex.h), Tools > Index builds the index from
   the marks -- letters, entries sorted with case ignored, sub-entries
   under their main, pages merged into ranges -- in a section of its own
   in two columns, as one Undo step; again, it brings it up to date. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "layout.h"
#include "styles.h"
#include "docindex.h"
#include "format_txt.h"
#include "format_rtf.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"

static u32 ix_text(wp_document *doc, u32 si, u32 pi, char *out, u32 cap)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, si), pi);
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

static wp_pos ix_pos(u32 pi, u32 off)
{
    wp_pos p;
    p.section = 0; p.paragraph = pi; p.run = 0; p.offset = off;
    return p;
}

static void ix_mark(wp_document *doc, wp_undo_journal *j, u32 pi, u32 from, u32 to,
                    const char *main_text, const char *sub_text)
{
    ASSERT_TRUE(wp_index_mark(doc, j, ix_pos(pi, from), ix_pos(pi, to),
                              (const u8 *)main_text, (u32)strlen(main_text),
                              (const u8 *)sub_text, (u32)strlen(sub_text)) == WP_OK);
}

static void ix_page_break(wp_document *doc, u32 pi)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, 0), pi);
    wp_para_style ps = *wp_document_pstyle_get(doc, para->style);
    wp_pstyle h;
    ps.page_break_before = WP_BREAK_PAGE;
    ASSERT_TRUE(wp_document_pstyle_find_or_add(doc, &ps, &h) == WP_OK);
    para->style = h;
}

static const char k_ix_doc[] = "Apple pie\nbanana bread\nApple again\ncherry tart\nend\n";

/* "Apple" on pages 1 and 2 (once as "apple"), Fruit's banana on 1 and
   cherry on 2. The caret at the end of the text. */
static void ix_setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_pos *cur;
    ASSERT_TRUE(format_txt_import((const u8 *)k_ix_doc, (u32)strlen(k_ix_doc), doc) == WP_OK);
    ix_page_break(doc, 2);
    wp_undo_journal_init(journal);
    ix_mark(doc, journal, 0, 0, 5, "Apple", "");
    ix_mark(doc, journal, 1, 0, 6, "Fruit", "banana");
    ix_mark(doc, journal, 2, 0, 5, "apple", "");
    ix_mark(doc, journal, 3, 0, 6, "Fruit", "cherry");
    wp_app_ctx_init(ctx, WP_KEYMAP_ATARIWORKS, doc, journal);
    ctx->doc_loaded = WP_TRUE;
    cur = wp_keymap_cursor(ctx);
    cur->section = 0; cur->paragraph = 4; cur->run = 0; cur->offset = 3;
}

static void ix_expect(wp_document *doc, u32 si, u32 pi, u32 level, const char *want)
{
    char t[96];
    ix_text(doc, si, pi, t, sizeof(t));
    ASSERT_EQ_STR(want, t);
    ASSERT_EQ_U32(level, wp_index_level(doc, wp_section_paragraph_get(wp_document_section_get(doc, si), pi)));
}

void test_docindex_build_and_undo(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_TOOLS_INDEX);
    u32 si = 9, pi = 9, n = 0;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_TOOLS && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ix_setup(&doc, &journal, &ctx);
    ASSERT_EQ_U32(4, wp_index_mark_count(&doc));

    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_index_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(1, si); ASSERT_EQ_U32(0, pi); ASSERT_EQ_U32(6, n);
    ASSERT_EQ_U32(2, doc.section_count);
    ASSERT_EQ_U32(5, wp_document_section_get(&doc, 0)->para_count);
    ASSERT_EQ_U32(2, wp_document_section_get(&doc, 1)->columns);
    ASSERT_TRUE(wp_document_section_get(&doc, 0)->columns < 2);
    ix_expect(&doc, 1, 0, 3, "A");
    ix_expect(&doc, 1, 1, 1, "Apple, 1-2");
    ix_expect(&doc, 1, 2, 3, "F");
    ix_expect(&doc, 1, 3, 1, "Fruit");
    ix_expect(&doc, 1, 4, 2, "banana, 1");
    ix_expect(&doc, 1, 5, 2, "cherry, 2");
    ASSERT_EQ_U32(1, wp_keymap_cursor(&ctx)->section);
    ASSERT_EQ_U32(0, wp_keymap_cursor(&ctx)->paragraph);

    /* One Undo takes the index and its section away; Redo brings both. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(1, doc.section_count);
    ASSERT_EQ_U32(5, wp_document_section_get(&doc, 0)->para_count);
    ASSERT_TRUE(!wp_index_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(4, wp_index_mark_count(&doc));   /* the marks are older than the index */
    ASSERT_TRUE(wp_edit_redo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(2, doc.section_count);
    ASSERT_TRUE(wp_index_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(6, n);

    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_docindex_update_in_place(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_TOOLS_INDEX);
    u32 si = 9, pi = 9, n = 0;
    wp_bool changed = WP_TRUE;
    u32 lines = 0;

    if (a == NULL || a->handler == NULL) return;
    ix_setup(&doc, &journal, &ctx);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);

    /* "tart" marked too: a T and its line come at the end. */
    ix_mark(&doc, &journal, 3, 7, 11, "Tart", "");
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(2, doc.section_count);
    ASSERT_TRUE(wp_index_find(&doc, &si, &pi, &n));
    ASSERT_EQ_U32(1, si); ASSERT_EQ_U32(8, n);
    ix_expect(&doc, 1, 6, 3, "T");
    ix_expect(&doc, 1, 7, 1, "Tart, 2");

    /* Nothing new: a refresh changes nothing. */
    ASSERT_TRUE(wp_index_refresh(&doc, &journal, 0, 0, &lines, &changed) == WP_OK);
    ASSERT_TRUE(!changed);
    ASSERT_EQ_U32(8, lines);

    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_docindex_no_marks(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_TOOLS_INDEX);

    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)k_ix_doc, (u32)strlen(k_ix_doc), &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(1, doc.section_count);
    ASSERT_EQ_U32(5, wp_document_section_get(&doc, 0)->para_count);
    ASSERT_TRUE(!wp_undo_can_undo(&journal));
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* Typed beside a marked word, the text is not marked: marking is
   deliberate, and typing on must not drag the entry's page along. */
void test_docindex_typing_beside_a_mark(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_paragraph *para;
    wp_pos out;
    u16 ri;
    u32 marked = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)k_ix_doc, (u32)strlen(k_ix_doc), &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    ix_mark(&doc, &journal, 0, 0, 5, "Apple", "");
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, ix_pos(0, 5), (const u8 *)"s", 1, &out) == WP_OK);
    para = wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0);
    for (ri = 0; ri < para->run_count; ri++) {
        const wp_char_style *cs = wp_document_cstyle_get(&doc, para->runs[ri].style);
        if (cs != NULL && cs->xe != 0) marked += para->runs[ri].text.length;
    }
    ASSERT_EQ_U32(5, marked);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* The marked bytes of paragraph pi and the entry they carry. */
static u32 ix_marked(wp_document *doc, u32 pi, char *out, u32 cap, u16 *xe_out)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, 0), pi);
    u32 n = 0, k;
    u16 ri;
    *xe_out = 0;
    for (ri = 0; ri < para->run_count; ri++) {
        const wp_char_style *cs = wp_document_cstyle_get(doc, para->runs[ri].style);
        const u8 *b = wp_strpool_get(&doc->strings, para->runs[ri].text);
        if (cs == NULL || cs->xe == 0) continue;
        *xe_out = cs->xe;
        for (k = 0; k < para->runs[ri].text.length && n + 1 < cap; k++) out[n++] = (char)b[k];
    }
    out[n] = '\0';
    return n;
}

static void ix_entry(wp_document *doc, u16 xe, const char *main_text, const char *sub_text)
{
    const wp_index_entry *e = wp_document_xe_get(doc, xe);
    ASSERT_TRUE(e != NULL);
    if (e == NULL) return;
    ASSERT_EQ_U32((u32)strlen(main_text), e->main.length);
    ASSERT_TRUE(memcmp(wp_strpool_get(&doc->strings, e->main), main_text, e->main.length) == 0);
    ASSERT_EQ_U32((u32)strlen(sub_text), e->sub.length);
    if (e->sub.length > 0)
        ASSERT_TRUE(memcmp(wp_strpool_get(&doc->strings, e->sub), sub_text, e->sub.length) == 0);
}

/* RTF: RetroWP's marks go out as Word's \xe and come back exactly, a
   mark of two words and a sub-entry included. */
void test_docindex_rtf_round_trip(void)
{
    static const char txt[] = "Using Atari Works daily\nbanana bread\nmy word processor\n";
    static u8 buf[4096];
    wp_document doc, doc2;
    wp_undo_journal journal;
    char t[64];
    u32 needed = 0;
    u16 xe = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    ix_mark(&doc, &journal, 0, 6, 17, "Atari Works", "");
    ix_mark(&doc, &journal, 1, 0, 6, "Fruit", "banana");
    ix_mark(&doc, &journal, 2, 3, 17, "Software", "");   /* words that are not the entry's */
    ASSERT_TRUE(format_rtf_export(&doc, buf, sizeof(buf), &needed) == WP_OK);
    ASSERT_TRUE(strstr((const char *)buf, "{\\xe\\v Fruit\\:banana") != NULL);
    ASSERT_TRUE(format_rtf_import(buf, needed, &doc2) == WP_OK);
    ix_marked(&doc2, 0, t, sizeof(t), &xe);
    ASSERT_EQ_STR("Atari Works", t);
    ix_entry(&doc2, xe, "Atari Works", "");
    ix_text(&doc2, 0, 0, t, sizeof(t));
    ASSERT_EQ_STR("Using Atari Works daily", t);
    ix_marked(&doc2, 1, t, sizeof(t), &xe);
    ASSERT_EQ_STR("banana", t);
    ix_entry(&doc2, xe, "Fruit", "banana");
    ix_marked(&doc2, 2, t, sizeof(t), &xe);
    ASSERT_EQ_STR("word processor", t);
    ix_entry(&doc2, xe, "Software", "");
    ASSERT_TRUE(!doc2.modified);
    wp_document_free(&doc2);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* As Word writes them: an \xe after the word, and an XE field. */
void test_docindex_rtf_from_word(void)
{
    static const char rtf[] =
        "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}\\pard Apple pie{\\xe {\\v Apple}} is good\\par\n"
        "\\pard I like banana{\\field{\\*\\fldinst {XE \"Fruit:banana\"}}{\\fldrslt }} bread\\par\n}";
    wp_document doc;
    char t[64];
    u16 xe = 0;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    ix_text(&doc, 0, 0, t, sizeof(t));
    ASSERT_EQ_STR("Apple pie is good", t);
    ix_marked(&doc, 0, t, sizeof(t), &xe);
    ASSERT_EQ_STR("pie", t);              /* the word before it: "Apple" is not its end */
    ix_entry(&doc, xe, "Apple", "");
    ix_marked(&doc, 1, t, sizeof(t), &xe);
    ASSERT_EQ_STR("banana", t);           /* the sub-entry's own word */
    ix_entry(&doc, xe, "Fruit", "banana");
    wp_document_free(&doc);
}
