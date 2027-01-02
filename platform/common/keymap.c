/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "keymap.h"
#include "typemacro.h"
#include "table.h"
#include "mergeview.h"
#include "app_ctx.h"
#include "actions.h"
#include "pageview.h"

/* M10: this file's per-arm switches grow by one case each, one
   milestone phase at a time (docs/keymaps.md), the same incremental
   shape wp_keymap_state/wp_keymap_id already commit to in keymap.h. */

void wp_keymap_init(wp_app_ctx *ctx, wp_keymap_id keymap_id,
                     wp_document *doc, wp_undo_journal *journal)
{
    ctx->keymap_id = (u8)keymap_id;

    switch (keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        wp_wordstar_init(&ctx->km.ws, doc, journal);
        break;
    case WP_KEYMAP_EMACS:
        wp_emacs_init(&ctx->km.em, doc, journal);
        break;
    case WP_KEYMAP_WORDPERFECT:
        wp_wordperfect_init(&ctx->km.wp5, doc, journal);
        break;
    case WP_KEYMAP_MSWORD:
        wp_msword_init(&ctx->km.mw, doc, journal);
        break;
    case WP_KEYMAP_ATARIWORKS:
        wp_msword_init_layout(&ctx->km.mw, doc, journal, &wp_ml_layout_atariworks);
        break;
    case WP_KEYMAP_FINALWRITER:
        wp_msword_init_layout(&ctx->km.mw, doc, journal, &wp_ml_layout_finalwriter);
        break;
    case WP_KEYMAP_VI:
    default: /* an unrecognized id (should not happen -- wp_config_load
                already clamps to a real value) falls back to vi-mode
                rather than leaving the union uninitialized */
        ctx->keymap_id = (u8)WP_KEYMAP_VI;
        wp_vimode_init(&ctx->km.vi, doc, journal);
        break;
    }
}

void wp_keymap_take_register(wp_keymap_id id, wp_keymap_state *km, wp_keymap_register *out)
{
    memset(out, 0, sizeof(*out));
    switch (id) {
    case WP_KEYMAP_VI:
        out->bytes = km->vi.register_bytes;
        out->len = km->vi.register_len;
        out->cap = km->vi.register_cap;
        out->linewise = km->vi.register_linewise;
        break;
    case WP_KEYMAP_EMACS:
        out->bytes = km->em.kill_bytes;
        out->len = km->em.kill_len;
        out->cap = km->em.kill_cap;
        break;
    case WP_KEYMAP_WORDPERFECT:
        out->bytes = km->wp5.block_bytes;
        out->len = km->wp5.block_len;
        out->cap = km->wp5.block_cap;
        break;
    default:
        return;
    }
    {
        wp_keymap_register none;
        memset(&none, 0, sizeof(none));
        wp_keymap_give_register(id, km, &none);
    }
}

void wp_keymap_give_register(wp_keymap_id id, wp_keymap_state *km, const wp_keymap_register *reg)
{
    switch (id) {
    case WP_KEYMAP_VI:
        km->vi.register_bytes = reg->bytes;
        km->vi.register_len = reg->len;
        km->vi.register_cap = reg->cap;
        km->vi.register_linewise = reg->linewise;
        break;
    case WP_KEYMAP_EMACS:
        km->em.kill_bytes = reg->bytes;
        km->em.kill_len = reg->len;
        km->em.kill_cap = reg->cap;
        break;
    case WP_KEYMAP_WORDPERFECT:
        km->wp5.block_bytes = reg->bytes;
        km->wp5.block_len = reg->len;
        km->wp5.block_cap = reg->cap;
        break;
    default:
        break;
    }
}

void wp_keymap_drop_reading(wp_app_ctx *ctx)
{
    if (ctx->ime != NULL) mem_free(ctx->ime);
    ctx->ime = NULL;
}

void wp_keymap_renew(wp_app_ctx *ctx)
{
    wp_keymap_register reg;

    wp_keymap_take_register((wp_keymap_id)ctx->keymap_id, &ctx->km, &reg);
    wp_keymap_free(ctx);
    wp_keymap_init(ctx, (wp_keymap_id)ctx->keymap_id, ctx->doc, ctx->journal);
    wp_keymap_give_register((wp_keymap_id)ctx->keymap_id, &ctx->km, &reg);
}

void wp_keymap_free(wp_app_ctx *ctx)
{
    wp_keymap_drop_reading(ctx);
    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        /* Owns no heap memory (no register/kill-ring) -- see
           wordstar.h's own comment on why no wp_wordstar_free exists. */
        break;
    case WP_KEYMAP_EMACS:
        wp_emacs_free(&ctx->km.em);
        break;
    case WP_KEYMAP_WORDPERFECT:
        wp_wordperfect_free(&ctx->km.wp5);
        break;
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        /* Owns no heap memory -- see msword.h's own comment on why no
           wp_msword_free exists. */
        break;
    case WP_KEYMAP_VI:
    default:
        wp_vimode_free(&ctx->km.vi);
        break;
    }
}

/* Exactly reproduces wp_dispatch_key's pre-M10 vi-mode dispatch (the
   ':w'/':q'/':wq'/beep action switch, then -- ONLY when vi-mode isn't in
   Command-line mode -- the wp_action_find_by_shortcut fallback), just
   moved here so every backend calls one function instead of duplicating
   this same two-step logic. Behavior is intentionally unchanged: this is
   Phase 0's regression-safety proof (see docs/keymaps.md and the M10
   plan). */
static wp_keymap_outcome feed_key_vi(wp_app_ctx *ctx, wp_key_event ev, u8 raw_shortcut_byte)
{
    wp_vimode_mode mode_before;
    wp_vimode_action action;
    const wp_action *act;
    wp_keymap_outcome outcome;

    outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
    outcome.action_id = 0;
    outcome.path_len = 0;
    outcome.inserted_char = WP_FALSE;

    mode_before = wp_vimode_get_mode(&ctx->km.vi);
    action = wp_vimode_feed_key(&ctx->km.vi, ev);

    /* Matches wp_dispatch_key's own exact condition for "this keystroke
       really was an Insert-mode character insertion" (mirrors
       feed_insert's own condition in vimode.c) -- see wp_keymap_outcome's
       own comment on inserted_char. */
    if (mode_before == WP_VIMODE_INSERT &&
        ev.special == (u16)WP_KEY_NONE && ev.mods == 0 && ev.codepoint >= 0x20) {
        outcome.inserted_char = WP_TRUE;
    }

    /* T172: carry an ex command's filename argument straight through.
       Copied unconditionally before the switch so every file-touching
       outcome below gets it without repeating this; actions that cannot
       take a name (QUIT, BEEP) simply never have a nonzero arg_len,
       because vimode.c rejects ":q foo" outright rather than dropping
       the tail. */
    if (action.arg_len > 0 && action.arg_len <= (u32)WP_VIMODE_ACTION_ARG_MAX) {
        u32 i;
        for (i = 0; i < action.arg_len; i++) outcome.path[i] = action.arg[i];
        outcome.path_len = (u8)action.arg_len;
    }

    switch ((wp_vimode_action_kind)action.kind) {
    case WP_VIACTION_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_QUIT;
        return outcome; /* the only two cases wp_dispatch_key's own pre-M10
                            switch ever returned early for */
    case WP_VIACTION_SAVE_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_SAVE_QUIT;
        return outcome;
    case WP_VIACTION_SETTINGS:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_SETTINGS;
        return outcome;
    case WP_VIACTION_OPEN:
        /* Same shape as SAVE below, including the deliberate `break`
           rather than a return. Bare ":e" arrives here with path_len 0,
           which every backend already knows how to handle -- it is
           exactly what a File > Open menu pick looks like. */
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_OPEN;
        break;
    case WP_VIACTION_SAVE:
        /* Original code called do_file_save() directly here, THEN still
           fell through to the shortcut-fallback check below (a plain
           `break`, not a return) -- preserved exactly: set the action
           outcome but keep going, so a coincidental shortcut match on
           this same keystroke can still overwrite it below, exactly as
           before (in practice this never fires, since the ex-command's
           own completing Enter keystroke's raw byte never matches any
           registered shortcut_ascii -- see platform/common/actions.c's
           g_wp_actions[] table -- but this keeps the control flow
           provably identical rather than relying on that observation). */
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_SAVE;
        break;
    case WP_VIACTION_BEEP:
        outcome.kind = (u8)WP_KEYMAP_RESULT_BEEP;
        break;
    default:
        break;
    }

    if (wp_vimode_get_mode(&ctx->km.vi) != WP_VIMODE_COMMAND) {
        act = wp_action_find_by_shortcut(raw_shortcut_byte);
        if (act != NULL) {
            outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
            outcome.action_id = (u8)act->id;
        }
    }

    return outcome;
}

/* WordStar has no free pass into wp_action_find_by_shortcut the way
   vi-mode does (see wp_keymap_feed_key's own header comment in
   keymap.h) -- raw_shortcut_byte is unused here, deliberately, not an
   oversight. Every WP_ACT_* this scheme wants to expose is produced
   directly by its own wp_wordstar_action_kind result below. */
static wp_keymap_outcome feed_key_ws(wp_app_ctx *ctx, wp_key_event ev)
{
    wp_wordstar_action_kind action;
    wp_keymap_outcome outcome;
    wp_bool will_insert;

    /* Matches wp_wordstar_feed_key's own exact condition for "this
       keystroke will insert a plain character" -- computed BEFORE the
       call (unlike vi-mode, WordStar has no separate mode to inspect
       afterward; see wp_keymap_outcome's own comment on inserted_char).
       M11: a keystroke typed into the Find/Replace prompt (prompt_stage
       != NONE) edits that prompt's own text buffer, never the document --
       must not be reported as a document character insertion. */
    will_insert = (wp_bool)(ctx->km.ws.prompt_stage == (u8)WP_WS_PROMPT_NONE &&
                             ctx->km.ws.pending_prefix == 0 &&
                             ev.special == (u16)WP_KEY_NONE &&
                             ev.mods == 0 && ev.codepoint >= 0x20);

    action = wp_wordstar_feed_key(&ctx->km.ws, ev);

    outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
    outcome.action_id = 0;
    outcome.path_len = 0;
    outcome.inserted_char = will_insert;

    switch (action) {
    case WP_WSACTION_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_QUIT;
        break;
    case WP_WSACTION_SAVE_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_SAVE_QUIT;
        break;
    case WP_WSACTION_SAVE:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_SAVE;
        break;
    case WP_WSACTION_FORMAT_BOLD:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_BOLD;
        break;
    case WP_WSACTION_FORMAT_ITALIC:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_ITALIC;
        break;
    case WP_WSACTION_FORMAT_UNDERLINE:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_UNDERLINE;
        break;
    case WP_WSACTION_PRINT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_PRINT;
        break;
    case WP_WSACTION_BEEP:
        outcome.kind = (u8)WP_KEYMAP_RESULT_BEEP;
        break;
    case WP_WSACTION_NONE:
    default:
        break;
    }

    return outcome;
}

/* Same "no free pass" reasoning as WordStar's own feed_key_ws (see its
   comment) -- raw_shortcut_byte is unused here too, deliberately: this
   scheme is fully responsible for every wp_action_id it wants to
   expose (C-x C-s/C-f/C-c, C-c b/i/u), and real Emacs itself defines
   meanings for much of the Ctrl-key space this app's own shortcut
   table also uses (C-b/C-p/C-n/C-a/C-e/... are all real Emacs motion
   commands, not free for an app shortcut to claim). */
static wp_keymap_outcome feed_key_em(wp_app_ctx *ctx, wp_key_event ev)
{
    wp_emacs_action_kind action;
    wp_keymap_outcome outcome;
    wp_bool will_insert;

    /* Matches wp_emacs_feed_key's own exact condition for "this
       keystroke will insert a plain character" -- computed BEFORE the
       call, same reasoning feed_key_ws's own comment gives. M11: a
       keystroke typed while isearch_mode is active or a query-replace
       prompt_stage is set edits that prompt's own buffer, never the
       document -- same fix WordStar/WordPerfect's own prompts needed. */
    will_insert = (wp_bool)(ctx->km.em.pending_prefix == 0 && !ctx->km.em.pending_meta &&
                             ctx->km.em.isearch_mode == 0 &&
                             ctx->km.em.prompt_stage == (u8)WP_EMACS_PROMPT_NONE &&
                             ev.special == (u16)WP_KEY_NONE &&
                             ev.mods == 0 && ev.codepoint >= 0x20);

    action = wp_emacs_feed_key(&ctx->km.em, ev);

    outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
    outcome.action_id = 0;
    outcome.path_len = 0;
    outcome.inserted_char = will_insert;

    switch (action) {
    case WP_EMACSACTION_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_QUIT;
        break;
    case WP_EMACSACTION_SAVE:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_SAVE;
        break;
    case WP_EMACSACTION_OPEN:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_OPEN;
        break;
    case WP_EMACSACTION_FORMAT_BOLD:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_BOLD;
        break;
    case WP_EMACSACTION_FORMAT_ITALIC:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_ITALIC;
        break;
    case WP_EMACSACTION_FORMAT_UNDERLINE:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_UNDERLINE;
        break;
    case WP_EMACSACTION_BEEP:
        outcome.kind = (u8)WP_KEYMAP_RESULT_BEEP;
        break;
    case WP_EMACSACTION_NONE:
    default:
        break;
    }

    return outcome;
}

/* Same "no free pass" reasoning as WordStar/Emacs's own feed_key_ws/
   feed_key_em (see either's own comment) -- raw_shortcut_byte is
   unused here too: this scheme is fully responsible for every
   wp_action_id it wants to expose (F10/F7/F6/F8), and its own bare
   printable-key dispatch already claims the entire non-modified
   keyboard for typing, the same way every other non-vi scheme does. */
static wp_keymap_outcome feed_key_wp5(wp_app_ctx *ctx, wp_key_event ev)
{
    wp_wordperfect_action_kind action;
    wp_keymap_outcome outcome;
    wp_bool will_insert;

    /* Matches wp_wordperfect_feed_key's own exact condition for "this
       keystroke will insert a plain character" -- computed BEFORE the
       call, same reasoning feed_key_ws/feed_key_em's own comments give.
       M11: a keystroke typed into the Search/Replace prompt
       (prompt_stage != NONE) edits that prompt's own text field, never
       the document -- same fix feed_key_ws needed for WordStar's own
       prompt (see its comment). No pending_prefix check needed here
       (unlike WordStar/Emacs): this scheme has no prefix-key mechanism
       at all -- see wp_wordperfect_feed_key's own header comment. */
    will_insert = (wp_bool)(ctx->km.wp5.prompt_stage == (u8)WP_WP_PROMPT_NONE &&
                             ev.special == (u16)WP_KEY_NONE &&
                             ev.mods == 0 && ev.codepoint >= 0x20);

    action = wp_wordperfect_feed_key(&ctx->km.wp5, ev);

    outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
    outcome.action_id = 0;
    outcome.path_len = 0;
    outcome.inserted_char = will_insert;

    switch (action) {
    case WP_WPACTION_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_QUIT;
        break;
    case WP_WPACTION_SAVE:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FILE_SAVE;
        break;
    case WP_WPACTION_FORMAT_BOLD:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_BOLD;
        break;
    case WP_WPACTION_FORMAT_UNDERLINE:
        outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
        outcome.action_id = (u8)WP_ACT_FORMAT_UNDERLINE;
        break;
    case WP_WPACTION_BEEP:
        outcome.kind = (u8)WP_KEYMAP_RESULT_BEEP;
        break;
    case WP_WPACTION_NONE:
    default:
        break;
    }

    return outcome;
}

/* Same "no free pass" reasoning as every other non-vi scheme's own
   feed_key_* (see e.g. feed_key_ws's own comment) -- raw_shortcut_byte
   is unused here too: this scheme is fully responsible for every
   wp_action_id it wants to expose (Ctrl-B/I/U/S/O/C/X/V), and its own
   bare printable-key dispatch already claims the entire non-modified
   keyboard for typing. */
/* Which registry action each of the modeless layouts' actions is.
   Quit and Beep are not here: they are not registry actions. */
static const struct { u8 ms; u8 act; } g_mw_actions[] = {
    { WP_MSACTION_SAVE,             WP_ACT_FILE_SAVE },
    { WP_MSACTION_OPEN,             WP_ACT_FILE_OPEN },
    { WP_MSACTION_CUT,              WP_ACT_EDIT_CUT },
    { WP_MSACTION_COPY,             WP_ACT_EDIT_COPY },
    { WP_MSACTION_PASTE,            WP_ACT_EDIT_PASTE },
    { WP_MSACTION_FORMAT_BOLD,      WP_ACT_FORMAT_BOLD },
    { WP_MSACTION_FORMAT_ITALIC,    WP_ACT_FORMAT_ITALIC },
    { WP_MSACTION_FORMAT_UNDERLINE, WP_ACT_FORMAT_UNDERLINE },
    { WP_MSACTION_FORMAT_OUTLINE,   WP_ACT_FORMAT_OUTLINE },
    /* Atari Works' Normal (^L) is Style > Plain Text. */
    { WP_MSACTION_PLAIN,            WP_ACT_STYLE_PLAIN },
    { WP_MSACTION_PRINT,            WP_ACT_FILE_PRINT },
    { WP_MSACTION_NEW,              WP_ACT_FILE_NEW },
    { WP_MSACTION_SAVE_AS,          WP_ACT_FILE_SAVE_AS },
    { WP_MSACTION_PAGE_SETUP,       WP_ACT_PAGE_SETUP },
    { WP_MSACTION_SPELL,            WP_ACT_TOOLS_SPELLCHECK },
    { WP_MSACTION_THESAURUS,        WP_ACT_TOOLS_THESAURUS },
    { WP_MSACTION_FONT,             WP_ACT_FORMAT_FONT },
    { WP_MSACTION_INSERT_IMAGE,     WP_ACT_TOOLS_INSERTIMAGE },
    { WP_MSACTION_DICTATE,          WP_ACT_TOOLS_DICTATE },
    { WP_MSACTION_UNDO,             WP_ACT_EDIT_UNDO },
    { WP_MSACTION_PAGE_BREAK,       WP_ACT_PARA_PAGE_BREAK },
    { WP_MSACTION_PARAGRAPH,        WP_ACT_FORMAT_ALIGN },
    { WP_MSACTION_GOTO_PAGE,        WP_ACT_EDIT_GOTO_PAGE },
    { WP_MSACTION_SELECT_PICTURE,   WP_ACT_EDIT_SELECTPICTURE },
    { WP_MSACTION_DRAW_PATTERN,     WP_ACT_EDIT_DRAWPATTERN },
    /* Atari Works' Copy Format and Paste Format keep a paragraph's look
       under a name and put it on others: RetroWP's Define Style... and
       Style... are that, under their own names. */
    { WP_MSACTION_COPY_FORMAT,      WP_ACT_FORMAT_DEFINESTYLE },
    { WP_MSACTION_PASTE_FORMAT,     WP_ACT_FORMAT_STYLE },
    { WP_MSACTION_INSERT_DATE,      WP_ACT_EDIT_INSERTDATE },
    { WP_MSACTION_INSERT_TIME,      WP_ACT_EDIT_INSERTTIME },
    { WP_MSACTION_CLOSE,            WP_ACT_FILE_CLOSE },
    { WP_MSACTION_HEADER_FOOTER,    WP_ACT_PAGE_MARGINLINES }
};

static const wp_ml_layout *mw_layout_of(wp_keymap_id id)
{
    switch (id) {
    case WP_KEYMAP_MSWORD:      return &wp_ml_layout_msword;
    case WP_KEYMAP_ATARIWORKS:  return &wp_ml_layout_atariworks;
    case WP_KEYMAP_FINALWRITER: return &wp_ml_layout_finalwriter;
    default: return NULL;
    }
}

wp_bool wp_keymap_menu_letter(wp_keymap_id id, u8 action_id, u8 *letter)
{
    const wp_ml_layout *layout = mw_layout_of(id);
    wp_bool any = WP_FALSE;
    u32 i;

    *letter = 0;
    if (layout == NULL) return WP_FALSE;
    (void)wp_ml_menu_letter(layout, (u8)WP_MLOP_NONE, 0, &any);
    if (!any) return WP_FALSE;
    if (action_id == (u8)WP_ACT_FILE_QUIT) {
        *letter = wp_ml_menu_letter(layout, (u8)WP_MLOP_ACTION, (u8)WP_MSACTION_QUIT, &any);
        return WP_TRUE;
    }
    for (i = 0; i < (u32)(sizeof(g_mw_actions) / sizeof(g_mw_actions[0])); i++) {
        if (g_mw_actions[i].act == action_id) {
            *letter = wp_ml_menu_letter(layout, (u8)WP_MLOP_ACTION, g_mw_actions[i].ms, &any);
            if (*letter != 0) break;
        }
    }
    return WP_TRUE;
}

wp_bool wp_keymap_shift_arrows_select(wp_keymap_id id)
{
    return (wp_bool)(id == WP_KEYMAP_FINALWRITER);
}

static wp_keymap_outcome feed_key_mw(wp_app_ctx *ctx, wp_key_event ev)
{
    wp_msword_action_kind action;
    wp_keymap_outcome outcome;
    wp_bool will_insert;
    u32 i;

    /* Computed BEFORE the call, same reasoning every other scheme's own
       comment gives: afterwards the key has already been consumed. */
    will_insert = wp_msword_will_insert(&ctx->km.mw, ev);

    action = wp_msword_feed_key(&ctx->km.mw, ev);

    outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
    outcome.action_id = 0;
    outcome.path_len = 0;
    outcome.inserted_char = will_insert;

    switch (action) {
    case WP_MSACTION_QUIT:
        outcome.kind = (u8)WP_KEYMAP_RESULT_QUIT;
        break;
    case WP_MSACTION_BEEP:
        outcome.kind = (u8)WP_KEYMAP_RESULT_BEEP;
        break;
    case WP_MSACTION_NONE:
        break;
    default:
        if (action >= WP_MSACTION_MACRO_FIRST && action <= WP_MSACTION_MACRO_LAST) {
            /* A type macro (typemacro.h), on its function key: like Normal,
               not a registry action -- the menu has one item for all twenty. */
            (void)wp_type_macro_apply(ctx, (u32)(action - WP_MSACTION_MACRO_FIRST));
            break;
        }
        for (i = 0; i < (u32)(sizeof(g_mw_actions) / sizeof(g_mw_actions[0])); i++) {
            if (g_mw_actions[i].ms == (u8)action) {
                outcome.kind = (u8)WP_KEYMAP_RESULT_ACTION;
                outcome.action_id = g_mw_actions[i].act;
                break;
            }
        }
        break;
    }

    return outcome;
}

static wp_keymap_outcome feed_one(wp_app_ctx *ctx, wp_key_event ev, u8 raw_shortcut_byte)
{
    /* A keystroke ends a scroll by hand: the writer is back at the
       caret, so the view goes back to following it (viewport.h). */
    ctx->view.manual = WP_FALSE;

    /* An open status-line prompt (a header, a footer) has every key,
       ahead of any scheme. */
    if (ctx->prompt.active) {
        wp_keymap_outcome outcome;

        memset(&outcome, 0, sizeof(outcome));
        outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
        (void)wp_prompt_feed(ctx, ev);
        return outcome;
    }

    /* The selected picture (picdrag.h: the caret is on it) goes with
       Delete or Backspace, in every scheme, and nothing beside it: joined
       to its neighbour, as text is, the wrong one of two could go. */
    if ((ev.special == (u16)WP_KEY_DELETE || ev.special == (u16)WP_KEY_BACKSPACE) && ev.mods == 0 &&
        ctx->doc != NULL && ctx->journal != NULL) {
        wp_pos *cur = wp_keymap_cursor(ctx);
        const wp_section *sec = cur->section < ctx->doc->section_count ? &ctx->doc->sections[cur->section] : NULL;
        const wp_paragraph *para = sec != NULL && cur->paragraph < sec->para_count ? &sec->paras[cur->paragraph] : NULL;
        wp_selection sel;

        if (para != NULL && para->kind == (u8)WP_PARA_IMAGE && para->trow == 0 && para->note == 0 &&
            !wp_keymap_selection(ctx, &sel) &&
            wp_edit_remove_image(ctx->doc, ctx->journal, cur->section, cur->paragraph) == WP_OK) {
            wp_keymap_outcome outcome;
            wp_pos at;

            memset(&outcome, 0, sizeof(outcome));
            outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
            memset(&at, 0, sizeof(at));
            at.section = cur->section;
            at.paragraph = cur->paragraph < sec->para_count ? cur->paragraph : sec->para_count - 1;
            wp_keymap_click(ctx, at, WP_FALSE);
            return outcome;
        }
    }

    /* Page Up/Down belong to the view rather than to any scheme: none
       of the five binds them, all five want the same thing from them,
       and only the view knows how tall a page is. Handled here so every
       backend and every scheme gets them from one place. */
    if ((ev.special == (u16)WP_KEY_PAGE_UP || ev.special == (u16)WP_KEY_PAGE_DOWN) &&
        ev.mods == 0) {
        wp_keymap_outcome outcome;

        memset(&outcome, 0, sizeof(outcome));
        outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
        wp_viewport_page(&ctx->view, ctx->doc, wp_keymap_cursor(ctx),
                         (wp_bool)(ev.special == (u16)WP_KEY_PAGE_DOWN));
        return outcome;
    }

    /* Tab in a table moves between cells, in every scheme -- the one
       thing a Tab means there in every word processor: the next cell
       (a new row past the table's last), Shift+Tab the one before. Out
       of a table it is the scheme's. */
    if ((ev.special == (u16)WP_KEY_TAB || ev.codepoint == '\t') &&
        (ev.mods & ~(u8)WP_MOD_SHIFT) == 0 && ctx->doc != NULL && ctx->journal != NULL) {
        wp_pos *cur = wp_keymap_cursor(ctx);
        const wp_section *sec = (cur->section < ctx->doc->section_count) ?
                                &ctx->doc->sections[cur->section] : NULL;

        if (sec != NULL && cur->paragraph < sec->para_count && sec->paras[cur->paragraph].trow != 0) {
            wp_keymap_outcome outcome;
            wp_bool back = (wp_bool)((ev.mods & (u8)WP_MOD_SHIFT) != 0);
            wp_pos to;

            memset(&outcome, 0, sizeof(outcome));
            outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
            if (wp_table_cell_move(ctx->doc, cur, back, &to)) {
                *cur = to;
            } else if (!back && wp_edit_table_insert_row(ctx->doc, ctx->journal, *cur, &to) == WP_OK) {
                *cur = to;
            }
            return outcome;
        }
    }

    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        return feed_key_ws(ctx, ev);
    case WP_KEYMAP_EMACS:
        return feed_key_em(ctx, ev);
    case WP_KEYMAP_WORDPERFECT:
        return feed_key_wp5(ctx, ev);
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        return feed_key_mw(ctx, ev);
    case WP_KEYMAP_VI:
    default:
        return feed_key_vi(ctx, ev, raw_shortcut_byte);
    }
}

/* Whether a key typed now is text, which a script's layout turns into
   that script (kbdlayout.h): the status line's prompt, vi's Insert mode and its
   search line, and every other scheme. vi's Normal and Visual keys are
   commands, and its ':' line is mostly file names, so those stay Latin
   -- the way a Greek or Russian writer would want vi to behave, if not
   how their keyboard on its own would. */
static wp_bool layout_types_here(const wp_app_ctx *ctx)
{
    if (ctx->prompt.active) return WP_TRUE;
    /* The second key of a command (WordStar's ^K S, Emacs's C-x C-s) is
       the command's letter, not text: under romaji it was held as the
       start of a kana and the command never came (M27, 2026-12-02), and
       Greek or Cyrillic turned it into a letter no command has. */
    if ((wp_keymap_id)ctx->keymap_id == WP_KEYMAP_WORDSTAR && ctx->km.ws.pending_prefix != 0) return WP_FALSE;
    if ((wp_keymap_id)ctx->keymap_id == WP_KEYMAP_EMACS &&
        (ctx->km.em.pending_prefix != 0 || ctx->km.em.pending_meta)) return WP_FALSE;
    if ((wp_keymap_id)ctx->keymap_id != WP_KEYMAP_VI) return WP_TRUE;
    if (ctx->km.vi.mode == (u8)WP_VIMODE_INSERT) return WP_TRUE;
    return (wp_bool)(ctx->km.vi.mode == (u8)WP_VIMODE_COMMAND &&
                     ctx->km.vi.cmdline_prefix != ':');
}

/* -- Kana into Kanji (M27 T27.4) --------------------------------------- */

static wp_key_event ime_key(u32 cp, u16 special)
{
    wp_key_event k;

    k.codepoint = cp;
    k.special = special;
    k.mods = 0;
    k._pad = 0;
    return k;
}

/* Whether the converter is at work here, its state allocated if not
   yet; WP_FALSE too when there is no memory for it (kana still type). */
static wp_bool ime_here(wp_app_ctx *ctx)
{
    if (!(ctx->kbd.on && ctx->kbd.layout == (u8)WP_KBD_HIRAGANA && !ctx->prompt.active && ctx->doc_loaded))
        return WP_FALSE;
    if (ctx->ime == NULL) {
        ctx->ime = (wp_ime *)mem_alloc((u32)sizeof(wp_ime));
        if (ctx->ime == NULL) return WP_FALSE;
        wp_ime_reset(ctx->ime);
    }
    return WP_TRUE;
}

static wp_bool ime_caret_kept(wp_app_ctx *ctx)
{
    const wp_pos *at = wp_keymap_cursor(ctx);
    return (wp_bool)(at != NULL && wp_pos_compare(*at, ctx->ime_at) == 0);
}

static void ime_mark(wp_app_ctx *ctx)
{
    const wp_pos *at = wp_keymap_cursor(ctx);
    if (at != NULL) ctx->ime_at = *at;
}

/* What is in the text for the reading (the kana, or a candidate) gives
   way to cps: as many Backspaces, then the new text, each through the
   scheme as if typed, so it edits and undoes as typing does. */
static void ime_put(wp_app_ctx *ctx, const u32 *cps, u32 n)
{
    u32 i;

    for (i = 0; i < ctx->ime->shown; i++) (void)feed_one(ctx, ime_key(0, (u16)WP_KEY_BACKSPACE), 0);
    for (i = 0; i < n; i++) (void)feed_one(ctx, ime_key(cps[i], (u16)WP_KEY_NONE), 0);
    ctx->ime->shown = (u8)(n > 255 ? 255 : n);
    ime_mark(ctx);
}

static void ime_show(wp_app_ctx *ctx, u16 k)
{
    u32 cps[48];
    u32 n = wp_ime_candidate(ctx->ime, k, cps, 48);

    ctx->ime->index = k;
    ime_put(ctx, cps, n);
}

/* After a key typed under the hiragana layout: a kana joins the reading,
   Backspace takes one off, anything else ends it. */
static void ime_track(wp_app_ctx *ctx, wp_key_event typed)
{
    if (typed.special == (u16)WP_KEY_NONE && typed.mods == 0 && wp_ime_add(ctx->ime, typed.codepoint)) {
        ctx->ime->shown = ctx->ime->rlen;
        ime_mark(ctx);
        return;
    }
    if (typed.special == (u16)WP_KEY_BACKSPACE && ctx->ime->rlen > 0 && ime_caret_kept(ctx)) {
        /* The scheme has taken the kana; the reading follows. */
        ctx->ime->rlen--;
        ctx->ime->shown = ctx->ime->rlen;
        ime_mark(ctx);
        return;
    }
    wp_ime_reset(ctx->ime);
}

/* The converter's keys; WP_TRUE when the key was its. */
static wp_bool ime_key_taken(wp_app_ctx *ctx, wp_key_event ev)
{
    wp_bool space = (wp_bool)(ev.special == (u16)WP_KEY_NONE && ev.mods == 0 && ev.codepoint == ' ');

    if (ctx->ime->converting) {
        if (!ime_caret_kept(ctx)) {
            wp_ime_reset(ctx->ime);
            return WP_FALSE;
        }
        if (space) {                                        /* the next candidate */
            ime_show(ctx, (u16)((ctx->ime->index + 1u) % ctx->ime->count));
            return WP_TRUE;
        }
        if (ev.special == (u16)WP_KEY_ENTER && ev.mods == 0) {   /* kept */
            wp_ime_reset(ctx->ime);
            return WP_TRUE;
        }
        if ((ev.special == (u16)WP_KEY_ESCAPE || ev.special == (u16)WP_KEY_BACKSPACE) && ev.mods == 0) {
            /* Back to the kana, still a reading. */
            ime_put(ctx, ctx->ime->reading, ctx->ime->rlen);
            ctx->ime->converting = 0;
            return WP_TRUE;
        }
        wp_ime_reset(ctx->ime);                            /* kept, and the key is the text's */
        return WP_FALSE;
    }
    if (!space) return WP_FALSE;
    if (ctx->kbd.ro.n > 0) {
        /* Held romaji first: "kanj" then Space is かんj -- typed as it is. */
        u32 cps[WP_ROMAJI_OUT], n, i;
        n = wp_romaji_flush(&ctx->kbd.ro, WP_FALSE, cps);
        for (i = 0; i < n; i++) {
            wp_key_event k = ime_key(cps[i], (u16)WP_KEY_NONE);
            (void)feed_one(ctx, k, 0);
            ime_track(ctx, k);
        }
    }
    if (ctx->ime->rlen == 0 || !ime_caret_kept(ctx)) return WP_FALSE;
    if (!wp_ime_lookup(ctx->ime)) return WP_TRUE;          /* no Kanji for it: left as kana */
    ctx->ime->converting = 1;
    ime_show(ctx, 0);
    return WP_TRUE;
}

wp_keymap_outcome wp_keymap_feed_key(wp_app_ctx *ctx, wp_key_event ev, u8 raw_shortcut_byte)
{
    wp_key_event out[WP_KBD_OUT];
    wp_keymap_outcome outcome;
    u32 n, i;

    /* A mail merge's data on show: its own keys, or the names back. */
    if (wp_merge_view_key(ctx, ev)) {
        memset(&outcome, 0, sizeof(outcome));
        outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
        return outcome;
    }
    if (!ctx->kbd.on || !layout_types_here(ctx)) {
        wp_kbdlayout_drop(&ctx->kbd);
        return feed_one(ctx, ev, raw_shortcut_byte);
    }
    memset(&outcome, 0, sizeof(outcome));
    outcome.kind = (u8)WP_KEYMAP_RESULT_NONE;
    if (ime_here(ctx)) {
        if (ime_key_taken(ctx, ev)) return outcome;
    } else if (ctx->ime != NULL && ctx->ime->rlen > 0) {
        wp_ime_reset(ctx->ime);
    }
    n = wp_kbdlayout_feed(&ctx->kbd, ev, out);
    if (n == 1 && out[0].codepoint == ev.codepoint && out[0].special == ev.special) {
        outcome = feed_one(ctx, ev, raw_shortcut_byte);
        if (ime_here(ctx)) ime_track(ctx, ev);
        return outcome;
    }
    /* An accent key waiting for its vowel, or romaji not yet a kana,
       types nothing yet. */
    for (i = 0; i < n; i++) {
        outcome = feed_one(ctx, out[i], 0);
        if (ime_here(ctx)) ime_track(ctx, out[i]);
    }
    return outcome;
}

int wp_keymap_kbd_chord(u8 *last, u8 now)
{
    u8 was = *last;

    now = (u8)(now & (WP_CHORD_ALT | WP_CHORD_LSHIFT | WP_CHORD_RSHIFT));
    *last = now;
    if (now == was) return 0;
    if (now == (WP_CHORD_ALT | WP_CHORD_RSHIFT)) return WP_CHORD_TO_SCRIPT;
    if (now == (WP_CHORD_ALT | WP_CHORD_LSHIFT)) return WP_CHORD_TO_LATIN;
    return 0;
}

wp_pos *wp_keymap_cursor(wp_app_ctx *ctx)
{
    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        return &ctx->km.ws.cursor;
    case WP_KEYMAP_EMACS:
        return &ctx->km.em.cursor;
    case WP_KEYMAP_WORDPERFECT:
        return &ctx->km.wp5.cursor;
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        return &ctx->km.mw.cursor;
    case WP_KEYMAP_VI:
    default:
        return &ctx->km.vi.cursor;
    }
}

/* The same widening vimode.c's normalize_linewise_selection does for a
   linewise operator: from the start of the earlier paragraph to the
   start of the one after the later, so the paragraph break goes too;
   when the later paragraph is the last, the range reaches back to the
   end of the paragraph before the earlier one instead (vim's "dd on the
   last line merges upward"), or to the document's start if there is
   none. */
static wp_selection widen_to_paragraphs(const wp_document *doc, wp_selection sel)
{
    wp_pos lo, hi, start, end;
    wp_section *sec;

    if (wp_pos_compare(sel.anchor, sel.caret) <= 0) { lo = sel.anchor; hi = sel.caret; }
    else                                             { lo = sel.caret;  hi = sel.anchor; }

    sec = wp_document_section_get((wp_document *)doc, hi.section);
    start.section = lo.section;
    start.paragraph = lo.paragraph;
    start.run = 0;
    start.offset = 0;
    if (sec != NULL && hi.paragraph + 1 < sec->para_count) {
        end.section = hi.section;
        end.paragraph = hi.paragraph + 1;
        end.run = 0;
        end.offset = 0;
    } else {
        if (sec != NULL && lo.paragraph > 0) {
            const wp_paragraph *prev = wp_section_paragraph_get(sec, lo.paragraph - 1);

            start.paragraph = lo.paragraph - 1;
            if (prev != NULL && prev->run_count > 0) {
                start.run = (u32)(prev->run_count - 1);
                start.offset = prev->runs[prev->run_count - 1].text.length;
            }
        }
        end = wp_pos_doc_end(doc);
    }
    sel.anchor = start;
    sel.caret = end;
    return sel;
}

wp_bool wp_keymap_selection(const wp_app_ctx *ctx, wp_selection *out)
{
    wp_selection sel;

    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        /* A marker pair, and both ends must be set: WordStar lets you
           place ^KB without ^KK, and half a block is not a region. */
        if (!ctx->km.ws.block_begin_set || !ctx->km.ws.block_end_set) return WP_FALSE;
        sel.anchor = ctx->km.ws.block_begin;
        sel.caret = ctx->km.ws.block_end;
        break;
    case WP_KEYMAP_EMACS:
        if (!ctx->km.em.mark_set) return WP_FALSE;
        sel.anchor = ctx->km.em.mark;
        sel.caret = ctx->km.em.cursor;
        break;
    case WP_KEYMAP_WORDPERFECT:
        if (!ctx->km.wp5.block_active) return WP_FALSE;
        sel.anchor = ctx->km.wp5.block_start;
        sel.caret = ctx->km.wp5.cursor;
        break;
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        if (!ctx->km.mw.selecting) return WP_FALSE;
        sel.anchor = ctx->km.mw.anchor;
        sel.caret = ctx->km.mw.cursor;
        break;
    case WP_KEYMAP_VI:
    default:
        if (ctx->km.vi.mode != (u8)WP_VIMODE_VISUAL &&
            ctx->km.vi.mode != (u8)WP_VIMODE_VISUAL_LINE) return WP_FALSE;
        sel = ctx->km.vi.visual;
        /* Visual Line selects whole paragraphs: widen the pair the way
           vimode.c's own operators do (normalize_linewise_selection),
           so Cut and the highlight agree with what `d` would take. */
        if (ctx->km.vi.mode == (u8)WP_VIMODE_VISUAL_LINE) {
            sel = widen_to_paragraphs(ctx->doc, sel);
        }
        break;
    }

    if (wp_pos_compare(sel.anchor, sel.caret) == 0) return WP_FALSE;
    if (out) *out = sel;
    return WP_TRUE;
}

void wp_keymap_set_selection(wp_app_ctx *ctx, wp_pos anchor, wp_pos caret)
{
    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        ctx->km.ws.block_begin = anchor;
        ctx->km.ws.block_end = caret;
        ctx->km.ws.block_begin_set = WP_TRUE;
        ctx->km.ws.block_end_set = WP_TRUE;
        ctx->km.ws.cursor = caret;
        break;
    case WP_KEYMAP_EMACS:
        ctx->km.em.mark = anchor;
        ctx->km.em.mark_set = WP_TRUE;
        ctx->km.em.cursor = caret;
        break;
    case WP_KEYMAP_WORDPERFECT:
        ctx->km.wp5.block_start = anchor;
        ctx->km.wp5.block_active = WP_TRUE;
        ctx->km.wp5.cursor = caret;
        break;
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        ctx->km.mw.anchor = anchor;
        ctx->km.mw.selecting = WP_TRUE;
        ctx->km.mw.cursor = caret;
        break;
    case WP_KEYMAP_VI:
    default:
        /* From Insert or the command line as well: a Shift+click is a
           Visual selection wherever it happens, as in gvim. */
        ctx->km.vi.mode = (u8)WP_VIMODE_VISUAL;
        ctx->km.vi.visual.anchor = anchor;
        ctx->km.vi.visual.caret = caret;
        ctx->km.vi.cursor = caret;
        break;
    }
}

void wp_keymap_click(wp_app_ctx *ctx, wp_pos pos, wp_bool extend)
{
    ctx->view.manual = WP_FALSE;
    if (extend) {
        wp_selection sel;
        wp_pos anchor = *wp_keymap_cursor(ctx);

        if (wp_keymap_selection(ctx, &sel)) anchor = sel.anchor;
        wp_keymap_set_selection(ctx, anchor, pos);
    } else {
        wp_keymap_clear_selection(ctx);
        *wp_keymap_cursor(ctx) = pos;
    }
}

void wp_keymap_clear_selection(wp_app_ctx *ctx)
{
    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        ctx->km.ws.block_begin_set = WP_FALSE;
        ctx->km.ws.block_end_set = WP_FALSE;
        break;
    case WP_KEYMAP_EMACS:
        ctx->km.em.mark_set = WP_FALSE;
        break;
    case WP_KEYMAP_WORDPERFECT:
        ctx->km.wp5.block_active = WP_FALSE;
        break;
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        ctx->km.mw.selecting = WP_FALSE;
        break;
    case WP_KEYMAP_VI:
    default:
        if (ctx->km.vi.mode == (u8)WP_VIMODE_VISUAL ||
            ctx->km.vi.mode == (u8)WP_VIMODE_VISUAL_LINE) {
            ctx->km.vi.mode = (u8)WP_VIMODE_NORMAL;
        }
        break;
    }
}

/* No sprintf: the status line's own small appenders. */
static u32 append_text(char *w, u32 n, const char *s)
{
    while (*s) w[n++] = *s++;
    return n;
}

static u32 append_uint(char *w, u32 n, u32 v)
{
    char digits[10];
    u32 d = 0;

    do { digits[d++] = (char)('0' + v % 10); v /= 10; } while (v > 0 && d < sizeof(digits));
    while (d > 0) w[n++] = digits[--d];
    return n;
}

void wp_keymap_get_status_view(const wp_app_ctx *ctx, char *buf, u32 buf_cap,
                                wp_vi_status_view *out)
{
    switch ((wp_keymap_id)ctx->keymap_id) {
    case WP_KEYMAP_WORDSTAR:
        /* M11: real, dynamic prompt text once a Find/Replace prompt is
           active (FIND?/REPLACE WITH?/OPTIONS?/REPLACE (Y/N)?); the
           fixed "WORDSTAR" label otherwise -- WordStar has no other
           notion of "mode" the way vi does. */
        wp_wordstar_get_status_text(&ctx->km.ws, buf, buf_cap);
        break;
    case WP_KEYMAP_EMACS:
        /* M11: real, dynamic prompt text once isearch or query-replace
           is active ("I-search:"/"I-search backward:"/"Query
           replace:"/"Query replace with:"/"Query replacing
           (y/n/!/.)?"); the fixed "EMACS" label otherwise, same
           reasoning WordStar's own status text gives. */
        wp_emacs_get_status_text(&ctx->km.em, buf, buf_cap);
        break;
    case WP_KEYMAP_WORDPERFECT:
        /* M11: real, dynamic prompt text once a Search/Replace prompt
           is active ("-> Srch:"/"<- Srch:"/"w/Confirm? (Y/N)"/"Replace
           with:"/"Replace? (Y/N)"); the fixed "WORDPERFECT" label
           otherwise, same reasoning WordStar's own status text gives. */
        wp_wordperfect_get_status_text(&ctx->km.wp5, buf, buf_cap);
        break;
    case WP_KEYMAP_MSWORD:
    case WP_KEYMAP_ATARIWORKS:
    case WP_KEYMAP_FINALWRITER:
        /* M11: real, dynamic prompt text once a Find/Replace prompt is
           active ("Find:"/"Replace with:"/"Replace (r/a/n)?"); the
           fixed "WORD" label otherwise, same reasoning WordStar's own
           status text gives. */
        wp_msword_get_status_text(&ctx->km.mw, buf, buf_cap);
        break;
    case WP_KEYMAP_VI:
    default:
        wp_vimode_get_status_text(&ctx->km.vi, buf, buf_cap);
        break;
    }

    /* No scheme has a pending_count/pending_cmd accessor exposed
       separately yet -- see wp_keymap_get_status_view's own header
       comment for why (mirrors paint_status_line's pre-M10 behavior
       exactly, not a new gap). */
    out->mode_label_utf8 = (const u8 *)buf;
    out->mode_label_len = (u32)strlen(buf);
    out->pending_count = 0;
    out->pending_cmd_utf8 = NULL;
    out->pending_cmd_len = 0;
    out->where_utf8 = NULL;
    out->where_len = 0;

    /* A script's layout on: the mark its keyboards show, after the mode
       (ΕΛ, РУ, УК, あ), and the romaji letters waiting to make a kana. */
    if (ctx->kbd.on) {
        const char *mark = wp_kbdlayout_mark((wp_kbd_layout)ctx->kbd.layout);
        char held[WP_ROMAJI_PENDING + 1];
        u32 ml = (u32)strlen(mark), hl;
        wp_kbdlayout_pending(&ctx->kbd, held, (u32)sizeof(held));
        hl = (u32)strlen(held);
        if (out->mode_label_len + 1 + ml + (hl > 0 ? 1 + hl : 0) < buf_cap) {
            buf[out->mode_label_len] = ' ';
            strcpy(buf + out->mode_label_len + 1, mark);
            out->mode_label_len += 1 + ml;
            if (hl > 0) {
                buf[out->mode_label_len] = ' ';
                strcpy(buf + out->mode_label_len + 1, held);
                out->mode_label_len += 1 + hl;
            }
        }
        /* Converting: which candidate of how many, "[2/5]". */
        if (ctx->ime != NULL && ctx->ime->converting && out->mode_label_len + 14 < buf_cap) {
            char num[16];
            u32 k = (u32)ctx->ime->index + 1u, c = ctx->ime->count, nl = 0, d;
            num[nl++] = ' ';
            num[nl++] = '[';
            for (d = 10000; d > 1 && k / d == 0; d /= 10) {}
            for (; d > 0; d /= 10) num[nl++] = (char)('0' + (k / d) % 10);
            num[nl++] = '/';
            for (d = 10000; d > 1 && c / d == 0; d /= 10) {}
            for (; d > 0; d /= 10) num[nl++] = (char)('0' + (c / d) % 10);
            num[nl++] = ']';
            num[nl] = '\0';
            strcpy(buf + out->mode_label_len, num);
            out->mode_label_len += nl;
        }
    }

    /* A long job's progress is the whole status line (M32). */
    if (ctx->busy != NULL && ctx->busy[0] != '\0') {
        u32 n = (u32)strlen(ctx->busy);
        if (n >= buf_cap) n = buf_cap - 1;
        memcpy(buf, ctx->busy, n);
        buf[n] = '\0';
        out->mode_label_len = n;
        return;
    }

    /* An open prompt is the whole status line. */
    if (ctx->prompt.active) {
        out->mode_label_len = wp_prompt_status(&ctx->prompt, buf, buf_cap);
        return;
    }

    /* Which page the caret is on, after the mode: the same buffer, past
       the mode text's terminator, so the caller's one buffer holds both. */
    if (ctx->doc_loaded) {
        u32 used = out->mode_label_len + 1;
        u32 pages = 1;
        u32 page = wp_pageview_cursor_page(ctx->doc, wp_keymap_cursor((struct wp_app_ctx *)ctx)  /* reads only */, &pages);

        if (buf_cap > used + 24) {
            char *w = buf + used;
            u32 n = 0;
            n = append_text(w, n, "Page ");
            n = append_uint(w, n, page);
            n = append_text(w, n, " of ");
            n = append_uint(w, n, pages);
            w[n] = '\0';
            out->where_utf8 = (const u8 *)w;
            out->where_len = n;
        }
    }
}

/* ------------------------------------------------------------------ */
/* T172: the pending ex-command filename                               */
/* ------------------------------------------------------------------ */

/* Every backend routes both menu picks and keystroke outcomes through
   one invoke_action(action_id) dispatcher, which by design carries no
   payload -- a menu pick has nothing to say beyond "the user chose
   Open". Rather than thread a path parameter through that dispatcher on
   four backends (and past every non-file action that would have to
   ignore it), a keystroke that named a file parks the name here and the
   backend's own do_file_open/do_file_save collects it.

   Lives in platform/common, not four times over, because all four
   backends have the identical seam: each builds a `fullpath` -- from its
   native picker -- and everything downstream of that point (format
   detection by extension, load, save) is already path-driven and needs
   no change at all. Supplying the path is simply skipping the picker.

   Single-slot and consume-once BY DESIGN: it is written immediately
   before invoke_action and cleared the moment it is read, so a name can
   never survive to be picked up by a later, unrelated File > Open from
   the menu. Reading it always clears it, even when the caller then
   decides not to use it. */
static char    g_pending_path[WP_VIMODE_ACTION_ARG_MAX + 1];
static wp_bool g_pending_path_set = WP_FALSE;

void wp_keymap_set_pending_path(const u8 *path, u32 len)
{
    u32 i;

    g_pending_path_set = WP_FALSE;
    if (path == NULL || len == 0 || len > (u32)WP_VIMODE_ACTION_ARG_MAX) return;

    for (i = 0; i < len; i++) g_pending_path[i] = (char)path[i];
    g_pending_path[len] = '\0';
    g_pending_path_set = WP_TRUE;
}

wp_bool wp_keymap_take_pending_path(char *out, u32 out_cap)
{
    u32 i;

    if (!g_pending_path_set) return WP_FALSE;
    g_pending_path_set = WP_FALSE;   /* consumed, whatever happens below */

    if (out == NULL || out_cap == 0) return WP_FALSE;
    for (i = 0; g_pending_path[i] != '\0' && i + 1 < out_cap; i++) out[i] = g_pending_path[i];
    out[i] = '\0';
    /* A path that would not fit the caller's buffer is refused outright
       rather than handed back truncated -- a truncated path names a
       different file, and on a save that is silent data loss. */
    return (wp_bool)(g_pending_path[i] == '\0');
}

wp_bool wp_keymap_claims_f1(wp_keymap_id id)
{
    /* WordPerfect (Undelete) and Atari Works (type macro 1) -- see
       keymap.h. Word binds Shift-F4 and no plain F-key, so it does not
       compete for F1; vi and Emacs bind no function keys at all. */
    return (id == WP_KEYMAP_WORDPERFECT || id == WP_KEYMAP_ATARIWORKS) ? WP_TRUE : WP_FALSE;
}

wp_bool wp_keymap_claims_f10(wp_keymap_id id)
{
    /* WordPerfect's F10 is Save (wordperfect.c); Atari Works' is type
       macro 10 (typemacro.h). */
    return (id == WP_KEYMAP_WORDPERFECT || id == WP_KEYMAP_ATARIWORKS) ? WP_TRUE : WP_FALSE;
}

u8 wp_keymap_help_fkey(wp_keymap_id id)
{
    if (id == WP_KEYMAP_WORDPERFECT) return 3;
    return wp_keymap_claims_f1(id) ? 0 : 1;
}
