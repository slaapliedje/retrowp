/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Motions by the line as laid out on the page, rather than by the
   paragraph (editing.h): Final Writer's cursor keys move by both
   (docs/keymaps-native.md). They read the paragraph's layout cache, and a
   paragraph with no current layout counts as one line. */
#include <stddef.h>
#include "editing.h"
#include "layout.h"

static const wp_paragraph_layout *layout_of(const wp_document *doc, wp_pos pos)
{
    const wp_paragraph *para;
    const wp_paragraph_layout *lay;

    if (pos.section >= doc->section_count) return NULL;
    if (pos.paragraph >= doc->sections[pos.section].para_count) return NULL;
    para = &doc->sections[pos.section].paras[pos.paragraph];
    lay = (const wp_paragraph_layout *)para->layout;
    if (lay == NULL || para->layout_dirty || lay->line_count == 0) return NULL;
    return lay;
}

static int run_off_cmp(u32 run_a, u32 off_a, u32 run_b, u32 off_b)
{
    if (run_a != run_b) return run_a < run_b ? -1 : 1;
    if (off_a != off_b) return off_a < off_b ? -1 : 1;
    return 0;
}

/* Which line pos is on: the first that ends after it. A position on a
   soft break belongs to the line it starts. */
static u32 line_index(const wp_paragraph_layout *lay, wp_pos pos)
{
    u32 i;

    for (i = 0; i + 1 < lay->line_count; i++) {
        if (run_off_cmp(pos.run, pos.offset, lay->lines[i].end_run, lay->lines[i].end_offset) < 0) break;
    }
    return i;
}

static wp_pos at(wp_pos p, u32 run, u32 offset)
{
    p.run = run;
    p.offset = offset;
    return p;
}

static wp_pos line_start_of(const wp_paragraph_layout *lay, wp_pos pos, u32 i)
{
    return at(pos, lay->lines[i].start_run, lay->lines[i].start_offset);
}

/* A non-last line ends where the next starts, which is drawn on the next
   line; its end for the caret is before the space it broke at. */
static wp_pos line_end_of(const wp_document *doc, const wp_paragraph_layout *lay, wp_pos pos, u32 i)
{
    wp_pos e, b;
    wp_selection s;
    u8 c = 0;
    u32 n = 0;

    if (i + 1 >= lay->line_count) return wp_pos_line_end(doc, pos);
    e = at(pos, lay->lines[i].end_run, lay->lines[i].end_offset);
    b = wp_pos_prev(doc, e);
    if (wp_pos_compare(b, line_start_of(lay, pos, i)) < 0) return e;
    s.anchor = b;
    s.caret = e;
    if (wp_document_extract_text(doc, s, &c, 1, &n) == WP_OK && n == 1 && (c == ' ' || c == '\t')) return b;
    return e;
}

static wp_pos para_first(wp_pos pos, u32 paragraph)
{
    pos.paragraph = paragraph;
    pos.run = 0;
    pos.offset = 0;
    return pos;
}

wp_pos wp_pos_vline_start(const wp_document *doc, wp_pos pos)
{
    const wp_paragraph_layout *lay = layout_of(doc, pos);

    if (lay == NULL) return wp_pos_line_start(doc, pos);
    return line_start_of(lay, pos, line_index(lay, pos));
}

wp_pos wp_pos_vline_end(const wp_document *doc, wp_pos pos)
{
    const wp_paragraph_layout *lay = layout_of(doc, pos);

    if (lay == NULL) return wp_pos_line_end(doc, pos);
    return line_end_of(doc, lay, pos, line_index(lay, pos));
}

/* The start of the paragraph before's last line. */
static wp_pos prev_para_last_line(const wp_document *doc, wp_pos pos)
{
    wp_pos p;
    const wp_paragraph_layout *lay;

    if (pos.paragraph == 0) return pos;
    p = para_first(pos, pos.paragraph - 1u);
    lay = layout_of(doc, p);
    if (lay == NULL) return p;
    return line_start_of(lay, p, lay->line_count - 1u);
}

wp_pos wp_pos_vline_back(const wp_document *doc, wp_pos pos)
{
    const wp_paragraph_layout *lay = layout_of(doc, pos);
    wp_pos start;
    u32 i;

    if (lay == NULL) {
        start = wp_pos_line_start(doc, pos);
        return wp_pos_compare(start, pos) != 0 ? start : prev_para_last_line(doc, pos);
    }
    i = line_index(lay, pos);
    start = line_start_of(lay, pos, i);
    if (wp_pos_compare(start, pos) != 0) return start;
    if (i > 0) return line_start_of(lay, pos, i - 1u);
    return prev_para_last_line(doc, pos);
}

wp_pos wp_pos_vline_forward(const wp_document *doc, wp_pos pos)
{
    const wp_paragraph_layout *lay = layout_of(doc, pos);
    u32 i;

    if (lay != NULL) {
        i = line_index(lay, pos);
        if (i + 1 < lay->line_count) return line_start_of(lay, pos, i + 1u);
    }
    if (pos.section < doc->section_count &&
        pos.paragraph + 1u < doc->sections[pos.section].para_count) {
        return para_first(pos, pos.paragraph + 1u);
    }
    return wp_pos_line_end(doc, pos);   /* the last line: its end */
}

/* Up and Down: the nearest place on the line above or below to where the
   caret is drawn now. */
static wp_pos vline_step(wp_document *doc, wp_pos pos, wp_bool down)
{
    const wp_paragraph_layout *lay = layout_of(doc, pos), *tlay;
    wp_paragraph *para, *tpara;
    wp_pos t;
    u32 i, ti, run = 0, off = 0;
    i32 x;

    if (lay == NULL) return down ? wp_pos_paragraph_down(doc, pos) : wp_pos_paragraph_up(doc, pos);
    para = &doc->sections[pos.section].paras[pos.paragraph];
    i = line_index(lay, pos);
    x = lay->lines[i].x_twips +
        wp_line_cursor_x_twips(doc, para, &lay->lines[i], pos.run, pos.offset, 0);

    t = pos;
    if (down && i + 1 < lay->line_count) {
        ti = i + 1u;
        tlay = lay;
    } else if (!down && i > 0) {
        ti = i - 1u;
        tlay = lay;
    } else {
        if (down) {
            if (pos.paragraph + 1u >= doc->sections[pos.section].para_count) return wp_pos_line_end(doc, pos);
            t = para_first(pos, pos.paragraph + 1u);
        } else {
            if (pos.paragraph == 0) return wp_pos_line_start(doc, pos);
            t = para_first(pos, pos.paragraph - 1u);
        }
        tlay = layout_of(doc, t);
        if (tlay == NULL) return t;
        ti = down ? 0u : tlay->line_count - 1u;
    }
    tpara = &doc->sections[t.section].paras[t.paragraph];
    (void)wp_line_pos_at_x_twips(doc, tpara, &tlay->lines[ti], x - tlay->lines[ti].x_twips, 0, &run, &off);
    t = at(t, run, off);
    if (ti + 1 < tlay->line_count) {
        /* not past the line's own end, which is drawn on the next */
        wp_pos e = line_end_of(doc, tlay, t, ti);
        if (wp_pos_compare(t, e) > 0) t = e;
    }
    return t;
}

wp_pos wp_pos_vline_down(wp_document *doc, wp_pos pos) { return vline_step(doc, pos, WP_TRUE); }
wp_pos wp_pos_vline_up(wp_document *doc, wp_pos pos)   { return vline_step(doc, pos, WP_FALSE); }
