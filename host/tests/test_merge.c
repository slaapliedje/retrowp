/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "merge.h"
#include "editing.h"
#include "labels.h"
#include "format_txt.h"
#include "format_rtf.h"
#include "layout.h"
#include "pageview.h"
#include "strpool.h"

/* Mail merge (merge.h). */

static void cell(const wp_merge_data *d, u32 row, u32 col, char *out)
{
    u32 k = row * d->fields + col, n = d->cell_len[k];
    memcpy(out, d->bytes + d->cell_at[k], n);
    out[n] = '\0';
}

void test_merge_finds_fields(void)
{
    static const char t[] = "Dear \xc2\xab" "First Name\xc2\xbb, \xc2\xab\xc2\xbb \xc2\xab" "a\nb\xc2\xbb \xc2\xabX\xc2\xbb";
    u32 s, e, na, nl;

    ASSERT_TRUE(wp_merge_next_field((const u8 *)t, (u32)strlen(t), 0, &s, &e, &na, &nl));
    ASSERT_EQ_U32(s, 5);
    ASSERT_EQ_U32(nl, 10);
    ASSERT_TRUE(memcmp(t + na, "First Name", 10) == 0);
    /* «» names nothing, a name never crosses a line: the next is «X». */
    ASSERT_TRUE(wp_merge_next_field((const u8 *)t, (u32)strlen(t), e, &s, &e, &na, &nl));
    ASSERT_EQ_U32(nl, 1);
    ASSERT_EQ_U32((u32)t[na], 'X');
    ASSERT_TRUE(!wp_merge_next_field((const u8 *)t, (u32)strlen(t), e, &s, &e, &na, &nl));
}

/* Commas; a quoted field holding a comma, a line break and a doubled
   quote; CRLF; a blank line skipped; a short row's missing cell empty;
   a byte-order mark before the names. */
void test_merge_reads_csv(void)
{
    static const char csv[] = "\xef\xbb\xbfName,Town,Note\r\n"
                              "Ann,\"Bath, Somerset\",\"says \"\"hi\"\"\nthen\"\r\n"
                              "\r\n"
                              "Bob,Leeds\r\n";
    wp_merge_data d;
    char c[64];

    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    ASSERT_EQ_U32(d.fields, 3);
    ASSERT_EQ_U32(d.records, 2);
    cell(&d, 0, 0, c); ASSERT_EQ_STR(c, "Name");
    cell(&d, 1, 1, c); ASSERT_EQ_STR(c, "Bath, Somerset");
    cell(&d, 1, 2, c); ASSERT_EQ_STR(c, "says \"hi\"\nthen");
    cell(&d, 2, 0, c); ASSERT_EQ_STR(c, "Bob");
    cell(&d, 2, 2, c); ASSERT_EQ_STR(c, "");
    ASSERT_EQ_U32((u32)wp_merge_data_column(&d, (const u8 *)" town ", 6), 1);
    ASSERT_TRUE(wp_merge_data_column(&d, (const u8 *)"County", 6) < 0);
    wp_merge_data_free(&d);
}

/* Tabs where the first line has more tabs than commas; nothing but a
   blank file has no names. */
void test_merge_reads_tabs(void)
{
    static const char tsv[] = "Name\tPrice, each\nWidget\t2,50\n";
    wp_merge_data d;
    char c[64];

    ASSERT_TRUE(wp_merge_data_read((const u8 *)tsv, (u32)strlen(tsv), &d) == WP_OK);
    ASSERT_EQ_U32(d.fields, 2);
    ASSERT_EQ_U32(d.records, 1);
    cell(&d, 1, 1, c); ASSERT_EQ_STR(c, "2,50");
    wp_merge_data_free(&d);
    ASSERT_TRUE(wp_merge_data_read((const u8 *)"\n\n", 2, &d) == WP_BADFMT);
}

/* Two records: the document twice, the second a section of its own (a
   new page); each field its record's value, a name in any case; a
   field the data lacks left to be seen. */
void test_merge_document(void)
{
    static const char tmpl[] = "Dear \xc2\xabname\xc2\xbb,\nYour \xc2\xab" "COLOUR\xc2\xbb \xc2\xabsize\xc2\xbb hat.\n";
    static const char csv[] = "Name,Colour\nAnn,red\nBob,blue\n";
    wp_document doc;
    wp_merge_data d;
    u32 copies = 0;
    char out[256];
    u32 n = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    ASSERT_TRUE(wp_merge_document(&doc, &d, &copies) == WP_OK);
    ASSERT_EQ_U32(copies, 2);
    ASSERT_EQ_U32(doc.section_count, 2);
    ASSERT_TRUE(format_txt_export(&doc, (u8 *)out, sizeof(out) - 1, &n) == WP_OK);
    out[n] = '\0';
    ASSERT_EQ_STR(out, "Dear Ann,\nYour red \xc2\xabsize\xc2\xbb hat.\n"
                       "Dear Bob,\nYour blue \xc2\xabsize\xc2\xbb hat.\n");
    wp_merge_data_free(&d);
    wp_document_free(&doc);
}

/* In RTF a field is Word's MERGEFIELD, its shown result «Name» -- and
   read back, the same text. */
void test_merge_fields_in_rtf(void)
{
    static const char tmpl[] = "Dear \xc2\xab" "First Name\xc2\xbb and \xc2\xabx\xc2\xbb.\n";
    static u8 rtf[4096];
    wp_document doc, back;
    u32 n = 0;
    char out[128];

    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    ASSERT_TRUE(format_rtf_export(&doc, rtf, sizeof(rtf) - 1, &n) == WP_OK);
    rtf[n] = '\0';
    ASSERT_TRUE(strstr((const char *)rtf, "{\\field{\\*\\fldinst MERGEFIELD \"First Name\" }{\\fldrslt \\'abFirst Name\\'bb}}") != NULL);
    ASSERT_TRUE(strstr((const char *)rtf, "MERGEFIELD x }") != NULL);
    ASSERT_TRUE(format_rtf_import(rtf, n, &back) == WP_OK);
    ASSERT_TRUE(format_txt_export(&back, (u8 *)out, sizeof(out) - 1, &n) == WP_OK);
    out[n] = '\0';
    ASSERT_EQ_STR(out, tmpl);
    wp_document_free(&back);
    wp_document_free(&doc);
}

static i32 same_px(i32 t) { return t; }

/* Labels: five records, two across and three down on a 6 x 9 inch
   column (an 8.5 x 11 page, margins 1.25 and 1) -- a table of three rows,
   each label 4320 twips wide and exactly 4320 tall, the last row
   filled out with an empty label; each row laid out at that pitch. */
void test_merge_labels(void)
{
    static const char tmpl[] = "\xc2\xabName\xc2\xbb\n\xc2\xabTown\xc2\xbb\n";
    static const char csv[] = "Name,Town\nAnn,Bath\nBob,Leeds\nCy,York\nDee,Ely\nEd,Hull\n";
    wp_document doc;
    wp_merge_data d;
    wp_section *sec;
    const wp_table_row *row;
    u32 copies = 0, pi;
    wp_paragraph *p;

    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 12240; sec->page_height = 15840;
    sec->margin_left = sec->margin_right = 1800;
    sec->margin_top = sec->margin_bottom = 1440;
    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    ASSERT_TRUE(wp_merge_labels(&doc, &d, 2, 3, 0, 0, &copies) == WP_OK);
    ASSERT_EQ_U32(copies, 5);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(sec->para_count, 5 * 2 + 1);   /* five labels of two lines, one empty */
    p = wp_section_paragraph_get(sec, 0);
    row = wp_document_trow_get(&doc, p->trow);
    ASSERT_TRUE(row != NULL);
    if (row != NULL) {
        ASSERT_EQ_U32(row->cell_count, 2);
        ASSERT_EQ_U32((u32)row->cell_right[0], 4320);
        ASSERT_EQ_U32((u32)row->cell_right[1], 8640);
        ASSERT_EQ_U32((u32)-row->height, 4320);
    }
    /* Ann's label: two paragraphs, the second ends the cell; Bob's ends
       the row; the empty last label ends the third. */
    ASSERT_EQ_U32(wp_section_paragraph_get(sec, 0)->tflags, 0);
    ASSERT_EQ_U32(wp_section_paragraph_get(sec, 1)->tflags, WP_TCELL_END);
    ASSERT_EQ_U32(wp_section_paragraph_get(sec, 3)->tflags, WP_TCELL_END | WP_TROW_END);
    ASSERT_EQ_U32(wp_section_paragraph_get(sec, 10)->tflags, WP_TCELL_END | WP_TROW_END);
    {
        wp_run *r = wp_paragraph_run_get(wp_section_paragraph_get(sec, 8), 0);
        ASSERT_TRUE(r != NULL && r->text.length == 2 && memcmp(wp_strpool_get(&doc.strings, r->text), "Ed", 2) == 0);
    }
    /* Laid out: every row exactly the label's height. */
    for (pi = 0; pi < sec->para_count; pi++) wp_section_paragraph_get(sec, pi)->layout_dirty = WP_TRUE;
    (void)wp_pageview_relayout(&doc, 12240);
    for (pi = 0; pi < sec->para_count; pi += 4) {
        const wp_paragraph_layout *l = (const wp_paragraph_layout *)wp_section_paragraph_get(sec, pi)->layout;
        ASSERT_TRUE(l != NULL && l->line_count > 0 && l->lines[0].row_h_twips == 4320);
    }
    /* Walked as every painter and the printer walk it: the second row
       starts a label's height below the first, whatever its text. */
    {
        wp_line_walk w;
        i32 cy_top = -1;
        wp_line_walk_start(&w, 0);
        for (pi = 0; pi < sec->para_count; pi++) {
            const wp_paragraph_layout *l = (const wp_paragraph_layout *)wp_section_paragraph_get(sec, pi)->layout;
            u32 li;
            for (li = 0; l != NULL && li < l->line_count; li++) {
                i32 top = wp_line_walk_next(&w, &l->lines[li], same_px);
                if (pi == 4 && li == 0) cy_top = top;
            }
        }
        ASSERT_EQ_U32((u32)cy_top, 4320);
        ASSERT_EQ_U32((u32)wp_table_row_extent(sec, 0, same_px), 4320);
    }
    wp_merge_data_free(&d);
    wp_document_free(&doc);

    /* A label holding a table is refused, nothing changed; so are 17 across. */
    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    ASSERT_TRUE(wp_merge_labels(&doc, &d, 17, 3, 0, 0, &copies) == WP_RANGE);
    wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0)->trow = 1;
    ASSERT_TRUE(wp_merge_labels(&doc, &d, 2, 3, 0, 0, &copies) == WP_UNSUPPORTED);
    ASSERT_EQ_U32(wp_document_section_get(&doc, 0)->para_count, 2);
    wp_merge_data_free(&d);
    wp_document_free(&doc);
}

/* Label Setup's marks: the grid a rule round every cell, in RTF too;
   the numbers small before each label's first line and not in the
   filled-out empties; the sheet still ten rows of exactly their pitch. */
void test_merge_labels_grid_and_numbers(void)
{
    static const char tmpl[] = "\xc2\xabName\xc2\xbb\nx\n";
    static u8 rtf[65536];
    char csv[128];
    wp_document doc;
    wp_merge_data d;
    wp_section *sec;
    const wp_table_row *row;
    u32 copies = 0, k, n = 0;

    strcpy(csv, "Name\n");
    for (k = 0; k < 11; k++) strcat(csv, "Ann\n");
    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    ASSERT_TRUE(wp_merge_labels(&doc, &d, 1, 10, 0, WP_LABELS_GRID | WP_LABELS_NUMBERS, &copies) == WP_OK);
    ASSERT_EQ_U32(copies, 11);
    sec = wp_document_section_get(&doc, 0);
    row = wp_document_trow_get(&doc, sec->paras[0].trow);
    ASSERT_TRUE(row != NULL && row->cell_borders[0] == WP_BORDER_BOX);
    {
        const wp_paragraph *last = wp_section_paragraph_get(sec, 20);   /* the eleventh's first line */
        const wp_run *num = &last->runs[0];
        ASSERT_EQ_U32(last->run_count, 2);
        ASSERT_TRUE(num->text.length == 3 && memcmp(wp_strpool_get(&doc.strings, num->text), "11 ", 3) == 0);
        ASSERT_EQ_U32((u32)wp_document_cstyle_get(&doc, num->style)->size_twips, 120);
        ASSERT_TRUE(memcmp(wp_strpool_get(&doc.strings, last->runs[1].text), "Ann", 3) == 0);
        ASSERT_EQ_U32(wp_section_paragraph_get(sec, 21)->run_count, 1);   /* its second has none */
    }
    for (k = 0; k < sec->para_count; k++) wp_section_paragraph_get(sec, k)->layout_dirty = WP_TRUE;
    (void)wp_pageview_relayout(&doc, 0);
    ASSERT_EQ_U32(((const wp_paragraph_layout *)sec->paras[18].layout)->lines[0].page, 0);   /* the tenth */
    ASSERT_EQ_U32(((const wp_paragraph_layout *)sec->paras[20].layout)->lines[0].page, 1);   /* the eleventh */
    ASSERT_TRUE(format_rtf_export(&doc, rtf, sizeof(rtf) - 1, &n) == WP_OK);
    rtf[n] = '\0';
    ASSERT_TRUE(strstr((const char *)rtf, "\\clbrdrt") != NULL);
    wp_merge_data_free(&d);
    wp_document_free(&doc);
}

/* A row's height goes to RTF as \trrh and comes back. */
void test_merge_row_height_in_rtf(void)
{
    static const char tmpl[] = "\xc2\xabName\xc2\xbb\n";
    static const char csv[] = "Name\nAnn\n";
    static u8 rtf[8192];
    wp_document doc, back;
    wp_merge_data d;
    u32 copies, n = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    ASSERT_TRUE(wp_merge_labels(&doc, &d, 3, 10, 0, 0, &copies) == WP_OK);
    ASSERT_TRUE(format_rtf_export(&doc, rtf, sizeof(rtf) - 1, &n) == WP_OK);
    rtf[n] = '\0';
    ASSERT_TRUE(strstr((const char *)rtf, "\\trrh-") != NULL);
    ASSERT_TRUE(format_rtf_import(rtf, n, &back) == WP_OK);
    {
        const wp_paragraph *p = wp_section_paragraph_get(wp_document_section_get(&back, 0), 0);
        const wp_table_row *row = wp_document_trow_get(&back, p->trow);
        const wp_table_row *orig = wp_document_trow_get(&doc, wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0)->trow);
        ASSERT_TRUE(row != NULL && orig != NULL && row->height == orig->height && row->height < 0);
    }
    wp_merge_data_free(&d);
    wp_document_free(&back);
    wp_document_free(&doc);
}

/* A record at a time: applied, the document is that record's; restored,
   it is the template again, its pool wound back to where it was -- so a
   long list prints without growing memory. */
void test_merge_apply_and_restore(void)
{
    static const char tmpl[] = "Dear \xc2\xabName\xc2\xbb, from \xc2\xabTown\xc2\xbb.\n";
    static const char csv[] = "Name,Town\nAnn,Bath\nBob,Leeds\n";
    wp_document doc;
    wp_merge_data d;
    wp_merge_mark m;
    char out[128];
    u32 n = 0, pool;

    ASSERT_TRUE(format_txt_import((const u8 *)tmpl, (u32)strlen(tmpl), &doc) == WP_OK);
    ASSERT_TRUE(wp_merge_data_read((const u8 *)csv, (u32)strlen(csv), &d) == WP_OK);
    pool = doc.strings.length;
    ASSERT_TRUE(wp_merge_apply(&doc, &d, 1, &m) == WP_OK);
    ASSERT_TRUE(format_txt_export(&doc, (u8 *)out, sizeof(out) - 1, &n) == WP_OK);
    out[n] = '\0';
    ASSERT_EQ_STR(out, "Dear Bob, from Leeds.\n");
    wp_merge_restore(&doc, &m);
    ASSERT_EQ_U32(doc.strings.length, pool);
    ASSERT_TRUE(format_txt_export(&doc, (u8 *)out, sizeof(out) - 1, &n) == WP_OK);
    out[n] = '\0';
    ASSERT_EQ_STR(out, tmpl);
    ASSERT_TRUE(wp_merge_apply(&doc, &d, 2, &m) == WP_RANGE);   /* no third record */
    wp_merge_restore(&doc, &m);
    wp_merge_data_free(&d);
    wp_document_free(&doc);
}

/* Every label sheet as its maker gives it: the labels inside the sheet,
   the space either side even (within a millimetre), and applied, the
   text column exactly a pitch a label each way. */
void test_label_sheets_fit(void)
{
    u32 i;
    ASSERT_TRUE(wp_label_sheet_count() >= 14);
    ASSERT_TRUE(wp_label_sheet_get(wp_label_sheet_count()) == NULL);
    for (i = 0; i < wp_label_sheet_count(); i++) {
        const wp_label_sheet *t = wp_label_sheet_get(i);
        wp_section sec;
        i32 right = t->sheet_w - t->left - (t->across - 1) * t->pitch_x - t->label_w;
        i32 bottom = t->sheet_h - t->top - (t->down - 1) * t->pitch_y - t->label_h;
        i32 gap;

        ASSERT_TRUE(t->label_w <= t->pitch_x && t->label_h <= t->pitch_y);
        ASSERT_TRUE(right >= 0 && bottom >= 0);
        ASSERT_TRUE(right - t->left <= 57 && t->left - right <= 57);
        ASSERT_TRUE(bottom - t->top <= 57 && t->top - bottom <= 57);
        memset(&sec, 0, sizeof(sec));
        gap = wp_label_sheet_apply(&sec, t);
        ASSERT_EQ_U32((u32)(sec.page_width - sec.margin_left - sec.margin_right), (u32)(t->across * t->pitch_x));
        ASSERT_EQ_U32((u32)(sec.page_height - sec.margin_top - sec.margin_bottom), (u32)(t->down * t->pitch_y));
        /* label k's left edge, inset by the gap, is where its text starts */
        ASSERT_EQ_U32((u32)(sec.margin_left + gap), (u32)(t->left + WP_LABEL_INSET));
    }
}

/* Every place among the names goes to the data and back to itself, or to
   the start of the field it was in. */
void test_merge_map(void)
{
    static const char text[] = "a\xc2\xabN\xc2\xbb\xc2\xabT\xc2\xbb" "b\xc2\xabX\xc2\xbb" "c";
    static const char list[] = "N,T\nLonger,\n";
    static const u32 to[] = { 0, 1, 1, 1, 1, 1, 7, 7, 7, 7, 7, 7, 8, 8, 8, 8, 8, 13, 14 };
    static const u32 back[] = { 0, 1, 1, 1, 1, 1, 1, 6, 12, 12, 12, 12, 12, 17, 18 };
    wp_document doc;
    wp_merge_data d;
    wp_merge_mark mark;
    wp_pos pos;
    u32 si, pi, i;
    wp_run *run;

    ASSERT_TRUE(wp_document_init(&doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(&doc, &si) == WP_OK);
    ASSERT_TRUE(wp_section_paragraph_add(wp_document_section_get(&doc, 0), &pi) == WP_OK);
    memset(&pos, 0, sizeof(pos));
    {
        wp_undo_journal j;
        wp_pos after;
        wp_undo_journal_init(&j);
        ASSERT_TRUE(wp_edit_insert_text(&doc, &j, pos, (const u8 *)text, (u32)strlen(text), &after) == WP_OK);
        wp_undo_journal_free(&j);
    }
    ASSERT_TRUE(wp_merge_data_read((const u8 *)list, (u32)strlen(list), &d) == WP_OK);
    ASSERT_TRUE(wp_merge_apply(&doc, &d, 0, &mark) == WP_OK);
    run = wp_paragraph_run_get(&wp_document_section_get(&doc, 0)->paras[0], 0);
    ASSERT_EQ_U32(run->text.length, 14);          /* aLongerb«X»c */
    for (i = 0; i < sizeof(to) / sizeof(to[0]); i++) {
        pos.offset = i;
        ASSERT_EQ_U32(wp_merge_map(&doc, &d, 0, &mark, pos, WP_TRUE).offset, to[i]);
    }
    for (i = 0; i < sizeof(back) / sizeof(back[0]); i++) {
        pos.offset = i;
        ASSERT_EQ_U32(wp_merge_map(&doc, &d, 0, &mark, pos, WP_FALSE).offset, back[i]);
    }
    pos.paragraph = 9;                            /* nowhere: left alone */
    ASSERT_EQ_U32(wp_merge_map(&doc, &d, 0, &mark, pos, WP_FALSE).paragraph, 9);
    wp_merge_restore(&doc, &mark);
    wp_merge_data_free(&d);
    wp_document_free(&doc);
}
