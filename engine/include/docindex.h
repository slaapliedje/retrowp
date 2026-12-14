/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_DOCINDEX_H
#define WP_DOCINDEX_H

#include "types.h"
#include "docmodel.h"
#include "editing.h"

/* An index made from marked entries (M30 T30.7) -- what Atari Works'
   users typed by hand into a second file.

   A mark is a character format: text whose wp_char_style.xe names an
   entry in doc->xes (a main heading and an optional sub-entry, RTF
   \xe "main:sub"). The text stays where it is and gives the entry its
   page; the entry is what the index prints, so several marks can share
   one entry and an entry's wording need not be the marked text's.

   The index is ordinary paragraphs in the styles Index Heading (a
   letter), Index 1 ("main, 3, 7-9") and Index 2 (a sub-entry under its
   main), sorted with case ignored, pages merged into ranges. Its first
   unbroken run in the document is the one wp_index_refresh rewrites,
   and wp_index_columns gives it a section of its own in two columns.
   Page numbers come from the layouts' pages, as the contents' do (toc.h):
   lay out, refresh, and repeat until nothing changes. See
   docs/document-model.md, "Index". */

/* 1 for Index 1, 2 for Index 2, 3 for Index Heading; else 0. */
u32 wp_index_level(const wp_document *doc, const wp_paragraph *para);

/* How many marked places the document has outside its index. */
u32 wp_index_mark_count(wp_document *doc);

/* Where the index is: its first unbroken run of Index paragraphs.
   WP_FALSE if it has none. */
wp_bool wp_index_find(wp_document *doc, u32 *si_out, u32 *pi_out, u32 *count_out);

/* Marks the text from start to end (either order) with the entry `main`
   (and `sub`, length 0 for none), journaled as one step. WP_RANGE for an
   empty range or an empty main. */
wp_status wp_index_mark(wp_document *doc, wp_undo_journal *journal, wp_pos start, wp_pos end,
                        const u8 *main, u32 main_len, const u8 *sub, u32 sub_len);

/* Builds the index at paragraph `at_pi` of section `at_si` when there is
   none, or rewrites the one there is in place. Journaled; bracket it for
   one Undo. *count_out is the number of entries listed (0: no marks,
   nothing done), *changed_out whether any paragraph changed. Either may
   be NULL. */
wp_status wp_index_refresh(wp_document *doc, wp_undo_journal *journal,
                           u32 at_si, u32 at_pi, u32 *count_out, wp_bool *changed_out);

/* Puts the index in a section of its own set in two columns, with
   section breaks before and after it where the text goes on; nothing if
   it already has one. Journaled. */
wp_status wp_index_columns(wp_document *doc, wp_undo_journal *journal);

#endif /* WP_DOCINDEX_H */
