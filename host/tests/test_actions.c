/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "styles.h"
#include "pageview.h"
#include "layout.h"
#include "format_prn.h"
#include "drawing.h"
#include "actions.h"
#include "mergeview.h"
#include "recovery.h"
#include "prompt.h"
#include "imgcache.h"
#include "rulerbar.h"
#include "format_txt.h"
#include "offload.h"
#include "gateway_harness.h"
#include "draw_host.h"
#include "window_host.h"
#include "mem_host.h"
#include <stdio.h>
#include <sys/stat.h>

static void build_doc_with_text(wp_document *doc, const char *text)
{
    u32 sec_idx, para_idx;
    wp_section *sec;
    wp_paragraph *para;
    wp_span span;
    u16 run_idx;

    ASSERT_TRUE(wp_document_init(doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(doc, &sec_idx) == WP_OK);
    sec = wp_document_section_get(doc, sec_idx);
    ASSERT_TRUE(wp_section_paragraph_add(sec, &para_idx) == WP_OK);
    para = wp_section_paragraph_get(sec, para_idx);
    ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)text, (u32)strlen(text), &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(para, span, doc->default_cstyle, &run_idx) == WP_OK);
}

/* Cut and Copy act on the selection now: these put vi into Visual mode
   over the whole document, which is what the whole-document tests below
   mean by "cut". */
static void select_all_vi(wp_app_ctx *ctx)
{
    ctx->km.vi.mode = (u8)WP_VIMODE_VISUAL;
    ctx->km.vi.visual.anchor = wp_pos_doc_start(ctx->doc);
    ctx->km.vi.visual.caret = wp_pos_doc_end(ctx->doc);
    ctx->km.vi.cursor = ctx->km.vi.visual.caret;
}

void test_actions_find_by_id(void)
{
    const wp_action *a = wp_action_find(WP_ACT_FORMAT_BOLD);

    ASSERT_TRUE(a != NULL);
    ASSERT_TRUE(a->id == WP_ACT_FORMAT_BOLD);
    ASSERT_EQ_STR(a->label_utf8, "Bold");
    ASSERT_EQ_U32(a->shortcut_ascii, 0x02);

    ASSERT_TRUE(wp_action_find((wp_action_id)999) == NULL);
}

/* platform.h's Cancel rule, on the host backend: a caller's own
   "Cancel" is the way out, whether picked or left as the default. */
void test_actions_caller_cancel_answers_cancelled(void)
{
    static const char *const opts[] = { "Discard changes", "Cancel" };
    const u8 *labels[2];
    u32 lens[2], idx = 99;
    wp_bool cancelled = WP_FALSE;

    labels[0] = (const u8 *)opts[0]; lens[0] = (u32)strlen(opts[0]);
    labels[1] = (const u8 *)opts[1]; lens[1] = (u32)strlen(opts[1]);

    ASSERT_TRUE(plat_dialog_choice(NULL, (const u8 *)"Q", 1, labels, lens, 2, 1,
                                   &cancelled, &idx) == WP_OK);
    ASSERT_TRUE(cancelled);

    cancelled = WP_TRUE;
    window_host_next_choice(0);
    ASSERT_TRUE(plat_dialog_choice(NULL, (const u8 *)"Q", 1, labels, lens, 2, 1,
                                   &cancelled, &idx) == WP_OK);
    ASSERT_TRUE(!cancelled);
    ASSERT_EQ_U32(idx, 0);
}

void test_actions_find_by_shortcut(void)
{
    const wp_action *a = wp_action_find_by_shortcut(0x02); /* Ctrl+B */

    ASSERT_TRUE(a != NULL);
    ASSERT_TRUE(a->id == WP_ACT_FORMAT_BOLD);

    ASSERT_TRUE(wp_action_find_by_shortcut(0) == NULL);   /* 0 = "no shortcut", never matches */
    ASSERT_TRUE(wp_action_find_by_shortcut(0x7F) == NULL); /* not bound to anything */
}

void test_actions_every_shortcut_is_unique(void)
{
    u32 i, j;

    for (i = 0; i < WP_ACT_COUNT; i++) {
        if (g_wp_actions[i].shortcut_ascii == 0) continue;
        for (j = i + 1; j < WP_ACT_COUNT; j++) {
            if (g_wp_actions[j].shortcut_ascii == 0) continue;
            ASSERT_TRUE(g_wp_actions[i].shortcut_ascii != g_wp_actions[j].shortcut_ascii);
        }
    }
}

/* wp_action_find() returns &g_wp_actions[id] on a bare bounds check --
   it trusts the table's row order to match the wp_action_id enum exactly,
   and never verifies the .id field it just indexed past. Every backend
   depends on that: Amiga bakes act->id into its MUI ReturnID and indexes
   back positionally on dispatch, Mac counts ordinal position within a
   .group, Atari switches on raw menu object indices. If a row were ever
   inserted or reordered without moving the enum in lockstep, all of them
   would silently fire the WRONG action -- no crash, no warning, just a
   menu item that does someone else's job. Nothing checked this until now. */
void test_actions_table_row_order_matches_enum(void)
{
    u32 i;

    for (i = 0; i < WP_ACT_COUNT; i++) {
        ASSERT_TRUE(g_wp_actions[i].id == (wp_action_id)i);
        ASSERT_TRUE(wp_action_find((wp_action_id)i) == &g_wp_actions[i]);
    }
}

/* Every action must be reachable by a human: it sits in a real native
   menu group, or has a keyboard shortcut, or is a ruler-bar button. An entry
   with neither is dead weight that no backend can ever invoke. The one
   exception is the keyboard switch, which every shell reaches by its own
   modifier chord (Alt+Shift; Command-Space on the Mac), a key no
   shortcut byte can name. */
void test_actions_every_action_is_reachable(void)
{
    u32 i;

    for (i = 0; i < WP_ACT_COUNT; i++) {
        ASSERT_TRUE(i == (u32)WP_ACT_TOOLS_KBD_SWITCH ||
                    /* Atari Works' ^Z (test_atariworks.c), a click on the picture elsewhere. */
                    i == (u32)WP_ACT_EDIT_SELECTPICTURE ||
                    g_wp_actions[i].group != WP_MENU_NONE ||
                    g_wp_actions[i].shortcut_ascii != 0 ||
                    wp_rulerbar_has_action((wp_action_id)i));
    }
}

/* Every action must also carry a non-empty label: the Amiga and Mac
   backends both build their menus by folding this table and passing
   .label_utf8 straight to MenuitemObject/InsertMenuItem, neither of
   which tolerates a NULL. */
void test_actions_every_action_has_a_label(void)
{
    u32 i;

    for (i = 0; i < WP_ACT_COUNT; i++) {
        ASSERT_TRUE(g_wp_actions[i].label_utf8 != NULL);
        ASSERT_TRUE(g_wp_actions[i].label_utf8[0] != '\0');
    }
}

void test_actions_format_bold_toggles_style_flags(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_FORMAT_BOLD);

    build_doc_with_text(&doc, "Hello");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);

    ASSERT_EQ_U32(ctx.style_flags & WP_STYLE_BOLD, 0);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE((ctx.style_flags & WP_STYLE_BOLD) != 0);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.style_flags & WP_STYLE_BOLD, 0);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_actions_file_quit_sets_flag(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_FILE_QUIT);

    build_doc_with_text(&doc, "");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);

    ASSERT_TRUE(!ctx.quit_requested);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.quit_requested);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_actions_edit_copy_sets_clipboard(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_EDIT_COPY);
    u8 buf[64];
    u32 len;

    build_doc_with_text(&doc, "Hello World");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    select_all_vi(&ctx);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(plat_clipboard_has_text());
    ASSERT_TRUE(plat_clipboard_get_text(buf, sizeof(buf), &len) == WP_OK);
    buf[len] = '\0';
    ASSERT_EQ_STR((const char *)buf, "Hello World"); /* the selection, nothing after it */

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_actions_format_size_uses_dialog_choice(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_FORMAT_SIZE);

    build_doc_with_text(&doc, "");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ctx.current_size_twips = 240; /* 12pt -- matches the host stub's "always pick the default" behavior */

    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.current_size_twips, 240); /* host's plat_dialog_choice stub always keeps the default */

    /* Other size...: any size from 1 to 144 points, halves too (Atari
       Works' Fonts dialog); offered back as Other next time. */
    window_host_next_choice(7);
    window_host_form_edit(0, "10.5", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.current_size_twips, 210);
    window_host_form_edit(0, " 144 pt", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);   /* the default is Other now */
    ASSERT_EQ_U32(ctx.current_size_twips, 2880);
    window_host_form_edit(0, "145", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.current_size_twips, 2880);
    ASSERT_EQ_STR(window_host_last_title(), "Give a size from 1 to 144 points, as 11 or 10.5");
    window_host_form_edit(0, "0", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.current_size_twips, 2880);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* Bold with something selected -- the behaviour that did not exist
   before wp_edit_style_range: every scheme's Bold used to change only
   the style of text typed NEXT, so selecting a word and pressing Ctrl+B
   did nothing at all to it. */

static u16 flags_of_first_run(wp_document *doc)
{
    wp_section *sec = wp_document_section_get(doc, 0);
    wp_paragraph *para = wp_section_paragraph_get(sec, 0);
    const wp_char_style *cs = wp_document_cstyle_get(doc, para->runs[0].style);

    return cs ? cs->flags : 0;
}

static void select_vi_visual(wp_app_ctx *ctx, u32 from, u32 to)
{
    ctx->km.vi.mode = (u8)WP_VIMODE_VISUAL;
    ctx->km.vi.visual.anchor.section = 0;
    ctx->km.vi.visual.anchor.paragraph = 0;
    ctx->km.vi.visual.anchor.run = 0;
    ctx->km.vi.visual.anchor.offset = from;
    ctx->km.vi.visual.caret = ctx->km.vi.visual.anchor;
    ctx->km.vi.visual.caret.offset = to;
}

void test_actions_bold_styles_the_selection(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *bold = wp_action_find(WP_ACT_FORMAT_BOLD);

    build_doc_with_text(&doc, "Hello World");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    select_vi_visual(&ctx, 0, 5);

    ASSERT_TRUE(bold->handler(&ctx) == WP_OK);

    /* The selected text itself is bold now ... */
    ASSERT_TRUE((flags_of_first_run(&doc) & WP_STYLE_BOLD) != 0);
    /* ... and it is one undoable step. */
    ASSERT_TRUE(wp_undo_can_undo(&journal));
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_TRUE((flags_of_first_run(&doc) & WP_STYLE_BOLD) == 0);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_actions_bold_toggles_input_style_with_no_selection(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *bold = wp_action_find(WP_ACT_FORMAT_BOLD);

    build_doc_with_text(&doc, "Hello World");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ctx.style_flags = 0;

    /* Nothing selected: the old behaviour, unchanged -- what gets typed
       next is bold, and the document is not touched. */
    ASSERT_TRUE(bold->handler(&ctx) == WP_OK);
    ASSERT_TRUE((ctx.style_flags & WP_STYLE_BOLD) != 0);
    ASSERT_TRUE((flags_of_first_run(&doc) & WP_STYLE_BOLD) == 0);
    ASSERT_TRUE(!wp_undo_can_undo(&journal));

    ASSERT_TRUE(bold->handler(&ctx) == WP_OK);
    ASSERT_TRUE((ctx.style_flags & WP_STYLE_BOLD) == 0);   /* a toggle, still */

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_actions_bold_on_an_all_bold_selection_clears_it(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *bold = wp_action_find(WP_ACT_FORMAT_BOLD);

    build_doc_with_text(&doc, "Hello World");
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    select_vi_visual(&ctx, 0, 11);

    ASSERT_TRUE(bold->handler(&ctx) == WP_OK);
    ASSERT_TRUE((flags_of_first_run(&doc) & WP_STYLE_BOLD) != 0);

    /* Already bold end to end, so the second press turns it off. */
    ASSERT_TRUE(bold->handler(&ctx) == WP_OK);
    ASSERT_TRUE((flags_of_first_run(&doc) & WP_STYLE_BOLD) == 0);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* -- Data-loss guards: Cut, Paste, quitting, saving ------------------- */

static void doc_text(const wp_document *doc, char *out, u32 cap)
{
    u32 len = 0;

    ASSERT_TRUE(format_txt_export(doc, (u8 *)out, cap - 1, &len) == WP_OK);
    out[len] = '\0';
}

static void ctx_setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx,
                      const char *text)
{
    build_doc_with_text(doc, text);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_VI, doc, journal);
    ctx->doc_loaded = WP_TRUE;
}

static void ctx_teardown(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_keymap_free(ctx);
    wp_undo_journal_free(journal);
    wp_document_free(doc);
}

void test_actions_cut_then_paste_gives_the_document_back(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Hello World");

    select_all_vi(&ctx);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\n");
    /* A Cut is unsaved work, not a fresh load: quitting must still warn. */
    ASSERT_TRUE(wp_document_is_modified(&doc));

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_PASTE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello World\n");   /* no extra empty paragraph */

    ctx_teardown(&doc, &journal, &ctx);
}

/* Like ctx_setup, but the text goes through the plain-text importer,
   so a '\n' makes a paragraph (ctx_setup keeps the whole string in one
   run). That is the shape a document has after File > Open. */
static void ctx_setup_imported(wp_document *doc, wp_undo_journal *journal,
                               wp_app_ctx *ctx, const char *text)
{
    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), doc) == WP_OK);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_VI, doc, journal);
    ctx->doc_loaded = WP_TRUE;
}

/* Found on the Amiga, reading the saved file back: Cut of the sample
   document left its third and fifth paragraphs standing. Every blank
   line had come out of the importer as a paragraph holding one run of
   no text, and wp_edit_delete_selection stopped at the first of them. */
void test_actions_cut_takes_every_paragraph_of_an_opened_file(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[128];

    ctx_setup_imported(&doc, &journal, &ctx, "One two\n\nThree four\n\nFive six\n\nSeven\n");

    select_all_vi(&ctx);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\n");

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_PASTE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "One two\n\nThree four\n\nFive six\n\nSeven\n");

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\n");
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "One two\n\nThree four\n\nFive six\n\nSeven\n");

    ctx_teardown(&doc, &journal, &ctx);
}

/* The importer no longer makes such a run, but other paths can leave a
   run with no text behind, so the delete must cope with one on its own. */
void test_actions_cut_copes_with_a_run_of_no_text(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_section *sec;
    wp_span span;
    u16 run_idx;
    char text[64];

    ctx_setup_imported(&doc, &journal, &ctx, "One\n\nTwo\n");
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(sec->paras[1].run_count == 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"", 0, &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(&sec->paras[1], span, doc.default_cstyle, &run_idx) == WP_OK);

    select_all_vi(&ctx);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\n");

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "One\n\nTwo\n");

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_cut_is_one_undo_step(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    select_all_vi(&ctx);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello World\n");

    ctx_teardown(&doc, &journal, &ctx);
}

/* The host clipboard refuses more than 4096 bytes. Cut used to empty the
   document anyway, and that is how a long document was lost on DOS. */
void test_actions_cut_keeps_a_document_the_clipboard_cannot_hold(void)
{
    static char big[5001];
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    ctx_setup(&doc, &journal, &ctx, big);

    select_all_vi(&ctx);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) != WP_OK);
    ASSERT_EQ_U32(wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0)->runs[0].text.length,
                  5000);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_paste_inserts_at_the_cursor(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "AB");
    wp_keymap_cursor(&ctx)->offset = 1;
    ASSERT_TRUE(plat_clipboard_set_text((const u8 *)"x\r\ny", 4) == WP_OK);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_PASTE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Ax\nyB\n");   /* CRLF became one paragraph break */
    ASSERT_TRUE(wp_document_is_modified(&doc));

    /* One undo step takes the whole paste back out. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "AB\n");

    ctx_teardown(&doc, &journal, &ctx);
}

/* The host's plat_dialog_choice always takes the default, and Cancel is
   the default of the unsaved-changes question -- so on the host a
   modified document is a writer who said "keep it". */
void test_actions_request_quit_asks_when_modified(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ctx_setup(&doc, &journal, &ctx, "Hello");
    wp_action_request_quit(&ctx);
    ASSERT_TRUE(ctx.quit_requested);   /* clean: leaves without asking */

    ctx.quit_requested = WP_FALSE;
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"x", 1, NULL) == WP_OK);
    wp_action_request_quit(&ctx);
    ASSERT_TRUE(!ctx.quit_requested);  /* modified: the answer was Cancel */

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_save_quit_stays_when_the_save_did_not_land(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ctx_setup(&doc, &journal, &ctx, "Hello");
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"x", 1, NULL) == WP_OK);
    wp_action_request_quit_after_save(&ctx);
    ASSERT_TRUE(!ctx.quit_requested);

    wp_document_mark_saved(&doc);       /* what a save that landed does */
    wp_action_request_quit_after_save(&ctx);
    ASSERT_TRUE(ctx.quit_requested);

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_replace_document_resets_the_journal(void)
{
    wp_document doc, fresh;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Old");
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"x", 1, NULL) == WP_OK);
    ASSERT_TRUE(wp_undo_can_undo(&journal));

    build_doc_with_text(&fresh, "New");
    wp_action_replace_document(&ctx, &fresh);

    /* An Undo here used to replay "insert x" against the freed document. */
    ASSERT_TRUE(!wp_undo_can_undo(&journal));
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "New\n");

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_write_file_marks_saved_only_when_it_lands(void)
{
    static const char good[] = "build/test_actions_write_file.txt";
    static const char bad[] = "build/no-such-directory/x.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_bool exists = WP_FALSE;

    ctx_setup(&doc, &journal, &ctx, "Hello");
    wp_document_mark_modified(&doc);

    ASSERT_TRUE(wp_action_write_file(&ctx, bad, (const u8 *)"Hello\n", 6, WP_TRUE) != WP_OK);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    ASSERT_TRUE(wp_action_write_file(&ctx, good, (const u8 *)"Hello\n", 6, WP_FALSE) == WP_OK);
    ASSERT_TRUE(wp_document_is_modified(&doc));   /* an export, not a save */

    ASSERT_TRUE(wp_action_write_file(&ctx, good, (const u8 *)"Hello\n", 6, WP_TRUE) == WP_OK);
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    ASSERT_TRUE(plat_file_exists(good, &exists) == WP_OK && exists);
    plat_file_delete(good);

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_align_marks_the_document_modified(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ctx_setup(&doc, &journal, &ctx, "Hello");
    /* format_txt_import gives every paragraph the default style; the
       bare fixture leaves handle 0, which Align skips as unstyled. */
    wp_paragraph_pstyle_set(wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0),
                            doc.default_pstyle);

    /* The host dialog keeps the current choice: the same alignment
       again is not a change. */
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_ALIGN)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    /* The dialog defaults to ctx.align, so this picks Center. */
    ctx.align = WP_ALIGN_CENTER;
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_ALIGN)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    ctx_teardown(&doc, &journal, &ctx);
}

/* Cut deletes through wp_edit_delete_selection, which was written for
   text. A document with a picture in it must still come out of Cut
   empty, and one Undo must bring every paragraph back -- the picture
   included, since the clipboard only ever holds the text. */
void test_actions_cut_with_an_image_paragraph(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_image_desc desc;
    wp_pos pos;
    char text[64];
    u32 before;

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    memset(&desc, 0, sizeof(desc));
    desc.width_px = 8;
    desc.height_px = 8;
    desc.display_width_twips = 120;
    desc.display_height_twips = 120;
    desc.palette_count = 2;
    desc.palette[1][0] = desc.palette[1][1] = desc.palette[1][2] = 255;
    pos.section = 0; pos.paragraph = 0; pos.run = 0; pos.offset = 5;
    ASSERT_TRUE(wp_edit_insert_image(&doc, &journal, pos, &desc) == WP_OK);
    before = wp_document_section_get(&doc, 0)->para_count;
    ASSERT_EQ_U32(before, 3);   /* "Hello", the picture, " World" */

    select_all_vi(&ctx);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(wp_document_section_get(&doc, 0)->para_count, 1);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\n");

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(wp_document_section_get(&doc, 0)->para_count, before);
    ASSERT_TRUE(wp_section_paragraph_get(wp_document_section_get(&doc, 0), 1)->kind ==
                (u8)WP_PARA_IMAGE);

    ctx_teardown(&doc, &journal, &ctx);
}

/* ---- The clipboard works on the selection ------------------------ */

static void clipboard_text(char *out, u32 cap)
{
    u32 len = 0;

    ASSERT_TRUE(plat_clipboard_get_text((u8 *)out, cap - 1, &len) == WP_OK);
    out[len] = '\0';
}

void test_actions_copy_takes_only_the_selection(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    select_vi_visual(&ctx, 0, 5);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_COPY)->handler(&ctx) == WP_OK);
    clipboard_text(text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello");
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello World\n");
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    /* Copy leaves the selection standing. */
    ASSERT_EQ_U32(ctx.km.vi.mode, (u32)WP_VIMODE_VISUAL);

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_cut_takes_only_the_selection(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    select_vi_visual(&ctx, 6, 11);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    clipboard_text(text, sizeof(text));
    ASSERT_EQ_STR(text, "World");
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello \n");
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->offset, 6);
    /* Cut consumed the selection: back in Normal mode, as after `d`. */
    ASSERT_EQ_U32(ctx.km.vi.mode, (u32)WP_VIMODE_NORMAL);

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello World\n");

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_paste_replaces_the_selection(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    ASSERT_TRUE(plat_clipboard_set_text((const u8 *)"Big", 3) == WP_OK);
    select_vi_visual(&ctx, 0, 5);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_PASTE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Big World\n");
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->offset, 3);
    ASSERT_EQ_U32(ctx.km.vi.mode, (u32)WP_VIMODE_NORMAL);

    /* The removal and the insertion are one undo step. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello World\n");

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_copy_and_cut_with_nothing_selected_do_nothing(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Hello");
    ASSERT_TRUE(plat_clipboard_set_text((const u8 *)"keep", 4) == WP_OK);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_COPY)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    clipboard_text(text, sizeof(text));
    ASSERT_EQ_STR(text, "keep");
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Hello\n");
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    ctx_teardown(&doc, &journal, &ctx);
}

/* Visual Line selects paragraphs with their breaks, so what is cut can
   be pasted back as the same lines: the '\n' rides along. */
void test_actions_cut_in_visual_line_takes_whole_paragraphs(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup_imported(&doc, &journal, &ctx, "One\nTwo\nThree\n");
    ctx.km.vi.mode = (u8)WP_VIMODE_VISUAL_LINE;
    ctx.km.vi.visual.anchor.section = 0;
    ctx.km.vi.visual.anchor.paragraph = 1;
    ctx.km.vi.visual.anchor.run = 0;
    ctx.km.vi.visual.anchor.offset = 1;
    ctx.km.vi.visual.caret = ctx.km.vi.visual.anchor;
    ctx.km.vi.cursor = ctx.km.vi.visual.caret;

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_CUT)->handler(&ctx) == WP_OK);
    clipboard_text(text, sizeof(text));
    ASSERT_EQ_STR(text, "Two\n");
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "One\nThree\n");
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->paragraph, 1);
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->offset, 0);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_PASTE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "One\nTwo\nThree\n");

    ctx_teardown(&doc, &journal, &ctx);
}

/* ---- The shared file flow ----------------------------------------- */

static u32 g_pick_calls;
static const char *g_pick_path;

static wp_bool pick_gives(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    (void)ctx; (void)save;
    g_pick_calls++;
    if (strlen(g_pick_path) >= cap) return WP_FALSE;
    strcpy(out, g_pick_path);
    return WP_TRUE;
}

static wp_bool pick_cancels(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    (void)ctx; (void)save; (void)out; (void)cap;
    g_pick_calls++;
    return WP_FALSE;
}

static void read_whole_file(const char *path, char *out, u32 cap)
{
    plat_file *f;
    u32 n = 0;

    ASSERT_TRUE(plat_file_open(path, PLAT_FILE_READ, &f) == WP_OK);
    ASSERT_TRUE(plat_file_read(f, (u8 *)out, cap - 1, &n) == WP_OK);
    plat_file_close(f);
    out[n] = '\0';
}

void test_actions_save_file_picks_the_format_by_extension_and_remembers(void)
{
    static const char txt[] = "build/test_actions_doc.txt";
    static const char rtf[] = "build/test_actions_doc.rtf";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char back[256];

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "");

    ASSERT_TRUE(wp_action_save_file(&ctx, txt, NULL) == WP_OK);
    read_whole_file(txt, back, sizeof(back));
    ASSERT_EQ_STR(back, "Hello World\n");
    ASSERT_EQ_STR(ctx.doc_path, txt);
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "test_actions_doc.txt");
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    ASSERT_TRUE(wp_action_save_file(&ctx, rtf, NULL) == WP_OK);
    read_whole_file(rtf, back, sizeof(back));
    ASSERT_TRUE(strncmp(back, "{\\rtf", 5) == 0);
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "test_actions_doc.rtf");

    ctx_teardown(&doc, &journal, &ctx);
}

/* Save streams the file (gap analysis step 4): a 24 KB document saves
   when no block near its size can be had, as on a 1MB Mega STE whose
   free memory the document has taken. It used to build the whole file
   in one block first. */
void test_actions_save_needs_no_block_the_size_of_the_file(void)
{
    static const char txt[] = "build/test_actions_big.txt";
    static const char md[] = "build/test_actions_big.md";
    static const char rtf[] = "build/test_actions_big.rtf";
    static char text[24 * 1024 + 1];
    static u8 want[64 * 1024];
    static char back[64 * 1024];
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    u32 i, n = 0;
    wp_status st_txt, st_md, st_rtf;

    for (i = 0; i < sizeof(text) - 1; i++) text[i] = (char)((i % 64u == 63u) ? '\n' : 'a' + (char)(i % 26u));
    text[sizeof(text) - 1] = '\0';
    ctx_setup_imported(&doc, &journal, &ctx, text);

    /* The cap is lifted before anything is asserted, so a failure here
       cannot leave it on for the tests after this one. */
    mem_host_max_block(4096);
    st_txt = wp_action_save_file(&ctx, txt, NULL);
    st_md = wp_action_save_file(&ctx, md, NULL);
    st_rtf = wp_action_save_file(&ctx, rtf, NULL);
    mem_host_max_block(0);
    ASSERT_TRUE(st_txt == WP_OK);
    ASSERT_TRUE(st_md == WP_OK);
    ASSERT_TRUE(st_rtf == WP_OK);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    read_whole_file(txt, back, sizeof(back));
    ASSERT_EQ_STR(back, text);
    read_whole_file(rtf, back, sizeof(back));
    ASSERT_TRUE(format_rtf_export(&doc, want, sizeof(want) - 1, &n) == WP_OK);
    want[n] = 0;
    ASSERT_EQ_U32((u32)strlen(back), n);
    ASSERT_TRUE(memcmp(back, want, n) == 0);

    ctx_teardown(&doc, &journal, &ctx);
}

/* M21 T21.1: the title's unsaved marker, from the one helper every port
   builds its title with. */
void test_actions_title_name_marks_unsaved_work(void)
{
    static const char txt[] = "build/test_actions_title.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char t[64];
    char tiny[4];

    ctx_setup(&doc, &journal, &ctx, "Hello");
    wp_document_mark_saved(&doc);
    wp_action_title_name(&ctx, t, sizeof(t));
    ASSERT_EQ_STR(t, "");                          /* untouched, no file */

    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"X", 1, NULL) == WP_OK);
    wp_action_title_name(&ctx, t, sizeof(t));
    ASSERT_EQ_STR(t, "*Untitled");                 /* changed, no file yet */

    ASSERT_TRUE(wp_action_save_file(&ctx, txt, NULL) == WP_OK);
    wp_action_title_name(&ctx, t, sizeof(t));
    ASSERT_EQ_STR(t, "test_actions_title.txt");    /* saved: no marker */

    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"Y", 1, NULL) == WP_OK);
    wp_action_title_name(&ctx, t, sizeof(t));
    ASSERT_EQ_STR(t, "*test_actions_title.txt");   /* typed again */

    wp_action_title_name(&ctx, tiny, sizeof(tiny));
    ASSERT_EQ_STR(tiny, "*te");                    /* truncated, terminated */

    ctx_teardown(&doc, &journal, &ctx);
}

/* M21 T21.2: Save writes beside the document and renames over it, so a
   write that fails leaves the last good copy whole. The failure is made
   by putting a non-empty folder where the temporary file would go. */
static wp_bool file_there(const char *path)
{
    wp_bool e = WP_FALSE;
    (void)plat_file_exists(path, &e);
    return e;
}

void test_actions_safe_save_replaces_whole_and_leaves_nothing(void)
{
    static const char doc_path[] = "build/safesave/NOTE.TXT";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char back[64];
    FILE *fp;

    (void)mkdir("build/safesave", 0777);
    (void)remove("build/safesave/RETROWP.$$$");
    fp = fopen("build/safesave/RETROWP.OLD", "w");   /* stale, from a crash */
    if (fp != NULL) { fputs("stale", fp); fclose(fp); }

    ctx_setup(&doc, &journal, &ctx, "First");
    ASSERT_TRUE(wp_action_save_file(&ctx, doc_path, NULL) == WP_OK);
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"Second ", 7, NULL) == WP_OK);
    ASSERT_TRUE(wp_action_save_file(&ctx, doc_path, NULL) == WP_OK);
    read_whole_file(doc_path, back, sizeof(back));
    ASSERT_EQ_STR(back, "Second First\n");
    ASSERT_TRUE(!file_there("build/safesave/RETROWP.$$$"));
    ASSERT_TRUE(!file_there("build/safesave/RETROWP.OLD"));
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    ctx_teardown(&doc, &journal, &ctx);
    (void)remove(doc_path);
}

void test_actions_safe_save_failure_keeps_the_old_copy(void)
{
    static const char doc_path[] = "build/safesave2/NOTE.TXT";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char back[64];
    FILE *fp;

    (void)mkdir("build/safesave2", 0777);
    ctx_setup(&doc, &journal, &ctx, "Good copy");
    ASSERT_TRUE(wp_action_save_file(&ctx, doc_path, NULL) == WP_OK);

    /* Block the temporary file: a folder of that name, not empty, so
       neither open-for-writing nor delete can clear it. */
    (void)mkdir("build/safesave2/RETROWP.$$$", 0777);
    fp = fopen("build/safesave2/RETROWP.$$$/KEEP", "w");
    if (fp != NULL) fclose(fp);

    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, wp_pos_doc_start(&doc),
                                    (const u8 *)"Lost ", 5, NULL) == WP_OK);
    ASSERT_TRUE(wp_action_save_file(&ctx, doc_path, NULL) != WP_OK);
    read_whole_file(doc_path, back, sizeof(back));
    ASSERT_EQ_STR(back, "Good copy\n");                /* untouched */
    ASSERT_TRUE(wp_document_is_modified(&doc));         /* not saved */
    ASSERT_TRUE(!file_there("build/safesave2/RETROWP.OLD"));

    (void)remove("build/safesave2/RETROWP.$$$/KEEP");
    (void)remove("build/safesave2/RETROWP.$$$");
    ASSERT_TRUE(wp_action_save_file(&ctx, doc_path, NULL) == WP_OK);
    read_whole_file(doc_path, back, sizeof(back));
    ASSERT_EQ_STR(back, "Lost Good copy\n");           /* and saves once it can */

    ctx_teardown(&doc, &journal, &ctx);
    (void)remove(doc_path);
}

void test_actions_save_goes_to_the_remembered_name_without_asking(void)
{
    static const char first[] = "build/test_actions_pick1.txt";
    static const char second[] = "build/test_actions_pick2.txt";
    static const char named[] = "build/test_actions_pick3.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_pos at;
    char back[64];

    ctx_setup(&doc, &journal, &ctx, "One");

    /* No name yet: Save asks. */
    g_pick_calls = 0;
    g_pick_path = first;
    ASSERT_TRUE(wp_action_file_save(&ctx, WP_FALSE, pick_gives, NULL) == WP_OK);
    ASSERT_EQ_U32(g_pick_calls, 1);
    ASSERT_EQ_STR(ctx.doc_path, first);

    /* With a name: Save writes there and asks nothing. */
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, *wp_keymap_cursor(&ctx), (const u8 *)"!", 1, &at) == WP_OK);
    ASSERT_TRUE(wp_action_file_save(&ctx, WP_FALSE, pick_cancels, NULL) == WP_OK);
    ASSERT_EQ_U32(g_pick_calls, 1);
    read_whole_file(first, back, sizeof(back));
    ASSERT_EQ_STR(back, "!One\n");
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    /* Save As always asks, and the answer becomes the name. */
    g_pick_path = second;
    ASSERT_TRUE(wp_action_file_save(&ctx, WP_TRUE, pick_gives, NULL) == WP_OK);
    ASSERT_EQ_U32(g_pick_calls, 2);
    ASSERT_EQ_STR(ctx.doc_path, second);

    /* A cancelled Save As changes nothing. */
    ASSERT_TRUE(wp_action_file_save(&ctx, WP_TRUE, pick_cancels, NULL) == WP_OK);
    ASSERT_EQ_STR(ctx.doc_path, second);

    /* ":w name" names the file itself, and that name sticks. */
    wp_keymap_set_pending_path((const u8 *)named, (u32)strlen(named));
    ASSERT_TRUE(wp_action_file_save(&ctx, WP_FALSE, pick_cancels, NULL) == WP_OK);
    ASSERT_EQ_STR(ctx.doc_path, named);
    read_whole_file(named, back, sizeof(back));
    ASSERT_EQ_STR(back, "!One\n");

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_load_file_reads_text_and_rtf_and_keeps_the_name(void)
{
    static const char txt[] = "build/test_actions_load.txt";
    static const char rtf[] = "build/test_actions_load.rtf";
    static const char md[] = "build/test_actions_load.md";
    static const char missing[] = "build/no-such-directory/x.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    /* Through the importer, so "Alpha" and "Beta" are two paragraphs
       (ctx_setup would keep the '\n' inside one run). */
    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");
    ASSERT_TRUE(wp_action_save_file(&ctx, txt, NULL) == WP_OK);
    ASSERT_TRUE(wp_action_save_file(&ctx, rtf, NULL) == WP_OK);
    ctx_teardown(&doc, &journal, &ctx);

    ctx_setup(&doc, &journal, &ctx, "Something else");
    ASSERT_TRUE(wp_action_load_file(&ctx, txt, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");
    ASSERT_EQ_STR(ctx.doc_path, txt);
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->paragraph, 0);
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->offset, 0);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    /* RTF by name: the exporter's own output reads back as the text. */
    ASSERT_TRUE(wp_action_load_file(&ctx, rtf, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");
    ASSERT_EQ_STR(ctx.doc_path, rtf);

    /* Markdown by name: paragraphs go out a blank line apart and come
       back as paragraphs. */
    ASSERT_TRUE(wp_action_save_file(&ctx, md, NULL) == WP_OK);
    read_whole_file(md, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\n\nBeta\n");
    ASSERT_TRUE(wp_action_load_file(&ctx, md, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");
    ASSERT_EQ_STR(ctx.doc_path, md);

    /* A file that cannot be opened leaves document and name alone. */
    ASSERT_TRUE(wp_action_load_file(&ctx, missing, NULL) != WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");
    ASSERT_EQ_STR(ctx.doc_path, md);

    ctx_teardown(&doc, &journal, &ctx);
}

/* A name with no extension -- a Mac's usual -- is RTF on Open when it
   opens with "{\\rtf", and Save keeps the format the document came in;
   a named file still goes by its name either way. */
void test_actions_load_file_without_extension_goes_by_content(void)
{
    static const char rtf[] = "build/test_actions_noext.rtf";
    static const char bare[] = "build/test_actions_noext";
    static const char txt[] = "build/test_actions_noext.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[512];
    FILE *f;

    ASSERT_TRUE(wp_path_has_extension("notes.rtf"));
    ASSERT_TRUE(wp_path_has_extension("C:\\DOCS\\NOTES.RTF"));
    ASSERT_TRUE(!wp_path_has_extension("Macintosh HD:Letters:Sheet"));
    ASSERT_TRUE(!wp_path_has_extension("Work:v1.2/Sheet"));   /* a dot in a folder's name */
    ASSERT_TRUE(!wp_path_has_extension(".profile"));
    ASSERT_TRUE(!wp_path_has_extension("Sheet."));

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");
    ASSERT_TRUE(wp_action_save_file(&ctx, rtf, NULL) == WP_OK);
    ctx_teardown(&doc, &journal, &ctx);
    read_whole_file(rtf, text, sizeof(text));
    f = fopen(bare, "wb");
    ASSERT_TRUE(f != NULL);
    if (f != NULL) { fputs(text, f); fclose(f); }
    f = fopen(txt, "wb");
    ASSERT_TRUE(f != NULL);
    if (f != NULL) { fputs(text, f); fclose(f); }

    ctx_setup(&doc, &journal, &ctx, "Something else");
    ASSERT_TRUE(wp_action_load_file(&ctx, bare, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");
    ASSERT_TRUE(ctx.doc_rtf);

    /* Saved back under its own name: still RTF. */
    ASSERT_TRUE(wp_action_save_file(&ctx, bare, NULL) == WP_OK);
    read_whole_file(bare, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "{\\rtf", 5) == 0);

    /* A .txt is text whatever it opens with, and a bare name saved from
       it is text too. */
    ASSERT_TRUE(wp_action_load_file(&ctx, txt, NULL) == WP_OK);
    ASSERT_TRUE(!ctx.doc_rtf);
    doc_text(&doc, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "{\\rtf", 5) == 0);
    ASSERT_TRUE(wp_action_save_file(&ctx, bare, NULL) == WP_OK);
    ASSERT_TRUE(!ctx.doc_rtf);

    ctx_teardown(&doc, &journal, &ctx);
    (void)remove(rtf);
    (void)remove(bare);
    (void)remove(txt);
}

const u8 *test_stw_sample(u32 *len);

/* Atari Works opens by content, and Save never writes over it: RetroWP
   does not write .STW, so LETTER.STW saves as LETTER.RTF beside it. */
void test_actions_load_file_opens_atari_works_and_saves_rtf_beside_it(void)
{
    static const char stw[] = "build/test_actions_aw.stw";
    static const char rtf[] = "build/test_actions_aw.rtf";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[256];
    u32 len;
    const u8 *sample = test_stw_sample(&len);
    FILE *f = fopen(stw, "wb");

    ASSERT_TRUE(f != NULL);
    if (f == NULL) return;
    fwrite(sample, 1, len, f);
    fclose(f);
    (void)remove(rtf);

    ctx_setup(&doc, &journal, &ctx, "Something else");
    ASSERT_TRUE(wp_action_load_file(&ctx, stw, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "Caf\xc3\xa9\tna", 8) == 0);
    ASSERT_EQ_STR(ctx.doc_path, rtf);
    ASSERT_TRUE(ctx.doc_rtf);
    ASSERT_TRUE(wp_action_save_file(&ctx, ctx.doc_path, NULL) == WP_OK);
    read_whole_file(rtf, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "{\\rtf1", 6) == 0);
    read_whole_file(stw, text, sizeof(text));
    ASSERT_TRUE(text[0] == '1' && text[1] == '1');   /* the original, untouched */

    /* Atari Works under an .RTF name: Save asks, rather than write the
       RTF over the original. */
    f = fopen(rtf, "wb");
    ASSERT_TRUE(f != NULL);
    if (f != NULL) {
        fwrite(sample, 1, len, f);
        fclose(f);
        ASSERT_TRUE(wp_action_load_file(&ctx, rtf, NULL) == WP_OK);
        ASSERT_EQ_STR(ctx.doc_path, "");
    }
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove(stw);
    (void)remove(rtf);
}

static wp_bool pick_merge_data(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    (void)ctx; (void)save;
    if (cap < 32) return WP_FALSE;
    strcpy(out, "build/test_actions_merge.csv");
    return WP_TRUE;
}

/* File > Mail Merge: the data file the machine's picker names, the
   document a copy a record with its fields filled -- now a new document
   with no file, so Save will ask rather than write over the template;
   and a document with no field is told so, the picker never shown. */
void test_actions_mail_merge(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[256];
    FILE *f = fopen("build/test_actions_merge.csv", "wb");

    ASSERT_TRUE(f != NULL);
    if (f == NULL) return;
    fputs("Name;Town\nAnn;Bath\nBob;Leeds\n", f);
    fclose(f);

    ctx_setup_imported(&doc, &journal, &ctx, "To \xc2\xabName\xc2\xbb of \xc2\xabTown\xc2\xbb\n");
    strcpy(ctx.doc_path, "build/template.rtf");
    ctx.pick_path = pick_merge_data;
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To Ann of Bath\nTo Bob of Leeds\n");
    ASSERT_EQ_STR(ctx.doc_path, "");
    ASSERT_TRUE(wp_document_is_modified(&doc));
    ctx_teardown(&doc, &journal, &ctx);

    ctx_setup_imported(&doc, &journal, &ctx, "Nothing to fill\n");
    ctx.pick_path = NULL;   /* would crash if it were reached */
    window_host_next_choice(1);   /* no fields: not a sheet of copies either */
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Nothing to fill\n");
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove("build/test_actions_merge.csv");
}

static wp_bool no_link(void) { return WP_FALSE; }
static wp_bool printer_off(void) { return WP_FALSE; }

static wp_bool file_exists(const char *path)
{
    plat_file *f;

    if (plat_file_open(path, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    plat_file_close(f);
    return WP_TRUE;
}

/* ODT and PDF through the real ODT gateway (the one test_convert.c
   drives), by way of the shared file flow this time: the extension
   alone chooses the route, the link is required and its absence is
   told, ODT is a save and PDF an export. */
void test_actions_odt_and_pdf_go_through_the_gateway(void)
{
    static const char odt[] = "build/test_actions_conv.odt";
    static const char pdf[] = "build/test_actions_conv.pdf";
    gateway_handle gw;
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_pos at;
    char text[64];

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");

    /* No link: told, nothing remembered. */
    ctx.ensure_offload = no_link;
    ASSERT_TRUE(wp_action_save_file(&ctx, odt, NULL) != WP_OK);
    ASSERT_EQ_STR(ctx.doc_path, "");

    ASSERT_TRUE(gateway_start_bin("offload/gateway/odt_gateway.py", NULL, &gw) == WP_OK);
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);
    ctx.ensure_offload = NULL;   /* the link as it stands */

    /* ODT: a save. The file is a ZIP container, the name sticks, the
       document is clean. */
    ASSERT_TRUE(wp_action_save_file(&ctx, odt, NULL) == WP_OK);
    read_whole_file(odt, text, sizeof(text));
    ASSERT_TRUE(text[0] == 'P' && text[1] == 'K');
    ASSERT_EQ_STR(ctx.doc_path, odt);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    /* PDF: an export. The document stays modified and keeps its name. */
    ASSERT_TRUE(wp_edit_insert_text(&doc, &journal, *wp_keymap_cursor(&ctx), (const u8 *)"!", 1, &at) == WP_OK);
    ASSERT_TRUE(wp_action_save_file(&ctx, pdf, NULL) == WP_OK);
    read_whole_file(pdf, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "%PDF", 4) == 0);
    ASSERT_EQ_STR(ctx.doc_path, odt);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    /* ODT back in: the text the gateway was sent. */
    ASSERT_TRUE(wp_action_load_file(&ctx, odt, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    offload_shutdown();
    gateway_stop(&gw);

    /* Link gone: an ODT open is refused and the document is untouched. */
    ASSERT_TRUE(wp_action_load_file(&ctx, odt, NULL) != WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\nBeta\n");

    ctx_teardown(&doc, &journal, &ctx);
}

static void copy_file(const char *from, const char *to)
{
    static char buf[32768];
    size_t n;
    FILE *in = fopen(from, "rb");
    FILE *out = fopen(to, "wb");

    ASSERT_TRUE(in != NULL && out != NULL);
    if (in == NULL || out == NULL) {
        if (in) fclose(in);
        if (out) fclose(out);
        return;
    }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
}

/* Word through the gateway by the shared file flow: a .docx by its name,
   and a .DOC by its content -- what an 8.3 disk calls a .docx -- while a
   Word 97-2003 .doc is told it can't be read. Save never writes over the
   Word file it opened: it goes to an .RTF beside it. Save As a .docx or
   .DOC name writes Word through the gateway, which reads back. */
void test_actions_word_files_open_through_the_gateway(void)
{
    static const char docx[] = "build/test_actions_word.docx";
    static const char doc8[] = "build/TESTWORD.DOC";
    static const char old[] = "build/test_actions_old.doc";
    static const char out_docx[] = "build/test_actions_out.docx";
    static const char out_doc8[] = "build/TESTOUT.DOC";
    static const u8 ole2[16] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
    gateway_handle gw;
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    static char text[2048];
    FILE *f;

    copy_file("host/tests/fixtures/sample_greek.docx", docx);
    copy_file("host/tests/fixtures/sample_greek.docx", doc8);
    f = fopen(old, "wb");
    ASSERT_TRUE(f != NULL);
    if (f == NULL) return;
    fwrite(ole2, 1, sizeof(ole2), f);
    fclose(f);
    (void)remove("build/test_actions_word.rtf");
    (void)remove("build/TESTWORD.RTF");

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\n");

    /* No link: told, the document untouched, for both names. */
    ctx.ensure_offload = no_link;
    ASSERT_TRUE(wp_action_load_file(&ctx, docx, NULL) != WP_OK);
    ASSERT_TRUE(wp_action_load_file(&ctx, doc8, NULL) != WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\n");

    /* Word 97-2003: refused before any link is asked for. */
    ASSERT_TRUE(wp_action_load_file(&ctx, old, NULL) != WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Alpha\n");

    ASSERT_TRUE(gateway_start_bin("offload/gateway/odt_gateway.py", NULL, &gw) == WP_OK);
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);
    ctx.ensure_offload = NULL;

    ASSERT_TRUE(wp_action_load_file(&ctx, docx, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "\xce\x9a\xce\xb1\xce\xbb", 6) == 0);   /* "Καλ" */
    ASSERT_EQ_STR(ctx.doc_path, "build/test_actions_word.rtf");
    ASSERT_TRUE(ctx.doc_rtf);
    ASSERT_TRUE(wp_action_save_file(&ctx, ctx.doc_path, NULL) == WP_OK);
    read_whole_file("build/test_actions_word.rtf", text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "{\\rtf1", 6) == 0);
    read_whole_file(docx, text, sizeof(text));
    ASSERT_TRUE(text[0] == 'P' && text[1] == 'K');   /* the Word file, untouched */

    /* Saved under a Word name, it is Word -- .docx and an 8.3 .DOC alike
       -- and reads back with its Greek. */
    (void)remove(out_docx);
    (void)remove(out_doc8);
    ASSERT_TRUE(wp_action_save_file(&ctx, out_docx, NULL) == WP_OK);
    ASSERT_EQ_STR(ctx.doc_path, out_docx);
    read_whole_file(out_docx, text, sizeof(text));
    ASSERT_TRUE(text[0] == 'P' && text[1] == 'K');
    ASSERT_TRUE(wp_action_save_file(&ctx, out_doc8, NULL) == WP_OK);
    read_whole_file(out_doc8, text, sizeof(text));
    ASSERT_TRUE(text[0] == 'P' && text[1] == 'K');
    ASSERT_TRUE(wp_action_load_file(&ctx, out_doc8, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "\xce\x9a\xce\xb1\xce\xbb", 6) == 0);   /* "Καλ" */
    ASSERT_EQ_STR(ctx.doc_path, "build/TESTOUT.RTF");

    ASSERT_TRUE(wp_action_load_file(&ctx, doc8, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "\xce\x9a\xce\xb1\xce\xbb", 6) == 0);
    ASSERT_EQ_STR(ctx.doc_path, "build/TESTWORD.RTF");

    offload_shutdown();
    gateway_stop(&gw);
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove(docx);
    (void)remove(doc8);
    (void)remove(old);
    (void)remove(out_docx);
    (void)remove(out_doc8);
    (void)remove("build/TESTOUT.RTF");
    (void)remove("build/test_actions_word.rtf");
    (void)remove("build/TESTWORD.RTF");
}

void test_actions_file_open_asks_picks_and_a_new_document_forgets_the_name(void)
{
    static const char txt[] = "build/test_actions_open.txt";
    wp_document doc, fresh;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup(&doc, &journal, &ctx, "Saved");
    ASSERT_TRUE(wp_action_save_file(&ctx, txt, NULL) == WP_OK);
    ctx_teardown(&doc, &journal, &ctx);

    ctx_setup(&doc, &journal, &ctx, "Current");
    g_pick_calls = 0;
    g_pick_path = txt;

    /* Cancelled at the picker: nothing changes. */
    ASSERT_TRUE(wp_action_file_open(&ctx, pick_cancels, NULL) == WP_OK);
    ASSERT_EQ_U32(g_pick_calls, 1);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Current\n");
    ASSERT_EQ_STR(ctx.doc_path, "");

    ASSERT_TRUE(wp_action_file_open(&ctx, pick_gives, NULL) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Saved\n");
    ASSERT_EQ_STR(ctx.doc_path, txt);

    /* New: no file, so the next Save must ask rather than overwrite. */
    ASSERT_TRUE(format_txt_import((const u8 *)"", 0, &fresh) == WP_OK);
    wp_action_replace_document(&ctx, &fresh);
    ASSERT_EQ_STR(ctx.doc_path, "");
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "");

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_document_name_is_the_last_path_component(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ctx_setup(&doc, &journal, &ctx, "x");
    wp_action_remember_path(&ctx, "C:\\DOCS\\LETTER.TXT");
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "LETTER.TXT");
    wp_action_remember_path(&ctx, "Work:Docs/letter.rtf");
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "letter.rtf");
    wp_action_remember_path(&ctx, "Macintosh HD:letter");
    ASSERT_EQ_STR(wp_action_document_name(&ctx), "letter");
    ASSERT_TRUE(wp_path_ends_with_ci("notes.rtf", ".RTF"));
    ASSERT_TRUE(wp_path_ends_with_ci("NOTES.RTF", ".rtf"));
    ASSERT_TRUE(!wp_path_ends_with_ci("notes.txt", ".RTF"));
    ASSERT_TRUE(!wp_path_ends_with_ci("rtf", ".RTF"));
    ctx_teardown(&doc, &journal, &ctx);
}

/* ---- Paragraph formatting and the ruler bar -------------------------- */

static const wp_para_style *caret_pstyle(wp_app_ctx *ctx, u32 pi)
{
    wp_paragraph *p = wp_section_paragraph_get(wp_document_section_get(ctx->doc, 0), pi);
    return wp_document_pstyle_get(ctx->doc, p->style);
}

void test_actions_paragraph_buttons_change_the_caret_paragraph(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    ctx_setup_imported(&doc, &journal, &ctx, "One\nTwo\n");
    wp_keymap_cursor(&ctx)->paragraph = 1;
    wp_keymap_cursor(&ctx)->offset = 0;

    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_JUSTIFY)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 1)->align, (u32)WP_ALIGN_JUSTIFY);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->align, (u32)WP_ALIGN_LEFT);   /* only the caret's */
    ASSERT_TRUE(wp_document_is_modified(&doc));

    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_DOUBLE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 1)->line_spacing, 480);
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_SINGLE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 1)->line_spacing, 0);

    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_INDENT_MORE)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_INDENT_MORE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 1)->indent_left, 1440);
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_INDENT_LESS)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_INDENT_LESS)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_INDENT_LESS)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 1)->indent_left, 0);           /* never past the margin */

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_toggle_tab_adds_snaps_and_removes(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_para_style *ps;

    ctx_setup_imported(&doc, &journal, &ctx, "x\n");
    ASSERT_TRUE(wp_action_toggle_tab(&ctx, 2950) == WP_OK);        /* snaps to 2880 */
    ASSERT_TRUE(wp_action_toggle_tab(&ctx, 1000) == WP_OK);        /* snaps to 1080, sorted first */
    ps = caret_pstyle(&ctx, 0);
    ASSERT_EQ_U32(ps->tab_count, 2);
    ASSERT_EQ_U32((u32)ps->tab_pos[0], 1080);
    ASSERT_EQ_U32((u32)ps->tab_pos[1], 2880);
    ASSERT_TRUE(wp_action_toggle_tab(&ctx, 2900) == WP_OK);        /* near 2880: removes it */
    ps = caret_pstyle(&ctx, 0);
    ASSERT_EQ_U32(ps->tab_count, 1);
    ASSERT_EQ_U32((u32)ps->tab_pos[0], 1080);

    ctx_teardown(&doc, &journal, &ctx);
}

static i32 half(i32 v) { return v / 2; }       /* 1 px = 2 twips, for the bar tests */
static i32 twice(i32 v) { return v * 2; }

void test_rulerbar_hit_test_finds_buttons_gaps_and_the_ruler(void)
{
    wp_rulerbar rb;
    wp_rulerbar_hit hit;

    rb.x = 10; rb.y = 20; rb.w = 700;   /* room for every button and its half-button gaps */
    rb.button_w = 20; rb.button_h = 18; rb.icon_rows = 16; rb.scale_h = 12;
    rb.origin_x = 16;
    rb.twips_to_x = half;
    rb.x_to_twips = twice;
    rb.colors = 2;
    rb.scale = 1; rb.bevel = WP_FALSE;
    ASSERT_EQ_U32((u32)wp_rulerbar_height(&rb), 18 + 2 + 12);

    ASSERT_TRUE(wp_rulerbar_hit_test(&rb, 10, 25, &hit));               /* first button: New */
    ASSERT_TRUE(hit.kind == WP_RULERBAR_BUTTON && hit.action == WP_ACT_FILE_NEW);
    ASSERT_TRUE(!wp_rulerbar_hit_test(&rb, 72, 25, &hit));              /* the gap after Save (70..80) */
    ASSERT_TRUE(wp_rulerbar_hit_test(&rb, 85, 25, &hit));               /* Cut, after the gap */
    ASSERT_TRUE(hit.kind == WP_RULERBAR_BUTTON && hit.action == WP_ACT_EDIT_CUT);
    ASSERT_TRUE(!wp_rulerbar_hit_test(&rb, 72, 5, &hit));               /* above the bar */
    ASSERT_TRUE(wp_rulerbar_hit_test(&rb, 116, 45, &hit));              /* the ruler, 100 px in */
    ASSERT_TRUE(hit.kind == WP_RULERBAR_RULER);
    ASSERT_EQ_U32((u32)hit.twips, 200);

    ASSERT_TRUE(wp_rulerbar_has_action(WP_ACT_PARA_JUSTIFY));
    ASSERT_TRUE(!wp_rulerbar_has_action(WP_ACT_TOOLS_CHAT));
}

void test_rulerbar_signature_follows_what_the_bar_shows(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_rulerbar rb;
    u32 a, b;

    ctx_setup_imported(&doc, &journal, &ctx, "x\n");
    rb.x = 0; rb.y = 0; rb.w = 600; rb.button_w = 20; rb.button_h = 18;
    rb.icon_rows = 16; rb.scale_h = 12; rb.origin_x = 0;
    rb.twips_to_x = half; rb.x_to_twips = twice; rb.colors = 2; rb.scale = 1; rb.bevel = WP_FALSE;

    a = wp_rulerbar_signature(&rb, &ctx);
    ASSERT_EQ_U32(wp_rulerbar_signature(&rb, &ctx), a);                 /* stable */
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_CENTER)->handler(&ctx) == WP_OK);
    b = wp_rulerbar_signature(&rb, &ctx);
    ASSERT_TRUE(b != a);                                                /* alignment shows */
    ASSERT_TRUE(wp_action_toggle_tab(&ctx, 1440) == WP_OK);
    ASSERT_TRUE(wp_rulerbar_signature(&rb, &ctx) != b);                 /* so do tabs */
    ctx.style_flags = (u16)WP_STYLE_BOLD;
    ASSERT_TRUE(wp_rulerbar_signature(&rb, &ctx) != b);                 /* and bold */

    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_page_break_splits_and_undo_merges(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup_imported(&doc, &journal, &ctx, "Chapter one ends. Chapter two\n");
    wp_keymap_cursor(&ctx)->paragraph = 0;
    wp_keymap_cursor(&ctx)->run = 0;
    wp_keymap_cursor(&ctx)->offset = 18;   /* before "Chapter two" */

    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_PAGE_BREAK)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].para_count, 2);
    ASSERT_TRUE(!caret_pstyle(&ctx, 0)->page_break_before);
    ASSERT_TRUE(caret_pstyle(&ctx, 1)->page_break_before);
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->paragraph, 1);

    /* Enter at the end of the breaking paragraph: the new one does not break. */
    ASSERT_TRUE(wp_edit_split_paragraph(&doc, &journal, *wp_keymap_cursor(&ctx), NULL) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].para_count, 3);
    ASSERT_TRUE(caret_pstyle(&ctx, 1)->page_break_before);
    ASSERT_TRUE(!caret_pstyle(&ctx, 2)->page_break_before);

    /* At a paragraph's start the button toggles that paragraph's break. */
    wp_keymap_cursor(&ctx)->paragraph = 1;
    wp_keymap_cursor(&ctx)->run = 0;
    wp_keymap_cursor(&ctx)->offset = 0;
    ASSERT_TRUE(wp_action_find(WP_ACT_PARA_PAGE_BREAK)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].para_count, 3);
    ASSERT_TRUE(!caret_pstyle(&ctx, 1)->page_break_before);

    /* Undo the splits: one paragraph again, the text whole. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].para_count, 1);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Chapter one ends. Chapter two\n");

    ctx_teardown(&doc, &journal, &ctx);
}

static wp_key_event key_char(u32 cp)
{
    wp_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.codepoint = cp;
    return ev;
}

static wp_key_event key_special(wp_special_key k)
{
    wp_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.special = (u16)k;
    return ev;
}

void test_actions_header_prompt_types_edits_and_sets(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char status[96];
    wp_vi_status_view view;
    const char *typed = "Title|#x";
    u32 i;

    ctx_setup_imported(&doc, &journal, &ctx, "Body\n");
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_HEADER)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.prompt.active);

    /* Every key goes to the prompt, none to the document. */
    for (i = 0; typed[i] != '\0'; i++) (void)wp_keymap_feed_key(&ctx, key_char((u8)typed[i]), 0);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    wp_keymap_get_status_view(&ctx, status, sizeof(status), &view);
    ASSERT_TRUE(view.mode_label_len > 0);
    ASSERT_TRUE(strstr(status, "Title|#_") != NULL);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_TRUE(!ctx.prompt.active);
    ASSERT_EQ_U32(doc.sections[0].header.length, 7);
    ASSERT_TRUE(memcmp(wp_strpool_get(&doc.strings, doc.sections[0].header), "Title|#", 7) == 0);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    /* Escape leaves it as it was; the prompt starts from the current text. */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_HEADER)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.prompt.len, 7);
    (void)wp_keymap_feed_key(&ctx, key_char('Z'), 0);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ESCAPE), 0);
    ASSERT_EQ_U32(doc.sections[0].header.length, 7);

    ctx_teardown(&doc, &journal, &ctx);
}

/* -- Typefaces and the input style ------------------------------------ */

static void type_key(wp_app_ctx *ctx, wp_key_event ev)
{
    wp_pos before = *wp_keymap_cursor(ctx);
    wp_keymap_outcome o = wp_keymap_feed_key(ctx, ev, 0);
    wp_action_after_key(ctx, before, o.inserted_char);
}

static const wp_char_style *run_style(wp_document *doc, u16 ri)
{
    wp_paragraph *p = wp_section_paragraph_get(wp_document_section_get(doc, 0), 0);
    return (ri < p->run_count) ? wp_document_cstyle_get(doc, p->runs[ri].style) : NULL;
}

void test_actions_font_restyles_the_selection_as_one_step(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_font times;

    ctx_setup(&doc, &journal, &ctx, "Hello World");
    /* The host's faces are Helvetica, Times and Courier, and its dialog
       picks the default -- which is the current font, found among them
       whatever its case. */
    ASSERT_TRUE(wp_document_font_find_or_add(&doc, (const u8 *)"times", 5, WP_FAMILY_ROMAN, &times) == WP_OK);
    ctx.current_font = times;
    select_vi_visual(&ctx, 0, 5);

    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_FONT)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(run_style(&doc, 0)->font, times);
    ASSERT_EQ_U32(run_style(&doc, 1)->font, 0);          /* " World": not selected */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(run_style(&doc, 0)->font, 0);
    ctx_teardown(&doc, &journal, &ctx);
}

void test_actions_typed_text_keeps_its_neighbours_style_unless_armed(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_font courier;

    ctx_setup(&doc, &journal, &ctx, "Hello");
    ASSERT_TRUE(wp_document_font_find_or_add(&doc, (const u8 *)"Courier", 7, WP_FAMILY_MODERN, &courier) == WP_OK);

    /* Not armed: an input style left over from somewhere else does not
       restamp what is typed -- it takes the text's own style. */
    ctx.current_font = courier;
    ctx.style_flags = WP_STYLE_BOLD;
    type_key(&ctx, key_char('i'));                       /* vi: Insert */
    type_key(&ctx, key_char('a'));
    ASSERT_EQ_U32(run_style(&doc, 0)->font, 0);
    ASSERT_EQ_U32(run_style(&doc, 0)->flags, 0);

    /* Bold with nothing selected arms it at the caret: what is typed
       there is bold (and in the input face), and stays so while typing
       goes on from the same place. */
    ctx.current_font = courier;
    ctx.style_flags = 0;
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_BOLD)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.input_armed);
    type_key(&ctx, key_char('b'));
    type_key(&ctx, key_char('c'));
    {
        wp_pos at = *wp_keymap_cursor(&ctx);
        const wp_char_style *cs = run_style(&doc, (u16)at.run);
        ASSERT_TRUE(cs != NULL && (cs->flags & WP_STYLE_BOLD) != 0);
        ASSERT_EQ_U32(cs->font, courier);
        /* Only what was typed: 'b' lengthened the 'a' typed before it
           (wp_edit_type_text) and was split off before it was restyled. */
        ASSERT_EQ_U32(at.offset, 2);
        cs = run_style(&doc, (u16)(at.run - 1u));
        ASSERT_TRUE(at.run > 0 && cs != NULL && cs->flags == 0 && cs->font == 0);
    }

    /* Moving the caret disarms it and reads the style at the new place
       back: the start of the document is plain, default-face text. */
    type_key(&ctx, key_special(WP_KEY_ESCAPE));
    type_key(&ctx, key_char('0'));
    ASSERT_TRUE(!ctx.input_armed);
    ASSERT_EQ_U32(ctx.style_flags, 0);
    ASSERT_EQ_U32(ctx.current_font, 0);
    ctx_teardown(&doc, &journal, &ctx);
}

void test_rulerbar_has_font_and_size(void)
{
    ASSERT_TRUE(wp_rulerbar_has_action(WP_ACT_FORMAT_FONT));
    ASSERT_TRUE(wp_rulerbar_has_action(WP_ACT_FORMAT_SIZE));
}

/* From 16 colours the bar is a grey panel of raised buttons, with a
   pressed one sunk; below, the flat black-on-white it always was -- no
   grey face at all, since four colours have none to give. */
void test_rulerbar_panel_look_follows_the_colour_count(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_rulerbar rb;
    u32 sig2;

    ctx_setup_imported(&doc, &journal, &ctx, "x\n");
    rb.x = 0; rb.y = 0; rb.w = 640; rb.button_w = 22; rb.button_h = 20;
    rb.icon_rows = 16; rb.scale_h = 12; rb.origin_x = 0;
    rb.twips_to_x = half; rb.x_to_twips = twice; rb.scale = 1; rb.bevel = WP_FALSE;

    rb.colors = 4;
    draw_host_reset_fills();
    wp_rulerbar_paint(NULL, NULL, 0, &rb, &ctx);
    ASSERT_EQ_U32(draw_host_grey_fills(0xC0), 0);
    ASSERT_EQ_U32(draw_host_grey_fills(0xE0), 0);
    sig2 = wp_rulerbar_signature(&rb, &ctx);

    rb.colors = 256;
    draw_host_reset_fills();
    wp_rulerbar_paint(NULL, NULL, 0, &rb, &ctx);
    ASSERT_EQ_U32(draw_host_grey_fills(0xC0), 1);       /* the panel, once */
    ASSERT_TRUE(draw_host_grey_fills(0x80) > 20);       /* every button's shadow */
    ASSERT_EQ_U32(draw_host_grey_fills(0xE0), 2);       /* the two pressed: Align Left, Single */
    /* One blit per icon, not a fill per run -- and every button: at 22
       pixels on 640 the gaps close so all 29 fit (638 pixels) -- and, in
       colour, one more for each of the 14 icons whose inside is filled
       (rulerbar.c's g_colours). */
    ASSERT_EQ_U32(draw_host_mono_calls(), 29 + 14);
    ASSERT_TRUE(wp_rulerbar_signature(&rb, &ctx) != sig2);   /* a repaint when it changes */

    ctx_teardown(&doc, &journal, &ctx);
}

/* Dragging the ruler's markers. The bar here is 1 px = 2 twips, the
   strip from y 20 to 31 (upper half the first-line marker's), and the
   column 9360 twips wide, so the right indent marker starts at x 4680. */
static void drag_bar(wp_rulerbar *rb)
{
    rb->x = 0; rb->y = 0; rb->w = 640; rb->button_w = 20; rb->button_h = 18;
    rb->icon_rows = 16; rb->scale_h = 12; rb->origin_x = 0;
    rb->twips_to_x = half; rb->x_to_twips = twice; rb->colors = 2; rb->scale = 1; rb->bevel = WP_FALSE;
}

static void drag(wp_app_ctx *ctx, const wp_rulerbar *rb, i32 x0, i32 y0, i32 x1, i32 y1)
{
    wp_rulerbar_drag d;
    ASSERT_TRUE(wp_rulerbar_drag_begin(rb, ctx, x0, y0, &d));
    (void)wp_rulerbar_drag_move(rb, &d, (x0 + x1) / 2, (y0 + y1) / 2);
    (void)wp_rulerbar_drag_move(rb, &d, x1, y1);
    ASSERT_TRUE(wp_rulerbar_drag_end(ctx, &d) == WP_OK);
}

void test_rulerbar_dragging_indents(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_rulerbar rb;
    wp_rulerbar_drag d;

    ctx_setup_imported(&doc, &journal, &ctx, "x\n");
    drag_bar(&rb);

    /* The left indent (lower half) to an inch: the first line stays at
       the margin, so it hangs. Snapped: 724 px is 1448 twips, an inch. */
    drag(&ctx, &rb, 0, 29, 724, 29);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 0)->indent_left, 1440);
    ASSERT_TRUE(caret_pstyle(&ctx, 0)->indent_first == -1440);

    /* The first-line marker (upper half, still at the margin) to 1.5 in. */
    drag(&ctx, &rb, 0, 21, 1080, 21);
    ASSERT_TRUE(caret_pstyle(&ctx, 0)->indent_first == 720);

    /* The right indent in by an inch. */
    drag(&ctx, &rb, 4680, 29, 3960, 29);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 0)->indent_right, 1440);

    /* Pulled off the ruler, an indent stays on it. */
    drag(&ctx, &rb, 3960, 29, 3240, 200);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 0)->indent_right, 2880);

    /* Off the strip is no drag at all. */
    ASSERT_TRUE(!wp_rulerbar_drag_begin(&rb, &ctx, 100, 5, &d));
    ctx_teardown(&doc, &journal, &ctx);
}

void test_rulerbar_dragging_tabs(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_rulerbar rb;
    wp_rulerbar_drag d;

    ctx_setup_imported(&doc, &journal, &ctx, "x\n");
    drag_bar(&rb);

    /* A click with no movement sets a stop, as a click always did. */
    ASSERT_TRUE(wp_rulerbar_drag_begin(&rb, &ctx, 720, 29, &d));
    ASSERT_TRUE(!wp_rulerbar_drag_move(&rb, &d, 721, 29));          /* a wobble */
    ASSERT_TRUE(wp_rulerbar_drag_end(&ctx, &d) == WP_OK);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->tab_count, 1);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 0)->tab_pos[0], 1440);

    /* Dragged along, it moves; its kind goes with it. */
    drag(&ctx, &rb, 720, 29, 1440, 29);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->tab_count, 1);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 0)->tab_pos[0], 2880);

    /* Dragged off the ruler, it goes. */
    drag(&ctx, &rb, 1440, 29, 1500, 120);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->tab_count, 0);

    /* A drag on bare ruler sets a stop where it is let go. */
    drag(&ctx, &rb, 300, 29, 900, 29);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->tab_count, 1);
    ASSERT_EQ_U32((u32)caret_pstyle(&ctx, 0)->tab_pos[0], 1800);
    ctx_teardown(&doc, &journal, &ctx);
}

/* With sections, Header edits the caret's section and the ones after it
   that shared its text -- not the sections before, and not a later one
   with a header of its own. */
void test_actions_header_follows_the_caret_section(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    u32 si, pi, k;
    wp_span shared, own;
    wp_span span;
    u16 ri;

    ctx_setup_imported(&doc, &journal, &ctx, "first\n");
    for (k = 0; k < 2; k++) {                       /* sections 1 and 2, a paragraph each */
        ASSERT_TRUE(wp_document_section_add(&doc, &si) == WP_OK);
        ASSERT_TRUE(wp_section_paragraph_add(wp_document_section_get(&doc, si), &pi) == WP_OK);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"x", 1, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(wp_section_paragraph_get(wp_document_section_get(&doc, si), pi),
                                         span, doc.default_cstyle, &ri) == WP_OK);
    }
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Old", 3, &shared) == WP_OK);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Mine", 4, &own) == WP_OK);
    doc.sections[0].header = shared;
    doc.sections[1].header = shared;
    doc.sections[2].header = own;

    ctx.km.vi.cursor.section = 1;
    ctx.km.vi.cursor.paragraph = 0;
    ctx.km.vi.cursor.run = 0;
    ctx.km.vi.cursor.offset = 0;
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_HEADER)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(ctx.prompt.len, 3);                    /* starts from section 1's */
    (void)wp_keymap_feed_key(&ctx, key_char('!'), 0);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);

    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, doc.sections[0].header), "Old", 3);
    ASSERT_EQ_U32(doc.sections[1].header.length, 4);
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, doc.sections[1].header), "Old!", 4);
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, doc.sections[2].header), "Mine", 4);
    ctx_teardown(&doc, &journal, &ctx);
}

/* Page Setup: a paper size for the caret's section, or its margins
   through the status-line prompt, in inches or centimetres. */
static void type_text(wp_app_ctx *ctx, const char *t)
{
    while (*t) (void)wp_keymap_feed_key(ctx, key_char((u8)*t++), 0);
}

void test_actions_page_setup_paper_and_margins(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_section *sec;
    u32 i;

    ctx_setup_imported(&doc, &journal, &ctx, "Body\n");
    sec = &doc.sections[0];

    /* The paper the page already has, chosen again, is no change: the
       document stays unmodified (seen on a TT, 2026-12-01). */
    ASSERT_EQ_U32((u32)sec->page_width, 12240);         /* Letter */
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    window_host_next_choice(0);                         /* Letter, */
    window_host_next_choice(0);                         /* portrait */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_height, 15840);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    window_host_next_choice(1);                         /* A4, */
    window_host_next_choice(1);                         /* landscape */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 16838);
    ASSERT_EQ_U32((u32)sec->page_height, 11906);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    window_host_next_choice(8);                         /* Margins... */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.prompt.active);
    ASSERT_EQ_U32(ctx.prompt.len, 7);                   /* "1 1 1 1" */
    ASSERT_MEM_EQ(ctx.prompt.text, "1 1 1 1", 7);
    for (i = 0; i < 7; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    type_text(&ctx, "0.75");
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_EQ_U32((u32)sec->margin_left, 1080);         /* one length: all four */
    ASSERT_EQ_U32((u32)sec->margin_bottom, 1080);

    window_host_next_choice(8);
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    for (i = 0; i < 20; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    type_text(&ctx, "2.5cm 1in 1 1.25");
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_EQ_U32((u32)sec->margin_left, 1417);         /* 2.5 x 567 */
    ASSERT_EQ_U32((u32)sec->margin_right, 1440);
    ASSERT_EQ_U32((u32)sec->margin_top, 1440);
    ASSERT_EQ_U32((u32)sec->margin_bottom, 1800);

    /* Nonsense, and margins that leave no page, change nothing. */
    window_host_next_choice(8);
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    for (i = 0; i < 30; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    type_text(&ctx, "1 2 x");
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    window_host_next_choice(8);
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    for (i = 0; i < 30; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    type_text(&ctx, "6 6 1 1");
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_EQ_U32((u32)sec->margin_left, 1417);

    /* An envelope offers landscape first; a 3x5 card's margins shrink to
       half an inch; a disc label is square, unturned, a centimetre in;
       a size typed in millimetres. */
    window_host_next_choice(4);                         /* Envelopes... */
    window_host_next_choice(0);                         /* #10 */
    window_host_next_choice(1);                         /* landscape */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 13680);
    ASSERT_EQ_U32((u32)sec->page_height, 5940);
    window_host_next_choice(5);                         /* Cards and discs... */
    window_host_next_choice(0);                         /* 3x5 */
    window_host_next_choice(1);                         /* landscape */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 7200);
    ASSERT_EQ_U32((u32)sec->margin_left, 720);
    window_host_next_choice(5);
    window_host_next_choice(3);                         /* CD/DVD label */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 6803);
    ASSERT_EQ_U32((u32)sec->page_height, 6803);
    ASSERT_EQ_U32((u32)sec->margin_top, 567);
    window_host_next_choice(7);                         /* Custom size... */
    ASSERT_TRUE(wp_action_find(WP_ACT_PAGE_SETUP)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.prompt.active);
    for (i = 0; i < 30; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    type_text(&ctx, "150mm 118mm");
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_EQ_U32((u32)sec->page_width, 8504);
    ASSERT_EQ_U32((u32)sec->page_height, 6690);

    /* Each change is an undo step: Undo goes back to the disc label,
       then the card, and Redo forward again. */
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_UNDO)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 6803);
    ASSERT_EQ_U32((u32)sec->margin_top, 567);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_UNDO)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 7200);
    ASSERT_EQ_U32((u32)sec->margin_top, 720);
    ASSERT_TRUE(wp_edit_redo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32((u32)sec->page_width, 6803);
    ctx_teardown(&doc, &journal, &ctx);
}

/* Insert Section Break: one undo step, mid-paragraph or at a paragraph's
   start, refused at a section's top; Backspace at the new section's
   start removes the break, and undo brings it and its page back. */
void test_actions_section_break_and_backspace(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char t[64];

    ctx_setup_imported(&doc, &journal, &ctx, "first\nsecond half\n");
    ctx.km.vi.cursor.paragraph = 1;
    ctx.km.vi.cursor.run = 0;
    ctx.km.vi.cursor.offset = 6;                          /* "second| half" */
    ASSERT_TRUE(wp_action_find(WP_ACT_SECTION_BREAK)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);
    ASSERT_EQ_U32(doc.sections[0].para_count, 2);
    ASSERT_EQ_U32(doc.sections[1].para_count, 1);
    ASSERT_EQ_U32(ctx.km.vi.cursor.section, 1);
    doc_text(&doc, t, sizeof(t));
    ASSERT_EQ_STR(t, "first\nsecond\n half\n");

    /* At the top of a section: refused, nothing changed. */
    ASSERT_TRUE(wp_action_find(WP_ACT_SECTION_BREAK)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);

    /* The new section's page is its own; Backspace removes the break. */
    doc.sections[1].page_width = 16838;
    ASSERT_TRUE(wp_edit_backspace_section(&doc, &journal, &ctx.km.vi.cursor));
    ASSERT_EQ_U32(doc.section_count, 1);
    ASSERT_EQ_U32(doc.sections[0].para_count, 3);
    ASSERT_EQ_U32(ctx.km.vi.cursor.paragraph, 2);

    /* Undo: the break back, with its landscape page; again: the split
       paragraph whole and one section. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);
    ASSERT_EQ_U32((u32)doc.sections[1].page_width, 16838);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 1);
    doc_text(&doc, t, sizeof(t));
    ASSERT_EQ_STR(t, "first\nsecond half\n");
    ASSERT_TRUE(wp_edit_redo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);
    ctx_teardown(&doc, &journal, &ctx);
}

/* A selection across a section break deletes the break with the text,
   as one undo step. */
void test_actions_delete_across_a_section_break(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_selection sel;
    wp_pos out;
    char t[64];

    ctx_setup_imported(&doc, &journal, &ctx, "first\nsecond half\n");
    ctx.km.vi.cursor.paragraph = 1;
    ctx.km.vi.cursor.offset = 6;
    ASSERT_TRUE(wp_action_find(WP_ACT_SECTION_BREAK)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);
    sel.anchor.section = 0; sel.anchor.paragraph = 0; sel.anchor.run = 0; sel.anchor.offset = 2;
    sel.caret.section = 1;  sel.caret.paragraph = 0;  sel.caret.run = 0;  sel.caret.offset = 2;
    ASSERT_TRUE(wp_edit_delete_selection(&doc, &journal, sel, &out) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 1);
    doc_text(&doc, t, sizeof(t));
    ASSERT_EQ_STR(t, "fialf\n");
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);
    doc_text(&doc, t, sizeof(t));
    ASSERT_EQ_STR(t, "first\nsecond\n half\n");
    ctx_teardown(&doc, &journal, &ctx);
}

/* File > Print: the machine's own printer (a file here) when there is no
   link; the gateway's when its CAPS says it prints; the writer's choice
   between them, the gateway's by default; and what the writer is told
   when there is neither. */
void test_actions_file_print_routes(void)
{
    static const char prn[] = "build/test_actions.prn";
    static const char *const print_dir[] = { "--print-dir", "build/test_print", NULL };
    char old[] = "build/test_print/print-000N.pdf";
    char *digit = old + sizeof("build/test_print/print-000") - 1;
    gateway_handle gw;
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[4096];
    u32 n;

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");
    ctx.ensure_offload = no_link;

    /* Neither. */
    ASSERT_TRUE(wp_action_file_print(&ctx) != WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printing needs a printer or a gateway");

    /* Here: the printout, CR LF lines, a form feed to end the page. */
    (void)remove(prn);
    ctx.printer_path = prn;
    ctx.printer_codepage = 437;
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 1 page");
    read_whole_file(prn, text, sizeof(text));
    ASSERT_TRUE(strstr(text, "Alpha\r\n") != NULL);
    ASSERT_TRUE(strstr(text, "Beta\r\n") != NULL);
    n = (u32)strlen(text);
    ASSERT_TRUE(n > 0 && text[n - 1] == '\f');

    /* A printer the shell says is not ready (none on the port): told, and
       never opened, so a port with nothing on it cannot hang the program. */
    (void)remove(prn);
    ctx.printer_ready = printer_off;
    ASSERT_TRUE(wp_action_file_print(&ctx) != WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "The printer isn't ready");
    ASSERT_TRUE(!file_exists(prn));
    ctx.printer_ready = NULL;

    /* A printer that cannot be opened. */
    ctx.printer_path = "build/no-such-dir/printer";
    ASSERT_TRUE(wp_action_file_print(&ctx) != WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "The printer isn't ready");

    /* A gateway that does not print, and nothing here. */
    ASSERT_TRUE(gateway_start_bin("offload/gateway/odt_gateway.py", NULL, &gw) == WP_OK);
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);
    ctx.ensure_offload = NULL;
    ctx.printer_path = NULL;
    ASSERT_TRUE(wp_action_file_print(&ctx) != WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "The gateway has no printer");
    offload_shutdown();
    gateway_stop(&gw);

    /* A gateway that prints: it alone, then the choice. */
    (void)mkdir("build/test_print", 0755);
    for (*digit = '1'; *digit <= '9'; (*digit)++) (void)remove(old);
    ASSERT_TRUE(gateway_start_bin("offload/gateway/odt_gateway.py", print_dir, &gw) == WP_OK);
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 1 page to print-0001.pdf");

    ctx.printer_path = prn;
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);          /* the default: the gateway */
    ASSERT_EQ_STR(window_host_last_title(), "Printed 1 page to print-0002.pdf");
    (void)remove(prn);
    window_host_next_choice(1);                                 /* this machine's */
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 1 page");
    read_whole_file(prn, text, sizeof(text));
    ASSERT_TRUE(strstr(text, "Alpha\r\n") != NULL);

    offload_shutdown();
    gateway_stop(&gw);
    ctx_teardown(&doc, &journal, &ctx);
}


/* File > Print's options, walked through the real dialogs: the summary,
   Two-sided -> Long edge, Colour -> Gray, Copies -> 2, then Print. What
   reaches lp (fake_lp.sh keeps its arguments) is those choices and no
   others -- the printer's defaults are not sent. */
void test_actions_file_print_options(void)
{
    static const char *const args[] = {
        "--printer", "Office", "--print-command", "host/tests/fake_lp.sh",
        "--print-options-command", "host/tests/fake_lpoptions.sh", NULL };
    gateway_handle gw;
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[256];

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");
    (void)mkdir("build/test_print", 0755);
    (void)remove("build/test_print/lp.args");
    ASSERT_TRUE(gateway_start_bin("offload/gateway/odt_gateway.py", args, &gw) == WP_OK);
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);
    ctx.ensure_offload = NULL;
    ctx.printer_path = NULL;

    /* Summary rows: 0 Print, 1 Copies, 2 Two-sided, 3 Colour, 4 Paper feed, 5 Collate. */
    window_host_next_choice(2); window_host_next_choice(1);   /* Two-sided: Long edge */
    window_host_next_choice(3); window_host_next_choice(1);   /* Colour: Gray */
    window_host_next_choice(1); window_host_next_choice(1);   /* Copies: 2 */
    window_host_next_choice(0);                               /* Print */
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 1 page on Office");
    read_whole_file("build/test_print/lp.args", text, sizeof(text));
    ASSERT_EQ_STR(text, "-t\nRetroWP\n-n\n2\n-o\nsides=two-sided-long-edge\n"
                        "-o\nHPPJLColorAsGray=on\n-d\nOffice\n");

    offload_shutdown();
    gateway_stop(&gw);
    ctx_teardown(&doc, &journal, &ctx);
}

/* The machine's own printer, where its language is chosen (the ST, DOS):
   Printer -> HP PCL, Two-sided -> Long edge, Print. The printout is PCL
   with long-edge duplex, and the choice is in the config afterwards,
   beside the writer's own keymap. */
void test_actions_file_print_choose_printer(void)
{
    static const char prn[] = "build/test_actions_pcl.prn";
    static const char cfgp[] = "build/test_actions_print.cfg";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[2048];
    plat_file *f;

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");
    ASSERT_TRUE(plat_file_open(cfgp, PLAT_FILE_WRITE, &f) == WP_OK);
    ASSERT_TRUE(plat_file_write(f, (const u8 *)"keymap=wordstar\n", 16) == WP_OK);
    plat_file_close(f);
    (void)remove(prn);
    ctx.ensure_offload = no_link;
    ctx.printer_path = prn;
    ctx.printer_codepage = 437;
    ctx.printer_choosable = WP_TRUE;
    ctx.config_path = cfgp;

    /* Summary: 0 Print, 1 Printer; then, for PCL, 2 Two-sided. */
    window_host_next_choice(1); window_host_next_choice(2);   /* Printer: HP PCL */
    window_host_next_choice(2); window_host_next_choice(1);   /* Two-sided: Long edge */
    window_host_next_choice(0);                               /* Print */
    ASSERT_TRUE(wp_action_file_print(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 1 page");
    read_whole_file(prn, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "\033E\033&l1S", 7) == 0);
    ASSERT_TRUE(strstr(text, "Alpha\r\n") != NULL);
    read_whole_file(cfgp, text, sizeof(text));
    ASSERT_EQ_STR(text, "keymap=wordstar\nprinter=pcl\nduplex=long\n");
    ctx_teardown(&doc, &journal, &ctx);
}

/* Format > Borders on the caret's paragraph: Box, Double, 25% shading
   gives it all four sides, double rules standing off 80 twips, the
   shading -- and indents of 80 + 45 so the box keeps inside the column.
   None with no shading takes them off again (the indents stay). */
void test_actions_format_borders(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_para_style *ps;

    ctx_setup_imported(&doc, &journal, &ctx, "Alpha\nBeta\n");
    window_host_next_choice(1);   /* Box */
    window_host_next_choice(1);   /* Double */
    window_host_next_choice(2);   /* 25% shading */
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_BORDERS)->handler(&ctx) == WP_OK);
    ps = wp_document_pstyle_get(&doc, wp_document_section_get(&doc, 0)->paras[0].style);
    ASSERT_EQ_U32(ps->border_sides, WP_BORDER_BOX);
    ASSERT_EQ_U32(ps->border_kind, WP_BORDER_DOUBLE);
    ASSERT_EQ_U32((u32)ps->border_space, 80);
    ASSERT_EQ_U32(ps->shading, 25);
    ASSERT_EQ_U32((u32)ps->indent_left, 125);
    ASSERT_EQ_U32((u32)ps->indent_right, 125);
    ASSERT_EQ_U32(wp_document_pstyle_get(&doc, wp_document_section_get(&doc, 0)->paras[1].style)->border_sides, 0);

    window_host_next_choice(0);   /* None (no line choice follows) */
    window_host_next_choice(0);   /* No shading */
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_BORDERS)->handler(&ctx) == WP_OK);
    ps = wp_document_pstyle_get(&doc, wp_document_section_get(&doc, 0)->paras[0].style);
    ASSERT_EQ_U32(ps->border_sides, 0);
    ASSERT_EQ_U32(ps->shading, 0);
    ctx_teardown(&doc, &journal, &ctx);
}

/* Insert Image given a drawing file (actions.h): a GEM metafile with no
   page size comes in as a drawing three inches square at the caret,
   named after the file, as one undo step; a text file is left for the
   gateway (WP_FALSE) with the document untouched. */
void test_actions_insert_drawing_file(void)
{
    static const u16 w[] = {
        0xFFFF, 14, 101, 0, 0, 0, 1000, 1000, 0, 0, 0, 0, 0, 0,
        6, 2, 0, 0, 0, 0, 1000, 1000,
        0xFFFF
    };
    static const char gem[] = "build/test_insert.gem";
    static const char txt[] = "build/test_insert.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_section *sec;
    u8 bytes[64];
    u32 i, n = (u32)(sizeof(w) / sizeof(w[0])), before, found = 0, at = 0;
    FILE *f;

    for (i = 0; i < n; i++) { bytes[i * 2] = (u8)(w[i] & 0xFF); bytes[i * 2 + 1] = (u8)(w[i] >> 8); }
    f = fopen(gem, "wb"); ASSERT_TRUE(f != NULL); if (f == NULL) return;
    fwrite(bytes, 1, n * 2u, f); fclose(f);
    f = fopen(txt, "wb"); ASSERT_TRUE(f != NULL); if (f == NULL) return;
    fputs("This is a letter, not a drawing, and it is long enough.\n", f); fclose(f);

    ctx_setup(&doc, &journal, &ctx, "Hello world");
    sec = wp_document_section_get(&doc, 0);
    before = sec->para_count;
    ASSERT_TRUE(!wp_action_insert_picture_file(&ctx, txt, NULL));
    ASSERT_EQ_U32(sec->para_count, before);

    ASSERT_TRUE(wp_action_insert_picture_file(&ctx, gem, NULL));
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(sec->para_count > before);
    for (i = 0; i < sec->para_count; i++) {
        if (sec->paras[i].kind == (u8)WP_PARA_IMAGE) { found++; at = i; }
    }
    ASSERT_EQ_U32(found, 1);
    if (found == 1) {
        const wp_image_desc *d = wp_document_image_get(&doc, sec->paras[at].image);
        ASSERT_TRUE(d != NULL && WP_IMAGE_IS_DRAWING(d));
        if (d != NULL) {
            ASSERT_EQ_U32((u32)d->display_width_twips, 4320);
            ASSERT_EQ_U32((u32)d->display_height_twips, 4320);
            ASSERT_EQ_U32(d->source_name.length, 15);
            if (d->source_name.length == 15)
                ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, d->source_name), "test_insert.gem", 15);
        }
    }
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(sec->para_count, before);
    ctx_teardown(&doc, &journal, &ctx);
}

/* Insert Image given an SVG: sent to the gateway (OFFLOAD_DRAWING,
   image_gateway.py, standard library only), the metafile it answers
   with inserted as a drawing -- 2 x 1 inches, as the SVG says. */
void test_actions_insert_svg_through_gateway(void)
{
    static const char svg_path[] = "build/test_insert.svg";
    static const char svg[] =
        "<?xml version=\"1.0\"?>\n"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2in\" height=\"1in\" viewBox=\"0 0 200 100\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"80\" height=\"80\" fill=\"#ff0000\"/>\n"
        "  <circle cx=\"150\" cy=\"50\" r=\"40\" fill=\"none\" stroke=\"blue\" stroke-width=\"4\"/>\n"
        "</svg>\n";
    gateway_handle gw;
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_section *sec;
    u32 i, found = 0, at = 0;
    FILE *f;

    f = fopen(svg_path, "wb"); ASSERT_TRUE(f != NULL); if (f == NULL) return;
    fputs(svg, f); fclose(f);
    ASSERT_TRUE(gateway_start_bin("offload/gateway/image_gateway.py", NULL, &gw) == WP_OK);
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);

    ctx_setup(&doc, &journal, &ctx, "Hello world");
    ASSERT_TRUE(wp_action_insert_picture_file(&ctx, svg_path, NULL));
    sec = wp_document_section_get(&doc, 0);
    for (i = 0; i < sec->para_count; i++) {
        if (sec->paras[i].kind == (u8)WP_PARA_IMAGE) { found++; at = i; }
    }
    ASSERT_EQ_U32(found, 1);
    if (found == 1) {
        const wp_image_desc *d = wp_document_image_get(&doc, sec->paras[at].image);
        ASSERT_TRUE(d != NULL && WP_IMAGE_IS_DRAWING(d));
        if (d != NULL) {
            ASSERT_EQ_U32((u32)d->display_width_twips, 2880);
            ASSERT_EQ_U32((u32)d->display_height_twips, 1440);
            ASSERT_EQ_U32((u32)d->width_px, 8000);
            ASSERT_EQ_U32((u32)d->height_px, 4000);
        }
    }
    ctx_teardown(&doc, &journal, &ctx);
    offload_shutdown();
    gateway_stop(&gw);
}

/* Insert Image given a bitmap this machine reads (a 24-bit BMP, 2 x 2):
   decoded here, its pixels in a cache file the backend names (the
   shared sink, imgcache.h), the picture placed at its size in pixels by
   the backend's own conversion -- 15 twips a pixel here, so 30 x 30. */
static void cache_name(char *out, u32 counter)
{
    memcpy(out, "build/test_cache_", 17);
    out[17] = (char)('0' + counter % 10u);
    memcpy(out + 18, ".tmp", 5);
}
static i32 px15(i32 px) { return px * 15; }

void test_actions_insert_bitmap_file(void)
{
    static const char bmp_path[] = "build/test_insert.bmp";
    static u8 f[54 + 16];
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_image_sink sink;
    wp_picture_target pt;
    wp_section *sec;
    u32 counter = 3, i, found = 0, at = 0;
    FILE *out;

    memset(f, 0, sizeof(f));
    f[0] = 'B'; f[1] = 'M'; f[10] = 54; f[14] = 40;
    f[18] = 2; f[22] = 2; f[26] = 1; f[28] = 24;
    f[54 + 2] = 255; f[54 + 4] = 255;
    f[62] = 255; f[65] = 255; f[66] = 255; f[67] = 255;
    out = fopen(bmp_path, "wb"); ASSERT_TRUE(out != NULL); if (out == NULL) return;
    fwrite(f, 1, sizeof(f), out); fclose(out);

    wp_image_cache_sink(&sink, cache_name, &counter);
    pt.sink = &sink; pt.colors = 16; pt.max_w = 320; pt.max_h = 200;
    pt.px_to_twips_x = px15; pt.px_to_twips_y = px15;

    ctx_setup(&doc, &journal, &ctx, "Hello world");
    ASSERT_TRUE(!wp_action_insert_picture_file(&ctx, bmp_path, NULL));   /* no target: left for the gateway */
    sec = wp_document_section_get(&doc, 0);
    for (i = 0; i < sec->para_count; i++) ASSERT_TRUE(sec->paras[i].kind != (u8)WP_PARA_IMAGE);
    ASSERT_TRUE(wp_action_insert_picture_file(&ctx, bmp_path, &pt));
    sec = wp_document_section_get(&doc, 0);
    for (i = 0; i < sec->para_count; i++) {
        if (sec->paras[i].kind == (u8)WP_PARA_IMAGE) { found++; at = i; }
    }
    ASSERT_EQ_U32(found, 1);
    ASSERT_EQ_U32(counter, 4);
    if (found == 1) {
        const wp_image_desc *d = wp_document_image_get(&doc, sec->paras[at].image);
        ASSERT_TRUE(d != NULL && !WP_IMAGE_IS_DRAWING(d));
        if (d != NULL) {
            u8 pix[2];
            FILE *c;
            ASSERT_EQ_U32((u32)d->width_px, 2);
            ASSERT_EQ_U32((u32)d->display_width_twips, 30);
            ASSERT_EQ_U32((u32)d->display_height_twips, 30);
            ASSERT_EQ_U32(d->blob_path.length, 22);
            if (d->blob_path.length == 22)
                ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, d->blob_path), "build/test_cache_3.tmp", 22);
            c = fopen("build/test_cache_3.tmp", "rb");
            ASSERT_TRUE(c != NULL);
            if (c != NULL) {
                ASSERT_EQ_U32((u32)fread(pix, 1, 2, c), 2);   /* two rows, a byte each */
                fclose(c);
            }
        }
    }
    ctx_teardown(&doc, &journal, &ctx);
}

/* Tools > Insert Clipart (T16.5): the bundled set's index read from the
   clipart folder; "Game symbols" (the sixth category) then "Six-sided
   die" chosen, and DICED6.WMF comes in as a drawing an inch square, as
   its file says. */
void test_actions_insert_clipart(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_section *sec;
    const wp_action *act = wp_action_find(WP_ACT_TOOLS_INSERTCLIPART);
    u32 i, found = 0, at = 0;

    ASSERT_TRUE(act != NULL && act->handler != NULL);
    if (act == NULL || act->handler == NULL) return;
    ctx_setup(&doc, &journal, &ctx, "Hello world");
    ctx.clipart_dir = "clipart/";
    window_host_next_choice(5);
    window_host_next_choice(1);
    ASSERT_TRUE(act->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Game symbols");
    sec = wp_document_section_get(&doc, 0);
    for (i = 0; i < sec->para_count; i++) {
        if (sec->paras[i].kind == (u8)WP_PARA_IMAGE) { found++; at = i; }
    }
    ASSERT_EQ_U32(found, 1);
    if (found == 1) {
        const wp_image_desc *d = wp_document_image_get(&doc, sec->paras[at].image);
        ASSERT_TRUE(d != NULL && WP_IMAGE_IS_DRAWING(d));
        if (d != NULL) {
            ASSERT_EQ_U32((u32)d->display_width_twips, 1440);
            ASSERT_EQ_U32((u32)d->display_height_twips, 1440);
            ASSERT_EQ_U32(d->source_name.length, 10);
            if (d->source_name.length == 10)
                ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, d->source_name), "DICED6.WMF", 10);
        }
    }
    ctx_teardown(&doc, &journal, &ctx);
}

/* Mail Merge as labels: the choice, "Across x down", then Label
   Setup (its 3 by 8 taken as offered; then with a bad count, which
   changes nothing), then the data -- a table of labels, ruled and
   numbered where that is asked for, and remembered. */
void test_actions_mail_merge_labels(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    FILE *f = fopen("build/test_actions_merge.csv", "wb");

    ASSERT_TRUE(f != NULL);
    if (f == NULL) return;
    fputs("Name\nAnn\nBob\nCy\nDee\n", f);
    fclose(f);
    ctx_setup_imported(&doc, &journal, &ctx, "\xc2\xabName\xc2\xbb\n");
    ctx.pick_path = pick_merge_data;
    window_host_next_choice(1);   /* Labels */
    window_host_next_choice(2);   /* Across x down... */
    window_host_form_edit(0, "17", -1);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Labels: 1 to 16 across, 1 to 60 down");
    ASSERT_EQ_U32(doc.sections[0].para_count, 1);
    window_host_next_choice(1);
    window_host_next_choice(2);
    window_host_form_edit(0, "3", -1);
    window_host_form_edit(2, "", 1);
    window_host_form_edit(3, "", 1);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(wp_document_trow_get(&doc, doc.sections[0].paras[0].trow)->cell_borders[2], WP_BORDER_BOX);
    ASSERT_EQ_U32(doc.sections[0].paras[0].run_count, 2);
    ASSERT_EQ_U32(doc.sections[0].para_count, 6);   /* four labels, two empty to fill the row of three */
    ASSERT_TRUE(doc.sections[0].paras[0].trow != 0);
    ASSERT_EQ_STR(ctx.doc_path, "");
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove("build/test_actions_merge.csv");
}

/* Labels on a named sheet: Avery 5160 chosen, the section takes the
   sheet's paper and margins, and the table's cells fall where the
   labels are -- 30 to the page, the 31st on the next. */
void test_actions_mail_merge_label_sheet(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_section *sec;
    const wp_table_row *row;
    u32 i, pi, last_page = 0, first_page = 99;
    FILE *f = fopen("build/test_actions_merge.csv", "wb");

    ASSERT_TRUE(f != NULL);
    if (f == NULL) return;
    fputs("Name\n", f);
    for (i = 0; i < 31; i++) fputs("Someone\n", f);
    fclose(f);
    ctx_setup_imported(&doc, &journal, &ctx, "\xc2\xabName\xc2\xbb\n");
    ctx.pick_path = pick_merge_data;
    window_host_next_choice(1);   /* Labels */
    window_host_next_choice(0);   /* Letter sheets... */
    window_host_next_choice(0);   /* 5160 Address (30) */
    window_host_form_edit(0, "", 0);   /* Label Setup: no grid, no numbers */
    window_host_form_edit(1, "", 0);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Merged 31 records");
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32((u32)sec->page_width, 12240);
    ASSERT_EQ_U32((u32)sec->page_height, 15840);
    ASSERT_EQ_U32((u32)sec->margin_left, 270 - 90);    /* 3/16" less half the 1/8" between */
    ASSERT_EQ_U32((u32)sec->margin_top, 720);
    ASSERT_EQ_U32((u32)(sec->page_width - sec->margin_left - sec->margin_right), 3 * 3960);
    ASSERT_EQ_U32((u32)(sec->page_height - sec->margin_top - sec->margin_bottom), 10 * 1440);
    row = wp_document_trow_get(&doc, sec->paras[0].trow);
    ASSERT_TRUE(row != NULL);
    if (row != NULL) {
        ASSERT_EQ_U32(row->cell_count, 3);
        ASSERT_EQ_U32((u32)row->cell_right[0], 3960);
        ASSERT_EQ_U32((u32)-row->height, 1440);
        ASSERT_EQ_U32((u32)row->gap, 115 + 90);   /* the text 1/12" in from the label's edge */
    }
    for (pi = 0; pi < sec->para_count; pi++) sec->paras[pi].layout_dirty = WP_TRUE;
    (void)wp_pageview_relayout(&doc, 0);
    for (pi = 0; pi < sec->para_count; pi++) {
        const wp_paragraph_layout *l = (const wp_paragraph_layout *)sec->paras[pi].layout;
        if (l == NULL || l->line_count == 0) continue;
        if (pi == 29) last_page = l->lines[0].page;    /* the 30th label */
        if (pi == 30) first_page = l->lines[0].page;   /* the 31st */
    }
    ASSERT_EQ_U32(last_page, 0);
    ASSERT_EQ_U32(first_page, 1);
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove("build/test_actions_merge.csv");
}

/* No fields: a sheet of the text as it is -- every place on an A4
   L7163 sheet a copy, and no data file asked for. */
void test_actions_label_sheet_of_copies(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[512];

    ctx_setup_imported(&doc, &journal, &ctx, "Ann\n");
    ctx.pick_path = NULL;   /* would crash if it were reached */
    window_host_next_choice(0);   /* A sheet of labels */
    window_host_next_choice(1);   /* A4 sheets... */
    window_host_next_choice(3);   /* L7163 Address (14) */
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Made 14 labels");
    ASSERT_EQ_U32(doc.sections[0].para_count, 14);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Ann\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\nAnn\n");
    ASSERT_EQ_U32((u32)doc.sections[0].page_width, 11906);   /* A4 */
    ctx_teardown(&doc, &journal, &ctx);
}

/* Mail Merge straight to the printer: every record printed in turn on
   this machine's printer -- a character printer one after another down
   the port, PostScript as one job -- and the document on screen still
   the template afterwards, its string pool wound back. */
void test_actions_mail_merge_printed(void)
{
    static const char prn[] = "build/test_actions_merge.prn";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[16384];
    u32 pool;
    FILE *f = fopen("build/test_actions_merge.csv", "wb");

    ASSERT_TRUE(f != NULL);
    if (f == NULL) return;
    fputs("Name\nAnn\nBob\n", f);
    fclose(f);
    ctx_setup_imported(&doc, &journal, &ctx, "To \xc2\xabName\xc2\xbb\n");
    ctx.pick_path = pick_merge_data;
    ctx.ensure_offload = no_link;
    ctx.printer_path = prn;
    pool = doc.strings.length;

    (void)remove(prn);
    window_host_next_choice(2);   /* Letters, printed one at a time */
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Printed 2 pages");
    read_whole_file(prn, text, sizeof(text));
    ASSERT_TRUE(strstr(text, "To Ann\r\n") != NULL);
    ASSERT_TRUE(strstr(text, "To Bob\r\n") != NULL);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To \xc2\xabName\xc2\xbb\n");
    ASSERT_EQ_U32(doc.strings.length, pool);

    (void)remove(prn);
    ctx.printer_driver = WP_PRN_POSTSCRIPT;
    window_host_next_choice(2);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    read_whole_file(prn, text, sizeof(text));
    ASSERT_TRUE(strncmp(text, "%!PS-Adobe-3.0", 14) == 0);
    ASSERT_TRUE(strstr(text + 1, "%!PS") == NULL);          /* one job */
    ASSERT_TRUE(strstr(text, "%%Page: 2 2") != NULL);
    ASSERT_TRUE(strstr(text, "%%Pages: 2") != NULL);
    ASSERT_TRUE(strstr(text, "(Ann)") != NULL && strstr(text, "(Bob)") != NULL);
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove(prn);
    (void)remove("build/test_actions_merge.csv");
}

/* Format > Style: Heading 1 picked (the third of RetroWP's own), the
   caret's paragraph put in it. Format > Define Style: "Note" typed in
   the status line, the caret paragraph's look kept as it and the
   paragraph in it. */
void test_actions_format_style_and_define(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_para_style *ps;
    u32 len, i;
    const u8 *nm;
    const char *typed = "Note";

    ctx_setup_imported(&doc, &journal, &ctx, "Chapter\nText\n");
    window_host_next_choice(2);
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_STYLE)->handler(&ctx) == WP_OK);
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[0].style);
    nm = wp_style_name(&doc, ps->style_id, &len);
    ASSERT_TRUE(nm != NULL && len == 9 && memcmp(nm, "Heading 1", 9) == 0);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    wp_keymap_cursor(&ctx)->paragraph = 1;
    wp_keymap_cursor(&ctx)->run = 0;
    wp_keymap_cursor(&ctx)->offset = 0;
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_DEFINESTYLE)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.prompt.active);
    for (i = 0; typed[i] != '\0'; i++) (void)wp_keymap_feed_key(&ctx, key_char((u8)typed[i]), 0);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[1].style);
    nm = wp_style_name(&doc, ps->style_id, &len);
    ASSERT_TRUE(nm != NULL && len == 4 && memcmp(nm, "Note", 4) == 0);
    ctx_teardown(&doc, &journal, &ctx);
}

/* Tools > Envelope: the selected address offered, a return address
   typed, the envelope added before the letter as its own landscape
   section with the address block indented; one undo takes it away and
   gives the letter its own page back. */
void test_actions_envelope(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_para_style *ps;
    char t[64];
    u16 ri;
    u32 n;

    ctx_setup_imported(&doc, &journal, &ctx, "Jane Doe\n12 Main St\nSpringfield\nDear Jane,\n");
    ctx.km.vi.mode = (u8)WP_VIMODE_VISUAL;
    memset(&ctx.km.vi.visual.anchor, 0, sizeof(wp_pos));
    ctx.km.vi.visual.caret = ctx.km.vi.visual.anchor;
    ctx.km.vi.visual.caret.paragraph = 2;
    ctx.km.vi.visual.caret.offset = 3;
    window_host_next_choice(0);                          /* #10 */
    ASSERT_TRUE(wp_action_find(WP_ACT_TOOLS_ENVELOPE)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.prompt.active);
    ASSERT_MEM_EQ(ctx.prompt.text, "Jane Doe|12 Main St|Springfield", 31);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_TRUE(ctx.prompt.active);                       /* the return address now */
    type_text(&ctx, "Me|1 Elm Rd");
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);

    ASSERT_EQ_U32(doc.section_count, 2);
    ASSERT_EQ_U32((u32)doc.sections[0].page_width, 13680);
    ASSERT_EQ_U32((u32)doc.sections[0].page_height, 5940);
    ASSERT_EQ_U32(doc.sections[0].para_count, 5);
    ASSERT_EQ_U32((u32)doc.sections[1].page_width, 12240);
    {
        static const char *const want[] = { "Me", "1 Elm Rd", "Jane Doe", "12 Main St", "Springfield" };
        u32 pi;
        for (pi = 0; pi < 5; pi++) {
            wp_paragraph *p = &doc.sections[0].paras[pi];
            n = 0;
            for (ri = 0; ri < p->run_count; ri++) {
                memcpy(t + n, wp_strpool_get(&doc.strings, p->runs[ri].text), p->runs[ri].text.length);
                n += p->runs[ri].text.length;
            }
            t[n] = '\0';
            ASSERT_EQ_STR(t, want[pi]);
        }
    }
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[2].style);
    ASSERT_TRUE(ps != NULL && ps->indent_left > 3000 && ps->space_before > 0);
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[0].style);
    ASSERT_TRUE(ps != NULL && ps->indent_left == 0);

    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_UNDO)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 1);
    ASSERT_EQ_U32((u32)doc.sections[0].page_width, 12240);
    ASSERT_EQ_U32((u32)doc.sections[0].page_height, 15840);
    ASSERT_EQ_U32(doc.sections[0].para_count, 4);

    /* Redo brings the envelope back whole: its page and its address
       block, not just the break. */
    ASSERT_TRUE(wp_edit_redo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 2);
    ASSERT_EQ_U32((u32)doc.sections[0].page_width, 13680);
    ASSERT_EQ_U32((u32)doc.sections[0].page_height, 5940);
    ASSERT_EQ_U32((u32)doc.sections[0].margin_left, 720);
    ASSERT_EQ_U32((u32)doc.sections[1].page_width, 12240);
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[2].style);
    ASSERT_TRUE(ps != NULL && ps->indent_left > 3000 && ps->space_before > 0);
    /* and Undo again gives the letter its page and its own styles back */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 1);
    ASSERT_EQ_U32((u32)doc.sections[0].page_width, 12240);
    ps = wp_document_pstyle_get(&doc, doc.sections[0].paras[0].style);
    ASSERT_TRUE(ps != NULL && ps->indent_left == 0 && ps->space_before == wp_document_pstyle_get(&doc, doc.default_pstyle)->space_before);
    ctx_teardown(&doc, &journal, &ctx);
}

/* Format > Columns, "Break to next column", mid-paragraph: the part
   after the caret starts the next column; one Undo puts the paragraph
   back whole with no break. */
void test_actions_column_break(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    ctx_setup_imported(&doc, &journal, &ctx, "Left side. Right side\n");
    doc.sections[0].columns = 2;
    wp_keymap_cursor(&ctx)->offset = 11;   /* before "Right side" */
    window_host_next_choice(4);            /* Break to next column */
    ASSERT_TRUE(wp_action_find(WP_ACT_FORMAT_COLUMNS)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].para_count, 2);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->page_break_before, 0);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 1)->page_break_before, WP_BREAK_COLUMN);
    ASSERT_EQ_U32(doc.sections[0].columns, 2);   /* the section's columns as they were */
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_UNDO)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].para_count, 1);
    ASSERT_EQ_U32(caret_pstyle(&ctx, 0)->page_break_before, 0);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "Left side. Right side\n");
    ctx_teardown(&doc, &journal, &ctx);
}

/* The prompt's starting text is cut only when it is too long: the byte
   after a short one is not the text's, and must not shorten it. */
void test_actions_prompt_initial_ignores_the_byte_past_it(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    static const u8 text[] = "Title|#\x80";

    ctx_setup_imported(&doc, &journal, &ctx, "Body\n");
    wp_prompt_begin(&ctx, "Header:", text, 7, NULL);
    ASSERT_EQ_U32(ctx.prompt.len, 7);
    ASSERT_TRUE(memcmp(ctx.prompt.text, "Title|#", 7) == 0);
    ctx.prompt.active = WP_FALSE;
    ctx_teardown(&doc, &journal, &ctx);
}

/* Mail Merge > Show the data: a record in place of the field names, its
   keys, and the names back before anything touches the document. */
static void show_data_setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    FILE *f = fopen("build/test_actions_merge.csv", "wb");

    if (f != NULL) {
        fputs("Name,Town\nAnn,Bath\nMaximilian,\nCy,Leeds\n", f);
        fclose(f);
    }
    ctx_setup_imported(doc, journal, ctx, "To \xc2\xabName\xc2\xbb of \xc2\xabTown\xc2\xbb.\nYours\n");
    ctx->pick_path = pick_merge_data;
    window_host_next_choice(3);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(ctx) == WP_OK);
}

static void feed(wp_app_ctx *ctx, u16 special, u8 mods, u32 cp)
{
    wp_key_event ev;

    memset(&ev, 0, sizeof(ev));
    ev.special = special;
    ev.mods = mods;
    ev.codepoint = cp;
    (void)wp_keymap_feed_key(ctx, ev, 0);
}

static const char k_names_text[] = "To \xc2\xabName\xc2\xbb of \xc2\xabTown\xc2\xbb.\nYours\n";

void test_actions_show_merge_data(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_vi_status_view v;
    char text[256], line[80];
    u32 pool, n = 0;

    show_data_setup(&doc, &journal, &ctx);
    ASSERT_TRUE(wp_merge_view_on());
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To Ann of Bath.\nYours\n");
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    wp_keymap_get_status_view(&ctx, line, sizeof(line), &v);
    ASSERT_EQ_STR(line, "Record 1 of 3 Tab:next Esc:names");
    feed(&ctx, WP_KEY_TAB, 0, 0);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To Maximilian of .\nYours\n");
    feed(&ctx, WP_KEY_TAB, WP_MOD_SHIFT, 0);
    feed(&ctx, WP_KEY_TAB, WP_MOD_SHIFT, 0);      /* round to the last */
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To Cy of Leeds.\nYours\n");
    ASSERT_EQ_U32(wp_merge_view_record(&n), 2);
    ASSERT_EQ_U32(n, 3);
    feed(&ctx, WP_KEY_RIGHT, 0, 0);
    ASSERT_TRUE(wp_merge_view_on());
    feed(&ctx, WP_KEY_ESCAPE, 0, 0);
    ASSERT_TRUE(!wp_merge_view_on());
    ASSERT_TRUE(ctx.busy == NULL);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, k_names_text);
    ASSERT_TRUE(!wp_document_is_modified(&doc));

    /* Again: the same list, unasked; then the menu's own choices. */
    ctx.pick_path = NULL;
    pool = doc.strings.length;
    window_host_next_choice(3);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_merge_view_on());
    window_host_next_choice(0);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To Maximilian of .\nYours\n");
    window_host_next_choice(2);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, k_names_text);
    ASSERT_EQ_U32(doc.strings.length, pool);
    ctx_teardown(&doc, &journal, &ctx);

    /* A list with none of the letter's fields shows nothing. */
    ctx_setup_imported(&doc, &journal, &ctx, "\xc2\xab" "Colour\xc2\xbb\n");
    ctx.pick_path = pick_merge_data;
    window_host_next_choice(3);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(!wp_merge_view_on());
    ASSERT_EQ_STR(window_host_last_title(), "That list has none of these fields");
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove("build/test_actions_merge.csv");
}

/* Typing, a save, a recovery copy, another document: each has the names. */
void test_actions_show_merge_data_never_kept(void)
{
    static const char out[] = "build/test_actions_shown.txt";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_pos *cur;
    char text[1024];
    FILE *f;
    size_t got;
    u32 id;

    /* Typed after "Maximilian": it goes after «Name». */
    show_data_setup(&doc, &journal, &ctx);
    feed(&ctx, WP_KEY_TAB, 0, 0);
    cur = wp_keymap_cursor(&ctx);
    cur->section = cur->paragraph = cur->run = 0;
    cur->offset = 3u + 10u + 3u;                     /* "To Maximilian of| " */
    wp_merge_view_names(&ctx);
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->offset, 3u + 8u + 3u);
    ctx_teardown(&doc, &journal, &ctx);

    show_data_setup(&doc, &journal, &ctx);
    ASSERT_TRUE(wp_action_save_file(&ctx, out, NULL) == WP_OK);
    ASSERT_TRUE(!wp_merge_view_on());
    f = fopen(out, "rb");
    got = f != NULL ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f != NULL) fclose(f);
    text[got] = '\0';
    ASSERT_TRUE(strstr(text, "Name") != NULL);
    ASSERT_TRUE(strstr(text, "Ann") == NULL);
    (void)remove(out);
    ctx_teardown(&doc, &journal, &ctx);

    /* The recovery copy has the names; the screen goes on showing the data. */
    show_data_setup(&doc, &journal, &ctx);
    ctx.recovery_path = out;
    wp_keymap_cursor(&ctx)->offset = 5;
    ASSERT_TRUE(wp_recovery_write(&ctx, NULL) == WP_OK);
    ASSERT_TRUE(wp_merge_view_on());
    ASSERT_EQ_U32(wp_keymap_cursor(&ctx)->offset, 5);
    f = fopen(out, "rb");
    got = f != NULL ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f != NULL) fclose(f);
    text[got] = '\0';
    ASSERT_TRUE(strstr(text, "MERGEFIELD") != NULL);
    ASSERT_TRUE(strstr(text, "Ann") == NULL);
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "To Ann of Bath.\nYours\n");
    ctx.recovery_owned = WP_FALSE;
    (void)remove(out);
    ctx_teardown(&doc, &journal, &ctx);

    /* Every command but the ones that only look puts the names back. */
    show_data_setup(&doc, &journal, &ctx);
    for (id = 0; id < (u32)WP_ACT_COUNT; id++) {
        u8 group = wp_action_find((wp_action_id)id)->group;
        wp_bool looks = (wp_bool)(group == WP_MENU_VIEW || group == WP_MENU_HELP ||
                                  id == (u32)WP_ACT_FILE_PRINT || id == (u32)WP_ACT_FILE_MERGE);
        if (!wp_merge_view_on()) {
            window_host_next_choice(3);
            ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
        }
        wp_merge_view_before(&ctx, id);
        ASSERT_TRUE(wp_merge_view_on() == looks);
    }
    /* A new document: the letter goes with its names, not its data. */
    if (!wp_merge_view_on()) {
        window_host_next_choice(3);
        ASSERT_TRUE(wp_action_find(WP_ACT_FILE_MERGE)->handler(&ctx) == WP_OK);
    }
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_NEW)->handler(&ctx) == WP_OK);
    ASSERT_TRUE(!wp_merge_view_on());
    doc_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\n");
    ctx_teardown(&doc, &journal, &ctx);
    (void)remove("build/test_actions_merge.csv");
}
