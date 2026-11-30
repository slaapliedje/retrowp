/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_SELUNIT_H
#define WP_SELUNIT_H

#include "types.h"
#include "docmodel.h"
#include "editing.h"

/* Selecting by the mouse in units larger than a character: the word a
   double-click lands on, the line or paragraph a modified double-click
   does, and a drag after one of them, which grows by whole units. Which
   click means which unit is the shell's, from its platform's word
   processor (docs/keymaps-native.md): Atari Works double-clicks a word,
   Shift+double-clicks a line, Control+double-clicks a paragraph (3-5, 3-6);
   Final Writer double-clicks a word with its space, triple-clicks a
   sentence and quadruple-clicks a paragraph (R4 5-6).

   No platform calls: the shells hit-test to a wp_pos and hand it here. */

typedef enum {
    WP_SELUNIT_CHAR = 0,
    WP_SELUNIT_WORD,    /* a run of letters, of spaces, or of punctuation */
    WP_SELUNIT_LINE,    /* the display line, from the paragraph's layout */
    WP_SELUNIT_PARA,
    WP_SELUNIT_WORD_SPACE,  /* a word and the spaces after it (Final Writer) */
    WP_SELUNIT_SENTENCE     /* a sentence and the spaces after it (editing.h's rule) */
} wp_selunit;

/* The unit around pos, as an ordered (anchor = start, caret = end) pair.
   WP_SELUNIT_CHAR gives the empty pair at pos. A LINE in a paragraph with
   no layout yet is its paragraph. */
wp_selection wp_selunit_at(const wp_document *doc, wp_pos pos, wp_selunit unit);

/* A drag that began on `first` (a unit, from wp_selunit_at) and is now on
   `now` (the unit under the pointer): both, and everything between, with
   the anchor at the end of `first` away from the pointer, so the caret
   follows the drag. */
wp_selection wp_selunit_extend(wp_selection first, wp_selection now);

#endif
