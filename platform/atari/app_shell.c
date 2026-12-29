/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <gem.h>
#include "gemcompat.h"
#ifndef GEM4XE_APP_GEM_H
#include <mint/cookie.h>   /* Getcookie: which GDOS prints (atari_gdos_takes_raster_copy) */
#include <mint/osbind.h>   /* Dgetdrv, Dgetpath, Drvmap: where RetroWP lives */
#endif
#include <string.h>
#include "types.h"
#include "platform.h"
#include "docmodel.h"
#include "format_txt.h"
#include "format_rtf.h"
#include "format_ws.h"
#include "layout.h"
#include "devout.h"
#include "editing.h"
#include "app_shell.h"
#include "app_shell_internal.h"
#include "metrics_atari_internal.h"
#include "mem_atari.h"
#include "spell.h"
#include "grammar.h"
#include "tools.h"
#include "offload.h"
#include "endian.h"
#include "keyevent.h"

/* gem4xe's gem.h spells the slider-size modes WF_VSLSIZ and WF_HSLSIZ
   where gemlib has WF_VSLSIZE and WF_HSLSIZE; the numbers (16, 15) are
   the same AES modes on both. */
#ifndef WF_VSLSIZE
#define WF_VSLSIZE WF_VSLSIZ
#endif
#ifndef WF_HSLSIZE
#define WF_HSLSIZE WF_HSLSIZ
#endif
#include "vimode.h"
#include "keymap.h"
#include "config.h"
#include "app_ctx.h"
#include "picdrag.h"
#include "actions.h"
#include "appname.h"
#include "cisummary.h"
#include "pageview.h"
#include "pageprint.h"
#include "drawpaint.h"
#include "drawing.h"
#include "paraborder.h"
#include "rulerbar.h"
#include "selspan.h"
#include "utf8.h"
#include "selunit.h"
#include "screenline.h"
#include "menucheck.h"
#include "statusline.h"
#include "chatlog.h"
#include "recovery.h"
#include "autosave.h"
#include "settings.h"
#include "help_doc.h"
#include "help_view.h"
#include "help_retrowp.h"

/* Hand-built menu bar OBJECT tree. There is no resource editor or .rsc
   file anywhere in this project's toolchain (no ResourceMaster/
   Human68k-style tool, no packaged .rsc -- see docs/atari-platform.md),
   so a static hand-built OBJECT[] is the practical choice; .rsc loading
   (rsrc_load) remains the better tool for anything with real dialog
   layout (multi-field forms), which this project doesn't need yet.

   ob_next/ob_head/ob_tail are OBJECT-ARRAY INDICES, not pointers.
   Convention (verified against a running AES under Hatari):
     - ob_head/ob_tail on a parent bound its child sibling chain
       (first/last child index).
     - ob_next on a non-last sibling is the next sibling's index.
     - ob_next on the LAST sibling in a chain wraps back to its OWN
       PARENT's index (there is no -1 terminator inside a chain).
     - Only the true root (no parent) uses ob_next = -1.
   menu_bar() does NOT compute ob_x/ob_y/ob_width/ob_height from the
   string content -- those must be set by hand, in character-cell units
   relative to the parent (screen-relative only for the root).

   4-LEVEL shape, grounded in the Atari Compendium's documented menu-bar
   contract (see app_shell_internal.h's block comment for the full
   derivation and the two reverted flatter attempts this replaces):

     ROOT (G_IBOX)
      |-- BAR (G_BOX) -- ROOT's ob_head
      |    `-- ACTIVE (G_BOX) -- BAR's only child
      |         `-- Desk/File/Edit/Tools/Format G_TITLEs, in on-screen order
      `-- DROPDOWNS (G_IBOX) -- ROOT's ob_tail
           |-- Desk's dropdown G_BOX (8 children -- see below) -- DROPDOWNS's ob_head
           |-- File's dropdown G_BOX (Open/Save/Quit)
           |-- Edit's dropdown G_BOX (Cut/Copy/Paste)
           |-- Tools's dropdown G_BOX (Spell/Thesaurus/Grammar/Chat)
           `-- Format's dropdown G_BOX (Bold/.../Align Right) -- DROPDOWNS's ob_tail

   Each dropdown G_BOX's ob_x matches its own title's ob_x (screen-relative,
   since DROPDOWNS itself starts at x=0) so it falls directly underneath.
   menu_bar(MENU_INSTALL)'s internal ob_draw(tree, 1, MAX_DEPTH) walks only
   BAR's subtree (BAR->ACTIVE->titles) -- DROPDOWNS is a sibling of BAR
   under ROOT, so it is never install-time-painted by that call, which is
   what fixes both the "only one title renders" bug (all titles are now
   descendants of index 1) and the old dropdown "glyph noise" bug (dropdowns
   are no longer descendants of index 1 at all). OF_HIDETREE used to be
   kept on every dropdown box anyway, "defensively -- cheap, and not proven
   unnecessary". It was neither cheap nor defensive: it is what stopped the
   menus working at all. The AES does NOT clear OF_HIDETREE when it drops a
   menu down -- objc_draw skips a hidden subtree unconditionally, so a
   pre-hidden box can never paint. Confirmed empirically under Hatari: with
   the flag set, hovering File/Edit/Tools/Format highlighted the title and
   dropped nothing; clearing it made all four render correctly, with no
   return of the install-time "glyph noise" the flag was there to guard
   against -- because the 4-level shape above already makes that
   structurally impossible (ob_draw(tree, 1, ...) cannot reach DROPDOWNS).
   The Desk menu was the one exception that DID work with the flag set,
   which is what made this so easy to miss: the AES rebuilds the Desk box
   itself at MENU_INSTALL time (menu_fixup) and resets its flags.

   Desk's dropdown box is deliberately real (the old flat trees shipped
   with none at all): exactly 8 children per the Compendium -- an
   app-defined "About RetroWP..." item (opens the help viewer's About
   node), a disabled separator, and 6 AES-reserved dummy slots the AES
   overwrites at MENU_INSTALL time to list running accessories/apps. */
/* ob_spec on a container G_BOX/G_IBOX is NOT a string pointer -- it is a
   packed color/border word. Atari Compendium, "The Object-Specific Field"
   (p.6.18): G_BOX and G_IBOX both hold "a WORD containing color
   information" in the low 16 bits, with "a signed BYTE representing the
   border thickness of the box" in bits 23-16. The color word's own layout
   (same page, OBJC_COLORWORD) is:

     bits 15-12 borderc | 11-8 textc | 7 opaque | 6-4 pattern | 3-0 fillc

   and the color indices (p.6.19) put WHITE at 0, BLACK at 1.

   These were left at the array literal's {0} until now: wp_menu_tree_init
   only ever patched ob_spec.free_string on the G_TITLE/G_STRING objects,
   so every container kept ob_spec == 0. Decoded through the layout above
   that is border thickness 0 (no frame at all), bit 7 clear (TRANSPARENT,
   so the interior is never filled), and white-on-white. A dropdown box
   drawn that way paints no background and no frame -- its item strings
   land directly on top of whatever the window was already showing, and
   nothing erases the document underneath. That is the real cause of the
   "menus do nothing but corrupt the screen" report: the AES was dropping
   each menu down correctly the whole time, into an invisible box. */
#define WP_MENU_BOX_OBSPEC  0x00FF1180L /* thickness -1, black border, black
                                            text, opaque, solid white fill */
#define WP_MENU_BAR_OBSPEC  0x00000180L /* thickness 0 (the bar has no frame
                                            of its own), black text, opaque,
                                            solid white fill */

WP_AES_NEAR OBJECT wp_menu_tree[WP_MENU_OBJ_COUNT] = {
    /* next,                    head,                   tail,                   type,     flags,       state,       spec, x,  y, w,  h */
    { -1, WP_MENU_OBJ_BAR, WP_MENU_OBJ_DROPDOWNS, G_IBOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 40, 1 },
    { WP_MENU_OBJ_DROPDOWNS, WP_MENU_OBJ_ACTIVE, WP_MENU_OBJ_ACTIVE, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 40, 1 },
    { WP_MENU_OBJ_BAR, WP_MENU_OBJ_DESK_TITLE, WP_MENU_OBJ_HELP_TITLE, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 40, 1 },
    { WP_MENU_OBJ_FILE_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 6, 1 },
    { WP_MENU_OBJ_EDIT_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 6, 0, 6, 1 },
    { WP_MENU_OBJ_VIEW_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 12, 0, 6, 1 },
    { WP_MENU_OBJ_TOOLS_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 18, 0, 6, 1 },
    { WP_MENU_OBJ_FORMAT_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 24, 0, 7, 1 },
    { WP_MENU_OBJ_STYLE_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 31, 0, 8, 1 },
    { WP_MENU_OBJ_HELP_TITLE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 31, 0, 7, 1 },
    { WP_MENU_OBJ_ACTIVE, -1, -1, G_TITLE, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 38, 0, 6, 1 },
    { WP_MENU_OBJ_ROOT, WP_MENU_OBJ_DESK_BOX, WP_MENU_OBJ_HELP_BOX, G_IBOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 40, 8 },
    { WP_MENU_OBJ_FILE_BOX, WP_MENU_OBJ_DESK_ABOUT, WP_MENU_OBJ_DESK_DUMMY6, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 20, 8 },
    { WP_MENU_OBJ_DESK_SEP, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 20, 1 },
    { WP_MENU_OBJ_DESK_DUMMY1, -1, -1, G_STRING, OF_NONE, OS_DISABLED, OB_SPEC_ZERO, 0, 1, 20, 1 },
    { WP_MENU_OBJ_DESK_DUMMY2, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 20, 1 },
    { WP_MENU_OBJ_DESK_DUMMY3, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 3, 20, 1 },
    { WP_MENU_OBJ_DESK_DUMMY4, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 4, 20, 1 },
    { WP_MENU_OBJ_DESK_DUMMY5, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 5, 20, 1 },
    { WP_MENU_OBJ_DESK_DUMMY6, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 6, 20, 1 },
    { WP_MENU_OBJ_DESK_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 7, 20, 1 },
    { WP_MENU_OBJ_EDIT_BOX, WP_MENU_OBJ_FILE_NEW, WP_MENU_OBJ_FILE_QUIT, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 6, 0, 18, 12 },
    { WP_MENU_OBJ_FILE_OPEN_FROM_PI, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 18, 1 },
    { WP_MENU_OBJ_FILE_SAVE_AS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 5, 18, 1 },
    { WP_MENU_OBJ_FILE_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 11, 18, 1 },
    { WP_MENU_OBJ_VIEW_BOX, WP_MENU_OBJ_EDIT_UNDO, WP_MENU_OBJ_EDIT_DRAWPATTERN, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 12, 0, 18, 11 },
    { WP_MENU_OBJ_EDIT_COPY, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 18, 1 },
    { WP_MENU_OBJ_EDIT_PASTE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 18, 1 },
    { WP_MENU_OBJ_EDIT_NEXTNOTE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 3, 18, 1 },
    { WP_MENU_OBJ_FORMAT_BOX, WP_MENU_OBJ_TOOLS_SPELLCHECK, WP_MENU_OBJ_TOOLS_TRANSLATE, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 18, 0, 18, 13 },
    { WP_MENU_OBJ_TOOLS_THESAURUS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 18, 1 },
    { WP_MENU_OBJ_TOOLS_GRAMMARCHECK, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 18, 1 },
    { WP_MENU_OBJ_TOOLS_CHAT, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 18, 1 },
    { WP_MENU_OBJ_TOOLS_INSERTFIELD, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 3, 18, 1 },
    { WP_MENU_OBJ_STYLE_BOX, WP_MENU_OBJ_FORMAT_ALIGN_LEFT, WP_MENU_OBJ_FORMAT_HEADERFOOTER, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 25, 0, 18, 12 },
    { WP_MENU_OBJ_FORMAT_ITALIC, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 18, 1 },
    { WP_MENU_OBJ_FORMAT_UNDERLINE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 18, 1 },
    { WP_MENU_OBJ_FORMAT_OUTLINE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 3, 18, 1 },
    { WP_MENU_OBJ_FORMAT_SIZE_DOWN, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 7, 18, 1 },
    { WP_MENU_OBJ_FORMAT_TYPEMACROS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 8, 18, 1 },
    { WP_MENU_OBJ_FORMAT_ALIGN_CENTER, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 18, 1 },
    { WP_MENU_OBJ_FORMAT_ALIGN_RIGHT, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 18, 1 },
    { WP_MENU_OBJ_FORMAT_STYLE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 18, 1 },
    /* Help's dropdown box and items. The TITLE is NOT here -- it sits up
       with the other titles at array index 8, and it has to: see
       WP_MENU_OBJ_HELP_TITLE's own comment for the index arithmetic the
       AES does. Box x=33 repeats its title's x so it falls directly
       underneath, the same rule every other box follows. OF_LASTOB lives
       on the final array entry and nowhere else -- it moved off Align
       Right when these were added. */
    { WP_MENU_OBJ_DROPDOWNS, WP_MENU_OBJ_HELP_CONTENTS, WP_MENU_OBJ_HELP_FORMAT, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 33, 0, 15, 3 },
    { WP_MENU_OBJ_HELP_KEYS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 15, 1 },
    { WP_MENU_OBJ_HELP_FORMAT, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 15, 1 },
    { WP_MENU_OBJ_HELP_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 15, 1 },
    /* File > New, appended (see WP_MENU_OBJ_FILE_NEW). It is the FIRST
       child of the File box, so its ob_next is Open, not the box -- only
       the LAST sibling in a chain wraps back to its parent. OF_LASTOB
       lives here now, on the final array entry, and nowhere else. */
    { WP_MENU_OBJ_FILE_OPEN, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 18, 1 },
    /* Edit > Undo, appended for the same reason File > New above was:
       array position is nothing to the AES, and renumbering is what has
       broken this tree twice. First child of the Edit box, so its
       ob_next is Cut. OF_LASTOB lives here now. */
    { WP_MENU_OBJ_EDIT_CUT, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 18, 1 },
    /* File > Save As, appended for the same reason as New above: the
       AES walks ob_next, not array order. Third in the File chain, so
       its ob_next was Quit (y 3; the box went to twelve columns for the
       longer label) and is Save to Pi's now (y 4). */
    { WP_MENU_OBJ_FILE_SAVE_TO_PI, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 6, 18, 1 },
    /* File > Print..., appended the same way: after Save As in the File
       chain, so its ob_next is Quit (y 4; Quit to y 5, the box to six
       rows). OF_LASTOB lives here now, on the final array entry, and
       nowhere else. */
    { WP_MENU_OBJ_FILE_MERGE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 8, 18, 1 },
    /* File > Mail Merge... (M18), appended: after Print in the File
       chain, so its ob_next is Quit (y 5; Quit to y 6, the box to seven
       rows and sixteen columns for the label). */
    { WP_MENU_OBJ_FILE_SETTINGS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 9, 18, 1 },
    /* Tools > Insert Field... (M18), appended: last in the Tools chain,
       so its ob_next is the box (the box to five rows, eighteen
       columns). OF_LASTOB lives here now, on the final array entry. */
    { WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 4, 18, 1 },
    /* Format > Style... and Format > Define Style... (M19), appended:
       after Align Right in the Format chain (y 8 and 9; the box to ten
       rows, eighteen columns). OF_LASTOB lives on the last. */
    { WP_MENU_OBJ_FORMAT_DEFINESTYLE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 3, 18, 1 },
    { WP_MENU_OBJ_FORMAT_COLUMNS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 4, 18, 1 },
    /* Tools > Insert Footnote (M19), appended: last in the Tools chain,
       after Insert Field (y 5; the box to six rows). OF_LASTOB here. */
    { WP_MENU_OBJ_TOOLS_ENVELOPE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 5, 18, 1 },
    /* View (M19): its box between Edit's and Tools' in the dropdowns'
       chain, as its title is between theirs; OF_LASTOB on Grid. */
    { WP_MENU_OBJ_TOOLS_BOX, WP_MENU_OBJ_VIEW_PAGE, WP_MENU_OBJ_VIEW_GRID, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 12, 0, 12, 3 },
    { WP_MENU_OBJ_VIEW_ZOOM, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 12, 1 },
    { WP_MENU_OBJ_VIEW_GRID, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 1, 12, 1 },
    { WP_MENU_OBJ_VIEW_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 12, 1 },
    /* Format > Columns... (M19), appended: after Define Style (y 10; the
       box to eleven rows). Type Macros... (M30) follows it now. */
    { WP_MENU_OBJ_FORMAT_STYLESHEET, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 5, 18, 1 },
    /* Tools > Envelope... (M19), appended: after Insert Footnote (y 6;
       the box to seven rows). OF_LASTOB here. */
    { WP_MENU_OBJ_TOOLS_KEYBOARD, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 6, 18, 1 },
    /* File > Settings... (M21 T21.4), appended: after Mail Merge in the
       File chain, last before Quit (y 8). */
    { WP_MENU_OBJ_FILE_QUIT, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 10, 18, 1 },
    /* File > Save to Pi and Open from Pi... (M21 T21.6), appended to the
       array but each beside the command it extends in the File chain:
       Open, Open from Pi..., Save, Save As..., Save to Pi, then Print,
       Mail Merge, Settings and Quit (y 0-9; the box ten rows and eighteen
       columns for "Open from Pi..."). OF_LASTOB on the last. */
    { WP_MENU_OBJ_FILE_PRINT, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 7, 18, 1 },
    { WP_MENU_OBJ_FILE_CLOSE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 2, 18, 1 },
    /* Tools > Keyboard (M24 T24.5 as Greek Keyboard), appended: after Envelope
       (y 7; the box to eight rows). */
    { WP_MENU_OBJ_TOOLS_CONTENTS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 7, 18, 1 },
    /* Format > Type Macros... (M30 T30.1), appended: after Columns (y 11). */
    { WP_MENU_OBJ_STYLE_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 9, 18, 1 },
    /* Format > Style Sheet... (M30 T30.2), appended: after Type Macros
       (y 13 since Outline). */
    { WP_MENU_OBJ_FORMAT_TITLEPAGE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 6, 18, 1 },
    /* Format > Outline (M30 T30.3), appended to the array but linked in
       after Underline (y 3; the rows below it down one, the box to
       fourteen rows). */
    { WP_MENU_OBJ_STYLE_SUPER, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 4, 18, 1 },
    /* Format > Title Page (M30 T30.4), appended: after Style Sheet (y 14;
       the box to fifteen rows). */
    { WP_MENU_OBJ_FORMAT_TABMARKS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 7, 18, 1 },
    /* Format > Tab Marks... (M30 T30.5), appended: after Title Page, last
       in the Format chain (y 15; the box to sixteen rows). */
    { WP_MENU_OBJ_FORMAT_SPACING, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 8, 18, 1 },
    /* Tools > Contents (M30 T30.6), appended: after Keyboard (y 8). */
    { WP_MENU_OBJ_TOOLS_INDEXENTRY, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 8, 18, 1 },
    /* Tools > Index Entry... (M30 T30.7), appended: after Contents (y 9). */
    { WP_MENU_OBJ_TOOLS_BUILDINDEX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 9, 18, 1 },
    /* Tools > Build Index (M30 T30.7), appended: after Index Entry, last in
       the Tools chain (y 10; the box to eleven rows). OF_LASTOB here. */
    { WP_MENU_OBJ_TOOLS_MARGINNOTE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 10, 18, 1 },
    /* Tools > Margin Note... (M30 T30.8), appended: after Build Index,
       last in the Tools chain (y 11; the box to twelve rows). */
    { WP_MENU_OBJ_TOOLS_TRANSLATE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 11, 18, 1 },
    /* Edit > Next Note (M30 T30.8), appended: after Paste (y 4). */
    { WP_MENU_OBJ_EDIT_ARRANGE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 4, 18, 1 },
    /* Edit > Arrange... (M30 T30.9), appended: after Next Note, last in
       the Edit chain until Go to Page (y 5; the box to six rows); last in
       the array until Translate. */
    { WP_MENU_OBJ_EDIT_GOTOPAGE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 5, 18, 1 },
    /* Tools > Translate... (M32 T32.2), appended: after Margin Note, last
       in the Tools chain (y 12; the box to thirteen rows). OF_LASTOB here
       until Go to Page. */
    { WP_MENU_OBJ_TOOLS_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 12, 18, 1 },
    /* Edit > Go to Page... (gap analysis step 3, Atari Works' ^G),
       appended: after Arrange, last in the Edit chain (y 6; the box to
       seven rows, and sixteen columns for its name). OF_LASTOB here. */
    { WP_MENU_OBJ_EDIT_INSERTDATE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 6, 18, 1 },
    /* The Style menu (gap analysis step 4): its box between Format's
       and Help's in the dropdowns' chain, as its title is between
       theirs. Plain Text, Bold, Italic, Underline, Outline,
       Superscript, Subscript, Size +, Size -, Type Macros (y 0-9);
       the Format box keeps alignment, styles, columns, Style Sheet,
       Title Page and Tab Marks (y 0-8). OF_LASTOB on Subscript. */
    { WP_MENU_OBJ_HELP_BOX, WP_MENU_OBJ_STYLE_PLAIN, WP_MENU_OBJ_FORMAT_TYPEMACROS, G_BOX, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 31, 0, 18, 10 },
    { WP_MENU_OBJ_FORMAT_BOLD, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 0, 18, 1 },
    { WP_MENU_OBJ_STYLE_SUB, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 5, 18, 1 },
    { WP_MENU_OBJ_FORMAT_SIZE_UP, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 6, 18, 1 },
    /* Format > Line Spacing... (gap analysis step 4), appended: after Tab
       Marks (y 9; the box to ten rows). */
    { WP_MENU_OBJ_FORMAT_DELETESTYLE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 9, 18, 1 },
    /* Format > Delete Style... (gap analysis step 4), appended: after Line
       Spacing (y 10; the box to eleven rows). */
    { WP_MENU_OBJ_FORMAT_HEADERFOOTER, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 10, 18, 1 },
    /* Edit > Insert Date and Insert Time (gap analysis step 4), appended:
       after Go to Page, last in the Edit chain (y 7 and 8; the box to nine rows). */
    { WP_MENU_OBJ_EDIT_INSERTTIME, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 7, 18, 1 },
    { WP_MENU_OBJ_EDIT_DRAW, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 8, 18, 1 },
    /* File > Close and Documents... (docs.h), appended to the array but
       linked in after Open from Pi (y 3 and 4; Save and the rows below it
       down two, the box to twelve rows). OF_LASTOB on the last
       until Draw. */
    { WP_MENU_OBJ_FILE_DOCUMENTS, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 3, 18, 1 },
    { WP_MENU_OBJ_FILE_SAVE, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 4, 18, 1 },
    /* Edit > Draw... and Draw Pattern... (M40 T40.3), appended: after
       Insert Time, last in the Edit chain (y 9 and 10; the box to eleven
       rows, and eighteen columns). */
    { WP_MENU_OBJ_EDIT_DRAWPATTERN, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 9, 18, 1 },
    { WP_MENU_OBJ_EDIT_BOX, -1, -1, G_STRING, OF_NONE, OS_NORMAL, OB_SPEC_ZERO, 0, 10, 18, 1 },
    /* Format > Headers... (M40 T40.4), appended: after Delete Style,
       last in the Format chain (y 11; the box to twelve rows). OF_LASTOB on
       the last. */
    { WP_MENU_OBJ_FORMAT_BOX, -1, -1, G_STRING, OF_LASTOB, OS_NORMAL, OB_SPEC_ZERO, 0, 11, 18, 1 }
};

/* T169: how many text fragments the paint loop has actually drawn since
   startup. Reported through the CI marker so the gate can require the
   app to have rendered REAL DOCUMENT CONTENT, not merely to be alive --
   the signal that catches an app which comes up, paints its chrome and
   then shows an empty page. That is not hypothetical: the DOS backend
   was found doing exactly this while this gate was being built. */
static u32 g_atari_painted_frags;

static WP_AES_NEAR char g_text_desk[]  = " Desk ";
static WP_AES_NEAR char g_text_file[]  = " File ";
static WP_AES_NEAR char g_text_edit[]  = " Edit ";
static WP_AES_NEAR char g_text_tools[] = " Tools ";
static WP_AES_NEAR char g_text_view[]  = " View ";
static WP_AES_NEAR char g_text_page_view[] = "  Page View";
static WP_AES_NEAR char g_text_zoom[]  = "  Zoom...";
static WP_AES_NEAR char g_text_grid[]  = "  Grid...";
static WP_AES_NEAR char g_text_new[]   = "  New";
static WP_AES_NEAR char g_text_open[]  = "  Open";
static WP_AES_NEAR char g_text_save[]  = "  Save";
static WP_AES_NEAR char g_text_save_as[] = "  Save As...";
static WP_AES_NEAR char g_text_print[] = "  Print...";
static WP_AES_NEAR char g_text_quit[]  = "  Quit";
static WP_AES_NEAR char g_text_merge[] = "  Mail Merge...";
static WP_AES_NEAR char g_text_settings[] = "  Settings...";
static WP_AES_NEAR char g_text_save_to_pi[] = "  Save to Pi";
static WP_AES_NEAR char g_text_open_from_pi[] = "  Open from Pi...";
static WP_AES_NEAR char g_text_close[] = "  Close";
static WP_AES_NEAR char g_text_documents[] = "  Documents...";
static WP_AES_NEAR char g_text_insert_field[] = "  Insert Field...";
static WP_AES_NEAR char g_text_insert_footnote[] = "  Insert Footnote";
static WP_AES_NEAR char g_text_style[] = "  Style...";
static WP_AES_NEAR char g_text_define_style[] = "  Define Style...";
static WP_AES_NEAR char g_text_columns[] = "  Columns...";
static WP_AES_NEAR char g_text_envelope[] = "  Envelope...";
static WP_AES_NEAR char g_text_keyboard[] = "  Keyboard...";
static WP_AES_NEAR char g_text_contents[] = "  Contents";
static WP_AES_NEAR char g_text_index_entry[] = "  Index Entry...";
static WP_AES_NEAR char g_text_build_index[] = "  Build Index";
static WP_AES_NEAR char g_text_margin_note[] = "  Margin Note...";
static WP_AES_NEAR char g_text_translate[] = "  Translate...";
static WP_AES_NEAR char g_text_next_note[] = "  Next Note";
static WP_AES_NEAR char g_text_arrange[] = "  Arrange...";
static WP_AES_NEAR char g_text_goto_page[] = "  Go to Page...";
static WP_AES_NEAR char g_text_type_macros[] = "  Type Macros...";
static WP_AES_NEAR char g_text_style_sheet[] = "  Style Sheet...";
static WP_AES_NEAR char g_text_undo[]  = "  Undo";
static WP_AES_NEAR char g_text_cut[]   = "  Cut";
static WP_AES_NEAR char g_text_copy[]  = "  Copy";
static WP_AES_NEAR char g_text_paste[] = "  Paste";
static WP_AES_NEAR char g_text_spellcheck[] = "  Spell Check";
static WP_AES_NEAR char g_text_thesaurus[] = "  Thesaurus";
static WP_AES_NEAR char g_text_grammarcheck[] = "  Grammar Check";
static WP_AES_NEAR char g_text_chat[] = "  Chat";
/* Room for " Format " -- in ST low resolution it can become " Fmt"
   (wp_menu_titles_fit). */
static WP_AES_NEAR char g_text_format[] = " Format ";
static WP_AES_NEAR char g_text_bold[] = "  Bold";
static WP_AES_NEAR char g_text_italic[] = "  Italic";
static WP_AES_NEAR char g_text_underline[] = "  Underline";
static WP_AES_NEAR char g_text_outline[] = "  Outline";
static WP_AES_NEAR char g_text_title_page[] = "  Title Page";
static WP_AES_NEAR char g_text_header_footer[] = "  Headers...";
static WP_AES_NEAR char g_text_tab_marks[] = "  Tab Marks...";
static WP_AES_NEAR char g_text_line_spacing[] = "  Line Spacing...";
static WP_AES_NEAR char g_text_delete_style[] = "  Delete Style...";
static WP_AES_NEAR char g_text_insert_date[] = "  Insert Date";
static WP_AES_NEAR char g_text_insert_time[] = "  Insert Time";
static WP_AES_NEAR char g_text_draw[] = "  Draw...";
static WP_AES_NEAR char g_text_draw_pattern[] = "  Draw Pattern...";
static WP_AES_NEAR char g_text_size_up[] = "  Size +";
static WP_AES_NEAR char g_text_size_down[] = "  Size -";
static WP_AES_NEAR char g_text_align_left[] = "  Align Left";
static WP_AES_NEAR char g_text_align_center[] = "  Align Center";
static WP_AES_NEAR char g_text_align_right[] = "  Align Right";
static WP_AES_NEAR char g_text_style_menu[] = " Style ";
static WP_AES_NEAR char g_text_plain[] = "  Plain Text";
static WP_AES_NEAR char g_text_superscript[] = "  Superscript";
static WP_AES_NEAR char g_text_subscript[] = "  Subscript";
static WP_AES_NEAR char g_text_help[] = " Help ";
/* Labels come from the shared registry (g_wp_actions[].label_utf8), not
   from these buffers -- these carry this backend's own two-space menu-
   item indent, which is a GEM presentation convention the portable table
   has no business knowing about. wp_menu_tree_selfcheck asserts the
   registry label appears inside each one, so a label renamed in
   actions.c cannot leave a stale string sitting in the ST's menu. */
static WP_AES_NEAR char g_text_help_contents[] = "  Contents";
static WP_AES_NEAR char g_text_help_keys[] = "  Editing Keys";
static WP_AES_NEAR char g_text_help_format[] = "  Format Keys";

/* Desk dropdown: an app-defined item, a disabled separator, then 6
   AES-reserved dummy slots (see app_shell_internal.h's block comment --
   EmuTOS's real menu_fixup() rebuilds this box's 8-child chain and
   REPOINTS each dummy's ob_spec at its own internal accessory-title
   string, confirmed by reading aes/gemmnlib.c directly; it does not
   write through the pointer already there). Kept as writable static
   buffers anyway rather than string literals -- that repoint-not-write
   behavior was only confirmed for EmuTOS, not real TOS's own AES. */
static WP_AES_NEAR char g_text_desk_about[] = "  About " WP_APP_NAME "...";
static WP_AES_NEAR char g_text_desk_sep[]   = "  ----------------";
static char g_text_desk_dummy1[32];
static char g_text_desk_dummy2[32];
static char g_text_desk_dummy3[32];
static char g_text_desk_dummy4[32];
static char g_text_desk_dummy5[32];
static char g_text_desk_dummy6[32];

/* Where a dropdown box actually goes, clamped so its right edge never
   leaves the screen.
 *
   This is Atari's OWN rule, from the Resource Construction Set that
   generated essentially every GEM menu ever shipped -- RCSMENU.C's
   fix_menu_bar():

       x1 = x + 2 * gl_wchar;
       x2 = full.g_w - tree[menu_obj].ob_width;
       tree[menu_obj].ob_x = min(x1, x2);

   It is not cosmetic, and skipping it is not a layout bug -- it CRASHES
   the machine. TOS's own menu handler saves the screen under a dropdown
   before drawing it (aes/gemmnlib.c, menu_sr -> bb_save) and does NOT
   clip that rectangle to the screen first; it trusts the tree to have
   been built by a tool that already did. A box hanging off the right
   edge therefore makes the AES copy memory past the end of the
   framebuffer: screen corruption, then bombs, on a real Falcon, while
   merely traversing the menu bar rightwards.

   This tree is authored in CHARACTER CELLS and scaled by wcell at
   runtime, which is exactly how it gets into trouble: the Help title is
   at column 33 with a 15-wide box, so the menu bar needs 48 columns to
   contain its own dropdowns. At 640x480 with an 8px font that is 80
   columns and everything fits; halve the column count and Format and
   Help both hang off the edge.

   Kept as a separate function, taking its inputs rather than reading the
   tree, so wp_atari_menu_selfcheck can prove it on the real failing
   geometry without needing a screen (SMOKE.PRG never opens one).

   The 2-cell indent is RCS's too, and it is NOT cosmetic -- it was
   dropped once here on the grounds that the Compendium's prose says a
   box falls "underneath its corresponding G_TITLE", and that was wrong.
   menu_sr() subtracts MTH (GEMLIB.H: 1 pixel) from the rect's x before
   handing it to bb_save, so a box at x=0 -- which is exactly where Desk
   sits when boxes are flush with their titles -- produces x = -1 and
   reads off the left end of the framebuffer. Atari's indent is what
   keeps the leftmost dropdown clear of that edge. Both halves of
   min(x + 2*wcell, screen_w - box_w) guard an edge; take either away and
   one edge is unguarded. */
short wp_menu_dropdown_x(short title_x, short box_w, short screen_w,
                         short wcell)
{
    short want  = (short)(title_x + 2 * wcell);
    short limit = (short)(screen_w - box_w);

    if (limit < 0) limit = 0;           /* box wider than the screen */
    return (want < limit) ? want : limit;
}

/* The menu titles, in bar order (the AES needs them contiguous from
   DESK_TITLE, which wp_menu_tree_selfcheck checks). */
static char *const g_menu_title_text[] = {
    g_text_desk, g_text_file, g_text_edit, g_text_view,
    g_text_tools, g_text_format, g_text_style_menu, g_text_help
};
#define WP_MENU_TITLE_COUNT \
    ((short)(sizeof(g_menu_title_text) / sizeof(g_menu_title_text[0])))

/* Lay the titles out side by side, each as wide as its own string.

   Padded " Desk " style, the seven titles need 45 columns. ST low
   resolution has 40, and there the Help title ran off the right edge
   and the VDI wrapped it over Desk. When the padded set doesn't fit,
   each title loses its trailing space (" Desk"), which needs 38: the
   leading space still separates one title from the next, so the bar
   reads the same, only tighter.

   Eight titles, since Style, need 44 columns even so. Then Desk loses
   its leading space too (it sits at the screen's left edge, where the
   space separates it from nothing) and Format becomes " Fmt": 40, ST
   low's exact width. */
static void wp_menu_titles_fit(short wcell, short hcell, short screen_w_px)
{
    short i, n, cols = 0;

    for (i = 0; i < WP_MENU_TITLE_COUNT; i++)
        cols = (short)(cols + (short)strlen(g_menu_title_text[i]));

    if (wcell > 0 && (short)(cols * wcell) > screen_w_px) {
        cols = 0;
        for (i = 0; i < WP_MENU_TITLE_COUNT; i++) {
            char *s = g_menu_title_text[i];
            n = (short)strlen(s);
            if (n > 1 && s[n - 1] == ' ') s[n - 1] = '\0';
            cols = (short)(cols + (short)strlen(s));
        }
        if ((short)(cols * wcell) > screen_w_px) {
            if (g_text_desk[0] == ' ') memmove(g_text_desk, g_text_desk + 1, strlen(g_text_desk));
            strcpy(g_text_format, " Fmt");
        }
    }

    /* The titles TILE the active area: each as tall as it (hcell + 3,
       RCSMENU.C's fix_menu_bar(), "be sure!"), and the active area
       exactly as wide as the titles together. The AES finds the title
       under the pointer with ob_find(tree, THEACTIVE, 1, ...), which
       answers THEACTIVE ITSELF -- not NIL -- for a point inside it but
       in no title. menu tracking (GEMMNLIB.C) then takes object 2 for a
       title: it inverts the whole bar and walks 2 - THEACTIVE - 1 boxes
       to a dropdown, which is Desk's. With titles hcell tall in an
       active area hcell + 3 tall and the full screen wide, the strip
       under the titles and the bar right of Help did exactly that: the
       pointer moving from a title down into its menu crossed the strip,
       and the bar went black with the Desk menu under it (tos-47 found
       it on TOS 3.06 and 5, 2026-11-20; under Hatari it had looked
       like a wedge). */
    cols = 0;
    for (i = 0; i < WP_MENU_TITLE_COUNT; i++) {
        OBJECT *t = &wp_menu_tree[WP_MENU_OBJ_DESK_TITLE + i];
        n = (short)strlen(g_menu_title_text[i]);
        t->ob_x      = (short)(cols * wcell);
        t->ob_y      = 0;
        t->ob_width  = (short)(n * wcell);
        t->ob_height = (short)(hcell + 3);
        cols = (short)(cols + n);
    }
    wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_width = (short)(cols * wcell);
}

/* What wp_menu_tree_init was last given. The placement selfcheck below
   re-derives every box position from these rather than hardcoding an
   alignment rule, which is what let a stale "flush with its title"
   assertion outlive the rule it was asserting. Zero until init runs. */
static short g_menu_screen_w;
static short g_menu_wcell;

void wp_menu_tree_init(short wcell, short hcell,
                        short screen_w_px, short screen_h_px)
{
    short i;

    g_menu_screen_w = screen_w_px;
    g_menu_wcell    = wcell;

    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_TITLE],  g_text_desk);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_TITLE],  g_text_file);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_TITLE],  g_text_edit);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_TITLE],  g_text_tools);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_TITLE],   g_text_view);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_PAGE],    g_text_page_view);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_ZOOM],    g_text_zoom);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_GRID],    g_text_grid);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_NEW],  g_text_new);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_OPEN],  g_text_open);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SAVE],  g_text_save);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_AS], g_text_save_as);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_PRINT], g_text_print);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_QUIT],  g_text_quit);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_MERGE], g_text_merge);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS], g_text_settings);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI], g_text_save_to_pi);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI], g_text_open_from_pi);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_CLOSE], g_text_close);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_DOCUMENTS], g_text_documents);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFIELD], g_text_insert_field);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE], g_text_insert_footnote);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLE], g_text_style);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_DEFINESTYLE], g_text_define_style);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_COLUMNS], g_text_columns);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_ENVELOPE], g_text_envelope);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_KEYBOARD], g_text_keyboard);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_CONTENTS], g_text_contents);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_INDEXENTRY], g_text_index_entry);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_BUILDINDEX], g_text_build_index);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_MARGINNOTE], g_text_margin_note);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_TRANSLATE], g_text_translate);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_NEXTNOTE], g_text_next_note);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_ARRANGE], g_text_arrange);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_GOTOPAGE], g_text_goto_page);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TYPEMACROS], g_text_type_macros);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLESHEET], g_text_style_sheet);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_UNDO],  g_text_undo);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_CUT],  g_text_cut);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_COPY],  g_text_copy);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_PASTE],  g_text_paste);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_SPELLCHECK],  g_text_spellcheck);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_THESAURUS],  g_text_thesaurus);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_GRAMMARCHECK],  g_text_grammarcheck);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_CHAT],  g_text_chat);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLE],  g_text_format);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_BOLD],  g_text_bold);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ITALIC],  g_text_italic);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_UNDERLINE],  g_text_underline);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_OUTLINE],  g_text_outline);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLEPAGE], g_text_title_page);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TABMARKS], g_text_tab_marks);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_SPACING], g_text_line_spacing);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_DELETESTYLE], g_text_delete_style);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_HEADERFOOTER], g_text_header_footer);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTDATE], g_text_insert_date);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTTIME], g_text_insert_time);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_DRAW], g_text_draw);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_DRAWPATTERN], g_text_draw_pattern);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_SIZE_UP],  g_text_size_up);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_SIZE_DOWN],  g_text_size_down);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_LEFT],  g_text_align_left);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_CENTER],  g_text_align_center);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_RIGHT],  g_text_align_right);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE], g_text_style_menu);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_PLAIN], g_text_plain);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_SUPER], g_text_superscript);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_SUB],   g_text_subscript);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_TITLE],  g_text_help);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_CONTENTS],  g_text_help_contents);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_KEYS],  g_text_help_keys);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_FORMAT],  g_text_help_format);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_ABOUT],  g_text_desk_about);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_SEP],  g_text_desk_sep);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY1],  g_text_desk_dummy1);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY2],  g_text_desk_dummy2);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY3],  g_text_desk_dummy3);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY4],  g_text_desk_dummy4);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY5],  g_text_desk_dummy5);
    OB_SPEC_SET_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY6],  g_text_desk_dummy6);

    /* Containers take a color/border WORD, not a string pointer -- see
       WP_MENU_BOX_OBSPEC's own comment above for the Compendium-documented
       layout and for why leaving these at {0} made every dropdown paint as
       an invisible, non-erasing box. ROOT and DROPDOWNS stay 0: they are
       G_IBOXes that exist only to group, and are meant to draw nothing.
       ACTIVE stays 0 too -- it exactly overlays BAR, which now fills. */
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_BAR],         WP_MENU_BAR_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_DESK_BOX],    WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_FILE_BOX],    WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_EDIT_BOX],    WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_TOOLS_BOX],   WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_VIEW_BOX],    WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_FORMAT_BOX],  WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_STYLE_BOX],    WP_MENU_BOX_OBSPEC);
    OB_SPEC_SET_INDEX(wp_menu_tree[WP_MENU_OBJ_HELP_BOX],     WP_MENU_BOX_OBSPEC);

    /* Scale the whole tree from the array literal's logical
       character-cell units into real pixels -- see this function's own
       declaration comment (app_shell_internal.h) for why a hand-built
       tree needs this done explicitly. Every object needs it (titles,
       boxes, and items alike), not just titles -- ROOT's own
       screen-sized w/h included. */
    for (i = 0; i < WP_MENU_OBJ_COUNT; i++) {
        wp_menu_tree[i].ob_x = (short)(wp_menu_tree[i].ob_x * wcell);
        wp_menu_tree[i].ob_width = (short)(wp_menu_tree[i].ob_width * wcell);
        wp_menu_tree[i].ob_y = (short)(wp_menu_tree[i].ob_y * hcell);
        wp_menu_tree[i].ob_height = (short)(wp_menu_tree[i].ob_height * hcell);
    }

    /* The array literal authors every container at a nominal 40 cells
       wide and ROOT at 1 cell tall. Both are wrong on a real ST screen,
       and the height one is why dropdowns never appeared at all: at
       640x200/640x400 the bar spans only HALF the display, and ROOT --
       1 cell tall -- does not contain DROPDOWNS, which starts at y=1
       and runs 8 cells further down. A child that lies outside its own
       parent's rectangle has nothing to draw into. The Compendium's
       menu-bar contract (Ch.6, "The Menu Bar") wants ROOT screen-sized,
       BAR/ACTIVE spanning the full width, and DROPDOWNS covering
       everything below the bar.

       Done here in real pixels, AFTER the cell scaling above, because a
       runtime screen size cannot be expressed in the compile-time array
       literal -- the same reason the string pointers are patched in
       rather than initialized. */
    wp_menu_tree[WP_MENU_OBJ_ROOT].ob_x = 0;
    wp_menu_tree[WP_MENU_OBJ_ROOT].ob_y = 0;
    wp_menu_tree[WP_MENU_OBJ_ROOT].ob_width = screen_w_px;
    wp_menu_tree[WP_MENU_OBJ_ROOT].ob_height = screen_h_px;

    wp_menu_tree[WP_MENU_OBJ_BAR].ob_width = screen_w_px;
    /* ACTIVE's width is the titles' together: wp_menu_titles_fit. */

    /* The dropdowns hang from the bottom of the active area, hcell + 3
       pixels down -- where every RCS-built menu puts them (an RSC file
       says y = 1 character + 3 pixels for this box). Flush at hcell, as
       this tree first had it, a box's 1-pixel outline is drawn at
       hcell - 1, inside the title row, and the AES never puts that row
       back: menu_sr() (FALCON.AES GEMMNLIB.C, and EmuTOS the same) grows
       the saved rectangle left, right and DOWN by MTH but never up. In
       RCS geometry the row it skips is the bar's own bottom border, so
       nothing shows; here it left a line under every title the pointer
       had opened, until the next full redraw. Seen under EmuTOS in
       Hatari, 2026-11-01, and present since the tree was first built. */
    wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_y = (short)(hcell + 3);
    wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_width = screen_w_px;
    wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_height = (short)(screen_h_px - hcell - 3);

    /* Bar and active-area heights, straight from RCSMENU.C's
       fix_menu_bar() -- the "+2 pixels for a border line" the
       Compendium's menu-bar contract also asks for (Ch.6, "The Menu
       Bar"), plus the extra row the active area gets. Both were exactly
       hcell here, which is a cell short of what the AES lays out for. */
    wp_menu_tree[WP_MENU_OBJ_BAR].ob_height    = (short)(hcell + 2);
    wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_height = (short)(hcell + 3);

    wp_menu_titles_fit(wcell, hcell, screen_w_px);

    /* Now clamp every dropdown onto the screen. Titles and boxes are
       paired in menu-bar order; see wp_menu_dropdown_x above for why
       this is load-bearing rather than tidy. */
    {
        static const short pairs[] = {
            WP_MENU_OBJ_DESK_TITLE,   WP_MENU_OBJ_DESK_BOX,
            WP_MENU_OBJ_FILE_TITLE,   WP_MENU_OBJ_FILE_BOX,
            WP_MENU_OBJ_EDIT_TITLE,   WP_MENU_OBJ_EDIT_BOX,
            WP_MENU_OBJ_VIEW_TITLE,   WP_MENU_OBJ_VIEW_BOX,
            WP_MENU_OBJ_TOOLS_TITLE,  WP_MENU_OBJ_TOOLS_BOX,
            WP_MENU_OBJ_FORMAT_TITLE, WP_MENU_OBJ_FORMAT_BOX,
            WP_MENU_OBJ_STYLE_TITLE,  WP_MENU_OBJ_STYLE_BOX,
            WP_MENU_OBJ_HELP_TITLE,   WP_MENU_OBJ_HELP_BOX
        };
        short n = (short)(sizeof(pairs) / sizeof(pairs[0]));
        short p;

        for (p = 0; p < n; p += 2) {
            short title = pairs[p];
            short box   = pairs[p + 1];

            wp_menu_tree[box].ob_x =
                wp_menu_dropdown_x(wp_menu_tree[title].ob_x,
                                   wp_menu_tree[box].ob_width,
                                   screen_w_px, wcell);
        }
    }
}

/* Walks every parent's child chain (ob_head -> ob_next -> ... ->
   ob_tail) with a step budget bounded by WP_MENU_OBJ_COUNT and fails if
   the chain doesn't reach ob_tail within budget -- catches an
   accidental ob_next loop or a chain that never reaches its declared
   tail, either of which a hand-edited renumbering can introduce
   silently (no compiler error, just a hang the moment AES tries to
   walk it for real -- exactly the failure class the prior 3-level
   restructuring attempt is suspected to have hit). Host-testable, no
   Hatari needed. */
static wp_bool child_chain_ok(short parent)
{
    short head = wp_menu_tree[parent].ob_head;
    short tail = wp_menu_tree[parent].ob_tail;
    short cur = head;
    int steps;

    if (head == -1 && tail == -1) return WP_TRUE; /* no children, fine */
    if (head == -1 || tail == -1) return WP_FALSE; /* one set, not both */

    for (steps = 0; steps <= WP_MENU_OBJ_COUNT; steps++) {
        if (cur == tail) return WP_TRUE;
        if (cur < 0 || cur >= WP_MENU_OBJ_COUNT) return WP_FALSE; /* out of bounds */
        cur = wp_menu_tree[cur].ob_next;
    }
    return WP_FALSE; /* budget exhausted -- cycle or chain never reaches tail */
}

/* Number of selectable leaf items across all six dropdowns. The Desk
   separator and the six AES-reserved dummy slots are leaves too but are
   never dispatched, so they are excluded here and counted separately.

   Still a hard-coded constant, but it now guards less than it used to:
   dispatch is a table (g_menu_actions) rather than a hand-written
   switch, and menu_action_map_selfcheck walks that table against both
   the tree and the registry. What this count still catches is the case
   neither of those can -- a leaf added to the tree that is in NEITHER
   the table nor the local-item list, i.e. drawn, highlightable, and
   silently inert. Bumping it remains the prompt to go wire the item up. */
#define WP_ATARI_MENU_TITLES              8   /* Desk File Edit View Tools Format Style Help */
#define WP_ATARI_MENU_DISPATCHED_LEAVES  65   /* About + 12 File + 11 Edit + 3 View + 13 Tools + 12 Format + 10 Style + 3 Help */
#define WP_ATARI_MENU_INERT_LEAVES        7   /* separator + 6 AES-reserved Desk slots */

/* Defined next to the dispatch table it validates, far below -- this
   selfcheck runs it as its last step so a tree that is structurally
   perfect but wired to nothing still fails. */
static wp_bool menu_action_map_selfcheck(void);

/* A dropdown is correctly placed if it is exactly where
   wp_menu_dropdown_x would put it AND it lies wholly on screen. The
   second half is the one that matters: TOS's menu_sr() hands this rect
   to bb_save() after growing it by MTH on each side, without clipping,
   so a box off either edge makes the AES copy memory outside the
   framebuffer. Before init has run there is no screen to check against,
   so the geometry is not yet meaningful and the check passes. */
static wp_bool menu_box_placed_ok(short title, short box)
{
    short x, w;

    if (g_menu_screen_w <= 0 || g_menu_wcell <= 0) return WP_TRUE;

    x = wp_menu_tree[box].ob_x;
    w = wp_menu_tree[box].ob_width;

    if (x != wp_menu_dropdown_x(wp_menu_tree[title].ob_x, w,
                                g_menu_screen_w, g_menu_wcell))
        return WP_FALSE;

    if (x < 0) return WP_FALSE;                       /* off the left  */
    if ((short)(x + w) > g_menu_screen_w) return WP_FALSE;  /* off the right */

    return WP_TRUE;
}

/* Which assertion of wp_menu_tree_selfcheck failed, as a line number of
   this file, 0 when it passed: the smoke prints it, because "linkage" on
   its own sent a menu edit down a two-hundred-line function by hand. */
static short g_menu_tree_fail_line = 0;
#define TREE_FAIL() do { g_menu_tree_fail_line = (short)__LINE__; return WP_FALSE; } while (0)

short wp_menu_tree_selfcheck_fail_line(void)
{
    return g_menu_tree_fail_line;
}

wp_bool wp_menu_tree_selfcheck(void)
{
    /* OF_LASTOB means "last object in the TREE", singular -- Atari
       Compendium p.6.16 states it outright: "This flag signals to the
       AES that the current OBJECT is the last in the object tree.
       (Required!)". This tree used to set it on the last CHILD of every
       dropdown box (5 objects), and this selfcheck asserted that as
       correct, so it could never catch it. The AES stops its linear
       scan of the array at the first OF_LASTOB it finds, which sat at
       WP_MENU_OBJ_DESK_DUMMY6 (17) -- everything after it, i.e. the
       File/Edit/Tools/Format dropdown boxes at 18..39, was invisible to
       the AES. Verified on a real Hatari boot: only the Desk menu
       dropped down; every other title highlighted on hover and then did
       nothing. Checked here as a whole-array count rather than as
       per-object assertions so the "exactly one, and it is the final
       object" invariant cannot drift again. */
    {
        short i;
        short lastob_count = 0;

        for (i = 0; i < WP_MENU_OBJ_COUNT; i++) {
            if (wp_menu_tree[i].ob_flags & OF_LASTOB) lastob_count++;
        }
        if (lastob_count != 1) TREE_FAIL();
        if ((wp_menu_tree[WP_MENU_OBJ_COUNT - 1].ob_flags & OF_LASTOB) == 0) TREE_FAIL();
    }

    if (!child_chain_ok(WP_MENU_OBJ_ROOT)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_BAR)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_ACTIVE)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_DROPDOWNS)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_DESK_BOX)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_FILE_BOX)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_EDIT_BOX)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_TOOLS_BOX)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_FORMAT_BOX)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_STYLE_BOX)) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_HELP_BOX)) TREE_FAIL();

    /* ROOT -> BAR (ob_head), DROPDOWNS (ob_tail). */
    if (wp_menu_tree[WP_MENU_OBJ_ROOT].ob_next != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_ROOT].ob_head != WP_MENU_OBJ_BAR) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_ROOT].ob_tail != WP_MENU_OBJ_DROPDOWNS) TREE_FAIL();
    if (WP_MENU_OBJ_ROOT != 0) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_ROOT].ob_type != G_IBOX) TREE_FAIL();

    /* BAR -> ACTIVE, its only child. menu_bar() draws index 1's subtree,
       so BAR must be array index 1 -- this is the whole fix; assert it
       explicitly rather than trusting the enum ordering above. */
    if (WP_MENU_OBJ_BAR != 1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_BAR].ob_next != WP_MENU_OBJ_DROPDOWNS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_BAR].ob_head != WP_MENU_OBJ_ACTIVE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_BAR].ob_tail != WP_MENU_OBJ_ACTIVE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_BAR].ob_type != G_BOX) TREE_FAIL();

    /* ACTIVE -> Desk/File/Edit/Tools/Format titles, in on-screen order. */
    if (wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_next != WP_MENU_OBJ_BAR) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_head != WP_MENU_OBJ_DESK_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_tail != WP_MENU_OBJ_HELP_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_type != G_BOX) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_DESK_TITLE].ob_next != WP_MENU_OBJ_FILE_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_TITLE].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_TITLE].ob_tail != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_TITLE], g_text_desk)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FILE_TITLE].ob_next != WP_MENU_OBJ_EDIT_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_TITLE], g_text_file)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_EDIT_TITLE].ob_next != WP_MENU_OBJ_VIEW_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_TITLE], g_text_edit)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_VIEW_TITLE].ob_next != WP_MENU_OBJ_TOOLS_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_TITLE], g_text_view)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_TITLE].ob_next != WP_MENU_OBJ_FORMAT_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_TITLE], g_text_tools)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLE].ob_next != WP_MENU_OBJ_STYLE_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLE], g_text_format)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE].ob_next != WP_MENU_OBJ_HELP_TITLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE], g_text_style_menu)) TREE_FAIL();

    /* Help is the last title, so its ob_next closes the ring back to the
       parent -- the same "last sibling points at its parent" rule every
       other chain here ends with. Getting this wrong is not a visual
       glitch: the AES walks siblings until it sees the parent index, so
       a wrong value here is an unterminated walk. */
    if (wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_next != WP_MENU_OBJ_ACTIVE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_tail != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_type != G_TITLE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_TITLE], g_text_help)) TREE_FAIL();

    /* THE TITLES MUST BE CONTIGUOUS ARRAY INDICES FROM DESK_TITLE, in
       menu-bar order. The AES locates a title's dropdown box by walking
       DROPDOWNS's child chain (ititle - THEACTIVE - 1) times -- array
       index arithmetic on the title itself, with no link involved (see
       WP_MENU_OBJ_HELP_TITLE's comment for how this was learned). A
       title placed anywhere else keeps every chain valid and every other
       assertion here green, while silently addressing the wrong box or
       running off the end of the chain. Asserted as arithmetic on the
       whole run so inserting a seventh title in the wrong place fails
       here instead of on someone's screen. */
    if (WP_MENU_OBJ_DESK_TITLE != WP_MENU_OBJ_ACTIVE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_FILE_TITLE != WP_MENU_OBJ_DESK_TITLE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_EDIT_TITLE != WP_MENU_OBJ_FILE_TITLE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_VIEW_TITLE != WP_MENU_OBJ_EDIT_TITLE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_TOOLS_TITLE != WP_MENU_OBJ_VIEW_TITLE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_FORMAT_TITLE != WP_MENU_OBJ_TOOLS_TITLE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_STYLE_TITLE != WP_MENU_OBJ_FORMAT_TITLE + 1) TREE_FAIL();
    if (WP_MENU_OBJ_HELP_TITLE != WP_MENU_OBJ_STYLE_TITLE + 1) TREE_FAIL();

    /* And the same count of boxes, in the same order, since that walk
       pairs the Nth title with the Nth box positionally. */
    {
        short t = WP_MENU_OBJ_DESK_TITLE;
        short b = wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_head;
        short n = 0;

        while (t != WP_MENU_OBJ_ACTIVE && n <= WP_MENU_OBJ_COUNT) {
            if (b < 0 || b >= WP_MENU_OBJ_COUNT) TREE_FAIL();
            /* Each box must be placed by the documented rule, and must
               fit on screen -- see menu_box_placed_ok. */
            if (!menu_box_placed_ok(t, b)) TREE_FAIL();
            t = wp_menu_tree[t].ob_next;
            b = wp_menu_tree[b].ob_next;
            n++;
        }
        if (n != WP_ATARI_MENU_TITLES) TREE_FAIL();
        /* Both chains must close on their own parent at the same step. */
        if (b != WP_MENU_OBJ_DROPDOWNS) TREE_FAIL();
    }

    /* Titles must not overlap, or two of them highlight as one region.
       Checked as a chain rather than against hardcoded x values so it
       keeps holding at any cell width. */
    if (wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_x <
        wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE].ob_x +
        wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE].ob_width) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_TITLE].ob_x <
        wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLE].ob_x +
        wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLE].ob_width) TREE_FAIL();

    /* The titles tile the active area, edge to edge and top to bottom,
       so every point of it is in a title (wp_menu_titles_fit says what
       happens otherwise). Only once init has laid them out. */
    if (g_menu_wcell > 0) {
        short t;

        if (wp_menu_tree[WP_MENU_OBJ_DESK_TITLE].ob_x != 0) TREE_FAIL();
        for (t = WP_MENU_OBJ_DESK_TITLE; t <= WP_MENU_OBJ_HELP_TITLE; t++) {
            if (wp_menu_tree[t].ob_y != 0) TREE_FAIL();
            if (wp_menu_tree[t].ob_height != wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_height) TREE_FAIL();
            if (t > WP_MENU_OBJ_DESK_TITLE &&
                wp_menu_tree[t].ob_x != wp_menu_tree[t - 1].ob_x + wp_menu_tree[t - 1].ob_width) TREE_FAIL();
        }
        if (wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_x + wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_width !=
            wp_menu_tree[WP_MENU_OBJ_ACTIVE].ob_width) TREE_FAIL();
    }

    /* And the last title must end on screen: off the right edge, the VDI
       wraps it back over Desk (ST low resolution, before
       wp_menu_titles_fit). */
    if (g_menu_screen_w > 0 &&
        wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_x +
        wp_menu_tree[WP_MENU_OBJ_HELP_TITLE].ob_width > g_menu_screen_w)
        TREE_FAIL();

    /* DROPDOWNS -> one G_BOX per title, same left-to-right order, each
       structurally unreachable from BAR's subtree (see the tree's own
       top-of-file comment for why that's the actual fix). */
    if (wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_next != WP_MENU_OBJ_ROOT) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_head != WP_MENU_OBJ_DESK_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_tail != WP_MENU_OBJ_HELP_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DROPDOWNS].ob_type != G_IBOX) TREE_FAIL();

    /* Desk's dropdown: exactly 8 children (About, disabled separator, 6
       AES-reserved dummy slots), contiguous in the array -- menu_fixup()
       is understood to patch these by raw index arithmetic from
       tree[DROPDOWNS].ob_head, not by chain traversal, so contiguity is
       load-bearing, not cosmetic. */
    if (wp_menu_tree[WP_MENU_OBJ_DESK_BOX].ob_next != WP_MENU_OBJ_FILE_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_BOX].ob_head != WP_MENU_OBJ_DESK_ABOUT) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_BOX].ob_tail != WP_MENU_OBJ_DESK_DUMMY6) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_DESK_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (WP_MENU_OBJ_DESK_DUMMY6 != WP_MENU_OBJ_DESK_ABOUT + 7) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_DESK_ABOUT].ob_next != WP_MENU_OBJ_DESK_SEP) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_ABOUT], g_text_desk_about)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_SEP].ob_next != WP_MENU_OBJ_DESK_DUMMY1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_SEP].ob_state != OS_DISABLED) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_SEP], g_text_desk_sep)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY1].ob_next != WP_MENU_OBJ_DESK_DUMMY2) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY1], g_text_desk_dummy1)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY2].ob_next != WP_MENU_OBJ_DESK_DUMMY3) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY3].ob_next != WP_MENU_OBJ_DESK_DUMMY4) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY4].ob_next != WP_MENU_OBJ_DESK_DUMMY5) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY5].ob_next != WP_MENU_OBJ_DESK_DUMMY6) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY6].ob_next != WP_MENU_OBJ_DESK_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY6].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_DESK_DUMMY6], g_text_desk_dummy6)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FILE_BOX].ob_next != WP_MENU_OBJ_EDIT_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_BOX].ob_head != WP_MENU_OBJ_FILE_NEW) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_NEW].ob_next != WP_MENU_OBJ_FILE_OPEN) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_NEW], g_text_new)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_BOX].ob_tail != WP_MENU_OBJ_FILE_QUIT) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_FILE_TITLE, WP_MENU_OBJ_FILE_BOX)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FILE_OPEN].ob_next != WP_MENU_OBJ_FILE_OPEN_FROM_PI) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI].ob_next != WP_MENU_OBJ_FILE_CLOSE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_CLOSE].ob_next != WP_MENU_OBJ_FILE_DOCUMENTS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_DOCUMENTS].ob_next != WP_MENU_OBJ_FILE_SAVE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_CLOSE], g_text_close)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_DOCUMENTS], g_text_documents)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_OPEN], g_text_open)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SAVE].ob_next != WP_MENU_OBJ_FILE_SAVE_AS) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SAVE], g_text_save)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_AS].ob_next != WP_MENU_OBJ_FILE_SAVE_TO_PI) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI].ob_next != WP_MENU_OBJ_FILE_PRINT) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_AS], g_text_save_as)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_PRINT].ob_next != WP_MENU_OBJ_FILE_MERGE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_MERGE].ob_next != WP_MENU_OBJ_FILE_SETTINGS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS].ob_next != WP_MENU_OBJ_FILE_QUIT) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI], g_text_save_to_pi)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI], g_text_open_from_pi)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS], g_text_settings)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_MERGE], g_text_merge)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_PRINT], g_text_print)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_QUIT].ob_next != WP_MENU_OBJ_FILE_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_QUIT].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FILE_QUIT], g_text_quit)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_EDIT_BOX].ob_next != WP_MENU_OBJ_VIEW_BOX) TREE_FAIL();
    if (!child_chain_ok(WP_MENU_OBJ_VIEW_BOX)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_BOX].ob_next != WP_MENU_OBJ_TOOLS_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_BOX].ob_head != WP_MENU_OBJ_VIEW_PAGE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_BOX].ob_tail != WP_MENU_OBJ_VIEW_GRID) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_BOX].ob_type != G_BOX) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_VIEW_TITLE, WP_MENU_OBJ_VIEW_BOX)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_PAGE].ob_next != WP_MENU_OBJ_VIEW_ZOOM) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_ZOOM].ob_next != WP_MENU_OBJ_VIEW_GRID) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_VIEW_GRID].ob_next != WP_MENU_OBJ_VIEW_BOX) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_PAGE], g_text_page_view)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_ZOOM], g_text_zoom)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_VIEW_GRID], g_text_grid)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_BOX].ob_head != WP_MENU_OBJ_EDIT_UNDO) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_UNDO].ob_next != WP_MENU_OBJ_EDIT_CUT) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_UNDO], g_text_undo)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_BOX].ob_tail != WP_MENU_OBJ_EDIT_DRAWPATTERN) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_EDIT_TITLE, WP_MENU_OBJ_EDIT_BOX)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_EDIT_CUT].ob_next != WP_MENU_OBJ_EDIT_COPY) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_CUT], g_text_cut)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_COPY].ob_next != WP_MENU_OBJ_EDIT_PASTE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_COPY], g_text_copy)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_PASTE].ob_next != WP_MENU_OBJ_EDIT_NEXTNOTE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_NEXTNOTE].ob_next != WP_MENU_OBJ_EDIT_ARRANGE) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_NEXTNOTE], g_text_next_note)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_NEXTNOTE].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_ARRANGE].ob_next != WP_MENU_OBJ_EDIT_GOTOPAGE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_GOTOPAGE].ob_next != WP_MENU_OBJ_EDIT_INSERTDATE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTDATE].ob_next != WP_MENU_OBJ_EDIT_INSERTTIME) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTTIME].ob_next != WP_MENU_OBJ_EDIT_DRAW) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_DRAW].ob_next != WP_MENU_OBJ_EDIT_DRAWPATTERN) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_DRAWPATTERN].ob_next != WP_MENU_OBJ_EDIT_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_DRAW].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_DRAWPATTERN].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_DRAW], g_text_draw)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_DRAWPATTERN], g_text_draw_pattern)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTDATE].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTTIME].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTDATE], g_text_insert_date)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTTIME], g_text_insert_time)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_GOTOPAGE], g_text_goto_page)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_GOTOPAGE].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_ARRANGE], g_text_arrange)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_ARRANGE].ob_type != G_STRING) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_PASTE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_EDIT_PASTE], g_text_paste)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_BOX].ob_next != WP_MENU_OBJ_FORMAT_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_BOX].ob_head != WP_MENU_OBJ_TOOLS_SPELLCHECK) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_BOX].ob_tail != WP_MENU_OBJ_TOOLS_TRANSLATE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_TOOLS_TITLE, WP_MENU_OBJ_TOOLS_BOX)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_SPELLCHECK].ob_next != WP_MENU_OBJ_TOOLS_THESAURUS) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_SPELLCHECK], g_text_spellcheck)) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_SPELLCHECK].ob_flags & OF_LASTOB) != 0) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_THESAURUS].ob_next != WP_MENU_OBJ_TOOLS_GRAMMARCHECK) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_THESAURUS], g_text_thesaurus)) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_THESAURUS].ob_flags & OF_LASTOB) != 0) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_GRAMMARCHECK].ob_next != WP_MENU_OBJ_TOOLS_CHAT) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_GRAMMARCHECK], g_text_grammarcheck)) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_GRAMMARCHECK].ob_flags & OF_LASTOB) != 0) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_CHAT].ob_next != WP_MENU_OBJ_TOOLS_INSERTFIELD) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFIELD].ob_next != WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE].ob_next != WP_MENU_OBJ_TOOLS_ENVELOPE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_ENVELOPE].ob_next != WP_MENU_OBJ_TOOLS_KEYBOARD) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_KEYBOARD].ob_next != WP_MENU_OBJ_TOOLS_CONTENTS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_CONTENTS].ob_next != WP_MENU_OBJ_TOOLS_INDEXENTRY) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_INDEXENTRY].ob_next != WP_MENU_OBJ_TOOLS_BUILDINDEX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_BUILDINDEX].ob_next != WP_MENU_OBJ_TOOLS_MARGINNOTE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_MARGINNOTE].ob_next != WP_MENU_OBJ_TOOLS_TRANSLATE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_TRANSLATE].ob_next != WP_MENU_OBJ_TOOLS_BOX) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_TRANSLATE], g_text_translate)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_TRANSLATE].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_MARGINNOTE], g_text_margin_note)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_MARGINNOTE].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_CONTENTS], g_text_contents)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_INDEXENTRY], g_text_index_entry)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_BUILDINDEX], g_text_build_index)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_ENVELOPE], g_text_envelope)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_KEYBOARD], g_text_keyboard)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE], g_text_insert_footnote)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFIELD], g_text_insert_field)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_TOOLS_CHAT], g_text_chat)) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_CHAT].ob_flags & OF_LASTOB) != 0) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_BOX].ob_next != WP_MENU_OBJ_STYLE_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_BOX].ob_head != WP_MENU_OBJ_FORMAT_ALIGN_LEFT) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_BOX].ob_tail != WP_MENU_OBJ_FORMAT_HEADERFOOTER) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_FORMAT_TITLE, WP_MENU_OBJ_FORMAT_BOX)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_LEFT].ob_next != WP_MENU_OBJ_FORMAT_ALIGN_CENTER) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_LEFT], g_text_align_left)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_CENTER].ob_next != WP_MENU_OBJ_FORMAT_ALIGN_RIGHT) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_CENTER], g_text_align_center)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_RIGHT].ob_next != WP_MENU_OBJ_FORMAT_STYLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLE].ob_next != WP_MENU_OBJ_FORMAT_DEFINESTYLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_DEFINESTYLE].ob_next != WP_MENU_OBJ_FORMAT_COLUMNS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_COLUMNS].ob_next != WP_MENU_OBJ_FORMAT_STYLESHEET) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLESHEET].ob_next != WP_MENU_OBJ_FORMAT_TITLEPAGE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLEPAGE].ob_next != WP_MENU_OBJ_FORMAT_TABMARKS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TABMARKS].ob_next != WP_MENU_OBJ_FORMAT_SPACING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_SPACING].ob_next != WP_MENU_OBJ_FORMAT_DELETESTYLE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_DELETESTYLE].ob_next != WP_MENU_OBJ_FORMAT_HEADERFOOTER) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_HEADERFOOTER].ob_next != WP_MENU_OBJ_FORMAT_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_HEADERFOOTER].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_HEADERFOOTER], g_text_header_footer)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_DELETESTYLE].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_DELETESTYLE], g_text_delete_style)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_SPACING].ob_type != G_STRING) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_SPACING], g_text_line_spacing)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TABMARKS], g_text_tab_marks)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLEPAGE], g_text_title_page)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLESHEET], g_text_style_sheet)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_COLUMNS], g_text_columns)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLE], g_text_style)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_DEFINESTYLE], g_text_define_style)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_RIGHT], g_text_align_right)) TREE_FAIL();
    /* Align Right used to carry OF_LASTOB as the final array entry. The
       Help objects are now the final entries, so it must NOT -- the
       whole-array count above already proves there is exactly one, but
       this pins WHICH object lost it, since a stray extra here is the
       exact shape of the bug that once hid every dropdown from the AES. */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_ALIGN_RIGHT].ob_flags & OF_LASTOB) != 0) TREE_FAIL();

    /* The Style box (gap analysis step 4): Atari Works' letters menu. */
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_BOX].ob_next != WP_MENU_OBJ_HELP_BOX) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_BOX].ob_head != WP_MENU_OBJ_STYLE_PLAIN) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_BOX].ob_tail != WP_MENU_OBJ_FORMAT_TYPEMACROS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_STYLE_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_STYLE_TITLE, WP_MENU_OBJ_STYLE_BOX)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_PLAIN].ob_next != WP_MENU_OBJ_FORMAT_BOLD) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_BOLD].ob_next != WP_MENU_OBJ_FORMAT_ITALIC) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_ITALIC].ob_next != WP_MENU_OBJ_FORMAT_UNDERLINE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_UNDERLINE].ob_next != WP_MENU_OBJ_FORMAT_OUTLINE) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_OUTLINE].ob_next != WP_MENU_OBJ_STYLE_SUPER) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_SUPER].ob_next != WP_MENU_OBJ_STYLE_SUB) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_STYLE_SUB].ob_next != WP_MENU_OBJ_FORMAT_SIZE_UP) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_SIZE_UP].ob_next != WP_MENU_OBJ_FORMAT_SIZE_DOWN) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_SIZE_DOWN].ob_next != WP_MENU_OBJ_FORMAT_TYPEMACROS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TYPEMACROS].ob_next != WP_MENU_OBJ_STYLE_BOX) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_PLAIN], g_text_plain)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_BOLD], g_text_bold)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_ITALIC], g_text_italic)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_UNDERLINE], g_text_underline)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_OUTLINE], g_text_outline)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_SUPER], g_text_superscript)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_STYLE_SUB], g_text_subscript)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_SIZE_UP], g_text_size_up)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_SIZE_DOWN], g_text_size_down)) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_FORMAT_TYPEMACROS], g_text_type_macros)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_HELP_BOX].ob_next != WP_MENU_OBJ_DROPDOWNS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_BOX].ob_head != WP_MENU_OBJ_HELP_CONTENTS) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_BOX].ob_tail != WP_MENU_OBJ_HELP_FORMAT) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_BOX].ob_type != G_BOX) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_HELP_BOX].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();
    if (!menu_box_placed_ok(WP_MENU_OBJ_HELP_TITLE, WP_MENU_OBJ_HELP_BOX)) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_HELP_CONTENTS].ob_next != WP_MENU_OBJ_HELP_KEYS) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_CONTENTS], g_text_help_contents)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_KEYS].ob_next != WP_MENU_OBJ_HELP_FORMAT) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_KEYS], g_text_help_keys)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_HELP_FORMAT].ob_next != WP_MENU_OBJ_HELP_BOX) TREE_FAIL();
    if (!OB_SPEC_IS_STRING(wp_menu_tree[WP_MENU_OBJ_HELP_FORMAT], g_text_help_format)) TREE_FAIL();
    /* Help > Format Keys used to be the final array entry and so carried
       OF_LASTOB. File > New was appended after it (T170), so the flag
       moved on; this now asserts it moved OFF here, which is the half a
       whole-array count cannot express -- the count above proves there
       is exactly one and that it sits on the last object, but not that
       an intermediate object was cleared rather than the count being
       satisfied some other way. This assertion is what caught the flag
       being left in two places during that very edit. */
    if ((wp_menu_tree[WP_MENU_OBJ_HELP_FORMAT].ob_flags & OF_LASTOB) != 0) TREE_FAIL();

    if (wp_menu_tree[WP_MENU_OBJ_FILE_NEW].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_NEW].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_NEW].ob_tail != -1) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_NEW].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_UNDO].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Save As was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_AS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Print was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_PRINT].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Mail Merge was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_MERGE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFIELD].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Style was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_DEFINESTYLE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Insert Footnote was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when View was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_VIEW_PAGE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_VIEW_GRID].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Columns was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_COLUMNS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Envelope was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_ENVELOPE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Settings was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Save to Pi was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Keyboard (then Greek Keyboard) was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_KEYBOARD].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Type Macros was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_TYPEMACROS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Style Sheet was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLESHEET].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Outline was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_OUTLINE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Title Page was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLEPAGE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Tab Marks was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_TABMARKS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Contents was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_CONTENTS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Index Entry was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_INDEXENTRY].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_BUILDINDEX].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Margin Note was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_MARGINNOTE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_NEXTNOTE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Arrange was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_ARRANGE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Translate was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_TOOLS_TRANSLATE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Go to Page was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_GOTOPAGE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Style was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_STYLE_SUB].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Line Spacing was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_SPACING].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Delete Style was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_DELETESTYLE].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Insert Date/Time were appended */
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTDATE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_INSERTTIME].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Close and Documents were appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_CLOSE].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_DOCUMENTS].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Draw was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_DRAW].ob_flags & OF_LASTOB) != 0) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_EDIT_DRAWPATTERN].ob_flags & OF_LASTOB) != 0) TREE_FAIL(); /* cleared when Headers was appended */
    if ((wp_menu_tree[WP_MENU_OBJ_FORMAT_HEADERFOOTER].ob_flags & OF_LASTOB) == 0) TREE_FAIL();
    if (WP_MENU_OBJ_FORMAT_HEADERFOOTER != WP_MENU_OBJ_COUNT - 1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_CONTENTS].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_INDEXENTRY].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_BUILDINDEX].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TABMARKS].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TITLEPAGE].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_OUTLINE].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_STYLESHEET].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_KEYBOARD].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FORMAT_TYPEMACROS].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI].ob_type != G_STRING) TREE_FAIL();
    /* Their rows, each just under the command it extends: Open from Pi
       between Open and Save, Save to Pi between Save As and Print
       (cells or pixels alike). */
    if (!(wp_menu_tree[WP_MENU_OBJ_FILE_OPEN].ob_y < wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI].ob_y &&
          wp_menu_tree[WP_MENU_OBJ_FILE_OPEN_FROM_PI].ob_y < wp_menu_tree[WP_MENU_OBJ_FILE_SAVE].ob_y &&
          wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_AS].ob_y < wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI].ob_y &&
          wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_TO_PI].ob_y < wp_menu_tree[WP_MENU_OBJ_FILE_PRINT].ob_y)) TREE_FAIL();
    /* Its row, between Mail Merge's and Quit's (cells or pixels alike). */
    if (!(wp_menu_tree[WP_MENU_OBJ_FILE_MERGE].ob_y < wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS].ob_y &&
          wp_menu_tree[WP_MENU_OBJ_FILE_SETTINGS].ob_y < wp_menu_tree[WP_MENU_OBJ_FILE_QUIT].ob_y)) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_MERGE].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_MERGE].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFIELD].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_TOOLS_INSERTFIELD].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_EDIT_UNDO].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_SAVE_AS].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_PRINT].ob_type != G_STRING) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_PRINT].ob_head != -1) TREE_FAIL();
    if (wp_menu_tree[WP_MENU_OBJ_FILE_PRINT].ob_tail != -1) TREE_FAIL();
    if ((wp_menu_tree[WP_MENU_OBJ_FILE_NEW].ob_flags & OF_HIDETREE) != 0) TREE_FAIL();

    /* Every item this menu bar shows must resolve to a real action, and
       every action the shared registry files under a group this backend
       builds must appear somewhere in the tree. Proving both directions
       is the point of routing dispatch through the registry at all --
       one direction alone still permits a menu item that dispatches
       nothing, or a registered action no ST user can ever reach. */
    if (!menu_action_map_selfcheck()) TREE_FAIL();

    return WP_TRUE;
}


/* Proves wp_menu_dropdown_x against the geometry that actually broke,
   without needing a screen -- SMOKE.PRG never opens one.

   The clamp is the whole point, so the test is: on a screen too narrow
   for the tree's nominal layout, does every box still end on-screen? */
wp_bool wp_menu_dropdown_geometry_selfcheck(void)
{
    /* Wide screen: nothing is clamped; the box sits 2 cells right of
       its title, per RCS. */
    if (wp_menu_dropdown_x(264, 120, 640, 8) != 280) return WP_FALSE;

    /* The LEFT edge, which is the half this originally got wrong. Desk's
       title is at x=0, and menu_sr() subtracts MTH=1 before bb_save --
       so a flush box would hand the AES x = -1. The indent must put it
       clear of zero. */
    if (wp_menu_dropdown_x(0, 160, 640, 8) != 16) return WP_FALSE;

    /* Help's real geometry at 8px cells on a 40-column screen: title at
       column 33 (264px), 15-wide box (120px), 320px of screen. Nominal
       right edge 384 -- 64px past the end. Must be pulled back to
       320-120 = 200. This is the exact case that made TOS's own
       bb_save() read past the framebuffer. */
    if (wp_menu_dropdown_x(264, 120, 320, 8) != 200) return WP_FALSE;

    /* Format's box, same screen: 25*8=200, 16 cells wide = 128px,
       nominal right edge 328, clamped to 320-128 = 192. */
    if (wp_menu_dropdown_x(200, 128, 320, 8) != 192) return WP_FALSE;

    /* Exactly-fits must NOT be moved: an off-by-one here would shift
       every dropdown left by a pixel on the common 640px screen. */
    if (wp_menu_dropdown_x(520, 120, 640, 8) != 520) return WP_FALSE;

    /* Degenerate: a box wider than the whole screen clamps to 0 rather
       than going negative, which would put ob_x off the LEFT edge and
       reintroduce the same out-of-bounds save at the other end. */
    if (wp_menu_dropdown_x(264, 700, 640, 8) != 0) return WP_FALSE;

    return WP_TRUE;
}

wp_bool wp_atari_menu_selfcheck(void)
{
    short i;
    short titles = 0;
    short items = 0;
    short dispatched = 0;
    short inert = 0;

    /* The portable half first: row order, labels, accelerator bytes,
       group coverage -- everything this backend's menu depends on that
       is not GEM-specific. Runs here as well as on the host so the SAME
       table is proven under the m68k cross-compiler's own word sizes. */
    if (!wp_menu_model_selfcheck()) return WP_FALSE;

    /* Then the GEM OBJECT tree itself. */
    if (!wp_menu_tree_selfcheck()) return WP_FALSE;

    /* And the geometry rule that costs a crash rather than a glitch.
       Exercised on the REAL numbers this tree uses, not on abstract
       ones: Help's title is at column 33 with a 15-wide box, so it needs
       48 columns, and the case that took down a real Falcon is a screen
       with fewer than that. */
    if (!wp_menu_dropdown_geometry_selfcheck()) return WP_FALSE;

    for (i = 0; i < WP_MENU_OBJ_COUNT; i++) {
        const OBJECT *ob = &wp_menu_tree[i];

        if (ob->ob_head != -1) continue; /* a container, not a leaf */

        /* Menu-bar titles are leaves too (no children) but are G_TITLE,
           not selectable items -- count them apart rather than letting
           them fall into the item arithmetic below. */
        if (ob->ob_type == G_TITLE) {
            titles++;
        } else if (ob->ob_type == G_STRING) {
            items++;

            /* The AES-reserved Desk slots and the separator are the only
               leaves with no dispatch case, and the tree's own comment
               already establishes that they are CONTIGUOUS (menu_fixup
               patches them by index arithmetic, not chain traversal), so
               an index range is the honest way to identify them -- not
               ob_state, which marks only the separator. */
            if (i >= WP_MENU_OBJ_DESK_SEP && i <= WP_MENU_OBJ_DESK_DUMMY6) inert++;
            else dispatched++;
        } else {
            return WP_FALSE; /* a leaf that is neither a title nor an item */
        }

        /* Every leaf must point at a real buffer. A NULL ob_spec is what
           a half-finished menu edit looks like: the AES walks it and
           draws garbage or faults. (ob_spec for a G_STRING/G_TITLE IS a
           pointer, unlike the containers' packed colour word.) */
        if (OB_SPEC_IS_STRING(*ob, (char *)0)) return WP_FALSE;

        /* ...but only the items this app owns must be non-EMPTY. The six
           AES-reserved Desk slots are deliberately blank char[32]
           buffers: menu_register()/menu_fixup() write installed desk
           accessory names into them at runtime, so an empty string there
           is the correct initial state, not a missing label. Asserting
           otherwise is what made this check fail on its first real
           boot. */
        if (!(i >= WP_MENU_OBJ_DESK_DUMMY1 && i <= WP_MENU_OBJ_DESK_DUMMY6)) {
            if (OB_SPEC_STRING(*ob)[0] == '\0') return WP_FALSE;
        }

        /* No leaf may be hidden. OF_HIDETREE on a dropdown BOX was the
           bug that made four of the five menus structurally undrawable
           (the AES never clears it, so objc_draw skips the subtree); the
           same flag on an individual item hides just that item, equally
           silently. */
        if ((ob->ob_flags & OF_HIDETREE) != 0) return WP_FALSE;
    }

    if (titles != WP_ATARI_MENU_TITLES) return WP_FALSE;
    if (items != WP_ATARI_MENU_DISPATCHED_LEAVES + WP_ATARI_MENU_INERT_LEAVES) return WP_FALSE;
    if (dispatched != WP_ATARI_MENU_DISPATCHED_LEAVES) return WP_FALSE;
    if (inert != WP_ATARI_MENU_INERT_LEAVES) return WP_FALSE;

    /* The separator is the one item that must be greyed: it is drawn as
       a rule between About and the desk-accessory slots, and an enabled
       separator is selectable and dispatches nothing. */
    if (wp_menu_tree[WP_MENU_OBJ_DESK_SEP].ob_state != OS_DISABLED) return WP_FALSE;

    return WP_TRUE;
}

/* T4.2: a single hardcoded sample document, imported and laid out once
   at startup (and relaid-out on resize), then painted on every
   WM_REDRAW through the platform.h VDI metrics/draw seam. Kept as file-
   scope statics rather than threaded through wp_dispatch_message's
   signature so the smoke test (host/tools/atari_smoke.c) -- which never
   loads a document -- keeps working unchanged: g_doc_loaded stays
   WP_FALSE there, and paint_document() is a no-op in that case. */
static wp_document g_doc;
static wp_undo_journal g_journal;
static i32 g_content_width_twips = 0;

/* M8.5/M10: the active keybinding scheme's own state (platform/common/
   keymap.h) and the rest of the shared cross-platform app state
   (platform/common/app_ctx.h) -- see wp_app_ctx_init's call in
   app_shell_run(). wp_keymap_cursor(&g_ctx) is now the
   SINGLE source of truth for "where editing currently applies" (it
   replaces the pre-M8.5 g_cursor global), g_ctx.doc_loaded replaces
   g_doc_loaded, and g_ctx.style_flags/current_size_twips replace
   g_current_style_flags/g_current_size_twips below -- all four were
   plain file-scope statics before M8.5's action registry (platform/
   common/actions.c) needed a single struct its portable handlers could
   take a pointer to. g_doc/g_journal themselves stay as direct globals
   (g_ctx.doc/g_ctx.journal just point at them) rather than being folded
   in too -- every pre-existing call site in this file already spells
   them `&g_doc`/`&g_journal`, and there is no real duplication to remove
   by renaming those specifically (unlike cursor/style/size, which the
   registry and vi-mode both need to be ONE thing, not two kept in sync
   by hand). Kept as file-scope statics rather than threaded through
   wp_dispatch_message's signature so the smoke test
   (host/tools/atari_smoke.c) -- which never loads a document -- keeps
   working unchanged: g_ctx.doc_loaded stays WP_FALSE there, and
   paint_document() is a no-op in that case. */
static wp_app_ctx g_ctx;

/* M8.5 Phase 10: the help system. g_help_doc is parsed when Help opens
   and freed when it closes (help_doc_ensure, T20.9) from the generated g_help_source_retrowp array (build/generated/
   help_retrowp.h, produced from docs/help/retrowp.help by host/tools/
   gen_help_header.c -- see docs/help.md) -- help content ships compiled
   into RETROWP.PRG, no runtime file dependency the way the optional
   spell dictionary has. g_help_active is a whole separate UI mode from
   normal editing: while it's set, wp_dispatch_key routes keys to
   wp_help_view_feed_key instead of vi-mode, and redraw_window paints
   the help pager instead of the document -- see paint_help() and the
   g_help_active checks in both. Reachable via F1 only this pass (no
   Help menu item -- see docs/atari-platform.md's "Atari retrofit"
   section for why this project treats wp_menu_tree[]'s OBJECT array as
   something to avoid restructuring without a strong reason). */
static wp_help_doc g_help_doc;
static wp_bool g_help_doc_loaded = WP_FALSE;
static wp_help_view_state g_help_view;
static wp_bool g_help_active = WP_FALSE;

/* "Current input style" -- the classic toggle-before-typing model (Ctrl+B,
   then subsequently typed characters come out bold) rather than restyling
   a selection, since this app still has no selection-scoped restyling for
   plain typing (Visual mode's d/y/c operate on selections; Format toggles
   still only ever affect what's typed NEXT). Reset to the document's own
   default on every load/replace (see replace_document) so a freshly
   opened file doesn't inherit whatever was toggled on for the previous
   one. Lives in g_ctx.style_flags / g_ctx.current_size_twips now (see
   above) -- this comment stays with the concept, not a specific global. */

/* Fixed cycle Font Size steps through, in twips (1 point = 20 twips):
   8/10/12/14/18/24/36pt -- the same kind of small fixed point-size list
   1980s word processors offered rather than a free-entry field (no
   numeric-entry dialog exists in this app). */
static const i32 g_font_sizes_twips[] = { 160, 200, 240, 280, 360, 480, 720 };
#define WP_FONT_SIZE_COUNT (sizeof(g_font_sizes_twips) / sizeof(g_font_sizes_twips[0]))

static const char g_sample_text[] =
    "This is " WP_APP_NAME ", the portable word processor engine, running on "
    "a real Atari ST under Hatari. Word wrap and on-screen rendering "
    "are driven entirely through the platform.h VDI metrics seam -- "
    "the engine itself has never heard of GEM.\n"
    "\n"
    "Press F1 at any time for the built-in manual -- it covers the "
    "editing keys, formatting, and everything else. The Help menu "
    "opens the same manual at Editing Keys or Format Keys directly. "
    "File > New (Ctrl+N) starts a fresh, empty document.\n";

/* Relayouts only what actually needs it: a paragraph whose layout was
   never built (layout == NULL), one the engine marked layout_dirty (any
   content edit -- edit.c sets it on every insert/delete), or every
   paragraph when the column itself changed (a real window resize, where
   nothing is dirty but every line must re-break).

   The dirty check is what makes calling this before EVERY paint cheap
   enough to be the correct default: wp_paragraph_relayout has no
   early-out of its own (it opens fonts, tokenizes and measures
   unconditionally -- see linebreak.c), so relayouting a clean document
   on each redraw would mean a full re-measure per keystroke on an 8MHz
   68000. Skipping clean paragraphs reduces the steady-state cost to one
   flag test each. */
static void relayout_document(i32 content_width_twips)
{
    /* The page's text column, or the window when that is narrower
       (pageview.h), relaid only where something changed; then the page
       breaks are marked. */
    g_content_width_twips = content_width_twips;
    (void)wp_pageview_relayout(&g_doc, content_width_twips);
}

/* Replaces the currently-open document (if any) with new_doc (already
   built and owned by the caller -- this function takes it over),
   resetting the cursor to its end and the undo journal to empty. Shared
   by every "load this as the whole document" path: startup and every
   Open format (plaintext via set_document_from_text below,
   RTF via do_file_open directly, since RTF import has its own error
   path that doesn't fit set_document_from_text's void-return shape). */
static void replace_document(wp_document *new_doc, i32 content_width_twips)
{
    /* The swap itself -- old document and journal freed, scheme reset,
       input style seeded, marked saved -- is the portable one every
       backend shares. What is left is native: the relayout, and this
       app's habit of putting the cursor at the end of what it loaded. */
    wp_action_replace_document(&g_ctx, new_doc);
    relayout_document(content_width_twips);
    (*wp_keymap_cursor(&g_ctx)) = wp_pos_doc_end(&g_doc);
}

static wp_bool set_document_from_text(const u8 *utf8, u32 len, i32 content_width_twips)
{
    wp_document new_doc;

    if (format_txt_import(utf8, len, &new_doc) != WP_OK) return WP_FALSE;
    replace_document(&new_doc, content_width_twips);
    return WP_TRUE;
}

static const char *g_start_file = NULL;

void app_shell_set_start_file(const char *path)
{
    g_start_file = path;
}

static void load_sample_document(i32 content_width_twips)
{
    set_document_from_text((const u8 *)g_sample_text, (u32)strlen(g_sample_text),
                            content_width_twips);
}

/* Paints every laid-out line from the viewport's top display line
   (g_ctx.view, viewport.h) down, from the window's work-area origin.
   Called once per damaged rectangle in redraw_window() -- correctness
   (not re-painting the whole document needlessly) relies on VDI
   clipping (vs_clip, already set by the caller) to crop each call, not
   on this function tracking rectangles itself. Lines above the view are
   walked and skipped; a line whose top has passed the work area's
   bottom stops the rest. */
/* The pure arithmetic behind paint_document's per-line alignment
   offset, pulled out into its own function so wp_atari_format_selfcheck
   can verify it against hand-computed values without needing a real
   window/VDI handle -- same reasoning as every other selfcheck's
   "hand-computed" bar (see wp_atari_layout_selfcheck). Returns a TWIPS
   offset to add to the line's normal (left-aligned) x origin; callers
   convert to pixels themselves since the twips<->px ratio is a metrics
   concern, not an alignment one. LEFT (and any unrecognized value)
   always returns 0. Never negative -- a line wider than the column
   (shouldn't happen; relayout guarantees lines fit) just draws at the
   left edge rather than off the window's left side. */
static i32 atari_align_offset_twips(u8 align, i32 content_width_twips, i32 line_width_twips)
{
    i32 extra_twips = content_width_twips - line_width_twips;

    if (extra_twips <= 0) return 0;
    if (align == WP_ALIGN_CENTER) return extra_twips / 2;
    if (align == WP_ALIGN_RIGHT) return extra_twips;
    return 0;
}

/* Caret width. 2px, not Mac's 3: ST Low is only 320px wide, so a caret
   is a visibly larger share of a character cell here than on a 512px
   Mac screen, and 2px still reads clearly at ST High's 640x400. */
#define WP_ATARI_CARET_W_PX 2

/* Byte-identical to platform/mac/app_shell.c's, platform/amiga/
   app_shell.c's and platform/dos/app_shell.c's -- a line owns a
   half-open (run, offset) range, and the cursor is on it when it falls
   inside. Four copies of eight lines is deliberate: it is the only
   piece of the caret logic that is NOT shared through
   wp_line_cursor_x_twips, because it needs no measuring at all. */
static wp_bool line_contains_pos(const wp_line *line, u32 run, u32 offset)
{
    if (run < line->start_run || run > line->end_run) return WP_FALSE;
    if (run == line->start_run && offset < line->start_offset) return WP_FALSE;
    if (run == line->end_run && offset > line->end_offset) return WP_FALSE;
    return WP_TRUE;
}

/* Paints a white strip, clipped by whatever vs_clip the caller set.
   Factored out because the repaint now clears in several small places
   instead of one big one -- see paint_document's own comment. */
static void fill_white_strip(VdiHdl vdi, i32 x, i32 y, i32 w, i32 h)
{
    short pxy[4];

    if (w <= 0 || h <= 0) return;
    pxy[0] = (short)x;
    pxy[1] = (short)y;
    pxy[2] = (short)(x + w - 1);
    pxy[3] = (short)(y + h - 1);
    vsf_interior(vdi, FIS_SOLID);
    vsf_color(vdi, G_WHITE);
    v_bar(vdi, pxy);
}

/* Inverts a strip: the selection highlight. XOR, so painting it is its
   own undo and a repaint over it needs nothing special; the perimeter
   is off so the bar's outline is not XORed a second time. */
static void atari_invert_rect(VdiHdl vdi, i32 x, i32 y, i32 w, i32 h)
{
    short pxy[4];

    if (w <= 0 || h <= 0) return;
    pxy[0] = (short)x;
    pxy[1] = (short)y;
    pxy[2] = (short)(x + w - 1);
    pxy[3] = (short)(y + h - 1);
    vswr_mode(vdi, MD_XOR);
    vsf_interior(vdi, FIS_SOLID);
    vsf_color(vdi, G_BLACK);
    vsf_perimeter(vdi, 0);
    v_bar(vdi, pxy);
    vswr_mode(vdi, MD_REPLACE);
}

/* CLEARS AS IT DRAWS, rather than being handed an already-blanked area.
   This is why: redraw_window used to blank the entire work area with one
   v_bar and then repaint every visible line on top. That is right for a
   real WM_REDRAW, but it also ran on EVERY KEYSTROKE, so deleting a
   single character blanked and repainted the whole window. On real
   hardware the result is a full-screen white flash per keypress --
   reported from a Falcon030 as "the update refresh when deleting
   characters... it is awful", and it is: the cost is not redrawing the
   text (a two-line document is nothing to redraw) but the whole-window
   white frame the eye sees in between.

   Clearing each line's own strip immediately before drawing that line
   keeps every white interval down to one line's height and one line's worth
   of time, so there is never a frame in which the document is missing.
   The strip spans the full width on purpose: it has to erase whatever
   the PREVIOUS contents of that line were, which after a delete is
   wider than what is about to be drawn.

   Everything below the last line still needs erasing in one go -- that
   is where lines that no longer exist used to be, and nothing draws
   over them. */
/* The line being drawn, placed for this screen (screenline.h); static,
   as it is 2 KB. */
static wp_screenline g_atari_sl;
static wp_screen_fonts g_atari_sfonts;

/* The overlay pass (atari_invert_range): when set, paint_document draws
   nothing and clears nothing -- it walks the visible lines as it always
   does and only inverts what of each lies in g_overlay_range. The
   highlight is XOR, so inverting the stretch between where a drag was
   and where it is now leaves the screen showing the new selection, at
   the cost of measuring the line or two the mouse moved over rather than
   repainting the window (a second on a TT, three on a Mega STE). */
static wp_bool g_overlay;
static wp_selection g_overlay_range;

static void paint_document(short window_handle, VdiHdl vdi, GRECT area, const short *clip)
{
    atari_gc gc;
    u16 sl_k = 0;   /* the next screenline word to look for */
    u32 si, pi, li;
    u32 flat = 0;   /* display-line index, the viewport's unit (viewport.h) */
    wp_paint_passes passes;
    u16 pass;
    i32 y_px = area.g_y;
    wp_line_walk walk;
    u32 top_page;
    plat_font *font = NULL;
    wp_cstyle cached_style = 0;
    wp_bool have_font = WP_FALSE;
    i32 own_ascent_tw = 0;   /* the run's face's ascent; its baseline is the line's */
    u16 run_flags = 0;
    u8 text_r = 0, text_g = 0, text_b = 0;
    wp_selection sel;
    wp_pos sel_from, sel_to;
    wp_bool have_sel, has_frames;

    wp_line_walk_start_view(&walk, area.g_y, &g_doc, g_ctx.view.top_line, atari_twips_to_px_y, &top_page);
    if (!g_ctx.doc_loaded) {
        fill_white_strip(vdi, area.g_x, area.g_y, area.g_w, area.g_h);
        return;
    }

    memset(&gc, 0, sizeof(gc));   /* every field, now and later */
    gc.vdi = vdi;
    gc.window_handle = window_handle;
    /* A picture is a blit, which vs_clip does not stop: it keeps to the
       caller's clip -- the redraw rectangle and the document area --
       itself, or one at the foot of the page lands on the status line. */
    gc.clip_on = 1;
    gc.clip[0] = clip[0]; gc.clip[1] = clip[1]; gc.clip[2] = clip[2]; gc.clip[3] = clip[3];
    have_sel = wp_keymap_selection(&g_ctx, &sel);
    /* A frame sits beside the text; a later line's strip, cleared
       behind it as each line is drawn, would wipe the frame away. With
       frames the area is cleared once, whole, instead. */
    has_frames = (wp_bool)(g_doc.frame_count > 1);
    if (has_frames && !g_overlay) fill_white_strip(vdi, area.g_x, area.g_y, area.g_w, area.g_h);

    /* Frames behind the text, the text, frames in front: one walk per
       stacking pass (pageview.h; a document without frames has one).
       The pass loop is not indented, to keep the walk below as it was. */
    wp_paint_passes_init(&g_doc, &passes);
    for (pass = 0; pass < passes.count; pass++) {
    if (pass > 0) {
        flat = 0;
        wp_line_walk_start_view(&walk, area.g_y, &g_doc, g_ctx.view.top_line, atari_twips_to_px_y, &top_page);
    }
    for (si = 0; si < g_doc.section_count; si++) {
        wp_section *sec = wp_document_section_get(&g_doc, si);

        for (pi = 0; pi < sec->para_count; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;
            const wp_para_style *pstyle = wp_document_pstyle_get(&g_doc, para->style);
            u8 align = (pstyle != NULL) ? pstyle->align : WP_ALIGN_LEFT;
            wp_bool is_cursor_para =
                ((*wp_keymap_cursor(&g_ctx)).section == si &&
                 (*wp_keymap_cursor(&g_ctx)).paragraph == pi) ? WP_TRUE : WP_FALSE;
            u32 cursor_line_index = 0;

            if (layout == NULL) continue;

            /* Which of this paragraph's display lines the cursor sits on.
               The last line is the fallback rather than the first: a
               cursor one past the final character (where it lands after
               every insertion) is outside every line's half-open range,
               and end-of-document is where it spends most of its time. */
            if (is_cursor_para && layout->line_count > 0) {
                cursor_line_index = layout->line_count - 1;
                for (li = 0; li < layout->line_count; li++) {
                    if (line_contains_pos(&layout->lines[li],
                                           (*wp_keymap_cursor(&g_ctx)).run,
                                           (*wp_keymap_cursor(&g_ctx)).offset)) {
                        cursor_line_index = li;
                        break;
                    }
                }
            }

            for (li = 0; li < layout->line_count; li++) {
                wp_line *line = &layout->lines[li];
                i32 x_px = area.g_x;
                i32 line_origin_px;
                i32 text_y_px, text_h_px;
                i32 extra_twips;
                wp_line_fragment_iter iter;
                wp_line_fragment frag;

                /* Scrolling: the lines above the view are walked, not
                   drawn, and y does not advance for them -- but a frame
                   on the top line's page is still drawn. */
                if (flat++ < g_ctx.view.top_line &&
                    !((line->flags & WP_LINE_FRAME) && line->page == top_page)) continue;
                if (walk.y > area.g_y + area.g_h) break;
                /* Where the line goes: the running y, or in a table its
                   row's top plus its place in the row (pageview.h). */
                y_px = wp_line_walk_next(&walk, line, atari_twips_to_px_y);
                /* Stacking (pageview.h): each pass draws only its own lines. */
                if (!wp_paint_in_pass(&g_doc, para, &passes, pass)) continue;
                /* A frame line outside the view is not drawn: it may sit
                   above the text, under the bar, or below it. */
                if ((line->flags & WP_LINE_FRAME) &&
                    (y_px < area.g_y || y_px > area.g_y + area.g_h)) continue;

                if (g_overlay) {
                    /* Only the overlay range's part of this line, placed
                       exactly as the highlight below places it. */
                    if (para->kind != (u8)WP_PARA_IMAGE &&
                        wp_selspan_for_line(g_overlay_range, si, pi, line, &sel_from, &sel_to)) {
                        i32 ox = area.g_x + atari_twips_to_px_x(line->cell_x0 + line->x_twips);
                        i32 ex = wp_justify_space_extra_twips(&g_doc, para, line, align,
                                                              (wp_bool)(li == layout->line_count - 1),
                                                              line->avail_twips);
                        i32 hx0, hx1;

                        wp_screenline_build(&g_atari_sl, &g_doc, para, line, align, ex,
                                            wp_screenline_measure_screen, &g_atari_sfonts);
                        hx0 = ox + atari_twips_to_px_x(wp_screenline_x(&g_atari_sl,
                            wp_line_cursor_x_twips(&g_doc, para, line, sel_from.run, sel_from.offset, ex)));
                        hx1 = ox + atari_twips_to_px_x(wp_screenline_x(&g_atari_sl,
                            wp_line_cursor_x_twips(&g_doc, para, line, sel_to.run, sel_to.offset, ex)));
                        atari_invert_rect(vdi, hx0, y_px + atari_twips_to_px_y(line->text_top_twips),
                                          hx1 - hx0, atari_twips_to_px_y(line->text_height_twips));
                    }
                    continue;
                }

                /* Erase this line's strip right before drawing it (see
                   this function's own comment). Full width, because the
                   text being replaced may have been longer than the text
                   about to be drawn -- a delete is exactly that case. A
                   table row is cleared once, whole, at its first line,
                   and its cells' borders drawn there; its other lines
                   would wipe the cells beside them. */
                if (line->flags & WP_LINE_ROW_FIRST) {
                    i32 row_px = wp_table_row_extent(sec, pi, atari_twips_to_px_y);
                    if (!has_frames) fill_white_strip(vdi, area.g_x, y_px, area.g_w, row_px);
                    wp_border_draw_row((plat_gc *)&gc, wp_document_trow_get(&g_doc, para->trow),
                                       atari_px_to_twips_y(row_px),
                                       (wp_bool)(pi > 0 && sec->paras[pi - 1].trow != 0 && flat > g_ctx.view.top_line + 1),
                                       area.g_x, y_px,
                                       atari_twips_to_px_x, atari_twips_to_px_y,
                                       area.g_x, area.g_x + area.g_w);
                } else if (line->cell_x1 == 0 && !has_frames) {
                    fill_white_strip(vdi, area.g_x, y_px, area.g_w,
                                      atari_twips_to_px_y(line->height_twips));
                }
                if (line->page_start && line->page > 0) {
                    wp_pageview_draw_break((plat_gc *)&gc, area.g_x, y_px, area.g_w);
                }
                {   /* the paragraph's border and shading, under its text */
                    wp_border_slice bs;
                    if (wp_line_border_slice(&g_doc, para, line, (wp_bool)(li == 0),
                                             (wp_bool)(li == layout->line_count - 1),
                                             layout->wrap_twips, &bs)) {
                        wp_border_draw_slice((plat_gc *)&gc, &bs,
                                             area.g_x + atari_twips_to_px_x(line->cell_x0), y_px,
                                             atari_twips_to_px_x, atari_twips_to_px_y,
                                             area.g_x, area.g_x + area.g_w);
                    }
                }

                /* Alignment never changes where lines BREAK (both engine
                   relayout and this paint pass use the same
                   g_content_width_twips column), only where each already-
                   broken line starts drawing -- a pure paint-time x
                   offset, no engine/layout change needed. JUSTIFY
                   resolves to 0 here (left start) same as LEFT -- correct,
                   since justify only redistributes slack BETWEEN words,
                   via the per-fragment walk below (T13.2). */
                /* Where the line starts -- indent and alignment -- is
                   the layout's (wp_line.x_twips), so every backend
                   places it identically; this used to re-derive the
                   alignment here against the full column, ignoring the
                   paragraph's indents. */
                x_px += atari_twips_to_px_x(line->cell_x0 + line->x_twips);
                line_origin_px = x_px;   /* the fragment walk below advances x_px past it */
                text_y_px = y_px + atari_twips_to_px_y(line->text_top_twips);
                text_h_px = atari_twips_to_px_y(line->text_height_twips);

                /* M15 T15.6: an image paragraph's single line has no run
                   bytes to fragment (wp_line_next_fragment already returns
                   WP_FALSE for it, per justify.c's own kind-guard) -- paint
                   its real indexed-bitmap content (read back from blob_path
                   on demand, per services/spell.c's own "stream from disk,
                   don't load the model whole" precedent) and move straight
                   to the next line, skipping the fragment-walk/font-cache
                   logic below entirely. Falls back to a solid palette[0]
                   rect if the cache file can't be read, or if this VDI
                   device has no spare palette register for image content
                   (see plat_draw_image's own comment in draw_atari.c),
                   rather than drawing nothing at all. */
                if (para->kind == (u8)WP_PARA_IMAGE) {
                    const wp_image_desc *img = wp_document_image_get(&g_doc, para->image);

                    if (img != NULL && WP_IMAGE_IS_DRAWING(img)) {
                        /* A drawing, at this screen's own resolution. */
                        (void)wp_paint_drawing((plat_gc *)&gc, &g_doc, img, x_px, text_y_px,
                                               atari_twips_to_px_x(line->width_twips), text_h_px);
                    } else if (img != NULL && img->palette_count > 0) {
                        i32 w_px = atari_twips_to_px_x(line->width_twips);
                        i32 h_px = text_h_px;   /* the picture, not its spacing */
                        wp_bool drew_real = WP_FALSE;

                        if (img->blob_path.length > 0 && img->blob_path.length < 256) {
                            char ipath[256];
                            const u8 *span_bytes = wp_strpool_get(&g_doc.strings, img->blob_path);
                            plat_file *imgf;

                            memcpy(ipath, span_bytes, img->blob_path.length);
                            ipath[img->blob_path.length] = '\0';

                            if (plat_file_open(ipath, PLAT_FILE_READ, &imgf) == WP_OK) {
                                u32 row_bytes = ((u32)img->width_px + 1u) / 2u;
                                u32 packed_len = row_bytes * (u32)img->height_px;
                                u8 *ipixels = (u8 *)mem_alloc(packed_len);

                                if (ipixels != NULL) {
                                    u32 read_len;
                                    if (plat_file_read(imgf, ipixels, packed_len, &read_len) == WP_OK &&
                                        read_len == packed_len) {
                                        if (plat_draw_image((plat_gc *)&gc, x_px, text_y_px, w_px, h_px,
                                                             ipixels, img->width_px, img->height_px,
                                                             img->palette, img->palette_count) == WP_OK) {
                                            drew_real = WP_TRUE;
                                        }
                                    }
                                    mem_free(ipixels);
                                }
                                plat_file_close(imgf);
                            }
                        }

                        if (!drew_real) {
                            plat_fill_rect((plat_gc *)&gc, x_px, text_y_px, w_px, h_px,
                                           img->palette[0][0], img->palette[0][1], img->palette[0][2]);
                        }
                    }
                    continue;
                }

                extra_twips = wp_justify_space_extra_twips(
                    &g_doc, para, line, align, (wp_bool)(li == layout->line_count - 1),
                    line->avail_twips);
                /* Where the words go on this screen (screenline.h). */
                wp_screenline_build(&g_atari_sl, &g_doc, para, line, align, extra_twips,
                                    wp_screenline_measure_screen, &g_atari_sfonts);
                sl_k = 0;

                wp_line_fragment_iter_init(&iter, line);
                while (wp_line_next_fragment(&g_doc, para, line, &iter, &frag)) {
                    wp_run *run = wp_paragraph_run_get(para, (u16)frag.run_index);
                    const u8 *bytes;
                    u32 frag_len = frag.byte_end - frag.byte_start;
                    i32 frag_width_twips = 0;

                    /* The layout is rebuilt from the current runs before
                       any paint, so an out-of-range run index should be
                       impossible here -- but this used to dereference the
                       result unchecked, which turned any future
                       stale-layout regression into a wild read rather than
                       a visibly wrong glyph. Cheap insurance on the one
                       path that walks engine-supplied indices. */
                    /* A tab is never drawn: it moves x to where the
                       layout's tab stop put the next text. */
                    if (frag.is_tab) {
                        /* Its leader (M30 T30.5), in the face of the text before it. */
                        if (frag.leader != (u8)WP_LEADER_NONE && font != NULL) {
                            u8 ch = wp_tab_leader_char(frag.leader);
                            i32 cw = 0, start = 0;
                            u32 n = 0;
                            const u8 *fill;
                            cw = wp_dev_leader_char_twips(font, ch);
                            fill = wp_tab_leader_fill(frag.leader, frag.tab_twips, cw, &n, &start);
                            if (fill != NULL)
                                wp_dev_text((plat_gc *)&gc, font, NULL, NULL, x_px + atari_twips_to_px_x(start),
                                            text_y_px + atari_twips_to_px_y(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                            atari_twips_to_px_x((i32)n * cw), 0, fill, n, text_r, text_g, text_b);
                        }
                        x_px += atari_twips_to_px_x(frag.tab_twips);
                        continue;
                    }
                    if (run == NULL) continue;
                    bytes = wp_strpool_get(&g_doc.strings, run->text);
                    if (bytes == NULL) continue;

                    if (!have_font || run->style != cached_style) {
                        const wp_char_style *cs = wp_document_cstyle_get(&g_doc, run->style);

                        if (cs != NULL) {
                            plat_font_metrics fm;

                            /* Clear `font` between the close and the open:
                               plat_font_open does NOT write *out when it
                               fails (WP_NOMEM), so leaving the old value in
                               place made plat_font_metrics_get read freed
                               memory and the plat_font_close after this loop
                               free the same block twice. Same fix applied to
                               all four backends. */
                            if (font != NULL) {
                                plat_font_close(font);
                                font = NULL;
                            }
                            have_font = WP_FALSE;
                            if (wp_cstyle_font_open(&g_doc, cs, &font) == WP_OK &&
                                plat_font_metrics_get(font, &fm) == WP_OK) {
                                own_ascent_tw = fm.ascent;
                                run_flags = cs->flags;
                                cached_style = run->style;
                                have_font = WP_TRUE;
                                /* The run's colour travels with its font:
                                   saved and written by RTF, never drawn
                                   until now. */
                                text_r = cs->color_r;
                                text_g = cs->color_g;
                                text_b = cs->color_b;
                            } else {
                                font = NULL;
                            }
                        }
                    }

                    if (frag_len == 0 || font == NULL) continue;

                    plat_measure_text(font, bytes + frag.byte_start, frag_len, &frag_width_twips);

                    if (!frag.is_space) {
                        /* The word held to its laid-out width (devout.h),
                           where screenline placed it. */
                        const wp_screen_word *sw = wp_screenline_word(&g_atari_sl, &sl_k,
                                                                      frag.run_index, frag.byte_start);
                        i32 ink_tw = sw != NULL ? sw->ink_full : wp_dev_ink_twips(font, bytes + frag.byte_start, frag_len);
                        g_atari_painted_frags++;
                        wp_dev_text_fit((plat_gc *)&gc, font, NULL, NULL,
                                        sw != NULL ? line_origin_px + atari_twips_to_px_x(sw->screen_x) : x_px,
                                        text_y_px + atari_twips_to_px_y(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                        atari_twips_to_px_x(frag_width_twips), 0, ink_tw >= 0 ? atari_twips_to_px_x(ink_tw) : 0,
                                        bytes + frag.byte_start, frag_len, text_r, text_g, text_b);
                    }

                    x_px += atari_twips_to_px_x(frag_width_twips);
                    if (frag.is_space) x_px += atari_twips_to_px_x(extra_twips);
                }

                /* T162: this backend drew NO caret at all -- it rendered
                   the document and the vi-mode status bar and left the
                   cursor entirely invisible, on the one target that gets
                   the most real interactive testing (and the 1MB
                   baseline, CLAUDE.md rule 5). Beyond the obvious "you
                   cannot see where typed text will land", it meant every
                   cursor-related defect here was structurally invisible
                   to screenshot verification, which is how T144's menu
                   bug and T157's caret bug were both actually caught.

                   Column via the shared, host-tested wp_line_cursor_x_
                   twips (engine/src/justify.c), fed the same extra_twips
                   the fragment walk above used, so a JUSTIFY line's
                   stretched gaps count identically in both.

                   Height comes from the LINE's own height_twips, not
                   a run's ascent, which is carried across loop iterations
                   from whichever run last opened a font, so on an empty
                   paragraph (a blank line, or a brand-new document)
                   nothing in the fragment walk ever sets it and the
                   caret would collapse to a stub. The line box is also
                   simply the more honest thing for a caret to span.

                   Drawn through plat_fill_rect rather than a raw
                   vsf_color/v_bar pair so it goes through the same
                   colour abstraction as every other fill (the image
                   fallback above uses it too); black resolves via
                   rgb_to_vdi_color's own 384 threshold. Nothing extra is
                   needed for the AES: redraw_window already brackets
                   this whole call in wind_update/graf_mouse(M_OFF) -- a
                   caret drawn outside that bracket would corrupt the
                   save-under buffer (see redraw_window's own comment). */
                if (is_cursor_para && li == cursor_line_index) {
                    i32 caret_x_px = line_origin_px + atari_twips_to_px_x(
                        wp_screenline_x(&g_atari_sl, wp_line_cursor_x_twips(&g_doc, para, line,
                                                (*wp_keymap_cursor(&g_ctx)).run,
                                                (*wp_keymap_cursor(&g_ctx)).offset,
                                                extra_twips)));
                    i32 caret_h_px = text_h_px;

                    if (caret_h_px < 1) caret_h_px = 1;
                    plat_fill_rect((plat_gc *)&gc, caret_x_px, text_y_px,
                                    WP_ATARI_CARET_W_PX, caret_h_px, 0, 0, 0);
                }

                /* The selection, inverted over this line's selected
                   part (selspan.h): measured with the same
                   wp_line_cursor_x_twips the caret uses, so the two
                   agree to the pixel. After the caret, so a caret
                   inside the selection shows white on black rather
                   than vanishing. */
                if (have_sel && wp_selspan_for_line(sel, si, pi, line, &sel_from, &sel_to)) {
                    i32 hx0 = line_origin_px + atari_twips_to_px_x(wp_screenline_x(&g_atari_sl,
                        wp_line_cursor_x_twips(&g_doc, para, line, sel_from.run, sel_from.offset, extra_twips)));
                    i32 hx1 = line_origin_px + atari_twips_to_px_x(wp_screenline_x(&g_atari_sl,
                        wp_line_cursor_x_twips(&g_doc, para, line, sel_to.run, sel_to.offset, extra_twips)));

                    atari_invert_rect(vdi, hx0, text_y_px, hx1 - hx0, text_h_px);
                }

            }
        }
    }
    }   /* the stacking passes */

    /* Below the last line: where deleted lines used to be. Nothing in
       the loop above draws here, so without this a document that got
       shorter would keep showing its own ghost. */
    y_px = wp_line_walk_end(&walk);
    if (!g_overlay) fill_white_strip(vdi, area.g_x, y_px, area.g_w,
                                     (area.g_y + area.g_h) - y_px);

    if (font != NULL) plat_font_close(font);
    wp_screen_fonts_close(&g_atari_sfonts);
}

/* Format menu actions (Font Size +/-, Alignment Left/Center/Right).
   Neither touches document content directly -- each only changes "what
   happens to text typed/laid out from here on" (size) or restyles the
   paragraph at the cursor (alignment), so neither needs an undo-journal
   entry (consistent with this app's existing scope: undo covers content
   edits, not view/formatting state -- see docs/editing.md). A repaint is
   the caller's job (matches every other action in this file).

   M8.5: Bold/Italic/Underline moved to platform/common/actions.c's
   registry (act_format_bold/italic/underline) -- both the Format menu
   items and the Ctrl+B/I/U keyboard shortcuts now call
   wp_action_find(...)->handler(&g_ctx) instead of a local
   toggle_style_flag, so there is exactly one place, not two, that knows
   "toggling a style flag is ctx->style_flags ^= flag". Font Size and
   Alignment stay as these local direct-set functions for the MENU path
   specifically (Size +/-, Align Left/Center/Right) -- the registry's own
   WP_ACT_FORMAT_SIZE/FORMAT_ALIGN actions open a real plat_dialog_choice
   picker instead (see actions.c), a real, deliberate UX difference from
   "set directly" that this pass intentionally does NOT also carry over
   to the existing five Format menu items: doing so would mean removing
   items from wp_menu_tree's hand-built OBJECT array, exactly the kind
   of menu-tree index-arithmetic surgery that has twice caused real,
   silent regressions on other TOS/EmuTOS versions (see
   app_shell_internal.h's own account, and docs/atari-platform.md) --
   not worth the risk for a cosmetic menu simplification. The two
   keyboard shortcuts (Ctrl+]/Ctrl+L) DO get the new dialog-based
   behavior (see wp_dispatch_key below), since that only changes a
   dispatch table, not the OBJECT tree. */

static void change_font_size(int delta_steps)
{
    unsigned int i;

    if (!g_ctx.doc_loaded) return;

    for (i = 0; i < WP_FONT_SIZE_COUNT; i++) {
        if (g_font_sizes_twips[i] == g_ctx.current_size_twips) {
            int next = (int)i + delta_steps;
            if (next < 0) next = 0;
            if (next >= (int)WP_FONT_SIZE_COUNT) next = (int)WP_FONT_SIZE_COUNT - 1;
            g_ctx.current_size_twips = g_font_sizes_twips[next];
            wp_action_arm_input_style(&g_ctx);
            return;
        }
    }
    /* Current size isn't one of the fixed steps (e.g. a size set by an
       imported RTF's own \fs value) -- snap to the nearest step rather
       than doing nothing. */
    g_ctx.current_size_twips = g_font_sizes_twips[delta_steps > 0 ? WP_FONT_SIZE_COUNT - 1 : 0];
    wp_action_arm_input_style(&g_ctx);
}

/* Applies to the paragraph (*wp_keymap_cursor(&g_ctx)) is currently in -- vi-mode
   motions move that cursor now (M8.5), but "alignment always applies to
   the CURRENT paragraph, not a selection" is unchanged from before vi-
   mode existed (Visual mode's own selection doesn't have an alignment
   operator -- see docs/vimode.md's "Explicitly Deferred" section).
   Unlike character style, this doesn't need find_or_add's
   "seed new text" trick -- it directly restyles the EXISTING paragraph,
   which is what "align this paragraph" means. Alignment never changes
   line-break points (same content width either way), so no relayout is
   needed -- only a repaint, done by the caller, picks it up. */
static void apply_alignment(u8 align)
{
    wp_section *sec;
    wp_paragraph *para;
    const wp_para_style *cur;
    wp_para_style style;
    wp_pstyle handle;

    if (!g_ctx.doc_loaded) return;

    sec = wp_document_section_get(&g_doc, (*wp_keymap_cursor(&g_ctx)).section);
    para = wp_section_paragraph_get(sec, (*wp_keymap_cursor(&g_ctx)).paragraph);
    cur = wp_document_pstyle_get(&g_doc, para->style);
    style = *cur;
    style.align = align;

    /* Not journaled, so it marks the document modified itself -- but
       only for a real change, or picking the alignment it already has
       would make Quit ask about work that does not exist. */
    if (wp_document_pstyle_find_or_add(&g_doc, &style, &handle) == WP_OK &&
        handle != para->style) {
        wp_paragraph_pstyle_set(para, handle);
        wp_document_mark_modified(&g_doc);
    }
}

/* fsel_input() rewrites `path`'s directory portion in place but keeps
   the trailing wildcard pattern (e.g. "C:\*.TXT" stays as typed unless
   the user navigates) -- truncate at the last backslash to recover just
   the directory, then append the chosen filename ourselves. Classic GEM
   convention: `path` needs a real wildcard pattern on entry, `fname`
   holds the selected 8.3 filename on a successful return. */
static wp_bool run_file_selector(char *path_inout, char *fname_inout, char *full_out, u32 full_cap)
{
    short button;
    int i, cut = -1;

    if (fsel_input(path_inout, fname_inout, &button) == 0) return WP_FALSE;
    if (button != FSEL_OK || fname_inout[0] == '\0') return WP_FALSE;

    for (i = 0; path_inout[i] != '\0'; i++) {
        if (path_inout[i] == '\\') cut = i;
    }
    if (cut < 0) return WP_FALSE;
    path_inout[cut + 1] = '\0';

    if (strlen(path_inout) + strlen(fname_inout) + 1 > full_cap) return WP_FALSE;
    strcpy(full_out, path_inout);
    strcat(full_out, fname_inout);
    return WP_TRUE;
}

/* Case-insensitive "does path end with suffix" (suffix normally a
   dotted extension like ".RTF"). Used to pick RTF vs plaintext
   import/export by filename rather than adding a format-choice control
   to the file selector -- fsel_input() has no such control, and typing
   a different extension into its filename field is the standard classic-
   GEM way an app distinguishes formats at Open/Save (the file selector
   itself is format-blind). */
static wp_bool str_ends_with_ci(const char *s, const char *suffix)
{
    u32 slen = (u32)strlen(s);
    u32 suflen = (u32)strlen(suffix);
    u32 i;

    if (slen < suflen) return WP_FALSE;
    for (i = 0; i < suflen; i++) {
        char a = s[slen - suflen + i];
        char b = suffix[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b) return WP_FALSE;
    }
    return WP_TRUE;
}

/* 9600 with no flow control is the deliberately conservative default: it
   is what the 1MB plain-TOS baseline (CLAUDE.md rule 5) can keep up with
   through a polled BIOS AUX device, and it assumes nothing about the
   cable beyond TX/RX/GND. It is a DEFAULT, not a ceiling -- Rsconf()
   itself tops out at 19200 (transport_atari.c documents why), and a
   machine with a properly wired RTS/CTS cable can ask for handshaking:

       -DWP_ATARI_OFFLOAD_ENDPOINT='"serial:aux:19200:hard"'

   Both ends must agree out of band; there is no baud negotiation in the
   protocol (docs/atari-platform.md). The gateway is told the same thing
   with --serial-baud and --serial-flow, so the line above pairs with:

       whisper_gateway.py --serial-rx=/dev/ttyAMA0 --serial-tx=/dev/ttyAMA0
                          --serial-baud=19200 --serial-flow=rtscts

   A flow-control mismatch is the one to watch for: asking the ST for
   `hard` while the gateway leaves RTS/CTS off means nothing ever asserts
   RTS, Bcostat() never reports ready, and every write times out. Neither
   end can tell that apart from a dead cable. */
#ifndef WP_ATARI_OFFLOAD_ENDPOINT
#define WP_ATARI_OFFLOAD_ENDPOINT "serial:aux:9600"
#endif
/* This machine's name on the Pi's document store (T21.6) when Settings
   names none: gem4xe's build is a different machine from an ST's. */
#ifdef GEM4XE_APP_GEM_H
#define WP_ATARI_MACHINE_NAME "XE"
#else
#define WP_ATARI_MACHINE_NAME "ST"
#endif
/* The link is the writer's to set now (Settings), so the alert names
   where, not one endpoint. */
#define WP_ATARI_NO_OFFLOAD "[No offload device available.|Check the offload link|in Settings.][ OK ]"

static wp_bool g_offload_init_attempted = WP_FALSE;

/* Tries offload_init() exactly ONCE, lazily, on first use (same pattern
   as get_spell_dict() above) -- an unattached/absent device fails within
   OFFLOAD_CONNECT_TIMEOUT_MS + OFFLOAD_HANDSHAKE_TIMEOUT_MS
   (engine/src/offload_client.c: 2s + 2s), a bounded, one-time cost, not
   a multi-second stall on every single offload-backed action thereafter
   (Thesaurus, Grammar Check, Chat, Insert Image). The shared file flow
   reaches it through g_ctx.ensure_offload for ODT/PDF; see actions.h. */
/* How layout measures, as the config chose it (pageview.h's
   wp_pageview_metrics); a GDOS printout sets it aside while it prints. */
static u8 g_metrics_pref = WP_METRICS_PAPER;

#ifndef GEM4XE_APP_GEM_H
/* GEMDOS's printer status (Cprnos): -1 when PRN: will take a character.
   With nothing on the Centronics port TOS would otherwise wait on every
   byte of a printout, and the program looks hung -- found printing on a
   MiSTer ST core, whose printer port goes nowhere. */
static wp_bool atari_printer_ready(void)
{
    return (wp_bool)(Cprnos() != 0);
}

/* GDOS's printer: the VDI workstation ASSIGN.SYS gives device 21, the
   first printer, the way GEM applications have always found it. */
#define ATARI_GDOS_PRINTER 21

/* A page is drawn: print it (v_updwk) and start the next (v_clrwk). */
static wp_status gdos_end_page(void *user)
{
    VdiHdl h = *(VdiHdl *)user;

    v_updwk(h);
    v_clrwk(h);
    return WP_OK;
}

/* Whether the GDOS printing a picture takes a raster copy (vrt_cpyfm).
   NVDI's own GDOS does; SpeedoGDOS's FX80 driver prints nothing for one,
   and then a picture goes to paper as runs of filled bars -- the same
   pixels, but under NVDI the copy printed a 3 x 1.5 inch picture at
   300 dpi in a tenth of the time. NVDI's cookie is the test, because
   NVDI brings its own GDOS. Its FSMC cookie cannot tell them apart:
   NVDI points it at '_SPD' too, imitating SpeedoGDOS. Not covered: NVDI
   with its GDOS switched off in favour of SpeedoGDOS, where a picture
   could print blank (docs/milestones.md, T16.0). */
static wp_bool atari_gdos_takes_raster_copy(void)
{
    long nvdi;

    return (wp_bool)(Getcookie(C_NVDI, &nvdi) == C_FOUND);
}

/* File > Print on GDOS's printer (wp_app_ctx.print_pages): the printer
   workstation opened with its fonts, the document measured and laid out
   for it and drawn page by page (pageprint.h), then measuring handed
   back to the screen, whose next paint lays the document out again.
   SpeedoGDOS prints as it goes; NVDI hands each page to its spooler. */
static wp_status atari_print_pages(wp_app_ctx *ctx, u32 *pages_out)
{
    short work_in[16];
    short work_out[57];
    VdiHdl h = 0;
    short i, faces;
    atari_gc gc;
    wp_page_device dev;
    wp_status st;

    *pages_out = 0;
    for (i = 0; i < 16; i++) work_in[i] = 0;   /* 11 on: paper and output file, the driver's own */
    for (i = 1; i < 10; i++) work_in[i] = 1;
    work_in[0] = ATARI_GDOS_PRINTER;
    work_in[10] = 2;                            /* raster coordinates */
    graf_mouse(BUSYBEE, NULL);
    v_opnwk(work_in, &h, work_out);
    if (h <= 0) {
        graf_mouse(ARROW, NULL);
        wp_action_tell(ctx, "GDOS has no printer (device 21 in ASSIGN.SYS)");
        return WP_ERR;
    }
    faces = (short)(work_out[10] + vst_load_fonts(h, 0));
    if (atari_metrics_printer(h, work_out, faces) != WP_OK) {
        vst_unload_fonts(h, 0);
        v_clswk(h);
        graf_mouse(ARROW, NULL);
        wp_action_tell(ctx, "The GDOS printer didn't say its resolution");
        return WP_ERR;
    }
    memset(&gc, 0, sizeof(gc));
    gc.vdi = h;
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&gc;
    dev.x_px = atari_twips_to_px_x;
    dev.y_px = atari_twips_to_px_y;
    dev.device_w_px = (i32)work_out[0] + 1;
    dev.device_h_px = (i32)work_out[1] + 1;
    /* A picture, and the Greek the backend draws itself, are raster
       copies where the GDOS prints them, else runs of bars. */
    gc.mono_by_runs = (short)!atari_gdos_takes_raster_copy();
    /* SpeedoGDOS's FX80 driver writes to address 0 on v_fillarea (under
       Hatari, 2026-11-10 -- the November wide-line crash was likely the
       same fill): polygons go to it a row at a time, as v_bar. */
    gc.polys_by_spans = (short)!atari_gdos_takes_raster_copy();
    dev.end_page = gdos_end_page;
    dev.user = &h;
    dev.booklet = ctx->print_booklet;
    /* GDOS's printer prints in its own fonts, so the page is measured in
       them: paper metrics (Times' widths) laid a heading out for a
       narrower face than SpeedoGDOS's, and its words printed run into
       each other ("ADVENTURER'RECORD"). wp_pageprint lays every line
       out again before and after, so the screen gets its own back. */
    wp_pageview_metrics(WP_METRICS_SCREEN);
    st = wp_pageprint(ctx->doc, &dev, pages_out);
    wp_pageview_metrics(g_metrics_pref);
    atari_metrics_screen();
    vst_unload_fonts(h, 0);
    v_clswk(h);
    graf_mouse(ARROW, NULL);
    if (st == WP_RANGE) {
        wp_action_tell(ctx, "A booklet's sheet is two pages wide: use a landscape GDOS printer");
    } else if (st != WP_OK) {
        wp_action_tell(ctx, "The GDOS printer stopped");
    }
    return st;
}
#endif

static wp_bool ensure_offload(void)
{
    /* offload_retry: Settings changed the link, so connect again. */
    if (!g_offload_init_attempted || g_ctx.offload_retry) {
        g_offload_init_attempted = WP_TRUE;
        g_ctx.offload_retry = WP_FALSE;
        offload_init(wp_settings_offload(&g_ctx)); /* result read back via offload_available() */
    }
    return offload_available();
}

/* Defined below, beside the image cache-path helper it depends on. */
static void atari_image_sink_init(wp_image_sink *sink);

static short g_window_handle = -1; /* the document window, for its title */
static VdiHdl g_window_vdi;          /* its drawing handle, for atari_repaint */

/* Where RetroWP lives: "X:\FOLDER\", the drive and folder it was started
   in (the desktop makes the program's folder current), read once before
   anything changes it. Its configuration, dictionary and recovery file
   are kept there, as an ST program's .CFG and .INF always were. It used
   to be C:\ for all of them, and a floppy-only ST -- the 1 MB baseline --
   has no C:. Static, not on the stack: on gem4xe the stack is the near
   pool's. */
static char g_home[128];
static char g_home_probe[128];

static void atari_home_init(void)
{
    short d = (short)Dgetdrv();
    u32 n;

    if (d < 0 || d > 25) d = 0;
    g_home_probe[0] = '\0';
    if (Dgetpath(g_home_probe, 0) != 0) g_home_probe[0] = '\0';   /* 0: the current drive */
    g_home_probe[sizeof(g_home_probe) - 1] = '\0';
    g_home[0] = (char)('A' + d);
    g_home[1] = ':';
    g_home[2] = '\0';
    n = (u32)strlen(g_home_probe);
    if (n + 4 >= sizeof(g_home)) n = 0;                 /* too deep: the root */
    if (n > 0 && g_home_probe[0] != '\\') strcat(g_home, "\\");
    if (n > 0) strcat(g_home, g_home_probe);
    n = (u32)strlen(g_home);
    if (g_home[n - 1] != '\\') strcat(g_home, "\\");
}

/* home + name into out (cap bytes); "" when it will not fit. */
static void atari_home_file(char *out, u32 cap, const char *name)
{
    if (strlen(g_home) + strlen(name) + 1 > cap) {
        out[0] = '\0';
        return;
    }
    strcpy(out, g_home);
    strcat(out, name);
}

/* A file RetroWP reads (configuration, dictionary): beside the program,
   or -- for an install from before they moved there -- in C:\, where
   there is a C:. Written files always go beside the program. */
static void atari_find_file(char *out, u32 cap, const char *name)
{
    wp_bool there = WP_FALSE;

    atari_home_file(out, cap, name);
    if (plat_file_exists(out, &there) == WP_OK && there) return;
#ifndef GEM4XE_APP_GEM_H
    if ((Drvmap() & 4L) != 0 && strlen(name) + 4 <= cap) {
        char old[48];
        strcpy(old, "C:\\");
        strncat(old, name, sizeof(old) - 4);
        if (plat_file_exists(old, &there) == WP_OK && there) {
            strcpy(out, old);
            return;
        }
    }
#endif
    atari_home_file(out, cap, name);
}

/* The selector's starting folder and name: the document's own, so Save As
   offers where it came from; otherwise RetroWP's folder. path must hold
   128, fname 16 (an 8.3 name). */
static void atari_picker_start(const wp_app_ctx *ctx, char *path, char *fname, const char *new_name)
{
    const char *doc = ctx->doc_path;
    u32 n = (u32)strlen(doc), cut = 0, i;

    for (i = 0; i < n; i++) {
        if (doc[i] == '\\' || doc[i] == ':') cut = i + 1;
    }
    if (n > 0 && cut > 0 && cut + 4 < 128 && n - cut < 13) {
        memcpy(path, doc, cut);
        strcpy(path + cut, "*.*");
        strcpy(fname, doc + cut);
        return;
    }
    n = (u32)strlen(ctx->settings.docdir);
    if (n > 0 && n + 5 < 128) {                /* Settings' documents folder */
        strcpy(path, ctx->settings.docdir);
        if (path[n - 1] != '\\' && path[n - 1] != ':') strcat(path, "\\");
        strcat(path, "*.*");
    } else if (strlen(g_home) + 4 < 128) {
        strcpy(path, g_home);
        strcat(path, "*.*");
    } else {
        strcpy(path, "A:\\*.*");
    }
    strcpy(fname, new_name);
}

/* fsel_input, in the shape the shared file flow wants. */
static wp_bool atari_pick_path(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    char path[128];
    char fname[16];

    /* "*.*" (not "*.TXT") so RTF/ODT files are visible too. */
    atari_picker_start(ctx, path, fname, save ? "UNTITLED.TXT" : "");
    if (!save) fname[0] = '\0';
    return run_file_selector(path, fname, out, cap);
}

/* The window title carries the document's name, so the writer knows
   where Save will go, and a '*' while there are unsaved changes (T21.1).
   Set only when it changed (wind_set redraws). The AES keeps the
   pointer, so `title` is static and only rewritten when it changes. */
static void atari_show_document_name(void)
{
    static char title[WP_APP_NAME_LEN + 3 + 40];   /* name, " - ", the document's */
    char name[40];
    char want[WP_APP_NAME_LEN + 3 + 40];

    if (g_window_handle < 0) return;
    wp_action_title_name(&g_ctx, name, sizeof(name));
    strcpy(want, WP_APP_NAME);
    if (name[0] != '\0') {
        strcat(want, " - ");
        strcat(want, name);
    }
    if (strcmp(title, want) == 0) return;
    strcpy(title, want);
    wind_set_str(g_window_handle, WF_NAME, title);
}

static void do_file_open(void)
{
    char fullpath[WP_APP_PATH_MAX];
    wp_image_sink sink;

    /* Open from Pi (T21.6): the shared flow, which picks from the Pi's
       store instead of the selector, and asks its own unsaved-changes
       question. */
    if (g_ctx.from_pi) {
        atari_image_sink_init(&sink);
        (void)wp_action_file_open(&g_ctx, atari_pick_path, &sink);
        return;
    }

    /* Opening replaces the whole document, so it asks before discarding
       unsaved work -- BEFORE the file picker, so the writer is not made
       to choose a file and only then told they cannot have it. */
    if (!wp_docs_ask(&g_ctx)) return;

    /* An ex command may already have named the file (":e foo"); then no
       picker. The format -- WordStar by content, RTF, Markdown and ODT
       (through the gateway) by name, plain text otherwise -- is the
       shared loader's business (actions.c); it is handed this backend's
       image sink so RTF pictures land in the cache. */
    if (!wp_keymap_take_pending_path(fullpath, (u32)sizeof(fullpath)) &&
        !atari_pick_path(&g_ctx, WP_FALSE, fullpath, (u32)sizeof(fullpath))) return;

    atari_image_sink_init(&sink);
    (void)wp_action_load_file(&g_ctx, fullpath, &sink);
}

/* Hands the RTF exporter one image's pixels, a row at a time.
 *
 * The engine holds only the pixel-cache file's PATH and performs no file
 * I/O (CLAUDE.md rule 1), so saving a picture needs somebody on this
 * side of the seam to open that file -- the same division of labour
 * plat_draw_image's caller already has when it blits the thing.
 *
 * Opened and closed per row rather than kept open across the export:
 * this shell has a four-slot plat_file table (file_gem4xe.c), an export
 * is not a hot path, and a handle held across a call into the engine is
 * a handle leaked if that call ever returns early. */
static wp_status atari_read_image_row(void *user, wp_span blob_path, u32 offset,
                                       u8 *out, u32 cap, u32 *out_len)
{
    char path[128];
    plat_file *f;
    wp_status st;

    (void)user;
    *out_len = 0;
    if (blob_path.length == 0 || blob_path.length >= sizeof(path)) return WP_ERR;

    memcpy(path, wp_strpool_get(&g_doc.strings, blob_path), blob_path.length);
    path[blob_path.length] = '\0';

    if (plat_file_open(path, PLAT_FILE_READ, &f) != WP_OK) return WP_ERR;
    st = plat_file_seek(f, (i32)offset, PLAT_SEEK_SET);
    if (st == WP_OK) st = plat_file_read(f, out, cap, out_len);
    plat_file_close(f);
    return st;
}

static void do_file_save(wp_bool save_as)
{
    char fullpath[WP_APP_PATH_MAX];
    wp_image_source img_src;

    /* A pending ex-command name (":w foo"), else the remembered one
       (unless this is Save As), else the selector; nothing to do when
       cancelled. The format follows the name in the shared exporter
       (actions.c), ODT and PDF through the gateway included. */
    if (!wp_action_save_path(&g_ctx, save_as, atari_pick_path, fullpath, (u32)sizeof(fullpath))) return;

    img_src.read = atari_read_image_row;
    img_src.user = NULL;
    (void)wp_action_save_file(&g_ctx, fullpath, &img_src);
}

/* Spell Check: like everything else that touches the whole document
   (Cut/Copy/Paste), scoped to "no selection model yet". The dictionary
   is queried from disk, never loaded whole (services/spell/spell.c,
   docs/services/spell.md) -- a user who wants real spell-check on
   RETROWP.PRG drops a sorted word-list file at this fixed path (see
   docs/atari-platform.md's deployment note; there is no shipped
   dictionary asset, and none is needed for this feature to build/link/
   run -- a missing file is reported through the same form_alert path as
   a real miss, not a crash). */
#define WP_ATARI_SPELL_DICT_NAME "WPSPELL.DIC"
static char g_spell_dict_path[160];   /* atari_find_file, at start-up */

/* M10: found the same way as the dictionary (atari_find_file) --
   a user who wants a non-default keybinding layout drops a plain-text
   `keymap=<name>` config file at this path (docs/keymaps.md). A missing
   file is a normal, silent, zero-config case (wp_config_load's own
   documented default), not an error -- unlike the spell dictionary,
   there is no user-visible alert for a missing config file, since "no
   config" is the expected common case, not a feature the user opted
   into and might be missing an asset for. */
#define WP_ATARI_CONFIG_NAME "RETROWP.CFG"
static char g_config_path[160];       /* atari_find_file, at start-up */

/* WPCJK.FNT, the Japanese characters' drawings (retroplat wideglyph.h):
   found as the dictionary is. */
static char g_cjk_font_path[160];     /* atari_find_file, at start-up */
static char g_kana_dict_path[160];    /* WPSKK.DIC (kanadict.h), likewise */

/* The unsaved document, when the AES ends RetroWP (recovery.h): beside
   the configuration, one slot, offered back at the next start. */
#define WP_ATARI_RECOVERY_NAME "RETROWP.REC"
static char g_recovery_path[160];     /* beside the program */

/* The self-checks (SMOKE.PRG) run in the CI harness, whose drive is C:. */
#define WP_ATARI_SELFCHECK_CFG "C:\\RETROWP.CFG"
#define WP_ATARI_SELFCHECK_REC "C:\\RETROWP.REC"

static spell_dict *g_spell_dict = NULL;
static wp_bool g_spell_dict_open_attempted = WP_FALSE;

static spell_dict *get_spell_dict(void)
{
    if (!g_spell_dict_open_attempted) {
        char in_data[160];
        const char *path = g_spell_dict_path;

        /* Settings' dictionary folder, when one is set. */
        if (wp_settings_data_file(&g_ctx, WP_ATARI_SPELL_DICT_NAME, in_data, (u32)sizeof(in_data))) path = in_data;
        g_spell_dict_open_attempted = WP_TRUE;
        if (spell_dict_open(path, &g_spell_dict) != WP_OK) {
            g_spell_dict = NULL;
        }
    }
    return g_spell_dict;
}

/* ctx->settings_changed: the dictionary folder may have moved, so the
   one open is let go and the next spell check opens it again. */
static void atari_settings_changed(wp_app_ctx *ctx)
{
    (void)ctx;
    if (g_spell_dict != NULL) {
        spell_dict_close(g_spell_dict);
        g_spell_dict = NULL;
    }
    g_spell_dict_open_attempted = WP_FALSE;
}

static wp_bool ascii_is_alpha(u8 c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/* Appends s to buf (NUL-terminated, capacity cap), truncating rather
   than overflowing if it doesn't fit -- form_alert's own internal
   line-length limits are a real vintage-AES constraint this doesn't
   attempt to reproduce exactly (never exercised by CI -- see
   wp_atari_rtf_spell_selfcheck), but this buffer itself never
   overruns regardless. */
static void append_str(char *buf, u32 cap, u32 *pos, const char *s)
{
    while (*s != '\0' && *pos + 1 < cap) buf[(*pos)++] = *s++;
    buf[*pos] = '\0';
}

/* Check Spelling: the shared pass (platform/common/tools.h), word by
   word with Change, Skip, Skip every time and Add to my words, over the
   dictionary this shell opened. */
static void atari_tools_show(wp_app_ctx *ctx, const char *title, const char *msg)
{
    (void)title;
    wp_action_tell(ctx, msg);
}

static void do_spell_check(void)
{
    spell_dict *dict;
    char in_data[160];
    const char *path = g_spell_dict_path;

    if (!g_ctx.doc_loaded) return;

    dict = get_spell_dict();
    if (dict == NULL) {
        form_alert(1, FA_ERROR "[Spell-check dictionary not found.|Put " WP_ATARI_SPELL_DICT_NAME " beside|RETROWP.PRG, or name its|folder in Settings.][ OK ]");
        return;
    }
    if (wp_settings_data_file(&g_ctx, WP_ATARI_SPELL_DICT_NAME, in_data, (u32)sizeof(in_data))) path = in_data;
    (void)wp_tools_spell_with(&g_ctx, dict, path, atari_tools_show);
    if (g_ctx.repaint != NULL) g_ctx.repaint(&g_ctx);
}

/* Thesaurus (post-M6): the first real menu action to use the offload
   link (T6.3's "Known gaps" note in docs/atari-platform.md called this
   out explicitly -- "no 'Thesaurus' menu action wired to the offload
   link"). Looks up the word immediately BEFORE the cursor, same
   directionality as Backspace, and scoped to the CURRENT RUN only, same
   boundary vi-mode's own insert_backspace (engine/src/vimode.c) has --
   there is still no mouse-driven word selection (no selection model at
   all outside Visual mode, per docs/editing.md), and
   after typing a word the cursor naturally sits right after it, so this
   matches how the app is actually used today rather than inventing a
   word-under-cursor hit-test this editor has no input path to drive.
   (WP_ATARI_OFFLOAD_ENDPOINT and ensure_offload() itself live above,
   near the file flow, which reaches ensure_offload() through g_ctx.) */
#define WP_ATARI_THESAURUS_MAX_WORD_LEN 64
#define WP_ATARI_THESAURUS_TIMEOUT_MS   90000uL /* generous: a real Pi/LLM
                                                    gateway's cold model
                                                    load can take tens of
                                                    seconds, same
                                                    rationale as
                                                    ollama_gateway.c's
                                                    --ollama-timeout-ms
                                                    default -- see
                                                    docs/formats/offload-
                                                    protocol.md. */

static wp_bool extract_word_before_cursor(u8 *out_word, u32 *out_word_len)
{
    wp_section *sec;
    wp_paragraph *para;
    wp_run *run;
    const u8 *bytes;
    u32 offset, end, start;

    if (!g_ctx.doc_loaded) return WP_FALSE;
    sec = wp_document_section_get(&g_doc, (*wp_keymap_cursor(&g_ctx)).section);
    para = wp_section_paragraph_get(sec, (*wp_keymap_cursor(&g_ctx)).paragraph);
    if ((*wp_keymap_cursor(&g_ctx)).run >= para->run_count) return WP_FALSE;

    run = wp_paragraph_run_get(para, (u16)(*wp_keymap_cursor(&g_ctx)).run);
    bytes = wp_strpool_get(&g_doc.strings, run->text);

    offset = (*wp_keymap_cursor(&g_ctx)).offset;
    if (offset > run->text.length) offset = run->text.length;

    end = offset;
    while (end > 0 && !ascii_is_alpha(bytes[end - 1])) end--;
    start = end;
    while (start > 0 && ascii_is_alpha(bytes[start - 1])) start--;

    if (start == end) return WP_FALSE;
    if (end - start >= WP_ATARI_THESAURUS_MAX_WORD_LEN) return WP_FALSE;

    memcpy(out_word, bytes + start, end - start);
    *out_word_len = end - start;
    return WP_TRUE;
}

static void do_thesaurus(void)
{
    u8 word[WP_ATARI_THESAURUS_MAX_WORD_LEN];
    u32 word_len;
    char word_buf[WP_ATARI_THESAURUS_MAX_WORD_LEN];
    offload_request req;
    offload_response resp;
    char msg[220];
    u32 pos = 0;

    if (!extract_word_before_cursor(word, &word_len)) {
        form_alert(1, FA_INFO "[Place the cursor right after a word,|then choose Thesaurus again.][ OK ]");
        return;
    }
    memcpy(word_buf, word, word_len);
    word_buf[word_len] = '\0';

    if (!ensure_offload()) {
        form_alert(1, FA_ERROR WP_ATARI_NO_OFFLOAD);
        return;
    }

    req.op = OFFLOAD_THESAURUS;
    req.payload = word;
    req.payload_len = word_len;
    req.timeout_ms = (u32)WP_ATARI_THESAURUS_TIMEOUT_MS;

    if (offload_submit(&req, &resp) != WP_OK) {
        form_alert(1, FA_ERROR "[Thesaurus request failed or timed out.][ OK ]");
        return;
    }

    if (resp.status != OFFLOAD_OK) {
        offload_response_free(&resp);
        form_alert(1, FA_INFO "[The connected gateway doesn't support|Thesaurus.][ OK ]");
        return;
    }

    append_str(msg, (u32)sizeof(msg), &pos, FA_INFO "[Synonyms for ");
    append_str(msg, (u32)sizeof(msg), &pos, word_buf);
    append_str(msg, (u32)sizeof(msg), &pos, ": ");

    {
        u16 count = (resp.result_len >= 2) ? be_read16(resp.result) : 0;
        u32 rpos = 2;
        u32 i;

        if (count == 0) {
            append_str(msg, (u32)sizeof(msg), &pos, "|(none found)");
        } else {
            for (i = 0; i < count && rpos + 2 <= resp.result_len; i++) {
                u16 wlen = be_read16(resp.result + rpos);
                char tmp[WP_ATARI_THESAURUS_MAX_WORD_LEN];
                u32 tlen;

                rpos += 2;
                if (rpos + wlen > resp.result_len) break;

                tlen = (wlen < (u32)sizeof(tmp) - 1) ? wlen : (u32)sizeof(tmp) - 1;
                memcpy(tmp, resp.result + rpos, tlen);
                tmp[tlen] = '\0';

                if (i > 0) append_str(msg, (u32)sizeof(msg), &pos, ", ");
                append_str(msg, (u32)sizeof(msg), &pos, tmp);
                rpos += wlen;
            }
        }
    }
    append_str(msg, (u32)sizeof(msg), &pos, "][ OK ]");

    offload_response_free(&resp);
    form_alert(1, msg);
}

/* Grammar Check (M8 T8.1): sends the CURRENT paragraph's plain text
   over the offload link and, for each issue the gateway reports back,
   shows the flagged text/explanation/suggestion one at a time via
   form_alert() and lets the user Apply, Skip, or Stop. There is no GEM
   control that shows an arbitrary-length list in one dialog and no
   resource-editor toolchain in this project to build one with (see the
   OBJECT[] comment above), so this cycles through issues sequentially
   instead of inventing a custom list widget.

   Every issue's quoted span was already verified by the GATEWAY via a
   byte-exact substring search against the paragraph text this app sent
   it (docs/formats/offload-protocol.md) -- but this app additionally
   never trusts a wire offset against the LIVE document once earlier
   fixes in the same session may have shifted it; see
   map_paragraph_offset_to_run below. */
#define WP_ATARI_GRAMMAR_MAX_PARAGRAPH_LEN 2000uL /* matches ollama_gateway.c's GRAMMAR_PARAGRAPH_MAX_LEN */
#define WP_ATARI_GRAMMAR_TIMEOUT_MS        90000uL /* same cold-model-load rationale as Thesaurus */
#define WP_ATARI_GRAMMAR_MAX_ISSUES        16u /* matches gw_common.h's GRAMMAR_MAX_ISSUES */
#define WP_ATARI_GRAMMAR_DISPLAY_LEN       40 /* dialog-text truncation only -- never touches what gets applied */

/* Concatenates the plain UTF-8 text of the CURRENT paragraph ((*wp_keymap_cursor(&g_ctx))'s
   section/paragraph, every run in order) into out. Returns WP_FALSE if
   there's no document loaded, the paragraph is empty, or the text
   wouldn't fit in out_cap -- all three are "nothing to check" for the
   caller, not distinguished further. Mirrors format_txt_export's inner
   loop (engine/src/format_txt.c) narrowed to one paragraph; no engine
   primitive already does this (only whole-document export exists). */
static wp_bool extract_current_paragraph_text(u8 *out, u32 out_cap, u32 *out_len)
{
    wp_section *sec;
    wp_paragraph *para;
    u32 written = 0;
    u16 i;

    if (!g_ctx.doc_loaded) return WP_FALSE;
    sec = wp_document_section_get(&g_doc, (*wp_keymap_cursor(&g_ctx)).section);
    para = wp_section_paragraph_get(sec, (*wp_keymap_cursor(&g_ctx)).paragraph);

    for (i = 0; i < para->run_count; i++) {
        wp_run *run = wp_paragraph_run_get(para, i);

        if (run->text.length > 0) {
            const u8 *bytes;

            if (written + run->text.length > out_cap) return WP_FALSE;
            bytes = wp_strpool_get(&g_doc.strings, run->text);
            memcpy(out + written, bytes, run->text.length);
            written += run->text.length;
        }
    }
    if (written == 0) return WP_FALSE;
    *out_len = written;
    return WP_TRUE;
}

/* Maps a paragraph-relative byte range [start, end) in the CURRENT
   paragraph to a single run's index and run-local offsets, re-walking
   g_doc fresh every call rather than holding a pointer across an
   earlier edit (wp_paragraph_run_add can reallocate para->runs --
   docmodel.h says so explicitly). Returns WP_FALSE if the range isn't
   entirely within ONE run: it may cross a style boundary, or (after an
   earlier fix in this same Grammar Check pass shifted the text) may no
   longer line up with real run boundaries at all -- either way,
   declining to auto-apply is the safe answer, since
   wp_edit_delete_range's contract is single-run-only (docs/editing.md)
   and forcing a bad range through would risk corrupting text this
   action never meant to touch. */
static wp_bool map_paragraph_offset_to_run(u32 start, u32 end, u16 *out_run_index,
                                            u32 *out_run_start, u32 *out_run_end)
{
    wp_section *sec;
    wp_paragraph *para;
    u32 base = 0;
    u16 i;

    sec = wp_document_section_get(&g_doc, (*wp_keymap_cursor(&g_ctx)).section);
    para = wp_section_paragraph_get(sec, (*wp_keymap_cursor(&g_ctx)).paragraph);

    for (i = 0; i < para->run_count; i++) {
        wp_run *run = wp_paragraph_run_get(para, i);
        u32 run_len = run->text.length;

        if (start >= base && end <= base + run_len) {
            *out_run_index = i;
            *out_run_start = start - base;
            *out_run_end = end - base;
            return WP_TRUE;
        }
        base += run_len;
    }
    return WP_FALSE;
}

/* message/suggestion are fixed, owned buffers (not pointers into a
   response that might outlive its owner) specifically so this struct
   is source-agnostic: populated either from decode_grammar_issue_at()
   (the wire response) or, M8 T8.2, directly from grammar_lite_check()
   (services/grammar) when no offload device is attached -- the rest of
   do_grammar_check() (sort, dialog loop, apply) doesn't need to know or
   care which source an issue came from. Sized larger than
   WP_ATARI_GRAMMAR_DISPLAY_LEN deliberately: the SUGGESTION here is
   what actually gets inserted into the document if the user picks
   Apply, so it must not be truncated to dialog-display width -- only
   append_str_n (below) truncates, and only for what's shown on screen. */
typedef struct {
    u16  start_offset;
    u16  span_len;
    char message[80];
    char suggestion[80];
} wp_atari_grammar_issue;

static void copy_bounded(char *out, u32 out_cap, const u8 *s, u32 s_len)
{
    u32 len = (s_len < out_cap - 1) ? s_len : out_cap - 1;

    memcpy(out, s, len);
    out[len] = '\0';
}

/* Decodes issue `index` from the OFFLOAD_GRAMMAR_CHECK response shape
   (u16 issue_count, then issue_count x (u16 start_offset, u16 span_len,
   u16 message_len + bytes, u16 suggestion_len + bytes) --
   docs/formats/offload-protocol.md), mirroring host/tests/
   test_offload.c's grammar_issue_at(). Returns WP_FALSE on a short/
   malformed buffer or an out-of-range index. */
static wp_bool decode_grammar_issue_at(const u8 *buf, u32 len, u32 index, wp_atari_grammar_issue *out)
{
    u16 count;
    u32 pos, i;

    if (len < 2) return WP_FALSE;
    count = be_read16(buf);
    pos = 2;
    if (index >= count) return WP_FALSE;

    for (i = 0; i <= index; i++) {
        u16 mlen, slen;

        if (pos + 6 > len) return WP_FALSE;
        out->start_offset = be_read16(buf + pos); pos += 2;
        out->span_len     = be_read16(buf + pos); pos += 2;
        mlen = be_read16(buf + pos); pos += 2;

        if (pos + mlen + 2 > len) return WP_FALSE;
        if (i == index) copy_bounded(out->message, (u32)sizeof(out->message), buf + pos, mlen);
        pos += mlen;

        slen = be_read16(buf + pos); pos += 2;
        if (pos + slen > len) return WP_FALSE;
        if (i == index) copy_bounded(out->suggestion, (u32)sizeof(out->suggestion), buf + pos, slen);
        pos += slen;
    }
    return WP_TRUE;
}

/* Appends up to max_len bytes of s into buf via append_str -- keeps one
   long field from crowding the rest of a form_alert dialog off the
   tiny ST screen. Truncates the DIALOG TEXT only; the wire/local values
   actually applied to the document (wp_atari_grammar_issue's own
   fields, above) are never touched by this. Grammar Check's three
   fields (message/quote/suggestion) share one dialog and so each get
   the tighter WP_ATARI_GRAMMAR_DISPLAY_LEN; Chat's reply is the ONLY
   field in its own dialog and is prose, not a short suggestion, so it
   gets its own, more generous WP_ATARI_CHAT_DISPLAY_LEN -- max_len is a
   parameter, not a shared hardcoded macro, specifically so callers
   aren't forced to agree on one truncation width. */
static void append_str_n(char *buf, u32 cap, u32 *pos, const u8 *s, u32 s_len, u32 max_len)
{
    char tmp[192]; /* generous fixed cap: the largest max_len any caller passes today
                       (WP_ATARI_CHAT_DISPLAY_LEN) plus headroom for a future caller */
    u32 tlen = (s_len < max_len) ? s_len : max_len;

    if (tlen >= (u32)sizeof(tmp)) tlen = (u32)sizeof(tmp) - 1;
    memcpy(tmp, s, tlen);
    tmp[tlen] = '\0';
    append_str(buf, cap, pos, tmp);
}

static void do_grammar_check(void)
{
    u8 *paragraph;
    u32 paragraph_len;
    offload_request req;
    offload_response resp;
    u32 issue_count;
    wp_atari_grammar_issue issues[WP_ATARI_GRAMMAR_MAX_ISSUES];
    u32 order[WP_ATARI_GRAMMAR_MAX_ISSUES];
    u32 applied_start[WP_ATARI_GRAMMAR_MAX_ISSUES];
    u32 applied_end[WP_ATARI_GRAMMAR_MAX_ISSUES];
    u32 applied_count = 0;
    i32 delta = 0;
    wp_bool any_applied = WP_FALSE;
    wp_bool used_offload;
    u32 n, i, j;

    if (!g_ctx.doc_loaded) return;

    paragraph = (u8 *)mem_alloc(WP_ATARI_GRAMMAR_MAX_PARAGRAPH_LEN);
    if (paragraph == NULL) return;

    if (!extract_current_paragraph_text(paragraph, (u32)WP_ATARI_GRAMMAR_MAX_PARAGRAPH_LEN, &paragraph_len)) {
        mem_free(paragraph);
        form_alert(1, FA_INFO "[Place the cursor in a paragraph|with some text, then choose|Grammar Check again.][ OK ]");
        return;
    }

    issue_count = 0;
    used_offload = ensure_offload();

    if (used_offload) {
        req.op = OFFLOAD_GRAMMAR_CHECK;
        req.payload = paragraph;
        req.payload_len = paragraph_len;
        req.timeout_ms = (u32)WP_ATARI_GRAMMAR_TIMEOUT_MS;

        if (offload_submit(&req, &resp) != WP_OK) {
            mem_free(paragraph);
            form_alert(1, FA_ERROR "[Grammar Check request failed or timed out.][ OK ]");
            return;
        }

        if (resp.status != OFFLOAD_OK) {
            offload_response_free(&resp);
            mem_free(paragraph);
            form_alert(1, FA_INFO "[The connected gateway doesn't support|Grammar Check.][ OK ]");
            return;
        }

        n = (resp.result_len >= 2) ? be_read16(resp.result) : 0;
        if (n > (u32)WP_ATARI_GRAMMAR_MAX_ISSUES) n = (u32)WP_ATARI_GRAMMAR_MAX_ISSUES;

        for (i = 0; i < n; i++) {
            if (!decode_grammar_issue_at(resp.result, resp.result_len, i, &issues[issue_count])) break;
            issue_count++;
        }
    } else {
        /* No Pi/gateway attached -- fall back to the on-device rule-
           based checker (M8 T8.2) rather than failing outright, per
           CLAUDE.md's Offload Rules ("the engine must be fully
           functional WITHOUT an offload device attached"). Told to the
           user up front, not silently swapped in: this catches a much
           narrower, purely mechanical set of issues than the real AI-
           backed path above (docs/services/grammar.md) -- a connected
           gateway that then fails or times out mid-request is a
           different, rarer failure NOT covered by this fallback (still
           a hard failure above), since T8.2's own scope is specifically
           "no device attached at all," not "every possible offload
           failure." */
        grammar_issue local_issues[WP_ATARI_GRAMMAR_MAX_ISSUES];

        form_alert(1, FA_INFO "[No offload device attached.|Using basic on-device grammar|checks instead.][ OK ]");

        n = grammar_lite_check(paragraph, paragraph_len, local_issues, (u32)WP_ATARI_GRAMMAR_MAX_ISSUES);
        for (j = 0; j < n; j++) {
            issues[issue_count].start_offset = (u16)local_issues[j].start_offset;
            issues[issue_count].span_len = (u16)local_issues[j].span_len;
            copy_bounded(issues[issue_count].message, (u32)sizeof(issues[issue_count].message),
                         (const u8 *)local_issues[j].message, (u32)strlen(local_issues[j].message));
            copy_bounded(issues[issue_count].suggestion, (u32)sizeof(issues[issue_count].suggestion),
                         (const u8 *)local_issues[j].suggestion, (u32)strlen(local_issues[j].suggestion));
            issue_count++;
        }
    }

    if (issue_count == 0) {
        if (used_offload) offload_response_free(&resp);
        mem_free(paragraph);
        form_alert(1, FA_INFO "[No grammar issues found.][ OK ]");
        return;
    }

    /* Process in ascending start_offset order regardless of how the
       gateway emitted them -- applying an earlier fix shifts byte
       positions for everything after it in this same paragraph, and
       the `delta` bookkeeping below only works walking left to right.
       Plain insertion sort: issue_count is capped at 16. */
    for (i = 0; i < issue_count; i++) order[i] = i;
    for (i = 1; i < issue_count; i++) {
        u32 key = order[i];

        j = i;
        while (j > 0 && issues[order[j - 1]].start_offset > issues[key].start_offset) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = key;
    }

    for (i = 0; i < issue_count; i++) {
        wp_atari_grammar_issue *issue = &issues[order[i]];
        char msg[220];
        u32 pos = 0;
        wp_bool has_suggestion = (issue->suggestion[0] != '\0');
        wp_bool overlaps_applied = WP_FALSE;
        short btn;
        u32 k;

        /* An LLM occasionally flags overlapping spans (two issues both
           touching the same word); comparing against ALREADY-APPLIED
           ranges in ORIGINAL-paragraph coordinates (stable, never
           shifted) is simple and catches this directly -- applying a
           second fix into text a first fix already replaced would
           corrupt the document. */
        for (k = 0; k < applied_count; k++) {
            u32 a_start = applied_start[k], a_end = applied_end[k];
            u32 b_start = (u32)issue->start_offset, b_end = (u32)issue->start_offset + (u32)issue->span_len;

            if (!(a_end <= b_start || b_end <= a_start)) { overlaps_applied = WP_TRUE; break; }
        }

        append_str(msg, (u32)sizeof(msg), &pos, FA_INFO "[");
        append_str_n(msg, (u32)sizeof(msg), &pos, (const u8 *)issue->message, (u32)strlen(issue->message),
                     (u32)WP_ATARI_GRAMMAR_DISPLAY_LEN);
        append_str(msg, (u32)sizeof(msg), &pos, "|Text: \"");
        if ((u32)issue->start_offset + (u32)issue->span_len <= paragraph_len) {
            append_str_n(msg, (u32)sizeof(msg), &pos, paragraph + issue->start_offset, issue->span_len,
                         (u32)WP_ATARI_GRAMMAR_DISPLAY_LEN);
        }
        append_str(msg, (u32)sizeof(msg), &pos, "\"|Suggestion: ");
        if (has_suggestion) {
            append_str(msg, (u32)sizeof(msg), &pos, "\"");
            append_str_n(msg, (u32)sizeof(msg), &pos, (const u8 *)issue->suggestion, (u32)strlen(issue->suggestion),
                         (u32)WP_ATARI_GRAMMAR_DISPLAY_LEN);
            append_str(msg, (u32)sizeof(msg), &pos, "\"");
        } else {
            append_str(msg, (u32)sizeof(msg), &pos, "(none offered)");
        }
        append_str(msg, (u32)sizeof(msg), &pos, "][ Apply | Skip | Stop ]");

        btn = form_alert(1, msg);

        if (btn == 3) break; /* Stop: leave any remaining issues unshown */
        if (btn != 1 || !has_suggestion) continue; /* Skip, or Apply with nothing to apply */

        if (overlaps_applied) {
            form_alert(1, FA_ERROR "[Couldn't apply -- this fix overlaps|a fix already applied.][ OK ]");
            continue;
        }

        {
            u32 adj_start = (u32)((i32)issue->start_offset + delta);
            u32 adj_end = adj_start + (u32)issue->span_len;
            u16 run_index;
            u32 run_start, run_end;

            if (!map_paragraph_offset_to_run(adj_start, adj_end, &run_index, &run_start, &run_end)) {
                form_alert(1, FA_ERROR "[Couldn't apply -- this fix spans|multiple text styles.][ OK ]");
                continue;
            }

            if (wp_edit_delete_range(&g_doc, &g_journal, (*wp_keymap_cursor(&g_ctx)).section, (*wp_keymap_cursor(&g_ctx)).paragraph,
                                      run_index, run_start, run_end) == WP_OK) {
                wp_pos insert_pos;
                wp_pos out_pos;

                insert_pos.section = (*wp_keymap_cursor(&g_ctx)).section;
                insert_pos.paragraph = (*wp_keymap_cursor(&g_ctx)).paragraph;
                insert_pos.run = (u32)run_index;
                insert_pos.offset = run_start;

                if (wp_edit_insert_text(&g_doc, &g_journal, insert_pos, (const u8 *)issue->suggestion,
                                         (u32)strlen(issue->suggestion), &out_pos) == WP_OK) {
                    delta += (i32)strlen(issue->suggestion) - (i32)issue->span_len;
                    if (applied_count < (u32)WP_ATARI_GRAMMAR_MAX_ISSUES) {
                        applied_start[applied_count] = (u32)issue->start_offset;
                        applied_end[applied_count] = (u32)issue->start_offset + (u32)issue->span_len;
                        applied_count++;
                    }
                    any_applied = WP_TRUE;
                } else {
                    form_alert(1, FA_ERROR "[Couldn't apply that fix.][ OK ]");
                }
            } else {
                form_alert(1, FA_ERROR "[Couldn't apply that fix.][ OK ]");
            }
        }
    }

    if (used_offload) offload_response_free(&resp);
    mem_free(paragraph);

    /* At least one edit landed somewhere in this paragraph -- (*wp_keymap_cursor(&g_ctx))'s
       old run/offset may now be a stale index into a run array that was
       resized by those edits (run_remove_at/run_insert_at can shift or
       shrink it). Resetting to this paragraph's start is always valid:
       every delete-then-insert pair here leaves the paragraph with at
       least one run (insert_span_at_pos's para->run_count == 0 case
       creates one), so run 0 / offset 0 is guaranteed to exist. */
    if (any_applied) {
        (*wp_keymap_cursor(&g_ctx)).run = 0;
        (*wp_keymap_cursor(&g_ctx)).offset = 0;
        relayout_document(g_content_width_twips);
    }
}

/* Chat: Tools > Chat opens the Chat window (below, chat_open) to type a
   question in, about the selection when there is one -- the text goes
   with every question until Chat is chosen again -- and the window's
   input line asks it (chat_ask). The first version sent the cursor's
   paragraph and showed the reply in an alert; a writer on a TT030 found
   that a selection sent bare gets chatted back at, not worked on, and
   that a reply could not be answered. The CAPS check before a request
   is still the point of "present only when the gateway advertises it":
   a gateway without CHAT gets an honest answer, no wasted round trip. */
#define WP_ATARI_CHAT_TIMEOUT_MS        90000uL /* same cold-model-load rationale as Thesaurus/Grammar Check */

static wp_bool offload_caps_supports(const offload_capabilities *caps, offload_op op)
{
    return (wp_bool)((caps->ops_supported & (1uL << (u32)op)) != 0);
}

static wp_bool chat_open(void);
static void chat_set_info(void);
static void paint_chat(VdiHdl vdi, const GRECT *area);
static wp_chatlog g_chat;
static wp_bool g_chat_about_new;      /* the next question shows what it is about */

static void do_chat(void)
{
    wp_selection sel;
    wp_status st = WP_OK;

    if (!g_ctx.doc_loaded) return;
    if (wp_keymap_selection(&g_ctx, &sel) && wp_pos_compare(sel.anchor, sel.caret) != 0) {
        u32 needed = 0;
        u8 *text;

        (void)wp_document_extract_text(&g_doc, sel, NULL, 0, &needed);
        if (needed > (u32)WP_CHATLOG_ABOUT_MAX) {
            form_alert(1, FA_INFO "[The selection is too long to|ask about: Chat takes up to|1600 characters of it.][ OK ]");
            return;
        }
        text = (u8 *)mem_alloc(needed > 0 ? needed : 1);
        if (text == NULL) return;
        if (wp_document_extract_text(&g_doc, sel, text, needed, &needed) != WP_OK) st = WP_RANGE;
        else st = wp_chatlog_set_about(&g_chat, text, needed);
        mem_free(text);
        if (st != WP_OK) {
            form_alert(1, FA_INFO "[Select some text in one|section, then choose|Chat again.][ OK ]");
            return;
        }
    } else {
        (void)wp_chatlog_set_about(&g_chat, NULL, 0);
    }
    g_chat_about_new = (wp_bool)(g_chat.about != NULL);
    if (!chat_open()) {
        form_alert(1, FA_ERROR "[No window is left for Chat:|close one and try again.][ OK ]");
        return;
    }
    chat_set_info();
    paint_chat(g_window_vdi, NULL);
}

/* Insert Image (M15 T15.4): pick a source file, downconvert it through
   the real OFFLOAD_IMAGE op, cache the returned packed pixel bytes to
   disk, and insert a WP_PARA_IMAGE paragraph at the cursor. Mirrors
   the file-read/offload-submit/error-handling shape of actions.c's ODT
   open and do_chat's own CAPS-pre-check pattern (offload_query() +
   offload_caps_supports() BEFORE building a request, not submit-and-
   hope like the ODT route/do_thesaurus). Real pixel rendering (reading
   blob_path back and blitting it, via plat_draw_image) happens later,
   in paint_document -- this function only needs the paragraph to exist
   at the right size, which is already true once wp_edit_insert_image
   succeeds. */
#define WP_ATARI_IMAGE_MAX_FILE_SIZE 65000uL /* wire frame's own WIRE_MAX_PAYLOAD (64K) minus the 6-byte request header, the same client-side cap docs/formats/offload-protocol.md's OFFLOAD_IMAGE section documents */
#define WP_ATARI_IMAGE_TIMEOUT_MS    60000uL
#define WP_ATARI_IMAGE_TARGET_MAX_W  320u  /* WP_IMAGE_MAX_WIDTH_PX -- the ST low-res ceiling every target clamps against */
#define WP_ATARI_IMAGE_TARGET_MAX_H  200u

/* Real, runtime-queried color budget for an inserted image -- NOT a
   fixed 16, since this project's own real boot resolution is Medium
   (4 colors total, see docs/atari-platform.md's "Boot resolution:
   Medium, not Low"), not every ST necessarily runs Low. Two colors
   (pens 0/1, G_WHITE/G_BLACK) are permanently reserved for the existing
   text/UI -- see plat_draw_image's own comment in draw_atari.c for why
   the ST's palette registers can't be shared the way Amiga's per-
   request ObtainBestPen pens can. Clamped to a minimum of 1 so the
   request itself always stays in OFFLOAD_IMAGE's valid 1..16 range,
   even on a genuinely mono (2-color) screen where plat_draw_image will
   honestly fail and fall back to a solid rect (no spare pen exists at
   all once 0/1 are reserved). */
static u32 atari_image_color_budget(void)
{
    i32 avail = atari_screen_max_colors() - 2;
    if (avail < 1) avail = 1;
    if (avail > 16) avail = 16;
    return (u32)avail;
}

static u32 g_atari_image_cache_counter = 0;

/* "WPIMG###.TMP" beside the program (atari_home_init) -- 8.3-safe and
   counter-suffixed: a single fixed name would let a SECOND Insert Image
   in one session silently overwrite the first image's still-referenced
   pixel cache file underneath it. out holds 128 (imgcache.h). Wraps at
   1000 -- a real, accepted session-scope limit far beyond anything a
   real editing session would reach. It was C:\ once, which a floppy-only
   ST does not have. */
static void atari_format_image_cache_path(char *out, u32 counter)
{
    char name[16];
    u32 c = counter % 1000u;

    memcpy(name, "WPIMG", 5);
    name[5] = (char)('0' + (c / 100u) % 10u);
    name[6] = (char)('0' + (c / 10u) % 10u);
    name[7] = (char)('0' + c % 10u);
    memcpy(name + 8, ".TMP", 5); /* includes NUL */
    atari_home_file(out, 128u, name);
}

/* Receives an imported picture's pixels and puts them in a cache file --
 * the mirror of atari_read_image_row, and the reason the model can hold
 * a path rather than the pixels themselves.
 *
 * The file is named the same way Insert Image names one, from the same
 * counter, so a document with three pictures in it gets three files and
 * reopening it a second time does not overwrite the first session's.
 * The handle is held between begin and end because the engine writes
 * the rows straight through in order, top-down, and reopening per row
 * would be pointless here in a way it is not on the export side (where
 * the engine may ask for rows in any order it likes). */
static plat_file *g_atari_image_sink_file;

static wp_status atari_image_begin(void *user, i32 width_px, i32 height_px,
                                    char *path_out, u32 path_cap, u32 *path_len)
{
    char cache_path[128];

    (void)user; (void)width_px; (void)height_px;
    if (path_cap < sizeof(cache_path)) return WP_ERR;

    atari_format_image_cache_path(cache_path, g_atari_image_cache_counter);
    if (plat_file_open(cache_path, PLAT_FILE_WRITE, &g_atari_image_sink_file) != WP_OK) {
        g_atari_image_sink_file = NULL;
        return WP_ERR;
    }
    g_atari_image_cache_counter++;

    memcpy(path_out, cache_path, strlen(cache_path));
    *path_len = (u32)strlen(cache_path);
    return WP_OK;
}

static wp_status atari_image_write(void *user, const u8 *bytes, u32 len)
{
    (void)user;
    if (g_atari_image_sink_file == NULL) return WP_ERR;
    return plat_file_write(g_atari_image_sink_file, bytes, len);
}

static wp_status atari_image_end(void *user)
{
    (void)user;
    if (g_atari_image_sink_file != NULL) {
        plat_file_close(g_atari_image_sink_file);
        g_atari_image_sink_file = NULL;
    }
    return WP_OK;
}

static void atari_image_sink_init(wp_image_sink *sink)
{
    sink->begin = atari_image_begin;
    sink->write = atari_image_write;
    sink->end = atari_image_end;
    sink->user = NULL;
}


static void do_insert_image(void)
{
    char path[128];
    char fname[16];
    char fullpath[144];
    plat_file *f;
    u32 size, read_len;
    u8 *req_buf;
    offload_capabilities caps;
    offload_request req;
    offload_response resp;

    if (!g_ctx.doc_loaded) return;

    atari_picker_start(&g_ctx, path, fname, "");
    fname[0] = '\0';
    if (!run_file_selector(path, fname, fullpath, (u32)sizeof(fullpath))) return;

    {   /* A drawing (GEM or Windows metafile), an SVG, or a bitmap this
           machine reads itself (actions.h) needs no picture gateway. */
        wp_image_sink psink;
        wp_picture_target pt;
        atari_image_sink_init(&psink);
        pt.sink = &psink;
        pt.colors = (u32)(atari_image_color_budget());
        pt.max_w = (i32)WP_ATARI_IMAGE_TARGET_MAX_W;
        pt.max_h = (i32)WP_ATARI_IMAGE_TARGET_MAX_H;
        pt.px_to_twips_x = atari_px_to_twips_x;
        pt.px_to_twips_y = atari_px_to_twips_y;
        if (wp_action_insert_picture_file(&g_ctx, fullpath, &pt)) {
            relayout_document(g_content_width_twips);
            return;
        }
    }
    if (!ensure_offload()) {
        form_alert(1, FA_ERROR WP_ATARI_NO_OFFLOAD);
        return;
    }
    if (offload_query(&caps) != WP_OK || !offload_caps_supports(&caps, OFFLOAD_IMAGE)) {
        form_alert(1, FA_INFO "[This gateway doesn't offer|Insert Image.][ OK ]");
        return;
    }

    if (plat_file_open(fullpath, PLAT_FILE_READ, &f) != WP_OK) {
        form_alert(1, FA_ERROR "[Couldn't open that file.][ OK ]");
        return;
    }
    if (plat_file_size(f, &size) != WP_OK || size == 0 || size > WP_ATARI_IMAGE_MAX_FILE_SIZE) {
        plat_file_close(f);
        form_alert(1, FA_ERROR "[That image file is too large|for this app to send.][ OK ]");
        return;
    }

    req_buf = (u8 *)mem_alloc(size + 6);
    if (req_buf == NULL) { plat_file_close(f); return; }

    req_buf[0] = (u8)atari_image_color_budget();
    req_buf[1] = 0; /* target_flags: color, not grayscale -- real VDI palette */
    be_write16(req_buf + 2, (u16)WP_ATARI_IMAGE_TARGET_MAX_W);
    be_write16(req_buf + 4, (u16)WP_ATARI_IMAGE_TARGET_MAX_H);

    if (plat_file_read(f, req_buf + 6, size, &read_len) != WP_OK) {
        mem_free(req_buf);
        plat_file_close(f);
        return;
    }
    plat_file_close(f);

    req.op = OFFLOAD_IMAGE;
    req.payload = req_buf;
    req.payload_len = read_len + 6;
    req.timeout_ms = (u32)WP_ATARI_IMAGE_TIMEOUT_MS;

    if (offload_submit(&req, &resp) != WP_OK) {
        mem_free(req_buf);
        form_alert(1, FA_ERROR "[Insert Image failed or timed out.][ OK ]");
        return;
    }
    mem_free(req_buf);

    if (resp.status != OFFLOAD_OK || resp.result_len < 5) {
        offload_response_free(&resp);
        form_alert(1, FA_ERROR "[The connected gateway couldn't|convert that image.][ OK ]");
        return;
    }

    {
        u16 width_px = be_read16(resp.result);
        u16 height_px = be_read16(resp.result + 2);
        u8 palette_count = resp.result[4];
        const u8 *palette = resp.result + 5;
        const u8 *packed_pixels = palette + (u32)palette_count * 3u;
        u32 row_bytes = ((u32)width_px + 1u) / 2u;
        u32 packed_len = row_bytes * (u32)height_px;
        char cache_path[128];
        wp_image_desc desc;
        wp_status st;

        if (palette_count < 1 || palette_count > 16 ||
            resp.result_len != 5u + (u32)palette_count * 3u + packed_len) {
            offload_response_free(&resp);
            form_alert(1, FA_ERROR "[The gateway's reply was malformed.][ OK ]");
            return;
        }

        atari_format_image_cache_path(cache_path, g_atari_image_cache_counter);

        if (plat_file_open(cache_path, PLAT_FILE_WRITE, &f) != WP_OK) {
            offload_response_free(&resp);
            form_alert(1, FA_ERROR "[Couldn't write the image cache|file to disk.][ OK ]");
            return;
        }
        st = plat_file_write(f, packed_pixels, packed_len);
        plat_file_close(f);
        if (st != WP_OK) {
            offload_response_free(&resp);
            form_alert(1, FA_ERROR "[Couldn't write the image cache|file to disk.][ OK ]");
            return;
        }
        g_atari_image_cache_counter++;

        memset(&desc, 0, sizeof(desc));
        memset(&desc, 0, sizeof(desc));   /* no field left unset, now or later */
        desc.width_px = (i32)width_px;
        desc.height_px = (i32)height_px;
        desc.display_width_twips = atari_px_to_twips_x((i32)width_px);
        desc.display_height_twips = atari_px_to_twips_y((i32)height_px);
        desc.palette_count = palette_count;
        memcpy(desc.palette, palette, (u32)palette_count * 3u);
        if (wp_strpool_append(&g_doc.strings, (const u8 *)cache_path,
                               (u32)strlen(cache_path), &desc.blob_path) != WP_OK) {
            offload_response_free(&resp);
            return;
        }
        if (fname[0] != '\0') {
            wp_strpool_append(&g_doc.strings, (const u8 *)fname, (u32)strlen(fname), &desc.source_name);
        }
        offload_response_free(&resp);

        if (wp_edit_insert_image(&g_doc, &g_journal, (*wp_keymap_cursor(&g_ctx)), &desc) != WP_OK) {
            form_alert(1, FA_ERROR "[Couldn't insert that image|into the document.][ OK ]");
            return;
        }
        relayout_document(g_content_width_twips);
    }
}

wp_bool wp_atari_layout_selfcheck(void)
{
    wp_document doc;
    wp_section *sec;
    wp_paragraph *para;
    wp_paragraph_layout *layout;
    static const char text[] = "The quick brown fox jumps over the lazy dog\n";
    i32 content_width_twips;
    wp_bool ok = WP_TRUE;
    u32 i;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &doc) != WP_OK) return WP_FALSE;

    sec = wp_document_section_get(&doc, 0);
    para = wp_section_paragraph_get(sec, 0);

    /* Derive the test width from THIS machine's font instead of hardcoding
       one. It used to be a flat 900 twips, "narrow enough to force >1
       line" -- true with an 8-pixel ST cell, false on a Falcon, whose
       larger VDI cell can make a single word wider than 900 twips. A word
       that does not fit has nowhere to break, so the layout engine
       correctly emits a line wider than the limit and the assertion below
       fired on a bug that was not there. Found by adding tos-4.04-falcon
       to the matrix.

       Measure the paragraph on one unconstrained line, then halve it: for
       this sentence (43 characters, longest word 5) half the full width is
       comfortably wider than the widest word at any font size, so wrapping
       is always possible and no line ever HAS to overflow. Scales with the
       font instead of assuming one. */
    if (wp_paragraph_relayout(&doc, para, 1000000) != WP_OK) {
        wp_document_free(&doc);
        return WP_FALSE;
    }
    layout = (wp_paragraph_layout *)para->layout;
    if (layout == NULL || layout->line_count != 1 ||
        layout->lines[0].width_twips <= 0) {
        wp_document_free(&doc);
        return WP_FALSE;
    }
    content_width_twips = layout->lines[0].width_twips / 2;

    if (wp_paragraph_relayout(&doc, para, content_width_twips) != WP_OK) {
        wp_document_free(&doc);
        return WP_FALSE;
    }

    layout = (wp_paragraph_layout *)para->layout;
    if (layout == NULL || layout->line_count < 2) ok = WP_FALSE;

    for (i = 0; ok && i < layout->line_count; i++) {
        if (layout->lines[i].width_twips <= 0) ok = WP_FALSE;
        if (layout->lines[i].width_twips > content_width_twips) ok = WP_FALSE;
    }

    /* T162: the caret column, measured with this machine's REAL font.
       Bound by the same limit the JUSTIFY bar below has -- exact advance
       widths can't be hand-computed here -- so this asserts the
       relations paint_document actually depends on instead of pixel
       values: the caret is at 0 on a line's first byte, at exactly that
       line's measured width on its last, never leaves that range, and
       advances strictly monotonically in between.

       The monotonic bar is the one that matters. A caret pinned to the
       left margin -- what this backend shipped before T162, and what Mac
       (T157) and Amiga (T161) each shipped -- returns 0 for every offset
       and fails on the very first step. Deliberately checks line 0 of a
       paragraph that wrapped, so "0 at the line's start" is a real claim
       about the LINE's origin, not one that a paragraph-relative
       measurement would satisfy by accident. */
    if (ok && layout->lines[0].start_run == layout->lines[0].end_run) {
        const wp_line *l0 = &layout->lines[0];
        i32 prev_x = -1;
        u32 off;

        if (wp_line_cursor_x_twips(&doc, para, l0, l0->start_run, l0->start_offset, 0) != 0) {
            ok = WP_FALSE;
        }
        if (ok && wp_line_cursor_x_twips(&doc, para, l0, l0->end_run, l0->end_offset, 0)
                   != l0->width_twips) {
            ok = WP_FALSE;
        }
        for (off = l0->start_offset; ok && off <= l0->end_offset; off++) {
            i32 x = wp_line_cursor_x_twips(&doc, para, l0, l0->start_run, off, 0);

            if (x < 0 || x > l0->width_twips) ok = WP_FALSE;
            if (x <= prev_x) ok = WP_FALSE;
            prev_x = x;
        }
    }

    /* T13.2: real per-word JUSTIFY needs a real font's exact advance
       widths to draw correctly, but this selfcheck can't hand-compute
       those on real hardware (see the comment above wp_amiga_layout_
       selfcheck) -- so it only checks the bounds every real backend's
       paint loop actually depends on: every interior line's slack is
       non-negative (each line's natural width is <= the column by
       construction, so this can never go negative), and the paragraph's
       last line always stays exactly 0 regardless of alignment, per
       PDF export's own established convention. */
    if (ok) {
        wp_para_style jps;
        wp_pstyle jpstyle;

        memset(&jps, 0, sizeof(jps));
        jps.align = WP_ALIGN_JUSTIFY;
        if (wp_document_pstyle_add(&doc, &jps, &jpstyle) != WP_OK) ok = WP_FALSE;
        if (ok) wp_paragraph_pstyle_set(para, jpstyle);
        if (ok && wp_paragraph_relayout(&doc, para, content_width_twips) != WP_OK) ok = WP_FALSE;

        if (ok) {
            layout = (wp_paragraph_layout *)para->layout;
            for (i = 0; ok && i < layout->line_count; i++) {
                wp_bool is_last = (wp_bool)(i == layout->line_count - 1);
                i32 extra = wp_justify_space_extra_twips(&doc, para, &layout->lines[i],
                                                          WP_ALIGN_JUSTIFY, is_last,
                                                          content_width_twips);
                if (extra < 0) ok = WP_FALSE;
                if (is_last && extra != 0) ok = WP_FALSE;
            }
        }
    }

    wp_document_free(&doc);
    return ok;
}

wp_bool wp_atari_file_clipboard_selfcheck(void)
{
    static const char fixture[] = "atari file+clipboard round-trip fixture";
    static const char scratch_path[] = "C:\\WPTEST.TXT";
    u32 fixture_len = (u32)strlen(fixture);
    u8 readback[128];
    u32 readback_len;
    plat_file *f;
    wp_bool ok = WP_TRUE;

    if (plat_file_open(scratch_path, PLAT_FILE_WRITE, &f) != WP_OK) return WP_FALSE;
    if (plat_file_write(f, (const u8 *)fixture, fixture_len) != WP_OK) ok = WP_FALSE;
    plat_file_close(f);
    if (!ok) return WP_FALSE;

    if (plat_file_open(scratch_path, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    if (plat_file_read(f, readback, (u32)sizeof(readback), &readback_len) != WP_OK) ok = WP_FALSE;
    plat_file_close(f);
    plat_file_delete(scratch_path);

    if (!ok || readback_len != fixture_len) return WP_FALSE;
    if (memcmp(readback, fixture, fixture_len) != 0) return WP_FALSE;

    if (plat_clipboard_set_text((const u8 *)fixture, fixture_len) != WP_OK) return WP_FALSE;
    if (plat_clipboard_get_text(readback, (u32)sizeof(readback), &readback_len) != WP_OK) return WP_FALSE;
    if (readback_len != fixture_len) return WP_FALSE;
    if (memcmp(readback, fixture, fixture_len) != 0) return WP_FALSE;
    if (!plat_clipboard_has_text()) return WP_FALSE;

    return WP_TRUE;
}

/* The source line of the step wp_atari_memory_budget_selfcheck last
   failed at (0 if none), for the smoke to log -- one boolean says
   nothing about which of a dozen steps it was. */
static short g_budget_fail_line = 0;
static wp_status budget_sink(void *user, const u8 *bytes, u32 len)
{
    return plat_file_write((plat_file *)user, bytes, len);
}
short wp_atari_memory_budget_fail_line(void) { return g_budget_fail_line; }
#define BUDGET_FAIL() do { ok = WP_FALSE; if (g_budget_fail_line == 0) g_budget_fail_line = (short)__LINE__; } while (0)

wp_bool wp_atari_memory_budget_selfcheck(long *free_before_out,
                                          long *free_after_load_out,
                                          long *free_after_free_out)
{
    static const char para_text[] =
        "The quick brown fox jumps over the lazy dog while the portable "
        "word processor engine proves it can handle real documents.\n";
    const u32 para_len = (u32)strlen(para_text);
    const u32 para_count = 200; /* ~24KB of source text. Was 60 (~7.5KB),
                                    which stopped being multi-page the
                                    moment body text got smaller: picking
                                    the 8x8 cell instead of 8x16 in ST
                                    Medium roughly doubled the lines that
                                    fit on an 11in page (about 47 -> 76),
                                    and 60 paragraphs then landed on ONE
                                    page, failing this check's own
                                    page_count >= 2 assertion.

                                    That was a stale fixture, not a
                                    regression -- but it shows the old
                                    margin was thin enough that a font
                                    change could cross it silently. 200
                                    paragraphs is ~3 pages even at the
                                    smallest cell this backend will
                                    choose, and still trivial next to
                                    1MB. */
    u8 *big_text;
    u32 big_len, i;
    wp_document doc;
    wp_undo_journal journal;
    wp_section *sec;
    wp_pagination pagination;
    wp_pos pos, out_pos;
    u32 export_needed;
    plat_file *f;
    static const char scratch_path[] = "C:\\WPBUDGET.TXT";
    wp_bool ok = WP_TRUE;
    long free_before, free_after_load, free_after_free;

    free_before = Malloc(-1L);
    if (free_before_out) *free_before_out = free_before;
    mem_atari_reset_counters();

    big_len = para_len * para_count;
    big_text = (u8 *)mem_alloc(big_len);
    if (big_text == NULL) { g_budget_fail_line = (short)__LINE__; return WP_FALSE; }
    for (i = 0; i < para_count; i++) {
        memcpy(big_text + i * para_len, para_text, para_len);
    }

    if (format_txt_import(big_text, big_len, &doc) != WP_OK) {
        mem_free(big_text);
        return WP_FALSE;
    }
    mem_free(big_text);
    wp_undo_journal_init(&journal);

    /* Real US Letter page dimensions (1in margins), not the on-screen
       window's ad hoc width -- the first exercise of
       wp_document_paginate() on this target; T4.2/T4.3 only ever called
       wp_paragraph_relayout() directly for the single-window flow. */
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 12240;   /* 8.5in */
    sec->page_height = 15840;  /* 11in */
    sec->margin_left = 1440;   /* 1in */
    sec->margin_right = 1440;
    sec->margin_top = 1440;
    sec->margin_bottom = 1440;

    if (wp_document_paginate(&doc, &pagination) == WP_OK) {
        if (pagination.page_count < 2) BUDGET_FAIL();
        wp_pagination_free(&pagination);
    } else {
        BUDGET_FAIL();
    }

    free_after_load = Malloc(-1L);
    if (free_after_load_out) *free_after_load_out = free_after_load;
    if (free_after_load < 8192L) BUDGET_FAIL(); /* comfortable headroom, not just "didn't crash" */

    /* A handful of edits at this document's real size, proving the
       editing engine doesn't break down beyond the tiny fixtures the
       earlier smoke checks use. */
    pos = wp_pos_doc_end(&doc);
    for (i = 0; i < 20; i++) {
        if (wp_edit_insert_text(&doc, &journal, pos, (const u8 *)"x", 1, &out_pos) != WP_OK) {
            BUDGET_FAIL();
            break;
        }
        pos = out_pos;
    }
    for (i = 0; i < 10; i++) {
        wp_pos prev = wp_pos_prev(&doc, pos);
        if (prev.section == pos.section && prev.paragraph == pos.paragraph && prev.run == pos.run) {
            if (wp_edit_delete_range(&doc, &journal, prev.section, prev.paragraph,
                                      (u16)prev.run, prev.offset, pos.offset) != WP_OK) {
                BUDGET_FAIL();
                break;
            }
        }
        pos = prev;
    }

    /* Save, as File > Save makes it: streamed into the file through
       exportsink.h, never the whole file in one block (gap analysis
       step 4; with the file built whole first, this was the step that
       ran out of memory on a 1MB Mega STE). */
    if (plat_file_open(scratch_path, PLAT_FILE_WRITE, &f) == WP_OK) {
        if (format_txt_export_stream(&doc, budget_sink, f, &export_needed) != WP_OK) BUDGET_FAIL();
        if (plat_file_flush(f) != WP_OK) BUDGET_FAIL();
        plat_file_close(f);
    } else {
        BUDGET_FAIL();
    }
    plat_file_delete(scratch_path);

    wp_undo_journal_free(&journal);
    wp_document_free(&doc);

    free_after_free = Malloc(-1L);
    if (free_after_free_out) *free_after_free_out = free_after_free;

    /* The real leak signal: mintlib's malloc() claims a heap pool from
       GEMDOS once at startup and manages it internally, so Malloc(-1L)
       does NOT move for allocation traffic this small -- confirmed
       empirically during development (identical readings at all three
       checkpoints even before this counter existed). mem_atari_live_count()
       counts actual mem_alloc/mem_free calls directly, mirroring
       platform/host/mem_host.c's leak-counter pattern the host test
       suite already relies on. */
    if (mem_atari_live_count() != 0) BUDGET_FAIL();

    return ok;
}

wp_bool wp_atari_rtf_spell_selfcheck(void)
{
    static const char scratch_rtf_path[] = "C:\\WPTEST.RTF";
    static const char scratch_dict_path[] = "C:\\WPTEST.DIC";
    static const char sample_text[] = "hello world\n";
    static const char dict_contents[] = "cat\ndog\nhello\nworld\n";
    wp_document doc;
    u32 rtf_needed;
    u8 *rtf_buf;
    plat_file *f;
    wp_bool ok = WP_TRUE;
    spell_dict *dict;
    wp_bool known;
    char suggestions[3][SPELL_MAX_WORD_LEN];
    u32 sugg_count;

    if (!str_ends_with_ci("REPORT.RTF", ".RTF")) return WP_FALSE;
    if (str_ends_with_ci("REPORT.TXT", ".RTF")) return WP_FALSE;
    if (!str_ends_with_ci(".RTF", ".RTF")) return WP_FALSE;

    /* RTF export -> real plat_file_write -> real plat_file_read ->
       RTF import -> txt export, proving format_rtf_* actually runs
       (not just cross-compiles) through this target's real file I/O. */
    if (format_txt_import((const u8 *)sample_text, (u32)strlen(sample_text), &doc) != WP_OK) return WP_FALSE;

    format_rtf_export(&doc, NULL, 0, &rtf_needed);
    rtf_buf = (u8 *)mem_alloc(rtf_needed);
    if (rtf_buf == NULL) { wp_document_free(&doc); return WP_FALSE; }

    if (format_rtf_export(&doc, rtf_buf, rtf_needed, &rtf_needed) != WP_OK) ok = WP_FALSE;
    wp_document_free(&doc);

    if (ok) {
        if (plat_file_open(scratch_rtf_path, PLAT_FILE_WRITE, &f) != WP_OK) {
            ok = WP_FALSE;
        } else {
            if (plat_file_write(f, rtf_buf, rtf_needed) != WP_OK) ok = WP_FALSE;
            plat_file_close(f);
        }
    }
    mem_free(rtf_buf);

    if (ok) {
        u8 readback[512];
        u32 read_len;

        if (plat_file_open(scratch_rtf_path, PLAT_FILE_READ, &f) != WP_OK) {
            ok = WP_FALSE;
        } else {
            if (plat_file_read(f, readback, (u32)sizeof(readback), &read_len) != WP_OK) ok = WP_FALSE;
            plat_file_close(f);

            if (ok) {
                wp_document roundtrip_doc;
                if (format_rtf_import(readback, read_len, &roundtrip_doc) != WP_OK) {
                    ok = WP_FALSE;
                } else {
                    u32 export_needed;
                    u8 txt_buf[64];

                    format_txt_export(&roundtrip_doc, NULL, 0, &export_needed);
                    if (export_needed > sizeof(txt_buf)) {
                        ok = WP_FALSE;
                    } else if (format_txt_export(&roundtrip_doc, txt_buf, export_needed, &export_needed) != WP_OK) {
                        ok = WP_FALSE;
                    } else if (export_needed != (u32)strlen(sample_text) ||
                               memcmp(txt_buf, sample_text, export_needed) != 0) {
                        ok = WP_FALSE;
                    }
                    wp_document_free(&roundtrip_doc);
                }
            }
        }
    }
    plat_file_delete(scratch_rtf_path);

    if (!ok) return WP_FALSE;

    /* Spell dictionary lookups through real plat_file_seek/read
       (services/spell/spell.c's binary search) against a scratch
       dictionary this test writes itself -- no shipped dictionary
       asset needed for CI; see docs/atari-platform.md for the real-
       deployment convention (C:\WPSPELL.DIC, get_spell_dict above). */
    if (plat_file_open(scratch_dict_path, PLAT_FILE_WRITE, &f) != WP_OK) return WP_FALSE;
    if (plat_file_write(f, (const u8 *)dict_contents, (u32)strlen(dict_contents)) != WP_OK) {
        plat_file_close(f);
        plat_file_delete(scratch_dict_path);
        return WP_FALSE;
    }
    plat_file_close(f);

    if (spell_dict_open(scratch_dict_path, &dict) != WP_OK) {
        plat_file_delete(scratch_dict_path);
        return WP_FALSE;
    }

    if (spell_check_word(dict, (const u8 *)"hello", 5, &known) != WP_OK || known != WP_TRUE) ok = WP_FALSE;
    if (spell_check_word(dict, (const u8 *)"zzqx", 4, &known) != WP_OK || known != WP_FALSE) ok = WP_FALSE;
    if (spell_suggest(dict, (const u8 *)"helo", 4, suggestions, 3, &sugg_count) != WP_OK) ok = WP_FALSE;
    if (sugg_count == 0) ok = WP_FALSE; /* "helo" -> "hello" is one insertion away */

    spell_dict_close(dict);
    plat_file_delete(scratch_dict_path);

    return ok;
}

/* extract_word_before_cursor() walks backward from the cursor over any
   non-alpha bytes FIRST, then over the alpha run behind them -- so it
   finds the nearest preceding word even when the cursor sits in
   trailing whitespace/punctuation, not just when it's immediately
   adjacent to a word. Deliberate (a forgiving "look up what I just
   typed" behavior, the same spirit as many editors' Ctrl+Backspace),
   not an accident -- this selfcheck's offset=6 case exists specifically
   to pin that behavior down, not just the immediately-adjacent case. */
/* WordStar import, on real 68000 hardware.
 *
 * Worth running on target rather than trusting the host tests alone,
 * because this parser's one platform-sensitive operation is exactly the
 * thing that differs here: it masks bit 7 off every text byte. m68k GCC
 * makes `char` SIGNED by default, so a high-bit byte is negative, and
 * any place the format touched a plain char instead of u8 would sign-
 * extend and corrupt text that the host build handles perfectly. This
 * proves the whole path -- soft returns, the high-bit flag, style
 * toggles -- against the compiler that actually ships. */
wp_bool wp_atari_wordstar_selfcheck(void)
{
    static const u8 ws[] = {
        'W','r','a','p','p','e','d' | 0x80u,
        0x8Du, 0x0Au,                       /* soft return: same paragraph */
        'l','i','n','e',
        0x0Du, 0x0Au,                       /* hard return: real break */
        0x02u, 'b','o','l','d', 0x02u,
        0x0Du, 0x0Au
    };
    wp_document doc;
    wp_section *sec;
    wp_paragraph *para;
    const u8 *bytes;
    wp_bool ok = WP_TRUE;

    if (!format_ws_looks_like(ws, (u32)sizeof(ws))) return WP_FALSE;
    if (format_ws_import(ws, (u32)sizeof(ws), &doc) != WP_OK) return WP_FALSE;

    sec = wp_document_section_get(&doc, 0);
    if (sec == NULL || sec->para_count != 2) ok = WP_FALSE;

    if (ok) {
        para = wp_section_paragraph_get(sec, 0);
        /* "Wrapped line" -- the soft return joined, and the flagged 'd'
           survived as 'd' rather than as a sign-extended 0xE4. */
        if (para == NULL || para->run_count != 1) ok = WP_FALSE;
        else {
            bytes = wp_strpool_get(&doc.strings, para->runs[0].text);
            if (para->runs[0].text.length != 12u) ok = WP_FALSE;
            else if (memcmp(bytes, "Wrapped line", 12) != 0) ok = WP_FALSE;
        }
    }

    if (ok) {
        const wp_char_style *cs;
        para = wp_section_paragraph_get(sec, 1);
        if (para == NULL || para->run_count != 1) ok = WP_FALSE;
        else {
            cs = wp_document_cstyle_get(&doc, para->runs[0].style);
            if (cs == NULL || (cs->flags & WP_STYLE_BOLD) == 0) ok = WP_FALSE;
        }
    }

    wp_document_free(&doc);
    return ok;
}

wp_bool wp_atari_thesaurus_selfcheck(void)
{
    static const char text[] = "hello world\n";
    static const char blank_text[] = "   \n";
    u8 word[WP_ATARI_THESAURUS_MAX_WORD_LEN];
    u32 word_len;
    wp_bool ok = WP_TRUE;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &g_doc) != WP_OK) return WP_FALSE;
    g_ctx.doc_loaded = WP_TRUE;

    /* cursor at document end ("hello world|") -> "world" */
    (*wp_keymap_cursor(&g_ctx)) = wp_pos_doc_end(&g_doc);
    if (!extract_word_before_cursor(word, &word_len) || word_len != 5 ||
        memcmp(word, "world", 5) != 0) {
        ok = WP_FALSE;
    }

    /* cursor at the very start of the run -> nothing before it at all */
    (*wp_keymap_cursor(&g_ctx)).offset = 0;
    if (extract_word_before_cursor(word, &word_len)) ok = WP_FALSE;

    /* cursor right after "hello" ("hello| world") -> "hello" */
    (*wp_keymap_cursor(&g_ctx)).offset = 5;
    if (!extract_word_before_cursor(word, &word_len) || word_len != 5 ||
        memcmp(word, "hello", 5) != 0) {
        ok = WP_FALSE;
    }

    /* cursor after the space, before "world" ("hello |world") -- skips
       back over the space to find "hello", the nearest preceding word */
    (*wp_keymap_cursor(&g_ctx)).offset = 6;
    if (!extract_word_before_cursor(word, &word_len) || word_len != 5 ||
        memcmp(word, "hello", 5) != 0) {
        ok = WP_FALSE;
    }

    wp_document_free(&g_doc);
    g_ctx.doc_loaded = WP_FALSE;

    /* a run with no alpha bytes anywhere before the cursor -> no word,
       not just "no word immediately adjacent" */
    if (format_txt_import((const u8 *)blank_text, (u32)strlen(blank_text), &g_doc) != WP_OK) return WP_FALSE;
    g_ctx.doc_loaded = WP_TRUE;
    (*wp_keymap_cursor(&g_ctx)) = wp_pos_doc_end(&g_doc);
    if (extract_word_before_cursor(word, &word_len)) ok = WP_FALSE;

    wp_document_free(&g_doc);
    g_ctx.doc_loaded = WP_FALSE;

    return ok;
}

wp_bool wp_atari_grammar_check_selfcheck(void)
{
    wp_bool ok = WP_TRUE;
    u32 sec_idx, para_idx;
    wp_section *sec;
    wp_paragraph *para;
    wp_span span1, span2;
    u16 run_idx;
    u8 out_buf[64];
    u32 out_len;
    u8 canned[32];
    u32 canned_len;
    wp_atari_grammar_issue issue;

    if (wp_document_init(&g_doc) != WP_OK) return WP_FALSE;
    g_ctx.doc_loaded = WP_TRUE;

    wp_document_section_add(&g_doc, &sec_idx);
    sec = wp_document_section_get(&g_doc, sec_idx);
    wp_section_paragraph_add(sec, &para_idx);
    para = wp_section_paragraph_get(sec, para_idx);

    /* Two runs: "plain " (6 bytes) + "bold" (4 bytes) -- paragraph text
       "plain bold" (10 bytes), style boundary at byte offset 6. (para
       itself stays valid across wp_paragraph_run_add below -- only
       para->runs' internal buffer can be reallocated, per docmodel.h;
       run_insert_at in edit.c relies on the exact same fact.) */
    wp_strpool_append(&g_doc.strings, (const u8 *)"plain ", 6, &span1);
    wp_paragraph_run_add(para, span1, g_doc.default_cstyle, &run_idx);
    wp_strpool_append(&g_doc.strings, (const u8 *)"bold", 4, &span2);
    wp_paragraph_run_add(para, span2, g_doc.default_cstyle, &run_idx);

    (*wp_keymap_cursor(&g_ctx)).section = sec_idx;
    (*wp_keymap_cursor(&g_ctx)).paragraph = para_idx;
    (*wp_keymap_cursor(&g_ctx)).run = 0;
    (*wp_keymap_cursor(&g_ctx)).offset = 0;

    /* extract_current_paragraph_text concatenates both runs regardless
       of the style boundary between them. */
    if (!extract_current_paragraph_text(out_buf, (u32)sizeof(out_buf), &out_len) ||
        out_len != 10 || memcmp(out_buf, "plain bold", 10) != 0) {
        ok = WP_FALSE;
    }

    /* [0,5) "plain" sits entirely inside run 0. */
    {
        u16 ri; u32 rs, re;
        if (!map_paragraph_offset_to_run(0, 5, &ri, &rs, &re) || ri != 0 || rs != 0 || re != 5) {
            ok = WP_FALSE;
        }
    }
    /* [6,10) "bold" sits entirely inside run 1. */
    {
        u16 ri; u32 rs, re;
        if (!map_paragraph_offset_to_run(6, 10, &ri, &rs, &re) || ri != 1 || rs != 0 || re != 4) {
            ok = WP_FALSE;
        }
    }
    /* [4,8) "n bo" straddles the run boundary at 6 -- must decline
       rather than guess which run to touch. */
    {
        u16 ri; u32 rs, re;
        if (map_paragraph_offset_to_run(4, 8, &ri, &rs, &re)) ok = WP_FALSE;
    }

    /* decode_grammar_issue_at against a hand-built canned response: one
       issue (start_offset=6, span_len=4, message="msg", suggestion="fix")
       -- same wire shape host/tests/test_offload.c's grammar_issue_at()
       proves on the host side, exercised here against THIS app's own
       independent decode loop. */
    canned_len = 0;
    be_write16(canned + canned_len, 1); canned_len += 2;
    be_write16(canned + canned_len, 6); canned_len += 2;
    be_write16(canned + canned_len, 4); canned_len += 2;
    be_write16(canned + canned_len, 3); canned_len += 2;
    memcpy(canned + canned_len, "msg", 3); canned_len += 3;
    be_write16(canned + canned_len, 3); canned_len += 2;
    memcpy(canned + canned_len, "fix", 3); canned_len += 3;

    if (!decode_grammar_issue_at(canned, canned_len, 0, &issue) ||
        issue.start_offset != 6 || issue.span_len != 4 ||
        strcmp(issue.message, "msg") != 0 || strcmp(issue.suggestion, "fix") != 0) {
        ok = WP_FALSE;
    }
    if (decode_grammar_issue_at(canned, canned_len, 1, &issue)) ok = WP_FALSE; /* out of range */

    /* M8 T8.2: grammar_lite_check() itself (services/grammar) is already
       covered thoroughly by host/tests/test_grammar.c, but ONLY as
       compiled by the host cc -- proving the exact same source actually
       behaves correctly once cross-compiled for m68k and run under real
       CPU emulation is exactly the kind of "don't assume host behavior
       transfers" check this project applies elsewhere (the same reason
       wp_atari_rtf_spell_selfcheck() re-exercises spell_check_word/
       spell_suggest here rather than trusting host/tests/test_spell.c
       alone). One representative issue is enough: the rule logic itself
       is already exhaustively proven on host. */
    {
        static const char gtext[] = "this the the works";
        grammar_issue gout[4];
        u32 gcount = grammar_lite_check((const u8 *)gtext, (u32)strlen(gtext), gout, 4);
        wp_bool saw_capital = WP_FALSE, saw_doubled = WP_FALSE;
        u32 gi;

        for (gi = 0; gi < gcount; gi++) {
            if (strcmp(gout[gi].message, "Missing capital letter") == 0) saw_capital = WP_TRUE;
            if (strcmp(gout[gi].message, "Repeated word") == 0) saw_doubled = WP_TRUE;
        }
        if (!saw_capital || !saw_doubled) ok = WP_FALSE;
    }

    wp_document_free(&g_doc);
    g_ctx.doc_loaded = WP_FALSE;

    return ok;
}

wp_bool wp_atari_chat_selfcheck(void)
{
    offload_capabilities caps;
    wp_bool ok = WP_TRUE;

    /* Pure bit-math over a hand-built caps struct, not a real gateway
       round trip -- proves offload_caps_supports() itself, the shared
       pre-check every offload-consuming action (Chat, and since M15,
       Insert Image) relies on before ever building a request. IMAGE is
       now included as a REAL supported bit (M15 T15.4) rather than the
       permanently-absent one it used to be -- do_insert_image()'s own
       real round trip against a real gateway is proven separately by
       host/tests/test_image_convert.c and the CI matrix's real
       screenshot verification, not by this function. */
    memset(&caps, 0, sizeof(caps));
    caps.ops_supported = (1uL << OFFLOAD_THESAURUS) | (1uL << OFFLOAD_CHAT) | (1uL << OFFLOAD_IMAGE) |
                         (1uL << OFFLOAD_DICTATE);

    if (!offload_caps_supports(&caps, OFFLOAD_CHAT)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_IMAGE)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_DICTATE)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_THESAURUS)) ok = WP_FALSE;
    if (offload_caps_supports(&caps, OFFLOAD_GRAMMAR_CHECK)) ok = WP_FALSE;

    return ok;
}

/* M8.5: a small, fixed-size system font used ONLY for the status line's
   own height/drawing -- deliberately independent of the document's
   current cstyle (which changes per run, per toggle) so the reserved
   strip's height never shifts underneath the document as the user
   types. 8pt (160 twips), the smallest step in g_font_sizes_twips. */
/* The UI scale (rulerbar.h): 1, or 2 or 3 on a graphics card's wide
   screen, from config's uiscale -- the status line's face and the
   toolbar sized by it. Set once the screen is open. */
static i32 g_ui_scale = 1;
static u8  g_ui_scale_setting = 0;
#define WP_ATARI_STATUSLINE_SIZE_TWIPS (160 * g_ui_scale)

/* Shared by the vi-mode status bar and the help hint bar/body text
   below -- both need "how tall is one line of some font, in pixels"
   from real plat_font_metrics_get, never a hardcoded guess (matters
   concretely given ST Low's own documented "notoriously tight" 40-
   column/200-row budget). */
/* The window's own furniture -- status line, ruler bar, help pager -- is
   drawn in the screen's face and must be measured in it. Paper metrics
   (papermetrics.h, on by default) are for laying a document out as it
   will print: a status bar sized from a printed 8 pt line was shorter
   than the system font drawn in it, and ST High cut its text off. */
static wp_bool ui_metrics_begin(void)
{
    wp_bool paper = plat_metrics_paper();

    plat_metrics_set_paper(WP_FALSE);
    return paper;
}

static void ui_metrics_end(wp_bool paper)
{
    plat_metrics_set_paper(paper);
}

static i32 font_line_height_px(i32 size_twips)
{
    plat_font *font;
    plat_font_metrics fm;
    i32 h_px;
    wp_bool paper = ui_metrics_begin();

    if (plat_font_open((const u8 *)"", 0, size_twips, 0, &font) != WP_OK) { ui_metrics_end(paper); return 0; }
    plat_font_metrics_get(font, &fm);
    h_px = atari_twips_to_px_y(fm.ascent + fm.descent + fm.leading);
    plat_font_close(font);
    ui_metrics_end(paper);
    return h_px;
}

static i32 statusline_height_px(void)
{
    return font_line_height_px(WP_ATARI_STATUSLINE_SIZE_TWIPS);
}

/* Page view's x conversions, for the ruler over the page (pagecanvas.h). */
static i32 pv_twips_to_x(i32 t) { return wp_pagecanvas_zx(&g_ctx.canvas, t); }
static i32 pv_x_to_twips(i32 x) { return wp_pagecanvas_tx(&g_ctx.canvas, x); }

/* The ruler bar's place at the top of the work area (rulerbar.h). On a
   screen whose pixels are much taller than wide -- medium resolution,
   640x200 -- the icons fold to eight rows so they keep their shape. A
   window too short to hold the bar and a line of text gets none. */
static wp_bool atari_rulerbar(GRECT work, wp_rulerbar *rb)
{
    i32 tall = (atari_twips_to_px_y(1440) * 4 < atari_twips_to_px_x(1440) * 3);

    rb->x = work.g_x;
    rb->y = work.g_y;
    rb->w = work.g_w;
    rb->icon_rows = tall ? 8 : 16;
    /* 16 colours or more draw the bar as a panel of raised buttons,
       which want a little more room round the icon than a flat frame. */
    rb->colors = atari_screen_max_colors();
    rb->bevel = WP_FALSE;
    rb->scale = g_ui_scale;
    rb->button_w = ((rb->colors >= 16) ? 22 : 20) * g_ui_scale;
    rb->button_h = (rb->icon_rows + ((rb->colors >= 16) ? 4 : 2)) * g_ui_scale;
    rb->scale_h = statusline_height_px() + (tall ? 2 : 4) * g_ui_scale;
    rb->origin_x = work.g_x;
    rb->twips_to_x = atari_twips_to_px_x;
    rb->x_to_twips = atari_px_to_twips_x;
    if (g_ctx.page_view && g_ctx.canvas.page_count > 0) {
        /* Page view: the ruler over the page's text column, at its zoom. */
        const wp_pos *cur = wp_keymap_cursor(&g_ctx);
        const wp_section *sec = &g_doc.sections[cur->section < g_doc.section_count ? cur->section : 0];
        i32 pw = wp_pagecanvas_zx(&g_ctx.canvas, sec->page_width);
        rb->origin_x = work.g_x + (g_ctx.canvas.canvas_w - pw) / 2 - g_ctx.canvas.scroll_x +
                       wp_pagecanvas_zx(&g_ctx.canvas, sec->margin_left);
        rb->twips_to_x = pv_twips_to_x;
        rb->x_to_twips = pv_x_to_twips;
    }
    return (wp_bool)(wp_rulerbar_height(rb) * 3 < work.g_h);
}

static i32 atari_rulerbar_h(GRECT work)
{
    wp_rulerbar rb;
    return atari_rulerbar(work, &rb) ? wp_rulerbar_height(&rb) : 0;
}

/* The bar is repainted only when it could look different (its
   signature changed) or when the AES damaged it (WM_REDRAW and friends
   set g_rulerbar_damaged); a keystroke that changes neither costs
   nothing here. See wp_rulerbar_signature. */
static u32 g_rulerbar_sig = 0;
static wp_bool g_rulerbar_damaged = WP_TRUE;

/* Paints the bar; the caller has set the clip. */
static void paint_rulerbar_body(short window_handle, VdiHdl vdi, GRECT work, const short *clip)
{
    atari_gc gc;
    plat_font *font;
    plat_font_metrics fm;
    wp_rulerbar rb;

    if (!g_ctx.doc_loaded || !atari_rulerbar(work, &rb)) return;
    if (!g_rulerbar_damaged && wp_rulerbar_signature(&rb, &g_ctx) == g_rulerbar_sig) return;
    memset(&gc, 0, sizeof(gc));   /* every field, now and later */
    gc.vdi = vdi;
    gc.window_handle = window_handle;
    /* The icons are blits, which ignore vs_clip: they keep to the
       redraw rectangle the caller clipped to. */
    gc.clip_on = 1;
    gc.clip[0] = clip[0]; gc.clip[1] = clip[1]; gc.clip[2] = clip[2]; gc.clip[3] = clip[3];
    if (plat_font_open((const u8 *)"", 0, WP_ATARI_STATUSLINE_SIZE_TWIPS, 0, &font) != WP_OK) return;
    plat_font_metrics_get(font, &fm);
    wp_rulerbar_paint((plat_gc *)&gc, font, atari_twips_to_px_y(fm.ascent), &rb, &g_ctx);
    plat_font_close(font);
}

/* paint_rulerbar_body, measured in the screen's own face (ui_metrics_begin). */
static void paint_rulerbar(short window_handle, VdiHdl vdi, GRECT work, const short *clip)
{
    wp_bool paper = ui_metrics_begin();

    paint_rulerbar_body(window_handle, vdi, work, clip);
    ui_metrics_end(paper);
}

/* Clips to one rectangle of the AES's list, intersected with `area`:
   vs_clip for what the VDI draws, and the gc's own clip for the blits
   vs_clip does not stop. FALSE, and nothing set, when the two do not
   meet. Furniture painted outside redraw_window's document loop walks
   the list with this, so a dialog or another window over ours is left
   alone. */
static wp_bool clip_to_rect(VdiHdl vdi, atari_gc *gc, GRECT r, GRECT area, short pxy[4])
{
    i32 x1 = r.g_x > area.g_x ? r.g_x : area.g_x;
    i32 y1 = r.g_y > area.g_y ? r.g_y : area.g_y;
    i32 x2 = (r.g_x + r.g_w < area.g_x + area.g_w ? r.g_x + r.g_w : area.g_x + area.g_w) - 1;
    i32 y2 = (r.g_y + r.g_h < area.g_y + area.g_h ? r.g_y + r.g_h : area.g_y + area.g_h) - 1;

    if (x2 < x1 || y2 < y1) return WP_FALSE;
    pxy[0] = (short)x1; pxy[1] = (short)y1; pxy[2] = (short)x2; pxy[3] = (short)y2;
    vs_clip(vdi, 1, pxy);
    gc->clip_on = 1;
    gc->clip[0] = pxy[0]; gc->clip[1] = pxy[1]; gc->clip[2] = pxy[2]; gc->clip[3] = pxy[3];
    return WP_TRUE;
}

/* Paints the reserved bottom strip showing vi-mode's current mode (and,
   in Command-line mode, the ':'/'/' buffer being typed) -- see
   platform/common/statusline.h. Always repaints in full (the strip is
   small and its content can change on every keystroke, unlike the
   document body's damaged-rectangle tracking above), once for each
   rectangle of the AES's list that meets it: it is called after
   redraw_window's own per-rectangle document loop has finished, and
   painting the whole strip drew it over whatever covered the window's
   foot -- another window, an alert. A no-op if no document is loaded
   (nothing to show a vi-mode state for) or the window is too short to
   fit the bar. */
static void paint_status_line_body(short window_handle, VdiHdl vdi, GRECT full_work, i32 bar_h_px)
{
    atari_gc gc;
    plat_font *font;
    wp_vi_status_view view;
    char mode_buf[96];   /* the mode or prompt, then "Page N of M" after its terminator */
    short pxy[4] = { 0, 0, 0, 0 };
    GRECT strip, r;

    if (!g_ctx.doc_loaded || bar_h_px <= 0 || bar_h_px > full_work.g_h) return;

    memset(&gc, 0, sizeof(gc));   /* every field, now and later */
    gc.vdi = vdi;
    gc.window_handle = window_handle;

    strip = full_work;
    strip.g_y = (short)(full_work.g_y + full_work.g_h - bar_h_px);
    strip.g_h = (short)bar_h_px;

    if (plat_font_open((const u8 *)"", 0, WP_ATARI_STATUSLINE_SIZE_TWIPS, 0, &font) != WP_OK) font = NULL;
    /* wp_keymap_get_status_view already folds the Command-line
       buffer into its one composed mode string and leaves
       pending_count/pending_cmd at 0/NULL -- see its own header
       comment for why (no per-mode accessor exists yet that
       wouldn't be more confusing shown alone; a documented, minor
       gap, not fixed here). */
    if (font != NULL) wp_keymap_get_status_view(&g_ctx, mode_buf, (u32)sizeof(mode_buf), &view);

    wind_get_grect(window_handle, WF_FIRSTXYWH, &r);
    while (r.g_w > 0 && r.g_h > 0) {
        if (clip_to_rect(vdi, &gc, r, strip, pxy)) {
            if (font != NULL) {
                wp_statusline_paint((plat_gc *)&gc, font, (i32)strip.g_x, (i32)strip.g_y,
                                     (i32)strip.g_w, bar_h_px, &view);
            }
            /* A rule along its top. The bar's grey is white on a monochrome
               screen, and without a line the document's last row -- cut where
               the bar begins, as the view's last row always is -- read as text
               run into the status line (tos-47, TOS 5 and 3.06 on a TT's
               640x400). */
            plat_fill_rect((plat_gc *)&gc, (i32)strip.g_x, (i32)strip.g_y, (i32)strip.g_w, 1, 0, 0, 0);
        }
        wind_get_grect(window_handle, WF_NEXTXYWH, &r);
    }
    if (font != NULL) plat_font_close(font);
    vs_clip(vdi, 0, pxy);
}

/* paint_status_line_body, measured in the screen's own face (ui_metrics_begin). */
static void paint_status_line(short window_handle, VdiHdl vdi, GRECT full_work, i32 bar_h_px)
{
    wp_bool paper = ui_metrics_begin();

    paint_status_line_body(window_handle, vdi, full_work, bar_h_px);
    ui_metrics_end(paper);
}

/* A long job's progress (M32, Tools > Translate): the status line,
   which shows g_ctx.busy while it is set, put on the screen now; and
   whether Esc was pressed since the last look, from the keyboard events
   waiting, without waiting for one. Other keys pressed meanwhile are
   dropped: nothing should be typed into a document being translated. */
static wp_bool atari_busy_poll(wp_app_ctx *ctx)
{
    GRECT work;
    i32 bar_h;
    short ev, mx, my, mb, ks, key, br;
    short msg[8];

    (void)ctx;
    if (g_window_handle >= 0) {
        wind_get_grect(g_window_handle, WF_WORKXYWH, &work);
        bar_h = statusline_height_px();
        if (bar_h > 0 && bar_h <= work.g_h) {
            wind_update(BEG_UPDATE);
            graf_mouse(M_OFF, (const MFORM *)0);
            paint_status_line(g_window_handle, g_window_vdi, work, bar_h);
            graf_mouse(M_ON, (const MFORM *)0);
            wind_update(END_UPDATE);
        }
    }
    for (;;) {
        ev = WP_EVNT_MULTI(MU_KEYBD | MU_TIMER, 0, 0, 0,
                           0, 0, 0, 0, 0,
                           0, 0, 0, 0, 0,
                           msg, 0UL,
                           &mx, &my, &mb, &ks, &key, &br);
        if (!(ev & MU_KEYBD)) break;
        if ((key & 0xFF) == 0x1B) return WP_TRUE;
    }
    return WP_FALSE;
}

/* 10pt -- comfortably readable for help prose, smaller than the
   document's own 12pt default so more of it fits on ST Low's tight
   40-column/200-row screen. */
#define WP_ATARI_HELP_BODY_SIZE_TWIPS 200

/* Paints the help pager full-screen (replacing the document body and
   the vi-mode status bar entirely while g_help_active is set -- see
   wp_dispatch_key/redraw_window) plus a small fixed hint bar along the
   bottom, reusing wp_statusline_paint for that hint the same way the
   vi-mode status bar does: platform/common/statusline.c is deliberately
   generic ("usable by anything that wants a labeled status strip, not
   hard-wired to vi-mode specifically", per its own header comment), and
   a static hint string is exactly that. */
static void paint_help_body(short window_handle, VdiHdl vdi)
{
    atari_gc gc;
    GRECT work;
    plat_font *body_font;
    plat_font *hint_font = NULL;
    i32 hint_bar_h_px, body_line_h_px, body_h_px, body_ascent_px = 0;
    short pxy[4] = { 0, 0, 0, 0 };
    GRECT r, hint_area;
    wp_vi_status_view view;
    static const u8 hint[] = "HELP -- j/k select, Enter follow, Backspace back, Esc/q close";

    wind_get_grect(window_handle, WF_WORKXYWH, &work);
    memset(&gc, 0, sizeof(gc));   /* every field, now and later */
    gc.vdi = vdi;
    gc.window_handle = window_handle;

    hint_bar_h_px = statusline_height_px();
    if (hint_bar_h_px > work.g_h) hint_bar_h_px = 0;
    body_line_h_px = font_line_height_px(WP_ATARI_HELP_BODY_SIZE_TWIPS);
    body_h_px = work.g_h - hint_bar_h_px;
    if (body_h_px < 0) body_h_px = 0;
    hint_area = work;
    hint_area.g_y = (short)(work.g_y + work.g_h - hint_bar_h_px);
    hint_area.g_h = (short)hint_bar_h_px;

    if (plat_font_open((const u8 *)"", 0, WP_ATARI_HELP_BODY_SIZE_TWIPS, 0, &body_font) != WP_OK) body_font = NULL;
    if (hint_bar_h_px > 0 &&
        plat_font_open((const u8 *)"", 0, WP_ATARI_STATUSLINE_SIZE_TWIPS, 0, &hint_font) != WP_OK) hint_font = NULL;
    view.mode_label_utf8 = hint;
    view.mode_label_len = (u32)(sizeof(hint) - 1);
    view.pending_count = 0;
    view.pending_cmd_utf8 = NULL;
    view.pending_cmd_len = 0;
    view.where_utf8 = NULL;
    view.where_len = 0;

    /* Once for each rectangle of the AES's list, like the document: the
       pager painted its whole work area and drew itself over a window or
       an alert that covered part of it. */
    wind_get_grect(window_handle, WF_FIRSTXYWH, &r);
    while (r.g_w > 0 && r.g_h > 0) {
        if (clip_to_rect(vdi, &gc, r, work, pxy)) {
            vsf_interior(vdi, FIS_SOLID);
            vsf_color(vdi, G_WHITE);
            v_bar(vdi, pxy);

            if (body_font != NULL) {
                /* wp_help_view_paint positions text by BASELINE (plat_draw_text's
                   own convention, matching v_gtext) -- ascent_px tells it where
                   row 0's baseline sits below the viewport's own top edge. A
                   bare y_px with no ascent offset drew row 0's ascending strokes
                   above the viewport entirely -- a real bug found and fixed via
                   Amiga's own Phase 6 interactive verification (see
                   help_view.h's own comment), latent here too since this pager
                   was never interactively exercised end to end. */
                plat_font_metrics body_fm;
                if (body_ascent_px == 0 && plat_font_metrics_get(body_font, &body_fm) == WP_OK) {
                    body_ascent_px = atari_twips_to_px_y(body_fm.ascent);
                }
                wp_help_view_paint((plat_gc *)&gc, body_font, work.g_x, work.g_y, work.g_w, body_h_px,
                                    atari_px_to_twips_x((i32)work.g_w), body_line_h_px, body_ascent_px, &g_help_view);
            }

            if (hint_font != NULL && clip_to_rect(vdi, &gc, r, hint_area, pxy)) {
                wp_statusline_paint((plat_gc *)&gc, hint_font, (i32)hint_area.g_x, (i32)hint_area.g_y,
                                     (i32)work.g_w, hint_bar_h_px, &view);
            }
        }
        wind_get_grect(window_handle, WF_NEXTXYWH, &r);
    }
    if (body_font != NULL) plat_font_close(body_font);
    if (hint_font != NULL) plat_font_close(hint_font);
    vs_clip(vdi, 0, pxy);
}

/* paint_help_body, measured in the screen's own face (ui_metrics_begin). */
static void paint_help(short window_handle, VdiHdl vdi)
{
    wp_bool paper = ui_metrics_begin();

    paint_help_body(window_handle, vdi);
    ui_metrics_end(paper);
}

/* ---- The Chat window ------------------------------------------------
   Tools > Chat's replies, kept as a transcript (chatlog.h) in a window
   of their own beside the document: it can stay open at the side of a
   large screen, and a reply is never cut to fit an alert. The window is
   the help pager's text (wp_help_view_paint) in a GEM window with a
   vertical slider, and under it a line to type the next question in:
   while the window is in front, typing goes there and Return asks it
   (wp_chatlog_input_feed); a key the line has no use for -- a Ctrl
   chord, a function key -- brings the document forward and goes to it.
   The info line says what the questions are about: the text that was
   selected when Tools > Chat opened the window, if any. Closing it keeps
   the transcript, which the next Chat shows again. */
static short g_chat_win = -1;

#define WP_ATARI_CHAT_ELEMS (NAME | INFO | MOVER | CLOSER | SIZER | FULLER | VSLIDE | UPARROW | DNARROW)
#define WP_ATARI_CHAT_INDENT_PX 4
#define WP_ATARI_CHAT_TOP_PX 3   /* the first row clear of the title bar */

typedef struct {
    GRECT work, text, input;   /* the window; the transcript; the line typed in */
    plat_font *font;
    i32 line_h, ascent, width_twips;
    u32 rows, total;
} chat_geom;

static char g_chat_info[80];          /* WF_INFO keeps the pointer: static */

/* The window's text metrics now, in the screen's face; the font is the
   caller's to close (chat_geom_end). */
static wp_bool chat_geom_begin(chat_geom *g)
{
    plat_font_metrics fm;

    wind_get_grect(g_chat_win, WF_WORKXYWH, &g->work);
    g->line_h = font_line_height_px(WP_ATARI_HELP_BODY_SIZE_TWIPS);
    if (g->line_h <= 0 ||
        plat_font_open((const u8 *)"", 0, WP_ATARI_HELP_BODY_SIZE_TWIPS, 0, &g->font) != WP_OK) return WP_FALSE;
    g->ascent = plat_font_metrics_get(g->font, &fm) == WP_OK ? atari_twips_to_px_y(fm.ascent) : 0;
    g->width_twips = atari_px_to_twips_x((i32)g->work.g_w - 2 * WP_ATARI_CHAT_INDENT_PX);
    /* The input line along the foot, under a rule; the transcript above. */
    g->input = g->work;
    g->input.g_h = (short)(g->line_h + 2 * WP_ATARI_CHAT_TOP_PX + 1);
    if (g->input.g_h > g->work.g_h) g->input.g_h = g->work.g_h;
    g->input.g_y = (short)(g->work.g_y + g->work.g_h - g->input.g_h);
    g->text = g->work;
    g->text.g_h = (short)(g->work.g_h - g->input.g_h);
    g->rows = g->text.g_h > WP_ATARI_CHAT_TOP_PX ? (u32)((g->text.g_h - WP_ATARI_CHAT_TOP_PX) / g->line_h) : 0;
    if (g->rows == 0) g->rows = 1;
    g->total = wp_help_view_row_count(g->font, g->width_twips, &g_chat.view);
    return WP_TRUE;
}

/* Keeps the scroll within the text and the slider honest. */
static void chat_geom_end(chat_geom *g)
{
    u32 max_top = g->total > g->rows ? g->total - g->rows : 0;
    short size = 1000, pos = 1;

    if (g_chat.view.scroll_row > max_top) g_chat.view.scroll_row = max_top;
    if (g->total > g->rows) size = (short)((1000UL * g->rows) / g->total);
    if (max_top > 0) pos = (short)(1 + (999UL * g_chat.view.scroll_row) / max_top);
    wind_set(g_chat_win, WF_VSLSIZE, size < 1 ? 1 : size, 0, 0, 0);
    wind_set(g_chat_win, WF_VSLIDE, pos, 0, 0, 0);
    plat_font_close(g->font);
}

/* The input line: a rule along its top, "> " and what is typed -- its
   end, if it is wider than the window -- and a caret. */
static void paint_chat_input(atari_gc *gc, const chat_geom *g)
{
    i32 x = g->input.g_x + WP_ATARI_CHAT_INDENT_PX, avail, w = 0, caret_x;
    i32 base = g->input.g_y + 1 + WP_ATARI_CHAT_TOP_PX + g->ascent;
    u32 from = 0;

    (void)plat_fill_rect((plat_gc *)gc, g->input.g_x, g->input.g_y, g->input.g_w, g->input.g_h, 255, 255, 255);
    (void)plat_fill_rect((plat_gc *)gc, g->input.g_x, g->input.g_y, g->input.g_w, 1, 0, 0, 0);
    (void)plat_draw_text((plat_gc *)gc, g->font, x, base, (const u8 *)"> ", 2, 0, 0, 0);
    (void)plat_measure_text(g->font, (const u8 *)"> ", 2, &w);
    x += atari_twips_to_px_x(w);
    avail = g->input.g_x + g->input.g_w - WP_ATARI_CHAT_INDENT_PX - WP_ATARI_CARET_W_PX - x;
    for (;;) {   /* the end of the line that fits */
        (void)plat_measure_text(g->font, g_chat.input + from, g_chat.input_len - from, &w);
        if (atari_twips_to_px_x(w) <= avail || from >= g_chat.input_len) break;
        from = utf8_next(g_chat.input, g_chat.input_len, from);
    }
    if (g_chat.input_len > from)
        (void)plat_draw_text((plat_gc *)gc, g->font, x, base, g_chat.input + from, g_chat.input_len - from, 0, 0, 0);
    caret_x = x + (g_chat.input_len > from ? atari_twips_to_px_x(w) : 0);
    (void)plat_fill_rect((plat_gc *)gc, caret_x, g->input.g_y + 1 + WP_ATARI_CHAT_TOP_PX,
                         WP_ATARI_CARET_W_PX, g->line_h, 0, 0, 0);
}

/* The window, within area (a WM_REDRAW's rectangle) or all of it; with
   input_only, just the line typed in, as each key changes it. */
static void paint_chat_part(VdiHdl vdi, const GRECT *area, wp_bool input_only)
{
    wp_bool paper;
    chat_geom g;
    atari_gc gc;
    GRECT r, in;
    short pxy[4];

    if (g_chat_win < 0) return;
    wind_update(BEG_UPDATE);
    graf_mouse(M_OFF, (const MFORM *)0);
    paper = ui_metrics_begin();
    if (chat_geom_begin(&g)) {
        in = g.work;
        if (area != NULL && !rc_intersect((GRECT *)area, &in)) in.g_w = 0;
        chat_geom_end(&g);   /* the scroll clamped before it is drawn */
        (void)chat_geom_begin(&g);
        memset(&gc, 0, sizeof(gc));
        gc.vdi = vdi;
        gc.window_handle = g_chat_win;
        wind_get_grect(g_chat_win, WF_FIRSTXYWH, &r);
        while (in.g_w > 0 && in.g_h > 0 && r.g_w > 0 && r.g_h > 0) {
            GRECT t = in;
            if (!input_only && rc_intersect(&g.text, &t) && clip_to_rect(vdi, &gc, r, t, pxy)) {
                vsf_interior(vdi, FIS_SOLID);
                vsf_color(vdi, G_WHITE);
                v_bar(vdi, pxy);
                wp_help_view_paint((plat_gc *)&gc, g.font, g.text.g_x + WP_ATARI_CHAT_INDENT_PX,
                                    g.text.g_y + WP_ATARI_CHAT_TOP_PX,
                                    g.text.g_w - WP_ATARI_CHAT_INDENT_PX, g.text.g_h - WP_ATARI_CHAT_TOP_PX,
                                    g.width_twips, g.line_h, g.ascent, &g_chat.view);
            }
            t = in;
            if (rc_intersect(&g.input, &t) && clip_to_rect(vdi, &gc, r, t, pxy)) paint_chat_input(&gc, &g);
            wind_get_grect(g_chat_win, WF_NEXTXYWH, &r);
        }
        plat_font_close(g.font);
        vs_clip(vdi, 0, pxy);
    }
    ui_metrics_end(paper);
    graf_mouse(M_ON, (const MFORM *)0);
    wind_update(END_UPDATE);
}

static void paint_chat(VdiHdl vdi, const GRECT *area)
{
    paint_chat_part(vdi, area, WP_FALSE);
}

/* Scrolls to the newest reply (to_end) or by delta rows, then repaints. */
static void chat_scroll(VdiHdl vdi, wp_bool to_end, i32 delta)
{
    wp_bool paper = ui_metrics_begin();
    chat_geom g;

    if (chat_geom_begin(&g)) {
        if (to_end) g_chat.view.scroll_row = g.total > g.rows ? g.total - g.rows : 0;
        else if (delta < 0) g_chat.view.scroll_row = (u32)-delta > g_chat.view.scroll_row ? 0 : g_chat.view.scroll_row - (u32)-delta;
        else g_chat.view.scroll_row += (u32)delta;
        chat_geom_end(&g);
    }
    ui_metrics_end(paper);
    paint_chat(vdi, NULL);
}

/* Opens the window at the right of the desktop, or brings it to the
   front. WP_FALSE if the AES has no window left to give. */
static wp_bool chat_open(void)
{
    GRECT desk, r;

    if (g_chat_win >= 0) {
        wind_set(g_chat_win, WF_TOP, 0, 0, 0, 0);
        return WP_TRUE;
    }
    wind_get_grect(0, WF_WORKXYWH, &desk);
    g_chat_win = wind_create_grect(WP_ATARI_CHAT_ELEMS, &desk);
    if (g_chat_win < 0) return WP_FALSE;
    r.g_w = (short)(desk.g_w / 3 < 200 ? (desk.g_w < 200 ? desk.g_w : 200) : desk.g_w / 3);
    r.g_h = (short)(desk.g_h * 2 / 3);
    r.g_x = (short)(desk.g_x + desk.g_w - r.g_w);
    r.g_y = (short)(desk.g_y + desk.g_h - r.g_h);
    wind_set_str(g_chat_win, WF_NAME, " Chat ");
    chat_set_info();
    wind_open_grect(g_chat_win, &r);
    return WP_TRUE;
}

static void chat_close(void)
{
    if (g_chat_win < 0) return;
    wind_close(g_chat_win);
    wind_delete(g_chat_win);
    g_chat_win = -1;
}

/* A window message for the Chat window: WP_TRUE if it was one. */
static wp_bool chat_message(VdiHdl vdi, const short msg[8])
{
    GRECT r;
    chat_geom g;
    wp_bool paper;

    if (g_chat_win < 0 || msg[3] != g_chat_win || msg[0] < WM_REDRAW || msg[0] >= 40) return WP_FALSE;
    switch (msg[0]) {
    case WM_REDRAW:
        r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
        paint_chat(vdi, &r);
        break;
    case WM_TOPPED:
        wind_set(g_chat_win, WF_TOP, 0, 0, 0, 0);
        break;
    case WM_CLOSED:
        chat_close();
        break;
    case WM_MOVED:
        wind_set(g_chat_win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
        break;
    case WM_SIZED:
    case WM_FULLED: {
        GRECT cur, full;
        if (msg[0] == WM_SIZED) {
            r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
        } else {
            wind_get_grect(g_chat_win, WF_CURRXYWH, &cur);
            wind_get_grect(g_chat_win, WF_FULLXYWH, &full);
            if (cur.g_x == full.g_x && cur.g_y == full.g_y && cur.g_w == full.g_w && cur.g_h == full.g_h) {
                wind_get_grect(g_chat_win, WF_PREVXYWH, &r);
            } else {
                r = full;
            }
        }
        wind_set_grect(g_chat_win, WF_CURRXYWH, &r);
        paint_chat(vdi, NULL);   /* the text wraps to the new width */
        break;
    }
    case WM_ARROWED:
        paper = ui_metrics_begin();
        if (chat_geom_begin(&g)) {
            i32 d = 0;
            switch (msg[4]) {
            case WA_UPPAGE: d = -(i32)g.rows; break;
            case WA_DNPAGE: d = (i32)g.rows;  break;
            case WA_UPLINE: d = -1; break;
            case WA_DNLINE: d = 1;  break;
            default: break;
            }
            plat_font_close(g.font);
            ui_metrics_end(paper);
            if (d != 0) chat_scroll(vdi, WP_FALSE, d);
        } else {
            ui_metrics_end(paper);
        }
        break;
    case WM_VSLID:
        paper = ui_metrics_begin();
        if (chat_geom_begin(&g)) {
            u32 max_top = g.total > g.rows ? g.total - g.rows : 0;
            g_chat.view.scroll_row = (u32)((max_top * (u32)msg[4] + 500UL) / 1000UL);
            chat_geom_end(&g);
        }
        ui_metrics_end(paper);
        paint_chat(vdi, NULL);
        break;
    default:
        break;
    }
    return WP_TRUE;
}


/* The info line: what the questions are about, or how to ask one. In the
   machine's own characters, as the AES draws it. */
static void chat_set_info(void)
{
    static const char hint[] = " Type a question, then press Return.";
    u32 n = 0, i, cut;

    if (g_chat_win < 0) return;
    if (g_chat.about != NULL) {
        u8 native[48];
        u32 nlen = 0, unmapped;

        cut = g_chat.about_len < 40 ? g_chat.about_len : 40;
        while (cut > 0 && cut < g_chat.about_len && (g_chat.about[cut] & 0xC0u) == 0x80u) cut--;
        if (plat_utf8_to_native(g_chat.about, cut, native, (u32)sizeof(native), &nlen, &unmapped) != WP_OK) nlen = 0;
        memcpy(g_chat_info, " About: \"", 9);
        n = 9;
        for (i = 0; i < nlen && n < sizeof(g_chat_info) - 6; i++)
            g_chat_info[n++] = (char)(native[i] < 0x20 ? ' ' : native[i]);
        if (cut < g_chat.about_len) { memcpy(g_chat_info + n, "...", 3); n += 3; }
        g_chat_info[n++] = '"';
        g_chat_info[n] = '\0';
    } else {
        memcpy(g_chat_info, hint, sizeof(hint));
    }
    wind_set_str(g_chat_win, WF_INFO, g_chat_info);
}

/* Asks what is on the input line, with the conversation so far and the
   text it is about (wp_chatlog_prompt), and shows the answer. The line
   is kept if the question could not be asked, so nothing typed is lost. */
static void chat_ask(VdiHdl vdi)
{
    offload_capabilities caps;
    offload_request req;
    offload_response resp;
    u8 *prompt;
    u8 shown[WP_CHATLOG_INPUT_MAX + 64];
    u32 plen = 0, n;

    prompt = (u8 *)mem_alloc(WP_CHATLOG_PROMPT_MAX);
    if (prompt == NULL) {
        form_alert(1, FA_ERROR "[Not enough memory to ask.][ OK ]");
        return;
    }
    if (wp_chatlog_prompt(&g_chat, g_chat.input, g_chat.input_len, prompt, WP_CHATLOG_PROMPT_MAX, &plen) != WP_OK) {
        mem_free(prompt);
        form_alert(1, FA_INFO "[That question is too long|beside the selected text.][ OK ]");
        return;
    }
    if (!ensure_offload()) {
        mem_free(prompt);
        form_alert(1, FA_ERROR WP_ATARI_NO_OFFLOAD);
        return;
    }
    if (offload_query(&caps) != WP_OK || !offload_caps_supports(&caps, OFFLOAD_CHAT)) {
        mem_free(prompt);
        form_alert(1, FA_INFO "[This gateway doesn't offer Chat.][ OK ]");
        return;
    }
    wind_set_str(g_chat_win, WF_INFO, " Asking...");
    graf_mouse(BUSYBEE, (const MFORM *)0);
    req.op = OFFLOAD_CHAT;
    req.payload = prompt;
    req.payload_len = plen;
    req.timeout_ms = (u32)WP_ATARI_CHAT_TIMEOUT_MS;
    if (offload_submit(&req, &resp) != WP_OK) {
        graf_mouse(ARROW, (const MFORM *)0);
        chat_set_info();
        mem_free(prompt);
        form_alert(1, FA_ERROR "[Chat request failed or timed out.][ OK ]");
        return;
    }
    graf_mouse(ARROW, (const MFORM *)0);
    chat_set_info();
    mem_free(prompt);
    if (resp.status != OFFLOAD_OK) {
        offload_response_free(&resp);
        form_alert(1, FA_INFO "[The connected gateway couldn't|answer that.][ OK ]");
        return;
    }

    /* The question as the transcript shows it: the first about a new
       selection says which. */
    n = g_chat.input_len;
    memcpy(shown, g_chat.input, n);
    if (g_chat_about_new && g_chat.about != NULL) {
        u32 cut = g_chat.about_len < 40 ? g_chat.about_len : 40, i;
        while (cut > 0 && cut < g_chat.about_len && (g_chat.about[cut] & 0xC0u) == 0x80u) cut--;
        memcpy(shown + n, " (about \"", 9);
        n += 9;
        for (i = 0; i < cut; i++) shown[n++] = (u8)(g_chat.about[i] == '\n' ? ' ' : g_chat.about[i]);
        if (cut < g_chat.about_len) { memcpy(shown + n, "...", 3); n += 3; }
        memcpy(shown + n, "\")", 2);
        n += 2;
    }
    if (wp_chatlog_add(&g_chat, shown, n, resp.result, resp.result_len) != WP_OK) {
        offload_response_free(&resp);
        form_alert(1, FA_ERROR "[Not enough memory to show|the answer.][ OK ]");
        return;
    }
    offload_response_free(&resp);
    g_chat_about_new = WP_FALSE;
    g_chat.input_len = 0;
    chat_scroll(vdi, WP_TRUE, 0);
}

/* Every repaint in this backend funnels through here, so this is the one
   place that has to observe GEM's two screen-ownership rules:

     wind_update(BEG_UPDATE/END_UPDATE) tells the AES "I am drawing, do
     not drop a menu or draw an alert on top of me right now", and
     graf_mouse(M_OFF/M_ON) takes the mouse cursor off the screen for the
     duration -- the VDI has no idea the cursor is there, so drawing
     under a visible cursor corrupts the AES's save-under buffer, and the
     next cursor move restores those stale bytes onto the screen.

   Neither was being done anywhere in this backend: graf_mouse(ARROW) at
   startup was the only mouse call in the entire file. The visible
   symptom was a permanent block of garbage at the screen centre -- the
   mouse's power-on position, painted over by the startup document draw
   and then "restored" on first movement. On a 4-plane Medium-res screen
   the stale planes decode to a solid green rectangle, which is what made
   it look like an image-drawing bug rather than a cursor bug. */
/* Page view (pagecanvas.h): the pages as they print, drawn by the page
   printer into this redraw rectangle, then the caret and the selection
   over them. */
typedef struct { VdiHdl vdi; i32 x, y; } pv_invert_ctx;

static void pv_invert(void *user, i32 cx, i32 cy, i32 w, i32 h)
{
    pv_invert_ctx *k = (pv_invert_ctx *)user;
    atari_invert_rect(k->vdi, k->x + cx, k->y + cy, w, h);
}

static void paint_page_view(short window_handle, VdiHdl vdi, GRECT area, GRECT r)
{
    atari_gc gc;
    wp_pagecanvas *c = &g_ctx.canvas;
    i32 x0 = r.g_x > area.g_x ? r.g_x : area.g_x;
    i32 y0 = r.g_y > area.g_y ? r.g_y : area.g_y;
    i32 x1 = (r.g_x + r.g_w < area.g_x + area.g_w) ? r.g_x + r.g_w : area.g_x + area.g_w;
    i32 y1 = (r.g_y + r.g_h < area.g_y + area.g_h) ? r.g_y + r.g_h : area.g_y + area.g_h;
    i32 ox = area.g_x - c->scroll_x, oy = area.g_y - c->scroll_y;
    i32 cx, cy, ch;
    wp_selection sel;
    short pxy[4];

    if (x1 <= x0 || y1 <= y0) return;
    /* A line partly in the rectangle is drawn, and cut to it here: a
       closed message box takes the top off one and the foot off another. */
    pxy[0] = (short)x0;
    pxy[1] = (short)y0;
    pxy[2] = (short)(x1 - 1);
    pxy[3] = (short)(y1 - 1);
    vs_clip(vdi, 1, pxy);
    memset(&gc, 0, sizeof(gc));
    gc.vdi = vdi;
    gc.window_handle = window_handle;
    gc.clip_on = 1;   /* a picture's blit keeps to this rectangle itself */
    gc.clip[0] = (short)x0;
    gc.clip[1] = (short)y0;
    gc.clip[2] = (short)(x1 - 1);
    gc.clip[3] = (short)(y1 - 1);
    wp_pagecanvas_paint(c, &g_doc, (plat_gc *)&gc, area.g_x, area.g_y, x0, y0, x1 - x0, y1 - y0);
    if (wp_pagecanvas_caret(c, &g_doc, wp_keymap_cursor(&g_ctx), &cx, &cy, &ch)) {
        (void)plat_fill_rect((plat_gc *)&gc, ox + cx, oy + cy, WP_ATARI_CARET_W_PX, ch, 0, 0, 0);
    }
    if (wp_keymap_selection(&g_ctx, &sel)) {
        pv_invert_ctx k;
        k.vdi = vdi;
        k.x = ox;
        k.y = oy;
        wp_pagecanvas_selection(c, &g_doc, sel, pv_invert, &k);
    }
    wp_picdrag_paint(&g_ctx, (plat_gc *)&gc, area.g_x, area.g_y, x0, y0, x1 - x0, y1 - y0);
}

/* Keeps the window's vertical slider telling the truth about the view:
   its size is the share of the document's display lines that fit, its
   position how far down the top line is (both on the AES's 1..1000
   scale). Only the calls that change something are made -- wind_set
   redraws the slider, and this runs after every repaint. */
static void atari_update_slider(short window_handle)
{
    static short last_size = -1;
    static short last_pos = -1;
    static short last_hsize = -1, last_hpos = -1;
    short size = 1000;
    short pos = 1;
    short hsize = 1000, hpos = 1;

    if (g_ctx.doc_loaded && g_ctx.page_view) {
        /* Page view scrolls the canvas in pixels, both ways. */
        const wp_pagecanvas *c = &g_ctx.canvas;
        if (c->canvas_h > c->view_h) {
            size = (short)((1000L * c->view_h) / c->canvas_h);
            pos = (short)(1 + (999L * c->scroll_y) / (c->canvas_h - c->view_h));
        }
        if (c->canvas_w > c->view_w) {
            hsize = (short)((1000L * c->view_w) / c->canvas_w);
            hpos = (short)(1 + (999L * c->scroll_x) / (c->canvas_w - c->view_w));
        }
    } else if (g_ctx.doc_loaded) {
        u32 total = 0;
        u32 page = wp_viewport_page_lines(&g_ctx.view, &g_doc);
        u32 max_top = wp_viewport_max_top(&g_ctx.view, &g_doc);

        (void)wp_viewport_cursor_line(&g_doc, wp_keymap_cursor(&g_ctx), &total);
        if (total > page) size = (short)((1000UL * page) / total);
        if (max_top > 0) pos = (short)(1 + (999UL * g_ctx.view.top_line) / max_top);
    }
    if (size < 1) size = 1;
    if (size != last_size) {
        wind_set(window_handle, WF_VSLSIZE, size, 0, 0, 0);
        last_size = size;
    }
    if (pos != last_pos) {
        wind_set(window_handle, WF_VSLIDE, pos, 0, 0, 0);
        last_pos = pos;
    }
    if (hsize < 1) hsize = 1;
    if (hsize != last_hsize) {
        wind_set(window_handle, WF_HSLSIZE, hsize, 0, 0, 0);
        last_hsize = hsize;
    }
    if (hpos != last_hpos) {
        wind_set(window_handle, WF_HSLIDE, hpos, 0, 0, 0);
        last_hpos = hpos;
    }
}

/* r narrowed to its overlap with area; WP_FALSE when they do not meet. */
static wp_bool clip_grect(const GRECT *area, GRECT *r)
{
    short x0 = r->g_x > area->g_x ? r->g_x : area->g_x;
    short y0 = r->g_y > area->g_y ? r->g_y : area->g_y;
    short x1 = (short)(r->g_x + r->g_w < area->g_x + area->g_w ? r->g_x + r->g_w : area->g_x + area->g_w);
    short y1 = (short)(r->g_y + r->g_h < area->g_y + area->g_h ? r->g_y + r->g_h : area->g_y + area->g_h);

    if (x1 <= x0 || y1 <= y0) return WP_FALSE;
    r->g_x = x0; r->g_y = y0; r->g_w = (short)(x1 - x0); r->g_h = (short)(y1 - y0);
    return WP_TRUE;
}

static void redraw_window_area(short window_handle, VdiHdl vdi, const GRECT *area);

static void redraw_window(short window_handle, VdiHdl vdi)
{
    redraw_window_area(window_handle, vdi, (const GRECT *)0);
}

/* The window, or with area only what of it lies in area: a WM_REDRAW's
   rectangle. Every WM_REDRAW used to repaint the whole window, so a
   print or a load, whose dialogs and alerts each send one as they
   close, drew the whole text two or three times over (tos-47, TOS 5). */
static void redraw_window_area(short window_handle, VdiHdl vdi, const GRECT *area)
{
    GRECT r, work, doc_area;
    short pxy[4];
    i32 bar_h_px, ruler_h_px;

    wind_update(BEG_UPDATE);
    graf_mouse(M_OFF, (const MFORM *)0);

    if (g_help_active) {
        paint_help(window_handle, vdi);
        graf_mouse(M_ON, (const MFORM *)0);
        wind_update(END_UPDATE);
        return;
    }

    wind_get_grect(window_handle, WF_WORKXYWH, &work);

    /* Nothing in the engine's edit path (vimode.c/edit.c) or platform/
       common/keymap.c relayouts a paragraph after a keystroke edits it
       -- it only sets para->layout_dirty and leaves the rebuild to the
       app. Before this call, only a whole-document replace (Open, Cut,
       Paste) ever triggered relayout_document, so typed text landed in
       the model as a real wp_run byte edit but paint_document kept
       walking a STALE para->layout that didn't know about the new
       bytes: on screen the document silently truncated mid-sentence and
       the typed characters never appeared at all. Verified interactively
       under Hatari/EmuTOS -- platform/dos/app_shell.c already carried
       exactly this fix and exactly this comment (found there during M14
       Phase 5 visual verification); Atari, Amiga and Mac never got it.
       relayout_document skips clean paragraphs, so this costs one flag
       test per paragraph on a redraw that changed nothing. */
    if (g_ctx.doc_loaded) {
        /* Page view lays out at the page's column whatever the window. */
        relayout_document(g_ctx.page_view ? 0 : atari_px_to_twips_x((i32)work.g_w));
    }

    bar_h_px = statusline_height_px();
    if (bar_h_px > work.g_h) bar_h_px = 0; /* degenerate/tiny window -- skip the bar rather
                                               than hand paint_document a negative height */
    /* The ruler bar on top, the status line at the bottom, the document
       between. */
    ruler_h_px = atari_rulerbar_h(work);
    doc_area = work;
    doc_area.g_y = (short)(work.g_y + ruler_h_px);
    doc_area.g_h = (short)(work.g_h - bar_h_px - ruler_h_px);

    /* The view follows the caret, before any rectangle is painted: a
       keystroke that moved the caret off-screen scrolls the whole view
       here, and the rectangle loop below then paints the new top line
       first. A scroll by hand (the slider) has set view.manual and is
       left alone. */
    if (g_ctx.doc_loaded) {
        g_ctx.view.view_h_px = doc_area.g_h;
        if (g_ctx.page_view) {
            static i32 last_origin = -1, last_zoom = -1;
            wp_rulerbar rb;
            (void)wp_pagecanvas_update(&g_ctx.canvas, &g_doc, doc_area.g_w, doc_area.g_h);
            if (!g_ctx.view.manual) (void)wp_pagecanvas_follow(&g_ctx.canvas, &g_doc, wp_keymap_cursor(&g_ctx));
            /* The ruler follows the page across and the zoom. */
            if (atari_rulerbar(work, &rb) && (rb.origin_x != last_origin || g_ctx.canvas.zoom != last_zoom)) {
                g_rulerbar_damaged = WP_TRUE;
                last_origin = rb.origin_x;
                last_zoom = g_ctx.canvas.zoom;
            }
        } else {
            wp_viewport_follow_cursor(&g_ctx.view, &g_doc, wp_keymap_cursor(&g_ctx));
        }
    }

    wind_get_grect(window_handle, WF_FIRSTXYWH, &r);
    while (r.g_w > 0 && r.g_h > 0) {
        if (area != (const GRECT *)0 && !clip_grect(area, &r)) {
            wind_get_grect(window_handle, WF_NEXTXYWH, &r);
            continue;
        }
        pxy[0] = r.g_x;
        pxy[1] = r.g_y;
        pxy[2] = (short)(r.g_x + r.g_w - 1);
        pxy[3] = (short)(r.g_y + r.g_h - 1);
        vs_clip(vdi, 1, pxy);
        /* No whole-area v_bar here any more: paint_document clears each
           line's strip as it draws it, which removes the full-screen
           white flash this used to produce on every keystroke while
           still erasing everything that needs erasing. The clip
           rectangle above still bounds all of it, so a partial AES
           redraw repaints exactly its own rectangle as before. */
        /* The bar first: it is what a click on it changed, and it sits
           above the text, so the writer sees the answer before the
           document finishes repainting under it. */
        if (r.g_y < doc_area.g_y) paint_rulerbar(window_handle, vdi, work, pxy);
        if (g_ctx.page_view && g_ctx.doc_loaded) {
            paint_page_view(window_handle, vdi, doc_area, r);
            vs_clip(vdi, 1, pxy);
        } else {
            /* The text keeps to the document area as well as to the
               rectangle: its last line is a whole line, usually taller
               than what is left above the status line, and without this
               it ran on into the status line's strip, which is drawn
               after without clearing what is under its text (tos-47,
               TOS 5, the character sheet's last table row). */
            short dxy[4];

            dxy[0] = pxy[0] > doc_area.g_x ? pxy[0] : doc_area.g_x;
            dxy[1] = pxy[1] > doc_area.g_y ? pxy[1] : doc_area.g_y;
            dxy[2] = pxy[2] < doc_area.g_x + doc_area.g_w - 1 ? pxy[2] : (short)(doc_area.g_x + doc_area.g_w - 1);
            dxy[3] = pxy[3] < doc_area.g_y + doc_area.g_h - 1 ? pxy[3] : (short)(doc_area.g_y + doc_area.g_h - 1);
            if (dxy[2] >= dxy[0] && dxy[3] >= dxy[1]) {
                vs_clip(vdi, 1, dxy);
                paint_document(window_handle, vdi, doc_area, dxy);
                vs_clip(vdi, 1, pxy);
            }
        }
        wind_get_grect(window_handle, WF_NEXTXYWH, &r);
    }
    vs_clip(vdi, 0, pxy);
    {
        wp_rulerbar rb;
        if (atari_rulerbar(work, &rb)) g_rulerbar_sig = wp_rulerbar_signature(&rb, &g_ctx);
        g_rulerbar_damaged = WP_FALSE;
    }

    paint_status_line(window_handle, vdi, work, bar_h_px);

    graf_mouse(M_ON, (const MFORM *)0);
    wind_update(END_UPDATE);

    atari_update_slider(window_handle);
}

/* wp_app_ctx.repaint: the window now, as its queued WM_REDRAWs would draw
   it -- for printing, which starts as its dialogs close and would leave
   their pieces on the screen until the job and its "Printed" alert were
   done (tos-47, TOS 5). The queued redraws still come, and paint it again. */
static void atari_repaint(wp_app_ctx *ctx)
{
    (void)ctx;
    /* The bar too, as a WM_REDRAW would have it: it repaints only when
       damaged or changed, and a dialog that covered it (the file
       selector before Save to Pi) is damage the AES has not reported yet. */
    g_rulerbar_damaged = WP_TRUE;
    if (g_window_handle >= 0) redraw_window(g_window_handle, g_window_vdi);
}

/* Translates one AES key into a portable wp_key_event (M8.5) --
   evnt_multi's Key output packs the IKBD scan code in the high byte and
   the ASCII code (0 if the key has none) in the low byte; verified
   against ~/Documents/Atari's Atari Compendium (Appendix F, IKBD Scan
   Codes), not just recalled from memory, per this project's own "verify
   against a real/authoritative source" discipline. Scan code is
   consulted FIRST for the handful of keys that need a dedicated
   wp_special_key (Escape, Enter -- main and numeric-keypad, Tab,
   Backspace, Delete, the four arrows, Home, F1-F10): those all return
   early below, before ASCII is even inspected, which is what correctly
   tells apart the physical Escape key (scan 0x01, ascii 0x1B) from
   Ctrl+[ (scan 0x1A, ALSO ascii 0x1B -- same ASCII control code, real
   physically different key). Anything else falls through to the ASCII
   byte: 0 means an unmapped special key this app has no use for (Help/
   Undo/Insert/numpad/mouse-equivalent keys -- a real, honest gap, not a
   crash), 0x01-0x1F means a Ctrl+<letter> chord (decoded the same way
   host/tests/test_vimode.c's own feed_keys script helper already does,
   e.g. 0x02 => {codepoint:'b', mods:CTRL}, i.e. Ctrl+B), anything else
   is a plain printable codepoint. The ST keyboard has no dedicated Page
   Up/Down key, so Shift+Up/Down is Page Up/Down here, as it is in GEM
   programs generally (kstate bits 0/1 are the two Shifts); End has no
   key at all and WP_KEY_END is never produced, matching the
   Compendium's own table.

   M10 Phase 2: kstate is evnt_multi's own kstate output (real AES
   bits: 0=Rshift, 1=Lshift, 2=Ctrl, 3=Alt -- Atari Compendium, same
   source as the scan-code table above) -- previously captured by every
   caller and silently discarded. Only Alt is consulted here: Ctrl stays
   entirely ASCII-derived, unchanged from before (kstate's own Ctrl bit
   is redundant with it and was never needed). Alt is ORed into ev.mods
   uniformly at the single exit point below, regardless of which case
   produced ev -- a special key, a Ctrl-chord, or a plain codepoint can
   each also be Alt-held (Alt+Escape, Alt+Ctrl+B, Alt+b are all real,
   distinct chords a future scheme may bind), so this is applied after
   the switch/if chain, not folded into any one branch. */
static wp_key_event atari_translate_key(short key, short kstate)
{
    u8 ascii = (u8)(key & 0xFF);
    u8 scan  = (u8)((key >> 8) & 0xFF);
    u8 alt   = (kstate & 0x08) ? (u8)WP_MOD_ALT : 0;
    wp_bool shift = (wp_bool)((kstate & 0x03) != 0);
    wp_key_event ev;

    ev.codepoint = 0;
    ev.special = (u16)WP_KEY_NONE;
    ev.mods = 0;
    ev._pad = 0;

    switch (scan) {
    case 0x01: ev.special = (u16)WP_KEY_ESCAPE; goto done;
    case 0x1C: case 0x72: ev.special = (u16)WP_KEY_ENTER; goto done; /* main + numpad Enter */
    case 0x0F:   /* Shift+Tab: the previous table cell (keymap.c) */
        ev.special = (u16)WP_KEY_TAB;
        if (shift) ev.mods = (u8)WP_MOD_SHIFT;
        goto done;
    case 0x0E: ev.special = (u16)WP_KEY_BACKSPACE; goto done;
    case 0x53: ev.special = (u16)WP_KEY_DELETE; goto done;
    /* Control+Up/Down carry Control: a paragraph in the modeless layouts. */
    case 0x48:
        ev.special = (u16)(shift ? WP_KEY_PAGE_UP : WP_KEY_UP);
        if (!shift && (kstate & 0x04)) ev.mods = (u8)WP_MOD_CTRL;
        goto done;
    case 0x50:
        ev.special = (u16)(shift ? WP_KEY_PAGE_DOWN : WP_KEY_DOWN);
        if (!shift && (kstate & 0x04)) ev.mods = (u8)WP_MOD_CTRL;
        goto done;
    /* Left, Right and Home carry Shift, which is how every keymap's
       Shift+motion extends a selection. They did not, so on the ST no
       scheme could select from the keyboard (seen under Hatari,
       2026-11-17: Shift+Left moved the cursor, Copy said "Nothing is
       selected"). Ctrl+Left/Right arrive as scan codes of their own,
       0x73 and 0x74 with no ASCII (IKBD table, atari-st-tech corpus V19),
       and were dropped: they are Left/Right with Ctrl, the word motion. */
    case 0x4B: case 0x73:
        ev.special = (u16)WP_KEY_LEFT;
        goto arrow_mods;
    case 0x4D: case 0x74:
        ev.special = (u16)WP_KEY_RIGHT;
        goto arrow_mods;
    case 0x47: case 0x77:   /* Clr Home; Control+Clr Home arrives as 0x77 */
        ev.special = (u16)WP_KEY_HOME;
        goto arrow_mods;
    default: break;
    }
    if (scan >= 0x3B && scan <= 0x44) {
        ev.special = (u16)(WP_KEY_F1 + (scan - 0x3B));
        goto done;
    } else if (scan == 0x62) {
        /* The ST's own HELP key. Scan codes verified against the Atari
           Compendium's IKBD table (p.787: HELP 0x6200, UNDO 0x6100),
           not recalled -- the same discipline the table below already
           states for every other key here. Both keys were simply
           unhandled before now, on a keyboard that has them. */
        ev.special = (u16)WP_KEY_HELP;
        goto done;
    } else if (scan == 0x61) {
        ev.special = (u16)WP_KEY_UNDO;
        goto done;
    }

    if (ascii == 0) goto done; /* unmapped special key -- WP_KEY_NONE, harmlessly ignored */
    if (ascii < 0x20) {
        ev.codepoint = (u32)(ascii + ('a' - 1));
        ev.mods = (u8)WP_MOD_CTRL;
        /* Shift+Control is a key of its own in Atari Works (Shift^S Save
           As, Shift^U upper case: docs/keymaps-native.md); TOS gives it
           the same control code, so Shift comes from kstate. */
        if (shift) ev.mods |= (u8)WP_MOD_SHIFT;
        goto done;
    }
    ev.codepoint = (u32)ascii;
    goto done;

arrow_mods:
    if (shift) ev.mods |= (u8)WP_MOD_SHIFT;
    if (scan == 0x73 || scan == 0x74 || scan == 0x77 || (kstate & 0x04)) ev.mods |= (u8)WP_MOD_CTRL;

done:
    ev.mods |= alt;
    return ev;
}

/* M8.5: proves atari_translate_key's scan-code table against real IKBD
   (scan<<8 | ascii) values taken directly from ~/Documents/Atari's Atari
   Compendium (Appendix F), the same source atari_translate_key's own
   comment cites -- not hand-waved from memory. Exists because this
   function cannot be reached by any host test (host has no AES/IKBD),
   and because a real interactive verification attempt (RETROWP.PRG
   under headless Hatari, driven by synthetic xdotool key events into
   the emulator's SDL window) did not reliably demonstrate a visible
   keystroke end-to-end in this environment -- consistent with, and
   reinforcing, the xdotool-fidelity gap docs/atari-platform.md's T4.3
   section already documents for this exact Hatari/SDL/X11 stack. Same
   boundary every other wp_atari_*_selfcheck in this file already
   respects: no blocking call, no real event loop, just the pure
   translation function against hand-verified expected values.

   The Ctrl+[ vs Escape row is the one case that actually EXERCISES the
   scan-code-first design decision (see atari_translate_key's own
   comment): both produce ASCII 0x1B, and only the scan code (0x01 vs
   0x1A) tells them apart -- a table that only ever inspected the ASCII
   byte, like the pre-M8.5 wp_dispatch_key did, could not distinguish
   them at all.

   M10 Phase 2: every pre-existing row now carries an explicit kstate
   column, 0 in every one of them -- proves Alt plumbing changed
   NOTHING about any previously-passing case (the actual regression-
   safety guard, not just "this still compiles"). The new Alt-flavored
   rows at the end prove the bit is read correctly, combined correctly
   with an already-Ctrl'd chord, and left off when kstate's bit 3 is
   clear despite other kstate bits being set (Shift/Ctrl bits 0-2 are
   real AES kstate bits too; atari_translate_key must ignore them, per
   its own header comment that Ctrl stays purely ASCII-derived). */
wp_bool wp_atari_key_translate_selfcheck(void)
{
    static const struct {
        short key;          /* (scan << 8) | ascii, as evnt_multi returns it */
        short kstate;       /* AES kstate: bit0=Rshift,1=Lshift,2=Ctrl,3=Alt */
        u32   codepoint;
        u16   special;
        u8    mods;
    } cases[] = {
        { (short)((0x01 << 8) | 0x1B), 0, 0, (u16)WP_KEY_ESCAPE, 0 },
        { (short)((0x1C << 8) | 0x0D), 0, 0, (u16)WP_KEY_ENTER, 0 },
        { (short)((0x72 << 8) | 0x0D), 0, 0, (u16)WP_KEY_ENTER, 0 }, /* numpad Enter */
        { (short)((0x0F << 8) | 0x09), 0, 0, (u16)WP_KEY_TAB, 0 },
        { (short)((0x0E << 8) | 0x08), 0, 0, (u16)WP_KEY_BACKSPACE, 0 },
        { (short)((0x53 << 8) | 0x7F), 0, 0, (u16)WP_KEY_DELETE, 0 },
        { (short)((0x48 << 8) | 0x00), 0, 0, (u16)WP_KEY_UP, 0 },
        { (short)((0x50 << 8) | 0x00), 0, 0, (u16)WP_KEY_DOWN, 0 },
        { (short)((0x48 << 8) | 0x00), 0x01, 0, (u16)WP_KEY_PAGE_UP, 0 },   /* Right Shift+Up */
        { (short)((0x50 << 8) | 0x00), 0x02, 0, (u16)WP_KEY_PAGE_DOWN, 0 }, /* Left Shift+Down */
        { (short)((0x4B << 8) | 0x00), 0x02, 0, (u16)WP_KEY_LEFT, (u8)WP_MOD_SHIFT },  /* Shift+Left selects */
        { (short)((0x4D << 8) | 0x00), 0x01, 0, (u16)WP_KEY_RIGHT, (u8)WP_MOD_SHIFT }, /* Shift+Right */
        { (short)((0x73 << 8) | 0x00), 0x04, 0, (u16)WP_KEY_LEFT, (u8)WP_MOD_CTRL },   /* Ctrl+Left: a word */
        { (short)((0x74 << 8) | 0x00), 0x06, 0, (u16)WP_KEY_RIGHT,
          (u8)(WP_MOD_CTRL | WP_MOD_SHIFT) },                                         /* Shift+Ctrl+Right */
        { (short)((0x4B << 8) | 0x00), 0, 0, (u16)WP_KEY_LEFT, 0 },
        { (short)((0x4D << 8) | 0x00), 0, 0, (u16)WP_KEY_RIGHT, 0 },
        { (short)((0x47 << 8) | 0x00), 0, 0, (u16)WP_KEY_HOME, 0 },
        { (short)((0x3B << 8) | 0x00), 0, 0, (u16)WP_KEY_F1, 0 },
        { (short)((0x44 << 8) | 0x00), 0, 0, (u16)WP_KEY_F10, 0 },
        /* HELP and UNDO were recorded here for years as "real, unmapped,
           harmless" -- the ST has both keys and this app ignored them.
           Now mapped; scan codes from the Compendium's IKBD table
           (p.787: HELP 0x6200, UNDO 0x6100). */
        { (short)((0x62 << 8) | 0x00), 0, 0, (u16)WP_KEY_HELP, 0 },
        { (short)((0x61 << 8) | 0x00), 0, 0, (u16)WP_KEY_UNDO, 0 },
        { (short)((0x1E << 8) | 0x61), 0, 'a', (u16)WP_KEY_NONE, 0 },        /* plain 'a' */
        { (short)((0x39 << 8) | 0x20), 0, 0x20, (u16)WP_KEY_NONE, 0 },       /* Space -- printable-range boundary */
        { (short)((0x1E << 8) | 0x01), 0, 'a', (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL }, /* Ctrl+A */
        { (short)((0x30 << 8) | 0x02), 0, 'b', (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL }, /* Ctrl+B -- Bold shortcut */
        { (short)((0x1A << 8) | 0x1B), 0, '{', (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL }, /* Ctrl+[ -- NOT Escape, despite matching ASCII */
        { (short)((0x1E << 8) | 0x61), 0x08, 'a', (u16)WP_KEY_NONE, (u8)WP_MOD_ALT }, /* Alt+A -- kstate bit3 set */
        { (short)((0x30 << 8) | 0x02), 0x08, 'b', (u16)WP_KEY_NONE, (u8)(WP_MOD_CTRL | WP_MOD_ALT) }, /* Alt+Ctrl+B */
        { (short)((0x01 << 8) | 0x1B), 0x08, 0, (u16)WP_KEY_ESCAPE, (u8)WP_MOD_ALT }, /* Alt+Escape -- a special key can be Alt'd too */
        { (short)((0x1E << 8) | 0x61), 0x07, 'a', (u16)WP_KEY_NONE, 0 }, /* Shift+Ctrl bits (0-2) set, Alt bit clear -- must NOT set WP_MOD_ALT */
        /* Atari Works' keys (docs/keymaps-native.md). */
        { (short)((0x1F << 8) | 0x13), 0x06, 's', (u16)WP_KEY_NONE,
          (u8)(WP_MOD_CTRL | WP_MOD_SHIFT) },                                         /* Shift+Ctrl+S: Save As */
        { (short)((0x32 << 8) | 0x0D), 0x04, 'm', (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL }, /* Ctrl+M -- NOT Return */
        { (short)((0x23 << 8) | 0x08), 0x04, 'h', (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL }, /* Ctrl+H -- NOT Backspace */
        { (short)((0x77 << 8) | 0x00), 0x04, 0, (u16)WP_KEY_HOME, (u8)WP_MOD_CTRL },   /* Ctrl+Clr Home */
        { (short)((0x48 << 8) | 0x00), 0x04, 0, (u16)WP_KEY_UP, (u8)WP_MOD_CTRL }      /* Ctrl+Up: a paragraph */
    };
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        wp_key_event ev = atari_translate_key(cases[i].key, cases[i].kstate);
        if (ev.codepoint != cases[i].codepoint) return WP_FALSE;
        if (ev.special != cases[i].special) return WP_FALSE;
        if (ev.mods != cases[i].mods) return WP_FALSE;
    }
    return WP_TRUE;
}

/* M8.5 Phase 10: proves the help system's non-blocking pieces against
   the REAL compiled-in help content and REAL Atari VDI font metrics,
   not just host/tests' synthetic fixtures and fake monospace metrics
   (host/tests/test_help_view.c's own precedent). Deliberately does NOT
   call wp_help_view_paint or actually open the help viewer (F1) -- like
   every other selfcheck in this file, no real window/interactive event
   loop exists in this smoke-test path (see app_shell_internal.h's own
   header comment on why). What IS real and worth proving here: the
   parser accepts the shipped content and every link resolves (a build-
   time guarantee on host already, via test_help_content.c -- this is
   the same property holding after a genuine m68k cross-compile), and
   wp_help_wrap_line -- the greedy word-wrap algorithm the pager relies
   on -- runs correctly against a REAL VDI-measured font rather than
   host's simplified fake-monospace one, which could plausibly hide a
   real bug (e.g. a font whose measured widths aren't a clean multiple
   of anything, unlike host's deliberately round fake metrics). */
#define WP_HELP_SELFCHECK_MAX_ROWS 8

wp_bool wp_atari_help_selfcheck(void)
{
    wp_help_doc doc;
    plat_font *font;
    u32 starts[WP_HELP_SELFCHECK_MAX_ROWS];
    u32 lens[WP_HELP_SELFCHECK_MAX_ROWS];
    u32 row_count;
    static const char sample[] =
        "RetroWP wraps this sentence across more than one real Atari VDI-measured row.";

    if (wp_help_doc_parse(g_help_source_retrowp, (u32)g_help_source_retrowp_len, &doc) != WP_OK) {
        return WP_FALSE;
    }
    if (doc.node_count == 0 ||
        wp_help_doc_find_node(&doc, (const u8 *)"Main", 4) == WP_HELP_NODE_NONE) {
        wp_help_doc_free(&doc);
        return WP_FALSE;
    }
    wp_help_doc_free(&doc);

    if (plat_font_open((const u8 *)"", 0, WP_ATARI_HELP_BODY_SIZE_TWIPS, 0, &font) != WP_OK) {
        return WP_FALSE;
    }
    /* A narrow column forces real wrapping (not just a single row) --
       proves more than "it returned something" against real measurement. */
    row_count = wp_help_wrap_line(font, (const u8 *)sample, (u32)strlen(sample), 3000,
                                   starts, lens, WP_HELP_SELFCHECK_MAX_ROWS);
    plat_font_close(font);

    if (row_count < 2 || row_count > WP_HELP_SELFCHECK_MAX_ROWS) return WP_FALSE;
    {
        u32 i;
        for (i = 0; i < row_count; i++) {
            if (lens[i] == 0) return WP_FALSE; /* every row must carry real content */
        }
    }
    return WP_TRUE;
}

/* M10 Phase 6: proves wp_config_load resolves all five real keymap=
   values against a REAL file at WP_ATARI_SELFCHECK_CFG, written and read
   through real Atari file I/O -- host/tests/test_config.c already
   proves wp_config_parse's own string-matching logic exhaustively
   against hand-fed byte arrays, so this selfcheck deliberately doesn't
   re-prove that; it proves the one thing only real target hardware
   can: that a real plat_file_write/plat_file_open/plat_file_read round
   trip at the real configured path resolves every value correctly.
   Leaves the fixture exactly as clean as it found it (plat_file_delete
   at the end, unconditionally) -- a real user's own first run must see
   a config-file-free system, not a stray leftover from this check. */
wp_bool wp_atari_config_selfcheck(void)
{
    static const struct { const char *content; u8 expected; } cases[] = {
        { "keymap=vim\n", (u8)WP_KEYMAP_VI },
        { "keymap=wordstar\n", (u8)WP_KEYMAP_WORDSTAR },
        { "keymap=emacs\n", (u8)WP_KEYMAP_EMACS },
        { "keymap=wordperfect\n", (u8)WP_KEYMAP_WORDPERFECT },
        { "keymap=msword\n", (u8)WP_KEYMAP_MSWORD },
        { "keymap=atariworks\n", (u8)WP_KEYMAP_ATARIWORKS }
    };
    wp_bool ok = WP_TRUE;
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        plat_file *f;
        wp_config cfg;

        if (plat_file_open(WP_ATARI_SELFCHECK_CFG, PLAT_FILE_WRITE, &f) != WP_OK) { ok = WP_FALSE; continue; }
        if (plat_file_write(f, (const u8 *)cases[i].content, (u32)strlen(cases[i].content)) != WP_OK) ok = WP_FALSE;
        plat_file_close(f);

        wp_config_load(WP_ATARI_SELFCHECK_CFG, &cfg);
        if (cfg.keymap_id != cases[i].expected) ok = WP_FALSE;
    }

    plat_file_delete(WP_ATARI_SELFCHECK_CFG);
    return ok;
}

/* The AES's AP_TERM, through the real dispatch, writing and reading the
   real recovery file at WP_ATARI_SELFCHECK_REC (recovery.h): a clean
   document leaves and writes nothing; a modified one leaves and leaves
   its work behind, which reads back as the same text, still unsaved; and
   settling it removes the file. host/tests/test_recovery.c proves the
   rules; this proves GEMDOS's file calls and the dispatch on the machine,
   under single TOS and XaAES alike. No dialog is reached on any of it --
   the point of the design -- so it cannot wait on a key. Leaves no file
   and no document behind. */
#ifdef WP_ATARI_BENCH
/* BENCH.PRG only (host/tools/atari_bench.c; never in RETROWP.PRG): the
   time the hot paths take, in 200 Hz ticks, for comparing builds (the
   -O2/-Os question, docs/atari-platform.md). A 200-paragraph document in
   the window, then: every paragraph laid out again; 20 characters typed
   at the top through the real key path (each laid out and painted as a
   keystroke is); 10 lines scrolled by the window's arrow; 5 repaints of
   the whole window. */
static long bench_hz200(void)
{
    return *(volatile long *)0x4BAL;   /* _hz_200 */
}

static long bench_now(void)
{
    return Supexec(bench_hz200);
}

wp_bool wp_atari_bench(short window_handle, VdiHdl vdi, long ticks[4], void (*note)(const char *what, long v))
{
    static const char para_text[] =
        "The quick brown fox jumps over the lazy dog while the portable "
        "word processor engine proves it can handle real documents.\n";
    const u32 para_len = (u32)strlen(para_text), para_count = 200;
    u8 *text;
    u32 i, j;
    long t;
    short msg[8];
    GRECT work;
    i32 width;
    wp_section *sec;

    text = (u8 *)mem_alloc(para_len * para_count);
    if (text == NULL) return WP_FALSE;
    for (i = 0; i < para_count; i++) memcpy(text + i * para_len, para_text, para_len);
    if (format_txt_import(text, para_len * para_count, &g_doc) != WP_OK) { mem_free(text); return WP_FALSE; }
    mem_free(text);
    wp_undo_journal_init(&g_journal);
    wp_app_ctx_init(&g_ctx, WP_KEYMAP_WORDSTAR, &g_doc, &g_journal);
    g_ctx.doc_loaded = WP_TRUE;
    wind_get_grect(window_handle, WF_WORKXYWH, &work);
    width = atari_px_to_twips_x((i32)work.g_w);
    relayout_document(width);
    *wp_keymap_cursor(&g_ctx) = wp_pos_doc_start(&g_doc);
    redraw_window(window_handle, vdi);
    note("loaded, paragraphs ", (long)g_doc.sections[0].para_count);

    t = bench_now();
    for (i = 0; i < g_doc.section_count; i++) {
        sec = wp_document_section_get(&g_doc, i);
        for (j = 0; j < sec->para_count; j++) sec->paras[j].layout_dirty = WP_TRUE;
    }
    relayout_document(width);
    ticks[0] = bench_now() - t;
    note("relayout_all  ", ticks[0]);

    t = bench_now();
    for (i = 0; i < 20; i++) (void)wp_dispatch_key(window_handle, vdi, (short)0x1E61, 0);   /* 'a' */
    ticks[1] = bench_now() - t;
    note("type_20       ", ticks[1]);

    memset(msg, 0, sizeof(msg));
    msg[0] = WM_ARROWED; msg[3] = window_handle; msg[4] = WA_DNLINE;
    t = bench_now();
    for (i = 0; i < 10; i++) (void)wp_dispatch_message(window_handle, vdi, msg);
    ticks[2] = bench_now() - t;
    note("scroll_10     ", ticks[2]);

    t = bench_now();
    for (i = 0; i < 5; i++) redraw_window(window_handle, vdi);
    ticks[3] = bench_now() - t;
    note("repaint_5     ", ticks[3]);
    return WP_TRUE;
}
#endif

wp_bool wp_atari_recovery_selfcheck(void)
{
    static const char text[] = "Unsaved work\n";
    short msg[8];
    char path[WP_APP_PATH_MAX];
    u8 out[32];
    u32 len = 0;
    wp_bool ok = WP_TRUE;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &g_doc) != WP_OK) return WP_FALSE;
    wp_undo_journal_init(&g_journal);
    wp_app_ctx_init(&g_ctx, WP_KEYMAP_VI, &g_doc, &g_journal);
    g_ctx.doc_loaded = WP_TRUE;
    g_ctx.recovery_path = WP_ATARI_SELFCHECK_REC;
    wp_recovery_drop(&g_ctx);

    memset(msg, 0, sizeof(msg));
    msg[0] = AP_TERM; msg[5] = AP_TERM;
    if (wp_dispatch_message(0, 0, msg) != WP_TRUE) ok = WP_FALSE;
    if (wp_recovery_pending(&g_ctx, NULL, 0, NULL)) ok = WP_FALSE;      /* clean: nothing */

    g_ctx.quit_requested = WP_FALSE;
    wp_document_mark_modified(&g_doc);
    if (wp_dispatch_message(0, 0, msg) != WP_TRUE) ok = WP_FALSE;
    if (!wp_document_is_modified(&g_doc)) ok = WP_FALSE;                 /* not "saved" */
    if (!wp_recovery_pending(&g_ctx, path, (u32)sizeof(path), NULL) || path[0] != '\0') ok = WP_FALSE;

    if (wp_recovery_restore(&g_ctx, NULL) != WP_OK) ok = WP_FALSE;
    if (format_txt_export(g_ctx.doc, out, (u32)sizeof(out), &len) != WP_OK ||
        len != (u32)strlen(text) || memcmp(out, text, len) != 0) ok = WP_FALSE;
    if (!wp_document_is_modified(g_ctx.doc) || !g_ctx.recovery_owned) ok = WP_FALSE;
    wp_recovery_settled(&g_ctx);
    if (wp_recovery_pending(&g_ctx, NULL, 0, NULL)) ok = WP_FALSE;

    wp_recovery_drop(&g_ctx);
    wp_keymap_free(&g_ctx);
    wp_undo_journal_free(&g_journal);
    wp_document_free(&g_doc);
    g_ctx.doc_loaded = WP_FALSE;
    g_ctx.quit_requested = WP_FALSE;
    return ok;
}

/* Reflects a Bold/Italic/Underline toggle's new state onto its menu
   item's checkmark, regardless of whether it was triggered by a menu
   click or a Ctrl+<letter> keyboard shortcut (both now call the exact
   same g_wp_actions handler -- see wp_dispatch_key/wp_dispatch_message
   below). A no-op for every other action id. */
static void sync_format_check(wp_action_id id)
{
    switch (id) {
    case WP_ACT_FORMAT_BOLD:
        menu_icheck(wp_menu_tree, WP_MENU_OBJ_FORMAT_BOLD,
                    (g_ctx.style_flags & WP_STYLE_BOLD) ? CHECK : UNCHECK);
        break;
    case WP_ACT_FORMAT_ITALIC:
        menu_icheck(wp_menu_tree, WP_MENU_OBJ_FORMAT_ITALIC,
                    (g_ctx.style_flags & WP_STYLE_ITALIC) ? CHECK : UNCHECK);
        break;
    case WP_ACT_FORMAT_UNDERLINE:
        menu_icheck(wp_menu_tree, WP_MENU_OBJ_FORMAT_UNDERLINE,
                    (g_ctx.style_flags & WP_STYLE_UNDERLINE) ? CHECK : UNCHECK);
        break;
    case WP_ACT_FORMAT_OUTLINE:
        menu_icheck(wp_menu_tree, WP_MENU_OBJ_FORMAT_OUTLINE,
                    (g_ctx.style_flags & WP_STYLE_OUTLINE) ? CHECK : UNCHECK);
        break;
    default:
        break;
    }
}

/* The backend-supplied (handler == NULL in g_wp_actions) actions that
   are actually reachable by keyboard shortcut today -- every other
   Tools action and Help have shortcut_ascii == 0 (see actions.c), so
   wp_action_find_by_shortcut can never return them from a real
   keystroke; this switch only needs to cover what can really arrive.
   WP_ACT_TOOLS_INSERTIMAGE (M15) is deliberately Ctrl+G-only, NOT
   added to wp_menu_tree[]'s own hand-built Tools OBJECT chain --
   touching that structure is exactly the class of change that caused
   two real regressions earlier in this project's history (see
   docs/atari-platform.md), and this action doesn't need it: a real
   keyboard shortcut reaches it just as well, the same mitigation
   T8.5.7's own dialog actions already used for the same reason. */
/* Defined below, next to the F1 path that was its only caller before the
   Help menu existed. Forward-declared rather than moved so this change
   does not reshuffle unrelated code. */
static void open_help_node(short window_handle, VdiHdl vdi,
                            const char *node_name, u32 node_name_len);

static void invoke_backend_action(short window_handle, VdiHdl vdi, wp_action_id id)
{
    const char *node;
    u32 node_len = 0;

    /* The three Help entries differ only by which node of the one help
       document they open, so they share a single arm rather than three
       near-identical ones. The node name comes from the shared registry
       (wp_action_help_node) so all four backends open the same node for
       the same action -- see actions.h for why that mapping is not
       repeated per backend. */
    node = wp_action_help_node(id, &node_len);
    if (node != NULL) {
        open_help_node(window_handle, vdi, node, node_len);
        return;
    }

    switch (id) {
    case WP_ACT_FILE_OPEN:         do_file_open(); break;
    case WP_ACT_FILE_SAVE:         do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_SAVE_AS:      do_file_save(WP_TRUE); break;
    case WP_ACT_FILE_SAVE_TO_PI:   g_ctx.to_pi = WP_TRUE; do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_OPEN_FROM_PI: g_ctx.from_pi = WP_TRUE; do_file_open(); break;
    case WP_ACT_TOOLS_SPELLCHECK:  do_spell_check(); break;
    case WP_ACT_TOOLS_THESAURUS:   do_thesaurus(); break;
    case WP_ACT_TOOLS_GRAMMARCHECK: do_grammar_check(); break;
    case WP_ACT_TOOLS_CHAT:        do_chat(); break;
    case WP_ACT_TOOLS_INSERTIMAGE: do_insert_image(); break;
    case WP_ACT_TOOLS_DICTATE:
        /* Two lines, because everything after bringing the link up is
           portable -- see wp_action_dictate's own comment in
           platform/common/actions.h. */
        if (!ensure_offload()) {
            form_alert(1, FA_ERROR WP_ATARI_NO_OFFLOAD);
        } else {
            (void)wp_action_dictate(&g_ctx);
        }
        break;
    default: break;
    }
}

/* M8.5: every keystroke is translated to a portable wp_key_event and fed
   to vi-mode first (engine/src/vimode.c) -- Normal-mode motions/
   operators, Insert-mode text entry, Visual/Command modes. A key vi-mode
   itself doesn't claim falls through to wp_action_find_by_shortcut,
   which covers every app-level Ctrl+<letter> shortcut (Bold/Italic/
   Underline/Size/Align/Open/Save/Quit/Cut/Paste -- see platform/common/
   actions.c's g_wp_actions table), EXCEPT while composing a ':' or '/'
   command line, where every non-Escape/Enter/Backspace key belongs to
   vi-mode's own cmdline buffer, not an app shortcut. This split is safe
   by construction, not just convention: vimode.c's Normal/Insert/Visual
   dispatch now requires an unmodified key for every plain-letter
   command (the one deliberate exception, Ctrl+R for redo, isn't
   registered as any g_wp_action shortcut -- see the mods-guard fix in
   engine/src/vimode.c and docs/vimode.md), so a Ctrl-chord is guaranteed
   to reach here un-consumed by vi-mode. */
/* Opens the help viewer at the named node (falling back to node 0 if the
   name doesn't resolve). Shared by F1 (opens at "Main") and the Desk
   menu's "About RetroWP..." item (opens at "About") so both routes
   through the one help system this project already built (M8.5 Phase
   10) rather than a second, ad hoc dialog. */
/* The manual is parsed when Help opens and freed when it closes: held
   for the whole run it was ~40 KB of heap, which a 1 MB ST with a
   document open cannot spare (DOS was found drawing a blank page for the
   same reason, T20.9). */
static wp_bool help_doc_ensure(void)
{
    if (g_help_doc_loaded) return WP_TRUE;
    g_help_doc_loaded = (wp_bool)(wp_help_doc_parse(g_help_source_retrowp,
                                                     (u32)g_help_source_retrowp_len,
                                                     &g_help_doc) == WP_OK);
    if (!g_help_doc_loaded) wp_action_tell(&g_ctx, "Not enough memory to open Help.");
    return g_help_doc_loaded;
}

static void help_doc_release(void)
{
    if (!g_help_doc_loaded) return;
    wp_help_doc_free(&g_help_doc);
    g_help_doc_loaded = WP_FALSE;
}

static void open_help_node(short window_handle, VdiHdl vdi,
                            const char *node_name, u32 node_name_len)
{
    if (!help_doc_ensure()) return;
    {
        u32 node = wp_help_doc_find_node(&g_help_doc, (const u8 *)node_name, node_name_len);
        wp_help_view_init(&g_help_view, &g_help_doc,
                           (node != WP_HELP_NODE_NONE) ? node : 0);
    }
    g_help_active = WP_TRUE;
    redraw_window(window_handle, vdi);
}

/* Dispatches a wp_action_id exactly the way the pre-M10 vi-mode
   shortcut-fallback path always has (handler-or-backend, plus the
   Atari-specific menu-checkmark sync) -- now the one place that logic
   lives, shared between that fallback (inside wp_keymap_feed_key's own
   VI arm) and any other scheme's WP_KEYMAP_RESULT_ACTION outcome. */
static void invoke_action(short window_handle, VdiHdl vdi, wp_action_id id);

/* Alt+Right Shift for the chosen script, Alt+Left Shift for Latin
   (keymap.h's wp_keymap_kbd_chord), from the BIOS's own shift state, Kbshift(-1)
   (BIOS 11: bit 0 Right Shift, 1 Left Shift, 3 Alt -- atari-st-tech
   corpus, V19). Not evnt_multi's kstate: on a timer-only return TOS
   1.04's is not the keys held then (seen under Hatari, 2026-11-27: the
   chord never arrived). Through the menu's own action, so the message
   and the status line's mark are the same either way. */
#ifdef GEM4XE_APP_GEM_H
/* gem4xe: the Atari 8-bit has no Alt key, and POKEY reports Shift only
   while no other key is down (gem.h, graf_mkstate), so there is no
   chord to read; Tools > Keyboard switches it. */
static void atari_kbd_chord(short window_handle, VdiHdl vdi)
{
    (void)window_handle;
    (void)vdi;
}
#else
static void atari_kbd_chord(short window_handle, VdiHdl vdi)
{
    static u8 last = 0;
    short kstate = (short)Kbshift(-1);
    u8 now = (u8)(((kstate & 0x08) ? WP_CHORD_ALT : 0) |
                  ((kstate & 0x02) ? WP_CHORD_LSHIFT : 0) |
                  ((kstate & 0x01) ? WP_CHORD_RSHIFT : 0));
    int to = wp_keymap_kbd_chord(&last, now);

    if ((to == WP_CHORD_TO_SCRIPT && !g_ctx.kbd.on) ||
        (to == WP_CHORD_TO_LATIN && g_ctx.kbd.on)) {
        invoke_action(window_handle, vdi, WP_ACT_TOOLS_KBD_SWITCH);
    }
}
#endif

static void invoke_action(short window_handle, VdiHdl vdi, wp_action_id id)
{
    const wp_action *act = wp_action_find(id);

    /* wp_action_find returns NULL for an out-of-range id, and id reaches
       us as a plain u8 out of wp_keymap_outcome -- so a stale or garbage
       action_id from any scheme would crash here rather than no-op. */
    if (act == NULL) return;

    /* A menu pick acts at the caret, so the view goes back to it, as it
       does after a keystroke. */
    g_ctx.view.manual = WP_FALSE;

    if (act->handler != NULL) {
        act->handler(&g_ctx);
        sync_format_check(id);
    } else {
        invoke_backend_action(window_handle, vdi, id);
    }
    atari_show_document_name(); /* New, Open, Save and Save As all change it */
}

/* A key while the Chat window is in front: WP_TRUE if it was the
   window's -- typed into its question, Return to ask, Escape to clear
   (or, on an empty line, back to the document), the arrows to scroll. */
static wp_bool chat_key(short window_handle, VdiHdl vdi, short key, short kstate)
{
    wp_key_event ev = atari_translate_key(key, kstate);

    switch (wp_chatlog_input_feed(&g_chat, ev)) {
    case WP_CHATLOG_KEY_CHANGED:
        paint_chat_part(vdi, NULL, WP_TRUE);
        return WP_TRUE;
    case WP_CHATLOG_KEY_SEND:
        chat_ask(vdi);
        return WP_TRUE;
    case WP_CHATLOG_KEY_LEAVE:
        wind_set(window_handle, WF_TOP, 0, 0, 0, 0);
        return WP_TRUE;
    default:
        break;
    }
    switch (ev.special) {
    case WP_KEY_UP:        chat_scroll(vdi, WP_FALSE, -1); return WP_TRUE;
    case WP_KEY_DOWN:      chat_scroll(vdi, WP_FALSE, 1);  return WP_TRUE;
    case WP_KEY_PAGE_UP:   chat_scroll(vdi, WP_FALSE, -8); return WP_TRUE;
    case WP_KEY_PAGE_DOWN: chat_scroll(vdi, WP_FALSE, 8);  return WP_TRUE;
    default:               return WP_FALSE;
    }
}

wp_bool wp_dispatch_key(short window_handle, VdiHdl vdi, short key, short kstate)
{
    wp_key_event ev;
    wp_keymap_outcome outcome;

    if (!g_ctx.doc_loaded) return WP_FALSE;

    ev = atari_translate_key(key, kstate);

    /* Help is a whole separate UI mode (M8.5 Phase 10): while active,
       every key goes to wp_help_view_feed_key instead of the active
       keymap scheme, full stop, until the viewer itself reports a close
       request (Escape or 'q' -- see help_view.h). F1 opens it from any
       scheme/mode/state; there is no menu path this pass (see
       g_help_active's own comment), and pressing F1 again while already
       showing help is a harmless no-op rather than resetting the user's
       position back to the index node. */
    if (g_help_active) {
        if (wp_help_view_feed_key(&g_help_view, ev)) {
            g_help_active = WP_FALSE;
            help_doc_release();
            g_rulerbar_damaged = WP_TRUE;   /* the manual was drawn over it */
        }
        redraw_window(window_handle, vdi);
        return WP_FALSE;
    }
    /* A dedicated HELP key beats everything: no scheme competes for it,
       which is exactly why it is the better door on the machines that
       have one. */
    if (ev.special == (u16)WP_KEY_HELP) {
        open_help_node(window_handle, vdi, "Main", 4);
        return WP_FALSE;
    }
    /* F1 only means Help when the active scheme does not bind it. Under
       WordPerfect it is Undelete, and swallowing it here is what made
       that unreachable on every backend. */
    if (ev.special == (u16)WP_KEY_F1 &&
        !wp_keymap_claims_f1((wp_keymap_id)g_ctx.keymap_id)) {
        open_help_node(window_handle, vdi, "Main", 4);
        return WP_FALSE;
    }
    if (ev.special == (u16)WP_KEY_UNDO) {
        invoke_action(window_handle, vdi, WP_ACT_EDIT_UNDO);
        redraw_window(window_handle, vdi);
        return WP_FALSE;
    }

    /* The active scheme has no notion of this app's input style
       (app_ctx.h): wp_action_after_key restamps a character typed where
       it is armed, and reads it back from the text when the caret moved. */
    {
        wp_pos before = *wp_keymap_cursor(&g_ctx);
        outcome = wp_keymap_feed_key(&g_ctx, ev, (u8)(key & 0xFF));
        wp_action_after_key(&g_ctx, before, outcome.inserted_char);
    }

    switch ((wp_keymap_result_kind)outcome.kind) {
    case WP_KEYMAP_RESULT_QUIT:
        /* A scheme's quit (vi :q, ^KQ, C-x C-c ...) asks the same
           unsaved-changes question File > Quit does; quit_requested,
           checked below, is the answer. */
        wp_action_request_quit(&g_ctx);
        break;
    case WP_KEYMAP_RESULT_SAVE_QUIT:
        do_file_save(WP_FALSE);
        wp_action_request_quit_after_save(&g_ctx);
        break;
    case WP_KEYMAP_RESULT_ACTION:
        /* T172: an ex command may have named a file (":w foo", ":e foo").
           invoke_action carries no payload -- a menu pick has nothing to
           say beyond "the user chose Open" -- so the name is parked here
           and collected by do_file_open/do_file_save below. Set on every
           ACTION outcome, not just the file ones: the helper ignores an
           empty name, and take_ always clears, so a name can never leak
           into a later unrelated File > Open. */
        wp_keymap_set_pending_path(outcome.path, (u32)outcome.path_len);
        invoke_action(window_handle, vdi, (wp_action_id)outcome.action_id);
        break;
    default:
        break;
    }

    if (g_ctx.quit_requested) return WP_TRUE;

    redraw_window(window_handle, vdi);
    return WP_FALSE;
}

/* Menu item -> registry action. This replaced a hand-written switch that
   duplicated, case for case, the dispatch wp_dispatch_key already did
   through invoke_action() -- the exact duplication M8.5 introduced the
   action registry to end, which this backend (the registry's own
   birthplace) had never actually adopted for its menu path. The two
   copies had already drifted: the menu arm redrew after some actions and
   not others, and Spell/Thesaurus/Grammar/Chat were reachable ONLY from
   the menu, never from invoke_action, so no keymap scheme could ever
   expose them.

   A table, not a switch, so menu_action_map_selfcheck below can walk it
   and prove both directions of the mapping on target. */
typedef struct {
    short obj;
    wp_action_id action;
} wp_menu_action_pair;

static const wp_menu_action_pair g_menu_actions[] = {
    { WP_MENU_OBJ_FILE_NEW,           WP_ACT_FILE_NEW },
    { WP_MENU_OBJ_FILE_OPEN,          WP_ACT_FILE_OPEN },
    { WP_MENU_OBJ_FILE_SAVE,          WP_ACT_FILE_SAVE },
    { WP_MENU_OBJ_FILE_SAVE_AS,       WP_ACT_FILE_SAVE_AS },
    { WP_MENU_OBJ_FILE_PRINT,         WP_ACT_FILE_PRINT },
    { WP_MENU_OBJ_FILE_MERGE,         WP_ACT_FILE_MERGE },
    { WP_MENU_OBJ_FILE_QUIT,          WP_ACT_FILE_QUIT },
    { WP_MENU_OBJ_EDIT_UNDO,          WP_ACT_EDIT_UNDO },
    { WP_MENU_OBJ_EDIT_CUT,           WP_ACT_EDIT_CUT },
    { WP_MENU_OBJ_EDIT_COPY,          WP_ACT_EDIT_COPY },
    { WP_MENU_OBJ_EDIT_PASTE,         WP_ACT_EDIT_PASTE },
    { WP_MENU_OBJ_TOOLS_SPELLCHECK,   WP_ACT_TOOLS_SPELLCHECK },
    { WP_MENU_OBJ_TOOLS_THESAURUS,    WP_ACT_TOOLS_THESAURUS },
    { WP_MENU_OBJ_TOOLS_GRAMMARCHECK, WP_ACT_TOOLS_GRAMMARCHECK },
    { WP_MENU_OBJ_TOOLS_CHAT,         WP_ACT_TOOLS_CHAT },
    { WP_MENU_OBJ_TOOLS_INSERTFIELD,  WP_ACT_TOOLS_INSERTFIELD },
    { WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE, WP_ACT_TOOLS_INSERTFOOTNOTE },
    { WP_MENU_OBJ_VIEW_PAGE,          WP_ACT_VIEW_PAGE },
    { WP_MENU_OBJ_VIEW_ZOOM,          WP_ACT_VIEW_ZOOM },
    { WP_MENU_OBJ_VIEW_GRID,          WP_ACT_VIEW_GRID },
    { WP_MENU_OBJ_FORMAT_STYLE,       WP_ACT_FORMAT_STYLE },
    { WP_MENU_OBJ_FORMAT_DEFINESTYLE, WP_ACT_FORMAT_DEFINESTYLE },
    { WP_MENU_OBJ_FORMAT_COLUMNS,     WP_ACT_FORMAT_COLUMNS },
    { WP_MENU_OBJ_TOOLS_ENVELOPE,     WP_ACT_TOOLS_ENVELOPE },
    { WP_MENU_OBJ_FILE_SETTINGS,      WP_ACT_FILE_SETTINGS },
    { WP_MENU_OBJ_FILE_SAVE_TO_PI,    WP_ACT_FILE_SAVE_TO_PI },
    { WP_MENU_OBJ_FILE_OPEN_FROM_PI,  WP_ACT_FILE_OPEN_FROM_PI },
    { WP_MENU_OBJ_FILE_CLOSE,         WP_ACT_FILE_CLOSE },
    { WP_MENU_OBJ_FILE_DOCUMENTS,     WP_ACT_FILE_DOCUMENTS },
    { WP_MENU_OBJ_TOOLS_KEYBOARD,        WP_ACT_TOOLS_KEYBOARD },
    { WP_MENU_OBJ_FORMAT_TYPEMACROS,     WP_ACT_FORMAT_TYPEMACROS },
    { WP_MENU_OBJ_FORMAT_STYLESHEET,     WP_ACT_FORMAT_STYLESHEET },
    { WP_MENU_OBJ_FORMAT_BOLD,        WP_ACT_FORMAT_BOLD },
    { WP_MENU_OBJ_FORMAT_ITALIC,      WP_ACT_FORMAT_ITALIC },
    { WP_MENU_OBJ_FORMAT_UNDERLINE,   WP_ACT_FORMAT_UNDERLINE },
    { WP_MENU_OBJ_FORMAT_OUTLINE,     WP_ACT_FORMAT_OUTLINE },
    { WP_MENU_OBJ_FORMAT_TITLEPAGE,   WP_ACT_FORMAT_TITLEPAGE },
    { WP_MENU_OBJ_FORMAT_TABMARKS,    WP_ACT_FORMAT_TABMARKS },
    { WP_MENU_OBJ_FORMAT_SPACING,     WP_ACT_PARA_SPACING },
    { WP_MENU_OBJ_FORMAT_DELETESTYLE, WP_ACT_FORMAT_DELETESTYLE },
    { WP_MENU_OBJ_EDIT_INSERTDATE,    WP_ACT_EDIT_INSERTDATE },
    { WP_MENU_OBJ_EDIT_INSERTTIME,    WP_ACT_EDIT_INSERTTIME },
    { WP_MENU_OBJ_EDIT_DRAW,          WP_ACT_EDIT_DRAW },
    { WP_MENU_OBJ_EDIT_DRAWPATTERN,   WP_ACT_EDIT_DRAWPATTERN },
    { WP_MENU_OBJ_FORMAT_HEADERFOOTER, WP_ACT_PAGE_MARGINLINES },
    { WP_MENU_OBJ_TOOLS_CONTENTS,     WP_ACT_TOOLS_CONTENTS },
    { WP_MENU_OBJ_TOOLS_INDEXENTRY,   WP_ACT_TOOLS_INDEX_MARK },
    { WP_MENU_OBJ_TOOLS_BUILDINDEX,   WP_ACT_TOOLS_INDEX },
    { WP_MENU_OBJ_TOOLS_MARGINNOTE,   WP_ACT_TOOLS_NOTE },
    { WP_MENU_OBJ_EDIT_NEXTNOTE,      WP_ACT_TOOLS_NOTE_NEXT },
    { WP_MENU_OBJ_EDIT_ARRANGE,       WP_ACT_EDIT_ARRANGE },
    { WP_MENU_OBJ_EDIT_GOTOPAGE,      WP_ACT_EDIT_GOTO_PAGE },
    { WP_MENU_OBJ_TOOLS_TRANSLATE,    WP_ACT_TOOLS_TRANSLATE },
    { WP_MENU_OBJ_STYLE_PLAIN,        WP_ACT_STYLE_PLAIN },
    { WP_MENU_OBJ_STYLE_SUPER,        WP_ACT_STYLE_SUPER },
    { WP_MENU_OBJ_STYLE_SUB,          WP_ACT_STYLE_SUB },
    { WP_MENU_OBJ_HELP_CONTENTS,      WP_ACT_HELP_CONTENTS },
    { WP_MENU_OBJ_HELP_KEYS,          WP_ACT_HELP_KEYS },
    { WP_MENU_OBJ_HELP_FORMAT,        WP_ACT_HELP_FORMAT }
};

#define WP_MENU_ACTION_COUNT \
    ((short)(sizeof(g_menu_actions) / sizeof(g_menu_actions[0])))

/* Registry actions in a menu group this backend builds that deliberately
   have NO row above. Each is still reachable; an action that is neither
   mapped nor listed here is dead weight in a menu bar, which is what
   menu_action_map_selfcheck refuses to let happen silently. */
static wp_bool action_exempt_from_menu(wp_action_id id)
{
    switch (id) {
    /* This backend's Format menu is deliberately FINER-grained than the
       registry: the registry has one cycling "Size..." and one cycling
       "Alignment...", while the ST menu offers explicit Size +/- and
       Align Left/Center/Right, which is better for a mouse. Both
       registry actions remain reachable by their own Ctrl shortcuts, so
       nothing is lost -- there is simply no 1:1 item to map. */
    case WP_ACT_FORMAT_SIZE:
    case WP_ACT_FORMAT_ALIGN:
        return WP_TRUE;
    /* Header..., Footer... and Font...: on the ruler bar (rulerbar.c), the way
       this backend reaches paragraph formatting, rather than one more
       edit to the hand-built OBJECT tree. Amiga and Mac fold them into
       their Format menus from the registry. */
    case WP_ACT_PAGE_HEADER:
    case WP_ACT_PAGE_FOOTER:
    case WP_ACT_FORMAT_FONT:
    case WP_ACT_PAGE_SETUP:
    case WP_ACT_SECTION_BREAK:
    case WP_ACT_FORMAT_BORDERS:
    case WP_ACT_FORMAT_TABLE:
    case WP_ACT_TOOLS_INSERTCLIPART:   /* on the ruler bar too, the same way */
        return WP_TRUE;
    /* Ctrl+G only, by design -- see actions.c's own comment on why this
       one stays off the hand-built OBJECT tree. */
    case WP_ACT_TOOLS_INSERTIMAGE:
        return WP_TRUE;
    /* Ctrl+D only, same reasoning as Insert Image above: this backend's
       OBJECT tree is hand-built, and editing it has twice produced real
       regressions (see docs/atari-platform.md). Amiga and Mac build
       their Tools menus dynamically from the registry, so both show
       "Dictate" automatically -- only this backend needs the exemption,
       and the action stays fully reachable by its shortcut.

       For dictation specifically the keystroke IS the intended route:
       the feature exists so a writer can speak a sentence without
       leaving the keyboard, which a mouse-driven menu pick would
       defeat. */
    case WP_ACT_TOOLS_DICTATE:
        return WP_TRUE;
    default:
        return WP_FALSE;
    }
}

/* Menu items with no registry action at all, because the action they
   perform is finer-grained than (Size/Align) or conventionally outside
   (Desk's About) the shared registry. Returns WP_TRUE if it handled the
   item. Kept separate from the table so the table stays a pure mapping
   that the selfcheck can reason about. */
static wp_bool dispatch_local_menu_item(short window_handle, VdiHdl vdi, short obj)
{
    switch (obj) {
    case WP_MENU_OBJ_DESK_ABOUT:
        /* GEM convention puts About under Desk, not Help -- so this one
           item opens a help node without a registry action behind it. */
        open_help_node(window_handle, vdi, "About", 5);
        return WP_TRUE;
    case WP_MENU_OBJ_FORMAT_SIZE_UP:    change_font_size(1); return WP_TRUE;
    case WP_MENU_OBJ_FORMAT_SIZE_DOWN:  change_font_size(-1); return WP_TRUE;
    case WP_MENU_OBJ_FORMAT_ALIGN_LEFT:   apply_alignment(WP_ALIGN_LEFT); return WP_TRUE;
    case WP_MENU_OBJ_FORMAT_ALIGN_CENTER: apply_alignment(WP_ALIGN_CENTER); return WP_TRUE;
    case WP_MENU_OBJ_FORMAT_ALIGN_RIGHT:  apply_alignment(WP_ALIGN_RIGHT); return WP_TRUE;
    default:
        return WP_FALSE;
    }
}

/* Returns WP_TRUE to quit. Redraws unconditionally afterwards rather
   than per-action: the old switch redrew after some items and not
   others, which left alert-box residue on screen after Save, Thesaurus
   and Chat (each pops a form_alert that the AES does not restore behind)
   until something else happened to trigger a repaint. redraw_window is
   idempotent, so "always" is both simpler and more correct than a list
   of which actions dirty the window -- the same conclusion the Mac
   backend reached separately. */
static wp_bool dispatch_menu_item(short window_handle, VdiHdl vdi, short obj)
{
    short i;

    if (g_help_active && obj != WP_MENU_OBJ_DESK_ABOUT) {
        /* While Help covers the document, a menu pick (Cut, Bold, Align...)
           would change it out of sight; the Amiga found and fixed this
           first. Quit and the Help menu still work, or Help is a trap. */
        const wp_action *act = NULL;
        for (i = 0; i < WP_MENU_ACTION_COUNT; i++) {
            if (g_menu_actions[i].obj == obj) act = wp_action_find(g_menu_actions[i].action);
        }
        if (act == NULL || (act->id != WP_ACT_FILE_QUIT && act->group != WP_MENU_HELP)) return WP_FALSE;
    }
    if (!dispatch_local_menu_item(window_handle, vdi, obj)) {
        for (i = 0; i < WP_MENU_ACTION_COUNT; i++) {
            if (g_menu_actions[i].obj != obj) continue;
            invoke_action(window_handle, vdi, g_menu_actions[i].action);
            break;
        }
    }

    if (g_ctx.quit_requested) return WP_TRUE;

    /* open_help_node already redrew to show the viewer; redrawing again
       is harmless but pointless, and skipping it keeps the help screen
       from being painted twice on a slow ST. */
    if (!g_help_active) redraw_window(window_handle, vdi);
    return WP_FALSE;
}

/* Proves the table above in BOTH directions on target, which is the
   whole reason dispatch is a table rather than a switch:

     forward  -- every mapped menu object is a real leaf of wp_menu_tree
                 and every mapped action id resolves in the registry, so
                 a renumbered WP_MENU_OBJ_* or a removed action fails
                 loudly instead of dispatching the wrong item;
     backward -- every registry action filed under a group this backend
                 builds a title for is either mapped or explicitly
                 exempt, so adding an action to actions.c without giving
                 ST users any way to reach it cannot pass unnoticed.

   The backward direction is the one that matters for a shared registry:
   Amiga and Mac build their menus by folding over g_wp_actions, so they
   pick up a new action automatically, and this hand-built tree would
   otherwise be the one backend that silently doesn't. */
static wp_bool menu_action_map_selfcheck(void)
{
    short i;
    u32 a;

    for (i = 0; i < WP_MENU_ACTION_COUNT; i++) {
        short obj = g_menu_actions[i].obj;
        short j;

        if (obj < 0 || obj >= WP_MENU_OBJ_COUNT) return WP_FALSE;
        if (wp_menu_tree[obj].ob_type != G_STRING) return WP_FALSE;
        if (wp_menu_tree[obj].ob_head != -1) return WP_FALSE; /* must be a leaf */
        if (wp_action_find(g_menu_actions[i].action) == NULL) return WP_FALSE;

        /* Two rows pointing at one object would make the second
           unreachable; two rows pointing at one action is legitimate
           nowhere in this table today and almost certainly a copy-paste
           slip if it appears. */
        for (j = 0; j < i; j++) {
            if (g_menu_actions[j].obj == obj) return WP_FALSE;
            if (g_menu_actions[j].action == g_menu_actions[i].action) return WP_FALSE;
        }
    }

    for (a = 0; a < (u32)WP_ACT_COUNT; a++) {
        const wp_action *act = &g_wp_actions[a];
        wp_bool mapped = WP_FALSE;

        if (act->group == WP_MENU_NONE) continue;
        if (action_exempt_from_menu(act->id)) continue;

        for (i = 0; i < WP_MENU_ACTION_COUNT; i++) {
            if (g_menu_actions[i].action == act->id) mapped = WP_TRUE;
        }
        if (!mapped) return WP_FALSE;
    }

    return WP_TRUE;
}

/* A left click in the work area: the caret goes to the nearest character
   boundary (wp_viewport_hit_test, measured the way the caret is painted,
   so click and caret agree to the pixel); with Shift held it extends the
   selection there instead. Clicks on the slider and the window frame
   never arrive here -- the AES turns those into WM_ARROWED, WM_VSLID,
   WM_TOPPED and the like. */
/* The ruler strip alone, repainted through the window's rectangle list
   (another window may cover part of it) with a dragged marker where it
   is now. The caller holds the screen. */
static void paint_ruler_scale_body(short window_handle, VdiHdl vdi, GRECT work,
                              const wp_rulerbar *rb, const wp_rulerbar_drag *d)
{
    atari_gc gc;
    plat_font *font;
    plat_font_metrics fm;
    GRECT r, strip;
    short pxy[4];
    i32 sy, sh;

    wp_rulerbar_scale_rect(rb, &sy, &sh);
    if (plat_font_open((const u8 *)"", 0, WP_ATARI_STATUSLINE_SIZE_TWIPS, 0, &font) != WP_OK) return;
    plat_font_metrics_get(font, &fm);
    memset(&gc, 0, sizeof(gc));   /* every field, now and later */
    gc.vdi = vdi;
    gc.window_handle = window_handle;
    gc.clip_on = 0;   /* set where a blit must keep to a redraw rectangle */

    wind_get_grect(window_handle, WF_FIRSTXYWH, &r);
    while (r.g_w > 0 && r.g_h > 0) {
        strip.g_x = work.g_x;
        strip.g_y = (short)sy;
        strip.g_w = work.g_w;
        strip.g_h = (short)sh;
        if (rc_intersect(&r, &strip)) {
            pxy[0] = strip.g_x;
            pxy[1] = strip.g_y;
            pxy[2] = (short)(strip.g_x + strip.g_w - 1);
            pxy[3] = (short)(strip.g_y + strip.g_h - 1);
            vs_clip(vdi, 1, pxy);
            wp_rulerbar_paint_scale((plat_gc *)&gc, font, atari_twips_to_px_y(fm.ascent), rb, &g_ctx, d);
        }
        wind_get_grect(window_handle, WF_NEXTXYWH, &r);
    }
    vs_clip(vdi, 0, pxy);
    plat_font_close(font);
}

/* paint_ruler_scale_body, measured in the screen's own face (ui_metrics_begin). */
static void paint_ruler_scale(short window_handle, VdiHdl vdi, GRECT work,
                              const wp_rulerbar *rb, const wp_rulerbar_drag *d)
{
    wp_bool paper = ui_metrics_begin();

    paint_ruler_scale_body(window_handle, vdi, work, rb, d);
    ui_metrics_end(paper);
}

/* A press on the ruler: follow the mouse while the button is down,
   showing the marker where it would go, and apply it on release
   (rulerbar.h). The screen is ours for the drag (BEG_UPDATE: no other
   window or dropdown draws over the strip), but NOT the mouse: under
   BEG_MCTRL the AES stops following the button, misses the release, and
   still thinks it is down -- so the next real press is no change to it,
   and every other click was lost. Seen under Hatari/EmuTOS. A press
   already released when this looks is a click. */
static void atari_ruler_drag(short window_handle, VdiHdl vdi, GRECT work,
                             const wp_rulerbar *rb, short mx, short my)
{
    wp_rulerbar_drag d;
    short x, y, b, k, lx = mx, ly = my;

    if (!wp_rulerbar_drag_begin(rb, &g_ctx, mx, my, &d)) return;
    wind_update(BEG_UPDATE);
    for (;;) {
        graf_mkstate(&x, &y, &b, &k);
        if (!(b & 1)) break;
        if (x == lx && y == ly) continue;
        lx = x;
        ly = y;
        if (wp_rulerbar_drag_move(rb, &d, x, y)) {
            graf_mouse(M_OFF, (const MFORM *)0);
            paint_ruler_scale(window_handle, vdi, work, rb, &d);
            graf_mouse(M_ON, (const MFORM *)0);
        }
    }
    wind_update(END_UPDATE);
    (void)wp_rulerbar_drag_end(&g_ctx, &d);
}

/* Inverts, on screen and nowhere else, what of `range` is visible: the
   overlay pass (g_overlay) through the window's rectangle list, kept to
   the document area. No relayout, no scrolling to the caret, no caret:
   the view is exactly as last painted, which is what XOR needs. The
   caller holds the screen (BEG_UPDATE). */
static void atari_invert_range(short window_handle, VdiHdl vdi, GRECT doc_area, wp_selection range)
{
    GRECT r;
    short dxy[4];

    if (wp_pos_compare(range.anchor, range.caret) == 0) return;
    graf_mouse(M_OFF, (const MFORM *)0);
    wind_get_grect(window_handle, WF_FIRSTXYWH, &r);
    while (r.g_w > 0 && r.g_h > 0) {
        if (rc_intersect(&doc_area, &r)) {
            dxy[0] = r.g_x;
            dxy[1] = r.g_y;
            dxy[2] = (short)(r.g_x + r.g_w - 1);
            dxy[3] = (short)(r.g_y + r.g_h - 1);
            vs_clip(vdi, 1, dxy);
            if (g_ctx.page_view) {
                pv_invert_ctx k;
                k.vdi = vdi;
                k.x = doc_area.g_x - g_ctx.canvas.scroll_x;
                k.y = doc_area.g_y - g_ctx.canvas.scroll_y;
                wp_pagecanvas_selection(&g_ctx.canvas, &g_doc, range, pv_invert, &k);
            } else {
                g_overlay = WP_TRUE;
                g_overlay_range = range;
                paint_document(window_handle, vdi, doc_area, dxy);
                g_overlay = WP_FALSE;
            }
        }
        wind_get_grect(window_handle, WF_NEXTXYWH, &r);
    }
    vs_clip(vdi, 0, dxy);
    graf_mouse(M_ON, (const MFORM *)0);
}

/* Where in the document a point of the document area is, clamped into
   the area first, so a drag past the top or bottom edge selects to the
   first or last visible line rather than stopping. */
static wp_bool atari_doc_hit(GRECT doc_area, short mx, short my, wp_pos *pos)
{
    if (mx < doc_area.g_x) mx = doc_area.g_x;
    if (mx >= doc_area.g_x + doc_area.g_w) mx = (short)(doc_area.g_x + doc_area.g_w - 1);
    if (my < doc_area.g_y) my = doc_area.g_y;
    if (my >= doc_area.g_y + doc_area.g_h) my = (short)(doc_area.g_y + doc_area.g_h - 1);
    if (g_ctx.page_view)
        return wp_pagecanvas_hit(&g_ctx.canvas, &g_doc, (i32)(mx - doc_area.g_x) + g_ctx.canvas.scroll_x,
                                 (i32)(my - doc_area.g_y) + g_ctx.canvas.scroll_y, pos);
    return wp_viewport_hit_test(&g_ctx.view, &g_doc, g_content_width_twips,
                                (i32)(mx - doc_area.g_x), (i32)(my - doc_area.g_y),
                                atari_px_to_twips_x, atari_twips_to_px_x, pos);
}

/* A press in the text, held: select from where it went down to wherever
   the mouse is, until it comes up. Each move inverts only the stretch
   between the last position and this one (atari_invert_range), so the
   highlight follows the mouse on a Mega STE; the caller repaints once at
   the end, which puts the caret where the selection ends. As the ruler
   drag does, this polls graf_mkstate and keeps the screen, not the mouse
   (no BEG_MCTRL: the AES would miss the release). A selection already on
   screen is inverted away first. Returns WP_TRUE if the mouse moved off
   the press point -- a drag -- and WP_FALSE for a plain click. */
static wp_bool atari_select_drag(short window_handle, VdiHdl vdi, GRECT doc_area, wp_pos anchor)
{
    wp_selection old, delta;
    wp_pos last = anchor, now;
    short x, y, b, k, lx = -1, ly = -1;
    wp_bool dragged = WP_FALSE, had_old;

    graf_mkstate(&x, &y, &b, &k);
    if (!(b & 1)) return WP_FALSE;   /* already up: a click */
    had_old = wp_keymap_selection(&g_ctx, &old);
    wind_update(BEG_UPDATE);
    for (;;) {
        graf_mkstate(&x, &y, &b, &k);
        if (!(b & 1)) break;
        if (x == lx && y == ly) continue;
        lx = x;
        ly = y;
        if (!atari_doc_hit(doc_area, x, y, &now) || wp_pos_compare(now, last) == 0) continue;
        if (!dragged) {
            /* The first real move: the old highlight goes, the caret
               goes to the press point, and the drag begins there. */
            if (had_old) atari_invert_range(window_handle, vdi, doc_area, old);
            wp_keymap_click(&g_ctx, anchor, WP_FALSE);
            dragged = WP_TRUE;
        }
        wp_keymap_set_selection(&g_ctx, anchor, now);
        delta.anchor = last;
        delta.caret = now;
        atari_invert_range(window_handle, vdi, doc_area, delta);
        last = now;
    }
    wind_update(END_UPDATE);
    if (dragged && wp_pos_compare(last, anchor) == 0) {
        /* Dragged away and back: nothing is selected, the caret is here. */
        wp_keymap_click(&g_ctx, anchor, WP_FALSE);
    }
    return dragged;
}

/* One inverted rectangle of a dragged picture's outline, in each visible
   piece of the document area. */
typedef struct { short window_handle; VdiHdl vdi; GRECT area; } pic_invert_ctx;

static void pic_invert(void *user, i32 cx, i32 cy, i32 w, i32 h)
{
    pic_invert_ctx *p = (pic_invert_ctx *)user;
    pv_invert_ctx k;
    GRECT r;
    short dxy[4];

    k.vdi = p->vdi;
    k.x = p->area.g_x - g_ctx.canvas.scroll_x;
    k.y = p->area.g_y - g_ctx.canvas.scroll_y;
    wind_get_grect(p->window_handle, WF_FIRSTXYWH, &r);
    while (r.g_w > 0 && r.g_h > 0) {
        if (rc_intersect(&p->area, &r)) {
            dxy[0] = r.g_x;
            dxy[1] = r.g_y;
            dxy[2] = (short)(r.g_x + r.g_w - 1);
            dxy[3] = (short)(r.g_y + r.g_h - 1);
            vs_clip(p->vdi, 1, dxy);
            pv_invert(&k, cx, cy, w, h);
        }
        wind_get_grect(p->window_handle, WF_NEXTXYWH, &r);
    }
    vs_clip(p->vdi, 0, dxy);
}

/* A press on a picture in page view (picdrag.h), followed as
   atari_select_drag follows one in the text. WP_FALSE when it is not on
   one. The caller repaints. */
static wp_bool atari_picture_drag(short window_handle, VdiHdl vdi, GRECT doc_area, short mx, short my)
{
    wp_picdrag d;
    pic_invert_ctx p;
    i32 ox = g_ctx.canvas.scroll_x - doc_area.g_x, oy = g_ctx.canvas.scroll_y - doc_area.g_y;
    short x, y, b, k, lx = mx, ly = my;

    if (!wp_picdrag_begin(&g_ctx, mx + ox, my + oy, &d)) return WP_FALSE;
    p.window_handle = window_handle;
    p.vdi = vdi;
    p.area = doc_area;
    wind_update(BEG_UPDATE);
    for (;;) {
        graf_mkstate(&x, &y, &b, &k);
        if (!(b & 1)) break;
        if (x == lx && y == ly) continue;
        lx = x;
        ly = y;
        graf_mouse(M_OFF, (const MFORM *)0);
        wp_picdrag_move(&g_ctx, &d, x + ox, y + oy, pic_invert, &p);
        graf_mouse(M_ON, (const MFORM *)0);
    }
    graf_mouse(M_OFF, (const MFORM *)0);
    (void)wp_picdrag_end(&g_ctx, &d, pic_invert, &p);
    graf_mouse(M_ON, (const MFORM *)0);
    wind_update(END_UPDATE);
    return WP_TRUE;
}

/* A double-click selects by unit (selunit.h), as Atari Works does (3-5,
   3-6): a word; with Shift, the line; with Control, the paragraph. Held
   after the second press, a drag grows the selection by whole units. The
   highlight is inverted as it changes, under BEG_UPDATE as
   atari_select_drag's is; the caller repaints on release. */
static void atari_select_units(short window_handle, VdiHdl vdi, GRECT doc_area, wp_pos pos,
                               wp_selunit unit)
{
    wp_selection old, first, cur, s;
    wp_pos now, last = pos;
    short x, y, b, k, lx = -1, ly = -1;
    wp_bool had_old = wp_keymap_selection(&g_ctx, &old);

    first = wp_selunit_at(&g_doc, pos, unit);
    wind_update(BEG_UPDATE);
    if (had_old) atari_invert_range(window_handle, vdi, doc_area, old);
    wp_keymap_click(&g_ctx, first.caret, WP_FALSE);
    if (wp_pos_compare(first.anchor, first.caret) != 0) {
        wp_keymap_set_selection(&g_ctx, first.anchor, first.caret);
        atari_invert_range(window_handle, vdi, doc_area, first);
    }
    cur = first;
    for (;;) {
        graf_mkstate(&x, &y, &b, &k);
        if (!(b & 1)) break;
        if (x == lx && y == ly) continue;
        lx = x;
        ly = y;
        if (!atari_doc_hit(doc_area, x, y, &now) || wp_pos_compare(now, last) == 0) continue;
        last = now;
        s = wp_selunit_extend(first, wp_selunit_at(&g_doc, now, unit));
        if (wp_pos_compare(s.anchor, cur.anchor) == 0 && wp_pos_compare(s.caret, cur.caret) == 0) continue;
        atari_invert_range(window_handle, vdi, doc_area, cur);
        atari_invert_range(window_handle, vdi, doc_area, s);
        wp_keymap_set_selection(&g_ctx, s.anchor, s.caret);
        cur = s;
    }
    wind_update(END_UPDATE);
}

static void atari_click(short window_handle, VdiHdl vdi, short mx, short my, short kstate, short clicks)
{
    GRECT work;
    i32 bar_h_px, ruler_h_px;
    wp_rulerbar rb;
    wp_pos pos;

    if (!g_ctx.doc_loaded || g_help_active) return;
    if (wind_find(mx, my) != window_handle) return;   /* the Chat window, say, over the document */
    wind_get_grect(window_handle, WF_WORKXYWH, &work);
    bar_h_px = statusline_height_px();
    if (mx < work.g_x || mx >= work.g_x + work.g_w) return;
    if (my < work.g_y || my >= work.g_y + work.g_h - bar_h_px) return;

    /* The ruler bar: a button runs its action exactly as the menu would;
       a press on the ruler drags a marker, or clicks a tab stop in or out. */
    if (atari_rulerbar(work, &rb) && my < work.g_y + wp_rulerbar_height(&rb)) {
        wp_rulerbar_hit hit;
        if (wp_rulerbar_hit_test(&rb, mx, my, &hit)) {
            if (hit.kind == (u8)WP_RULERBAR_BUTTON) {
                /* Redrawn afterwards, as a menu pick is; a file picker or
                   alert it opened has closed by now. */
                invoke_action(window_handle, vdi, hit.action);
                if (!g_help_active && !g_ctx.quit_requested) redraw_window(window_handle, vdi);
                return;
            }
            if (hit.kind == (u8)WP_RULERBAR_RULER) atari_ruler_drag(window_handle, vdi, work, &rb, mx, my);
            redraw_window(window_handle, vdi);
        }
        return;
    }
    ruler_h_px = atari_rulerbar_h(work);

    if (g_ctx.page_view) {
        /* Page view: the click on the canvas, as the pages lie. */
        GRECT page_area = work;
        page_area.g_y = (short)(work.g_y + ruler_h_px);
        page_area.g_h = (short)(work.g_h - bar_h_px - ruler_h_px);
        if ((kstate & 0x03) == 0 && atari_picture_drag(window_handle, vdi, page_area, mx, my)) {
            redraw_window(window_handle, vdi);
            return;
        }
        if (!wp_pagecanvas_hit(&g_ctx.canvas, &g_doc, (i32)(mx - work.g_x) + g_ctx.canvas.scroll_x,
                               (i32)(my - work.g_y - ruler_h_px) + g_ctx.canvas.scroll_y, &pos)) return;
    } else if (!wp_viewport_hit_test(&g_ctx.view, &g_doc, g_content_width_twips,
                                     (i32)(mx - work.g_x), (i32)(my - work.g_y - ruler_h_px),
                                     atari_px_to_twips_x, atari_twips_to_px_x, &pos)) return;
    /* Shift extends to the click; otherwise a press still held is a drag
       that selects (atari_select_drag), and one already up places the caret. */
    if (clicks >= 2) {
        GRECT doc_area = work;
        doc_area.g_y = (short)(work.g_y + ruler_h_px);
        doc_area.g_h = (short)(work.g_h - bar_h_px - ruler_h_px);
        atari_select_units(window_handle, vdi, doc_area, pos,
                           (kstate & 0x03) ? WP_SELUNIT_LINE :
                           (kstate & 0x04) ? WP_SELUNIT_PARA : WP_SELUNIT_WORD);
    } else if ((kstate & 0x03) != 0) {
        wp_keymap_click(&g_ctx, pos, WP_TRUE);
    } else {
        GRECT doc_area = work;
        doc_area.g_y = (short)(work.g_y + ruler_h_px);
        doc_area.g_h = (short)(work.g_h - bar_h_px - ruler_h_px);
        if (!atari_select_drag(window_handle, vdi, doc_area, pos)) wp_keymap_click(&g_ctx, pos, WP_FALSE);
    }
    redraw_window(window_handle, vdi);
}

/* A multitasking AES (XaAES, MagiC, N.AES) asks a program to leave with
   AP_TERM -- from its task manager, or at shutdown and resolution change
   -- but only a program that has said it understands the message; one
   that has not is treated as a pre-4.0 program and, under XaAES, killed
   outright, unsaved work and all. The registration is shel_write mode 9
   (SWM_NEWMSG, bit 0 = NM_APTERM), which exists from AES 4.0; MagiC
   reports 3.99 and supports it, which is why the test is 0x0399 rather
   than 0x0400. Plain TOS and EmuTOS report less and never send AP_TERM,
   so nothing changes there.

   gem4xe has MultiTOS's shutdown since its phase 123 (src/aes/shel.c):
   its desktop's Quit and a program's shel_write(SWM_SHUTDOWN) send the
   running program AP_TERM, and a program that has not registered refuses
   the whole shutdown. Its kit's gem.h has SWM_NEWMSG, NM_APTERM and
   SWM_AESMSG, and the call is answered whatever version the AES reports,
   so there it registers without asking.

   WHAT RETROWP DOES WITH IT (recovery.h): nothing that waits on the
   writer. An alert would block the program while the AES's shutdown
   timeout runs -- XaAES's is a few seconds -- and the program is then
   called unresponsive and killed. So unsaved work is written to the
   recovery file and the program leaves; the next start offers it back. */
#ifndef GEM4XE_APP_GEM_H
#ifndef SWM_NEWMSG
#define SWM_NEWMSG 9
#endif
#ifndef NM_APTERM
#define NM_APTERM 0x0001
#endif
#ifndef SWM_AESMSG
#define SWM_AESMSG 10
#endif
#define WP_ATARI_AES_HAS_NEWMSG 0x0399
#endif

void atari_register_ap_term(void)
{
#ifdef GEM4XE_APP_GEM_H
    shel_write(SWM_NEWMSG, NM_APTERM, 0, NULL, NULL);
#else
    if ((unsigned short)_AESversion >= WP_ATARI_AES_HAS_NEWMSG) {
        shel_write(SWM_NEWMSG, NM_APTERM, 0, NULL, NULL);
    }
#endif
}

/* The answer to an AP_TERM RetroWP cannot follow: the AES stops the
   shutdown rather than waiting on, or killing, a program that stayed.
   The eight words are on the stack, which is in bank $00 on gem4xe,
   where the AES reads them. */
static void atari_refuse_ap_term(void)
{
    short reply[8];

    memset(reply, 0, sizeof(reply));
    reply[0] = AP_TFAIL;
    reply[1] = -10;   /* GEMDOS's EWRITF: the copy could not be written */
    shel_write(SWM_AESMSG, 0, 0, (char *)reply, NULL);
}

wp_bool wp_dispatch_message(short window_handle, VdiHdl vdi, short msg[8])
{
    if (chat_message(vdi, msg)) return WP_FALSE;
    switch (msg[0]) {
    case AP_TERM: {
        /* The AES asking us to leave, with its shutdown clock running:
           no question for the writer. Unsaved work goes to the recovery
           file, and the next start offers it back. Only if that copy
           cannot be written does RetroWP stay -- refusing FIRST, so the
           shutdown has stopped before anything waits on the writer. */
        wp_image_source img_src;

        img_src.read = atari_read_image_row;
        img_src.user = NULL;
        if (wp_action_term_request(&g_ctx, &img_src)) return WP_TRUE;
        atari_refuse_ap_term();
        wp_action_tell(&g_ctx, "Couldn't keep a copy of your changes, so " WP_APP_NAME " did not quit. Save them, then try again.");
        redraw_window(window_handle, vdi);
        return WP_FALSE;
    }

    case MN_SELECTED:
        menu_tnormal(wp_menu_tree, msg[3], UNHIGHLIGHT);
        return dispatch_menu_item(window_handle, vdi, msg[4]);

    case WM_CLOSED:
        /* The close box is a way out like any other: it asks first. */
        wp_action_request_quit(&g_ctx);
        if (g_ctx.quit_requested) return WP_TRUE;
        redraw_window(window_handle, vdi);
        return WP_FALSE;

    case WM_TOPPED:
        wind_set(window_handle, WF_TOP, 0, 0, 0, 0);
        return WP_FALSE;

    case WM_REDRAW: {
        GRECT area;
        area.g_x = msg[4]; area.g_y = msg[5]; area.g_w = msg[6]; area.g_h = msg[7];
        g_rulerbar_damaged = WP_TRUE;   /* the AES says something covered it */
        redraw_window_area(window_handle, vdi, &area);
        return WP_FALSE;
    }

    case WM_MOVED:
        wind_set(window_handle, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
        return WP_FALSE;

    case WM_SIZED:
        wind_set(window_handle, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
        if (g_ctx.doc_loaded) {
            GRECT work;
            wind_get_grect(window_handle, WF_WORKXYWH, &work);
            relayout_document(g_ctx.page_view ? 0 : atari_px_to_twips_x((i32)work.g_w));
        }
        return WP_FALSE;

    /* The slider's arrows and page areas, and the slider itself: these
       scroll the view by hand, which holds it where the writer put it
       until the next keystroke (viewport.h). */
    case WM_ARROWED:
        if (g_ctx.doc_loaded && g_ctx.page_view) {
            /* Page view: the canvas, a line's worth or a window's. */
            wp_pagecanvas *c = &g_ctx.canvas;
            i32 line = statusline_height_px(), pv = c->view_h - line, ph = c->view_w - line;
            switch (msg[4]) {
            case WA_UPPAGE: wp_pagecanvas_scroll_by(c, 0, -pv);  break;
            case WA_DNPAGE: wp_pagecanvas_scroll_by(c, 0, pv);   break;
            case WA_UPLINE: wp_pagecanvas_scroll_by(c, 0, -line); break;
            case WA_DNLINE: wp_pagecanvas_scroll_by(c, 0, line);  break;
            case WA_LFPAGE: wp_pagecanvas_scroll_by(c, -ph, 0);  break;
            case WA_RTPAGE: wp_pagecanvas_scroll_by(c, ph, 0);   break;
            case WA_LFLINE: wp_pagecanvas_scroll_by(c, -line, 0); break;
            case WA_RTLINE: wp_pagecanvas_scroll_by(c, line, 0);  break;
            default: break;
            }
            g_ctx.view.manual = WP_TRUE;
            redraw_window(window_handle, vdi);
        } else if (g_ctx.doc_loaded) {
            i32 page = (i32)wp_viewport_page_lines(&g_ctx.view, &g_doc);

            switch (msg[4]) {
            case WA_UPPAGE: wp_viewport_scroll_by(&g_ctx.view, &g_doc, -page); break;
            case WA_DNPAGE: wp_viewport_scroll_by(&g_ctx.view, &g_doc, page);  break;
            case WA_UPLINE: wp_viewport_scroll_by(&g_ctx.view, &g_doc, -1);    break;
            case WA_DNLINE: wp_viewport_scroll_by(&g_ctx.view, &g_doc, 1);     break;
            default: break;
            }
            redraw_window(window_handle, vdi);
        }
        return WP_FALSE;

    case WM_HSLID:
        if (g_ctx.doc_loaded && g_ctx.page_view) {
            wp_pagecanvas *c = &g_ctx.canvas;
            wp_pagecanvas_scroll_to(c, (i32)(((long)(c->canvas_w - c->view_w) * msg[4] + 500L) / 1000L), c->scroll_y);
            g_ctx.view.manual = WP_TRUE;
            redraw_window(window_handle, vdi);
        }
        return WP_FALSE;

    case WM_VSLID:
        if (g_ctx.doc_loaded && g_ctx.page_view) {
            wp_pagecanvas *c = &g_ctx.canvas;
            wp_pagecanvas_scroll_to(c, c->scroll_x, (i32)(((long)(c->canvas_h - c->view_h) * msg[4] + 500L) / 1000L));
            g_ctx.view.manual = WP_TRUE;
            redraw_window(window_handle, vdi);
        } else if (g_ctx.doc_loaded) {
            u32 max_top = wp_viewport_max_top(&g_ctx.view, &g_doc);
            u32 where = (u32)((max_top * (u32)msg[4] + 500UL) / 1000UL); /* msg[4] is 0..1000 */

            wp_viewport_scroll_to(&g_ctx.view, &g_doc, where);
            redraw_window(window_handle, vdi);
        }
        return WP_FALSE;

    default:
        return WP_FALSE;
    }
}

/* Pure decision logic behind the startup 80-column warning, factored
   out of app_shell_run() so it's testable without a real VDI handle --
   same reasoning offload_caps_supports() is its own function rather
   than inlined into do_chat(). screen_width_px is work_out[0]+1 (the
   real pixel width v_opnvwk reports); 640px is the real threshold
   SpeedoGDOS's own INSTALL.PRG uses (verified: refuses at 320x200,
   proceeds at 640x200 -- see docs/atari-platform.md). */
static wp_bool needs_80_column_warning(short screen_width_px, short wcell)
{
    if (wcell <= 0) return WP_TRUE;     /* nonsense metrics: warn, don't divide */
    return (wp_bool)((screen_width_px / wcell) < 80);
}

/* Divide-by-zero guard, proven rather than assumed: a backend that
   reports a zero cell width must make this warn, not crash. */
static wp_bool wcell_is_zero_safe(void)
{
    return needs_80_column_warning(640, 0);
}

wp_bool wp_atari_resolution_selfcheck(void)
{
    wp_bool ok = WP_TRUE;

    if (!needs_80_column_warning(320, 8)) ok = WP_FALSE;  /* ST low-res: 40 columns */
    if (needs_80_column_warning(640, 8))  ok = WP_FALSE;  /* ST medium-res: exactly 80 */
    if (needs_80_column_warning(640 * 2, 8)) ok = WP_FALSE; /* wide/overscan: well over */

    /* THE case the old pixels-only test waved through: 640 pixels of a
       16-pixel-wide system font is 40 columns, not 80. It passed
       "screen_width_px < 640" and put the app on a screen too narrow to
       hold its own menu bar. */
    if (!needs_80_column_warning(640, 16)) ok = WP_FALSE;
    if (wcell_is_zero_safe() != WP_TRUE) ok = WP_FALSE;

    return ok;
}

/* Proves the non-blocking pieces behind the Format menu/keyboard-
   shortcut actions (docs/atari-platform.md's "Format controls wired
   into the UI" section): cstyle/pstyle find_or_add dedup (real
   cross-compiled verification of the same engine logic
   test_docmodel.c already covers on host -- same reasoning
   wp_atari_grammar_check_selfcheck's own comment gives for
   grammar_lite_check()), the alignment offset arithmetic against hand-
   computed values, and that the Ctrl+letter shortcut codes wired into
   wp_dispatch_key are genuinely distinct from each other and from the
   existing backspace/printable-insert range. Deliberately builds its
   own local, throwaway wp_document rather than touching g_doc/
   g_ctx.doc_loaded -- toggle_style_flag/change_font_size/apply_alignment
   all operate on this file's global editor state, which a smoke test
   (never having called load_sample_document) shouldn't be poking at
   directly, the same boundary every other selfcheck here already
   respects. */
wp_bool wp_atari_format_selfcheck(void)
{
    wp_document doc;
    wp_char_style cs;
    wp_para_style ps;
    wp_cstyle cs1, cs2, cs3;
    wp_pstyle ps1, ps2;
    static const short shortcut_codes[] = {
        0x02, 0x09, 0x15, 0x1D, 0x1B, 0x0C, 0x05, 0x12
    };
    unsigned int i, j;

    if (wp_document_init(&doc) != WP_OK) return WP_FALSE;

    cs = *wp_document_cstyle_get(&doc, doc.default_cstyle);
    cs.flags |= WP_STYLE_BOLD;
    if (wp_document_cstyle_find_or_add(&doc, &cs, &cs1) != WP_OK) goto fail;
    if (wp_document_cstyle_find_or_add(&doc, &cs, &cs2) != WP_OK) goto fail;
    if (cs1 != cs2) goto fail; /* identical style must reuse the handle */
    cs.flags |= WP_STYLE_ITALIC;
    if (wp_document_cstyle_find_or_add(&doc, &cs, &cs3) != WP_OK) goto fail;
    if (cs3 == cs1) goto fail; /* genuinely different style must NOT reuse it */

    ps = *wp_document_pstyle_get(&doc, doc.default_pstyle);
    ps.align = WP_ALIGN_CENTER;
    if (wp_document_pstyle_find_or_add(&doc, &ps, &ps1) != WP_OK) goto fail;
    if (wp_document_pstyle_find_or_add(&doc, &ps, &ps2) != WP_OK) goto fail;
    if (ps1 != ps2) goto fail;

    wp_document_free(&doc);

    /* Hand-computed: a 700-twip-wide line in a 1000-twip column has
       300 twips of slack -- center splits it (150), right takes it all
       (300), left (and out-of-range values) take none. */
    if (atari_align_offset_twips(WP_ALIGN_LEFT, 1000, 700) != 0) return WP_FALSE;
    if (atari_align_offset_twips(WP_ALIGN_CENTER, 1000, 700) != 150) return WP_FALSE;
    if (atari_align_offset_twips(WP_ALIGN_RIGHT, 1000, 700) != 300) return WP_FALSE;
    /* A line that exactly fills (or, degenerately, exceeds) the column
       gets no offset either way -- never draws past the left edge. */
    if (atari_align_offset_twips(WP_ALIGN_CENTER, 1000, 1000) != 0) return WP_FALSE;
    if (atari_align_offset_twips(WP_ALIGN_RIGHT, 1000, 1200) != 0) return WP_FALSE;

    /* Every shortcut code must be distinct from the others and from
       backspace (0x08) and the printable-insert range (0x20-0x7E) --
       a real hand-editing mistake (typo'ing a duplicate control code)
       would otherwise silently make one shortcut invoke another's
       action instead of its own. */
    for (i = 0; i < sizeof(shortcut_codes) / sizeof(shortcut_codes[0]); i++) {
        if (shortcut_codes[i] == 0x08) return WP_FALSE;
        if (shortcut_codes[i] >= 0x20 && shortcut_codes[i] < 0x7F) return WP_FALSE;
        for (j = i + 1; j < sizeof(shortcut_codes) / sizeof(shortcut_codes[0]); j++) {
            if (shortcut_codes[i] == shortcut_codes[j]) return WP_FALSE;
        }
    }

    return WP_TRUE;

fail:
    wp_document_free(&doc);
    return WP_FALSE;
}

/* ------------------------------------------------------------------
   CI hook (T169). Mirrors platform/amiga/app_shell.c's own amiga_ci_*
   pair -- the gate that found T164 -- but with one deliberate upgrade.
   The Amiga version writes a one-shot "alive" marker and then leaves
   "did it survive?" to grepping amiberry's log for illegal-instruction
   lines. That works there only because amiberry happens to log CPU
   faults in a greppable form; Hatari, BasiliskII and DOSBox each report
   faults differently (or not at all), so log-grepping does not port.

   Instead the marker carries a DECIMAL EVENT COUNT that this app
   rewrites every time it completes an event-loop pass. The host gate
   reads it, injects a few harmless keystrokes, and requires the count
   to ADVANCE. That is a strictly stronger claim than "no fault was
   logged": it proves the app is still scheduling, still reading the
   keyboard, and still returning to its loop -- a hang inside a paint or
   a wedged event loop fails it, and neither of those raises a CPU
   exception for any log to record. It is also emulator-agnostic, so
   the identical contract ports to the Mac and DOS backends.

   Everything here is inert unless the trigger file exists, so a real
   user's boot never touches the disk for this. 8.3 names throughout
   (RETROWP.CI / RETROWP.ALV) -- a longer name is silently truncated by
   GEMDOS and the host would then poll for a file that never appears. */
#define WP_ATARI_CI_TRIGGER  "C:\\RETROWP.CI"
#define WP_ATARI_CI_ALIVE    "C:\\RETROWP.ALV"

static wp_bool g_atari_ci_active = WP_FALSE;
static u32     g_atari_ci_events = 0;

static wp_bool atari_ci_mode(void)
{
    plat_file *f;

    if (plat_file_open(WP_ATARI_CI_TRIGGER, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    plat_file_close(f);
    return WP_TRUE;
}

/* Deliberately no sprintf: this backend already avoids it everywhere
   else (see platform/common/statusline.c's own no-sprintf discipline),
   and pulling in stdio for a CI marker would be a real size cost on a
   1MB target for something a user never runs. */
static u32 atari_ci_decimal(char *out, u32 cap, u32 v)
{
    char rev[12];
    u32 rlen = 0, len = 0, i;

    if (v == 0) { if (cap > 0) out[len++] = '0'; return len; }
    while (v > 0 && rlen < (u32)sizeof(rev)) { rev[rlen++] = (char)('0' + (v % 10)); v /= 10; }
    for (i = 0; i < rlen && len < cap; i++) out[len++] = rev[rlen - 1 - i];
    return len;
}

/* Marker payload is "<events> <painted_fragments>\n" -- two numbers, so
   the host can require BOTH that the app is still processing events and
   that its paint loop actually put document text on screen.

   Deliberately no sprintf: this backend avoids it everywhere else (see
   platform/common/statusline.c's own no-sprintf discipline), and pulling
   stdio in for a CI marker would be a real size cost on a 1MB target for
   something a user never runs. */
static void atari_ci_write_alive(void)
{
    char buf[16];
    u32 len;
    plat_file *f;

    if (plat_file_open(WP_ATARI_CI_ALIVE, PLAT_FILE_WRITE, &f) != WP_OK) return;
    len = atari_ci_decimal(buf, (u32)sizeof(buf), g_atari_ci_events);
    plat_file_write(f, (const u8 *)buf, len);
    plat_file_write(f, (const u8 *)" ", 1);
    len = atari_ci_decimal(buf, (u32)sizeof(buf), g_atari_painted_frags);
    plat_file_write(f, (const u8 *)buf, len);
    plat_file_write(f, (const u8 *)"\n", 1);
    {   /* what the document holds, for the gates (cisummary.h) */
        char sum[96];
        u32 n = wp_ci_doc_summary(&g_doc, sum, (u32)sizeof(sum));
        plat_file_write(f, (const u8 *)sum, n);
    }
    plat_file_close(f);
}

#ifndef GEM4XE_APP_GEM_H
/* ST low resolution: offer Medium, since nearly everyone wants 80
   columns to write in.

   Only some AESes let a program change the resolution. The ROM AES does
   not: its sh_write refuses any mode above 1 (FALCON.AES GEMSHLIB.C), so
   on plain TOS only the desktop's own preferences can, and the alert
   says where. shel_write mode 5 (SWM_REZCHANGE) is AES 4.0's (MultiTOS,
   XaAES, N.AES), and EmuTOS honours it at any AES version. Either way
   the change happens when this program has ended, so it ends; the user
   starts it again in Medium. Its argument is the workstation ID, the
   Getrez() resolution plus 2. */
#ifndef SWM_REZCHANGE
#define SWM_REZCHANGE 5
#endif
#define WP_ATARI_REZ_ST_LOW      0
#define WP_ATARI_WSID_ST_MEDIUM  3

static long g_os_header_offset;

/* A long from the ROM's own OS header: _sysbase ($4F2) -> os_beg (+8),
   which a RAM-patched header still points back at. Supervisor only. */
static long read_os_header(void)
{
    const char *sysbase = *(const char * volatile *)0x4F2L;
    const char *rom = *(const char * const volatile *)(sysbase + 8);

    return *(const volatile long *)(rom + g_os_header_offset);
}

static wp_bool atari_aes_changes_rez(void)
{
    if ((unsigned short)_AESversion >= 0x0400) return WP_TRUE;
    g_os_header_offset = 0x2C;                       /* EmuTOS's signature */
    return (wp_bool)(Supexec(read_os_header) == 0x45544F53L);   /* 'ETOS' */
}

/* WP_TRUE when the program should end now so the AES can change to
   Medium. Anything narrower than 80 columns that is not ST low (TT low,
   a Falcon 40-column mode) keeps the plain warning. */
static wp_bool atari_offer_medium(void)
{
    long tos;

    if (Getrez() != WP_ATARI_REZ_ST_LOW) {
        form_alert(1, FA_ERROR "[Screen is under 80 columns.|Text and menus may be cramped|at this resolution.][ OK ]");
        return WP_FALSE;
    }
    if (atari_aes_changes_rez()) {
        if (form_alert(1, FA_QUESTION "[Screen is under 80 columns.|Switch to Medium resolution?|" WP_APP_NAME " closes: start it|again afterwards.][Medium|Stay]") != 1)
            return WP_FALSE;
        return (wp_bool)(shel_write(SWM_REZCHANGE, WP_ATARI_WSID_ST_MEDIUM, 0, "", "") != 0);
    }
    g_os_header_offset = 2;                          /* os_version, high word */
    tos = (Supexec(read_os_header) >> 16) & 0xFFFFL;
    if (tos >= 0x0200)
        form_alert(1, FA_ERROR "[Screen is under 80 columns.|For 80, choose Medium in the|desktop's Options menu,|Set Video.][ OK ]");
    else
        form_alert(1, FA_ERROR "[Screen is under 80 columns.|For 80, choose Medium in the|desktop's Options menu,|Set Preferences.][ OK ]");
    return WP_FALSE;
}
#endif

void app_shell_run(void)
{
    short work_in[11];
    short work_out[57];
    short dummy;
    short wcell, hcell;
    VdiHdl vdi_handle;
    short window_handle;
    GRECT desk;
    short msg[8];
    short mx, my, mbtn, mkstate, mkey, mcount;
    short events;
    wp_bool quit;

    appl_init();
    atari_register_ap_term();
    atari_home_init();
    atari_find_file(g_config_path, (u32)sizeof(g_config_path), WP_ATARI_CONFIG_NAME);
    atari_find_file(g_spell_dict_path, (u32)sizeof(g_spell_dict_path), WP_ATARI_SPELL_DICT_NAME);
    atari_find_file(g_cjk_font_path, (u32)sizeof(g_cjk_font_path), "WPCJK.FNT");
    atari_find_file(g_kana_dict_path, (u32)sizeof(g_kana_dict_path), "WPSKK.DIC");
    atari_home_file(g_recovery_path, (u32)sizeof(g_recovery_path), WP_ATARI_RECOVERY_NAME);

    /* M10: read once at startup, fixed for the process lifetime -- see
       WP_ATARI_CONFIG_PATH's own comment and docs/keymaps.md. With no
       keymap= line the Atari starts in Atari Works' keys
       (WP_KEYMAP_ATARIWORKS, docs/keymaps-native.md): modeless, as a GEM
       program is, with the shortcuts of the ST's own word processor.
       vi's NORMAL mode, the default until 2026-11-29, left a writer
       pressing keys that did nothing they expected. keymap=vim brings it
       back. */
    {
        wp_config cfg;
        wp_config_load(g_config_path, &cfg);
        if (!cfg.keymap_set) cfg.keymap_id = (u8)WP_KEYMAP_ATARIWORKS;

        /* M8.5/M10: wires the active scheme's own .doc/.journal to
           &g_doc/&g_journal and seeds everything else to sane defaults
           -- see g_ctx's own comment above. Safe to call before any
           document is loaded: it only stores pointers, never
           dereferences them (mirrors how replace_document itself
           doesn't run until load_sample_document below). */
        wp_app_ctx_init(&g_ctx, (wp_keymap_id)cfg.keymap_id, &g_doc, &g_journal);
        g_ctx.keep_open = WP_TRUE;   /* New and Open keep the document they find (docs.h) */
        g_ctx.ensure_offload = ensure_offload; /* ODT/PDF in the shared file flow */
        g_ctx.clipart_dir = "CLIPART\\";   /* the bundled clipart, beside the program */
        g_ctx.clipart_default = "CLIPART\\"; /* ... or in Settings' dictionary folder */
        g_ctx.cjk_font_default = g_cjk_font_path;
        g_ctx.kana_dict_default = g_kana_dict_path;
        g_ctx.pick_path = atari_pick_path;   /* Mail Merge asks for its data file so */
        g_ctx.busy_poll = atari_busy_poll;   /* Translate's progress and Esc (M32) */
        {
            static wp_image_source img_src;  /* a translation saved as it finishes */
            img_src.read = atari_read_image_row;
            img_src.user = NULL;
            g_ctx.image_source = &img_src;
        }
        /* Page view (pagecanvas.h): this screen's conversions at 100%. */
        g_ctx.canvas.x_px = atari_twips_to_px_x;
        g_ctx.canvas.y_px = atari_twips_to_px_y;
        g_ctx.canvas.gc_clips = WP_TRUE;   /* paint_page_view's vs_clip */
        g_ctx.canvas.x_tw = atari_px_to_twips_x;
        g_ctx.canvas.y_tw = atari_px_to_twips_y;
        g_ctx.page_view_able = WP_TRUE;
        wp_config_view_apply(&cfg, &g_ctx);   /* View's settings from RETROWP.CFG */
        /* Text measured as it will print (papermetrics.h): GEM sizes its
           faces to the system cell, not to points, so a layout measured
           with them holds too much on a page and prints small. */
        g_metrics_pref = (u8)(cfg.paper_metrics != 0 ? WP_METRICS_PAPER : WP_METRICS_SCREEN);
        wp_pageview_metrics(g_metrics_pref);   /* pageview.h */
        g_ui_scale_setting = cfg.ui_scale;
        /* Both GEMs: gem4xe's shutdown asks with AP_TERM too. */
        g_ctx.recovery_default = g_recovery_path[0] != '\0' ? g_recovery_path : NULL;
        /* Settings (settings.h): the writer's, over this machine's own. */
        g_ctx.offload_default = WP_ATARI_OFFLOAD_ENDPOINT;
        g_ctx.machine_default = WP_ATARI_MACHINE_NAME;
        g_ctx.path_sep = '\\';
        g_ctx.settings = cfg.settings;
        g_ctx.settings_changed = atari_settings_changed;
        wp_settings_apply(&g_ctx);
#ifndef GEM4XE_APP_GEM_H
        /* GEMDOS's printer, the Centronics port: an Epson-style printer
           takes the PC character set, which the ST's own largely is.
           gem4xe has no printer device, so Print there is the gateway's. */
        g_ctx.printer_path = "PRN:";
        g_ctx.printer_codepage = 437;
        g_ctx.printer_ready = atari_printer_ready;
        /* The printer's language and two-sided printing from RETROWP.CFG,
           chosen in File > Print and saved back -- an ST word processor's
           own printer drivers, the way 1st Word Plus carried them. */
        g_ctx.printer_driver = cfg.printer_driver;
        g_ctx.printer_sides = cfg.printer_sides;
        g_ctx.printer_choosable = WP_TRUE;
        g_ctx.config_path = g_config_path;
        /* With a GDOS loaded (SpeedoGDOS, NVDI), its printer heads the
           list: real fonts and sizes on paper, as GEM programs print. */
        if (vq_gdos() != 0) {
            g_ctx.print_pages = atari_print_pages;
            g_ctx.print_pages_name = "GDOS printer";
        }
#endif
        g_ctx.view.line_px = atari_twips_to_px_y; /* the conversion paint_document advances y with */
        g_ctx.repaint = atari_repaint;
    }

    /* The help manual is parsed when Help opens (help_doc_ensure). */

    vdi_handle = graf_handle(&wcell, &hcell, &dummy, &dummy);
    for (dummy = 0; dummy < 10; dummy++) work_in[dummy] = 1;
    work_in[10] = 2; /* raster coordinates */
    v_opnvwk(work_in, &vdi_handle, work_out);

    /* work_out[0] is the screen's max addressable X (width in pixels,
       minus one) -- a standard v_opnvwk output, same field the real
       SpeedoGDOS INSTALL.PRG checks before it will run at all (verified:
       it refuses at 320x200 low-res with "needs an 80 column screen",
       and proceeds at 640x200 medium-res -- see docs/atari-platform.md).
       This app doesn't need to refuse outright the way an installer
       does -- editing still works, just cramped -- so at the same
       640px/80-column threshold it offers Medium on an ST in low
       resolution (atari_offer_medium) and otherwise warns once, rather
       than blocking launch. */
    /* CI mode is detected BEFORE this alert, not after it as it used to
       be: the alert is modal, and under CI there is nobody to answer it.
       The app then sits on it forever with no window, which every marker
       the harness polls reads as a hang -- indistinguishable from a
       crash. That is exactly how the Falcon looked the first time it was
       pointed at this harness: alive, drawing correctly, and waiting.

       A machine that boots under 80 columns is a real configuration
       worth testing -- it is the geometry that overhangs a dropdown off
       the screen edge (see wp_menu_dropdown_x) -- so the answer is to
       keep the warning for humans and skip the BLOCKING for CI, not to
       stop testing narrow screens. */
    g_atari_ci_active = atari_ci_mode();

    if (needs_80_column_warning((short)(work_out[0] + 1), wcell)
        && !g_atari_ci_active) {
#ifndef GEM4XE_APP_GEM_H
        /* Before the GDOS fonts are loaded, so ending here for a change
           to Medium has only this workstation and the AES to let go. */
        if (atari_offer_medium()) {
            v_clsvwk(vdi_handle);
            appl_exit();
            return;
        }
#else
        form_alert(1, FA_ERROR "[Screen is under 80 columns.|Text and menus may be cramped|at this resolution.][ OK ]");
#endif
    }

    /* This window's own drawing handle needs the identical one-time
       GDOS registration ensure_metrics_vdi already does for the
       separate metrics-only handle -- otherwise plat_draw_text's own
       atari_select_font call (draw_atari.c) can only snap to the
       built-in bitmap font's coarse sizes on THIS handle even when
       g_metrics_vdi's measurements used the full scalable range,
       reintroducing the same measure-vs-draw mismatch fixing
       plat_draw_text alone doesn't fully close. */
    atari_ensure_gdos_fonts(vdi_handle);


    g_ui_scale = wp_rulerbar_ui_scale((i32)work_out[0] + 1, g_ui_scale_setting);
    wp_menu_tree_init(wcell, hcell,
                      (short)(work_out[0] + 1), (short)(work_out[1] + 1));
    menu_bar(wp_menu_tree, MENU_INSTALL);

    /* Query the desktop work area AFTER installing the menu bar -- AES
       shrinks it to make room for the menu bar row. */
    wind_get_grect(0, WF_WORKXYWH, &desk);

    /* The vertical slider and its arrows are the GEM way to scroll a
       document; wp_dispatch_message turns their WM_ARROWED/WM_VSLID
       into viewport moves and redraw_window keeps the slider honest. */
    window_handle = wind_create_grect(NAME | MOVER | CLOSER | SIZER | VSLIDE | UPARROW | DNARROW |
                                      HSLIDE | LFARROW | RTARROW, &desk);   /* across: page view */
    g_window_handle = window_handle;
    g_window_vdi = vdi_handle;
    wp_chatlog_init(&g_chat);
    wind_set_str(window_handle, WF_NAME, WP_APP_NAME);
    wind_open_grect(window_handle, &desk);

    graf_mouse(ARROW, (const MFORM *)0);

    {
        GRECT work;
        wind_get_grect(window_handle, WF_WORKXYWH, &work);
        load_sample_document(atari_px_to_twips_x((i32)work.g_w));
    }
    /* The last run was ended by the AES with changes unsaved (recovery.h):
       say so before anything else is opened, and let the writer choose
       the recovered changes or the file as last saved. Recovering wins
       over a file named on the command line -- it is what they chose. */
    {
        wp_image_sink sink;
        char saved[WP_APP_PATH_MAX];
        wp_recovery_answer ans;

        atari_image_sink_init(&sink);
        /* The window's first WM_REDRAW waits for the event loop, so
           behind the alert it would still be the desktop's colour (green
           on an ST in Medium, tos-47 on TOS 5): drawn now, it is the
           window the question is about. */
        if (wp_recovery_pending(&g_ctx, NULL, 0, NULL)) redraw_window(window_handle, vdi_handle);
        ans = wp_recovery_offer(&g_ctx, &sink, saved, (u32)sizeof(saved));
        if (ans == WP_RECOVERY_RECOVERED) {
            g_start_file = NULL;
        } else if (ans == WP_RECOVERY_USE_SAVED && saved[0] != '\0' &&
                   (g_start_file == NULL || g_start_file[0] == '\0')) {
            (void)wp_action_load_file(&g_ctx, saved, &sink);
        }
    }
    /* A file from the command line replaces the sample, through the same
       loader File > Open uses; a file that will not load leaves the
       sample and says why in the status line. */
    if (g_start_file != NULL && g_start_file[0] != '\0') {
        wp_image_sink sink;
        atari_image_sink_init(&sink);
        (void)wp_action_load_file(&g_ctx, g_start_file, &sink);
    }

    /* Written only after the menu bar is installed, the window is open,
       and the sample document is laid out -- so its mere existence is
       the "the app really came up" signal, exactly what AMISMOKE-style
       smoke tests cannot attest. See atari_ci_mode's own comment. */
    if (g_atari_ci_active) atari_ci_write_alive();

    atari_show_document_name(); /* a recovered document starts unsaved */
    quit = WP_FALSE;
    while (!quit) {
        wp_image_source img_src;
        u32 wake;

        /* Autosave (autosave.h) looks after every event, and asks for a
           timer only while a copy is owed -- an idle RetroWP with
           nothing unsaved wakes for nothing. */
        img_src.read = atari_read_image_row;
        img_src.user = NULL;
        wake = wp_autosave_poll(&g_ctx, &img_src);
        /* The script keyboard's chords are shift keys alone, which bring
           no event: a tenth of a second is soon enough to see them. */
        if (wake == 0 || wake > 100) wake = 100;
        /* MU_BUTTON with clicks 2, mask 1, state 1: the left button
           going down, and mcount says whether it was a double-click --
           a click places the caret, a double-click selects a word, line
           or paragraph (atari_click). A press held past the double-click
           time still comes back as one click with the button down, which
           is a drag. */
        events = WP_EVNT_MULTI(MU_MESAG | MU_KEYBD | MU_BUTTON | (wake > 0 ? MU_TIMER : 0), 2, 1, 1,
                             0, 0, 0, 0, 0,
                             0, 0, 0, 0, 0,
                             msg, (unsigned long)wake,
                             &mx, &my, &mbtn, &mkstate, &mkey, &mcount);
        atari_kbd_chord(window_handle, vdi_handle);
        if (events == MU_TIMER) continue;   /* only the timer: look again */
        if (events & MU_MESAG) {
            quit = wp_dispatch_message(window_handle, vdi_handle, msg);
        }
        if (!quit && (events & MU_KEYBD)) {
            /* With the Chat window in front, typing is its question
               (chat_key); a key it has no use for brings the document
               forward and goes there. */
            wp_bool taken = WP_FALSE;
            if (g_chat_win >= 0) {
                GRECT top;
                wind_get_grect(0, WF_TOP, &top);
                if (top.g_x == g_chat_win) {
                    taken = chat_key(window_handle, vdi_handle, mkey, mkstate);
                    if (!taken) wind_set(window_handle, WF_TOP, 0, 0, 0, 0);
                }
            }
            if (!taken) quit = wp_dispatch_key(window_handle, vdi_handle, mkey, mkstate);
        }
        if (!quit && (events & MU_BUTTON)) {
            atari_click(window_handle, vdi_handle, mx, my, mkstate, mcount);
        }
        /* Typing flips the unsaved flag without any menu pick, so the
           '*' in the title is checked after every event (a strcmp; the
           AES is only called when it changed). */
        if (!quit) atari_show_document_name();
        /* After the event and its redraw, never inside a redraw
           (pageview.h): a relayout that ran out of memory says so once
           rather than leaving the page blank. */
        if (!quit && wp_pageview_short_news()) wp_action_tell(&g_ctx, WP_PAGEVIEW_SHORT_MSG);
        /* Heartbeat, after dispatch rather than before: a dispatch that
           crashes or wedges must NOT be able to bump the count first. */
        if (g_atari_ci_active && !quit) {
            g_atari_ci_events++;
            atari_ci_write_alive();
        }
    }

    wp_docs_free(&g_ctx);
    if (g_ctx.doc_loaded) {
        wp_keymap_free(&g_ctx);
        wp_undo_journal_free(&g_journal);
        wp_document_free(&g_doc);
        g_ctx.doc_loaded = WP_FALSE;
    }

    help_doc_release();
    chat_close();
    wp_chatlog_free(&g_chat);

    if (g_spell_dict != NULL) {
        spell_dict_close(g_spell_dict);
        g_spell_dict = NULL;
    }

    offload_shutdown(); /* safe even if ensure_offload() was never called -- see offload_client.c */

    menu_bar(wp_menu_tree, MENU_REMOVE);
    wind_close(window_handle);
    wind_delete(window_handle);
    v_clsvwk(vdi_handle);
    appl_exit();
}
