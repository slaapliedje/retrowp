/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "tools.h"
#include "app_ctx.h"
#include "keymap.h"
#include "format_txt.h"
#include "editing.h"
#include "window_host.h"
#include <stdio.h>
#include <stdlib.h>

/* The presenter under test: keeps the last title and message shown. */
static char g_title[64];
static char g_msg[300];
static u32  g_shown;

static void capture(wp_app_ctx *ctx, const char *title, const char *msg)
{
    (void)ctx;
    strncpy(g_title, title, sizeof(g_title) - 1); g_title[sizeof(g_title) - 1] = '\0';
    strncpy(g_msg, msg, sizeof(g_msg) - 1);       g_msg[sizeof(g_msg) - 1] = '\0';
    g_shown++;
}

static void setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx, const char *text)
{
    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), doc) == WP_OK);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_VI, doc, journal);
    ctx->doc_loaded = WP_TRUE;
    g_title[0] = '\0';
    g_msg[0] = '\0';
    g_shown = 0;
}

static void teardown(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_keymap_free(ctx);
    wp_undo_journal_free(journal);
    wp_document_free(doc);
    wp_tools_shutdown();
}

/* No gateway on the host: the local grammar-lite check speaks instead. */
void test_tools_grammar_check_reports_locally_without_a_gateway(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    setup(&doc, &journal, &ctx, "The the cat sat.\n");
    ASSERT_TRUE(wp_tools_grammar_check(&ctx, capture) == WP_OK);
    ASSERT_EQ_U32(g_shown, 1);
    ASSERT_EQ_STR(g_title, "Grammar Check");
    ASSERT_TRUE(strstr(g_msg, "local check found 1 issue") != NULL);
    ASSERT_TRUE(strstr(g_msg, "First: ") != NULL);
    teardown(&doc, &journal, &ctx);

    setup(&doc, &journal, &ctx, "A clean sentence.\n");
    ASSERT_TRUE(wp_tools_grammar_check(&ctx, capture) == WP_OK);
    ASSERT_EQ_STR(g_msg, "No grammar issues found.");
    teardown(&doc, &journal, &ctx);
}

void test_tools_grammar_and_chat_want_a_paragraph_with_text(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    setup(&doc, &journal, &ctx, "\n");
    ASSERT_TRUE(wp_tools_grammar_check(&ctx, capture) == WP_OK);
    ASSERT_TRUE(strstr(g_msg, "Place the cursor in a paragraph") != NULL);
    ASSERT_TRUE(wp_tools_chat(&ctx, capture) == WP_OK);
    ASSERT_EQ_STR(g_title, "Chat");
    ASSERT_TRUE(strstr(g_msg, "Place the cursor in a paragraph") != NULL);
    teardown(&doc, &journal, &ctx);
}

void test_tools_gateway_tools_say_when_there_is_no_device(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    setup(&doc, &journal, &ctx, "hello world\n");
    wp_keymap_cursor(&ctx)->offset = 5;   /* right after "hello" */
    ASSERT_TRUE(wp_tools_thesaurus(&ctx, capture) == WP_ERR);
    ASSERT_EQ_STR(g_title, "Thesaurus");
    ASSERT_EQ_STR(g_msg, "No offload device connected.");
    ASSERT_TRUE(wp_tools_chat(&ctx, capture) == WP_ERR);
    ASSERT_EQ_STR(g_msg, "No offload device connected.");

    /* At the start there is no word behind the caret to look up. */
    wp_keymap_cursor(&ctx)->offset = 0;
    ASSERT_TRUE(wp_tools_thesaurus(&ctx, capture) == WP_OK);
    ASSERT_TRUE(strstr(g_msg, "Place the cursor right after a word") != NULL);
    teardown(&doc, &journal, &ctx);
}

static void para_text(wp_document *doc, u32 pi, char *out, u32 cap)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, 0), pi);
    u32 r, n = 0;

    for (r = 0; r < para->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(para, (u16)r);
        const u8 *b = wp_strpool_get(&doc->strings, run->text);
        u32 k;
        for (k = 0; b != NULL && k < run->text.length && n + 1 < cap; k++) out[n++] = (char)b[k];
    }
    out[n] = '\0';
}

/* Check Spelling: each unknown word in turn, Skip the default -- Return
   all the way through changes nothing -- then a count. */
void test_tools_spell_check_walks_every_unknown_word(void)
{
    static const char dict[] = "host/tests/fixtures/spell_test.dict";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    setup(&doc, &journal, &ctx, "hello world\nthe quick dgo ran\n");
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    ASSERT_EQ_STR(g_title, "Spell Check");
    ASSERT_EQ_STR(g_msg, "Spelling checked: 0 changes");
    ASSERT_EQ_STR(window_host_last_title(), "Not known: ran");   /* "the", "dgo", then "ran" */
    para_text(&doc, 1, text, sizeof(text));
    ASSERT_EQ_STR(text, "the quick dgo ran");
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    teardown(&doc, &journal, &ctx);

    setup(&doc, &journal, &ctx, "hello world\n");
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    ASSERT_EQ_STR(g_msg, "No misspellings found.");
    teardown(&doc, &journal, &ctx);

    setup(&doc, &journal, &ctx, "hello\n");
    ASSERT_TRUE(wp_tools_spell_check(&ctx, "host/tests/fixtures/no-such.dict", capture) == WP_ERR);
    ASSERT_TRUE(strstr(g_msg, "dictionary not found") != NULL);
    teardown(&doc, &journal, &ctx);
}

/* Change to the first suggestion, then a change typed; each one Undo
   step; Cancel stops at once. */
void test_tools_spell_check_changes_a_word(void)
{
    static const char dict[] = "host/tests/fixtures/spell_test.dict";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    setup(&doc, &journal, &ctx, "hello wrld\n");
    window_host_next_choice(0);   /* Change to (the first suggestion, "world") */
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    para_text(&doc, 0, text, sizeof(text));
    ASSERT_EQ_STR(text, "hello world");
    ASSERT_EQ_STR(g_msg, "Spelling checked: 1 change");
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    para_text(&doc, 0, text, sizeof(text));
    ASSERT_EQ_STR(text, "hello wrld");
    teardown(&doc, &journal, &ctx);

    /* No suggestion for this one: 0 is Type a change. */
    setup(&doc, &journal, &ctx, "hello zqxv walk\n");
    window_host_next_choice(0);
    window_host_form_edit(0, "  there ", -1);
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Spelling");
    para_text(&doc, 0, text, sizeof(text));
    ASSERT_EQ_STR(text, "hello there walk");
    teardown(&doc, &journal, &ctx);

    /* Cancel: nothing changed, nothing told. */
    setup(&doc, &journal, &ctx, "zqxv zqxv\n");
    window_host_next_choice(4);   /* Type, Skip, Skip every time, Add, Cancel */
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    ASSERT_EQ_U32(g_shown, 0);
    teardown(&doc, &journal, &ctx);
}

/* Skip every time, Add to my words (WPUSER.DIC beside the dictionary,
   read again next time), and from the caret's paragraph on, then from
   the top. */
void test_tools_spell_check_skips_adds_and_wraps(void)
{
    static const char dict[] = "build/spelltest/spell_test.dict";
    static const char user[] = "build/spelltest/WPUSER.DIC";
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char buf[256];
    FILE *in, *out;
    size_t n;

    (void)system("mkdir -p build/spelltest");
    in = fopen("host/tests/fixtures/spell_test.dict", "rb");
    out = fopen(dict, "wb");
    ASSERT_TRUE(in != NULL && out != NULL);
    if (in == NULL || out == NULL) return;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) (void)fwrite(buf, 1, n, out);
    fclose(in); fclose(out);
    (void)remove(user);

    setup(&doc, &journal, &ctx, "zqxv hello zqxv qvvz\n");
    window_host_next_choice(2);   /* Skip every time: the second zqxv is not asked */
    window_host_next_choice(3);   /* qvvz: Add to my words */
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    ASSERT_EQ_STR(g_msg, "Spelling checked: 0 changes, 1 word added");
    in = fopen(user, "rb");
    ASSERT_TRUE(in != NULL);
    if (in != NULL) { n = fread(buf, 1, sizeof(buf) - 1, in); buf[n] = '\0'; fclose(in); ASSERT_EQ_STR(buf, "qvvz\n"); }
    teardown(&doc, &journal, &ctx);

    /* Both known now, this run. */
    setup(&doc, &journal, &ctx, "zqxv QVVZ hello\n");
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    ASSERT_EQ_STR(g_msg, "No misspellings found.");
    teardown(&doc, &journal, &ctx);

    /* From the caret's paragraph: nothing there, so it asks to go on
       from the top (default yes), and finds the word above. */
    setup(&doc, &journal, &ctx, "wrld\nhello\n");
    wp_keymap_cursor(&ctx)->paragraph = 1;
    window_host_next_choice(-1);  /* Spelling reached the end: Go on from the top */
    window_host_next_choice(0);   /* Change to world */
    ASSERT_TRUE(wp_tools_spell_check(&ctx, dict, capture) == WP_OK);
    para_text(&doc, 0, buf, sizeof(buf));
    ASSERT_EQ_STR(buf, "world");
    teardown(&doc, &journal, &ctx);
}
