/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_KEYMAP_H
#define WP_KEYMAP_H

#include "types.h"
#include "docmodel.h"
#include "keyevent.h"
#include "vimode.h"
#include "wordstar.h"
#include "emacs.h"
#include "wordperfect.h"
#include "msword.h"
#include "statusline.h"

/* M10: switchable keybinding layouts (WordStar/WordPerfect/Emacs/MS Word
   alongside vi-mode), selected once at startup from config.h/config.c and
   fixed for the process lifetime -- no live switching. See docs/keymaps.md.

   Build discipline: this file (and keymap.c) may call platform.h
   functions and any engine header, but must NEVER #include a native
   header -- same platform/common/ rule as actions.h/help_doc.h.

   struct wp_app_ctx is only forward-declared here: every function below
   takes just a pointer to it, which needs no full definition in a
   signature. app_ctx.h is the one that #includes this file (not the
   reverse) since IT needs wp_keymap_state's full definition to embed one
   by value -- the reverse direction would be circular. */
struct wp_app_ctx;

typedef enum {
    WP_KEYMAP_VI = 0,
    WP_KEYMAP_WORDSTAR,
    WP_KEYMAP_EMACS,
    WP_KEYMAP_WORDPERFECT,
    WP_KEYMAP_MSWORD,
    WP_KEYMAP_ATARIWORKS,   /* the msword arm, with Atari Works' keys (docs/keymaps-native.md) */
    WP_KEYMAP_FINALWRITER,  /* the msword arm, with Final Writer's keys */
    WP_KEYMAP_COUNT
    /* All five M10 schemes now exist -- see docs/keymaps.md for the
       full account of each. */
} wp_keymap_id;

/* Does this scheme bind plain F1 itself?

   Only WordPerfect does (F1 is its Undelete), and that collided with the
   application's own "F1 opens Help" convention -- every backend was
   intercepting F1 before the scheme ever saw it, which made
   wordperfect.c's Undelete case unreachable code on all four targets.

   Rather than pick one binding and break the other, a backend asks: if
   the scheme claims F1, hand it over; if not, F1 means Help. The ST and
   Amiga are unaffected either way, since both have a real HELP key
   (WP_KEY_HELP) that no scheme competes for. */
wp_bool wp_keymap_claims_f1(wp_keymap_id id);

/* Which function key opens Help where a machine has no Help key (DOS,
   Unix): 1 for F1, 3 for F3 under WordPerfect (whose F3 is Help), 0
   under a scheme that binds all ten (Atari Works' type macros): Help is
   then the menu's alone. */
u8 wp_keymap_help_fkey(wp_keymap_id id);

/* Does this scheme bind plain F10 itself? WordPerfect does (Save). On
   DOS, F10 otherwise lights the menu bar (T21.5), as it does in MS-DOS
   Edit and Works; under WordPerfect the bar is Alt's alone. */
wp_bool wp_keymap_claims_f10(wp_keymap_id id);

/* The menu letter (Right-Amiga, Command) a scheme gives an action.
   Returns WP_TRUE when the scheme has menu keys of its own (Final
   Writer), and *letter is then that letter, or 0 for none; WP_FALSE
   means the scheme has no say and the shell keeps the action's own
   shortcut_ascii. */
wp_bool wp_keymap_menu_letter(wp_keymap_id id, u8 action_id, u8 *letter);

/* Does this scheme keep Shift+Up/Down as cursor keys that select? Final
   Writer has no Page Up/Down; elsewhere the Amiga makes Shift+Up/Down
   them. */
wp_bool wp_keymap_shift_arrows_select(wp_keymap_id id);

typedef union {
    wp_vimode_state vi;
    wp_wordstar_state ws;
    wp_emacs_state em;
    wp_wordperfect_state wp5;
    wp_msword_state mw;
    /* Every
       arm must keep its OWN cursor/doc/journal fields (mirroring
       wp_vimode_state's shape exactly, not hoisted out to wp_app_ctx),
       so each stays independently host-testable with no wp_app_ctx in
       the picture at all -- the same way test_vimode.c already
       constructs a bare wp_vimode_state today. Any variable-size per-arm
       data must be mem_alloc'd (pointer + len/cap, NULL when empty --
       wp_vimode_state.register_bytes's existing pattern), never an
       embedded fixed array, so this union's size stays dominated by
       whichever single arm is largest rather than growing with the sum
       of all arms -- enforced by test_keymap.c's sizeof(wp_app_ctx)
       ceiling test. */
} wp_keymap_state;

typedef enum {
    WP_KEYMAP_RESULT_NONE = 0,  /* consumed internally (motion/edit/pending-prefix),
                                    or genuinely unrecognized -- caller just redraws */
    WP_KEYMAP_RESULT_ACTION,    /* action_id is a platform/common/actions.h wp_action_id --
                                    dispatch it exactly like a menu click (handler-or-backend;
                                    see each backend's own invoke_action helper) */
    WP_KEYMAP_RESULT_QUIT,
    WP_KEYMAP_RESULT_SAVE_QUIT,
    WP_KEYMAP_RESULT_BEEP       /* cosmetic: invalid/incomplete command */
} wp_keymap_result_kind;

typedef struct {
    u8      kind;           /* wp_keymap_result_kind */
    u8      action_id;      /* a platform/common/actions.h wp_action_id; valid only
                                when kind == WP_KEYMAP_RESULT_ACTION. Kept as a plain
                                u8 here rather than actions.h's own enum type, since
                                this header must not depend on actions.h -- the
                                caller (a backend's own app_shell.c) already includes
                                actions.h and casts this back to wp_action_id. */
    wp_bool inserted_char;  /* WP_TRUE iff this call inserted a printable char at the
                                cursor -- lets the caller keep stamping style_flags onto
                                the new run generically (see apply_current_style_to_run_at's
                                own callers), replacing a per-scheme mode-aware check. */
    /* T172: the filename from an ex command that carried one (":w name",
       ":e name", ":wq name"), NOT NUL-terminated -- path_len is 0 when no
       name was given, which means "do what you have always done", i.e.
       raise this backend's own native file picker.

       Carried by value here rather than as a pointer into vi state
       precisely because that state is transient: cmdline_buf is cleared
       on leaving COMMAND mode, so a pointer would dangle by the time a
       backend got round to using it. It is also NOT put on wp_app_ctx,
       which has a hard sizeof ceiling asserted by test_keymap.c.

       Only ever set for the vi arm; every other keymap scheme leaves it
       0, since none of them has an ex command line. */
    u8      path[WP_VIMODE_ACTION_ARG_MAX];
    u8      path_len;
} wp_keymap_outcome;

/* doc/journal are borrowed, same convention wp_vimode_init already uses.
   keymap_id selects which union arm gets initialized and is recorded in
   ctx->keymap_id -- every other arm is left uninitialized (never read,
   since ctx->keymap_id is fixed for the process lifetime once set here,
   until a caller re-inits onto a replacement document, which passes the
   same id back in). */
void wp_keymap_init(struct wp_app_ctx *ctx, wp_keymap_id keymap_id,
                     wp_document *doc, wp_undo_journal *journal);

/* Frees the active arm's own owned memory (e.g. vi-mode's yank register).
   Does not touch doc/journal (borrowed). Call before re-initializing onto
   a replacement document (see each backend's own replace-document path)
   or at shutdown -- mirrors wp_vimode_free's own contract exactly. */
void wp_keymap_free(struct wp_app_ctx *ctx);

/* The text a scheme keeps for its own paste -- vi's yank, Emacs' kill,
   WordPerfect's block. It belongs to the writer, not to a document: taken
   out of an arm (left empty there) and given to another's, it outlives
   New and Open and goes from one open document to the next (docs.h).
   Schemes that use the clipboard have none: bytes is NULL. */
typedef struct {
    u8     *bytes;
    u32     len, cap;
    wp_bool linewise;
} wp_keymap_register;

void wp_keymap_take_register(wp_keymap_id id, wp_keymap_state *km, wp_keymap_register *out);
void wp_keymap_give_register(wp_keymap_id id, wp_keymap_state *km, const wp_keymap_register *reg);

/* The kana reading being typed, if any, is dropped: the caret is about
   to be somewhere else. */
void wp_keymap_drop_reading(struct wp_app_ctx *ctx);

/* The active arm started afresh on ctx->doc and ctx->journal -- caret at
   the top, no marks, nothing pending -- its register kept. */
void wp_keymap_renew(struct wp_app_ctx *ctx);

/* The entire input surface, generalizing wp_vimode_feed_key to whichever
   scheme is active. raw_shortcut_byte is the backend's own already-
   computed "plain ASCII byte for this keystroke, independent of any
   scheme's own translation" (Atari: (u8)(key & 0xFF) off evnt_multi's
   raw scan+ascii short; Amiga: g_last_raw_ascii off MapRawKey) -- needed
   ONLY by the WP_KEYMAP_VI arm, to preserve its existing "vi-mode didn't
   claim this key, fall back to wp_action_find_by_shortcut" behavior
   exactly (docs/vimode.md's own documented, deliberate scope: vi-mode
   requires an unmodified key for every plain-letter command specifically
   so Ctrl+<letter> app shortcuts stay reachable). Every other scheme
   ignores this parameter -- each is fully responsible for producing
   every wp_action_id it wants to expose itself, since WordStar/Emacs/
   WordPerfect/MS Word all define real historical meanings for much of
   that same Ctrl-key space themselves (see docs/keymaps.md). */
wp_keymap_outcome wp_keymap_feed_key(struct wp_app_ctx *ctx, wp_key_event ev,
                                      u8 raw_shortcut_byte);

/* Returns a pointer into the active arm's own cursor field -- a pointer,
   not a by-value wp_pos, because existing call sites both read AND
   write through it (whole-position replacement on document reload,
   individual .section/.paragraph/.run/.offset field writes during
   editing). */
wp_pos *wp_keymap_cursor(struct wp_app_ctx *ctx);

/* The active scheme's current selection, if it has one right now.
 *
 * Every scheme keeps a region in its own shape and under its own name --
 * vi's Visual mode pair, Emacs's mark and point, WordStar's ^KB/^KK
 * marker PAIR (the one that is genuinely not an anchor+extend), Word-
 * Perfect's Block mode, Word's Shift+motion anchor -- and each is right
 * for the editor it imitates.  This is the one place that knows all five,
 * so an action like Bold can ask "is there a selection?" without knowing
 * which editor the user chose, in the same spirit as wp_keymap_cursor.
 *
 * WP_FALSE when there is no selection, or when it is empty (anchor ==
 * caret): "no text selected" and "a selection of nothing" want the same
 * answer from every caller. The pair comes back in the scheme's own
 * order, which may be backwards; wp_edit_style_range and every other
 * range taker normalize for themselves. */
wp_bool wp_keymap_selection(const struct wp_app_ctx *ctx, wp_selection *out);

/* Ends the active scheme's selection, in that scheme's own terms: vi
   leaves Visual mode for Normal, WordStar forgets both block markers,
   Emacs deactivates the mark, WordPerfect leaves Block, Word stops
   extending. For after an action has consumed the selection -- Cut,
   or a Paste that replaced it -- the same way `d` in Visual mode goes
   back to Normal. A no-op without a selection. */
void wp_keymap_clear_selection(struct wp_app_ctx *ctx);

/* Makes anchor..caret the active scheme's selection, in its own terms
   (vi enters Visual mode, WordStar sets both block markers, Emacs sets
   the mark, WordPerfect enters Block, Word starts extending) and moves
   its cursor to caret. For the mouse: a Shift+click selects from where
   the caret was to where it landed, whatever the scheme. */
void wp_keymap_set_selection(struct wp_app_ctx *ctx, wp_pos anchor, wp_pos caret);

/* A mouse click at `pos` (from wp_viewport_hit_test): moves the caret
   there and drops any selection -- or, with `extend` (Shift held),
   selects from the selection's anchor if there is one, else from where
   the caret was, up to `pos`. Also releases a scroll by hand, since the
   writer is working at the caret again. One call for every backend's
   mouse handler, so a click means the same thing under every scheme. */
void wp_keymap_click(struct wp_app_ctx *ctx, wp_pos pos, wp_bool extend);

/* T172: parks the filename from an ex command (":w name" / ":e name")
   for the backend's own do_file_open/do_file_save to collect, since
   every backend's invoke_action(action_id) dispatcher carries no
   payload. Call set_ immediately before dispatching the outcome's
   action; take_ returns WP_FALSE when no name is pending, which means
   "raise the native picker exactly as before".

   Single-slot and consume-once: take_ always clears, so a name can never
   leak into a later unrelated File > Open. take_ also returns WP_FALSE
   (having still cleared) if the path would not fit out_cap -- refusing
   beats handing back a truncated path that names the wrong file. */
void    wp_keymap_set_pending_path(const u8 *path, u32 len);
wp_bool wp_keymap_take_pending_path(char *out, u32 out_cap);

/* Writes a NUL-terminated mode/status string into buf (truncated to fit
   buf_cap), then fills the rest of *out the same way every existing
   status-line caller already does (pending_count/pending_cmd left at
   0/NULL -- see platform/atari/app_shell.c's paint_status_line, whose
   own comment explains why: no per-mode accessor exists yet that
   wouldn't be more confusing shown alone). Pure data, no drawing --
   mirrors wp_vimode_get_status_text's own contract. */
void wp_keymap_get_status_view(const struct wp_app_ctx *ctx, char *buf, u32 buf_cap,
                                wp_vi_status_view *out);

/* The script keyboard's chords, as MS-DOS's Greek and Russian keyboards
   (KEYB GK, KEYB RU) have them: Alt+Right Shift switches to the chosen
   layout (kbdlayout.h), Alt+Left Shift back to Latin. They are modifier keys alone, which no key event carries,
   so a shell that can read its shift state (DOS, the ST, the Amiga)
   hands it here as it changes -- WP_CHORD_* bits -- and *last keeps the
   previous state between calls. Answers what to switch to, once, on
   the chord's arrival: WP_CHORD_TO_SCRIPT, WP_CHORD_TO_LATIN, or 0. */
#define WP_CHORD_ALT    1u
#define WP_CHORD_LSHIFT 2u
#define WP_CHORD_RSHIFT 4u
#define WP_CHORD_TO_SCRIPT 1
#define WP_CHORD_TO_LATIN 2
int wp_keymap_kbd_chord(u8 *last, u8 now);

#endif /* WP_KEYMAP_H */
