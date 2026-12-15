/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Margin notes (M30 T30.8). See annot.h. */
#include <string.h>
#include "annot.h"
#include "utf8.h"

typedef struct { u32 si, pi, ri; } at_run;

static wp_paragraph *para_of(wp_document *doc, u32 si, u32 pi)
{
    if (si >= doc->section_count || pi >= doc->sections[si].para_count) return NULL;
    return &doc->sections[si].paras[pi];
}

static u16 run_cmt(wp_document *doc, const at_run *r)
{
    wp_paragraph *para = para_of(doc, r->si, r->pi);
    const wp_char_style *cs;
    if (para == NULL || r->ri >= para->run_count) return 0;
    cs = wp_document_cstyle_get(doc, para->runs[r->ri].style);
    return cs != NULL ? cs->cmt : 0;
}

/* The run before / after, across paragraphs and sections; WP_FALSE at
   the document's ends. Paragraphs with no runs are passed over. */
static wp_bool prev_run(wp_document *doc, at_run *r)
{
    if (r->ri > 0) { r->ri--; return WP_TRUE; }
    for (;;) {
        if (r->pi > 0) r->pi--;
        else {
            if (r->si == 0) return WP_FALSE;
            r->si--;
            if (doc->sections[r->si].para_count == 0) continue;
            r->pi = doc->sections[r->si].para_count - 1u;
        }
        {
            wp_paragraph *para = para_of(doc, r->si, r->pi);
            if (para != NULL && para->run_count > 0) { r->ri = (u32)para->run_count - 1u; return WP_TRUE; }
        }
    }
}

static wp_bool next_run(wp_document *doc, at_run *r)
{
    wp_paragraph *para = para_of(doc, r->si, r->pi);
    if (para != NULL && r->ri + 1u < para->run_count) { r->ri++; return WP_TRUE; }
    for (;;) {
        r->pi++;
        if (r->si >= doc->section_count) return WP_FALSE;
        if (r->pi >= doc->sections[r->si].para_count) {
            r->si++;
            r->pi = (u32)-1;   /* ++ makes it 0 */
            if (r->si >= doc->section_count) return WP_FALSE;
            continue;
        }
        para = para_of(doc, r->si, r->pi);
        if (para != NULL && para->run_count > 0) { r->ri = 0; return WP_TRUE; }
    }
}

/* Does a note start at run r: noted, and the run before not this note? */
static u16 starts_here(wp_document *doc, const at_run *r)
{
    u16 c = run_cmt(doc, r);
    at_run p = *r;
    if (c == 0) return 0;
    if (prev_run(doc, &p) && run_cmt(doc, &p) == c) return 0;
    return c;
}

static wp_pos pos_of(const at_run *r, u32 offset)
{
    wp_pos p;
    p.section = r->si;
    p.paragraph = r->pi;
    p.run = r->ri;
    p.offset = offset;
    return p;
}

u16 wp_annot_at(wp_document *doc, wp_pos pos, wp_pos *start, wp_pos *end)
{
    wp_paragraph *para = para_of(doc, pos.section, pos.paragraph);
    at_run r, s, e, t;
    u16 c = 0;

    if (para == NULL || para->run_count == 0 || pos.run >= para->run_count) return 0;
    /* An offset past its run's end counts on into the runs after it. */
    while (pos.offset > para->runs[pos.run].text.length && pos.run + 1u < para->run_count) {
        pos.offset -= para->runs[pos.run].text.length;
        pos.run++;
    }
    if (pos.offset > para->runs[pos.run].text.length) pos.offset = para->runs[pos.run].text.length;
    r.si = pos.section; r.pi = pos.paragraph; r.ri = pos.run;
    /* The character after the caret... */
    if (pos.offset < para->runs[pos.run].text.length) c = run_cmt(doc, &r);
    else if (pos.run + 1u < para->run_count) {
        t = r; t.ri++;
        c = run_cmt(doc, &t);
        if (c != 0) r = t;
    }
    /* ...else the one before it. */
    if (c == 0) {
        if (pos.offset > 0) c = run_cmt(doc, &r);
        else if (pos.run > 0) { t = r; t.ri--; c = run_cmt(doc, &t); if (c != 0) r = t; }
    }
    if (c == 0) return 0;

    s = r;
    t = r;
    while (prev_run(doc, &t) && run_cmt(doc, &t) == c) s = t;
    e = r;
    t = r;
    while (next_run(doc, &t) && run_cmt(doc, &t) == c) e = t;
    if (start != NULL) *start = pos_of(&s, 0);
    if (end != NULL) *end = pos_of(&e, para_of(doc, e.si, e.pi)->runs[e.ri].text.length);
    return c;
}

wp_status wp_annot_set(wp_document *doc, wp_undo_journal *journal, wp_pos start, wp_pos end,
                       const u8 *text, u32 len, u16 *id_out)
{
    wp_style_delta d;
    u16 id = 0;
    wp_status st;

    if (id_out != NULL) *id_out = 0;
    if (wp_pos_compare(start, end) == 0) return WP_RANGE;
    if (text == NULL) len = 0;
    if (len > 0) {
        st = wp_document_cmt_add(doc, text, len, &id);
        if (st != WP_OK) return st;
    }
    memset(&d, 0, sizeof(d));
    d.set_cmt = 1;
    d.cmt = id;
    st = wp_edit_style_range(doc, journal, start, end, &d);
    if (st == WP_OK && id_out != NULL) *id_out = id;
    return st;
}

/* The first run of the document, WP_FALSE when it has none. */
static wp_bool first_run(wp_document *doc, at_run *r)
{
    wp_paragraph *para;
    r->si = 0; r->pi = 0; r->ri = 0;
    if (doc->section_count == 0) return WP_FALSE;
    para = para_of(doc, 0, 0);
    if (para != NULL && para->run_count > 0) return WP_TRUE;
    return next_run(doc, r);
}

wp_bool wp_annot_next(wp_document *doc, wp_pos from, wp_pos *start)
{
    wp_pos key = from, here;
    at_run r;
    wp_bool have_first = WP_FALSE;
    wp_pos first;

    memset(&first, 0, sizeof(first));
    (void)wp_annot_at(doc, from, &key, NULL);
    if (!first_run(doc, &r)) return WP_FALSE;
    do {
        if (starts_here(doc, &r) != 0) {
            here = pos_of(&r, 0);
            if (!have_first) { first = here; have_first = WP_TRUE; }
            if (wp_pos_compare(here, key) > 0) { *start = here; return WP_TRUE; }
        }
    } while (next_run(doc, &r));
    if (!have_first) return WP_FALSE;
    *start = first;
    return WP_TRUE;
}

u32 wp_annot_count(wp_document *doc)
{
    at_run r;
    u32 n = 0;
    if (!first_run(doc, &r)) return 0;
    do { if (starts_here(doc, &r) != 0) n++; } while (next_run(doc, &r));
    return n;
}

wp_bool wp_annot_line_has_start(wp_document *doc, u32 si, u32 pi, const wp_line *line)
{
    wp_paragraph *para = para_of(doc, si, pi);
    at_run r;
    u32 ri;

    if (para == NULL || line == NULL) return WP_FALSE;
    for (ri = line->start_run; ri < para->run_count; ri++) {
        if (ri == line->start_run && line->start_offset > 0) continue;   /* begun on the line above */
        if (ri > line->end_run || (ri == line->end_run && line->end_offset == 0)) break;
        r.si = si; r.pi = pi; r.ri = ri;
        if (starts_here(doc, &r) != 0) return WP_TRUE;
    }
    return WP_FALSE;
}

u32 wp_annot_wrap(const u8 *text, u32 len, u32 width, u32 *starts, u32 *lens, u32 max)
{
    u32 i = 0, lines = 0;

    if (text == NULL || width == 0) return 0;
    while (i < len) {
        u32 k = i, chars = 0, last_space = (u32)-1, cut;
        while (i < len && text[i] == ' ') i++;
        if (i >= len) break;
        k = i;
        /* Walk up to `width` characters; remember the last space. */
        while (k < len && chars < width) {
            if (text[k] == ' ') last_space = k;
            {
                u32 nk = utf8_next(text, len, k);
                k = nk > k ? nk : k + 1u;
            }
            chars++;
        }
        if (k >= len) cut = len;
        else if (text[k] == ' ') cut = k;
        else if (last_space != (u32)-1 && last_space > i) cut = last_space;
        else cut = k;
        if (lines < max) {
            u32 e = cut;
            while (e > i && text[e - 1] == ' ') e--;
            starts[lines] = i;
            lens[lines] = e - i;
        }
        lines++;
        i = cut;
    }
    return lines;
}
