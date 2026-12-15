/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_ANNOT_H
#define WP_ANNOT_H

#include "types.h"
#include "docmodel.h"
#include "editing.h"
#include "layout.h"

/* Margin notes (M30 T30.8; Atari Works' marginalia, Word's comments).
   A note is a character format: the text it is about carries
   wp_char_style.cmt, an entry in doc->cmts holding what the note says.
   So Undo, copy and the journal need nothing of their own, and the
   note goes where its words go. A note's extent is the unbroken stretch
   of runs carrying its id; paragraphs with no runs are passed over.
   Typed text never takes a note (edit.c's unreference). Page view puts
   a mark in the left margin beside the line a note starts on; RTF keeps
   notes as Word's \annotation, with \atrfstart/\atrfend round the text.
   See docs/document-model.md, "Margin notes". */

/* The note at `pos`: the character after it, or where that has none,
   the one before it (a caret just past a noted word). Its id, 0 none;
   *start and *end (either may be NULL) the whole note's extent. */
u16 wp_annot_at(wp_document *doc, wp_pos pos, wp_pos *start, wp_pos *end);

/* [start, end) given note text `text` (UTF-8, len bytes): a new note
   over it, replacing any note there. len 0 takes notes off it. Journaled
   as one style change, so one Undo; *id_out (may be NULL) the new id. */
wp_status wp_annot_set(wp_document *doc, wp_undo_journal *journal, wp_pos start, wp_pos end,
                       const u8 *text, u32 len, u16 *id_out);

/* The start of the first note after the one at `from` (or after `from`
   itself when it is in none), wrapping round to the first. WP_FALSE
   when the document has no notes. */
wp_bool wp_annot_next(wp_document *doc, wp_pos from, wp_pos *start);

/* How many notes the document has. */
u32 wp_annot_count(wp_document *doc);

/* Does a note start on this line of paragraph (si, pi)? Page view's
   margin mark. */
wp_bool wp_annot_line_has_start(wp_document *doc, u32 si, u32 pi, const wp_line *line);

/* A note's text cut into lines of at most `width` characters, at
   spaces where it can (a word longer than a line is cut): line k is
   bytes [starts[k], starts[k] + lens[k]), its spaces at the cut left
   out. Fills at most `max` lines and returns how many the whole text
   needs, so more than `max` means it did not fit. */
u32 wp_annot_wrap(const u8 *text, u32 len, u32 width, u32 *starts, u32 *lens, u32 max);

#endif /* WP_ANNOT_H */
