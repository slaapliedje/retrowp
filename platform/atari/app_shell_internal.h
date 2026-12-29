/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_ATARI_APP_SHELL_INTERNAL_H
#define WP_ATARI_APP_SHELL_INTERNAL_H

#include <gem.h>
#include "gemcompat.h"   /* WP_AES_NEAR: wp_menu_tree is handed to the AES */
#include "types.h"

/* Private to platform/atari -- shared between app_shell.c (the real AES
   event loop, via app_shell.h's app_shell_run()) and
   host/tools/atari_smoke.c (the Hatari-based CI smoke test). Not
   installed; never included from engine/ or services/.

   Why a smoke test needs this at all: in this project's Hatari-based CI
   environment, synthetic mouse events cannot be reliably injected into
   the emulator (SDL relative-mouse steering was not controllable
   headlessly -- see docs/atari-platform.md). So the smoke test proves
   the real AES calls succeed (appl_init, menu_bar, wind_create/open all
   return success codes) and separately proves the message-dispatch
   logic is correct by calling wp_dispatch_message() directly with
   synthesized message arrays, instead of driving it end-to-end through
   a real evnt_multi() click. That gap is real and documented, not
   silently worked around. */

/* post-M8 (2nd revisit): a real 3-level SCREEN->BAR->titles restructuring
   was attempted here (to fix a real, source-verified bug where only the
   first menu title ever painted). It passed this project's OWN
   single-image CI (EmuTOS 0.9.12) cleanly, including a new
   cycle-detection self-check specifically added to catch a bad
   renumbering. But the multi-TOS matrix added in the SAME session
   (host/tools/ci_atari_matrix.sh) caught what single-image CI never
   could: the restructured tree causes a real bus-error crash under a
   newer EmuTOS build (1.4) and a real hang under real TOS 1.04 --
   confirmed via an A/B test against the pre-restructuring binary, which
   passes cleanly on BOTH. Reverted for that reason. (3rd revisit, same
   session): moving Format out of ROOT's ob_tail position was tried next,
   staying on the flat 2-level shape -- not a fix, just a safe place to
   land the new Format title without reintroducing risk.

   post-M8.5 (4th revisit): a real fix, this time grounded in the AES's
   OWN documented public contract rather than reverse-engineered EmuTOS
   source -- the Atari Compendium (Scott Sanders), queried directly via
   the atari-compendium MCP server, documents the canonical GEM menu-bar
   OBJECT shape in "The Menu Bar" (Chapter 6, pp. 6.25-6.26): ROOT is a
   G_IBOX with exactly two children, BAR and DROPDOWNS. BAR (a G_BOX) has
   exactly one child, ACTIVE, which holds every G_TITLE as ITS children.
   DROPDOWNS (a G_IBOX) holds one G_BOX per title -- positioned to fall
   underneath its corresponding title -- NOT nested under the title
   itself. This is why both prior bugs existed: menu_bar(MENU_INSTALL)'s
   internal ob_draw(tree, 1, MAX_DEPTH) call only ever walks DESCENDANTS
   of array index 1 (confirmed against objc_draw()'s public documented
   behavior, p.425 -- "renders an AES object tree on screen" from `obj`
   down `depth` levels, never siblings). With titles as index 1's
   siblings (every shape tried before this), only whichever title sat at
   index 1 ever painted. With dropdown boxes nested under their titles
   (the same past shapes), ob_draw's install-time walk reached them too,
   painting closed dropdowns as "glyph noise" (see git history) unless
   patched with OF_HIDETREE. Under the correct shape, BAR/ACTIVE/titles
   ARE index 1's whole subtree (so all titles paint), and DROPDOWNS is a
   separate subtree under ROOT that ob_draw(tree, 1, ...) never reaches
   at all (so dropdowns are structurally never install-time-painted,
   independent of OF_HIDETREE -- kept anyway, defensively, below).

   The Desk dropdown box has a separately documented shape (same pages):
   exactly 8 children -- an app-defined first item (here, "About
   RetroWP...", wired to the help viewer's About node), a disabled
   separator, then SIX dummy G_STRING objects the AES manages at
   MENU_INSTALL time to list running desk accessories/applications. This
   is now confirmed exactly, not just documented: a local EmuTOS source
   checkout's aes/gemmnlib.c defines THESCREEN=0, THEBAR=1, THEACTIVE=2
   (matching WP_MENU_OBJ_ROOT/BAR/ACTIVE exactly) and gemctrl.c's THEDESK=3
   (matching WP_MENU_OBJ_DESK_TITLE exactly) -- these are not this
   project's own numbering choice lining up by luck, they're the real AES's
   own hardcoded constants. menu_fixup() computes themenus =
   tree[THESCREEN].ob_tail (DROPDOWNS, by construction: DROPDOWNS must be
   ROOT's ob_tail) then dabox = tree[themenus].ob_head (the Desk box, by
   construction: it must be DROPDOWNS's ob_head), rebuilds dabox's child
   chain from scratch via ob_add() for dabox+1..dabox+cnt where
   cnt = D.g_accreg ? (2 + D.g_accreg) : 1 -- and include/sysconf.h defines
   NUM_ACCS as 6, so cnt tops out at 8, requiring dabox+1..dabox+8 (this
   tree's DESK_ABOUT..DESK_DUMMY6) to be valid, contiguous slots. Also
   confirmed by reading the source rather than assumed: menu_fixup()
   repoints each slot's ob_spec directly at EmuTOS's own internal
   accessory-title string (tree[ob].ob_spec = (LONG)D.g_acctitle[...]) --
   it does not write through the pointer already there, so a real TOS that
   behaves the same way would never touch the bytes of
   g_text_desk_dummyN[] itself. They're kept as writable static buffers
   anyway, defensively, since this was only verified for EmuTOS, not real
   TOS's own implementation.

   menu_sub() (same file) confirms the DROPDOWNS ordering requirement too:
   given a title's object index ititle, it walks
   tree[tree[THESCREEN].ob_tail].ob_head forward via ob_next exactly
   (ititle - THEACTIVE - 1) times to find that title's dropdown box -- so
   DROPDOWNS's child chain order must match ACTIVE's title order exactly,
   which is what this tree builds.

   One more residual, honestly-flagged gap: the Compendium's prose names
   BAR's one child "ACTIVE" and gives its size but never states its
   ob_type explicitly. G_BOX is used here (matching BAR, its parent, and
   every other hand-built container in this tree) as the most consistent
   reading, not a directly-cited fact.

   A real, reproducible timing artifact was found and fixed during this
   revisit, unrelated to the tree shape's correctness: host/tools/
   atari_smoke.c's very first synthetic MN_SELECTED dispatch (called
   directly, immediately after wind_open_grect(), bypassing the real
   event loop entirely -- see this header's own top-of-file comment on
   why) was flaky specifically against this bigger tree. See that file's
   own comment at the evnt_timer() call added to fix it.

   A second, independent, previously-undiscovered bug was found only by
   actually taking a real Hatari screenshot of the fixed tree (something
   none of CI checks): all five titles' text was painting on top of each
   other in the leftmost ~25 pixels, illegible. `graf_handle()`'s wcell/
   hcell out-params (system font character-cell size in real pixels) were
   being fetched and discarded (`&dummy` x4) since T4.1 -- a hand-built
   OBJECT tree, unlike one loaded via rsrc_load()/rsrc_obfix(), is never
   auto-scaled from character-cell units to pixels, so this tree's
   authored x-positions (0, 6, 12, 18, 25 -- character counts) were being
   used as raw, unscaled pixel coordinates. Invisible before this session
   because only one title ever painted at all, so relative spacing was
   never visually exercised. wp_menu_tree_init() now takes (wcell, hcell)
   and scales every ob_x/ob_width/ob_y/ob_height in place as its final
   step; both real call sites now pass graf_handle()'s real values
   through instead of discarding them.

   This must clear the FULL multi-TOS matrix (ci_atari_matrix.sh), not
   just single-image CI, before being trusted -- exactly the lesson the
   2nd revisit above already paid for once. See docs/atari-platform.md
   for the verification record. */
#define WP_MENU_OBJ_ROOT               0
#define WP_MENU_OBJ_BAR                1
#define WP_MENU_OBJ_ACTIVE             2
#define WP_MENU_OBJ_DESK_TITLE         3
#define WP_MENU_OBJ_FILE_TITLE         4
#define WP_MENU_OBJ_EDIT_TITLE         5
/* View (M19): Page View, Zoom, Grid. Its title sits between Edit and
   Tools -- titles must be contiguous (menu_sub walks to a title's box by
   index arithmetic), so everything from Tools on moved up one; its box
   and items are appended, items being found by link. */
#define WP_MENU_OBJ_VIEW_TITLE         6
#define WP_MENU_OBJ_TOOLS_TITLE        7
#define WP_MENU_OBJ_FORMAT_TITLE       8
/* Style (gap analysis step 4), Atari Works' letters menu, between
   Format and Help: inserted at 9 so the titles stay contiguous, and
   everything from Help's title on moved up one, as View did before
   it. Its box and its new items are appended; Bold, Italic,
   Underline, Outline, Size +/- and Type Macros moved into it from
   Format by link, keeping their names. */
#define WP_MENU_OBJ_STYLE_TITLE        9
/* Help's title. It MUST live here, immediately after Format, and every
   title MUST stay contiguous from WP_MENU_OBJ_DESK_TITLE -- this is not
   tidiness, it is the AES's own addressing scheme. This header already
   records it above, from a direct read of EmuTOS's aes/gemmnlib.c:
   menu_sub() finds a title's dropdown box by walking DROPDOWNS's child
   chain forward exactly (ititle - THEACTIVE - 1) times, i.e. by ARRAY
   INDEX arithmetic on the title, not by any link the title carries.

   Learned the hard way anyway: Help was first APPENDED at index 40 (to
   avoid renumbering, which has broken this tree twice before), leaving
   the chain links correct and every selfcheck green. 40 - 2 - 1 = 37
   steps down a chain with six children, so the AES walked off the end
   and stopped erasing dropdowns entirely -- traversing the menu bar left
   every box it passed painted on screen at once. Nothing structural was
   wrong, so no selfcheck could see it; it took a real Hatari screenshot
   of a cursor traverse, and an A/B against the pre-change binary, to
   catch and attribute. At index 8 the arithmetic gives 8 - 2 - 1 = 5,
   the sixth child of DROPDOWNS, which is Help's box. */
#define WP_MENU_OBJ_HELP_TITLE         10
#define WP_MENU_OBJ_DROPDOWNS          11
#define WP_MENU_OBJ_DESK_BOX           12
#define WP_MENU_OBJ_DESK_ABOUT         13
#define WP_MENU_OBJ_DESK_SEP           14
#define WP_MENU_OBJ_DESK_DUMMY1        15
#define WP_MENU_OBJ_DESK_DUMMY2        16
#define WP_MENU_OBJ_DESK_DUMMY3        17
#define WP_MENU_OBJ_DESK_DUMMY4        18
#define WP_MENU_OBJ_DESK_DUMMY5        19
#define WP_MENU_OBJ_DESK_DUMMY6        20
#define WP_MENU_OBJ_FILE_BOX           21
#define WP_MENU_OBJ_FILE_OPEN          22
#define WP_MENU_OBJ_FILE_SAVE          23
#define WP_MENU_OBJ_FILE_QUIT          24
#define WP_MENU_OBJ_EDIT_BOX           25
#define WP_MENU_OBJ_EDIT_CUT           26
#define WP_MENU_OBJ_EDIT_COPY          27
#define WP_MENU_OBJ_EDIT_PASTE         28
#define WP_MENU_OBJ_TOOLS_BOX          29
#define WP_MENU_OBJ_TOOLS_SPELLCHECK   30
#define WP_MENU_OBJ_TOOLS_THESAURUS    31
#define WP_MENU_OBJ_TOOLS_GRAMMARCHECK 32
#define WP_MENU_OBJ_TOOLS_CHAT         33
#define WP_MENU_OBJ_FORMAT_BOX         34
#define WP_MENU_OBJ_FORMAT_BOLD        35
#define WP_MENU_OBJ_FORMAT_ITALIC      36
#define WP_MENU_OBJ_FORMAT_UNDERLINE   37
#define WP_MENU_OBJ_FORMAT_SIZE_UP     38
#define WP_MENU_OBJ_FORMAT_SIZE_DOWN   39
#define WP_MENU_OBJ_FORMAT_ALIGN_LEFT    40
#define WP_MENU_OBJ_FORMAT_ALIGN_CENTER  41
#define WP_MENU_OBJ_FORMAT_ALIGN_RIGHT   42
/* Help (M8.5's action registry finally reaching this backend's own menu
   bar). APPENDED at the end rather than inserted in on-screen order:
   nothing in the AES cares about array position -- it walks ob_next/
   ob_head/ob_tail indices -- and renumbering the 40 entries above is
   precisely the class of edit this tree has already been broken by
   twice. The one real array-order rule, OF_LASTOB on the final object,
   moves with the append (asserted in wp_menu_tree_selfcheck), and the
   one real contiguity rule applies only to the AES-reserved Desk block
   at 10..17, far above anything touched here. So: array order no longer
   matches menu-bar order, deliberately. */
#define WP_MENU_OBJ_HELP_BOX             43
#define WP_MENU_OBJ_HELP_CONTENTS        44
#define WP_MENU_OBJ_HELP_KEYS            45
#define WP_MENU_OBJ_HELP_FORMAT          46
/* File > New (T170). APPENDED for exactly the reason Help's block above
   was: array position is nothing to the AES -- it walks ob_next/ob_head/
   ob_tail indices -- while renumbering the 44 entries above is the
   precise class of edit that has broken this tree twice. The two rules
   that DO bind are both still honoured: OF_LASTOB moves to this new
   final object, and the AES-reserved Desk block at 10..18 plus the
   contiguous title run at 3..8 are untouched, so menu_sub()'s
   (ititle - THEACTIVE - 1) arithmetic is unaffected.

   Only the File dropdown's own sibling chain and item y-positions
   change, and wp_menu_tree_selfcheck walks that chain. */
#define WP_MENU_OBJ_FILE_NEW             47
#define WP_MENU_OBJ_EDIT_UNDO            48
/* File > Save As. Appended, like New and Undo: array order is nothing
   to the AES. OF_LASTOB moves to this final object. */
#define WP_MENU_OBJ_FILE_SAVE_AS         49
/* File > Print..., appended the same way; OF_LASTOB moves here. */
#define WP_MENU_OBJ_FILE_PRINT           50
/* File > Mail Merge... and Tools > Insert Field... (M18), appended the
   same way; OF_LASTOB moves to the last. */
#define WP_MENU_OBJ_FILE_MERGE           51
#define WP_MENU_OBJ_TOOLS_INSERTFIELD    52
/* Format > Style... and Define Style... (M19), appended the same way. */
#define WP_MENU_OBJ_FORMAT_STYLE         53
#define WP_MENU_OBJ_FORMAT_DEFINESTYLE   54
/* Tools > Insert Footnote (M19), appended likewise. */
#define WP_MENU_OBJ_TOOLS_INSERTFOOTNOTE 55
#define WP_MENU_OBJ_VIEW_BOX             56
#define WP_MENU_OBJ_VIEW_PAGE            57
#define WP_MENU_OBJ_VIEW_ZOOM            58
#define WP_MENU_OBJ_VIEW_GRID            59
/* Format > Columns... (M19), appended last in the Format chain. */
#define WP_MENU_OBJ_FORMAT_COLUMNS       60
/* Tools > Envelope... (M19), appended last in the Tools chain. */
#define WP_MENU_OBJ_TOOLS_ENVELOPE       61
/* File > Settings... (M21 T21.4), appended: after Mail Merge in the
   File chain, before Quit. */
#define WP_MENU_OBJ_FILE_SETTINGS        62
/* File > Save to Pi and Open from Pi... (M21 T21.6), appended: after
   Settings in the File chain, before Quit. */
#define WP_MENU_OBJ_FILE_SAVE_TO_PI      63
#define WP_MENU_OBJ_FILE_OPEN_FROM_PI    64
#define WP_MENU_OBJ_TOOLS_KEYBOARD          65
/* Format > Type Macros... (M30 T30.1), appended last in the Format chain. */
#define WP_MENU_OBJ_FORMAT_TYPEMACROS       66
#define WP_MENU_OBJ_FORMAT_STYLESHEET       67
/* Format > Outline (M30 T30.3), appended to the array, linked in after Underline. */
#define WP_MENU_OBJ_FORMAT_OUTLINE          68
/* Format > Title Page (M30 T30.4), appended last in the Format chain. */
#define WP_MENU_OBJ_FORMAT_TITLEPAGE        69
/* Format > Tab Marks... (M30 T30.5), appended last in the Format chain. */
#define WP_MENU_OBJ_FORMAT_TABMARKS         70
/* Tools > Contents (M30 T30.6), appended last in the Tools chain. */
#define WP_MENU_OBJ_TOOLS_CONTENTS          71
/* Tools > Index Entry... and Build Index (M30 T30.7), appended last in
   the Tools chain. */
#define WP_MENU_OBJ_TOOLS_INDEXENTRY        72
#define WP_MENU_OBJ_TOOLS_BUILDINDEX        73
/* Tools > Margin Note... (M30 T30.8), appended last in the Tools chain;
   Edit > Next Note, appended last in the Edit chain (the box to twelve
   columns for it). */
#define WP_MENU_OBJ_TOOLS_MARGINNOTE        74
#define WP_MENU_OBJ_EDIT_NEXTNOTE           75
/* Edit > Arrange... (M30 T30.9), appended last in the Edit chain. */
#define WP_MENU_OBJ_EDIT_ARRANGE            76
/* Tools > Translate... (M32 T32.2), appended last in the Tools chain. */
#define WP_MENU_OBJ_TOOLS_TRANSLATE         77
/* Edit > Go to Page... (gap analysis step 3), appended last in the Edit chain. */
#define WP_MENU_OBJ_EDIT_GOTOPAGE           78
#define WP_MENU_OBJ_STYLE_BOX              79
#define WP_MENU_OBJ_STYLE_PLAIN            80
#define WP_MENU_OBJ_STYLE_SUPER            81
#define WP_MENU_OBJ_STYLE_SUB              82
/* Format > Line Spacing... (gap analysis step 4), appended last in the Format chain. */
#define WP_MENU_OBJ_FORMAT_SPACING         83
/* Format > Delete Style... (gap analysis step 4), appended after it. */
#define WP_MENU_OBJ_FORMAT_DELETESTYLE     84
/* Edit > Insert Date and Insert Time (gap analysis step 4), appended last in the Edit chain. */
#define WP_MENU_OBJ_EDIT_INSERTDATE        85
#define WP_MENU_OBJ_EDIT_INSERTTIME        86
/* File > Close and Documents... (docs.h), appended to the array, linked in
   after Open from Pi. */
#define WP_MENU_OBJ_FILE_CLOSE             87
#define WP_MENU_OBJ_FILE_DOCUMENTS         88
/* Edit > Draw... and Draw Pattern... (M40 T40.3), appended last in the Edit chain. */
#define WP_MENU_OBJ_EDIT_DRAW              89
#define WP_MENU_OBJ_EDIT_DRAWPATTERN       90
#define WP_MENU_OBJ_FORMAT_HEADERFOOTER    91
#define WP_MENU_OBJ_COUNT        92

extern WP_AES_NEAR OBJECT wp_menu_tree[WP_MENU_OBJ_COUNT];

/* Patches ob_spec.free_string on the title/item objects, then scales
   every populated ob_x/ob_y/ob_width/ob_height in wp_menu_tree[] from
   the array literal's logical character-cell units into real pixels
   (ob_x/ob_width *= wcell, ob_y/ob_height *= hcell). Hand-built OBJECT
   trees are never passed through rsrc_load()/rsrc_obfix() -- the one
   real mechanism that would otherwise do this scaling for a
   resource-file-loaded tree -- so this project's own code must do it.
   wcell/hcell are graf_handle()'s first two out-params (system default
   text font's character cell width/height in pixels, per the Atari
   Compendium's own graf_handle() reference); the caller must call
   graf_handle() itself and pass those through, not query font metrics
   directly (CLAUDE.md's font-metrics-abstraction rule). Must run before
   menu_bar() -- both for the string patching (C89 has no designated
   initializers, so the OBSPEC union in the static array literal is left
   {0}) and the scaling. Call exactly once per process -- calling twice
   double-scales every coordinate.

   screen_w_px/screen_h_px are the REAL screen size in pixels (VDI
   v_opnvwk work_out[0]/[1] plus one), used to size the four container
   objects that the compile-time literal cannot express: the literal's
   nominal 40-cell width is only correct on a 320px screen, and its
   1-cell-tall ROOT does not enclose DROPDOWNS at all -- which is why
   dropdowns never rendered. See the function body for the full
   derivation. */
void wp_menu_tree_init(short wcell, short hcell,
                        short screen_w_px, short screen_h_px);

/* Walks ob_next/ob_head/ob_tail and asserts the sibling-chain convention
   holds (see app_shell.c for the convention itself). A hand-built GEM
   OBJECT tree with a wrong index silently breaks menu_bar() with no
   error return in some AES implementations, so this is checked
   explicitly rather than trusted. */
wp_bool wp_menu_tree_selfcheck(void);
/* The app_shell.c line of the assertion that last failed it, 0 if none. */
short   wp_menu_tree_selfcheck_fail_line(void);

/* Dropdown placement, clamped so a box's right edge never leaves the
   screen -- Atari's own rule from RCSMENU.C's fix_menu_bar(), and a
   crash rather than a cosmetic issue if skipped: TOS's menu_sr() saves
   the screen under a dropdown via bb_save() WITHOUT clipping the
   rectangle first. See the definition in app_shell.c for the full
   account. */
short wp_menu_dropdown_x(short title_x, short box_w, short screen_w,
                         short wcell);
wp_bool wp_menu_dropdown_geometry_selfcheck(void);

/* The backend's whole menu selfcheck: platform/common/menucheck.h's
   portable table checks, then wp_menu_tree_selfcheck's GEM OBJECT tree
   checks, then a leaf-level sweep (every item is a real G_STRING with a
   label, none hidden, and the dispatched/inert leaf counts are what the
   MN_SELECTED switch was written against). Run on-target by SMOKE.PRG.
   See app_shell.c for what the leaf-count constants are FOR -- they are
   a tripwire for adding a menu item without a dispatch case, not proof
   that dispatch exists. */
wp_bool wp_atari_menu_selfcheck(void);

/* Handles one AES message as delivered in evnt_multi's MesagBuf (msg[0]
   is the message type; the rest depend on type -- see the AES message
   layout in gem.h/mt_gem.h). Returns WP_TRUE if the app should quit
   (Quit menu item selected, the window was closed, or the AES sent
   AP_TERM -- which asks the writer nothing: unsaved work goes to the
   recovery file, recovery.h). vdi is needed because WM_REDRAW
   repaints through the VDI clip/fill seam. */
wp_bool wp_dispatch_message(short window_handle, VdiHdl vdi, short msg[8]);

/* Tells an AES 4.0+ (XaAES, MagiC, N.AES) that this program understands
   AP_TERM, so its task manager and shutdown ask instead of killing.
   Does nothing on an older AES; on gem4xe it always registers. Call
   once, right after appl_init. */
void atari_register_ap_term(void);

/* T4.2: imports a short multi-word paragraph, relayouts it at a column
   width deliberately narrow enough to force wrapping, and checks two
   properties quantitatively through the REAL VDI metrics seam
   (metrics_atari.c) rather than by eyeballing a screenshot: more than
   one line results, and every line's measured width stays within the
   requested column (none of this fixture's words are wide enough to
   need the single-overlong-word overflow allowance -- see
   docs/layout.md). This is the on-target equivalent of the host suite's
   test_layout_greedy_wrap_hand_computed_fixture, minus the exact
   hand-computed widths (VDI's bitmap system font metrics aren't known
   ahead of time the way the host stub's fake monospace metrics are). */
wp_bool wp_atari_layout_selfcheck(void);

/* Handles one MU_KEYBD event (evnt_multi's Key output: ASCII in the low
   byte, scan code in the high byte -- see atari_translate_key's own
   comment in app_shell.c for the real IKBD scan-code table this is
   built from). M8.5: translates the key to a portable wp_key_event and
   feeds it to vi-mode (engine/src/vimode.c) first; a key vi-mode itself
   doesn't consume falls through to the action registry's Ctrl+<letter>
   shortcuts (platform/common/actions.c). Forces an immediate repaint
   since AES has no way to know typing changed the window's content.
   Returns WP_TRUE if the app should quit (':q'/':wq' or the Ctrl+Q
   shortcut), matching wp_dispatch_message's own convention. A no-op
   (returns WP_FALSE) if no document is loaded (smoke test path).
   kstate is evnt_multi's own kstate output (M10 Phase 2), passed
   straight through to atari_translate_key -- see that function's own
   comment. */
wp_bool wp_dispatch_key(short window_handle, VdiHdl vdi, short key, short kstate);

/* T4.3: proves plat_file_* and plat_clipboard_* work end to end WITHOUT
   needing the file selector or a real menu click (both GUI-dependent
   and outside this project's scripted-Hatari-testing reach -- see the
   "no real mouse-driven end-to-end test" gap above, which applies
   equally here). Round-trips a fixture string through plat_file_write/
   plat_file_read at a fixed scratch path, and separately through
   plat_clipboard_set_text/get_text, and checks both come back
   byte-identical. */
wp_bool wp_atari_file_clipboard_selfcheck(void);

/* T4.4: builds a genuinely multi-page document (real US Letter page
   dimensions through wp_document_paginate -- the first time this app
   exercises pagination at all; T4.2/T4.3 only ever called
   wp_paragraph_relayout directly for the single-window on-screen flow),
   edits it, saves it, and frees everything. Two independent memory
   signals: GEMDOS Malloc(-1L) (largest free block) at each step proves
   real headroom within the 1MB config, and mem_atari_live_count()
   (mem_atari.h) after everything is freed is the actual leak check --
   Malloc(-1L) turned out NOT to move for allocation traffic this small
   (mintlib claims its heap from GEMDOS once at startup and manages it
   internally; confirmed empirically, see docs/atari-platform.md), so it
   is headroom evidence only, not a leak proxy. The three *_out params
   (any may be NULL) report the Malloc(-1L) readings for the caller to
   log; the return value is the pass/fail verdict: page_count > 1,
   comfortable headroom after loading, and mem_atari_live_count() == 0
   after everything is freed. */
short wp_atari_memory_budget_fail_line(void);   /* app_shell.c line of the failing step, or 0 */
wp_bool wp_atari_memory_budget_selfcheck(long *free_before_out,
                                          long *free_after_load_out,
                                          long *free_after_free_out);

/* M5 UI wiring: proves the RTF/spell code paths platform/atari's menu
   actions now use actually work through REAL plat_file_* calls on this
   target, the same way wp_atari_file_clipboard_selfcheck already does
   for plaintext -- self-contained scratch fixtures (a temp .RTF file, a
   temp 4-word dictionary file), no shipped dictionary asset required.
   Deliberately does NOT call do_spell_check() itself: that function's
   form_alert() blocks waiting for a button click, which would hang this
   headless CI run forever (see docs/atari-platform.md) -- only the
   non-blocking building blocks (extension sniffing, format_rtf_import/
   export, spell_dict_open/spell_check_word/spell_suggest) are exercised
   here. */
wp_bool wp_atari_rtf_spell_selfcheck(void);

/* post-M6: proves extract_word_before_cursor() -- the new pure-logic
   piece behind the Thesaurus menu action -- against a handful of fixture
   documents/cursor positions (a word right at the cursor, no word at
   all, cursor at document start). Deliberately does NOT call
   do_thesaurus() itself (form_alert() again) or offload_init() against a
   real gateway: the offload_client.c <-> real-gateway round trip over
   real emulated RS-232 is already proven end to end by T6.3's
   atari_serial_smoke.c/ci_atari_serial.sh, reusing the exact same
   client API this menu action calls -- re-proving that here would just
   add ~2s of guaranteed-to-fail connect/handshake timeout to every
   ci_atari.sh run (no gateway is attached in that harness) for no new
   coverage. */
wp_bool wp_atari_wordstar_selfcheck(void);
wp_bool wp_atari_thesaurus_selfcheck(void);

/* M8 T8.1/T8.2: proves the non-blocking pieces behind the Grammar Check
   menu action -- extracting the current paragraph's plain text, mapping
   a paragraph-relative byte range back to a (run_index, run-local
   offset) pair (declining when a range crosses a run boundary),
   decoding the OFFLOAD_GRAMMAR_CHECK wire response shape, and (T8.2) a
   representative real call into services/grammar's grammar_lite_check()
   -- against fixture documents/cursor positions and a hand-built canned
   response buffer. The grammar_lite_check() call is real cross-target
   verification, not redundant with host/tests/test_grammar.c: that
   suite proves the RULE LOGIC exhaustively but only as compiled by the
   host cc, while this proves the exact same source still behaves
   correctly once cross-compiled for m68k and actually run under real
   CPU emulation -- the same reasoning wp_atari_rtf_spell_selfcheck()
   already applies to spell_check_word/spell_suggest. Deliberately does
   NOT call do_grammar_check() itself (form_alert() blocks) or
   offload_init() against a real gateway: the offload_client.c round
   trip is already proven generic (works for any op, arbitrary payload
   sizes) over real emulated RS-232 by T6.3's atari_serial_smoke.c and
   T7.4's atari_convert_smoke.c, so re-proving it here for this one
   specific op would add nothing new -- same reasoning
   wp_atari_thesaurus_selfcheck's own comment already gives. */
wp_bool wp_atari_grammar_check_selfcheck(void);

/* M8 T8.3: proves offload_caps_supports() -- the new pure bit-check
   behind Chat's "consult CAPS before submitting" behavior -- against a
   hand-built offload_capabilities value with a known bitmask (CHAT bit
   set, IMAGE bit clear). There is little else new and non-blocking to
   test here: Chat's prompt extraction reuses extract_current_paragraph_text()
   (already proven by wp_atari_grammar_check_selfcheck()), and its
   response has no structure to decode (docs/formats/offload-protocol.md
   -- the reply is shipped back verbatim, unlike GRAMMAR_CHECK's issue
   list). Deliberately does NOT call do_chat() itself (form_alert()
   blocks) or offload_init()/offload_query() against a real gateway --
   same reasoning every other selfcheck in this file already gives. */
wp_bool wp_atari_chat_selfcheck(void);

/* Proves needs_80_column_warning()'s threshold logic against the three
   real resolutions this project's target hardware actually has (ST
   low/medium-res, plus a wide/overscan case) rather than the real
   form_alert() dialog itself, which -- like every other blocking
   dialog in this file -- isn't exercised by CI. See
   docs/atari-platform.md for how the 640px threshold was verified
   against the real SpeedoGDOS INSTALL.PRG. */
wp_bool wp_atari_resolution_selfcheck(void);

/* post-M8 (3rd revisit): proves the non-blocking pieces behind the
   Format menu/keyboard-shortcut actions (Bold/Italic/Underline, Font
   Size, Alignment) -- cstyle/pstyle find_or_add dedup, the paint-time
   alignment offset arithmetic against hand-computed values, and that
   every Ctrl+letter shortcut code is distinct from the others and from
   backspace/printable-insert. Does not call toggle_style_flag/
   change_font_size/apply_alignment themselves (those operate on this
   file's global g_doc/g_doc_loaded editor state, which this smoke test
   never populates -- same boundary every other selfcheck here
   respects) or wp_dispatch_key end-to-end for the same reason. See
   docs/atari-platform.md. */
wp_bool wp_atari_format_selfcheck(void);

/* M8.5: proves plat_dialog_choice's OBJECT-tree construction
   (platform/atari/dialog_atari.c) for a representative option_count --
   index arithmetic, ob_next/head/tail linkage, exactly-one-default-
   selected -- without ever calling the blocking, interactive form_do(),
   the same boundary every other selfcheck here respects. See
   docs/atari-platform.md's Format Size/Alignment dialogs section. */
wp_bool wp_atari_dialog_selfcheck(void);

/* M21 T21.4: the same for plat_dialog_form's tree (dialog_atari.c) --
   one OF_LASTOB, the chain, exactly the text fields editable as
   G_FTEXTs on their own TEDINFOs, form_do's start object editable,
   choices as TOUCHEXIT buttons, a smaller form after a bigger one. */
wp_bool wp_atari_form_selfcheck(void);

/* M8.5 Phase 9: proves atari_translate_key (app_shell.c)'s IKBD scan-
   code table against real (scan, ascii) values from the Atari
   Compendium, including the Ctrl+[-vs-Escape disambiguation that only
   works because scan code is checked before ASCII -- see the selfcheck's
   own comment and docs/vimode.md. A real interactive Hatari verification
   was attempted for this phase and did not reliably demonstrate a
   keystroke reaching RETROWP.PRG end-to-end in this environment (see
   docs/atari-platform.md); this selfcheck is the rigorous substitute,
   same boundary every other wp_atari_*_selfcheck here already respects. */
wp_bool wp_atari_key_translate_selfcheck(void);

/* M8.5 Phase 10: proves the compiled-in help content (docs/help/
   retrowp.help via the generated header) parses cleanly with every
   link resolving, and that the pager's greedy word-wrap
   (wp_help_wrap_line, platform/common/help_view.c) runs correctly
   against REAL Atari VDI-measured font metrics, not just host/tests'
   simplified fake-monospace ones. Does not open the help viewer itself
   or call wp_help_view_paint -- same no-real-window/no-blocking-call
   boundary every other selfcheck in this file respects. See
   docs/help.md. */
wp_bool wp_atari_help_selfcheck(void);

/* M10 Phase 6: proves wp_config_load resolves all five real keymap=
   values against a real file at WP_ATARI_CONFIG_PATH -- see
   app_shell.c's own comment on wp_atari_config_selfcheck for what it
   checks and why. */
wp_bool wp_atari_config_selfcheck(void);

/* AP_TERM writes the unsaved document to the recovery file and reads it
   back, through the real dispatch and real GEMDOS files (recovery.h). */
wp_bool wp_atari_recovery_selfcheck(void);

#ifdef WP_ATARI_BENCH
/* BENCH.PRG's timings, in 200 Hz ticks: full relayout, 20 keystrokes,
   10 lines scrolled, 5 whole-window repaints (app_shell.c); note hears
   each as it is measured. */
wp_bool wp_atari_bench(short window_handle, VdiHdl vdi, long ticks[4],
                       void (*note)(const char *what, long v));
#endif

#endif /* WP_ATARI_APP_SHELL_INTERNAL_H */
