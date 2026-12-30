/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_EDITING_H
#define WP_EDITING_H

#include "types.h"
#include "docmodel.h"

/* Cursor movement, insert/delete, and undo/redo. Full design rationale
   (style inheritance, single-run delete scope, why undo doesn't need to
   restore the exact original run layout, the wp_op field-reuse scheme)
   is in docs/editing.md -- read it before changing this file. */


/* ------------------------------------------------------------------ */
/* Cursor / position navigation (T2.1)                                 */
/* ------------------------------------------------------------------ */

wp_pos wp_pos_doc_start(const wp_document *doc);
wp_pos wp_pos_doc_end(const wp_document *doc);

/* Returns pos unchanged if it still names a valid (section, paragraph)
   pair in doc, or wp_pos_doc_end(doc)/wp_pos_doc_start(doc) otherwise
   (doc_end if pos.section is itself out of range or pos.paragraph is
   out of range within a still-valid section; doc_start only if doc has
   no sections at all). Does NOT validate run/offset within an otherwise
   valid paragraph -- same scope vimode.c's own pre-M10 clamp_cursor
   always had, promoted here verbatim (not tightened) once a second
   scheme (Emacs, M10 Phase 3) needed the exact same "is the cursor
   still inside the document after an edit that may have shrunk it
   (e.g. undo)" check. */
wp_pos wp_pos_clamp_to_document(const wp_document *doc, wp_pos pos);

/* Steps pos forward/backward by exactly one codepoint, crossing run,
   paragraph, and section boundaries as needed. Clamps at the start/end
   of the document -- repeated calls at a boundary keep returning the
   same position, never go out of range. Precondition: pos is a valid
   position in doc (as produced by these functions or wp_pos_doc_start/
   end); behavior is only defined for valid input. */
wp_pos wp_pos_next(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_prev(const wp_document *doc, wp_pos pos);

/* Pure (section, paragraph, run, offset) lexicographic comparison -- a
   wp_pos's fields already form a total order by construction, no
   document lookup needed. <0 if a precedes b, 0 if equal, >0 if a
   follows b. Foundational for wp_selection: normalizing an (anchor,
   caret) pair into an ordered (start, end) range needs this. */
int wp_pos_compare(wp_pos a, wp_pos b);

/* Extracts the UTF-8 text of the tree range between sel.anchor and
   sel.caret (order-independent) into out (out_cap bytes), concatenating
   across run boundaries and joining paragraph boundaries with exactly
   one '\n' -- the same separator convention format_txt_export already
   uses, so a yanked range round-trips through a later insert correctly.
   Same two-call sizing convention as format_txt_export: *out_len is
   always set to the exact required size; WP_RANGE and nothing written
   if out_cap is too small. Read-only. Single-section only this pass
   (matches wp_document_split/merge_paragraph_raw's own scope) --
   WP_RANGE if anchor and caret are in different sections. */
wp_status wp_document_extract_text(const wp_document *doc, wp_selection sel,
                                    u8 *out, u32 out_cap, u32 *out_len);


/* ------------------------------------------------------------------ */
/* Word/line/paragraph motions (M8.5) -- one step per call, same        */
/* single-step-and-let-the-caller-loop convention as wp_pos_next/prev.  */
/* Operate on LOGICAL PARAGRAPHS, not visually-wrapped screen lines --  */
/* see docs/vimode.md for why. Vi-specific semantics (which motions are */
/* inclusive/exclusive/linewise, the dw-doesn't-eat-the-newline rule)   */
/* live in the vi-mode layer, not here -- these stay honest, mechanical */
/* "one motion" primitives. Clamp at document start/end like wp_pos_    */
/* next/prev; never go out of range.                                    */
/* ------------------------------------------------------------------ */

typedef enum {
    WP_WORDCLASS_BLANK = 0, WP_WORDCLASS_WORD = 1, WP_WORDCLASS_PUNCT = 2,
    WP_WORDCLASS_KANJI = 3, WP_WORDCLASS_HIRAGANA = 4, WP_WORDCLASS_KATAKANA = 5
} wp_wordclass;

/* ASCII alnum + underscore = WORD, whitespace = BLANK, everything else
   (punctuation) = PUNCT. Codepoints >= 128 are classified WORD (treated
   as ordinary text characters) -- a deliberate simplification, not a
   claim of correct locale-aware word-breaking; see docs/vimode.md --
   except Japanese, which has no spaces between words (M27 T27.2): a run
   of Kanji (with 々), of hiragana, or of katakana (with ー) is a word,
   the ideographic space U+3000 is BLANK, and its punctuation (。、「」)
   PUNCT; the fullwidth letters and digits, and Hangul, are WORD. The
   motions break wherever the class changes, so each script's run is a
   word of its own. */
wp_wordclass wp_wordclass_of(u32 codepoint);

/* vim's w/b/e (big=WP_FALSE, three-way WORD/PUNCT/BLANK classes) or
   W/B/E (big=WP_TRUE, PUNCT merges into WORD -- blank-delimited only).
   Landing position uses this engine's own insertion-point caret
   convention throughout (see docs/vimode.md's Fork C note), not vim's
   on-character caret -- wp_pos_word_end lands immediately AFTER a
   word's last character, not on it. */
wp_pos wp_pos_word_forward(const wp_document *doc, wp_pos pos, wp_bool big);
wp_pos wp_pos_word_backward(const wp_document *doc, wp_pos pos, wp_bool big);
wp_pos wp_pos_word_end(const wp_document *doc, wp_pos pos, wp_bool big);

wp_pos wp_pos_line_start(const wp_document *doc, wp_pos pos);          /* 0 */
wp_pos wp_pos_line_first_nonblank(const wp_document *doc, wp_pos pos); /* ^ */
wp_pos wp_pos_line_end(const wp_document *doc, wp_pos pos);            /* $ */

/* j/k, reinterpreted per the logical-paragraph decision above -- NOT
   column-preserving (real vim remembers a "desired column" across
   ragged paragraph lengths; deferred, see docs/vimode.md). Lands at the
   target paragraph's start; clamps at the first/last paragraph. */
wp_pos wp_pos_paragraph_down(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_paragraph_up(const wp_document *doc, wp_pos pos);

/* vim's { / }: jump to the next/previous EMPTY paragraph, or document
   start/end if none. Single-section scope like the rest of this pass --
   see docs/vimode.md. */
wp_pos wp_pos_para_block_forward(const wp_document *doc, wp_pos pos);  /* } */
wp_pos wp_pos_para_block_backward(const wp_document *doc, wp_pos pos); /* { */
/* Final Writer's motions (docs/keymaps-native.md). A sentence starts at
   a paragraph's start or after a terminator (. ! ? ... or the Greek
   question mark), any closing quotes or brackets, and a space.
   sentence_backward goes to the start of the current sentence, or of
   the one before when already there; paragraph_back likewise for
   paragraphs. */
wp_pos wp_pos_sentence_forward(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_sentence_backward(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_paragraph_back(const wp_document *doc, wp_pos pos);

/* By the line as laid out (vline.c), read from the paragraph's layout
   cache; a paragraph with no current layout is one line. vline_back
   goes to the current line's start, or the previous line's when already
   there; vline_forward to the next line's start. up/down keep the
   caret's x as near as the line above or below allows. */
wp_pos wp_pos_vline_start(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_vline_end(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_vline_back(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_vline_forward(const wp_document *doc, wp_pos pos);
wp_pos wp_pos_vline_up(wp_document *doc, wp_pos pos);
wp_pos wp_pos_vline_down(wp_document *doc, wp_pos pos);
/* gg/G need no new primitive here: wp_pos_doc_start/end above, plus
   direct wp_section_paragraph_get indexing (already public), cover
   both. */


/* ------------------------------------------------------------------ */
/* Find & Replace (M11) -- the shared primitive every keybinding        */
/* scheme's own Find/Replace is built on. Promoted from vi-mode's own   */
/* wp_vimode_search (vimode.h), which becomes a thin forward-only,      */
/* case-sensitive, whole-word-insensitive wrapper over this.            */
/* ------------------------------------------------------------------ */

/* Byte-literal substring search (no regex) starting strictly after
   `from` if forward is WP_TRUE, or strictly before `from` if WP_FALSE,
   wrapping around the document boundary exactly once. ignore_case folds
   ASCII letters only -- the same ASCII-only simplification this project
   already applies elsewhere (e.g. Atari's UTF-8-to-native conversion);
   non-ASCII bytes always compare literally. whole_word additionally
   requires a non-word byte (per wp_wordclass_of) or a paragraph boundary
   on both sides of the match. Each paragraph's text is matched via a
   bounded internal scratch buffer -- a single paragraph longer than that
   buffer has its tail unsearchable, the same documented MVP limitation
   wp_vimode_search always had. WP_ERR if not found. Pure query, no
   mutation. Matches never cross a paragraph boundary. */
wp_status wp_document_find_text(const wp_document *doc, wp_pos from,
                                 const u8 *needle, u32 needle_len,
                                 wp_bool forward, wp_bool ignore_case,
                                 wp_bool whole_word, wp_pos *out_pos);

/* Builds the wp_selection covering exactly needle_len bytes starting at
   start (a match position as returned by wp_document_find_text) -- the
   missing piece between "found a match" and "can now call
   wp_edit_delete_selection on it" that every scheme's Replace needs.
   Single-paragraph only, matching wp_document_find_text's own "matches
   never cross a paragraph boundary" guarantee. */
wp_selection wp_document_match_selection(const wp_document *doc, wp_pos start,
                                          u32 needle_len);


/* ------------------------------------------------------------------ */
/* Raw insert/delete (T2.2) -- structural only, no undo journal        */
/* ------------------------------------------------------------------ */

/* Inserts utf8[0..len) at pos (always a point, never a range). Always
   creates exactly one new run for the inserted text (see
   docs/editing.md -- no run-coalescing). Style is inherited per the
   documented rule. *out_pos, if non-NULL, is set to the position
   immediately after the inserted text. */
wp_status wp_document_insert_text_raw(wp_document *doc, wp_pos pos,
                                       const u8 *utf8, u32 len,
                                       wp_pos *out_pos);

/* Deletes the byte range [start_offset, end_offset) within the single
   run identified by (section, paragraph, run_index). Returns WP_RANGE if
   start_offset/end_offset are not a valid, non-empty sub-range of that
   run. Deleting a selection spanning multiple runs or paragraphs is out
   of scope for this milestone (see docs/editing.md) -- callers needing
   that must loop this per-run themselves; there is no cross-run atomic
   delete here. */
wp_status wp_document_delete_range_raw(wp_document *doc, u32 section,
                                        u32 paragraph, u16 run_index,
                                        u32 start_offset, u32 end_offset);

/* Splits the paragraph at pos into two paragraphs: every run at/after
   pos moves into a NEW paragraph inserted immediately after the
   original (same section, index pos.paragraph + 1); the original
   paragraph keeps every run/fragment strictly before pos. A pos landing
   strictly mid-run splits that run exactly like insert's mid-run case.
   The new paragraph's style is copied from the original (both share
   style after a split, matching Enter-key behavior in most editors).
   pos must be a valid position as produced by wp_pos_next/prev/
   wp_pos_doc_start/end or an insert's out_pos -- WP_RANGE otherwise (see
   docs/editing.md for the exact accepted shapes). *out_pos, if non-NULL,
   is set to (section, paragraph + 1, 0, 0) -- where a cursor lands after
   Enter. */
wp_status wp_document_split_paragraph_raw(wp_document *doc, wp_pos pos,
                                           wp_pos *out_pos);

/* Merges paragraph (section, paragraph + 1) INTO paragraph (section,
   paragraph): the second paragraph's runs are concatenated onto the
   first (never coalesced into fewer runs, matching insert's own
   never-coalesce rule), the second paragraph's slot is removed (its
   run array and layout cache freed), and every later paragraph in the
   section shifts down by one index. The surviving (first) paragraph's
   style wins. WP_RANGE if paragraph + 1 doesn't exist in that section
   -- single-section only, no cross-section merge (see docs/editing.md).
   *out_pos, if non-NULL, is set to the join point: the position
   immediately after the first paragraph's ORIGINAL last codepoint (or
   (paragraph, 0, 0) if the first paragraph was empty) -- the exact
   inverse of what wp_document_split_paragraph_raw needs to undo this
   merge. */
wp_status wp_document_merge_paragraph_raw(wp_document *doc, u32 section,
                                           u32 paragraph, wp_pos *out_pos);


/* ------------------------------------------------------------------ */
/* Undo/redo journal (T2.3)                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    wp_op *undo_top;  /* most recently applied op, NULL if none */
    wp_op *redo_top;  /* most recently undone op, NULL if none */
    /* Group bookkeeping. wp_undo_group_begin allocates BOTH markers, so
       a group that opens always closes: the END waits here, one per open
       group, and wp_undo_group_end cannot fail for want of memory. A
       begin that cannot get both marks no group at all (lost_from is
       its depth), and its edits undo one at a time instead. */
    wp_op *spare_ends;
    u16    group_depth;
    u16    lost_from;   /* 0, or the depth of the group that went unmarked */
} wp_undo_journal;

void wp_undo_journal_init(wp_undo_journal *journal);
/* Frees every node on both stacks. Does not touch doc. */
void wp_undo_journal_free(wp_undo_journal *journal);

wp_bool wp_undo_can_undo(const wp_undo_journal *journal);
wp_bool wp_undo_can_redo(const wp_undo_journal *journal);

/* Brackets a run of subsequent wp_edit_* calls so wp_edit_undo/redo
   treats the whole run as one user-facing step. Every call between a
   begin/end pair still pushes its own wp_op exactly as it would
   standalone (each remains individually well-formed) -- the pair just
   adds two marker nodes wp_edit_undo/redo walk through instead of
   stopping at. Nests correctly (a group_begin/end pair fully inside
   another one composes into a single outer step). Callers that want an
   OOM during the bracketed run to still produce a well-formed pair
   (rather than a dangling group_begin with no matching end) must call
   wp_undo_group_end even on an early-out failure path -- see
   wp_edit_delete_selection's implementation for the pattern. */
void wp_undo_group_begin(wp_undo_journal *journal);
void wp_undo_group_end(wp_undo_journal *journal);

/* Journaled edit operations: apply the same structural edit as the raw
   functions above, and additionally push an undo record. Any pending
   redo history is discarded (a new edit invalidates it). */
wp_status wp_edit_insert_text(wp_document *doc, wp_undo_journal *journal,
                               wp_pos pos, const u8 *utf8, u32 len,
                               wp_pos *out_pos);
/* A typed character (or a few): the same, except that where the text
   follows the run before it -- just typed into the pool, in the same
   format -- that run is made longer instead of a new run made per
   keystroke, and *out_pos names it. The keymaps type through this; an
   insert whose caller then restyles out_pos->run uses wp_edit_insert_text. */
wp_status wp_edit_type_text(wp_document *doc, wp_undo_journal *journal,
                             wp_pos pos, const u8 *utf8, u32 len,
                             wp_pos *out_pos);
/* If the last journaled edit was typed text that lengthened a run, that
   text is split off into a run of its own (undo and redo unchanged), and
   *cursor (may be NULL) moved to follow it -- for a caller about to give
   just the typed text another format. Nothing otherwise. */
wp_status wp_edit_detach_typed(wp_document *doc, wp_undo_journal *journal, wp_pos *cursor);
wp_status wp_edit_delete_range(wp_document *doc, wp_undo_journal *journal,
                                u32 section, u32 paragraph, u16 run_index,
                                u32 start_offset, u32 end_offset);
/* Section breaks, raw: split_section moves paragraphs [paragraph,
   para_count) of `section` into a new section inserted after it, which
   takes the old one's page setup and header and footer; paragraph must
   leave both sides at least one (1 <= paragraph < para_count), else
   WP_RANGE. merge_section is the inverse: section + 1's paragraphs are
   appended to `section` and section + 1 is removed (its page setup goes
   with it). Neither is journaled. */
wp_status wp_document_split_section_raw(wp_document *doc, u32 section, u32 paragraph);
wp_status wp_document_merge_section_raw(wp_document *doc, u32 section);

/* Insert Section Break at pos, journaled as one undo step: a pos inside
   a paragraph splits the paragraph first (as Enter does) and the new
   section starts with the second half; a pos at a paragraph's start
   starts the section with that paragraph. WP_RANGE at the very start of
   a section, which would leave an empty one behind. *out_pos, if
   non-NULL, is the start of the new section. */
wp_status wp_edit_split_section(wp_document *doc, wp_undo_journal *journal,
                                wp_pos pos, wp_pos *out_pos);

/* Section break removed, journaled: section + 1's paragraphs join
   `section`, the break and the absorbed section's page setup going (undo
   brings both back). *out_pos is where the absorbed section began. */
wp_status wp_edit_merge_section(wp_document *doc, wp_undo_journal *journal,
                                u32 section, wp_pos *out_pos);

/* Backspace at the very start of a section, for every keymap scheme:
   removes the section break before it (wp_edit_merge_section) and moves
   *cursor to where that section began. WP_FALSE, nothing done, anywhere
   else -- the scheme's own backspace applies. */
wp_bool wp_edit_backspace_section(wp_document *doc, wp_undo_journal *journal, wp_pos *cursor);

/* A section's page setup -- paper, margins, header, footer, columns --
   set from `setup` (its paragraphs ignored), journaled as one
   WP_OP_SET_SECTION, so Undo and Redo both take it. */
wp_status wp_edit_set_section(wp_document *doc, wp_undo_journal *journal,
                              u32 section, const wp_section *setup);

/* A paragraph's style set, journaled (WP_OP_SET_PSTYLE). */
wp_status wp_edit_set_pstyle(wp_document *doc, wp_undo_journal *journal,
                             u32 section, u32 paragraph, wp_pstyle style);

/* A paragraph's table fields (docs/document-model.md, "Tables"): its row
   shape and its cell and row ends. Journaled, one WP_OP_SET_TABLE. */
wp_status wp_edit_set_table(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, wp_trow trow, u8 tflags);

/* A paragraph's frame (docs/document-model.md, "Frames"): 0 takes it
   out of any frame. Journaled, one WP_OP_SET_FRAME. */
wp_status wp_edit_set_frame(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, wp_frame frame);

/* A picture's size on the page, twips: its pixels are untouched, so a
   picture made small and large again loses nothing. Journaled, one
   WP_OP_SET_IMAGE. WP_RANGE when the paragraph is not a picture or a
   side is not positive. */
wp_status wp_edit_set_image_size(wp_document *doc, wp_undo_journal *journal,
                                 u32 section, u32 paragraph, i32 w, i32 h);

/* A picture hidden from the screen or shown again (docmodel.h's
   `hidden`), and named when len is not 0. Journaled, one
   WP_OP_SET_IMAGE. */
wp_status wp_edit_set_image_hidden(wp_document *doc, wp_undo_journal *journal,
                                   u32 section, u32 paragraph, wp_bool hidden,
                                   const u8 *name, u32 len);

/* The picture at `paragraph` becomes the one `desc` describes: one the
   document already has is used again, else added. One WP_OP_SET_IMAGE. */
wp_status wp_edit_set_image(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, const wp_image_desc *desc);

/* A picture in a paragraph of its own at `paragraph` (0 .. the section's
   count), in `frame` (0: the text), those from there on moved down one:
   unlike wp_edit_insert_image, no paragraph is split. And one taken out,
   its neighbours left as they are; WP_RANGE for a section's only
   paragraph. One undo step each. */
wp_status wp_edit_add_image(wp_document *doc, wp_undo_journal *journal,
                            u32 section, u32 paragraph, const wp_image_desc *desc, wp_frame frame);
wp_status wp_edit_remove_image(wp_document *doc, wp_undo_journal *journal,
                               u32 section, u32 paragraph);

/* An empty paragraph put in at index `paragraph` with this style and
   these table fields, or the empty paragraph there taken out (refused if
   it has text: delete that first, journaled, or the section's last
   paragraph). Journaled; how table rows and columns come and go. */
wp_status wp_edit_insert_empty_paragraph(wp_document *doc, wp_undo_journal *journal,
                                         u32 section, u32 paragraph,
                                         wp_pstyle style, wp_trow trow, u8 tflags);
wp_status wp_edit_remove_empty_paragraph(wp_document *doc, wp_undo_journal *journal,
                                         u32 section, u32 paragraph);

wp_status wp_edit_split_paragraph(wp_document *doc, wp_undo_journal *journal,
                                   wp_pos pos, wp_pos *out_pos);
wp_status wp_edit_merge_paragraph(wp_document *doc, wp_undo_journal *journal,
                                   u32 section, u32 paragraph, wp_pos *out_pos);

/* M15: inserts a paragraph-level image at pos, registering desc in
   doc->images and splitting the current paragraph around it -- the
   result is [text before pos] [new image paragraph] [text at/after
   pos], built from wp_document_split_paragraph_raw plus one extra
   paragraph insert (see docs/document-model.md's Image section). desc
   is copied into the table; the caller retains no obligation to keep
   it alive afterward. pos must be a valid position, same acceptance
   rules as wp_edit_split_paragraph. Undoable through the same journal
   every other wp_edit_* call uses -- WP_OP_INSERT_IMAGE's own undo is
   self-contained (remove the image paragraph, re-merge), the same
   shape WP_OP_SPLIT_PARA's undo already has. */
wp_status wp_edit_insert_image(wp_document *doc, wp_undo_journal *journal,
                                wp_pos pos, const wp_image_desc *desc);

/* Deletes the tree range between sel.anchor and sel.caret (order-
   independent). Decomposes into a sequence of calls to
   wp_edit_delete_range (per touched run, including partial first/last
   runs) and wp_edit_merge_paragraph (per paragraph boundary crossed) --
   no new structural logic, no new wp_op encoding beyond the group
   markers below. The whole sequence is wrapped in one undo group (see
   wp_undo_group_begin/end) so it is exactly ONE user-facing undo step
   regardless of how many paragraphs/runs it touched. *out_pos, if
   non-NULL, is set to the normalized start position -- delete collapses
   the selection to its start, standard editor behavior. A no-op
   (WP_OK, *out_pos = anchor==caret) if the selection is already empty.
   Single-section only this pass, same scope as wp_document_extract_text. */
wp_status wp_edit_delete_selection(wp_document *doc, wp_undo_journal *journal,
                                    wp_selection sel, wp_pos *out_pos);

/* Inserts utf8[0..len) at pos, splitting a new paragraph at each
   embedded '\n' instead of inserting a literal '\n' byte into a run's
   text (which the document model never does -- paragraph breaks are
   structural, not embedded characters). This is the write-side
   counterpart to wp_document_extract_text's own '\n'-per-paragraph
   convention, so a range extracted by that function round-trips through
   this one correctly -- the shape every "yank and put elsewhere" or
   "copy/move a block" feature needs (M8.5's vi-mode put commands and
   M10's WordStar block copy/move both call this exact function; a
   future scheme's own paste/yank is expected to as well, rather than
   re-deriving this same splitting logic per scheme). Not wrapped in its
   own undo group (M10: verified this preserves vi-mode's own pre-
   existing, already-ungrouped multi-paragraph-put behavior exactly --
   see docs/vimode.md); a caller that wants the whole paste to undo as
   one step must bracket its own call with wp_undo_group_begin/end.
   *out_pos, if non-NULL, is always set to the position reached so far,
   even on an early WP_NOMEM exit from one of the underlying
   wp_edit_insert_text/wp_edit_split_paragraph calls. */
wp_status wp_edit_paste_text(wp_document *doc, wp_undo_journal *journal, wp_pos pos,
                              const u8 *utf8, u32 len, wp_pos *out_pos);

/* -- Character styling over a range ------------------------------------ */

/* What wp_edit_style_range applies to every run it touches.
 *
 * A DELTA, not a whole wp_char_style, because that is what a toggle
 * actually means: "turn bold on and leave everything else as each run
 * already has it". Styling a mixed selection bold must not flatten its
 * sizes, fonts and colours to one style, which is exactly what handing
 * the range a finished wp_char_style would do. */
typedef struct {
    u16 flags_set;    /* wp_style_flags bits to turn ON */
    u16 flags_clear;  /* bits to turn OFF -- applied after flags_set, so a
                          bit named in both ends up clear */
    i32 size_twips;   /* > 0 replaces the size; 0 leaves each run's own */
    u8  set_font;     /* non-zero: every run takes `font` (0 being the
                          default face, a value, not "leave it") */
    wp_font font;
    u8  set_xe;       /* non-zero: every run is marked with index entry
                          `xe` (docindex.h; 0 unmarks) */
    u16 xe;
    u8  set_cmt;      /* non-zero: every run carries margin note `cmt`
                          (annot.h; 0 removes it) */
    u16 cmt;
} wp_style_delta;

/* Applies `delta` to every run overlapping [start, end), splitting runs
   at both ends so that a partially covered run is styled exactly as far
   as the range reaches and no further. A character style belongs to a
   run, so "bold from here to there" is "make that stretch its own run
   first" -- which is why this lives in the engine rather than being
   something a shell could assemble out of the existing primitives.
   `start` and `end` may be given in either order; an empty range is
   WP_OK and does nothing. An image paragraph has no runs and is skipped.
   The caret and any selection a caller is holding are by byte position,
   and byte positions do not move here: no text is inserted or removed.

   Journaled: one WP_OP_SET_CSTYLE per run touched, bracketed by a group
   so undo and redo treat the whole range as one user-facing step.

   The SPLITS are deliberately not journaled. Undo restores every style
   but leaves the run boundaries where the styling put them, which is
   the content-equivalent-not-layout-identical contract undo already
   holds to everywhere else (docs/editing.md): a run boundary between two
   runs of the same style is invisible in the text, in the layout and in
   every exporter. */
wp_status wp_edit_style_range(wp_document *doc, wp_undo_journal *journal,
                               wp_pos start, wp_pos end,
                               const wp_style_delta *delta);

/* Changes the case of the text between *a and *b (either order), as
   one undoable step: WP_CASE_UPPER, WP_CASE_LOWER, or WP_CASE_CAPITAL
   (each word's first letter upper, the rest lower) -- Atari Works'
   Shift+Control+U, L and C. ASCII, Latin-1 and Greek letters; the
   runs keep their styles. The text's bytes do not move but the runs
   are cut differently, so *a and *b are rewritten to name the same
   places afterwards. Single-section, as wp_edit_delete_selection. */
enum { WP_CASE_UPPER = 1, WP_CASE_LOWER = 2, WP_CASE_CAPITAL = 3 };
wp_status wp_edit_change_case(wp_document *doc, wp_undo_journal *journal,
                              wp_pos *a, wp_pos *b, u8 mode);

/* WP_TRUE when EVERY run overlapping [start, end) already has all of
   `flags` set -- the question a toggle asks before deciding whether
   Ctrl+B should turn bold on or off, and the reason it is "every" is
   that a half-bold selection should go fully bold first, not unbold.
   An empty range, or one covering no runs at all, answers WP_FALSE. */
wp_bool wp_document_range_has_flags(const wp_document *doc,
                                     wp_pos start, wp_pos end, u16 flags);

/* Undoes/redoes the most recent entry on the respective stack. WP_ERR if
   that stack is empty. A group (a run of ops bracketed by
   wp_undo_group_begin/end -- wp_edit_delete_selection and
   wp_edit_style_range both produce one) undoes/redoes as a single call: every op inside it is
   applied, in the correct order, before this function returns. Nested
   groups compose correctly (depth-counted, not "stop at the first
   marker") -- needed because a future Insert-mode session grouping a
   leading wp_edit_delete_selection inside its own outer group is exactly
   this shape. See docs/editing.md's "Undo Grouping" section. */
wp_status wp_edit_undo(wp_document *doc, wp_undo_journal *journal);
wp_status wp_edit_redo(wp_document *doc, wp_undo_journal *journal);

#endif /* WP_EDITING_H */
