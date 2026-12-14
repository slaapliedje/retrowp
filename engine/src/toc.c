/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "toc.h"
#include "styles.h"
#include "layout.h"
#include "strpool.h"
#include "platform.h"

/* An entry's text: the heading's, up to this many bytes, then a tab and
   its page number. Long enough for any sensible heading; a longer one
   is cut at a character boundary. */
#define TOC_TEXT_MAX 160u
#define TOC_ENTRY_MAX (TOC_TEXT_MAX + 12u)

/* Each level indents this much more than the one above. */
#define TOC_INDENT_STEP 360

static wp_bool name_is(const u8 *nm, u32 n, const char *prefix, u32 *level_out)
{
    u32 plen = (u32)strlen(prefix), i;
    if (nm == NULL || n != plen + 1u) return WP_FALSE;
    for (i = 0; i < plen; i++) {
        u8 a = nm[i], b = (u8)prefix[i];
        if (a >= 'A' && a <= 'Z') a = (u8)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (u8)(b + 32);
        if (a != b) return WP_FALSE;
    }
    if (nm[plen] < '1' || nm[plen] > (u8)('0' + WP_TOC_LEVELS)) return WP_FALSE;
    *level_out = (u32)(nm[plen] - '0');
    return WP_TRUE;
}

static u32 style_level(const wp_document *doc, const wp_paragraph *para, const char *prefix)
{
    const wp_para_style *ps;
    const u8 *nm;
    u32 n, level = 0;

    if (para == NULL || para->kind == (u8)WP_PARA_IMAGE) return 0;
    ps = wp_document_pstyle_get(doc, para->style);
    if (ps == NULL || ps->style_id == 0) return 0;
    nm = wp_style_name(doc, ps->style_id, &n);
    return name_is(nm, n, prefix, &level) ? level : 0;
}

u32 wp_toc_heading_level(const wp_document *doc, const wp_paragraph *para)
{
    return style_level(doc, para, "Heading ");
}

u32 wp_toc_entry_level(const wp_document *doc, const wp_paragraph *para)
{
    return style_level(doc, para, "Contents ");
}

/* In the text's own flow: not a footnote, a frame or a table cell. */
static wp_bool in_flow(const wp_paragraph *para)
{
    return (wp_bool)(para->note == 0 && para->frame == 0 && para->trow == 0);
}

u32 wp_toc_heading_count(wp_document *doc)
{
    u32 s, p, n = 0;
    for (s = 0; s < doc->section_count; s++) {
        wp_section *sec = wp_document_section_get(doc, s);
        for (p = 0; p < sec->para_count; p++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, p);
            if (in_flow(para) && wp_toc_heading_level(doc, para) != 0) n++;
        }
    }
    return n;
}

wp_bool wp_toc_find(wp_document *doc, u32 *si_out, u32 *pi_out, u32 *count_out)
{
    u32 si, pi;

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);
        for (pi = 0; pi < sec->para_count; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            if (in_flow(para) && wp_toc_entry_level(doc, para) != 0) {
                u32 n = 1;
                while (pi + n < sec->para_count) {
                    wp_paragraph *next = wp_section_paragraph_get(sec, pi + n);
                    if (!in_flow(next) || wp_toc_entry_level(doc, next) == 0) break;
                    n++;
                }
                *si_out = si; *pi_out = pi; *count_out = n;
                return WP_TRUE;
            }
        }
    }
    return WP_FALSE;
}

/* The paragraph's text into out (at most cap bytes, never splitting a
   UTF-8 character): tabs and line breaks as spaces, the ends trimmed. */
static u32 para_text(wp_document *doc, wp_paragraph *para, u8 *out, u32 cap)
{
    u32 n = 0, k;
    u16 ri;

    for (ri = 0; ri < para->run_count; ri++) {
        wp_run *r = wp_paragraph_run_get(para, ri);
        const u8 *b = wp_strpool_get(&doc->strings, r->text);
        for (k = 0; k < r->text.length; k++) {
            u8 c = b[k];
            if (n >= cap) goto full;
            if (c == '\t' || c == '\n' || c == '\r' || c == 0x0B) c = ' ';
            if (c == ' ' && (n == 0 || out[n - 1] == ' ')) continue;
            out[n++] = c;
        }
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    return n;
full:
    /* Cut back to the start of the character the cap fell in. */
    while (n > 0 && (out[n - 1] & 0xC0) == 0x80) n--;
    if (n > 0 && out[n - 1] >= 0xC0) n--;
    while (n > 0 && out[n - 1] == ' ') n--;
    return n;
}

static u32 u32_text(u32 v, u8 *out)
{
    u8 tmp[10];
    u32 n = 0, i;
    do { tmp[n++] = (u8)('0' + v % 10u); v /= 10u; } while (v != 0 && n < 10);
    for (i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

/* The page a paragraph starts on, counted from 1 (0: not laid out). */
static u32 para_page(const wp_paragraph *para)
{
    const wp_paragraph_layout *lay = (const wp_paragraph_layout *)para->layout;
    if (lay == NULL || lay->line_count == 0) return 0;
    return lay->lines[0].page + 1u;
}

/* The entry for heading `para`: "text<TAB>page" into out. */
static u32 entry_text(wp_document *doc, wp_paragraph *para, u8 *out)
{
    u32 n = para_text(doc, para, out, TOC_TEXT_MAX);
    u32 page = para_page(para);
    out[n++] = '\t';
    if (page == 0) out[n++] = '?';
    else n += u32_text(page, out + n);
    return n;
}

/* The style Contents `level`, made if the document hasn't one: indented
   by level, a right tab with dots at the end of section si's column. */
static wp_status ensure_style(wp_document *doc, u32 si, u32 level, wp_pstyle *out)
{
    char name[12];
    u32 n;
    u16 id;

    memcpy(name, "Contents ", 9);
    name[9] = (char)('0' + level);
    name[10] = '\0';
    n = 10;
    id = wp_style_find(doc, (const u8 *)name, n);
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
        ps.indent_left = (i32)(level - 1u) * TOC_INDENT_STEP;
        ps.indent_first = 0;
        ps.indent_right = 0;
        ps.space_before = (level == 1u) ? 120 : 0;
        ps.space_after = 0;
        ps.page_break_before = 0;
        ps.border_sides = 0;
        ps.tab_count = 1;
        ps.tab_kind[0] = (u8)WP_TAB_RIGHT;
        ps.tab_leader[0] = (u8)WP_LEADER_DOTS;
        ps.tab_pos[0] = wp_section_column_twips(wp_document_section_get(doc, si));
        if (level == 1u) cs.flags = (u16)(cs.flags | WP_STYLE_BOLD);
        st = wp_style_define(doc, (const u8 *)name, n, &ps, &cs, &id);
        if (st != WP_OK) return st;
    }
    *out = doc->named[id].para;
    return WP_OK;
}

/* Every byte of the paragraph's text taken out, journaled. */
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

/* Does the existing block, `count` paragraphs at (si, pi), already say
   exactly what the headings would make it say? */
static wp_bool block_matches(wp_document *doc, u32 si, u32 pi, u32 count, u8 *buf, u8 *have)
{
    u32 s, p, k = 0;

    for (s = 0; s < doc->section_count; s++) {
        wp_section *sec = wp_document_section_get(doc, s);
        for (p = 0; p < sec->para_count; p++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, p);
            wp_paragraph *old;
            u32 level, n, m, ri;

            if (!in_flow(para) || (level = wp_toc_heading_level(doc, para)) == 0) continue;
            if (k >= count) return WP_FALSE;
            old = wp_section_paragraph_get(wp_document_section_get(doc, si), pi + k);
            if (wp_toc_entry_level(doc, old) != level) return WP_FALSE;
            n = entry_text(doc, para, buf);
            m = 0;
            for (ri = 0; ri < old->run_count; ri++) {
                wp_run *r = wp_paragraph_run_get(old, (u16)ri);
                if (m + r->text.length > TOC_ENTRY_MAX) return WP_FALSE;
                memcpy(have + m, wp_strpool_get(&doc->strings, r->text), r->text.length);
                m += r->text.length;
            }
            if (m != n || memcmp(have, buf, n) != 0) return WP_FALSE;
            k++;
        }
    }
    return (wp_bool)(k == count);
}

wp_status wp_toc_refresh(wp_document *doc, wp_undo_journal *journal,
                         u32 at_si, u32 at_pi, u32 *count_out, wp_bool *changed_out)
{
    u32 si = at_si, pi = at_pi, old_count = 0, made = 0, headings = 0, s, p, k;
    wp_pstyle styles[WP_TOC_LEVELS];
    u8 *buf;
    wp_status st = WP_OK;

    if (count_out != NULL) *count_out = 0;
    if (changed_out != NULL) *changed_out = WP_FALSE;

    headings = wp_toc_heading_count(doc);
    if (count_out != NULL) *count_out = headings;
    if (headings == 0) return WP_OK;

    if (!wp_toc_find(doc, &si, &pi, &old_count)) {
        if (si >= doc->section_count) return WP_RANGE;
        if (pi > wp_document_section_get(doc, si)->para_count) return WP_RANGE;
    }

    buf = (u8 *)mem_alloc(2u * TOC_ENTRY_MAX);
    if (buf == NULL) return WP_NOMEM;
    if (old_count > 0 && block_matches(doc, si, pi, old_count, buf, buf + TOC_ENTRY_MAX)) {
        mem_free(buf);
        return WP_OK;
    }

    for (k = 0; k < WP_TOC_LEVELS && st == WP_OK; k++) st = ensure_style(doc, si, k + 1u, &styles[k]);

    /* The new entries go in ahead of the old ones, which are then taken
       out: the section never runs out of paragraphs on the way. */
    for (s = 0; s < doc->section_count && st == WP_OK; s++) {
        for (p = 0; p < wp_document_section_get(doc, s)->para_count && st == WP_OK; p++) {
            wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, s), p);
            u32 level, n;
            wp_pos at;

            if (!in_flow(para) || (level = wp_toc_heading_level(doc, para)) == 0) continue;
            if (s == si && p >= pi && p < pi + made + old_count) continue;   /* never a heading inside them */
            n = entry_text(doc, para, buf);
            st = wp_edit_insert_empty_paragraph(doc, journal, si, pi + made, styles[level - 1u], 0, 0);
            if (st != WP_OK) break;
            at.section = si; at.paragraph = pi + made; at.run = 0; at.offset = 0;
            st = wp_edit_insert_text(doc, journal, at, buf, n, NULL);
            made++;
            /* An entry put in ahead of this heading's section moves it on. */
            if (s == si && p >= pi + made - 1u) p++;
        }
    }
    for (k = 0; k < old_count && st == WP_OK; k++) {
        st = clear_para(doc, journal, si, pi + made);
        if (st == WP_OK) st = wp_edit_remove_empty_paragraph(doc, journal, si, pi + made);
    }
    mem_free(buf);
    if (changed_out != NULL) *changed_out = WP_TRUE;
    wp_document_mark_modified(doc);
    return st;
}
