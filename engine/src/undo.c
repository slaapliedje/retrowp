/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include <stddef.h>
#include "editing.h"
#include "edit_internal.h"
#include "platform.h"

void wp_undo_journal_init(wp_undo_journal *journal)
{
    journal->undo_top = NULL;
    journal->redo_top = NULL;
    journal->spare_ends = NULL;
    journal->group_depth = 0;
    journal->lost_from = 0;
}

/* Every op starts zeroed, so a kind that does not use a field -- extra
   above all -- never carries garbage into free_stack. */
static wp_op *op_new(void)
{
    wp_op *op = (wp_op *)mem_alloc((u32)sizeof(wp_op));
    if (op != NULL) memset(op, 0, sizeof(*op));
    return op;
}

static void op_free(wp_op *op)
{
    mem_free(op->extra);
    mem_free(op);
}

static void free_stack(wp_op *top)
{
    while (top) {
        wp_op *next = top->next;
        op_free(top);
        top = next;
    }
}

void wp_undo_journal_free(wp_undo_journal *journal)
{
    free_stack(journal->undo_top);
    free_stack(journal->redo_top);
    free_stack(journal->spare_ends);
    journal->undo_top = NULL;
    journal->redo_top = NULL;
    journal->spare_ends = NULL;
    journal->group_depth = 0;
    journal->lost_from = 0;
}

wp_bool wp_undo_can_undo(const wp_undo_journal *journal)
{
    return (wp_bool)(journal->undo_top != NULL);
}

wp_bool wp_undo_can_redo(const wp_undo_journal *journal)
{
    return (wp_bool)(journal->redo_top != NULL);
}

static void clear_redo(wp_undo_journal *journal)
{
    free_stack(journal->redo_top);
    journal->redo_top = NULL;
}

/* What every journaled edit does once it has actually succeeded: drop
   the redo history a new edit invalidates, and record that the document
   no longer matches whatever is on disk.

   Setting the flag HERE rather than in the raw structural functions is
   the whole distinction. The raw functions are what importers build a
   document out of, and a freshly imported document is not modified -- it
   is exactly the file it came from. Only a user edit dirties it, and a
   user edit is precisely a journaled one. */
static void commit_edit(wp_document *doc, wp_undo_journal *journal)
{
    clear_redo(journal);
    wp_document_mark_modified(doc);
}

static wp_status insert_text(wp_document *doc, wp_undo_journal *journal, wp_pos pos,
                             const u8 *utf8, u32 len, wp_pos *out_pos, wp_bool typed);

wp_status wp_edit_insert_text(wp_document *doc, wp_undo_journal *journal, wp_pos pos,
                               const u8 *utf8, u32 len, wp_pos *out_pos)
{
    return insert_text(doc, journal, pos, utf8, len, out_pos, WP_FALSE);
}

wp_status wp_edit_type_text(wp_document *doc, wp_undo_journal *journal, wp_pos pos,
                             const u8 *utf8, u32 len, wp_pos *out_pos)
{
    return insert_text(doc, journal, pos, utf8, len, out_pos, WP_TRUE);
}

wp_status wp_edit_detach_typed(wp_document *doc, wp_undo_journal *journal, wp_pos *cursor)
{
    wp_op *op = journal != NULL ? journal->undo_top : NULL;
    wp_section *sec;
    wp_paragraph *para;
    u16 idx;
    u32 head;
    wp_status st;

    if (op == NULL || op->kind != (u8)WP_OP_INSERT_TEXT || op->style_after == 0) return WP_OK;
    sec = wp_document_section_get(doc, op->at.section);
    para = sec != NULL ? wp_section_paragraph_get(sec, op->at.paragraph) : NULL;
    if (para == NULL) return WP_RANGE;
    idx = find_run_ending_in_span(para, op->text);
    if (idx < para->run_count) {
        head = para->runs[idx].text.length - op->text.length;
        st = run_insert_at(para, (u16)(idx + 1), op->text, para->runs[idx].style);
        if (st != WP_OK) return st;
        para->runs[idx].text.length = head;
        para->layout_dirty = WP_TRUE;
        if (cursor != NULL && cursor->section == op->at.section &&
            cursor->paragraph == op->at.paragraph) {
            if (cursor->run == idx && cursor->offset > head) {
                cursor->run = (u32)idx + 1u;
                cursor->offset -= head;
            } else if (cursor->run > idx) {
                cursor->run++;
            }
        }
    }
    /* Its own run from here on, redone as one too: an edit journaled
       after this one names the runs as they now are. */
    op->style_after = 0;
    return WP_OK;
}

static wp_status insert_text(wp_document *doc, wp_undo_journal *journal, wp_pos pos,
                             const u8 *utf8, u32 len, wp_pos *out_pos, wp_bool typed)
{
    wp_status st;
    wp_pos local_out;
    wp_span new_span;
    wp_op *op;
    u16 runs_before = 0;

    /* Text put on a picture's paragraph goes in a new paragraph after the
       picture, made by a journaled split (Enter there makes the same one):
       a picture paragraph's runs are drawn and saved by nothing, so text
       added to them was lost. Undo takes the text, then the paragraph. */
    {
        wp_section *sec = wp_document_section_get(doc, pos.section);
        wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, pos.paragraph) : NULL;
        if (para != NULL && para->kind == (u8)WP_PARA_IMAGE) {
            wp_pos after;
            st = wp_edit_split_paragraph(doc, journal, pos, &after);
            if (st != WP_OK) return st;
            pos = after;
        }
    }

    /* The journal entry first: once the document has changed, nothing
       may fail, or the edit stands unrecorded (and reported as failed). */
    op = op_new();
    if (op == NULL) return WP_NOMEM;

    {
        wp_section *sec = wp_document_section_get(doc, pos.section);
        wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, pos.paragraph) : NULL;
        if (para != NULL) runs_before = para->run_count;
    }
    st = wp_strpool_append(&doc->strings, utf8, len, &new_span);
    if (st == WP_OK) {
        st = typed ? insert_span_typed(doc, pos, new_span, &local_out)
                   : insert_span_at_pos(doc, pos, new_span, &local_out);
    }
    if (st != WP_OK) {
        op_free(op);
        return st;
    }

    op->kind = (u8)WP_OP_INSERT_TEXT;
    op->at = pos;             /* the pre-insert position */
    op->text = new_span;      /* the inserted span -- also identifies what
                                  undo takes away: the run that is exactly
                                  it, or the tail of the run typing made
                                  longer with it */
    /* 1: the insert split a run in two around it, which undo joins
       again. Two runs more than before is a split (the halves and the
       text); one, a run of its own; none, a run made longer. */
    {
        wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, pos.section), pos.paragraph);
        op->style_before = (para != NULL && para->run_count == (u16)(runs_before + 2u)) ? 1u : 0u;
    }
    op->style_after = typed ? 1u : 0u;   /* 1: typed, so redo lengthens as typing did */

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;

    if (out_pos) *out_pos = local_out;
    return WP_OK;
}

wp_status wp_edit_delete_range(wp_document *doc, wp_undo_journal *journal,
                                u32 section, u32 paragraph, u16 run_index,
                                u32 start_offset, u32 end_offset)
{
    wp_status st;
    wp_section *sec;
    wp_paragraph *para;
    wp_run *run;
    wp_span deleted_span;
    wp_cstyle style;
    u8 case_tag;
    wp_op *op;

    sec = wp_document_section_get(doc, section);
    if (sec == NULL) return WP_RANGE;
    para = wp_section_paragraph_get(sec, paragraph);
    if (para == NULL) return WP_RANGE;
    if (run_index >= para->run_count) return WP_RANGE;
    run = &para->runs[run_index];
    if (start_offset >= end_offset || end_offset > run->text.length) return WP_RANGE;

    /* Capture BEFORE mutating: the deleted sub-span (in pool
       coordinates) and the run's style. Storing the deleted sub-span
       rather than the run's original full span is what lets undo AND
       redo both work uniformly across all four structural cases without
       needing more fields than wp_op has -- see docs/editing.md. */
    deleted_span.offset = run->text.offset + start_offset;
    deleted_span.length = end_offset - start_offset;
    style = run->style;

    if (start_offset == 0 && end_offset == run->text.length) {
        case_tag = 0; /* whole run removed */
    } else if (start_offset == 0) {
        case_tag = 2; /* right fragment survives (deleted was the left part) */
    } else if (end_offset == run->text.length) {
        case_tag = 1; /* left fragment survives (deleted was the right part) */
    } else {
        case_tag = 3; /* split: both fragments survive */
    }

    op = op_new();                 /* before the change: see wp_edit_insert_text */
    if (op == NULL) return WP_NOMEM;
    st = wp_document_delete_range_raw(doc, section, paragraph, run_index,
                                       start_offset, end_offset);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }

    op->kind = (u8)WP_OP_DELETE_TEXT;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = run_index;
    op->at.offset = 0; /* unused for this kind */
    op->text = deleted_span;
    op->style_before = style;
    op->style_after = case_tag;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;

    return WP_OK;
}

static void push_marker_op(wp_undo_journal *journal, wp_op *op, wp_op_kind kind)
{
    op->kind = (u8)kind;   /* every other field is op_new's zero */
    op->next = journal->undo_top;
    journal->undo_top = op;
}

void wp_undo_group_begin(wp_undo_journal *journal)
{
    wp_op *begin, *end;

    /* A new edit invalidates redo history -- the same rule every
       journaled op already applies, done once here rather than once
       per op inside the bracketed run (each of THOSE calls would
       harmlessly re-clear an already-empty stack, but there's no
       reason to). */
    clear_redo(journal);
    journal->group_depth++;
    if (journal->lost_from != 0) return;      /* inside an unmarked group */

    /* Both markers now, or neither: a BEGIN without its END (or the
       reverse) sent wp_edit_undo walking off the bottom of the stack. */
    begin = op_new();
    end = op_new();
    if (begin == NULL || end == NULL) {
        if (begin != NULL) op_free(begin);
        if (end != NULL) op_free(end);
        journal->lost_from = journal->group_depth;
        return;
    }
    push_marker_op(journal, begin, WP_OP_GROUP_BEGIN);
    end->next = journal->spare_ends;
    journal->spare_ends = end;
}

void wp_undo_group_end(wp_undo_journal *journal)
{
    if (journal->group_depth == 0) return;    /* no group open */
    if (journal->lost_from == 0) {
        wp_op *end = journal->spare_ends;
        journal->spare_ends = end->next;
        push_marker_op(journal, end, WP_OP_GROUP_END);
    } else if (journal->lost_from == journal->group_depth) {
        journal->lost_from = 0;
    }
    journal->group_depth--;
}

/* An empty paragraph at index `paragraph`, with these fields. */
static wp_status put_empty_paragraph(wp_document *doc, u32 section, u32 paragraph,
                                     wp_pstyle style, wp_trow trow, u8 tflags)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para;
    u32 idx;
    wp_status st;

    if (sec == NULL || paragraph > sec->para_count) return WP_RANGE;
    st = paragraph_insert_at(sec, paragraph, &idx);
    if (st != WP_OK) return st;
    para = wp_section_paragraph_get(sec, idx);
    para->style = style;
    para->trow = trow;
    para->tflags = tflags;
    para->layout_dirty = WP_TRUE;
    return WP_OK;
}

/* Takes out the empty paragraph at index `paragraph`; a paragraph with
   text in it is refused (its text must go, journaled, first). */
static wp_status take_empty_paragraph(wp_document *doc, u32 section, u32 paragraph)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    u16 i;

    if (para == NULL || sec->para_count < 2) return WP_RANGE;
    if (para->kind != (u8)WP_PARA_TEXT) return WP_RANGE;
    for (i = 0; i < para->run_count; i++) if (para->runs[i].text.length > 0) return WP_RANGE;
    paragraph_remove_at(sec, paragraph);
    return WP_OK;
}

/* op was allocated before the change it records (see wp_edit_insert_text). */
static wp_status push_para_op(wp_document *doc, wp_undo_journal *journal, wp_op *op, wp_op_kind kind,
                              u32 section, u32 paragraph, wp_pstyle style, wp_trow trow, u8 tflags)
{
    op->kind = (u8)kind;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = tflags;
    op->at.offset = 0;
    op->text.offset = 0;
    op->text.length = 0;
    op->style_before = style;
    op->style_after = trow;
    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_insert_empty_paragraph(wp_document *doc, wp_undo_journal *journal,
                                         u32 section, u32 paragraph,
                                         wp_pstyle style, wp_trow trow, u8 tflags)
{
    wp_op *op = op_new();
    wp_status st;

    if (op == NULL) return WP_NOMEM;
    st = put_empty_paragraph(doc, section, paragraph, style, trow, tflags);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }
    return push_para_op(doc, journal, op, WP_OP_INSERT_PARA, section, paragraph, style, trow, tflags);
}

wp_status wp_edit_remove_empty_paragraph(wp_document *doc, wp_undo_journal *journal,
                                         u32 section, u32 paragraph)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    wp_pstyle style;
    wp_trow trow;
    u8 tflags;
    wp_status st;
    wp_op *op;

    if (para == NULL) return WP_RANGE;
    style = para->style;
    trow = para->trow;
    tflags = para->tflags;
    op = op_new();
    if (op == NULL) return WP_NOMEM;
    st = take_empty_paragraph(doc, section, paragraph);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }
    return push_para_op(doc, journal, op, WP_OP_REMOVE_PARA, section, paragraph, style, trow, tflags);
}

static void section_dirty(wp_section *sec)
{
    u32 pi;
    for (pi = 0; pi < sec->para_count; pi++) sec->paras[pi].layout_dirty = WP_TRUE;
}

wp_status wp_edit_set_section(wp_document *doc, wp_undo_journal *journal,
                              u32 section, const wp_section *setup)
{
    wp_section *sec = wp_document_section_get(doc, section), *pair;
    wp_op *op;

    if (sec == NULL || setup == NULL) return WP_RANGE;
    op = op_new();
    pair = (wp_section *)mem_alloc((u32)(2u * sizeof(wp_section)));
    if (op == NULL || pair == NULL) {
        mem_free(op);
        mem_free(pair);
        return WP_NOMEM;
    }
    memset(pair, 0, 2u * sizeof(wp_section));
    wp_section_setup_copy(&pair[0], sec);
    wp_section_setup_copy(&pair[1], setup);
    wp_section_setup_copy(sec, setup);
    section_dirty(sec);
    op->kind = (u8)WP_OP_SET_SECTION;
    op->at.section = section;
    op->extra = pair;
    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_set_pstyle(wp_document *doc, wp_undo_journal *journal,
                             u32 section, u32 paragraph, wp_pstyle style)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    wp_op *op;

    if (para == NULL) return WP_RANGE;
    if (para->style == style) return WP_OK;
    op = op_new();
    if (op == NULL) return WP_NOMEM;
    op->kind = (u8)WP_OP_SET_PSTYLE;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->style_before = (u16)para->style;
    op->style_after = (u16)style;
    wp_paragraph_pstyle_set(para, style);
    para->layout_dirty = WP_TRUE;
    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_set_table(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, wp_trow trow, u8 tflags)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    wp_op *op;

    if (para == NULL) return WP_RANGE;
    if (para->trow == trow && para->tflags == tflags) return WP_OK;
    op = op_new();
    if (op == NULL) return WP_NOMEM;
    op->kind = (u8)WP_OP_SET_TABLE;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = para->tflags;
    op->at.offset = tflags;
    op->text.offset = 0;
    op->text.length = 0;
    op->style_before = para->trow;
    op->style_after = trow;
    para->trow = trow;
    para->tflags = tflags;
    para->layout_dirty = WP_TRUE;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_set_frame(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, wp_frame frame)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    wp_op *op;

    if (para == NULL) return WP_RANGE;
    if (frame != 0 && wp_document_frame_get(doc, frame) == NULL) return WP_RANGE;
    if (para->frame == frame) return WP_OK;
    op = op_new();
    if (op == NULL) return WP_NOMEM;
    op->kind = (u8)WP_OP_SET_FRAME;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = 0;
    op->at.offset = 0;
    op->text.offset = 0;
    op->text.length = 0;
    op->style_before = para->frame;
    op->style_after = frame;
    para->frame = frame;
    para->layout_dirty = WP_TRUE;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

/* The document's handle for this picture, added if it has none like it:
   the table only grows, and a picture may be changed many times. */
static wp_status image_find_or_add(wp_document *doc, const wp_image_desc *desc, wp_image *out)
{
    u16 i;

    for (i = 1; i < doc->image_count; i++) {
        if (memcmp(&doc->images[i], desc, sizeof(*desc)) == 0) { *out = (wp_image)i; return WP_OK; }
    }
    return wp_document_image_add(doc, desc, out);
}

wp_status wp_edit_set_image(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, const wp_image_desc *desc)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    wp_image handle = 0;
    wp_status st;
    wp_op *op;

    if (para == NULL || para->kind != (u8)WP_PARA_IMAGE) return WP_RANGE;
    op = op_new();
    if (op == NULL) return WP_NOMEM;
    st = image_find_or_add(doc, desc, &handle);
    if (st != WP_OK || handle == para->image) { op_free(op); return st; }
    op->kind = (u8)WP_OP_SET_IMAGE;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = 0;
    op->at.offset = 0;
    op->text.offset = 0;
    op->text.length = 0;
    op->style_before = para->image;
    op->style_after = handle;
    para->image = handle;
    para->layout_dirty = WP_TRUE;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_set_image_size(wp_document *doc, wp_undo_journal *journal,
                                 u32 section, u32 paragraph, i32 w, i32 h)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    const wp_image_desc *old;
    wp_image_desc desc;

    if (para == NULL || para->kind != (u8)WP_PARA_IMAGE || w <= 0 || h <= 0) return WP_RANGE;
    old = wp_document_image_get(doc, para->image);
    if (old == NULL) return WP_RANGE;
    desc = *old;   /* a copy: adding may move the table */
    desc.display_width_twips = w;
    desc.display_height_twips = h;
    return wp_edit_set_image(doc, journal, section, paragraph, &desc);
}

wp_status wp_edit_set_image_hidden(wp_document *doc, wp_undo_journal *journal,
                                   u32 section, u32 paragraph, wp_bool hidden,
                                   const u8 *name, u32 len)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;
    const wp_image_desc *old;
    wp_image_desc desc;

    if (para == NULL || para->kind != (u8)WP_PARA_IMAGE) return WP_RANGE;
    old = wp_document_image_get(doc, para->image);
    if (old == NULL) return WP_RANGE;
    desc = *old;   /* a copy: adding may move the table */
    desc.hidden = (u8)(hidden ? 1 : 0);
    if (len > 0 && (desc.source_name.length != len ||
                    memcmp(wp_strpool_get(&doc->strings, desc.source_name), name, len) != 0) &&
        wp_strpool_append(&doc->strings, name, len, &desc.source_name) != WP_OK) return WP_NOMEM;
    return wp_edit_set_image(doc, journal, section, paragraph, &desc);
}

/* WP_OP_ADD_IMAGE's change, and WP_OP_REMOVE_IMAGE's undone. */
static wp_status image_para_in(wp_document *doc, const wp_op *op)
{
    wp_section *sec = wp_document_section_get(doc, op->at.section);
    wp_paragraph *para;
    u32 at;
    wp_status st;

    if (sec == NULL || op->at.paragraph > sec->para_count) return WP_RANGE;
    st = paragraph_insert_at(sec, op->at.paragraph, &at);
    if (st != WP_OK) return st;
    para = wp_section_paragraph_get(sec, at);
    para->kind = (u8)WP_PARA_IMAGE;
    para->image = (wp_image)op->style_before;
    para->frame = (wp_frame)op->style_after;
    para->style = (wp_pstyle)op->text.length;
    para->layout_dirty = WP_TRUE;
    return WP_OK;
}

static wp_status image_para_out(wp_document *doc, const wp_op *op)
{
    wp_section *sec = wp_document_section_get(doc, op->at.section);

    if (sec == NULL || op->at.paragraph >= sec->para_count) return WP_RANGE;
    paragraph_remove_at(sec, op->at.paragraph);
    return WP_OK;
}

static wp_status image_para_op(wp_document *doc, wp_undo_journal *journal, wp_op_kind kind,
                               u32 section, u32 paragraph, wp_image image, wp_frame frame, wp_pstyle style)
{
    wp_op *op = op_new();
    wp_status st;

    if (op == NULL) return WP_NOMEM;
    op->kind = (u8)kind;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = 0;
    op->at.offset = 0;
    op->text.offset = 0;
    op->text.length = style;
    op->style_before = image;
    op->style_after = frame;
    st = kind == WP_OP_ADD_IMAGE ? image_para_in(doc, op) : image_para_out(doc, op);
    if (st != WP_OK) { op_free(op); return st; }

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_add_image(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, const wp_image_desc *desc, wp_frame frame)
{
    wp_image handle = 0;
    wp_status st;

    if (frame != 0 && wp_document_frame_get(doc, frame) == NULL) return WP_RANGE;
    st = image_find_or_add(doc, desc, &handle);
    if (st != WP_OK) return st;
    return image_para_op(doc, journal, WP_OP_ADD_IMAGE, section, paragraph, handle, frame, doc->default_pstyle);
}

wp_status wp_edit_remove_image(wp_document *doc, wp_undo_journal *journal, u32 section, u32 paragraph)
{
    wp_section *sec = wp_document_section_get(doc, section);
    wp_paragraph *para = sec != NULL ? wp_section_paragraph_get(sec, paragraph) : NULL;

    if (para == NULL || para->kind != (u8)WP_PARA_IMAGE || sec->para_count < 2) return WP_RANGE;
    return image_para_op(doc, journal, WP_OP_REMOVE_IMAGE, section, paragraph, para->image, para->frame, para->style);
}

/* A picture placed on the page: joined to what is beside it in the list,
   it would hand that text its frame, or lose its own to Undo. */
static wp_bool placed_picture(const wp_paragraph *p, const wp_paragraph *beside)
{
    return (wp_bool)(p->kind == (u8)WP_PARA_IMAGE && p->frame != 0 && p->trow == 0 && p->frame != beside->frame);
}

wp_status wp_edit_split_paragraph(wp_document *doc, wp_undo_journal *journal,
                                   wp_pos pos, wp_pos *out_pos)
{
    wp_status st;
    wp_pos local_out;
    wp_op *op;

    op = op_new();                 /* before the change: see wp_edit_insert_text */
    if (op == NULL) return WP_NOMEM;
    st = wp_document_split_paragraph_raw(doc, pos, &local_out);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }

    op->kind = (u8)WP_OP_SPLIT_PARA;
    op->at = pos;             /* the pre-split position; undo re-merges
                                  at (at.section, at.paragraph), redo
                                  re-splits at `at` again */
    op->text.offset = 0;      /* unused for this kind */
    op->text.length = 0;
    op->style_before = 0;
    op->style_after = 0;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;

    if (out_pos) *out_pos = local_out;
    return WP_OK;
}

wp_status wp_edit_split_section(wp_document *doc, wp_undo_journal *journal,
                                wp_pos pos, wp_pos *out_pos)
{
    wp_status st;
    wp_op *op;
    u32 at;
    wp_bool grouped = WP_FALSE;

    if (pos.section >= doc->section_count) return WP_RANGE;
    if (pos.run == 0 && pos.offset == 0) {
        if (pos.paragraph == 0) return WP_RANGE;   /* nothing would be left before it */
        at = pos.paragraph;
    } else {
        /* Mid-paragraph: Enter first, then the break -- one undo step. */
        wp_undo_group_begin(journal);
        grouped = WP_TRUE;
        st = wp_edit_split_paragraph(doc, journal, pos, NULL);
        if (st != WP_OK) { wp_undo_group_end(journal); return st; }
        at = pos.paragraph + 1;
    }

    op = op_new();
    if (op == NULL) {
        if (grouped) wp_undo_group_end(journal);
        return WP_NOMEM;
    }
    /* The section's page setup as it was: undoing the split gives it
       back to the joined section, whatever was set on the first half
       since (an envelope added before a letter, Page Setup after a
       break). Without it, the first half's would win. */
    op->extra = mem_alloc((u32)sizeof(wp_section));
    if (op->extra != NULL) {
        wp_section *was = (wp_section *)op->extra;
        *was = doc->sections[pos.section];
        was->paras = NULL;
        was->para_count = was->para_capacity = 0;
    }
    st = wp_document_split_section_raw(doc, pos.section, at);
    if (st != WP_OK) {
        op_free(op);
        if (grouped) wp_undo_group_end(journal);
        return st;
    }
    op->kind = (u8)WP_OP_SPLIT_SECTION;
    op->at.section = pos.section;
    op->at.paragraph = at;
    op->at.run = 0;
    op->at.offset = 0;
    op->text.offset = 0;
    op->text.length = 0;
    op->style_before = 0;
    op->style_after = 0;
    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;
    if (grouped) wp_undo_group_end(journal);

    if (out_pos) {
        out_pos->section = pos.section + 1;
        out_pos->paragraph = 0;
        out_pos->run = 0;
        out_pos->offset = 0;
    }
    return WP_OK;
}

wp_status wp_edit_merge_section(wp_document *doc, wp_undo_journal *journal,
                                u32 section, wp_pos *out_pos)
{
    wp_section *saved;
    wp_op *op;
    u32 before;
    wp_status st;

    if (section + 1 >= doc->section_count) return WP_RANGE;
    before = doc->sections[section].para_count;
    op = op_new();
    saved = (wp_section *)mem_alloc((u32)sizeof(wp_section));
    if (op == NULL || saved == NULL) {
        mem_free(op);
        mem_free(saved);
        return WP_NOMEM;
    }
    *saved = doc->sections[section + 1];   /* its page and header and footer */
    saved->paras = NULL;
    saved->para_count = saved->para_capacity = 0;

    st = wp_document_merge_section_raw(doc, section);
    if (st != WP_OK) {
        mem_free(saved);
        mem_free(op);
        return st;
    }
    op->kind = (u8)WP_OP_MERGE_SECTION;
    op->at.section = section;
    op->at.paragraph = before;
    op->extra = saved;
    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;

    if (out_pos) {
        out_pos->section = section;
        out_pos->paragraph = before;
        out_pos->run = 0;
        out_pos->offset = 0;
    }
    return WP_OK;
}

wp_bool wp_edit_backspace_section(wp_document *doc, wp_undo_journal *journal, wp_pos *cursor)
{
    wp_pos out;

    if (cursor->section == 0 || cursor->paragraph != 0 || cursor->run != 0 || cursor->offset != 0)
        return WP_FALSE;
    if (wp_edit_merge_section(doc, journal, cursor->section - 1, &out) == WP_OK) *cursor = out;
    return WP_TRUE;
}

wp_status wp_edit_merge_paragraph(wp_document *doc, wp_undo_journal *journal,
                                   u32 section, u32 paragraph, wp_pos *out_pos)
{
    wp_status st;
    wp_section *sec;
    wp_paragraph *absorbed;
    wp_pos local_out;
    wp_pstyle absorbed_style;
    wp_image absorbed_image, survivor_image;
    wp_op *op;

    /* Capture the absorbed (second) paragraph's own style BEFORE the
       merge -- the survivor keeps ITS OWN style through the merge (see
       docs/editing.md), so undo's re-split can't recover the absorbed
       paragraph's original style from the document alone; it must be
       journaled explicitly. */
    sec = wp_document_section_get(doc, section);
    if (sec == NULL) return WP_RANGE;
    absorbed = wp_section_paragraph_get(sec, paragraph + 1);
    if (absorbed == NULL) return WP_RANGE;
    {
        const wp_paragraph *first = wp_section_paragraph_get(sec, paragraph);
        wp_bool second_goes = placed_picture(absorbed, first);

        if (second_goes || placed_picture(first, absorbed)) {
            local_out.section = section;
            local_out.paragraph = paragraph;
            local_out.run = local_out.offset = 0;
            if (second_goes) paragraph_end_run_offset(first, &local_out.run, &local_out.offset);
            st = wp_edit_remove_image(doc, journal, section, second_goes ? paragraph + 1 : paragraph);
            if (st == WP_OK && out_pos) *out_pos = local_out;
            return st;
        }
    }
    absorbed_style = absorbed->style;

    /* A merge can delete a picture (see wp_document_merge_paragraph_raw):
       the absorbed paragraph if it is one, or the survivor if text is
       joined onto it. Neither can be read back afterwards, so each
       handle is journaled -- 0, never a real image, means "was text". */
    absorbed_image = (absorbed->kind == (u8)WP_PARA_IMAGE) ? absorbed->image : 0;
    survivor_image = 0;
    {
        const wp_paragraph *survivor = wp_section_paragraph_get(sec, paragraph);
        if (survivor != NULL && survivor->kind == (u8)WP_PARA_IMAGE &&
            absorbed->kind != (u8)WP_PARA_IMAGE && absorbed->run_count > 0) {
            survivor_image = survivor->image;
        }
    }

    op = op_new();                 /* before the change: see wp_edit_insert_text */
    if (op == NULL) return WP_NOMEM;
    st = wp_document_merge_paragraph_raw(doc, section, paragraph, &local_out);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }

    op->kind = (u8)WP_OP_MERGE_PARA;
    op->at = local_out;             /* the join point -- exactly what a
                                        re-split needs to undo this */
    op->text.offset = 0;            /* unused for this kind */
    op->text.length = survivor_image;   /* the same field-reuse trick
                                            INSERT_IMAGE plays with
                                            style_before */
    op->style_before = absorbed_style;  /* restored onto the resurrected
                                            paragraph on undo */
    op->style_after = absorbed_image;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;

    if (out_pos) *out_pos = local_out;
    return WP_OK;
}

wp_status wp_edit_insert_image(wp_document *doc, wp_undo_journal *journal,
                                wp_pos pos, const wp_image_desc *desc)
{
    wp_status st;
    wp_image handle;
    wp_pos split_out;
    wp_section *sec;
    wp_paragraph *image_para;
    u32 image_idx;
    wp_op *op;

    op = op_new();                 /* before the change: see wp_edit_insert_text */
    if (op == NULL) return WP_NOMEM;
    st = wp_document_image_add(doc, desc, &handle);
    if (st == WP_OK) st = wp_document_split_paragraph_raw(doc, pos, &split_out);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }

    /* split_out is (section, pos.paragraph + 1, 0, 0) -- the "after"
       paragraph split created. Insert the image paragraph immediately
       before it, at that same index (the after-paragraph shifts one
       further); split_out.paragraph is exactly the index paragraph_
       insert_at needs. */
    sec = wp_document_section_get(doc, pos.section);
    st = paragraph_insert_at(sec, split_out.paragraph, &image_idx);
    if (st != WP_OK) {
        op_free(op);
        return st;
    }

    image_para = wp_section_paragraph_get(sec, image_idx);
    image_para->kind = (u8)WP_PARA_IMAGE;
    image_para->image = handle;
    image_para->style = doc->default_pstyle;
    image_para->layout_dirty = WP_TRUE;

    op->kind = (u8)WP_OP_INSERT_IMAGE;
    op->at = pos;              /* the pre-insert position, same convention
                                   WP_OP_SPLIT_PARA uses */
    op->text.offset = 0;       /* unused for this kind */
    op->text.length = 0;
    op->style_before = (u16)handle;  /* the registered image handle */
    op->style_after = 0;

    commit_edit(doc, journal);
    op->next = journal->undo_top;
    journal->undo_top = op;

    return WP_OK;
}

/* Finds the (run, offset) position exactly byte_offset bytes into
   para's concatenated text, using the same canonical convention as
   everything else in this file (a boundary between two runs always
   resolves to the START of the LATER run, never the raw length of the
   earlier one, matching wp_pos_next's own crossing rule) -- except at
   the very end of the paragraph's content, which resolves to
   (run_count - 1, that run's length), matching paragraph_end_run_offset.
   Used by wp_edit_delete_selection to recover a stable position after
   a multi-step delete/merge sequence has restructured the paragraph's
   run array in ways that make the ORIGINAL (run, offset) pair no longer
   meaningful -- byte_offset (computed once, before any mutation) stays
   valid throughout, since nothing before it in the paragraph ever
   changes. */
static wp_pos pos_at_byte_offset_in_paragraph(u32 section, u32 paragraph,
                                               const wp_paragraph *para, u32 byte_offset)
{
    wp_pos pos;
    u32 consumed = 0;
    u32 r;

    pos.section = section;
    pos.paragraph = paragraph;

    if (para->run_count == 0) {
        pos.run = 0;
        pos.offset = 0;
        return pos;
    }

    for (r = 0; r < para->run_count; r++) {
        u32 len = para->runs[r].text.length;

        if (byte_offset < consumed + len) {
            pos.run = r;
            pos.offset = byte_offset - consumed;
            return pos;
        }
        if (byte_offset == consumed + len) {
            if ((u32)(r + 1) < para->run_count) {
                pos.run = r + 1; /* boundary: canonical form is the next run's start */
                pos.offset = 0;
            } else {
                pos.run = r; /* end of paragraph */
                pos.offset = len;
            }
            return pos;
        }
        consumed += len;
    }

    /* byte_offset beyond the paragraph's total length: clamp to end. */
    paragraph_end_run_offset(para, &pos.run, &pos.offset);
    return pos;
}

wp_status wp_edit_delete_selection(wp_document *doc, wp_undo_journal *journal,
                                    wp_selection sel, wp_pos *out_pos)
{
    wp_pos start, end;
    wp_section *sec;
    wp_status st;
    u32 prefix_len;
    u32 r;

    if (wp_pos_compare(sel.anchor, sel.caret) <= 0) {
        start = sel.anchor;
        end = sel.caret;
    } else {
        start = sel.caret;
        end = sel.anchor;
    }

    if (wp_pos_compare(start, end) == 0) {
        if (out_pos) *out_pos = start;
        return WP_OK;
    }

    if (start.section >= doc->section_count) return WP_RANGE;
    if (end.section >= doc->section_count) return WP_RANGE;
    if (start.section != end.section) {
        /* Across section breaks: the breaks go with the text, as in
           every word processor -- the sections the selection spans are
           merged first (journaled), end following its paragraphs into
           the section they join, and the rest is an ordinary delete.
           One undo step for all of it. */
        u32 s;
        wp_selection inner;

        wp_undo_group_begin(journal);
        for (s = end.section; s > start.section; s--) {
            u32 before = doc->sections[s - 1].para_count;
            st = wp_edit_merge_section(doc, journal, s - 1, NULL);
            if (st != WP_OK) { wp_undo_group_end(journal); return st; }
            end.section = s - 1;
            end.paragraph += before;
        }
        inner.anchor = start;
        inner.caret = end;
        st = wp_edit_delete_selection(doc, journal, inner, out_pos);
        wp_undo_group_end(journal);
        return st;
    }
    sec = &doc->sections[start.section];
    if (start.paragraph >= sec->para_count || end.paragraph >= sec->para_count) return WP_RANGE;

    /* Bytes preceding `start` within its own paragraph -- invariant
       across everything below, since nothing before `start` is ever
       touched; used at the end to recover a stable out_pos regardless
       of how the run array got restructured in between. */
    {
        const wp_paragraph *p = &sec->paras[start.paragraph];
        u32 rr;

        prefix_len = 0;
        for (rr = 0; rr < start.run; rr++) prefix_len += p->runs[rr].text.length;
        prefix_len += start.offset;
    }

    wp_undo_group_begin(journal);

    if (start.paragraph == end.paragraph) {
        /* Single paragraph: delete run-by-run from the LAST touched run
           back to the first, so earlier (not-yet-processed) runs' own
           indices never shift out from under a later step -- deleting/
           shrinking run R only ever affects indices >= R. */
        for (r = end.run; ; r--) {
            const wp_paragraph *p = &sec->paras[start.paragraph];
            u32 lo = (r == start.run) ? start.offset : 0;
            u32 hi = (r == end.run) ? end.offset : p->runs[r].text.length;

            if (hi > lo) {
                st = wp_edit_delete_range(doc, journal, start.section, start.paragraph,
                                           (u16)r, lo, hi);
                if (st != WP_OK) { wp_undo_group_end(journal); return st; }
            }
            if (r == start.run) break;
        }
    } else {
        u32 first_end_run, first_end_offset;
        u32 mid;

        paragraph_end_run_offset(&sec->paras[start.paragraph], &first_end_run, &first_end_offset);

        /* Tail of the first paragraph: from start to its end. */
        for (r = first_end_run; ; r--) {
            const wp_paragraph *p = &sec->paras[start.paragraph];
            u32 lo = (r == start.run) ? start.offset : 0;
            u32 hi = (r == first_end_run) ? first_end_offset : p->runs[r].text.length;

            if (hi > lo) {
                st = wp_edit_delete_range(doc, journal, start.section, start.paragraph,
                                           (u16)r, lo, hi);
                if (st != WP_OK) { wp_undo_group_end(journal); return st; }
            }
            if (r == start.run) break;
        }

        /* Head of the last paragraph: from its start through end. */
        for (r = end.run; ; r--) {
            const wp_paragraph *p = &sec->paras[end.paragraph];
            u32 hi = (r == end.run) ? end.offset : p->runs[r].text.length;

            if (hi > 0) {
                st = wp_edit_delete_range(doc, journal, end.section, end.paragraph,
                                           (u16)r, 0, hi);
                if (st != WP_OK) { wp_undo_group_end(journal); return st; }
            }
            if (r == 0) break;
        }

        /* Every whole paragraph strictly between start and end: empty
           it out first (journaled per-run delete, so the removal itself
           undoes correctly), THEN merge -- merging an already-empty
           paragraph into its neighbor appends nothing, it just removes
           the now-empty slot. Merging directly (without emptying first)
           would instead SPLICE that paragraph's full content into the
           survivor, the opposite of what a delete needs. */
        for (mid = end.paragraph - 1; mid > start.paragraph; mid--) {
            /* Last run first, so a removal only ever shifts indices the
               loop has already passed. A zero-length run is skipped, not
               deleted: wp_edit_delete_range rejects an empty range, and
               a blank line read from a file arrives as exactly that
               (one run of no text). Stopping on it left the document
               half-deleted on the Amiga -- the merges below absorb the
               empty run along with the paragraph. */
            for (r = sec->paras[mid].run_count; r > 0; r--) {
                const wp_paragraph *p = &sec->paras[mid];
                u32 hi = p->runs[r - 1].text.length;

                if (hi == 0) continue;
                st = wp_edit_delete_range(doc, journal, start.section, mid, (u16)(r - 1), 0, hi);
                if (st != WP_OK) { wp_undo_group_end(journal); return st; }
            }
        }

        /* Merge start.paragraph forward (end.paragraph - start.paragraph)
           times: each merge absorbs whatever paragraph now immediately
           follows it -- an emptied-out middle one, or on the final
           iteration the trimmed last paragraph. */
        {
            u32 merges = end.paragraph - start.paragraph;
            u32 k;

            for (k = 0; k < merges; k++) {
                st = wp_edit_merge_paragraph(doc, journal, start.section, start.paragraph, NULL);
                if (st != WP_OK) { wp_undo_group_end(journal); return st; }
            }
        }
    }

    wp_undo_group_end(journal);

    if (out_pos) {
        *out_pos = pos_at_byte_offset_in_paragraph(start.section, start.paragraph,
                                                     &sec->paras[start.paragraph], prefix_len);
    }
    return WP_OK;
}

wp_status wp_edit_paste_text(wp_document *doc, wp_undo_journal *journal, wp_pos pos,
                              const u8 *utf8, u32 len, wp_pos *out_pos)
{
    u32 i = 0;
    wp_pos cur = pos;
    wp_status st;

    while (i < len) {
        u32 line_start = i;

        while (i < len && utf8[i] != '\n') i++;
        if (i > line_start) {
            wp_pos out;
            st = wp_edit_insert_text(doc, journal, cur, utf8 + line_start, i - line_start, &out);
            if (st != WP_OK) {
                if (out_pos) *out_pos = cur;
                return st;
            }
            cur = out;
        }
        if (i < len && utf8[i] == '\n') {
            i++;
            /* wp_document_extract_text puts a '\n' AFTER every paragraph
               it joins, including the last one -- so a range ending on a
               paragraph boundary already ends "...text\n", not
               "...text". Splitting on that TRAILING newline too would
               create one extra empty paragraph beyond what was actually
               extracted; only split when there's real content after it. */
            if (i < len) {
                wp_pos out;
                st = wp_edit_split_paragraph(doc, journal, cur, &out);
                if (st != WP_OK) {
                    if (out_pos) *out_pos = cur;
                    return st;
                }
                cur = out;
            }
        }
    }

    if (out_pos) *out_pos = cur;
    return WP_OK;
}

static wp_status apply_single_undo_op(wp_document *doc, wp_op *op)
{
    wp_section *sec;
    wp_paragraph *para;
    wp_status st = WP_OK;

    if (op->kind == (u8)WP_OP_SPLIT_SECTION) {
        st = wp_document_merge_section_raw(doc, op->at.section);
        if (st == WP_OK && op->extra != NULL) {
            wp_section *back = &doc->sections[op->at.section];
            const wp_section *was = (const wp_section *)op->extra;
            wp_section_setup_copy(back, was);
        }
        return st;
    }
    if (op->kind == (u8)WP_OP_SET_SECTION) {
        sec = wp_document_section_get(doc, op->at.section);
        if (sec != NULL && op->extra != NULL) {
            wp_section_setup_copy(sec, &((const wp_section *)op->extra)[0]);
            section_dirty(sec);
        }
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_MERGE_SECTION) {
        /* Split where the join was, and give the section back its own
           page setup and header and footer. */
        st = wp_document_split_section_raw(doc, op->at.section, op->at.paragraph);
        if (st == WP_OK && op->extra != NULL) {
            wp_section *back = &doc->sections[op->at.section + 1];
            const wp_section *was = (const wp_section *)op->extra;
            wp_section_setup_copy(back, was);
        }
        return st;
    }
    sec = wp_document_section_get(doc, op->at.section);
    para = wp_section_paragraph_get(sec, op->at.paragraph);

    if (op->kind == (u8)WP_OP_ADD_IMAGE) return image_para_out(doc, op);
    if (op->kind == (u8)WP_OP_REMOVE_IMAGE) return image_para_in(doc, op);
    if (op->kind == (u8)WP_OP_INSERT_PARA) {
        (void)take_empty_paragraph(doc, op->at.section, op->at.paragraph);
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_REMOVE_PARA) {
        return put_empty_paragraph(doc, op->at.section, op->at.paragraph, (wp_pstyle)op->style_before,
                                   (wp_trow)op->style_after, (u8)op->at.run);
    }
    if (op->kind == (u8)WP_OP_SET_PSTYLE) {
        if (para != NULL) {
            wp_paragraph_pstyle_set(para, (wp_pstyle)op->style_before);
            para->layout_dirty = WP_TRUE;
        }
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_SET_FRAME) {
        if (para != NULL) {
            para->frame = (wp_frame)op->style_before;
            para->layout_dirty = WP_TRUE;
        }
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_SET_IMAGE) {
        if (para != NULL) {
            para->image = (wp_image)op->style_before;
            para->layout_dirty = WP_TRUE;
        }
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_SET_TABLE) {
        if (para != NULL) {
            para->trow = (wp_trow)op->style_before;
            para->tflags = (u8)op->at.run;
            para->layout_dirty = WP_TRUE;
        }
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_INSERT_TEXT) {
        u16 idx = find_run_by_span(para, op->text);
        if (idx < para->run_count) {
            run_remove_at(para, idx);
            /* The run the insert split, whole again: its halves joined.
               Left split, the text was right and the runs were not, and
               every older entry that names a run by its index -- a
               delete's -- then named another (found by the undo fuzz
               under SVR4's rand, M28 T28.1). */
            if (op->style_before == 1u && idx > 0 && idx < para->run_count) {
                wp_run *left = &para->runs[idx - 1];
                const wp_run *right = &para->runs[idx];
                if (left->text.offset + left->text.length == right->text.offset && left->style == right->style) {
                    left->text.length += right->text.length;
                    run_remove_at(para, idx);
                }
            }
            para->layout_dirty = WP_TRUE;
        } else {
            idx = find_run_ending_in_span(para, op->text);
            if (idx < para->run_count) {
                para->runs[idx].text.length -= op->text.length;
                para->layout_dirty = WP_TRUE;
            }
        }
    } else if (op->kind == (u8)WP_OP_DELETE_TEXT) {
        u16 run_index = (u16)op->at.run;

        switch (op->style_after) {
            case 0: /* whole run removed -- reinsert it */
                st = run_insert_at(para, run_index, op->text, op->style_before);
                break;
            case 1: /* left survived -- extend length back over the deleted part */
                para->runs[run_index].text.length += op->text.length;
                break;
            case 2: /* right survived -- extend offset/length back over the deleted part */
                para->runs[run_index].text.offset = op->text.offset;
                para->runs[run_index].text.length += op->text.length;
                break;
            default: /* 3: split -- merge the gap back in, drop the extra fragment run */
                para->runs[run_index].text.length +=
                    op->text.length + para->runs[run_index + 1].text.length;
                run_remove_at(para, (u16)(run_index + 1));
                break;
        }
    } else if (op->kind == (u8)WP_OP_SPLIT_PARA) {
        st = wp_document_merge_paragraph_raw(doc, op->at.section, op->at.paragraph, NULL);
    } else if (op->kind == (u8)WP_OP_MERGE_PARA) {
        wp_paragraph *resurrected;

        /* Failing, nothing has changed (split_paragraph_raw is all or
           nothing) -- and the paragraph after it is NOT the resurrected
           one, so stop here. */
        st = wp_document_split_paragraph_raw(doc, op->at, NULL);
        if (st != WP_OK) return st;
        /* Re-split defaults the new paragraph's style to a COPY of the
           survivor's (see docs/editing.md) -- correct for a real Enter
           keypress, but wrong here: the paragraph being resurrected had
           its OWN original style before the merge absorbed it, journaled
           explicitly in style_before since the document alone can't
           recover it after the fact. */
        resurrected = wp_section_paragraph_get(sec, op->at.paragraph + 1);
        wp_paragraph_pstyle_set(resurrected, (wp_pstyle)op->style_before);
        /* And either picture the merge deleted. The re-split left both
           paragraphs as text; a picture's has no runs, which the split
           at the join point already guarantees. */
        if (op->style_after != 0) {
            resurrected->kind = (u8)WP_PARA_IMAGE;
            resurrected->image = (wp_image)op->style_after;
        }
        if (op->text.length != 0) {
            wp_paragraph *survivor = wp_section_paragraph_get(sec, op->at.paragraph);
            survivor->kind = (u8)WP_PARA_IMAGE;
            survivor->image = (wp_image)op->text.length;
            survivor->layout_dirty = WP_TRUE;
        }
    } else if (op->kind == (u8)WP_OP_INSERT_IMAGE) {
        /* Inverse of insert: remove the image paragraph this created (at
           at.paragraph + 1) and merge the split-off tail paragraph back
           into the original -- insert-image is built from split_
           paragraph_raw + one extra paragraph insert, so its inverse is
           the same two-step shape WP_OP_SPLIT_PARA's own undo already
           uses. The registered wp_image_desc stays in doc->images --
           side tables are append-only, same as cstyles/pstyles. */
        /* Room to merge the tail back BEFORE the picture goes: the merge
           then cannot fail, so this is never left half done. */
        {
            wp_paragraph *head = wp_section_paragraph_get(sec, op->at.paragraph);
            wp_paragraph *tail = wp_section_paragraph_get(sec, op->at.paragraph + 2);
            if (head == NULL || tail == NULL) return WP_RANGE;
            st = wp_paragraph_run_reserve(head, (u32)head->run_count + (u32)tail->run_count);
            if (st != WP_OK) return st;
        }
        paragraph_remove_at(sec, op->at.paragraph + 1);
        st = wp_document_merge_paragraph_raw(doc, op->at.section, op->at.paragraph, NULL);
    } else if (op->kind == (u8)WP_OP_SET_CSTYLE) {
        /* The run is still exactly where styling left it: this op moved
           no bytes, so no index in the paragraph has shifted since.  The
           run boundaries the styling introduced stay -- see
           wp_edit_style_range's own comment on why that is the contract
           and not an oversight. */
        wp_run_cstyle_set(para, (u16)op->at.run, (wp_cstyle)op->style_before);
        para->layout_dirty = WP_TRUE;
    }
    return st;
}

static wp_status apply_single_redo_op(wp_document *doc, wp_op *op)
{
    wp_section *sec;
    wp_paragraph *para;
    wp_status st = WP_OK;

    if (op->kind == (u8)WP_OP_SPLIT_SECTION) {
        return wp_document_split_section_raw(doc, op->at.section, op->at.paragraph);
    }
    if (op->kind == (u8)WP_OP_MERGE_SECTION) {
        return wp_document_merge_section_raw(doc, op->at.section);
    }
    if (op->kind == (u8)WP_OP_SET_SECTION) {
        sec = wp_document_section_get(doc, op->at.section);
        if (sec == NULL || op->extra == NULL) return WP_RANGE;
        wp_section_setup_copy(sec, &((const wp_section *)op->extra)[1]);
        section_dirty(sec);
        return WP_OK;
    }
    if (op->kind == (u8)WP_OP_ADD_IMAGE) return image_para_in(doc, op);
    if (op->kind == (u8)WP_OP_REMOVE_IMAGE) return image_para_out(doc, op);
    if (op->kind == (u8)WP_OP_INSERT_PARA) {
        return put_empty_paragraph(doc, op->at.section, op->at.paragraph, (wp_pstyle)op->style_before,
                                   (wp_trow)op->style_after, (u8)op->at.run);
    }
    if (op->kind == (u8)WP_OP_REMOVE_PARA) {
        return take_empty_paragraph(doc, op->at.section, op->at.paragraph);
    }
    sec = wp_document_section_get(doc, op->at.section);
    para = wp_section_paragraph_get(sec, op->at.paragraph);

    if (op->kind == (u8)WP_OP_INSERT_TEXT) {
        wp_pos out_pos;
        st = op->style_after != 0 ? insert_span_typed(doc, op->at, op->text, &out_pos)
                                  : insert_span_at_pos(doc, op->at, op->text, &out_pos);
    } else if (op->kind == (u8)WP_OP_DELETE_TEXT) {
        /* At this point undo has restored the run to one contiguous
           span at op->at.run; op->text (still in pool coordinates)
           tells us exactly where within it to cut again, regardless of
           which of the four cases this originally was. */
        u16 run_index = (u16)op->at.run;
        u32 start_offset = op->text.offset - para->runs[run_index].text.offset;
        u32 end_offset = start_offset + op->text.length;

        st = wp_document_delete_range_raw(doc, op->at.section, op->at.paragraph,
                                           run_index, start_offset, end_offset);
    } else if (op->kind == (u8)WP_OP_SPLIT_PARA) {
        st = wp_document_split_paragraph_raw(doc, op->at, NULL);
    } else if (op->kind == (u8)WP_OP_MERGE_PARA) {
        st = wp_document_merge_paragraph_raw(doc, op->at.section, op->at.paragraph, NULL);
    } else if (op->kind == (u8)WP_OP_INSERT_IMAGE) {
        /* Redo replays the exact same two-step sequence wp_edit_insert_
           image itself performs, reusing the ALREADY-registered image
           handle from style_before rather than calling wp_document_
           image_add again (which would append a duplicate descriptor). */
        wp_pos split_out;

        st = wp_document_split_paragraph_raw(doc, op->at, &split_out);
        if (st == WP_OK) {
            u32 image_idx;

            st = paragraph_insert_at(sec, split_out.paragraph, &image_idx);
            if (st == WP_OK) {
                wp_paragraph *image_para = wp_section_paragraph_get(sec, image_idx);

                image_para->kind = (u8)WP_PARA_IMAGE;
                image_para->image = (wp_image)op->style_before;
                image_para->style = doc->default_pstyle;
                image_para->layout_dirty = WP_TRUE;
            }
        }
    } else if (op->kind == (u8)WP_OP_SET_CSTYLE) {
        wp_run_cstyle_set(para, (u16)op->at.run, (wp_cstyle)op->style_after);
        para->layout_dirty = WP_TRUE;
    } else if (op->kind == (u8)WP_OP_SET_PSTYLE && para != NULL) {
        wp_paragraph_pstyle_set(para, (wp_pstyle)op->style_after);
        para->layout_dirty = WP_TRUE;
    } else if (op->kind == (u8)WP_OP_SET_FRAME && para != NULL) {
        para->frame = (wp_frame)op->style_after;
        para->layout_dirty = WP_TRUE;
    } else if (op->kind == (u8)WP_OP_SET_IMAGE && para != NULL) {
        para->image = (wp_image)op->style_after;
        para->layout_dirty = WP_TRUE;
    } else if (op->kind == (u8)WP_OP_SET_TABLE && para != NULL) {
        para->trow = (wp_trow)op->style_after;
        para->tflags = (u8)op->at.offset;
        para->layout_dirty = WP_TRUE;
    }

    return st;
}

/* A plain op (not part of any group) is popped, applied, and pushed to
   redo in exactly one iteration -- depth starts and stays at 0, so the
   loop condition is false after the first pass, identical to this
   function's pre-M8.5 behavior. A WP_OP_GROUP_END instead only
   increments depth (no inverse to apply for a marker itself); the loop
   then keeps consuming ops -- applying each one's inverse, and tracking
   further nested GROUP_END/GROUP_BEGIN pairs via the same counter --
   until the GROUP_BEGIN that brings depth back to 0, which is guaranteed
   to be this group's own opening marker (nesting is always well-formed:
   every wp_undo_group_end call has a matching prior wp_undo_group_begin).
   See docs/editing.md's "Undo Grouping" section. */
wp_status wp_edit_undo(wp_document *doc, wp_undo_journal *journal)
{
    wp_op *op;
    int depth = 0;

    if (journal->undo_top == NULL) return WP_ERR;

    /* Conservative: an undo or a redo may well land the document
       back on exactly what is saved on disk, but the journal has no
       record of WHICH node was the save point, and a pointer to one
       could dangle the moment redo history is discarded. So any
       journal movement counts as modified. The cost is a warning the
       writer did not strictly need; the alternative failure is losing
       their work silently. Set only AFTER the nothing-to-do early
       return: a rejected undo changed nothing and must not dirty a
       clean document. */
    wp_document_mark_modified(doc);


    /* All or nothing. Each op's own undo is all or nothing (the raw
       operations reserve before they change anything), so if one fails
       -- out of memory, on a 1 MB machine -- the ops this call already
       undid are redone, newest first, and the failed op and everything
       above it stay where they were: the document and both stacks are
       as they were before the call, and it answers the failure. Going
       on instead applied the rest of a group to a document they no
       longer matched (host/tests/test_oom_walk.c: a NULL run). Redoing
       what was just undone needs no more memory than it gave back. */
    {
        wp_op *redo_mark = journal->redo_top;
        wp_status st = WP_OK;

        do {
            op = journal->undo_top;

            if (op->kind == (u8)WP_OP_GROUP_END) {
                depth++;
            } else if (op->kind == (u8)WP_OP_GROUP_BEGIN) {
                depth--;
            } else {
                st = apply_single_undo_op(doc, op);
                if (st != WP_OK) break;
            }

            journal->undo_top = op->next;
            op->next = journal->redo_top;
            journal->redo_top = op;
        } while (depth > 0 && journal->undo_top != NULL);   /* never past the bottom */

        if (st != WP_OK) {
            while (journal->redo_top != redo_mark) {
                op = journal->redo_top;
                if (op->kind != (u8)WP_OP_GROUP_BEGIN && op->kind != (u8)WP_OP_GROUP_END)
                    (void)apply_single_redo_op(doc, op);
                journal->redo_top = op->next;
                op->next = journal->undo_top;
                journal->undo_top = op;
            }
            return st;
        }
    }
    return WP_OK;
}

/* Mirrors wp_edit_undo: undo pushes a group's markers onto the redo
   stack in the exact order it popped them from the undo stack, which
   (LIFO twice) restores their ORIGINAL chronological push order on the
   redo stack -- so redo can walk it forward, treating GROUP_BEGIN as
   "entering" (depth++) and GROUP_END as "leaving" (depth--), the mirror
   image of undo's roles for the same two markers. */
wp_status wp_edit_redo(wp_document *doc, wp_undo_journal *journal)
{
    wp_op *op;
    int depth = 0;
    wp_status st = WP_OK;

    if (journal->redo_top == NULL) return WP_ERR;

    /* Conservative: an undo or a redo may well land the document
       back on exactly what is saved on disk, but the journal has no
       record of WHICH node was the save point, and a pointer to one
       could dangle the moment redo history is discarded. So any
       journal movement counts as modified. The cost is a warning the
       writer did not strictly need; the alternative failure is losing
       their work silently. Set only AFTER the nothing-to-do early
       return: a rejected undo changed nothing and must not dirty a
       clean document. */
    wp_document_mark_modified(doc);


    /* All or nothing, as wp_edit_undo: an op that fails stops the
       redo, and the ops this call redid are undone again, newest first,
       so the document and both stacks are as they were. (It used to go
       on past a failed op, applying the rest of the group to a document
       they did not match.) */
    {
        wp_op *undo_mark = journal->undo_top;

        do {
            op = journal->redo_top;

            if (op->kind == (u8)WP_OP_GROUP_BEGIN) {
                depth++;
            } else if (op->kind == (u8)WP_OP_GROUP_END) {
                depth--;
            } else {
                st = apply_single_redo_op(doc, op);
                if (st != WP_OK) break;
            }

            journal->redo_top = op->next;
            op->next = journal->undo_top;
            journal->undo_top = op;
        } while (depth > 0 && journal->redo_top != NULL);   /* never past the top */

        if (st != WP_OK) {
            while (journal->undo_top != undo_mark) {
                op = journal->undo_top;
                if (op->kind != (u8)WP_OP_GROUP_BEGIN && op->kind != (u8)WP_OP_GROUP_END)
                    (void)apply_single_undo_op(doc, op);
                journal->undo_top = op->next;
                op->next = journal->redo_top;
                journal->redo_top = op;
            }
        }
    }
    return st;
}

/* -- Character styling over a range ------------------------------------ */

/* One run's worth of the work: compute the new style handle from the run's
   OWN current style plus the delta, record the change, apply it. Returns
   WP_OK and does nothing when the delta leaves this run's style as it was
   -- an unchanged run needs no op, and a range that changes nothing then
   leaves an empty group, which undo/redo already handle. */
static wp_status style_one_run(wp_document *doc, wp_undo_journal *journal,
                                u32 section, u32 paragraph,
                                wp_paragraph *para, u16 run_index,
                                const wp_style_delta *delta)
{
    const wp_char_style *current = wp_document_cstyle_get(doc, para->runs[run_index].style);
    wp_char_style want;
    wp_cstyle handle;
    wp_cstyle before = para->runs[run_index].style;
    wp_status st;
    wp_op *op;

    if (current == NULL) return WP_ERR;

    want = *current;
    want.flags = (u16)((want.flags | delta->flags_set) & (u16)~delta->flags_clear);
    if (delta->size_twips > 0) want.size_twips = delta->size_twips;
    if (delta->set_font) want.font = delta->font;
    if (delta->set_xe) want.xe = delta->xe;
    if (delta->set_cmt) want.cmt = delta->cmt;

    if (want.flags == current->flags && want.size_twips == current->size_twips &&
        want.font == current->font && want.xe == current->xe && want.cmt == current->cmt)
        return WP_OK;                       /* already what was asked for */

    st = wp_document_cstyle_find_or_add(doc, &want, &handle);
    if (st != WP_OK) return st;
    if (handle == before) return WP_OK;

    op = op_new();
    if (op == NULL) return WP_NOMEM;

    op->kind = (u8)WP_OP_SET_CSTYLE;
    op->at.section = section;
    op->at.paragraph = paragraph;
    op->at.run = run_index;
    op->at.offset = 0;                      /* a style belongs to a whole run */
    op->text.offset = 0;
    op->text.length = 0;                    /* unused for this kind */
    op->style_before = (u16)before;
    op->style_after = (u16)handle;

    wp_run_cstyle_set(para, run_index, handle);

    op->next = journal->undo_top;
    journal->undo_top = op;
    return WP_OK;
}

wp_status wp_edit_style_range(wp_document *doc, wp_undo_journal *journal,
                               wp_pos start, wp_pos end,
                               const wp_style_delta *delta)
{
    u32 si, pi;
    wp_status st = WP_OK;

    if (doc == NULL || journal == NULL || delta == NULL) return WP_ERR;

    if (wp_pos_compare(start, end) > 0) {
        wp_pos swap = start; start = end; end = swap;
    }
    if (wp_pos_compare(start, end) == 0) return WP_OK;

    commit_edit(doc, journal);
    wp_undo_group_begin(journal);

    for (si = start.section; si <= end.section && si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);

        for (pi = 0; pi < sec->para_count && st == WP_OK; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            u32 from, to, consumed = 0;
            u16 ri, split_index;
            u32 split_offset;

            if (!range_in_paragraph(para, si, pi, start, end, &from, &to)) continue;

            /* Both boundaries first, so that afterwards every run is
               either wholly inside the range or wholly outside it.  The
               far end is split before the near one would move it: run
               indices shift, byte offsets do not, so each split is found
               by byte. */
            run_at_byte(para, to, &split_index, &split_offset);
            st = run_split_at(para, split_index, split_offset);
            if (st != WP_OK) break;
            run_at_byte(para, from, &split_index, &split_offset);
            st = run_split_at(para, split_index, split_offset);
            if (st != WP_OK) break;

            for (ri = 0; ri < para->run_count && st == WP_OK; ri++) {
                u32 run_start = consumed;
                u32 run_end = consumed + para->runs[ri].text.length;
                consumed = run_end;

                if (run_start >= from && run_end <= to && run_end > run_start)
                    st = style_one_run(doc, journal, si, pi, para, ri, delta);
            }

            para->layout_dirty = WP_TRUE;   /* bold is wider than roman */
        }
        if (st != WP_OK) break;
    }

    wp_undo_group_end(journal);
    return st;
}
