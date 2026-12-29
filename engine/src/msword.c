/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "msword.h"
#include "utf8.h"

/* See msword.h for the full design account. */

void wp_msword_init(wp_msword_state *vs, wp_document *doc, wp_undo_journal *journal)
{
    wp_msword_init_layout(vs, doc, journal, NULL);
}

void wp_msword_init_layout(wp_msword_state *vs, wp_document *doc, wp_undo_journal *journal,
                           const wp_ml_layout *layout)
{
    vs->layout = layout != NULL ? layout : &wp_ml_layout_msword;
    vs->doc = doc;
    vs->journal = journal;
    vs->cursor = wp_pos_doc_start(doc);
    vs->selecting = WP_FALSE;

    vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
    vs->prompt_is_replace = WP_FALSE;
    vs->find_len = 0;
    vs->replace_len = 0;
    vs->last_find_len = 0;
    vs->find_match_case = WP_FALSE;
    vs->find_whole_word = WP_FALSE;
    vs->scope_start = vs->cursor;
    vs->pending_match = vs->cursor;
}

static wp_selection sel_of(wp_pos a, wp_pos b)
{
    wp_selection s;
    s.anchor = a;
    s.caret = b;
    return s;
}

/* The one piece of bookkeeping every motion command below shares:
   Shift held extends the selection (starting one fresh, anchored at
   the pre-motion cursor, if none was already active); Shift not held
   collapses/clears any active selection first, matching the familiar
   "moving without Shift drops the selection" behavior most modern
   editors share. */
static void move_to(wp_msword_state *vs, wp_pos target, wp_bool extend)
{
    if (extend) {
        if (!vs->selecting) {
            vs->anchor = vs->cursor;
            vs->selecting = WP_TRUE;
        }
    } else {
        vs->selecting = WP_FALSE;
    }
    vs->cursor = target;
}

/* Deletes the active selection, if any, collapsing the cursor to its
   start and clearing selecting. Returns WP_TRUE iff there was one to
   delete -- callers use this to decide whether to ALSO perform their
   own single-char/word delete (there wasn't one) or skip it entirely
   (there was, and it's already handled). */
static wp_bool delete_selection_if_any(wp_msword_state *vs)
{
    wp_pos out;

    if (!vs->selecting) return WP_FALSE;
    wp_edit_delete_selection(vs->doc, vs->journal, sel_of(vs->anchor, vs->cursor), &out);
    vs->cursor = out;
    vs->selecting = WP_FALSE;
    return WP_TRUE;
}

/* Mirrors wordstar.c's own delete_char_backward, which itself mirrors
   vimode.c's insert_backspace -- same proven-correct paragraph-start
   special case, reproduced rather than re-derived. */
static void delete_char_backward(wp_msword_state *vs)
{
    /* At a section's very start: the section break goes first. */
    if (wp_edit_backspace_section(vs->doc, vs->journal, &vs->cursor)) return;
    if (vs->cursor.run == 0 && vs->cursor.offset == 0 && vs->cursor.paragraph > 0) {
        wp_pos out;
        wp_edit_merge_paragraph(vs->doc, vs->journal, vs->cursor.section, vs->cursor.paragraph - 1, &out);
        vs->cursor = out;
    } else {
        wp_pos prev = wp_pos_prev(vs->doc, vs->cursor);
        if (wp_pos_compare(prev, vs->cursor) != 0) {
            wp_pos out;
            wp_edit_delete_selection(vs->doc, vs->journal, sel_of(prev, vs->cursor), &out);
            vs->cursor = out;
        }
    }
}

static void delete_chars_forward(wp_msword_state *vs, u32 n)
{
    wp_pos target = vs->cursor;
    wp_pos out;
    u32 i;

    for (i = 0; i < n; i++) target = wp_pos_next(vs->doc, target);
    if (wp_pos_compare(target, vs->cursor) == 0) return;

    wp_edit_delete_selection(vs->doc, vs->journal, sel_of(vs->cursor, target), &out);
    vs->cursor = out;
}

/* Real Word's own Ctrl-Delete/Ctrl-Backspace stop at a word's own
   boundary -- vim's word_forward/word_backward (NOT word_end), unlike
   Emacs's own kill-word (see engine/src/emacs.c's own comment on that
   distinction): classic Word's word-delete already eats trailing
   whitespace the way vim's own 'w'/'b' motions do, verified against
   real Word behavior, not assumed identical to Emacs's. */
static void delete_word_forward(wp_msword_state *vs)
{
    wp_pos target = wp_pos_word_forward(vs->doc, vs->cursor, WP_FALSE);
    wp_pos out;

    if (wp_pos_compare(target, vs->cursor) == 0) return;
    wp_edit_delete_selection(vs->doc, vs->journal, sel_of(vs->cursor, target), &out);
    vs->cursor = out;
}

static void delete_word_backward(wp_msword_state *vs)
{
    wp_pos target = wp_pos_word_backward(vs->doc, vs->cursor, WP_FALSE);
    wp_pos out;

    if (wp_pos_compare(target, vs->cursor) == 0) return;
    wp_edit_delete_selection(vs->doc, vs->journal, sel_of(target, vs->cursor), &out);
    vs->cursor = out;
}

static void insert_char(wp_msword_state *vs, u32 codepoint)
{
    u8 utf8_buf[4];
    u32 n = utf8_encode(codepoint, utf8_buf);

    if (n > 0) {
        wp_pos out;
        wp_edit_type_text(vs->doc, vs->journal, vs->cursor, utf8_buf, n, &out);
        vs->cursor = out;
    }
}

/* ------------------------------------------------------------------ */
/* Find / Replace (Ctrl+F, Ctrl+H, Shift+F4) -- M11                     */
/* ------------------------------------------------------------------ */

/* bounded scopes the search to never cross back past vs->scope_start --
   Replace's own confirm loop needs this (see ws_find_next_in_scope's
   own comment in wordstar.c for the "never re-cover ground already
   passed" reasoning); plain Find (Ctrl+F/Shift+F4, always called with
   bounded=WP_FALSE) instead gets wp_document_find_text's own natural
   single-wrap-and-stop behavior, the same shape vi's own `/` uses. */
static wp_bool ms_find(wp_msword_state *vs, wp_pos from_pos, const u8 *needle, u32 needle_len,
                        wp_bool bounded, wp_pos *out)
{
    wp_pos found;

    if (wp_document_find_text(vs->doc, from_pos, needle, needle_len,
                               WP_TRUE, (wp_bool)!vs->find_match_case,
                               vs->find_whole_word, &found) != WP_OK) {
        return WP_FALSE;
    }
    if (bounded && wp_pos_compare(found, vs->scope_start) < 0) return WP_FALSE;
    *out = found;
    return WP_TRUE;
}

/* 'a' (real "Replace All"): replaces first_match and every remaining
   match in scope silently, as ONE undo group. Forward-only (see
   msword.h's own file comment on why this scheme has no G-equivalent),
   so continuation is always "after the inserted text" -- still guards
   against an infinite loop when the replacement text itself contains
   the search pattern, same reasoning every other scheme's own
   replace-all helper documents. */
static void ms_replace_all_remaining(wp_msword_state *vs, wp_pos first_match)
{
    wp_pos match = first_match;

    wp_undo_group_begin(vs->journal);
    for (;;) {
        wp_selection sel = wp_document_match_selection(vs->doc, match, vs->find_len);
        wp_pos before_insert, out, next;

        wp_edit_delete_selection(vs->doc, vs->journal, sel, &before_insert);
        wp_edit_paste_text(vs->doc, vs->journal, before_insert, vs->replace_buf,
                            vs->replace_len, &out);
        vs->cursor = out;

        if (!ms_find(vs, out, vs->find_buf, vs->find_len, WP_TRUE, &next)) break;
        match = next;
    }
    wp_undo_group_end(vs->journal);
}

/* Both Find/Replace fields submitted: jumps to the first match and
   pauses in REPLACE_CONFIRM, standing in for real Word's own persistent
   dialog showing the first hit highlighted and ready for Replace/
   Replace All/Find Next/Close (see msword.h's own file comment). */
static wp_msword_action_kind ms_begin_replace(wp_msword_state *vs)
{
    wp_pos found;

    vs->scope_start = vs->cursor;
    if (!ms_find(vs, vs->scope_start, vs->find_buf, vs->find_len, WP_TRUE, &found)) {
        vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        return WP_MSACTION_BEEP;
    }

    vs->cursor = found;
    vs->pending_match = found;
    vs->prompt_stage = (u8)WP_MS_PROMPT_REPLACE_CONFIRM;
    return WP_MSACTION_NONE;
}

/* FIND_TEXT and REPLACE_TEXT fields -- Enter-terminated (real Word's
   own dialog convention), Backspace/Escape handled the same way every
   other scheme's own text-collection prompt does. Always starts empty
   on entry (see msword.h's own file comment on why, and how Shift+F4
   covers repeat instead). */
static wp_msword_action_kind feed_prompt_text(wp_msword_state *vs, wp_key_event key,
                                               wp_bool is_find_stage)
{
    u8  *buf = is_find_stage ? vs->find_buf : vs->replace_buf;
    u32 *len = is_find_stage ? &vs->find_len : &vs->replace_len;

    if (key.special == (u16)WP_KEY_ESCAPE) {
        vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        return WP_MSACTION_NONE;
    }
    if (key.special == (u16)WP_KEY_BACKSPACE) {
        if (*len > 0) (*len)--;
        else vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        return WP_MSACTION_NONE;
    }
    if (key.special == (u16)WP_KEY_TAB && is_find_stage) {
        /* Neither, match case, whole word, both, and round again. */
        if (!vs->find_match_case) {
            vs->find_match_case = WP_TRUE;
        } else {
            vs->find_match_case = WP_FALSE;
            vs->find_whole_word = (wp_bool)!vs->find_whole_word;
        }
        return WP_MSACTION_NONE;
    }
    if (key.special == (u16)WP_KEY_ENTER) {
        if (is_find_stage) {
            wp_pos found;

            if (*len == 0) {
                vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
                return WP_MSACTION_BEEP;
            }
            memcpy(vs->last_find, vs->find_buf, vs->find_len);
            vs->last_find_len = vs->find_len;

            if (vs->prompt_is_replace) {
                vs->prompt_stage = (u8)WP_MS_PROMPT_REPLACE_TEXT;
                return WP_MSACTION_NONE;
            }

            vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
            if (!ms_find(vs, vs->cursor, vs->find_buf, vs->find_len, WP_FALSE, &found)) {
                return WP_MSACTION_BEEP;
            }
            vs->cursor = found;
            return WP_MSACTION_NONE;
        }
        vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        return ms_begin_replace(vs);
    }
    if (key.special == (u16)WP_KEY_NONE && key.codepoint >= 0x20 && key.codepoint < 0x7F) {
        if (*len < WP_MSWORD_PROMPT_MAX - 1) buf[(*len)++] = (u8)key.codepoint;
    }
    return WP_MSACTION_NONE;
}

/* 'r' replace+advance (real "Replace"), 'n' skip+advance (real "Find
   Next"), 'a' replace all remaining silently (real "Replace All"),
   Escape closes (real "Close"). */
static wp_msword_action_kind feed_replace_confirm(wp_msword_state *vs, wp_key_event key)
{
    wp_pos continue_from, next;

    if (key.special == (u16)WP_KEY_ESCAPE) {
        vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        return WP_MSACTION_NONE;
    }
    if (key.special != (u16)WP_KEY_NONE) return WP_MSACTION_NONE;

    if (key.codepoint == 'r' || key.codepoint == 'R') {
        wp_selection sel = wp_document_match_selection(vs->doc, vs->pending_match, vs->find_len);
        wp_pos before_insert, out;

        wp_edit_delete_selection(vs->doc, vs->journal, sel, &before_insert);
        wp_edit_paste_text(vs->doc, vs->journal, before_insert, vs->replace_buf,
                            vs->replace_len, &out);
        vs->cursor = out;
        continue_from = out;
    } else if (key.codepoint == 'n' || key.codepoint == 'N') {
        continue_from = vs->pending_match;
    } else if (key.codepoint == 'a' || key.codepoint == 'A') {
        vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        ms_replace_all_remaining(vs, vs->pending_match);
        return WP_MSACTION_NONE;
    } else {
        return WP_MSACTION_NONE; /* unrecognized: stay paused */
    }

    vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
    if (!ms_find(vs, continue_from, vs->find_buf, vs->find_len, WP_TRUE, &next)) {
        return WP_MSACTION_NONE;
    }
    vs->cursor = next;
    vs->pending_match = next;
    vs->prompt_stage = (u8)WP_MS_PROMPT_REPLACE_CONFIRM;
    return WP_MSACTION_NONE;
}

static wp_msword_action_kind feed_prompt(wp_msword_state *vs, wp_key_event key)
{
    switch ((wp_msword_prompt_stage)vs->prompt_stage) {
    case WP_MS_PROMPT_FIND_TEXT:
        return feed_prompt_text(vs, key, WP_TRUE);
    case WP_MS_PROMPT_REPLACE_TEXT:
        return feed_prompt_text(vs, key, WP_FALSE);
    case WP_MS_PROMPT_REPLACE_CONFIRM:
        return feed_replace_confirm(vs, key);
    default:
        vs->prompt_stage = (u8)WP_MS_PROMPT_NONE;
        return WP_MSACTION_NONE;
    }
}

/* ------------------------------------------------------------------ */
/* Atari Works' keyboard-only edits (AtariWorks User's Manual 3-4, 3-26) */
/* ------------------------------------------------------------------ */

/* ^T: "Place your insertion point after the transposed characters ...
   Press Control-T. The letters will switch places." Both must be in the
   caret's paragraph; the pair takes the first one's style. */
static wp_msword_action_kind transpose_chars(wp_msword_state *vs)
{
    wp_pos p1 = wp_pos_prev(vs->doc, vs->cursor);
    wp_pos p0 = wp_pos_prev(vs->doc, p1);
    u8 text[8], swapped[8];
    u32 len = 0, c0, n0, c1, n1;
    wp_pos out;

    if (wp_pos_compare(p0, p1) == 0 || wp_pos_compare(p1, vs->cursor) == 0) return WP_MSACTION_BEEP;
    if (p0.paragraph != vs->cursor.paragraph || p0.section != vs->cursor.section) return WP_MSACTION_BEEP;
    if (wp_document_extract_text(vs->doc, sel_of(p0, vs->cursor), text, sizeof(text), &len) != WP_OK) {
        return WP_MSACTION_BEEP;
    }
    n0 = utf8_decode(text, len, &c0);
    if (n0 == 0 || n0 >= len) return WP_MSACTION_BEEP;
    n1 = utf8_decode(text + n0, len - n0, &c1);
    if (n1 == 0 || n0 + n1 != len) return WP_MSACTION_BEEP;
    memcpy(swapped, text + n0, n1);
    memcpy(swapped + n1, text, n0);

    wp_undo_group_begin(vs->journal);
    wp_edit_delete_selection(vs->doc, vs->journal, sel_of(p0, vs->cursor), &out);
    wp_edit_insert_text(vs->doc, vs->journal, out, swapped, len, &out);
    wp_undo_group_end(vs->journal);
    vs->cursor = out;
    vs->selecting = WP_FALSE;
    return WP_MSACTION_NONE;
}

static wp_bool para_is_blank(const wp_paragraph *para)
{
    u32 r;

    if (para->kind != 0 || para->trow != 0) return WP_TRUE;   /* a picture or a table: never merged */
    for (r = 0; r < para->run_count; r++) if (para->runs[r].text.length > 0) return WP_FALSE;
    return WP_TRUE;
}

/* The paragraph's first or last character, 0 when it has none. */
static u32 para_edge_char(const wp_document *doc, const wp_paragraph *para, wp_bool last)
{
    u32 r;

    for (r = 0; r < para->run_count; r++) {
        u32 i = last ? (u32)para->run_count - 1u - r : r;
        const wp_run *run = &para->runs[i];
        const u8 *bytes;
        u32 cp = 0, off;

        if (run->text.length == 0) continue;
        bytes = wp_strpool_get(&doc->strings, run->text);
        off = 0;
        if (last) {
            off = run->text.length - 1u;
            while (off > 0 && (bytes[off] & 0xC0) == 0x80) off--;
        }
        (void)utf8_decode(bytes + off, run->text.length - off, &cp);
        return cp;
    }
    return 0;
}

/* ^M: "select the paragraphs you want to merge into one. Now press
   Control-M. AtariWorks will remove all carriage returns from the
   selection. If it finds two consecutive carriage returns, it will start
   a new paragraph at that point" -- so an empty paragraph stays as the
   break. Where neither side has a space at the join, one goes in, or an
   imported text file's lines would run their last and first words
   together: RetroWP's reading, since the manual does not say. */
static wp_msword_action_kind merge_paragraphs(wp_msword_state *vs)
{
    wp_pos lo, hi, out;
    wp_section *sec;
    u32 p;

    if (!vs->selecting) return WP_MSACTION_BEEP;
    if (wp_pos_compare(vs->anchor, vs->cursor) <= 0) { lo = vs->anchor; hi = vs->cursor; }
    else { lo = vs->cursor; hi = vs->anchor; }
    if (lo.section != hi.section || lo.paragraph == hi.paragraph) return WP_MSACTION_BEEP;
    sec = wp_document_section_get(vs->doc, lo.section);
    if (sec == NULL) return WP_MSACTION_BEEP;

    wp_undo_group_begin(vs->journal);
    for (p = hi.paragraph; p-- > lo.paragraph; ) {
        wp_paragraph *a = &sec->paras[p], *b = &sec->paras[p + 1];
        u32 ca, cb;

        if (para_is_blank(a) || para_is_blank(b)) continue;
        ca = para_edge_char(vs->doc, a, WP_TRUE);
        cb = para_edge_char(vs->doc, b, WP_FALSE);
        if (wp_edit_merge_paragraph(vs->doc, vs->journal, lo.section, p, &out) != WP_OK) break;
        if (ca != ' ' && ca != '\t' && cb != ' ' && cb != '\t') {
            wp_edit_insert_text(vs->doc, vs->journal, out, (const u8 *)" ", 1, &out);
        }
    }
    wp_undo_group_end(vs->journal);
    vs->cursor = lo;
    vs->cursor.run = 0;
    vs->cursor.offset = 0;
    vs->cursor = wp_pos_clamp_to_document(vs->doc, vs->cursor);
    vs->selecting = WP_FALSE;
    return WP_MSACTION_NONE;
}

/* Shift+Control+U, L, C: over the selection, which stays selected. */
static wp_msword_action_kind change_case(wp_msword_state *vs, u8 mode)
{
    if (!vs->selecting || wp_pos_compare(vs->anchor, vs->cursor) == 0) return WP_MSACTION_BEEP;
    wp_edit_change_case(vs->doc, vs->journal, &vs->anchor, &vs->cursor, mode);
    return WP_MSACTION_NONE;
}

/* ------------------------------------------------------------------ */
/* The layouts' tables                                                  */
/* ------------------------------------------------------------------ */

static u32 lower_ascii(u32 cp)
{
    return (cp >= 'A' && cp <= 'Z') ? cp + ('a' - 'A') : cp;
}

static const wp_ml_binding *find_binding(const wp_ml_layout *layout, wp_key_event key)
{
    u32 i, cp = lower_ascii(key.codepoint);

    for (i = 0; i < layout->count; i++) {
        const wp_ml_binding *b = &layout->bindings[i];
        u8 mods = key.mods;

        if (b->special != key.special) continue;
        if (key.special == (u16)WP_KEY_NONE && b->codepoint != cp) continue;
        if (b->flags & (WP_ML_SHIFT_SELECTS | WP_ML_SHIFT_IGNORED)) mods &= (u8)~WP_MOD_SHIFT;
        if (mods != b->mods) continue;
        return b;
    }
    return NULL;
}

static wp_msword_action_kind run_op(wp_msword_state *vs, const wp_ml_binding *b, wp_bool extend)
{
    switch ((wp_ml_op)b->op) {
    case WP_MLOP_CHAR_PREV:  move_to(vs, wp_pos_prev(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_CHAR_NEXT:  move_to(vs, wp_pos_next(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_WORD_PREV:  move_to(vs, wp_pos_word_backward(vs->doc, vs->cursor, WP_FALSE), extend); break;
    case WP_MLOP_WORD_NEXT:  move_to(vs, wp_pos_word_forward(vs->doc, vs->cursor, WP_FALSE), extend); break;
    case WP_MLOP_PARA_UP:    move_to(vs, wp_pos_paragraph_up(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_PARA_DOWN:  move_to(vs, wp_pos_paragraph_down(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_LINE_START: move_to(vs, wp_pos_line_start(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_LINE_END:   move_to(vs, wp_pos_line_end(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_DOC_START:  move_to(vs, wp_pos_doc_start(vs->doc), extend); break;
    case WP_MLOP_DOC_END:    move_to(vs, wp_pos_doc_end(vs->doc), extend); break;
    case WP_MLOP_DEL_BACK:
        if (!delete_selection_if_any(vs)) delete_char_backward(vs);
        break;
    case WP_MLOP_DEL_FWD:
        if (!delete_selection_if_any(vs)) delete_chars_forward(vs, 1);
        break;
    case WP_MLOP_DEL_WORD_BACK:
        if (!delete_selection_if_any(vs)) delete_word_backward(vs);
        break;
    case WP_MLOP_DEL_WORD_FWD:
        if (!delete_selection_if_any(vs)) delete_word_forward(vs);
        break;
    case WP_MLOP_SELECT_ALL:
        vs->anchor = wp_pos_doc_start(vs->doc);
        vs->cursor = wp_pos_doc_end(vs->doc);
        vs->selecting = WP_TRUE;
        break;
    case WP_MLOP_UNDO:
        /* A real, full undo stack, unlike every other scheme's own
           narrower or absent undo (see msword.h's own file comment). */
        wp_edit_undo(vs->doc, vs->journal);
        vs->cursor = wp_pos_clamp_to_document(vs->doc, vs->cursor);
        vs->selecting = WP_FALSE; /* a structural doc change invalidates any active selection */
        break;
    case WP_MLOP_REDO:
        wp_edit_redo(vs->doc, vs->journal);
        vs->cursor = wp_pos_clamp_to_document(vs->doc, vs->cursor);
        vs->selecting = WP_FALSE;
        break;
    case WP_MLOP_FIND:
        vs->prompt_is_replace = WP_FALSE;
        vs->find_len = 0;
        vs->prompt_stage = (u8)WP_MS_PROMPT_FIND_TEXT;
        break;
    case WP_MLOP_REPLACE:
        vs->prompt_is_replace = WP_TRUE;
        vs->find_len = 0;
        vs->replace_len = 0;
        vs->prompt_stage = (u8)WP_MS_PROMPT_FIND_TEXT;
        break;
    case WP_MLOP_FIND_AGAIN: {   /* the last executed Find, verbatim */
        wp_pos found;
        if (vs->last_find_len == 0) return WP_MSACTION_BEEP;
        if (!ms_find(vs, vs->cursor, vs->last_find, vs->last_find_len, WP_FALSE, &found)) {
            return WP_MSACTION_BEEP;
        }
        vs->cursor = found;
        break;
    }
    case WP_MLOP_TRANSPOSE:    return transpose_chars(vs);
    case WP_MLOP_MERGE_PARAS:  return merge_paragraphs(vs);
    case WP_MLOP_CASE_UPPER:   return change_case(vs, (u8)WP_CASE_UPPER);
    case WP_MLOP_CASE_LOWER:   return change_case(vs, (u8)WP_CASE_LOWER);
    case WP_MLOP_CASE_CAPITAL: return change_case(vs, (u8)WP_CASE_CAPITAL);
    case WP_MLOP_SENT_PREV:   move_to(vs, wp_pos_sentence_backward(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_SENT_NEXT:   move_to(vs, wp_pos_sentence_forward(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_PARA_BACK:   move_to(vs, wp_pos_paragraph_back(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_VLINE_UP:    move_to(vs, wp_pos_vline_up(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_VLINE_DOWN:  move_to(vs, wp_pos_vline_down(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_VLINE_BACK:  move_to(vs, wp_pos_vline_back(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_VLINE_FWD:   move_to(vs, wp_pos_vline_forward(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_VLINE_START: move_to(vs, wp_pos_vline_start(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_VLINE_END:   move_to(vs, wp_pos_vline_end(vs->doc, vs->cursor), extend); break;
    case WP_MLOP_CLEAR:
        if (!delete_selection_if_any(vs)) return WP_MSACTION_BEEP;
        break;
    case WP_MLOP_BEEP:
        return WP_MSACTION_BEEP;
    case WP_MLOP_ACTION:
        return (wp_msword_action_kind)b->action;
    case WP_MLOP_NONE:
    default:
        break;
    }
    return WP_MSACTION_NONE;
}

#define SEL WP_ML_SHIFT_SELECTS
#define ANYSHIFT WP_ML_SHIFT_IGNORED
#define CTRL ((u8)WP_MOD_CTRL)
#define SHIFT ((u8)WP_MOD_SHIFT)
#define ACT(c, a) { WP_KEY_NONE, (c), CTRL, WP_MLOP_ACTION, (a), 0 }

/* Classic Word (M10 T10.5, M11): the bindings this scheme always had. */
static const wp_ml_binding ml_msword[] = {
    { WP_KEY_LEFT,  0, 0,    WP_MLOP_CHAR_PREV, 0, SEL },
    { WP_KEY_LEFT,  0, CTRL, WP_MLOP_WORD_PREV, 0, SEL },
    { WP_KEY_RIGHT, 0, 0,    WP_MLOP_CHAR_NEXT, 0, SEL },
    { WP_KEY_RIGHT, 0, CTRL, WP_MLOP_WORD_NEXT, 0, SEL },
    { WP_KEY_UP,    0, 0,    WP_MLOP_PARA_UP,   0, SEL },
    { WP_KEY_UP,    0, CTRL, WP_MLOP_PARA_UP,   0, SEL },
    { WP_KEY_DOWN,  0, 0,    WP_MLOP_PARA_DOWN, 0, SEL },
    { WP_KEY_DOWN,  0, CTRL, WP_MLOP_PARA_DOWN, 0, SEL },
    { WP_KEY_HOME,  0, 0,    WP_MLOP_LINE_START, 0, SEL },
    { WP_KEY_HOME,  0, CTRL, WP_MLOP_DOC_START, 0, SEL },
    { WP_KEY_END,   0, 0,    WP_MLOP_LINE_END,  0, SEL },
    { WP_KEY_END,   0, CTRL, WP_MLOP_DOC_END,   0, SEL },
    { WP_KEY_BACKSPACE, 0, 0,    WP_MLOP_DEL_BACK,      0, ANYSHIFT },
    { WP_KEY_BACKSPACE, 0, CTRL, WP_MLOP_DEL_WORD_BACK, 0, ANYSHIFT },
    { WP_KEY_DELETE,    0, 0,    WP_MLOP_DEL_FWD,       0, ANYSHIFT },
    { WP_KEY_DELETE,    0, CTRL, WP_MLOP_DEL_WORD_FWD,  0, ANYSHIFT },
    { WP_KEY_F4, 0, (u8)WP_MOD_SHIFT, WP_MLOP_FIND_AGAIN, 0, 0 },   /* Shift+F4: repeat the last Find */
    { WP_KEY_F4, 0, 0,                WP_MLOP_BEEP,       0, 0 },   /* plain F4: unbound here */
    ACT('b', WP_MSACTION_FORMAT_BOLD),
    ACT('i', WP_MSACTION_FORMAT_ITALIC),
    ACT('u', WP_MSACTION_FORMAT_UNDERLINE),
    ACT('s', WP_MSACTION_SAVE),
    ACT('n', WP_MSACTION_NEW),
    ACT('o', WP_MSACTION_OPEN),
    ACT('w', WP_MSACTION_CLOSE),
    ACT('q', WP_MSACTION_QUIT),
    ACT('c', WP_MSACTION_COPY),
    ACT('x', WP_MSACTION_CUT),
    ACT('v', WP_MSACTION_PASTE),
    ACT('p', WP_MSACTION_PRINT),
    { WP_KEY_NONE, 'f', CTRL, WP_MLOP_FIND,       0, 0 },
    { WP_KEY_NONE, 'h', CTRL, WP_MLOP_REPLACE,    0, 0 },
    { WP_KEY_NONE, 'a', CTRL, WP_MLOP_SELECT_ALL, 0, 0 },
    { WP_KEY_NONE, 'z', CTRL, WP_MLOP_UNDO,       0, 0 },
    { WP_KEY_NONE, 'y', CTRL, WP_MLOP_REDO,       0, 0 }
};

const wp_ml_layout wp_ml_layout_msword = {
    "WORD", ml_msword, (u32)(sizeof(ml_msword) / sizeof(ml_msword[0])), (u8)WP_MLOP_BEEP
};

/* Atari Works (AtariWorks User's Manual, Atari Corp. 1993; page numbers
   are its chapter-page). Shift+Control is a key of its own here, so
   these bindings match Shift exactly. */
#define SCTRL ((u8)(WP_MOD_CTRL | WP_MOD_SHIFT))
#define SACT(c, a) { WP_KEY_NONE, (c), SCTRL, WP_MLOP_ACTION, (a), 0 }
#define OP(c, m, o) { WP_KEY_NONE, (c), (m), (o), 0, 0 }

static const wp_ml_binding ml_atariworks[] = {
    /* The cursor keys. The manual says only "the cursor keys"; the rest is
       ST convention, labelled so in docs/keymaps-native.md: Shift+arrow
       selects (Shift+Up/Down are Page Up/Down on the ST, as in every GEM
       program), Control+Left/Right a word, Control+Up/Down a paragraph,
       Clr Home the document's start and Control+Clr Home its end (the
       spreadsheet's Clr Home goes to A1, 5-6). */
    { WP_KEY_LEFT,  0, 0,    WP_MLOP_CHAR_PREV, 0, SEL },
    { WP_KEY_LEFT,  0, CTRL, WP_MLOP_WORD_PREV, 0, SEL },
    { WP_KEY_RIGHT, 0, 0,    WP_MLOP_CHAR_NEXT, 0, SEL },
    { WP_KEY_RIGHT, 0, CTRL, WP_MLOP_WORD_NEXT, 0, SEL },
    { WP_KEY_UP,    0, 0,    WP_MLOP_PARA_UP,   0, SEL },
    { WP_KEY_UP,    0, CTRL, WP_MLOP_PARA_UP,   0, SEL },
    { WP_KEY_DOWN,  0, 0,    WP_MLOP_PARA_DOWN, 0, SEL },
    { WP_KEY_DOWN,  0, CTRL, WP_MLOP_PARA_DOWN, 0, SEL },
    { WP_KEY_HOME,  0, 0,    WP_MLOP_DOC_START, 0, SEL },
    { WP_KEY_HOME,  0, CTRL, WP_MLOP_DOC_END,   0, SEL },
    /* Backspace left (joining a paragraph to the one above), Delete right,
       either takes a selection (3-6, 3-7, 3-10). */
    { WP_KEY_BACKSPACE, 0, 0, WP_MLOP_DEL_BACK, 0, ANYSHIFT },
    { WP_KEY_DELETE,    0, 0, WP_MLOP_DEL_FWD,  0, ANYSHIFT },
    /* File (2-1 to 2-8). Close (^W) closes the document and
       shows the one open before it. Import is Open, which reads every
       format RetroWP knows. Atari Works has no Quit key; ^Q is the GEM
       convention. */
    ACT('n', WP_MSACTION_NEW),
    ACT('o', WP_MSACTION_OPEN),
    SACT('o', WP_MSACTION_OPEN),
    ACT('s', WP_MSACTION_SAVE),
    SACT('s', WP_MSACTION_SAVE_AS),
    ACT('w', WP_MSACTION_CLOSE),
    SACT('p', WP_MSACTION_PAGE_SETUP),
    ACT('p', WP_MSACTION_PRINT),
    ACT('q', WP_MSACTION_QUIT),
    /* Edit (3-4 to 3-8); Undo is the Undo key, which the shell routes. */
    ACT('x', WP_MSACTION_CUT),
    ACT('c', WP_MSACTION_COPY),
    ACT('v', WP_MSACTION_PASTE),
    OP('a', CTRL, WP_MLOP_SELECT_ALL),
    ACT('z', WP_MSACTION_SELECT_PICTURE),
    ACT('d', WP_MSACTION_DRAW_PATTERN),
    /* Search (3-9 to 3-28). */
    OP('f', CTRL, WP_MLOP_FIND),
    OP('r', CTRL, WP_MLOP_REPLACE),
    ACT('j', WP_MSACTION_SPELL),
    SACT('j', WP_MSACTION_THESAURUS),
    /* Style (3-12, 3-13): Fonts, Normal, Bold, Italic, Underline, Outline. */
    ACT('h', WP_MSACTION_FONT),
    ACT('l', WP_MSACTION_PLAIN),
    ACT('b', WP_MSACTION_FORMAT_BOLD),
    ACT('i', WP_MSACTION_FORMAT_ITALIC),
    ACT('u', WP_MSACTION_FORMAT_UNDERLINE),
    ACT('e', WP_MSACTION_FORMAT_OUTLINE),
    /* Keyboard only (3-4, 3-26). */
    OP('t', CTRL, WP_MLOP_TRANSPOSE),
    OP('m', CTRL, WP_MLOP_MERGE_PARAS),
    OP('c', SCTRL, WP_MLOP_CASE_CAPITAL),
    OP('u', SCTRL, WP_MLOP_CASE_UPPER),
    OP('l', SCTRL, WP_MLOP_CASE_LOWER),
    SACT('d', WP_MSACTION_INSERT_DATE),
    SACT('t', WP_MSACTION_INSERT_TIME),
    /* Search > Go to page (3-9). ^D, Atari Works' Draw Pattern, has no
       counterpart here and is left unbound. */
    ACT('g', WP_MSACTION_GOTO_PAGE),
    SACT('h', WP_MSACTION_HEADER_FOOTER),
    /* Format (3-24): ^K Copy Format, ^Y Paste Format -- named paragraph
       formats, which RetroWP's styles are (keymap.c maps them). */
    ACT('k', WP_MSACTION_COPY_FORMAT),
    ACT('y', WP_MSACTION_PASTE_FORMAT),
    /* RetroWP's own, which take ^G and ^D in the other layouts
       (actions.c). Here they go to Shift+Control keys Atari Works leaves
       free: Shift^G for Insert Image, and Shift^V (voice) for Dictate,
       since Shift^D is Atari Works' insert date. */
    SACT('g', WP_MSACTION_INSERT_IMAGE),
    SACT('v', WP_MSACTION_DICTATE),
    /* Font/Style/Size macros 1-20 (3-14): F1-F10, then Shift+F1-F10. */
    { WP_KEY_F1, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 0), 0 },
    { WP_KEY_F1, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 10), 0 },
    { WP_KEY_F2, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 1), 0 },
    { WP_KEY_F2, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 11), 0 },
    { WP_KEY_F3, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 2), 0 },
    { WP_KEY_F3, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 12), 0 },
    { WP_KEY_F4, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 3), 0 },
    { WP_KEY_F4, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 13), 0 },
    { WP_KEY_F5, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 4), 0 },
    { WP_KEY_F5, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 14), 0 },
    { WP_KEY_F6, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 5), 0 },
    { WP_KEY_F6, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 15), 0 },
    { WP_KEY_F7, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 6), 0 },
    { WP_KEY_F7, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 16), 0 },
    { WP_KEY_F8, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 7), 0 },
    { WP_KEY_F8, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 17), 0 },
    { WP_KEY_F9, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 8), 0 },
    { WP_KEY_F9, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 18), 0 },
    { WP_KEY_F10, 0, 0,     WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 9), 0 },
    { WP_KEY_F10, 0, SHIFT, WP_MLOP_ACTION, (u8)(WP_MSACTION_MACRO_FIRST + 19), 0 }
};

const wp_ml_layout wp_ml_layout_atariworks = {
    "ATARI WORKS", ml_atariworks, (u32)(sizeof(ml_atariworks) / sizeof(ml_atariworks[0])), (u8)WP_MLOP_BEEP
};

/* Final Writer (SoftWood; Release 4's manual is the baseline, App. A for
   the cursor keys, its menus' screenshots for the Right-Amiga keys --
   docs/keymaps-native.md). Alt+letter is the Amiga's dead key for
   accents (App. E), so nothing here binds it. */
#define ALT   ((u8)WP_MOD_ALT)
#define CALT  ((u8)(WP_MOD_CTRL | WP_MOD_ALT))
#define CMD   ((u8)WP_MOD_CMD)
#define RA(c, a)     { WP_KEY_NONE, (c), CMD, WP_MLOP_ACTION, (a), 0 }
#define RAOP(c, o)   { WP_KEY_NONE, (c), CMD, (o), 0, 0 }

static const wp_ml_binding ml_finalwriter[] = {
    /* App. A, the same table in R1 and R4. Shift with any of them selects,
       or deselects what is already selected. */
    { WP_KEY_LEFT,  0, 0,    WP_MLOP_CHAR_PREV,   0, SEL },
    { WP_KEY_LEFT,  0, CTRL, WP_MLOP_WORD_PREV,   0, SEL },
    { WP_KEY_LEFT,  0, ALT,  WP_MLOP_SENT_PREV,   0, SEL },
    { WP_KEY_LEFT,  0, CALT, WP_MLOP_VLINE_START, 0, SEL },
    { WP_KEY_RIGHT, 0, 0,    WP_MLOP_CHAR_NEXT,   0, SEL },
    { WP_KEY_RIGHT, 0, CTRL, WP_MLOP_WORD_NEXT,   0, SEL },
    { WP_KEY_RIGHT, 0, ALT,  WP_MLOP_SENT_NEXT,   0, SEL },
    { WP_KEY_RIGHT, 0, CALT, WP_MLOP_VLINE_END,   0, SEL },
    { WP_KEY_UP,    0, 0,    WP_MLOP_VLINE_UP,    0, SEL },
    { WP_KEY_UP,    0, CTRL, WP_MLOP_VLINE_BACK,  0, SEL },
    { WP_KEY_UP,    0, ALT,  WP_MLOP_PARA_BACK,   0, SEL },
    { WP_KEY_UP,    0, CALT, WP_MLOP_DOC_START,   0, SEL },
    { WP_KEY_DOWN,  0, 0,    WP_MLOP_VLINE_DOWN,  0, SEL },
    { WP_KEY_DOWN,  0, CTRL, WP_MLOP_VLINE_FWD,   0, SEL },
    { WP_KEY_DOWN,  0, ALT,  WP_MLOP_PARA_DOWN,   0, SEL },
    { WP_KEY_DOWN,  0, CALT, WP_MLOP_DOC_END,     0, SEL },
    /* Backspace deletes left or the selection (5-6, 5-7). Del is never
       documented as deleting forward; the Amiga's convention is that it
       does, labelled so. */
    { WP_KEY_BACKSPACE, 0, 0, WP_MLOP_DEL_BACK, 0, ANYSHIFT },
    { WP_KEY_DELETE,    0, 0, WP_MLOP_DEL_FWD,  0, ANYSHIFT },
    /* Project: New, Open, Save, Save As, Print, Quit. */
    RA('n', WP_MSACTION_NEW),
    RA('o', WP_MSACTION_OPEN),
    RA('s', WP_MSACTION_SAVE),
    RA('w', WP_MSACTION_SAVE_AS),
    RA('p', WP_MSACTION_PRINT),
    RA('q', WP_MSACTION_QUIT),
    /* Edit: Undo, Cut, Copy, Paste, Clear, Select All. (0 and 1, Copy
       and Paste Ruler, have no RetroWP counterpart.) */
    RA('z', WP_MSACTION_UNDO),
    RA('x', WP_MSACTION_CUT),
    RA('c', WP_MSACTION_COPY),
    RA('v', WP_MSACTION_PASTE),
    RAOP('d', WP_MLOP_CLEAR),
    RAOP('a', WP_MLOP_SELECT_ALL),
    /* Layout: Type (the font, size and style requester), Paragraph,
       Page Break. */
    RA('t', WP_MSACTION_FONT),
    RA('.', WP_MSACTION_PARAGRAPH),
    RA('l', WP_MSACTION_PAGE_BREAK),
    /* Graphics: Import. */
    RA('2', WP_MSACTION_INSERT_IMAGE),
    /* Tools: Find, Replace, Speller, Thesaurus. */
    RAOP('f', WP_MLOP_FIND),
    RAOP('r', WP_MLOP_REPLACE),
    RA('[', WP_MSACTION_SPELL),
    RA(']', WP_MSACTION_THESAURUS),
    /* R4 has no keys for styles (they are buttons on its strip); a
       modern Amiga user expects these, so they are convention, labelled
       so. R4 leaves B, I and U free. */
    RA('b', WP_MSACTION_FORMAT_BOLD),
    RA('i', WP_MSACTION_FORMAT_ITALIC),
    RA('u', WP_MSACTION_FORMAT_UNDERLINE)
};

const wp_ml_layout wp_ml_layout_finalwriter = {
    "FINAL WRITER", ml_finalwriter, (u32)(sizeof(ml_finalwriter) / sizeof(ml_finalwriter[0])), (u8)WP_MLOP_BEEP
};

u8 wp_ml_menu_letter(const wp_ml_layout *layout, u8 op, u8 action, wp_bool *any)
{
    u32 i;
    u8 letter = 0;

    *any = WP_FALSE;
    if (layout == NULL) return 0;
    for (i = 0; i < layout->count; i++) {
        const wp_ml_binding *b = &layout->bindings[i];

        if (b->special != (u16)WP_KEY_NONE || b->mods != (u8)WP_MOD_CMD) continue;
        *any = WP_TRUE;
        if (letter == 0 && b->op == op && (op != (u8)WP_MLOP_ACTION || b->action == action)) {
            letter = (u8)((b->codepoint >= 'a' && b->codepoint <= 'z') ? b->codepoint - ('a' - 'A') : b->codepoint);
        }
    }
    return letter;
}

/* Typing: a character with no modifier, or one Alt made (the Amiga's
   Alt gives Latin-1 letters and accents, App. E). */
static wp_bool types_char(wp_key_event key)
{
    if (key.special != (u16)WP_KEY_NONE || key.codepoint < 0x20) return WP_FALSE;
    return (wp_bool)(key.mods == 0 || (key.mods == (u8)WP_MOD_ALT && key.codepoint >= 0xA0));
}

wp_bool wp_msword_will_insert(const wp_msword_state *vs, wp_key_event key)
{
    return (wp_bool)(vs->prompt_stage == (u8)WP_MS_PROMPT_NONE && types_char(key) &&
                     find_binding(vs->layout, key) == NULL);
}

wp_msword_action_kind wp_msword_feed_key(wp_msword_state *vs, wp_key_event key)
{
    wp_bool extend;
    wp_bool ctrl = (wp_bool)((key.mods & (u8)WP_MOD_CTRL) != 0);
    const wp_ml_binding *b;

    if (vs->prompt_stage != (u8)WP_MS_PROMPT_NONE) return feed_prompt(vs, key);

    if (key.special == (u16)WP_KEY_ENTER) {
        wp_pos out;
        delete_selection_if_any(vs);
        wp_edit_split_paragraph(vs->doc, vs->journal, vs->cursor, &out);
        vs->cursor = out;
        return WP_MSACTION_NONE;
    }
    b = find_binding(vs->layout, key);
    if (b != NULL) {
        extend = (wp_bool)((b->flags & WP_ML_SHIFT_SELECTS) && (key.mods & (u8)WP_MOD_SHIFT));
        return run_op(vs, b, extend);
    }

    if (key.special != (u16)WP_KEY_NONE) return WP_MSACTION_NONE; /* an unhandled special key: harmless no-op */

    if (key.mods & (u8)WP_MOD_CMD) return WP_MSACTION_BEEP;   /* a menu key with no menu item */
    if (ctrl) return vs->layout->unbound_ctrl == (u8)WP_MLOP_BEEP ? WP_MSACTION_BEEP : WP_MSACTION_NONE;

    if (types_char(key)) {
        delete_selection_if_any(vs); /* typing over a selection replaces it */
        insert_char(vs, key.codepoint);
        return WP_MSACTION_NONE;
    }

    return WP_MSACTION_NONE;
}

void wp_msword_get_status_text(const wp_msword_state *vs, char *out, u32 out_cap)
{
    const char *label;
    const u8 *buf = NULL;
    u32 buf_len = 0;
    u32 len = 0;

    if (out_cap == 0) return;

    switch ((wp_msword_prompt_stage)vs->prompt_stage) {
    case WP_MS_PROMPT_FIND_TEXT:
        label = vs->find_match_case
                ? (vs->find_whole_word ? "Find (Tab: match case, whole word):"
                                       : "Find (Tab: match case):")
                : (vs->find_whole_word ? "Find (Tab: whole word):"
                                       : "Find (Tab: options):");
        buf = vs->find_buf; buf_len = vs->find_len; break;
    case WP_MS_PROMPT_REPLACE_TEXT:
        label = "Replace with:"; buf = vs->replace_buf; buf_len = vs->replace_len; break;
    case WP_MS_PROMPT_REPLACE_CONFIRM:
        label = "Replace (r/a/n)?"; break;
    case WP_MS_PROMPT_NONE:
    default:
        label = vs->layout->label; break;
    }

    while (label[len] != '\0' && len < out_cap - 1) { out[len] = label[len]; len++; }
    if (buf != NULL) {
        u32 i;
        if (len < out_cap - 1) out[len++] = ' ';
        for (i = 0; i < buf_len && len < out_cap - 1; i++) out[len++] = (char)buf[i];
    }
    out[len] = '\0';
}
