/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include <stdlib.h>
#include "docmodel.h"
#include "platform.h"
#include "growth_internal.h"
#include "layout.h"

static wp_status cstyle_table_grow(wp_document *doc, u32 needed_count)
{
    u32 new_cap;
    void *new_mem;

    if (needed_count <= doc->cstyle_capacity) return WP_OK;
    if (needed_count > 0xFFFFu) return WP_RANGE;

    new_cap = wp_grow_capacity(doc->cstyle_capacity, needed_count, 4);
    if (new_cap > 0xFFFFu) new_cap = 0xFFFFu;

    new_mem = mem_realloc(doc->cstyles,
                           (u32)doc->cstyle_capacity * (u32)sizeof(wp_char_style),
                           new_cap * (u32)sizeof(wp_char_style));
    if (new_mem == NULL) return WP_NOMEM;

    doc->cstyles = (wp_char_style *)new_mem;
    doc->cstyle_capacity = (u16)new_cap;
    return WP_OK;
}

static wp_status pstyle_table_grow(wp_document *doc, u32 needed_count)
{
    u32 new_cap;
    void *new_mem;

    if (needed_count <= doc->pstyle_capacity) return WP_OK;
    if (needed_count > 0xFFFFu) return WP_RANGE;

    new_cap = wp_grow_capacity(doc->pstyle_capacity, needed_count, 4);
    if (new_cap > 0xFFFFu) new_cap = 0xFFFFu;

    new_mem = mem_realloc(doc->pstyles,
                           (u32)doc->pstyle_capacity * (u32)sizeof(wp_para_style),
                           new_cap * (u32)sizeof(wp_para_style));
    if (new_mem == NULL) return WP_NOMEM;

    doc->pstyles = (wp_para_style *)new_mem;
    doc->pstyle_capacity = (u16)new_cap;
    return WP_OK;
}

wp_status wp_document_cstyle_add(wp_document *doc, const wp_char_style *style,
                                  wp_cstyle *out)
{
    wp_status st;

    if (doc->cstyle_count == 0) {
        st = cstyle_table_grow(doc, 1);
        if (st != WP_OK) return st;
        memset(&doc->cstyles[0], 0, sizeof(wp_char_style));
        doc->cstyle_count = 1;
    }

    if (doc->cstyle_count == 0xFFFFu) return WP_RANGE;

    st = cstyle_table_grow(doc, (u32)doc->cstyle_count + 1);
    if (st != WP_OK) return st;

    doc->cstyles[doc->cstyle_count] = *style;
    *out = (wp_cstyle)doc->cstyle_count;
    doc->cstyle_count++;
    return WP_OK;
}

wp_status wp_document_pstyle_add(wp_document *doc, const wp_para_style *style,
                                  wp_pstyle *out)
{
    wp_status st;

    if (doc->pstyle_count == 0) {
        st = pstyle_table_grow(doc, 1);
        if (st != WP_OK) return st;
        memset(&doc->pstyles[0], 0, sizeof(wp_para_style));
        doc->pstyle_count = 1;
    }

    if (doc->pstyle_count == 0xFFFFu) return WP_RANGE;

    st = pstyle_table_grow(doc, (u32)doc->pstyle_count + 1);
    if (st != WP_OK) return st;

    doc->pstyles[doc->pstyle_count] = *style;
    *out = (wp_pstyle)doc->pstyle_count;
    doc->pstyle_count++;
    return WP_OK;
}

wp_status wp_document_cstyle_find_or_add(wp_document *doc, const wp_char_style *style,
                                          wp_cstyle *out)
{
    u16 i;

    for (i = 1; i < doc->cstyle_count; i++) {
        const wp_char_style *existing = &doc->cstyles[i];
        if (existing->font == style->font &&
            existing->note == style->note &&
            existing->xe == style->xe &&
            existing->cmt == style->cmt &&
            existing->size_twips == style->size_twips &&
            existing->flags == style->flags &&
            existing->color_r == style->color_r &&
            existing->color_g == style->color_g &&
            existing->color_b == style->color_b) {
            *out = (wp_cstyle)i;
            return WP_OK;
        }
    }
    return wp_document_cstyle_add(doc, style, out);
}

wp_status wp_document_pstyle_find_or_add(wp_document *doc, const wp_para_style *style,
                                          wp_pstyle *out)
{
    u16 i;

    for (i = 1; i < doc->pstyle_count; i++) {
        const wp_para_style *existing = &doc->pstyles[i];
        if (existing->align == style->align &&
            existing->indent_left == style->indent_left &&
            existing->indent_right == style->indent_right &&
            existing->indent_first == style->indent_first &&
            existing->space_before == style->space_before &&
            existing->space_after == style->space_after &&
            existing->line_spacing == style->line_spacing &&
            existing->style_id == style->style_id &&
            existing->tab_count == style->tab_count &&
            existing->page_break_before == style->page_break_before &&
            existing->border_sides == style->border_sides &&
            existing->border_kind == style->border_kind &&
            existing->shading == style->shading &&
            existing->border_width == style->border_width &&
            existing->border_space == style->border_space &&
            (style->tab_count == 0 ||
             (memcmp(existing->tab_pos, style->tab_pos, (size_t)style->tab_count * sizeof(i32)) == 0 &&
              memcmp(existing->tab_kind, style->tab_kind, (size_t)style->tab_count) == 0 &&
              memcmp(existing->tab_leader, style->tab_leader, (size_t)style->tab_count) == 0))) {
            *out = (wp_pstyle)i;
            return WP_OK;
        }
    }
    return wp_document_pstyle_add(doc, style, out);
}

static wp_status image_table_grow(wp_document *doc, u32 needed_count)
{
    u32 new_cap;
    void *new_mem;

    if (needed_count <= doc->image_capacity) return WP_OK;
    if (needed_count > 0xFFFFu) return WP_RANGE;

    new_cap = wp_grow_capacity(doc->image_capacity, needed_count, 4);
    if (new_cap > 0xFFFFu) new_cap = 0xFFFFu;

    new_mem = mem_realloc(doc->images,
                           (u32)doc->image_capacity * (u32)sizeof(wp_image_desc),
                           new_cap * (u32)sizeof(wp_image_desc));
    if (new_mem == NULL) return WP_NOMEM;

    doc->images = (wp_image_desc *)new_mem;
    doc->image_capacity = (u16)new_cap;
    return WP_OK;
}

wp_status wp_document_image_add(wp_document *doc, const wp_image_desc *desc, wp_image *out)
{
    wp_status st;

    if (doc->image_count == 0) {
        st = image_table_grow(doc, 1);
        if (st != WP_OK) return st;
        memset(&doc->images[0], 0, sizeof(wp_image_desc));
        doc->image_count = 1;
    }

    if (doc->image_count == 0xFFFFu) return WP_RANGE;

    st = image_table_grow(doc, (u32)doc->image_count + 1);
    if (st != WP_OK) return st;

    doc->images[doc->image_count] = *desc;
    *out = (wp_image)doc->image_count;
    doc->image_count++;
    return WP_OK;
}

wp_status wp_document_trow_find_or_add(wp_document *doc, const wp_table_row *row, wp_trow *out)
{
    u16 i;

    for (i = 1; i < doc->trow_count; i++) {
        if (memcmp(&doc->trows[i], row, sizeof(*row)) == 0) { *out = (wp_trow)i; return WP_OK; }
    }
    if (doc->trow_count == 0xFFFFu) return WP_RANGE;
    if ((u32)doc->trow_count + 1u > doc->trow_capacity) {
        u32 need = doc->trow_count == 0 ? 2u : (u32)doc->trow_count + 1u;
        u32 new_cap = wp_grow_capacity(doc->trow_capacity, need, 4);
        void *mem = mem_realloc(doc->trows, (u32)doc->trow_capacity * (u32)sizeof(wp_table_row),
                                new_cap * (u32)sizeof(wp_table_row));
        if (mem == NULL) return WP_NOMEM;
        doc->trows = (wp_table_row *)mem;
        doc->trow_capacity = (u16)new_cap;
    }
    if (doc->trow_count == 0) {
        memset(&doc->trows[0], 0, sizeof(wp_table_row));
        doc->trow_count = 1;
    }
    doc->trows[doc->trow_count] = *row;
    *out = (wp_trow)doc->trow_count;
    doc->trow_count++;
    return WP_OK;
}

wp_status wp_document_frame_find_or_add(wp_document *doc, const wp_frame_desc *frame, wp_frame *out)
{
    u16 i;

    for (i = 1; i < doc->frame_count; i++) {
        if (memcmp(&doc->frames[i], frame, sizeof(*frame)) == 0) { *out = (wp_frame)i; return WP_OK; }
    }
    if (doc->frame_count == 0xFFFFu) return WP_RANGE;
    if ((u32)doc->frame_count + 1u > doc->frame_capacity) {
        u32 need = doc->frame_count == 0 ? 2u : (u32)doc->frame_count + 1u;
        u32 new_cap = wp_grow_capacity(doc->frame_capacity, need, 4);
        void *mem = mem_realloc(doc->frames, (u32)doc->frame_capacity * (u32)sizeof(wp_frame_desc),
                                new_cap * (u32)sizeof(wp_frame_desc));
        if (mem == NULL) return WP_NOMEM;
        doc->frames = (wp_frame_desc *)mem;
        doc->frame_capacity = (u16)new_cap;
    }
    if (doc->frame_count == 0) {
        memset(&doc->frames[0], 0, sizeof(wp_frame_desc));
        doc->frame_count = 1;
    }
    doc->frames[doc->frame_count] = *frame;
    *out = (wp_frame)doc->frame_count;
    doc->frame_count++;
    return WP_OK;
}

const wp_frame_desc *wp_document_frame_get(const wp_document *doc, wp_frame handle)
{
    if (handle == 0 || handle >= doc->frame_count) return NULL;
    return &doc->frames[handle];
}

const wp_table_row *wp_document_trow_get(const wp_document *doc, wp_trow handle)
{
    if (handle == 0 || handle >= doc->trow_count) return NULL;
    return &doc->trows[handle];
}

const wp_image_desc *wp_document_image_get(const wp_document *doc, wp_image handle)
{
    if (handle == 0 || handle >= doc->image_count) return NULL;
    return &doc->images[handle];
}

static u8 ascii_lower(u8 c) { return (c >= 'A' && c <= 'Z') ? (u8)(c + 32) : c; }

static wp_bool name_equal(const u8 *a, u32 alen, const u8 *b, u32 blen)
{
    u32 i;

    if (alen != blen) return WP_FALSE;
    for (i = 0; i < alen; i++) if (ascii_lower(a[i]) != ascii_lower(b[i])) return WP_FALSE;
    return WP_TRUE;
}

wp_status wp_document_font_find_or_add(wp_document *doc, const u8 *name, u32 len,
                                        u8 family, wp_font *out)
{
    u16 i;
    wp_font_desc desc;
    wp_status st;

    *out = 0;
    while (len > 0 && name[len - 1] == ' ') len--;
    if (len == 0) return WP_OK;

    for (i = 1; i < doc->font_count; i++) {
        wp_font_desc *f = &doc->fonts[i];
        if (name_equal(wp_strpool_get(&doc->strings, f->name), f->name.length, name, len)) {
            if (f->family == WP_FAMILY_NIL) f->family = family;
            *out = (wp_font)i;
            return WP_OK;
        }
    }

    if (doc->font_count == 0xFFFFu) return WP_RANGE;
    if ((u32)doc->font_count + 2 > doc->font_capacity) {
        u32 new_cap = wp_grow_capacity(doc->font_capacity, (u32)doc->font_count + 2, 4);
        void *mem;
        if (new_cap > 0xFFFFu) new_cap = 0xFFFFu;
        mem = mem_realloc(doc->fonts, (u32)doc->font_capacity * (u32)sizeof(wp_font_desc),
                          new_cap * (u32)sizeof(wp_font_desc));
        if (mem == NULL) return WP_NOMEM;
        doc->fonts = (wp_font_desc *)mem;
        doc->font_capacity = (u16)new_cap;
    }
    if (doc->font_count == 0) {
        memset(&doc->fonts[0], 0, sizeof(wp_font_desc));
        doc->font_count = 1;
    }

    memset(&desc, 0, sizeof(desc));
    st = wp_strpool_append(&doc->strings, name, len, &desc.name);
    if (st != WP_OK) return st;
    desc.family = family;
    doc->fonts[doc->font_count] = desc;
    *out = (wp_font)doc->font_count;
    doc->font_count++;
    return WP_OK;
}

const wp_font_desc *wp_document_font_get(const wp_document *doc, wp_font id)
{
    if (id == 0 || id >= doc->font_count) return NULL;
    return &doc->fonts[id];
}

static wp_bool span_is(const wp_document *doc, wp_span span, const u8 *text, u32 len)
{
    if (span.length != len) return WP_FALSE;
    return len == 0 || memcmp(wp_strpool_get(&doc->strings, span), text, len) == 0;
}

wp_status wp_document_xe_find_or_add(wp_document *doc, const u8 *main, u32 main_len,
                                      const u8 *sub, u32 sub_len, u16 *out)
{
    u16 i;
    wp_index_entry e;
    wp_status st;

    *out = 0;
    if (main == NULL || main_len == 0) return WP_RANGE;
    if (sub == NULL) sub_len = 0;

    for (i = 1; i < doc->xe_count; i++) {
        if (span_is(doc, doc->xes[i].main, main, main_len) &&
            span_is(doc, doc->xes[i].sub, sub, sub_len)) {
            *out = i;
            return WP_OK;
        }
    }

    if (doc->xe_count == 0xFFFFu) return WP_RANGE;
    if ((u32)doc->xe_count + 2 > doc->xe_capacity) {
        u32 new_cap = wp_grow_capacity(doc->xe_capacity, (u32)doc->xe_count + 2, 4);
        void *mem;
        if (new_cap > 0xFFFFu) new_cap = 0xFFFFu;
        mem = mem_realloc(doc->xes, (u32)doc->xe_capacity * (u32)sizeof(wp_index_entry),
                          new_cap * (u32)sizeof(wp_index_entry));
        if (mem == NULL) return WP_NOMEM;
        doc->xes = (wp_index_entry *)mem;
        doc->xe_capacity = (u16)new_cap;
    }
    if (doc->xe_count == 0) {
        memset(&doc->xes[0], 0, sizeof(wp_index_entry));
        doc->xe_count = 1;
    }

    memset(&e, 0, sizeof(e));
    st = wp_strpool_append(&doc->strings, main, main_len, &e.main);
    if (st == WP_OK && sub_len > 0) st = wp_strpool_append(&doc->strings, sub, sub_len, &e.sub);
    if (st != WP_OK) return st;
    doc->xes[doc->xe_count] = e;
    *out = doc->xe_count;
    doc->xe_count++;
    return WP_OK;
}

const wp_index_entry *wp_document_xe_get(const wp_document *doc, u16 id)
{
    if (id == 0 || id >= doc->xe_count) return NULL;
    return &doc->xes[id];
}

wp_status wp_document_cmt_add(wp_document *doc, const u8 *text, u32 len, u16 *out)
{
    wp_span s;
    wp_status st;

    *out = 0;
    if (text == NULL) len = 0;
    if (doc->cmt_count == 0xFFFFu) return WP_RANGE;
    if ((u32)doc->cmt_count + 2 > doc->cmt_capacity) {
        u32 new_cap = wp_grow_capacity(doc->cmt_capacity, (u32)doc->cmt_count + 2, 4);
        void *mem;
        if (new_cap > 0xFFFFu) new_cap = 0xFFFFu;
        mem = mem_realloc(doc->cmts, (u32)doc->cmt_capacity * (u32)sizeof(wp_span),
                          new_cap * (u32)sizeof(wp_span));
        if (mem == NULL) return WP_NOMEM;
        doc->cmts = (wp_span *)mem;
        doc->cmt_capacity = (u16)new_cap;
    }
    if (doc->cmt_count == 0) {
        memset(&doc->cmts[0], 0, sizeof(wp_span));
        doc->cmt_count = 1;
    }
    memset(&s, 0, sizeof(s));
    if (len > 0) {
        st = wp_strpool_append(&doc->strings, text, len, &s);
        if (st != WP_OK) return st;
    }
    doc->cmts[doc->cmt_count] = s;
    *out = doc->cmt_count;
    doc->cmt_count++;
    return WP_OK;
}

const wp_span *wp_document_cmt_get(const wp_document *doc, u16 id)
{
    if (id == 0 || id >= doc->cmt_count) return NULL;
    return &doc->cmts[id];
}

/* Does `name` contain `word`, case ignored? */
static wp_bool name_has(const u8 *name, u32 len, const char *word)
{
    u32 wl = (u32)strlen(word), i, j;

    for (i = 0; i + wl <= len; i++) {
        for (j = 0; j < wl && ascii_lower(name[i + j]) == (u8)word[j]; j++) { }
        if (j == wl) return WP_TRUE;
    }
    return WP_FALSE;
}

u8 wp_font_family_guess(const u8 *name, u32 len)
{
    static const char *const modern[] = { "courier", "mono", "consol", "typewriter", "fixed",
                                          "terminal", "lucida console", "menlo", "monaco", NULL };
    static const char *const roman[] = { "times", "roman", "serif", "georgia", "garamond",
                                         "palatino", "book", "century", "cambria", "dutch",
                                         "new york", "baskerville", "bodoni", NULL };
    static const char *const script[] = { "script", "brush", "chancery", "comic", NULL };
    u32 i;

    if (len == 0) return (u8)WP_FAMILY_NIL;
    for (i = 0; modern[i] != NULL; i++) if (name_has(name, len, modern[i])) return (u8)WP_FAMILY_MODERN;
    /* "sans" before "serif": Microsoft Sans Serif is not a serif. */
    if (name_has(name, len, "sans")) return (u8)WP_FAMILY_SWISS;
    for (i = 0; roman[i] != NULL; i++) if (name_has(name, len, roman[i])) return (u8)WP_FAMILY_ROMAN;
    for (i = 0; script[i] != NULL; i++) if (name_has(name, len, script[i])) return (u8)WP_FAMILY_SCRIPT;
    return (u8)WP_FAMILY_SWISS;
}

const wp_char_style *wp_document_cstyle_get(const wp_document *doc, wp_cstyle handle)
{
    if (handle == 0 || handle >= doc->cstyle_count) return NULL;
    return &doc->cstyles[handle];
}

const wp_para_style *wp_document_pstyle_get(const wp_document *doc, wp_pstyle handle)
{
    if (handle == 0 || handle >= doc->pstyle_count) return NULL;
    return &doc->pstyles[handle];
}

wp_status wp_document_init(wp_document *doc)
{
    wp_status st;
    wp_char_style default_cs;
    wp_para_style default_ps;

    doc->cstyles = NULL;
    doc->cstyle_count = 0;
    doc->cstyle_capacity = 0;
    doc->pstyles = NULL;
    doc->pstyle_count = 0;
    doc->pstyle_capacity = 0;
    doc->images = NULL;
    doc->image_count = 0;
    doc->image_capacity = 0;
    doc->trows = NULL;
    doc->trow_count = 0;
    doc->trow_capacity = 0;
    doc->frames = NULL;
    doc->frame_count = 0;
    doc->frame_capacity = 0;
    doc->fonts = NULL;
    doc->xes = NULL;
    doc->xe_count = 0;
    doc->xe_capacity = 0;
    doc->cmts = NULL;
    doc->cmt_count = 0;
    doc->cmt_capacity = 0;
    doc->named = NULL;
    doc->named_count = 0;
    doc->named_capacity = 0;
    doc->font_count = 0;
    doc->font_capacity = 0;
    doc->sections = NULL;
    doc->section_count = 0;
    doc->section_capacity = 0;
    doc->title = 0;
    doc->author = 0;
    doc->modified = 0;
    doc->edits = 0;

    st = wp_strpool_init(&doc->strings);
    if (st != WP_OK) return st;

    memset(&default_cs, 0, sizeof(default_cs));
    default_cs.size_twips = 240; /* 12pt */

    memset(&default_ps, 0, sizeof(default_ps));
    default_ps.align = WP_ALIGN_LEFT;

    st = wp_document_cstyle_add(doc, &default_cs, &doc->default_cstyle);
    if (st != WP_OK) {
        wp_strpool_free(&doc->strings);
        return st;
    }

    st = wp_document_pstyle_add(doc, &default_ps, &doc->default_pstyle);
    if (st != WP_OK) {
        wp_strpool_free(&doc->strings);
        mem_free(doc->cstyles);
        return st;
    }

    return WP_OK;
}

wp_bool wp_document_is_modified(const wp_document *doc)
{
    return (doc != NULL && doc->modified != 0) ? WP_TRUE : WP_FALSE;
}

void wp_document_mark_saved(wp_document *doc)
{
    if (doc != NULL) doc->modified = 0;
}

void wp_document_mark_modified(wp_document *doc)
{
    if (doc != NULL) {
        doc->modified = 1;
        doc->edits++;
    }
}

void wp_section_paragraphs_drop(wp_section *section, u32 first, u32 count)
{
    u32 j;

    if (section == NULL || first >= section->para_count) return;
    if (count > section->para_count - first) count = section->para_count - first;
    for (j = first; j < first + count; j++) {
        wp_paragraph_layout_free(&section->paras[j]);
        mem_free(section->paras[j].runs);
    }
    memmove(&section->paras[first], &section->paras[first + count],
            (size_t)(section->para_count - first - count) * sizeof(wp_paragraph));
    section->para_count -= count;
}

void wp_document_free(wp_document *doc)
{
    u32 i;

    for (i = 0; i < doc->section_count; i++) {
        wp_section *sec = &doc->sections[i];
        u32 j;

        for (j = 0; j < sec->para_count; j++) {
            wp_paragraph_layout_free(&sec->paras[j]);
            mem_free(sec->paras[j].runs);
        }
        mem_free(sec->paras);
    }
    mem_free(doc->sections);
    mem_free(doc->cstyles);
    mem_free(doc->pstyles);
    mem_free(doc->images);
    mem_free(doc->trows);
    mem_free(doc->frames);
    mem_free(doc->fonts);
    mem_free(doc->xes);
    mem_free(doc->cmts);
    mem_free(doc->named);
    wp_strpool_free(&doc->strings);
}

/* ---- compacting the string pool (wp_document_compact_strings) ---------- */

typedef struct {
    u32      off;
    wp_span *sp;
} wp_compact_ref;

static int compact_cmp(const void *a, const void *b)
{
    u32 x = ((const wp_compact_ref *)a)->off, y = ((const wp_compact_ref *)b)->off;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* Calls take(sp) for every span of the document; returns how many. */
static u32 compact_walk(wp_document *doc, wp_compact_ref *out)
{
    u32 n = 0, si, pi, i;

#define WP_TAKE(s) do { if ((s).length > 0) { if (out != NULL) { out[n].off = (s).offset; out[n].sp = &(s); } n++; } } while (0)
    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = &doc->sections[si];
        WP_TAKE(sec->header);
        WP_TAKE(sec->footer);
        for (pi = 0; pi < sec->para_count; pi++) {
            wp_paragraph *para = &sec->paras[pi];
            u16 r;
            for (r = 0; r < para->run_count; r++) WP_TAKE(para->runs[r].text);
        }
    }
    for (i = 0; i < doc->font_count; i++) WP_TAKE(doc->fonts[i].name);
    for (i = 0; i < doc->xe_count; i++) { WP_TAKE(doc->xes[i].main); WP_TAKE(doc->xes[i].sub); }
    for (i = 0; i < doc->cmt_count; i++) WP_TAKE(doc->cmts[i]);
    for (i = 0; i < doc->named_count; i++) WP_TAKE(doc->named[i].name);
    for (i = 0; i < doc->image_count; i++) {
        WP_TAKE(doc->images[i].blob_path);
        WP_TAKE(doc->images[i].source_name);
        WP_TAKE(doc->images[i].drawing);
    }
#undef WP_TAKE
    return n;
}

wp_status wp_document_compact_strings(wp_document *doc, u32 *freed_out)
{
    wp_compact_ref *refs;
    u32 n, i, j, w, s, e, si, pi;
    u8 *b = doc->strings.bytes;

    if (freed_out != NULL) *freed_out = 0;
    if (doc->title != 0 || doc->author != 0) return WP_UNSUPPORTED;
    if (b == NULL || doc->strings.length <= 1) return WP_OK;
    n = compact_walk(doc, NULL);
    refs = (wp_compact_ref *)mem_alloc((n > 0 ? n : 1u) * (u32)sizeof(wp_compact_ref));
    if (refs == NULL) return WP_NOMEM;
    (void)compact_walk(doc, refs);
    qsort(refs, (size_t)n, sizeof(wp_compact_ref), compact_cmp);

    /* Live text as runs of overlapping or touching spans, each slid down
       to where the last ended; byte 0 is the pool's permanent sentinel. */
    w = 1;
    i = 0;
    while (i < n) {
        s = refs[i].off;
        e = s + refs[i].sp->length;
        for (j = i + 1; j < n && refs[j].off <= e; j++) {
            u32 end = refs[j].off + refs[j].sp->length;
            if (end > e) e = end;
        }
        if (s < w) {                     /* a span on the sentinel: keep it where it is */
            s = w;
            if (e < s) e = s;
        }
        if (s != w) memmove(b + w, b + s, e - s);
        for (; i < j; i++) refs[i].sp->offset = refs[i].off - s + w;
        w += e - s;
    }
    mem_free(refs);
    if (freed_out != NULL) *freed_out = doc->strings.length - w;
    doc->strings.length = w;
    for (si = 0; si < doc->section_count; si++)
        for (pi = 0; pi < doc->sections[si].para_count; pi++)
            doc->sections[si].paras[pi].layout_dirty = WP_TRUE;
    return WP_OK;
}
