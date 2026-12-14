/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "docindex.h"
#include "styles.h"
#include "layout.h"
#include "strpool.h"
#include "platform.h"

/* One index line: a letter, "main, pages" or "sub, pages". Pages cost at
   most ", 65535-65535" each, so a long list is cut at the cap, ending in
   "...". */
#define IX_LINE_MAX 200u
#define IX_TEXT_MAX 120u
#define IX_INDENT 360

#define IX_HEADING 3u

typedef struct {
    u16 xe;     /* the entry, after case-folded duplicates are merged */
    u16 page;   /* 1-based; 0 not laid out */
} ix_mark;

static u8 fold(u8 c) { return (u8)((c >= 'A' && c <= 'Z') ? c + 32 : c); }

static wp_bool name_ci(const u8 *nm, u32 n, const char *want)
{
    u32 i, w = (u32)strlen(want);
    if (nm == NULL || n != w) return WP_FALSE;
    for (i = 0; i < n; i++) if (fold(nm[i]) != fold((u8)want[i])) return WP_FALSE;
    return WP_TRUE;
}

static const char *const g_names[3] = { "Index 1", "Index 2", "Index Heading" };

u32 wp_index_level(const wp_document *doc, const wp_paragraph *para)
{
    const wp_para_style *ps;
    const u8 *nm;
    u32 n, k;

    if (para == NULL || para->kind == (u8)WP_PARA_IMAGE) return 0;
    ps = wp_document_pstyle_get(doc, para->style);
    if (ps == NULL || ps->style_id == 0) return 0;
    nm = wp_style_name(doc, ps->style_id, &n);
    for (k = 0; k < 3u; k++) if (name_ci(nm, n, g_names[k])) return k + 1u;
    return 0;
}

static wp_bool in_flow(const wp_paragraph *para)
{
    return (wp_bool)(para->note == 0 && para->frame == 0 && para->trow == 0);
}

wp_bool wp_index_find(wp_document *doc, u32 *si_out, u32 *pi_out, u32 *count_out)
{
    u32 si, pi;

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);
        for (pi = 0; pi < sec->para_count; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            if (in_flow(para) && wp_index_level(doc, para) != 0) {
                u32 n = 1;
                while (pi + n < sec->para_count) {
                    wp_paragraph *next = wp_section_paragraph_get(sec, pi + n);
                    if (!in_flow(next) || wp_index_level(doc, next) == 0) break;
                    n++;
                }
                *si_out = si; *pi_out = pi; *count_out = n;
                return WP_TRUE;
            }
        }
    }
    return WP_FALSE;
}

static const u8 *span_bytes(const wp_document *doc, wp_span s)
{
    return s.length == 0 ? (const u8 *)"" : wp_strpool_get(&doc->strings, s);
}

/* Two spans compared as the index sorts them: ASCII case ignored, then
   byte order. */
static int span_cmp(const wp_document *doc, wp_span a, wp_span b)
{
    const u8 *x = span_bytes(doc, a), *y = span_bytes(doc, b);
    u32 i, n = a.length < b.length ? a.length : b.length;
    for (i = 0; i < n; i++) {
        u8 p = fold(x[i]), q = fold(y[i]);
        if (p != q) return p < q ? -1 : 1;
    }
    if (a.length != b.length) return a.length < b.length ? -1 : 1;
    return 0;
}

static int entry_cmp(const wp_document *doc, u16 a, u16 b)
{
    int c;
    if (a == b) return 0;
    c = span_cmp(doc, doc->xes[a].main, doc->xes[b].main);
    if (c != 0) return c;
    return span_cmp(doc, doc->xes[a].sub, doc->xes[b].sub);
}

/* The page the run `ri` starts on (1-based), from the paragraph's lines. */
static u16 run_page(const wp_paragraph *para, u32 ri)
{
    const wp_paragraph_layout *lay = (const wp_paragraph_layout *)para->layout;
    u32 li, page = 0;
    if (lay == NULL || lay->line_count == 0) return 0;
    for (li = 0; li < lay->line_count; li++) {
        const wp_line *ln = &lay->lines[li];
        if (ln->start_run > ri || (ln->start_run == ri && ln->start_offset > 0)) break;
        page = ln->page + 1u;
    }
    if (page == 0) page = lay->lines[0].page + 1u;
    return (u16)(page > 0xFFFFu ? 0xFFFFu : page);
}

/* Walks every marked run outside the index block (bsi, bpi, bcount):
   counts them, or fills `out` (cap entries) when it is non-NULL. A run
   that continues the one before it with the same entry is one mark. */
static u32 collect(wp_document *doc, u32 bsi, u32 bpi, u32 bcount, ix_mark *out, u32 cap)
{
    u32 s, p, n = 0;
    for (s = 0; s < doc->section_count; s++) {
        wp_section *sec = wp_document_section_get(doc, s);
        for (p = 0; p < sec->para_count; p++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, p);
            u16 ri, last = 0;
            if (s == bsi && p >= bpi && p < bpi + bcount) continue;
            if (para->kind == (u8)WP_PARA_IMAGE) continue;
            for (ri = 0; ri < para->run_count; ri++) {
                const wp_char_style *cs = wp_document_cstyle_get(doc, para->runs[ri].style);
                u16 xe = cs != NULL ? cs->xe : 0;
                if (xe == 0 || xe >= doc->xe_count) { last = 0; continue; }
                if (xe == last) continue;
                last = xe;
                if (out != NULL && n < cap) {
                    out[n].xe = xe;
                    out[n].page = run_page(para, ri);
                }
                n++;
            }
        }
    }
    return n;
}

u32 wp_index_mark_count(wp_document *doc)
{
    u32 si = 0, pi = 0, count = 0;
    if (!wp_index_find(doc, &si, &pi, &count)) si = doc->section_count;
    return collect(doc, si, pi, count, NULL, 0);
}

static int mark_cmp(const wp_document *doc, const ix_mark *a, const ix_mark *b)
{
    int c = entry_cmp(doc, a->xe, b->xe);
    if (c != 0) return c;
    return a->page < b->page ? -1 : (a->page > b->page ? 1 : 0);
}

/* Shell sort: no recursion (a 4 KB Amiga stack), no qsort context. */
static void sort_marks(const wp_document *doc, ix_mark *m, u32 n)
{
    u32 gap, i, j;
    for (gap = n / 2u; gap > 0; gap /= 2u) {
        for (i = gap; i < n; i++) {
            ix_mark t = m[i];
            for (j = i; j >= gap && mark_cmp(doc, &m[j - gap], &t) > 0; j -= gap) m[j] = m[j - gap];
            m[j] = t;
        }
    }
}

static u32 put_u32(u32 v, u8 *out)
{
    u8 tmp[10];
    u32 n = 0, i;
    do { tmp[n++] = (u8)('0' + v % 10u); v /= 10u; } while (v != 0 && n < 10);
    for (i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

/* At most cap bytes of a span, never splitting a UTF-8 character. */
static u32 put_text(const wp_document *doc, wp_span s, u8 *out, u32 cap)
{
    u32 n = s.length;
    if (n > cap) {
        const u8 *b = span_bytes(doc, s);
        n = cap;
        while (n > 0 && (b[n] & 0xC0) == 0x80) n--;
    }
    if (n > 0) memcpy(out, span_bytes(doc, s), n);
    return n;
}

/* ", 3, 7-9" for marks [from, to) of one entry (sorted by page). */
static u32 put_pages(const ix_mark *m, u32 from, u32 to, u8 *out, u32 room)
{
    u32 n = 0, k = from;
    while (k < to) {
        u32 a = m[k].page, b = a;
        while (k + 1 < to && (m[k + 1].page == b || m[k + 1].page == b + 1u)) b = m[++k].page;
        k++;
        if (n + 14u > room) {
            if (n + 5u <= room) { memcpy(out + n, ", ...", 5); n += 5; }
            break;
        }
        out[n++] = ',';
        out[n++] = ' ';
        if (a == 0) { out[n++] = '?'; continue; }
        n += put_u32(a, out + n);
        if (b != a) { out[n++] = '-'; n += put_u32(b, out + n); }
    }
    return n;
}

/* The letter an entry files under: its first ASCII letter upper-cased,
   or its first character as it is. */
static u32 put_letter(const wp_document *doc, u16 xe, u8 *out)
{
    const u8 *b = span_bytes(doc, doc->xes[xe].main);
    u32 n = doc->xes[xe].main.length, k = 1;
    if (n == 0) return 0;
    if (b[0] >= 'a' && b[0] <= 'z') { out[0] = (u8)(b[0] - 32); return 1; }
    if (b[0] >= 0xC0) while (k < n && k < 4u && (b[k] & 0xC0) == 0x80) k++;
    memcpy(out, b, k);
    return k;
}

static wp_bool same_letter(const wp_document *doc, u16 a, u16 b)
{
    u8 x[4], y[4];
    u32 n = put_letter(doc, a, x), m = put_letter(doc, b, y);
    return (wp_bool)(n == m && memcmp(x, y, n) == 0);
}

static wp_bool same_main(const wp_document *doc, u16 a, u16 b)
{
    return (wp_bool)(span_cmp(doc, doc->xes[a].main, doc->xes[b].main) == 0);
}

static wp_status ensure_style(wp_document *doc, u32 level, wp_pstyle *out)
{
    const char *name = g_names[level - 1u];
    u32 n = (u32)strlen(name);
    u16 id = wp_style_find(doc, (const u8 *)name, n);

    if (id == 0) {
        const wp_para_style *base = wp_document_pstyle_get(doc, doc->default_pstyle);
        const wp_char_style *cbase = wp_document_cstyle_get(doc, doc->default_cstyle);
        wp_para_style ps;
        wp_char_style cs;
        wp_status st;

        if (base == NULL || cbase == NULL) return WP_ERR;
        ps = *base;
        cs = *cbase;
        ps.style_id = 0;
        ps.align = (u8)WP_ALIGN_LEFT;
        /* A long entry's second line hangs under its words. */
        ps.indent_left = (i32)(level == 2u ? 2 : 1) * IX_INDENT;
        if (level == IX_HEADING) ps.indent_left = IX_INDENT;
        ps.indent_first = -IX_INDENT;
        ps.indent_right = 0;
        ps.space_before = (level == IX_HEADING) ? 160 : 0;
        ps.space_after = (level == IX_HEADING) ? 40 : 0;
        ps.page_break_before = 0;
        ps.border_sides = 0;
        ps.tab_count = 0;
        if (level == IX_HEADING) cs.flags = (u16)(cs.flags | WP_STYLE_BOLD);
        st = wp_style_define(doc, (const u8 *)name, n, &ps, &cs, &id);
        if (st != WP_OK) return st;
    }
    *out = doc->named[id].para;
    return WP_OK;
}

static wp_status clear_para(wp_document *doc, wp_undo_journal *j, u32 si, u32 pi)
{
    for (;;) {
        wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, si), pi);
        u16 ri;
        for (ri = 0; ri < para->run_count; ri++) {
            if (para->runs[ri].text.length > 0) break;
        }
        if (ri >= para->run_count) return WP_OK;
        {
            wp_status st = wp_edit_delete_range(doc, j, si, pi, ri, 0, para->runs[ri].text.length);
            if (st != WP_OK) return st;
        }
    }
}

/* The index's lines, one at a time, from the sorted marks: a letter
   heading where the letter changes, a main alone where only its subs
   have pages, then each entry with its pages merged. */
typedef struct {
    u32 k;          /* the next mark */
    u16 letter_xe;  /* an entry under the last letter heading; 0 none yet */
    u16 main_xe;    /* an entry whose main was last printed; 0 none */
} ix_walk;

static u32 next_line(const wp_document *doc, const ix_mark *m, u32 n, ix_walk *w, u8 *out, u32 *len)
{
    u16 xe;
    u32 to, t;

    if (w->k >= n) return 0;
    xe = m[w->k].xe;

    if (w->letter_xe == 0 || !same_letter(doc, w->letter_xe, xe)) {
        w->letter_xe = xe;
        *len = put_letter(doc, xe, out);
        return IX_HEADING;
    }
    if (doc->xes[xe].sub.length > 0 && (w->main_xe == 0 || !same_main(doc, w->main_xe, xe))) {
        w->main_xe = xe;
        *len = put_text(doc, doc->xes[xe].main, out, IX_TEXT_MAX);
        return 1u;
    }

    to = w->k + 1u;
    while (to < n && m[to].xe == xe) to++;
    if (doc->xes[xe].sub.length > 0) {
        t = put_text(doc, doc->xes[xe].sub, out, IX_TEXT_MAX);
        t += put_pages(m, w->k, to, out + t, IX_LINE_MAX - t);
        *len = t;
        w->k = to;
        return 2u;
    }
    t = put_text(doc, doc->xes[xe].main, out, IX_TEXT_MAX);
    t += put_pages(m, w->k, to, out + t, IX_LINE_MAX - t);
    *len = t;
    w->main_xe = xe;
    w->k = to;
    return 1u;
}

/* Merges entries that differ only in case onto the first such entry, so
   "Atari" and "atari" are one line. */
static void merge_case(const wp_document *doc, ix_mark *m, u32 n)
{
    u32 i;
    for (i = 1; i < n; i++) {
        if (m[i].xe != m[i - 1].xe && entry_cmp(doc, m[i].xe, m[i - 1].xe) == 0) m[i].xe = m[i - 1].xe;
    }
}

/* The paragraph's text joined into have (at most cap). */
static u32 joined(wp_document *doc, wp_paragraph *para, u8 *have, u32 cap)
{
    u32 m = 0;
    u16 ri;
    for (ri = 0; ri < para->run_count; ri++) {
        wp_run *r = wp_paragraph_run_get(para, ri);
        if (m + r->text.length > cap) return cap + 1u;
        memcpy(have + m, wp_strpool_get(&doc->strings, r->text), r->text.length);
        m += r->text.length;
    }
    return m;
}

wp_status wp_index_refresh(wp_document *doc, wp_undo_journal *journal,
                           u32 at_si, u32 at_pi, u32 *count_out, wp_bool *changed_out)
{
    u32 si = at_si, pi = at_pi, old_count = 0, made = 0, n, k, level, len;
    wp_pstyle styles[3];
    ix_mark *marks;
    u8 *buf;
    ix_walk w;
    wp_status st = WP_OK;
    wp_bool same = WP_TRUE;

    if (count_out != NULL) *count_out = 0;
    if (changed_out != NULL) *changed_out = WP_FALSE;

    if (!wp_index_find(doc, &si, &pi, &old_count)) {
        si = at_si; pi = at_pi; old_count = 0;
        if (si >= doc->section_count) return WP_RANGE;
        if (pi > wp_document_section_get(doc, si)->para_count) return WP_RANGE;
    }
    n = collect(doc, si, pi, old_count, NULL, 0);
    if (n == 0) return WP_OK;

    marks = (ix_mark *)mem_alloc(n * (u32)sizeof(ix_mark));
    if (marks == NULL) return WP_NOMEM;
    buf = (u8 *)mem_alloc(2u * IX_LINE_MAX + 2u);
    if (buf == NULL) { mem_free(marks); return WP_NOMEM; }
    collect(doc, si, pi, old_count, marks, n);
    sort_marks(doc, marks, n);
    merge_case(doc, marks, n);
    sort_marks(doc, marks, n);

    /* Already right? Walk the lines against the block. */
    memset(&w, 0, sizeof(w));
    for (k = 0; same; k++) {
        level = next_line(doc, marks, n, &w, buf, &len);
        if (level == 0) { same = (wp_bool)(k == old_count); break; }
        if (k >= old_count) { same = WP_FALSE; break; }
        {
            wp_paragraph *old = wp_section_paragraph_get(wp_document_section_get(doc, si), pi + k);
            u32 m = joined(doc, old, buf + IX_LINE_MAX + 1u, IX_LINE_MAX);
            if (wp_index_level(doc, old) != level || m != len ||
                memcmp(buf + IX_LINE_MAX + 1u, buf, len) != 0) same = WP_FALSE;
        }
    }
    if (count_out != NULL) {
        memset(&w, 0, sizeof(w));
        for (k = 0; next_line(doc, marks, n, &w, buf, &len) != 0; ) k++;
        *count_out = k;
    }
    if (same) { mem_free(buf); mem_free(marks); return WP_OK; }

    for (k = 0; k < 3u && st == WP_OK; k++) st = ensure_style(doc, k + 1u, &styles[k]);

    memset(&w, 0, sizeof(w));
    while (st == WP_OK && (level = next_line(doc, marks, n, &w, buf, &len)) != 0) {
        wp_pos at;
        st = wp_edit_insert_empty_paragraph(doc, journal, si, pi + made, styles[level - 1u], 0, 0);
        if (st != WP_OK) break;
        at.section = si; at.paragraph = pi + made; at.run = 0; at.offset = 0;
        if (len > 0) st = wp_edit_insert_text(doc, journal, at, buf, len, NULL);
        made++;
    }
    for (k = 0; k < old_count && st == WP_OK; k++) {
        st = clear_para(doc, journal, si, pi + made);
        if (st == WP_OK) st = wp_edit_remove_empty_paragraph(doc, journal, si, pi + made);
    }
    mem_free(buf);
    mem_free(marks);
    if (changed_out != NULL) *changed_out = WP_TRUE;
    wp_document_mark_modified(doc);
    return st;
}

wp_status wp_index_mark(wp_document *doc, wp_undo_journal *journal, wp_pos start, wp_pos end,
                        const u8 *main, u32 main_len, const u8 *sub, u32 sub_len)
{
    wp_style_delta d;
    u16 xe;
    wp_status st;

    if (wp_pos_compare(start, end) == 0) return WP_RANGE;
    st = wp_document_xe_find_or_add(doc, main, main_len, sub, sub_len, &xe);
    if (st != WP_OK) return st;
    memset(&d, 0, sizeof(d));
    d.set_xe = 1;
    d.xe = xe;
    return wp_edit_style_range(doc, journal, start, end, &d);
}

wp_status wp_index_columns(wp_document *doc, wp_undo_journal *journal)
{
    u32 si, pi, count;
    wp_section setup;
    wp_status st;

    if (!wp_index_find(doc, &si, &pi, &count)) return WP_OK;
    if (pi > 0) {
        wp_pos at;
        at.section = si; at.paragraph = pi; at.run = 0; at.offset = 0;
        st = wp_edit_split_section(doc, journal, at, NULL);
        if (st != WP_OK) return st;
        si++;
        pi = 0;
    }
    if (count < wp_document_section_get(doc, si)->para_count) {
        wp_pos at;
        at.section = si; at.paragraph = count; at.run = 0; at.offset = 0;
        st = wp_edit_split_section(doc, journal, at, NULL);
        if (st != WP_OK) return st;
    }
    setup = *wp_document_section_get(doc, si);
    if (setup.columns == 2) return WP_OK;
    setup.columns = 2;
    return wp_edit_set_section(doc, journal, si, &setup);
}
