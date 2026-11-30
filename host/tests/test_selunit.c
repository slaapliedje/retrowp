/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "selunit.h"
#include "layout.h"

static void one_para(wp_document *doc, const char *text)
{
    u32 sec_idx, para_idx;
    wp_section *sec;
    wp_paragraph *para;
    wp_span span;
    u16 run_idx;

    ASSERT_TRUE(wp_document_init(doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(doc, &sec_idx) == WP_OK);
    sec = wp_document_section_get(doc, sec_idx);
    ASSERT_TRUE(wp_section_paragraph_add(sec, &para_idx) == WP_OK);
    para = wp_section_paragraph_get(sec, para_idx);
    ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)text, (u32)strlen(text), &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(para, span, doc->default_cstyle, &run_idx) == WP_OK);
}

static wp_pos at(u32 offset)
{
    wp_pos p;
    p.section = 0;
    p.paragraph = 0;
    p.run = 0;
    p.offset = offset;
    return p;
}

void test_selunit_word_line_and_paragraph(void)
{
    wp_document doc;
    wp_selection s;
    wp_paragraph_layout lay;
    wp_line lines[2];

    one_para(&doc, "Hello, big world");
    s = wp_selunit_at(&doc, at(2), WP_SELUNIT_WORD);
    ASSERT_EQ_U32(s.anchor.offset, 0);
    ASSERT_EQ_U32(s.caret.offset, 5);
    s = wp_selunit_at(&doc, at(5), WP_SELUNIT_WORD);        /* the comma alone */
    ASSERT_EQ_U32(s.anchor.offset, 5);
    ASSERT_EQ_U32(s.caret.offset, 6);
    s = wp_selunit_at(&doc, at(16), WP_SELUNIT_WORD);       /* at the end: the last word */
    ASSERT_EQ_U32(s.anchor.offset, 11);
    ASSERT_EQ_U32(s.caret.offset, 16);
    s = wp_selunit_at(&doc, at(9), WP_SELUNIT_PARA);
    ASSERT_EQ_U32(s.anchor.offset, 0);
    ASSERT_EQ_U32(s.caret.offset, 16);
    s = wp_selunit_at(&doc, at(9), WP_SELUNIT_LINE);        /* no layout: the paragraph */
    ASSERT_EQ_U32(s.caret.offset, 16);

    /* Two display lines, "Hello, big " and "world". */
    memset(&lay, 0, sizeof(lay));
    memset(lines, 0, sizeof(lines));
    lines[0].end_offset = 11;
    lines[1].start_offset = 11;
    lines[1].end_offset = 16;
    lay.lines = lines;
    lay.line_count = 2;
    doc.sections[0].paras[0].layout = &lay;
    s = wp_selunit_at(&doc, at(3), WP_SELUNIT_LINE);
    ASSERT_EQ_U32(s.anchor.offset, 0);
    ASSERT_EQ_U32(s.caret.offset, 11);
    s = wp_selunit_at(&doc, at(11), WP_SELUNIT_LINE);
    ASSERT_EQ_U32(s.anchor.offset, 11);
    ASSERT_EQ_U32(s.caret.offset, 16);
    doc.sections[0].paras[0].layout = NULL;
    wp_document_free(&doc);
}

void test_selunit_drag_extends_by_whole_units(void)
{
    wp_document doc;
    wp_selection first, now, s;

    one_para(&doc, "one two three");
    first = wp_selunit_at(&doc, at(5), WP_SELUNIT_WORD);    /* "two" */
    now = wp_selunit_at(&doc, at(10), WP_SELUNIT_WORD);     /* into "three" */
    s = wp_selunit_extend(first, now);
    ASSERT_EQ_U32(s.anchor.offset, 4);
    ASSERT_EQ_U32(s.caret.offset, 13);
    now = wp_selunit_at(&doc, at(1), WP_SELUNIT_WORD);      /* back into "one" */
    s = wp_selunit_extend(first, now);
    ASSERT_EQ_U32(s.anchor.offset, 7);                      /* anchored at "two"'s far end */
    ASSERT_EQ_U32(s.caret.offset, 0);
    s = wp_selunit_extend(first, first);
    ASSERT_EQ_U32(s.anchor.offset, 4);
    ASSERT_EQ_U32(s.caret.offset, 7);
    wp_document_free(&doc);
}
