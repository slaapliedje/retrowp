/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "selunit.h"
#include "layout.h"
#include "utf8.h"

/* The codepoint between a and b (one character apart, same paragraph),
   or 0 when there is none. */
static u32 char_between(const wp_document *doc, wp_pos a, wp_pos b)
{
    wp_selection s;
    u8 buf[8];
    u32 n = 0, cp = 0;

    if (wp_pos_compare(a, b) == 0 || a.paragraph != b.paragraph || a.section != b.section) return 0;
    s.anchor = a;
    s.caret = b;
    if (wp_document_extract_text(doc, s, buf, sizeof(buf), &n) != WP_OK) return 0;
    return utf8_decode(buf, n, &cp) > 0 ? cp : 0;
}

static wp_pos para_start(wp_pos p)
{
    p.run = 0;
    p.offset = 0;
    return p;
}

static wp_pos para_end(const wp_document *doc, wp_pos p)
{
    const wp_section *sec = &doc->sections[p.section];
    const wp_paragraph *para = &sec->paras[p.paragraph];

    p.run = 0;
    p.offset = 0;
    if (para->run_count > 0) {
        p.run = (u32)para->run_count - 1u;
        p.offset = para->runs[p.run].text.length;
    }
    return p;
}

static wp_selection word_at(const wp_document *doc, wp_pos pos)
{
    wp_selection s;
    wp_pos next = wp_pos_next(doc, pos), prev;
    u32 cp = char_between(doc, pos, next);
    wp_wordclass cls;

    if (cp == 0) {                    /* at the paragraph's end: the word before */
        prev = wp_pos_prev(doc, pos);
        cp = char_between(doc, prev, pos);
        if (cp == 0) { s.anchor = pos; s.caret = pos; return s; }
        next = pos;
        pos = prev;
    }
    cls = wp_wordclass_of(cp);
    s.anchor = pos;
    s.caret = next;
    for (;;) {
        prev = wp_pos_prev(doc, s.anchor);
        cp = char_between(doc, prev, s.anchor);
        if (cp == 0 || wp_wordclass_of(cp) != cls) break;
        s.anchor = prev;
    }
    for (;;) {
        next = wp_pos_next(doc, s.caret);
        cp = char_between(doc, s.caret, next);
        if (cp == 0 || wp_wordclass_of(cp) != cls) break;
        s.caret = next;
    }
    return s;
}

static int run_off_cmp(u32 run_a, u32 off_a, u32 run_b, u32 off_b)
{
    if (run_a != run_b) return run_a < run_b ? -1 : 1;
    if (off_a != off_b) return off_a < off_b ? -1 : 1;
    return 0;
}

static wp_selection line_at(const wp_document *doc, wp_pos pos)
{
    const wp_paragraph *para = &doc->sections[pos.section].paras[pos.paragraph];
    const wp_paragraph_layout *layout = (const wp_paragraph_layout *)para->layout;
    wp_selection s;
    u32 i;

    s.anchor = para_start(pos);
    s.caret = para_end(doc, pos);
    if (layout == NULL || layout->line_count == 0) return s;
    for (i = 0; i < layout->line_count; i++) {
        const wp_line *ln = &layout->lines[i];
        if (i + 1 == layout->line_count ||
            run_off_cmp(pos.run, pos.offset, ln->end_run, ln->end_offset) < 0) {
            s.anchor.run = ln->start_run;
            s.anchor.offset = ln->start_offset;
            if (i + 1 < layout->line_count) {
                s.caret.run = ln->end_run;
                s.caret.offset = ln->end_offset;
            }
            break;
        }
    }
    return s;
}

static wp_bool is_blank(u32 cp)
{
    return (wp_bool)(cp == ' ' || cp == '\t' || cp == 0xA0);
}

static wp_selection word_space_at(const wp_document *doc, wp_pos pos)
{
    wp_selection s = word_at(doc, pos);
    wp_pos next;

    for (;;) {
        next = wp_pos_next(doc, s.caret);
        if (!is_blank(char_between(doc, s.caret, next))) break;
        s.caret = next;
    }
    return s;
}

static wp_selection sentence_at(const wp_document *doc, wp_pos pos)
{
    wp_selection s;
    wp_pos next = wp_pos_next(doc, pos);

    /* From just inside the sentence, so a click on its first letter
       finds this sentence and not the one before. */
    if (char_between(doc, pos, next) == 0) next = pos;
    s.anchor = wp_pos_sentence_backward(doc, next);
    if (s.anchor.paragraph != pos.paragraph || s.anchor.section != pos.section) s.anchor = para_start(pos);
    s.caret = wp_pos_sentence_forward(doc, s.anchor);
    if (s.caret.paragraph != pos.paragraph || s.caret.section != pos.section) s.caret = para_end(doc, pos);
    return s;
}

wp_selection wp_selunit_at(const wp_document *doc, wp_pos pos, wp_selunit unit)
{
    wp_selection s;

    s.anchor = pos;
    s.caret = pos;
    if (doc == NULL || pos.section >= doc->section_count ||
        pos.paragraph >= doc->sections[pos.section].para_count) return s;
    switch (unit) {
    case WP_SELUNIT_WORD: return word_at(doc, pos);
    case WP_SELUNIT_WORD_SPACE: return word_space_at(doc, pos);
    case WP_SELUNIT_SENTENCE: return sentence_at(doc, pos);
    case WP_SELUNIT_LINE: return line_at(doc, pos);
    case WP_SELUNIT_PARA:
        s.anchor = para_start(pos);
        s.caret = para_end(doc, pos);
        return s;
    case WP_SELUNIT_CHAR:
    default:
        return s;
    }
}

wp_selection wp_selunit_extend(wp_selection first, wp_selection now)
{
    wp_selection s;

    if (wp_pos_compare(now.anchor, first.anchor) < 0) {
        s.anchor = first.caret;
        s.caret = now.anchor;
    } else {
        s.anchor = first.anchor;
        s.caret = wp_pos_compare(now.caret, first.caret) > 0 ? now.caret : first.caret;
    }
    return s;
}
