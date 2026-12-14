/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_TOC_H
#define WP_TOC_H

#include "types.h"
#include "docmodel.h"
#include "editing.h"

/* A table of contents (M30 T30.6), made from the paragraphs in the
   styles Heading 1, Heading 2 and Heading 3: one paragraph per heading,
   "its text<TAB>its page", in the styles Contents 1-3 -- indented by
   level, with a right tab at the column's end that has a dot leader.

   The contents are ordinary paragraphs in those styles, so they save,
   print and convert like any text; what makes them the contents is
   only their style. The first run of them in the document is the one
   wp_toc_refresh rewrites. Page numbers are read from the layouts'
   marked pages (wp_document_mark_pages): lay the document out as pages
   first, and again after a refresh, since the contents themselves move
   the pages after them. See docs/document-model.md, "Contents". */

#define WP_TOC_LEVELS 3u

/* The heading level (1-3) of a paragraph in Heading 1-3, else 0. */
u32 wp_toc_heading_level(const wp_document *doc, const wp_paragraph *para);

/* The contents level (1-3) of a paragraph in Contents 1-3, else 0. */
u32 wp_toc_entry_level(const wp_document *doc, const wp_paragraph *para);

/* How many headings the contents would list: Heading 1-3 paragraphs in
   the text's own flow (not footnotes, frames or tables). */
u32 wp_toc_heading_count(wp_document *doc);

/* Where the document's contents are: the section, first paragraph and
   number of paragraphs of its first unbroken run of Contents 1-3
   paragraphs. WP_FALSE if it has none. */
wp_bool wp_toc_find(wp_document *doc, u32 *si_out, u32 *pi_out, u32 *count_out);

/* Builds the contents at paragraph `at_pi` of section `at_si` when the
   document has none, or rewrites the ones it has where they are. Every
   change is journaled; bracket the call with wp_undo_group_begin/end for
   one Undo step. *count_out is the number of headings (0: none, and
   nothing done); *changed_out whether any paragraph changed -- a
   caller that lays the document out again and calls this until it says
   WP_FALSE gets page numbers that stay true. Either may be NULL. */
wp_status wp_toc_refresh(wp_document *doc, wp_undo_journal *journal,
                         u32 at_si, u32 at_pi, u32 *count_out, wp_bool *changed_out);

#endif /* WP_TOC_H */
