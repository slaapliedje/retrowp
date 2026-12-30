/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_ACTIONS_H
#define WP_ACTIONS_H

#include "types.h"
#include "app_ctx.h"
#include "format_rtf.h"

/* Single canonical action registry (M8.5), replacing what was
   previously two independently-maintained switch statements in
   platform/atari/app_shell.c: one for MN_SELECTED menu dispatch, one
   for wp_dispatch_key's keyboard shortcuts, hand-duplicating the same
   action set. A future backend (Amiga/Mac/DOS) builds its own native
   menu by folding over g_wp_actions[] grouped by .group instead of
   inventing a new data structure -- see docs/atari-platform.md's
   "Boot resolution"/menu sections and CLAUDE.md's platform/common/
   layer rule.

   Build discipline: this file (and actions.c) may call platform.h
   functions but must NEVER #include a native header (gem.h,
   exec/types.h, MacTypes.h, dos.h). This is enforced by construction,
   not just convention -- platform/common/ is compiled by EVERY target's
   own toolchain (host cc, the Atari m68k cross-compiler, and eventually
   Amiga/Mac/DOS cross-compilers); a stray native #include breaks the
   host build immediately, since no such header exists there. */

typedef enum {
    /* New comes first because that is where it belongs in a File menu,
       and because backends that fold over this table in order (Amiga,
       Mac) get the on-screen order straight from here. Inserting rather
       than appending renumbers every id below, which is safe: no action
       id is ever written to disk or the wire -- the config file stores
       keymap NAMES, not action numbers -- and every reference in this
       codebase is symbolic. */
    WP_ACT_FILE_NEW = 0,
    WP_ACT_FILE_OPEN,
    WP_ACT_FILE_SAVE,
    WP_ACT_FILE_SAVE_AS,
    WP_ACT_FILE_QUIT,
    WP_ACT_EDIT_CUT,
    WP_ACT_EDIT_COPY,
    WP_ACT_EDIT_PASTE,
    WP_ACT_EDIT_UNDO,
    WP_ACT_FORMAT_BOLD,
    WP_ACT_FORMAT_ITALIC,
    WP_ACT_FORMAT_UNDERLINE,
    WP_ACT_FORMAT_SIZE,
    WP_ACT_FORMAT_ALIGN,
    WP_ACT_TOOLS_SPELLCHECK,
    WP_ACT_TOOLS_THESAURUS,
    WP_ACT_TOOLS_GRAMMARCHECK,
    WP_ACT_TOOLS_CHAT,
    WP_ACT_TOOLS_INSERTIMAGE,
    WP_ACT_TOOLS_DICTATE,
    WP_ACT_HELP_CONTENTS,
    WP_ACT_HELP_KEYS,
    WP_ACT_HELP_FORMAT,
    /* Paragraph formatting, the ruler bar's buttons (rulerbar.h). Group
       NONE: reached by clicking the ruler bar, and by any backend that
       chooses to bind them; every one has a portable handler. They act
       on every paragraph the selection touches, else on the caret's. */
    WP_ACT_PARA_LEFT,
    WP_ACT_PARA_CENTER,
    WP_ACT_PARA_RIGHT,
    WP_ACT_PARA_JUSTIFY,
    WP_ACT_PARA_SINGLE,
    WP_ACT_PARA_ONEHALF,
    WP_ACT_PARA_DOUBLE,
    WP_ACT_PARA_INDENT_LESS,
    WP_ACT_PARA_INDENT_MORE,
    /* Insert a page break at the caret: the paragraph is split there and
       the part after it starts a new page (page_break_before). At the
       start of a paragraph it toggles that paragraph's break instead. */
    WP_ACT_PARA_PAGE_BREAK,
    /* The running header and footer (docmodel.h, wp_section): a prompt
       in the status line, pre-filled with the current text. '|' splits
       left|centre|right, '#' is the page number. */
    WP_ACT_PAGE_HEADER,
    WP_ACT_PAGE_FOOTER,
    /* Font...: the target's typefaces (plat_font_face_count), eight to
       a page of the choice dialog; on the selection if there is one,
       else the input style. */
    WP_ACT_FORMAT_FONT,
    /* Page Setup...: the caret's section's paper (a choice of sizes, each
       upright or on its side) or its margins (a status-line prompt, in
       inches -- "1" for all four, or left right top bottom; "2.5cm"
       works too). */
    WP_ACT_PAGE_SETUP,
    /* Insert Section Break: a new section from the caret on (the
       paragraph split there first if the caret is inside one), taking
       this one's paper, margins, header and footer to start with. One
       undo step; Backspace at a section's start removes the break. */
    WP_ACT_SECTION_BREAK,
    /* File > Print: the gateway's printer, or the machine's own
       (wp_action_file_print). */
    WP_ACT_FILE_PRINT,
    /* Format > Borders...: a box or rules around the paragraphs the
       selection touches (else the caret's) -- none, a box, top, bottom,
       or top and bottom; single, double or thick -- and shading behind
       them. A box over several paragraphs is one box (docmodel.h). */
    WP_ACT_FORMAT_BORDERS,
    /* Format > Table...: insert a table (columns, then rows), or insert
       or delete a row or a column at the caret's cell (table.h). Tab and
       Shift+Tab move between cells (keymap.c). */
    WP_ACT_FORMAT_TABLE,
    /* T16.5: Tools > Insert Clipart -- the bundled set (clipart/CLIPART.TXT),
       chosen by category and piece, inserted as a drawing. */
    WP_ACT_TOOLS_INSERTCLIPART,
    /* M18: File > Mail Merge -- a data file chosen, the document made one
       copy a record with its «fields» filled (merge.h), handed over as a
       new, unsaved document; Tools > Insert Field types a «Name». */
    WP_ACT_FILE_MERGE,
    WP_ACT_TOOLS_INSERTFIELD,
    /* M19: Format > Style -- the selection's paragraphs put in a named
       style (styles.h); Format > Define Style -- the caret paragraph's
       look kept as one. */
    WP_ACT_FORMAT_STYLE,
    WP_ACT_FORMAT_DEFINESTYLE,
    /* M19: Tools > Insert Footnote -- a reference at the caret and its
       note at the foot of the page, the caret moved into it (notes.h). */
    WP_ACT_TOOLS_INSERTFOOTNOTE,
    /* M19: the View menu -- page view on and off, its zoom, the layout
       grid (pagecanvas.h). The shell redraws whole after each. */
    WP_ACT_VIEW_PAGE,
    WP_ACT_VIEW_ZOOM,
    WP_ACT_VIEW_GRID,
    /* M19: Format > Columns -- the caret's section in one to four
       newspaper columns (docmodel.h, wp_section.columns). */
    WP_ACT_FORMAT_COLUMNS,
    /* M19: Tools > Envelope -- an envelope addressed from the selection
       (or as typed) added before the document, as its first section. */
    WP_ACT_TOOLS_ENVELOPE,
    /* M21 T21.4: File > Settings -- the writer's settings (settings.h)
       in one dialog, kept in the configuration file. */
    WP_ACT_FILE_SETTINGS,
    /* M21 T21.6: File > Save to Pi and File > Open from Pi -- the
       gateway's document store (pistore.h). Each shell runs its own Save
       or Open with ctx->to_pi / ctx->from_pi set. */
    WP_ACT_FILE_SAVE_TO_PI,
    WP_ACT_FILE_OPEN_FROM_PI,
    /* M24 T24.5, M26 T26.3: Tools > Keyboard -- the layout typed in
       (kbdlayout.h): Latin, Greek, Russian or Ukrainian. */
    WP_ACT_TOOLS_KEYBOARD,
    /* The chosen layout on or off, from Latin: each machine's own chord
       (Alt+Shift, Command-Space on the Mac); in no menu. */
    WP_ACT_TOOLS_KBD_SWITCH,
    /* M30 T30.1: Format > Type Macros -- Atari Works' Font/Style/Size
       macros (typemacro.h): apply one, or define one. */
    WP_ACT_FORMAT_TYPEMACROS,
    WP_ACT_FORMAT_STYLESHEET,
    /* M30 T30.3: Format > Outline, hollow letters (Atari Works' ^E);
       shown in the menus right after Underline. */
    WP_ACT_FORMAT_OUTLINE,
    /* M30 T30.4: Format > Title Page, on or off for the caret's section:
       its first page without header and footer (Atari Works' Title
       Page). Last in Format: after Footer it would take Table's T and
       leave Style Sheet no letter in the DOS menu bar. */
    WP_ACT_FORMAT_TITLEPAGE,
    /* M30 T30.5: Format > Tab Marks -- one tab stop's place, kind and
       leader, or its removal, in the caret's or selected paragraphs.
       "Tab Stop" would have no letter of its own in the DOS menu bar. */
    WP_ACT_FORMAT_TABMARKS,
    /* M30 T30.6: Tools > Contents -- a table of contents built from
       Heading 1-3 at the caret, or the one the document has brought up
       to date (toc.h). */
    WP_ACT_TOOLS_CONTENTS,
    /* M30 T30.7: Tools > Index Entry... marks the selection as an index
       entry (a main and an optional sub-entry); Tools > Build Index makes
       the index from the marks, or brings it up to date (docindex.h). */
    WP_ACT_TOOLS_INDEX_MARK,
    WP_ACT_TOOLS_INDEX,
    WP_ACT_TOOLS_NOTE,
    WP_ACT_TOOLS_NOTE_NEXT,
    /* M30 T30.9: Edit > Arrange... (the DOS Format menu is full),
       stacking: place the caret's paragraph (or the selected ones) at a
       spot on the page, bring its frame to the front or send it to the
       back, behind the text or in front, or back into the text. */
    WP_ACT_EDIT_ARRANGE,
    /* M32 T32.2: Tools > Translate... -- the document into another
       language on the Pi (translate_ui.c, wp_action_translate). */
    WP_ACT_TOOLS_TRANSLATE,
    /* Gap analysis step 3: Edit > Go to Page... -- Atari Works' ^G. */
    WP_ACT_EDIT_GOTO_PAGE,
    /* Gap analysis step 4: Style > Plain Text (every letter style off),
       Superscript and Subscript (each turns the other off). */
    WP_ACT_STYLE_PLAIN,
    WP_ACT_STYLE_SUPER,
    WP_ACT_STYLE_SUB,
    WP_ACT_PARA_SPACING,     /* Format > Line Spacing...: single, 1.5, double, any multiple, at least N pt */
    WP_ACT_FORMAT_DELETESTYLE, /* Format > Delete Style...: Atari Works' Delete Format */
    WP_ACT_EDIT_INSERTDATE, /* Edit > Insert Date: today, typed at the caret (Atari Works' Shift^D) */
    WP_ACT_EDIT_INSERTTIME, /* Edit > Insert Time: the time, typed at the caret (Shift^T) */
    /* Several open documents (docs.h): File > Close -- this one, and the
       one before it comes back (Atari Works' ^W); File > Documents... --
       which one to work on. Shown after Open (wp_action_menu_order). */
    WP_ACT_FILE_CLOSE,
    WP_ACT_FILE_DOCUMENTS,
    WP_ACT_EDIT_SELECTPICTURE, /* the caret to the next picture, which selects it (picdrag.h); a key only */
    /* M40 T40.3 (drawshape.h): Edit > Draw... -- a line, a box, a rounded
       box or an oval, then drawn by dragging on the page; Edit > Draw
       Pattern... -- the selected shape's line and fill, or the next one's. */
    WP_ACT_EDIT_DRAW,
    WP_ACT_EDIT_DRAWPATTERN,
    WP_ACT_PAGE_MARGINLINES, /* Format > Headers...: either's text, or its font, style and place (Atari Works' Shift^H) */
    WP_ACT_COUNT
} wp_action_id;

typedef enum {
    WP_MENU_NONE = 0,
    WP_MENU_FILE,
    WP_MENU_EDIT,
    WP_MENU_FORMAT,
    WP_MENU_TOOLS,
    WP_MENU_HELP,
    WP_MENU_VIEW,    /* M19: Page View, Zoom, Grid -- placed after Edit by each shell */
    WP_MENU_STYLE    /* gap analysis step 4: Atari Works' Style menu -- the letters
                        (Plain Text, Bold ... Subscript, Font, Size, Type Macros),
                        placed after Format by each shell */
} wp_menu_group;

typedef wp_status (*wp_action_fn)(struct wp_app_ctx *ctx);
/* NULL means "always enabled" -- most actions. Reserved for a future
   backend wanting to grey out a menu item (e.g. Tools when no document
   is loaded); unused by any wp_action entry this pass, so every
   registered .is_enabled is currently NULL -- not wired into any real
   menu-greying logic yet either (Phase 9's Atari retrofit doesn't call
   it). Declared now so the table shape doesn't need to change later. */
typedef wp_bool (*wp_action_enabled_fn)(const struct wp_app_ctx *ctx);

typedef struct {
    wp_action_id id;
    wp_menu_group group;         /* which native menu this belongs under, or NONE
                                     (e.g. an action only ever reached via keyboard) */
    const char *label_utf8;      /* e.g. "Open" -- a backend adds its own
                                     padding/mnemonic/ellipsis conventions */
    const char *key_hint_utf8;   /* default DISPLAYED hint, e.g. "Ctrl+O" -- a
                                     backend MAY show a different string (DOS
                                     wants "F3", not "Ctrl+O", for example);
                                     only shortcut_ascii below is the universal,
                                     behavior-defining part */
    u8 shortcut_ascii;           /* 0 = none. Same byte space as the pre-M8.5
                                     wp_dispatch_key: printable ASCII or a
                                     Ctrl-letter control code (0x01-0x1A) */
    wp_action_fn handler;        /* NULL for a backend-supplied action (see below) */
    wp_action_enabled_fn is_enabled;
} wp_action;

/* The one canonical table, defined in actions.c, linked into every
   backend. Portable actions (Format toggles, Edit Copy, File Quit) have
   a real .handler here, implemented in actions.c. FILE_OPEN/FILE_SAVE
   and the four Tools actions have handler == NULL -- these need a
   native file picker (fsel_input on Atari today) or are, in the current
   codebase, deeply GEM/offload-specific multi-hundred-line functions
   (dialog loops, gateway round-trips) that were not re-architected as
   part of this pass; each backend supplies its own implementation
   directly (app_shell.c's existing do_file_open/do_spell_check/etc.),
   consulted by id via wp_action_find() at the call site rather than
   through this table's .handler field. See docs/atari-platform.md. */
extern const wp_action g_wp_actions[WP_ACT_COUNT];

const wp_action *wp_action_find(wp_action_id id);
const wp_action *wp_action_find_by_shortcut(u8 ascii);

/* The order menus list actions in: g_wp_actions[]' own order (it is
   indexed by id, so it cannot move), except that File > Open from Pi...
   sits under Open and File > Save to Pi under Save As..., beside the
   commands they extend. `i` runs 0 .. WP_ACT_COUNT-1; every id appears
   exactly once. A menu built by walking the table walks this instead,
   and so does anything that maps a menu position back to an action. */
const wp_action *wp_action_menu_order(u32 i);

/* T174 Dictate: the whole action, portable, in ONE place rather than
   four near-identical per-backend copies.

   It is not registered as a .handler in the table above (it stays
   handler == NULL, a backend-supplied action) for one reason: the
   offload link's endpoint string is genuinely per-target -- "serial:
   aux:9600" on Atari/Amiga, "serial:modem:9600" on Mac, "serial:0:9600"
   on DOS -- and each backend already owns that in its own lazy
   ensure_offload(). So a backend's invoke_backend_action does exactly
   two things for WP_ACT_TOOLS_DICTATE: bring the link up its own way,
   then call this. Everything after that -- the CAPS pre-check, the
   request, the round trip, both dialogs, the insert at the cursor -- is
   identical on every target and lives here.

   Requires an already-connected link: returns WP_ERR (after telling the
   user) if offload_available() is false, rather than trying to open one
   itself. */
wp_status wp_action_dictate(struct wp_app_ctx *ctx);

/* Maps a WP_ACT_HELP_* action to the help-document node it opens, e.g.
   WP_ACT_HELP_KEYS -> "Normal". Returns NULL (and leaves *len alone) for
   any action that is not a help entry.

   Shared rather than repeated per backend because all four open the same
   docs/help/retrowp.help through the same portable viewer, and a node
   name that exists in only three of the four copies fails as a silently
   empty help screen rather than as a build error. The node names are
   real @node identifiers in that file -- wp_help_doc_find_node falls
   back to node 0 on a miss, so a typo here degrades to "the index page"
   rather than to nothing; host/tests/test_menucheck.c pins them against
   the real parsed document so a rename cannot drift past unnoticed. */
const char *wp_action_help_node(wp_action_id id, u32 *len);

/* Asks the writer before their unsaved work is thrown away. WP_TRUE
   means "go ahead"; a clean document says so without any dialog. Every
   path that replaces or abandons the current document -- New, Open,
   Quit -- must gate on this. See the implementation for why Cancel is
   the default and why a failed dialog answers "no". */
wp_bool wp_action_confirm_discard(struct wp_app_ctx *ctx);

/* Tools > Translate... (M32 T32.2, translate_ui.c): the language, then
   the document on screen put into it on the Pi a paragraph at a time
   (translate.h) -- its file is left as it was, and the translation is
   a new document with no file -- with the progress on the status line
   and Esc to stop; then how it went, and the offer to save it as RTF,
   ODT, Word or PDF. Without a gateway that translates, says so. */
wp_status wp_action_translate(struct wp_app_ctx *ctx);

/* Takes over *fresh as the whole document: frees the old one and its
   undo journal, resets the active scheme, seeds the current input style
   from the new document's defaults and marks it saved. The one swap
   every load path on every backend uses -- New, Open, startup. Leaves
   the cursor where wp_keymap_init puts it (document start); a backend
   that wants it elsewhere moves it afterwards. Does not relayout. */
void wp_action_replace_document(struct wp_app_ctx *ctx, wp_document *fresh);

/* The input style (app_ctx.h): arm it at the caret -- what a Format
   choice made with nothing selected does, the shells' own Size +/- menu
   items included. */
void wp_action_arm_input_style(struct wp_app_ctx *ctx);

/* After the keymap has had a key: `before` is the caret as it was, and
   inserted_char the outcome's. Text typed where the input style is
   armed is restamped with it (flags, size and face over the run's own
   style, so its colour stays); a caret that moved disarms it and reads
   the input style back from the text before the caret, which is what
   the ruler bar's B/I/U then show. Every shell calls this after
   wp_keymap_feed_key. */
void wp_action_after_key(struct wp_app_ctx *ctx, wp_pos before, wp_bool inserted_char);

/* For every way out other than File > Quit: a scheme's own quit command
   and a window's close box. Asks the same unsaved-changes question and
   sets ctx->quit_requested only if it is safe to leave -- the backend's
   loop decides on that flag, never on having been asked. */
void wp_action_request_quit(struct wp_app_ctx *ctx);

/* For save-and-quit (vi :wq, WordStar ^KX), called after the backend's
   own Save: quits only if the document is no longer modified, so a
   cancelled or failed save leaves the writer where they were. */
void wp_action_request_quit_after_save(struct wp_app_ctx *ctx);

/* Writes buf[0..len) to native_path, replacing the file. On success,
   and only if marks_saved, the document is marked saved; an export the
   program cannot read back (PDF) passes WP_FALSE. Any failure is told
   to the writer, and the document stays modified. */
wp_status wp_action_write_file(struct wp_app_ctx *ctx, const char *native_path,
                                const u8 *buf, u32 len, wp_bool marks_saved);

/* The two halves of that, for a file that is not the document (the
   recovery file). Neither tells the writer anything.
   wp_action_safe_write: the new copy written whole beside `path` and
   renamed over it (M21 T21.2) -- WP_OK; WP_ERR with the old copy
   untouched; or WP_UNSUPPORTED when this filesystem cannot rename, with
   nothing changed. wp_action_write_whole: open, write, flush, close, in
   place -- the fallback, which loses the old copy if it fails. */
wp_status wp_action_safe_write(const char *path, const u8 *buf, u32 len);
wp_status wp_action_write_whole(const char *path, const u8 *buf, u32 len);

/* A one-line message with an OK button, through plat_dialog_choice --
   the one dialog primitive every backend implements. Keep it short:
   Amiga shows it as a requester title. */
void wp_action_tell(struct wp_app_ctx *ctx, const char *msg);

/* Line Spacing...'s typed value in wp_para_style's line_spacing encoding:
   a multiple of single for Lines (0.5 to 5; 1 is single, 0), or with
   at_least a height in points (1 to 144) as -twips. 0 when out of range,
   so 0 is also "1 line": a caller tells the two apart itself. */
i32 wp_action_typed_spacing(const char *t, wp_bool at_least);

/* The pieces of the Font and Size dialogs others use (prefs.c): a face
   chosen, `cur` offered (NULL the default), *out 0 for the default; a
   size as text (8 bytes) and typed text as a size in twips, 0 for none;
   and the style typing takes, read again from the text at the caret. */
wp_status wp_action_choose_font(struct wp_app_ctx *ctx, const wp_font_desc *cur, wp_font *out, wp_bool *out_cancelled);
void wp_action_size_text(i32 twips, char *text);
i32 wp_action_typed_size(const char *t);
void wp_action_sync_input_style(struct wp_app_ctx *ctx);

/* Insert Date's and Insert Time's text for `t` (platform.h's
   plat_datetime), NUL-terminated in out (cap at least 24): "24 December
   2026" and "14:05". Returns the length. */
u32 wp_action_date_text(const void *t, u8 style, char *out, u32 cap);   /* a wp_date_style (prefs.h) */
u32 wp_action_time_text(const void *t, char *out, u32 cap);

/* Where a bitmap read on the machine goes, and what it must fit: the
   backend's picture cache (imgcache.h), the colours a picture may use
   (2..16), its largest size, and the backend's own pixels-to-twips pair
   for its display size -- the same as its Insert Image asks the gateway
   for. */
typedef struct {
    const wp_image_sink *sink;
    u32 colors;
    i32 max_w, max_h;
    i32 (*px_to_twips_x)(i32);
    i32 (*px_to_twips_y)(i32);
} wp_picture_target;

/* Insert Image's first look at the file it was given, inserted at the
   caret as one undo step, made to fit the column and the page:
   - a drawing -- a GEM or Windows metafile (drawfile.h) -- read here,
     vector, at the size the file gives (three inches across where it
     gives none);
   - an SVG, sent to the gateway (OFFLOAD_DRAWING) and back as a drawing;
   - a bitmap (bitmapfile.h: GEM .IMG, IFF ILBM, MacPaint, PCX, BMP),
     read here and fitted to `bitmaps` (NULL: left for the gateway).
   WP_TRUE once it has been dealt with: inserted, or a message has said
   why not. WP_FALSE for any other file, which the shell sends on to the
   gateway as a picture, as before. */
wp_bool wp_action_insert_picture_file(struct wp_app_ctx *ctx, const char *path,
                                      const wp_picture_target *bitmaps);

/* ---- Files ------------------------------------------------------------
   The whole of File > Open / Save / Save As except the picker, which is
   the one genuinely native part. Every backend used to carry its own copy
   of the read-sniff-import and export-write sequences, and they drifted:
   three of the four could not open RTF (it came up as raw markup) and
   wrote plain text whatever the name said, and none remembered the file
   it was editing, so every Save was a Save As. Here the format follows
   the name and the content the same way everywhere -- WordStar by sniff,
   .RTF, .MD, .ODT and .PDF by extension, plain text otherwise -- and the
   path is kept in ctx->doc_path. ODT and PDF go through the offload
   gateway (RTF both ways on the wire, see docs/formats/offload-protocol.md),
   which the backend brings up through ctx->ensure_offload; without a
   link the writer is told and nothing changes. The ST had this to itself
   until 2026-10-28; the protocol being what the serial link was chosen
   for, every target gets it now. */

/* The backend's native file picker. Fills path_out (cap bytes, NUL-
   terminated) with a full native path and returns WP_TRUE, or WP_FALSE
   when the writer cancelled. `save` picks the Save flavour. */
typedef wp_bool (*wp_pick_path_fn)(struct wp_app_ctx *ctx, wp_bool save,
                                   char *path_out, u32 cap);

/* Reads native_path into a fresh document and makes it THE document
   (wp_action_replace_document), then remembers the path. RTF pictures
   (from a .RTF, or from the RTF a .ODT comes back as) go through `sink`
   when one is given (format_rtf_import_images) and are dropped
   otherwise. Every failure is told to the writer and leaves the document
   and the remembered path as they were. Does not ask about unsaved work:
   the caller does, before its picker. */
wp_status wp_action_load_file(struct wp_app_ctx *ctx, const char *native_path,
                              wp_image_sink *sink);

/* Exports by the name's extension (.rtf is RTF, .md Markdown, .odt and
   .pdf through the gateway, anything else plain text), writes through
   wp_action_write_file (so the document is marked saved only once the
   bytes are on disk) and remembers the path -- except for PDF, which
   the program cannot read back: that is an export, the document stays
   modified and keeps its name. RTF pictures come from `img_src` when
   given, else they are left out. */
wp_status wp_action_save_file(struct wp_app_ctx *ctx, const char *native_path,
                              wp_image_source *img_src);

/* File > Open, whole: the unsaved-changes question, then a name from a
   pending ex command (":e name") or the picker, then wp_action_load_file.
   WP_OK when nothing was done (declined, cancelled). */
wp_status wp_action_file_open(struct wp_app_ctx *ctx, wp_pick_path_fn pick,
                              wp_image_sink *sink);

/* Where a Save goes: a pending ex-command name (":w name") first; else,
   unless save_as, the remembered name; else the picker. WP_FALSE means
   there is nothing to do -- no document, or the writer cancelled. Split
   out from wp_action_file_save for a backend that wants a look at the
   name before the shared exporter sees it. */
wp_bool wp_action_save_path(struct wp_app_ctx *ctx, wp_bool save_as, wp_pick_path_fn pick,
                            char *path_out, u32 cap);

/* File > Print, whole. The gateway's printer when the link is up and
   its gateway prints (OFFLOAD_PRINT: the document as RTF, printed there
   from its PDF); else the machine's own, ctx->printer_path, as
   format_prn lays it out; when both are there the writer is asked which.
   With neither, the writer is told. WP_OK when nothing was done
   (declined, nothing to print). */
wp_status wp_action_file_print(struct wp_app_ctx *ctx);

/* File > Save (save_as false) or Save As (true), whole. */
wp_status wp_action_file_save(struct wp_app_ctx *ctx, wp_bool save_as, wp_pick_path_fn pick,
                              wp_image_source *img_src);

/* One of up to nine choices in a dialog; WP_FALSE when cancelled. */
wp_bool wp_action_choose(struct wp_app_ctx *ctx, const char *title, const char *const *labels,
                         u32 count, u32 dflt, u32 *out);

/* A picture paragraph by hand (M40 T40.2; picdrag.h), each one undo
   step. _place puts its corner at (x, y) twips from the paper's, kept on
   the paper, with everything else in its frame; _size shows it w by h
   twips, h 0 for in proportion. WP_TRUE when the document changed. */
wp_bool wp_action_picture_place(struct wp_app_ctx *ctx, u32 section, u32 paragraph, i32 x, i32 y);
/* The same onto another page of the page view: the picture goes to where
   that page's text is. A picture with more in its frame stays, and the
   user is told. */
wp_bool wp_action_picture_to_page(struct wp_app_ctx *ctx, u32 section, u32 paragraph, u32 page, i32 x, i32 y);
wp_bool wp_action_picture_size(struct wp_app_ctx *ctx, u32 section, u32 paragraph, i32 w, i32 h);

/* Sets or clears a left tab stop at x_twips (from the column's left
   edge, snapped to the nearest eighth of an inch) on every paragraph the
   selection touches, else the caret's: a stop already within an eighth
   of an inch of it is removed, otherwise one is added. What a click on
   the ruler's scale does. WP_RANGE when the paragraph already has
   WP_MAX_TABS stops. */
wp_status wp_action_toggle_tab(struct wp_app_ctx *ctx, i32 x_twips);

/* The ruler's indent markers, dragged: left indent, the first line's
   ABSOLUTE start and right indent, in twips from the column's edges
   (negatives are 0). Every selected paragraph takes all three, else the
   caret's -- as dragging them over a selection does in every word
   processor since Word 1.0. */
/* Index Entry's work without its form (M30 T30.7): the selection
   marked with entry `main_text` (and `sub_text`, "" for none). */
wp_status wp_action_index_mark(struct wp_app_ctx *ctx, const char *main_text, const char *sub_text);
wp_status wp_action_set_indents(struct wp_app_ctx *ctx, i32 left, i32 first_abs, i32 right);

/* A tab stop dragged from `from` to `to` (both snapped by the caller),
   keeping its kind; `to` <= 0 removes it -- dragged off the ruler. */
wp_status wp_action_move_tab(struct wp_app_ctx *ctx, i32 from, i32 to);

/* For a backend that loaded or saved the document by a route of its own. */
void wp_action_remember_path(struct wp_app_ctx *ctx, const char *native_path);

/* The remembered path's last component -- what a title bar shows -- or
   "" when the document has no file. */
const char *wp_action_document_name(const struct wp_app_ctx *ctx);

/* What a title bar or status line shows for the document (M21 T21.1):
   the name, with a '*' before it while there are unsaved changes --
   "NOTES.TXT", "*NOTES.TXT", "*Untitled" for changed work with no file
   yet, "" for an untouched document with no file. Written into `out`
   (always terminated; truncated to cap - 1). Every port builds its title
   from this, so the marker means the same everywhere; a shell redraws
   when the string changes, which covers the modified flag flipping. */
void wp_action_title_name(const struct wp_app_ctx *ctx, char *out, u32 cap);

/* Case-insensitive "ends with", for extensions: wp_path_ends_with_ci(p,
   ".RTF") matches "notes.rtf" and "NOTES.RTF" alike. */
wp_bool wp_path_ends_with_ci(const char *path, const char *suffix);

/* Whether the path's last component (after the last ':', '/' or '\\')
   has a '.' extension. A Mac's file names usually have none, and then
   the format goes by content on Open and by the document on Save. */
wp_bool wp_path_has_extension(const char *path);

#endif /* WP_ACTIONS_H */
