/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "layout.h"
#include "format_txt.h"
#include "editing.h"
#include "metrics_host.h"
#include "mem_host.h"
#include "pageview.h"

/* Host stub metrics (platform/host/metrics_host.c): cell_width =
   size_twips/2, ascent = size_twips, descent = size_twips/4, leading =
   0. At the default cstyle's size_twips = 240: cell_width = 120
   twips/char, height = 240 + 60 + 0 = 300. Every width/height assertion
   below is hand-computed from those two constants (T3.1 AC). */

void test_layout_greedy_wrap_hand_computed_fixture(void)
{
    wp_document doc;
    wp_paragraph *para;
    wp_paragraph_layout *layout;
    static const char *text = "The quick brown fox jumps\n";

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    para = wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0);

    /* "The"=360 "quick"=600 "brown"=600 "fox"=360 "jumps"=600, spaces=120 each.
       At width 1100: "The quick"=360+120+600=1080 fits; +"brown" would be
       1080+120+600=1800, doesn't -- matches the hand trace in docs/layout.md's
       greedy algorithm description. */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1100) == WP_OK);
    layout = (wp_paragraph_layout *)para->layout;
    ASSERT_TRUE(layout != NULL);
    ASSERT_EQ_U32(layout->line_count, 3);
    ASSERT_EQ_U32(layout->lines[0].width_twips, 1080); /* "The quick" */
    ASSERT_EQ_U32(layout->lines[1].width_twips, 1080); /* "brown fox" */
    ASSERT_EQ_U32(layout->lines[2].width_twips, 600);  /* "jumps" */
    ASSERT_EQ_U32(layout->lines[0].height_twips, 300);

    /* Narrow enough that no two words fit together -- one word per line. */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1000) == WP_OK);
    ASSERT_EQ_U32(layout->line_count, 5);

    wp_document_free(&doc);
}

void test_layout_single_word_wider_than_column_overflows(void)
{
    wp_document doc;
    wp_paragraph *para;
    wp_paragraph_layout *layout;
    static const char *text = "supercalifragilistic\n";

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    para = wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0);

    /* 20 chars * 120 = 2400 twips, but column is only 500 -- must still
       place it as one line (overflowing), never split mid-word. */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 500) == WP_OK);
    layout = (wp_paragraph_layout *)para->layout;
    ASSERT_EQ_U32(layout->line_count, 1);
    ASSERT_EQ_U32(layout->lines[0].width_twips, 2400);

    wp_document_free(&doc);
}

void test_layout_empty_paragraph_gets_one_zero_width_line(void)
{
    wp_document doc;
    u32 sec_idx, para_idx;
    wp_section *sec;
    wp_paragraph *para;
    wp_paragraph_layout *layout;

    ASSERT_TRUE(wp_document_init(&doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(&doc, &sec_idx) == WP_OK);
    sec = wp_document_section_get(&doc, sec_idx);
    ASSERT_TRUE(wp_section_paragraph_add(sec, &para_idx) == WP_OK);
    para = wp_section_paragraph_get(sec, para_idx);

    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1000) == WP_OK);
    layout = (wp_paragraph_layout *)para->layout;
    ASSERT_EQ_U32(layout->line_count, 1);
    ASSERT_EQ_U32(layout->lines[0].width_twips, 0);
    ASSERT_EQ_U32(layout->lines[0].height_twips, 300); /* doc->default_cstyle */

    wp_document_free(&doc);
}

/* A word deliberately split across two runs (as insert/delete naturally
   produce -- docs/editing.md) must be treated as ONE token: measured by
   summing each run-fragment's width, and never broken mid-word. */
void test_layout_word_spanning_run_boundary_is_one_token(void)
{
    wp_document doc;
    u32 sec_idx, para_idx;
    wp_section *sec;
    wp_paragraph *para;
    wp_span span;
    u16 run_idx;
    wp_paragraph_layout *layout;

    ASSERT_TRUE(wp_document_init(&doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(&doc, &sec_idx) == WP_OK);
    sec = wp_document_section_get(&doc, sec_idx);
    ASSERT_TRUE(wp_section_paragraph_add(sec, &para_idx) == WP_OK);
    para = wp_section_paragraph_get(sec, para_idx);

    /* "wor" + "d" + " there" -- "word" spans runs 0 and 1. */
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"wor", 3, &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(para, span, doc.default_cstyle, &run_idx) == WP_OK);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"d", 1, &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(para, span, doc.default_cstyle, &run_idx) == WP_OK);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)" there", 6, &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(para, span, doc.default_cstyle, &run_idx) == WP_OK);

    /* "word"=480, " "=120, "there"=600. Wide enough for all of it: 1 line. */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1200) == WP_OK);
    layout = (wp_paragraph_layout *)para->layout;
    ASSERT_EQ_U32(layout->line_count, 1);
    ASSERT_EQ_U32(layout->lines[0].width_twips, 1200);

    /* Narrow enough that "word" (480) fits alone but "there" (600, after
       the elided space) must wrap to a new line -- proves "word" itself
       was never split even though it crosses a run boundary mid-token. */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 500) == WP_OK);
    ASSERT_EQ_U32(layout->line_count, 2);
    ASSERT_EQ_U32(layout->lines[0].width_twips, 480);
    ASSERT_EQ_U32(layout->lines[0].end_run, 1); /* "word" ends inside run 1 ("d") */
    ASSERT_EQ_U32(layout->lines[1].width_twips, 600);

    wp_document_free(&doc);
}

/* T3.3 AC: editing paragraph K relayouts K (and following only if
   reflow needed). Proven quantitatively via metrics_host's measure-call
   counter (docs/layout.md), not just by trusting the code path:
   repaginating after editing ONE paragraph out of five must cost far
   fewer plat_measure_text calls than a full from-scratch pagination of
   the same document. */
void test_layout_editing_one_paragraph_does_not_remeasure_whole_document(void)
{
    static const char *text =
        "alpha beta gamma delta\n"
        "epsilon zeta eta theta\n"
        "iota kappa lambda mu\n"
        "nu xi omicron pi\n"
        "rho sigma tau upsilon\n";
    wp_document full_doc;
    wp_pagination full_pg;
    u32 full_count;

    wp_document incr_doc;
    wp_pagination incr_pg;
    u32 incr_count;
    wp_section *sec;
    wp_paragraph *para;
    wp_undo_journal journal;
    wp_pos pos, out_pos;

    /* Baseline: full from-scratch pagination of the whole document. */
    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &full_doc) == WP_OK);
    sec = wp_document_section_get(&full_doc, 0);
    sec->page_width = 100000; sec->margin_left = 0; sec->margin_right = 0;
    sec->page_height = 100000; sec->margin_top = 0; sec->margin_bottom = 0;

    metrics_host_reset_measure_count();
    ASSERT_TRUE(wp_document_paginate(&full_doc, &full_pg) == WP_OK);
    full_count = metrics_host_measure_call_count();
    ASSERT_TRUE(full_count > 0);

    wp_pagination_free(&full_pg);
    wp_document_free(&full_doc);

    /* Incremental: paginate once to lay out everything and clear all
       dirty flags, edit ONE paragraph, then paginate again. */
    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &incr_doc) == WP_OK);
    sec = wp_document_section_get(&incr_doc, 0);
    sec->page_width = 100000; sec->margin_left = 0; sec->margin_right = 0;
    sec->page_height = 100000; sec->margin_top = 0; sec->margin_bottom = 0;

    ASSERT_TRUE(wp_document_paginate(&incr_doc, &incr_pg) == WP_OK);
    wp_pagination_free(&incr_pg);

    wp_undo_journal_init(&journal);
    para = wp_section_paragraph_get(sec, 2); /* "iota kappa lambda mu" */
    pos.section = 0; pos.paragraph = 2; pos.run = 0; pos.offset = 0;
    ASSERT_TRUE(wp_edit_insert_text(&incr_doc, &journal, pos, (const u8 *)"X", 1, &out_pos) == WP_OK);
    ASSERT_TRUE(para->layout_dirty); /* only paragraph 2 is dirty */

    metrics_host_reset_measure_count();
    ASSERT_TRUE(wp_document_paginate(&incr_doc, &incr_pg) == WP_OK);
    incr_count = metrics_host_measure_call_count();

    /* 5 roughly-equal paragraphs; editing 1 should cost roughly 1/5 of
       a full pass, comfortably under half even with rounding/overhead. */
    ASSERT_TRUE(incr_count > 0);
    ASSERT_TRUE(incr_count < full_count / 2);

    wp_undo_journal_free(&journal);
    wp_pagination_free(&incr_pg);
    wp_document_free(&incr_doc);
}

/* T20.9: a paragraph whose layout runs out of memory is left dirty. It
   already holds the new width and no lines, so without that every
   "skip the clean ones" caller passed it over for good -- the DOS blank
   page, which stayed blank even after memory was freed. */
void test_layout_failed_relayout_stays_dirty(void)
{
    wp_document doc;
    wp_paragraph *para;
    wp_paragraph_layout *layout;
    static const char *text = "The quick brown fox jumps\n";

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    para = wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0);
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1100) == WP_OK);
    ASSERT_TRUE(!para->layout_dirty);

    mem_host_fail_after(0);                       /* every request fails */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1000) != WP_OK);
    mem_host_fail_after(-1);
    layout = (wp_paragraph_layout *)para->layout;
    ASSERT_TRUE(layout != NULL);
    ASSERT_EQ_U32(layout->wrap_twips, 1000);       /* the trap: new width... */
    ASSERT_EQ_U32(layout->line_count, 0);          /* ...and nothing to draw */
    ASSERT_TRUE(para->layout_dirty);               /* so it must be retried */

    ASSERT_TRUE(wp_paragraph_relayout(&doc, para, 1000) == WP_OK);
    ASSERT_EQ_U32(layout->line_count, 5);
    ASSERT_TRUE(!para->layout_dirty);
    wp_document_free(&doc);
}

/* wp_pageview_relayout says when it came up short, and the news comes
   once per shortage: not at every repaint, but again after a success. */
void test_pageview_short_news_once_per_shortage(void)
{
    wp_document doc;
    static const char *text = "One paragraph.\nAnother one.\n";

    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), &doc) == WP_OK);
    (void)wp_pageview_short_news();                /* whatever an earlier test left */

    mem_host_fail_after(0);
    (void)wp_pageview_relayout(&doc, 9360);
    ASSERT_TRUE(wp_pageview_relayout_short());
    ASSERT_TRUE(wp_pageview_short_news());
    ASSERT_TRUE(!wp_pageview_short_news());        /* told once */
    (void)wp_pageview_relayout(&doc, 9360);        /* the next repaint, still short */
    ASSERT_TRUE(wp_pageview_relayout_short());
    ASSERT_TRUE(!wp_pageview_short_news());        /* not told again */
    mem_host_fail_after(-1);

    (void)wp_pageview_relayout(&doc, 9360);        /* memory back: retried, laid out */
    ASSERT_TRUE(!wp_pageview_relayout_short());
    ASSERT_TRUE(!wp_pageview_short_news());
    ASSERT_TRUE(doc.sections[0].paras[0].layout != NULL);
    ASSERT_TRUE(((wp_paragraph_layout *)doc.sections[0].paras[0].layout)->line_count > 0);

    doc.sections[0].paras[1].layout_dirty = WP_TRUE;
    mem_host_fail_after(0);
    (void)wp_pageview_relayout(&doc, 9360);        /* a second shortage is news again */
    mem_host_fail_after(-1);
    ASSERT_TRUE(wp_pageview_short_news());
    wp_document_free(&doc);
}

/* -- Japanese (M27 T27.2): lines break between wide characters -------- */

/* The byte offset where line k starts, and the line count, after laying
   the one paragraph of utf8 out at width twips. A wide character is two
   host cells, 240 twips, and three bytes. */
static u32 ja_layout(wp_document *doc, const char *utf8, i32 width)
{
    wp_paragraph *para;

    if (format_txt_import((const u8 *)utf8, (u32)strlen(utf8), doc) != WP_OK) return 0;
    para = wp_section_paragraph_get(wp_document_section_get(doc, 0), 0);
    if (wp_paragraph_relayout(doc, para, width) != WP_OK) return 0;
    return ((wp_paragraph_layout *)para->layout)->line_count;
}

static const wp_line *ja_line(wp_document *doc, u32 k)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, 0), 0);
    return &((wp_paragraph_layout *)para->layout)->lines[k];
}

/* No spaces, yet four to a line at 1000 twips: 日本語の / テスト。 */
void test_layout_japanese_breaks_between_characters(void)
{
    wp_document doc;

    ASSERT_EQ_U32(ja_layout(&doc, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x81\xae"
                                  "\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88\xe3\x80\x82\n", 1000), 2);
    ASSERT_EQ_U32(ja_line(&doc, 0)->width_twips, 960);
    ASSERT_EQ_U32(ja_line(&doc, 1)->start_offset, 12);
    ASSERT_EQ_U32(ja_line(&doc, 1)->width_twips, 960);
    wp_document_free(&doc);
}

/* Kinsoku: 。 never starts a line, so あいう。えお at three to a line is
   あい / う。え / お; 「 never ends one, so あい「うえ is あい / 「うえ. */
void test_layout_japanese_kinsoku(void)
{
    wp_document doc;

    ASSERT_EQ_U32(ja_layout(&doc, "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x80\x82"
                                  "\xe3\x81\x88\xe3\x81\x8a\n", 720), 3);
    ASSERT_EQ_U32(ja_line(&doc, 0)->width_twips, 480);
    ASSERT_EQ_U32(ja_line(&doc, 1)->start_offset, 6);
    ASSERT_EQ_U32(ja_line(&doc, 2)->start_offset, 15);
    wp_document_free(&doc);

    ASSERT_EQ_U32(ja_layout(&doc, "\xe3\x81\x82\xe3\x81\x84\xe3\x80\x8c\xe3\x81\x86"
                                  "\xe3\x81\x88\n", 720), 2);
    ASSERT_EQ_U32(ja_line(&doc, 0)->width_twips, 480);
    ASSERT_EQ_U32(ja_line(&doc, 1)->start_offset, 6);
    wp_document_free(&doc);
}

/* Latin inside stays whole: ABCあいう is ABCあ / いう at 600 twips; at
   240 ABC overflows its own line rather than splitting. A space still
   breaks as ever: あいう えお at 1000 is あいう / えお. */
void test_layout_japanese_with_latin_and_spaces(void)
{
    wp_document doc;

    ASSERT_EQ_U32(ja_layout(&doc, "ABC\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\n", 600), 2);
    ASSERT_EQ_U32(ja_line(&doc, 0)->width_twips, 600);
    ASSERT_EQ_U32(ja_line(&doc, 1)->start_offset, 6);
    wp_document_free(&doc);

    ASSERT_EQ_U32(ja_layout(&doc, "ABC\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\n", 240), 4);
    ASSERT_EQ_U32(ja_line(&doc, 0)->width_twips, 360);
    ASSERT_EQ_U32(ja_line(&doc, 1)->start_offset, 3);
    wp_document_free(&doc);

    ASSERT_EQ_U32(ja_layout(&doc, "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86 \xe3\x81\x88\xe3\x81\x8a\n", 1000), 2);
    ASSERT_EQ_U32(ja_line(&doc, 0)->width_twips, 720);
    ASSERT_EQ_U32(ja_line(&doc, 1)->start_offset, 10);
    wp_document_free(&doc);
}

/* A paragraph of 900 kana -- past the 512 tokens a paragraph has, which
   one per character would have cut off -- is laid out to its end. */
void test_layout_japanese_long_paragraph_whole(void)
{
    static char text[900 * 3 + 2];
    wp_document doc;
    u32 i, n;

    for (i = 0; i < 900; i++) memcpy(text + i * 3, "\xe3\x81\x82", 3);
    text[900 * 3] = '\n';
    text[900 * 3 + 1] = '\0';
    n = ja_layout(&doc, text, 1000);
    ASSERT_EQ_U32(n, 225);
    ASSERT_EQ_U32(ja_line(&doc, n - 1)->start_offset, 224 * 4 * 3);
    ASSERT_EQ_U32(ja_line(&doc, n - 1)->end_offset, 900 * 3);
    wp_document_free(&doc);
}

/* A paragraph far past the 512 tokens laid out at a time -- in one run,
   and in runs that change mid-word -- is laid out to its end, each line
   just as it is in a paragraph that starts there. */
void test_layout_long_paragraph_whole(void)
{
    static char text[24002];
    static const u32 lens[4] = { 1530, 1540, 9000, 24000 };
    wp_document doc;
    const wp_paragraph_layout *l;
    u32 k, i, n;

    for (k = 0; k < 8; k++) {
        u32 len = lens[k % 4];
        for (i = 0; i < len; i++) text[i] = (char)(i % 6 == 5 ? ' ' : 'x');
        text[len - 1] = 'x';
        text[len] = '\n';
        text[len + 1] = '\0';
        ASSERT_TRUE(format_txt_import((const u8 *)text, len + 1, &doc) == WP_OK);
        if (k >= 4) {
            wp_undo_journal j;
            wp_style_delta d;
            memset(&d, 0, sizeof(d));
            d.flags_set = WP_STYLE_UNDERLINE;
            wp_undo_journal_init(&j);
            for (i = 0; i + 70 < len; i += 70) {   /* the last run holds the rest */
                wp_pos a, b;
                memset(&a, 0, sizeof(a));
                a.run = doc.sections[0].paras[0].run_count - 1u;
                a.offset = 20;
                b = a;
                b.offset = 55;
                ASSERT_TRUE(wp_edit_style_range(&doc, &j, a, b, &d) == WP_OK);
            }
            wp_undo_journal_free(&j);
        }
        ASSERT_TRUE(wp_paragraph_relayout(&doc, &doc.sections[0].paras[0], 9360) == WP_OK);
        l = (const wp_paragraph_layout *)doc.sections[0].paras[0].layout;
        n = l->line_count;
        ASSERT_TRUE(n > 2);
        ASSERT_EQ_U32(l->lines[n - 1].end_run, (u32)doc.sections[0].paras[0].run_count - 1);
        ASSERT_EQ_U32(l->lines[n - 1].end_offset, doc.sections[0].paras[0].runs[doc.sections[0].paras[0].run_count - 1].text.length);
        for (i = 1; i + 1 < n; i++) ASSERT_EQ_U32(l->lines[i].width_twips, l->lines[0].width_twips);
        wp_document_free(&doc);
    }
}
