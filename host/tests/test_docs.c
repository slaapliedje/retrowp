/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Several open documents (docs.h): what goes with each, what stays with
   the writer, and that none is lost -- by Close, Quit or a crash. */
#include <string.h>
#include "test.h"
#include "docs.h"
#include "app_ctx.h"
#include "actions.h"
#include "recovery.h"
#include "autosave.h"
#include "format_txt.h"
#include "window_host.h"

#define REC  "build/test_docs.rec"
#define REC1 "build/test_docs.re1"
#define REC2 "build/test_docs.re2"
#define FA   "build/test_docs_a.txt"
#define FB   "build/test_docs_b.txt"

static wp_document g_d;
static wp_undo_journal g_j;
static wp_app_ctx g_c;

static wp_bool there(const char *path)
{
    wp_bool t = WP_FALSE;
    return (wp_bool)(plat_file_exists(path, &t) == WP_OK && t);
}

static void gone(const char *path) { if (there(path)) (void)plat_file_delete(path); }

static void put(const char *path, const char *text)
{
    plat_file *f;
    ASSERT_TRUE(plat_file_open(path, PLAT_FILE_WRITE, &f) == WP_OK);
    ASSERT_TRUE(plat_file_write(f, (const u8 *)text, (u32)strlen(text)) == WP_OK);
    plat_file_close(f);
}

static void begin(wp_keymap_id id)
{
    ASSERT_TRUE(format_txt_import((const u8 *)"Welcome", 7, &g_d) == WP_OK);
    wp_undo_journal_init(&g_j);
    wp_app_ctx_init(&g_c, id, &g_d, &g_j);
    g_c.doc_loaded = WP_TRUE;
    g_c.keep_open = WP_TRUE;
    g_c.recovery_path = REC;
    g_c.autosave.minutes = 5;
    gone(REC); gone(REC1); gone(REC2);
    put(FA, "Alpha");
    put(FB, "Beta");
}

static void finish(void)
{
    wp_docs_free(&g_c);
    wp_keymap_free(&g_c);
    wp_undo_journal_free(&g_j);
    wp_document_free(&g_d);
    gone(REC); gone(REC1); gone(REC2); gone(FA); gone(FB);
}

static void type(const char *t)
{
    ASSERT_TRUE(wp_edit_insert_text(&g_d, &g_j, wp_pos_doc_start(&g_d),
                                    (const u8 *)t, (u32)strlen(t), NULL) == WP_OK);
}

static const char *text(void)
{
    static char out[256];
    u32 len = 0;
    if (format_txt_export(&g_d, (u8 *)out, sizeof(out) - 1, &len) != WP_OK) len = 0;
    out[len] = '\0';
    return out;
}

static wp_bool shows(const char *t) { return (wp_bool)(strncmp(text(), t, strlen(t)) == 0); }
static wp_status act(wp_action_id id) { return wp_action_find(id)->handler(&g_c); }

void test_docs_open_keeps_the_document_it_finds(void)
{
    begin(WP_KEYMAP_MSWORD);
    /* The start-up text has no file and no changes: replaced. */
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 1u);
    type("My ");
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    ASSERT_TRUE(shows("Beta"));
    ASSERT_TRUE(!wp_document_is_modified(&g_d));
    ASSERT_TRUE(wp_edit_undo(&g_d, &g_j) != WP_OK);       /* Alpha's undo is not Beta's */
    /* Its file chosen again shows it, changes and all. */
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    ASSERT_TRUE(shows("My Alpha"));
    ASSERT_EQ_STR(g_c.doc_path, FA);
    ASSERT_TRUE(wp_edit_undo(&g_d, &g_j) == WP_OK);
    ASSERT_TRUE(shows("Alpha"));
    finish();
}

void test_docs_new_and_a_failed_open(void)
{
    begin(WP_KEYMAP_MSWORD);
    type("x");
    ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    ASSERT_EQ_STR(g_c.doc_path, "");
    ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);           /* a blank is not kept */
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    type("y");
    ASSERT_TRUE(wp_action_load_file(&g_c, "build/no-such-file.txt", NULL) != WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    ASSERT_TRUE(shows("y"));
    finish();
}

void test_docs_caret_scroll_and_marks_go_with_the_document(void)
{
    begin(WP_KEYMAP_MSWORD);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    wp_keymap_cursor(&g_c)->offset = 3;
    g_c.view.top_line = 7;
    g_c.style_flags = 0x55;
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    ASSERT_EQ_U32(wp_keymap_cursor(&g_c)->offset, 0u);
    ASSERT_EQ_U32(g_c.view.top_line, 0u);
    window_host_next_choice(0);                           /* the first opened */
    ASSERT_TRUE(act(WP_ACT_FILE_DOCUMENTS) == WP_OK);
    ASSERT_TRUE(shows("Alpha"));
    ASSERT_EQ_U32(wp_keymap_cursor(&g_c)->offset, 3u);
    ASSERT_EQ_U32(g_c.view.top_line, 7u);
    ASSERT_EQ_U32(g_c.style_flags, 0x55u);
    /* The list keeps its order: Beta is still the second. */
    window_host_next_choice(1);
    ASSERT_TRUE(act(WP_ACT_FILE_DOCUMENTS) == WP_OK);
    ASSERT_TRUE(shows("Beta"));
    window_host_next_choice(WINDOW_HOST_CANCEL);
    ASSERT_TRUE(act(WP_ACT_FILE_DOCUMENTS) == WP_OK);
    ASSERT_TRUE(shows("Beta"));
    finish();
}

static void vi_keys(const char *k)
{
    wp_key_event ev;
    for (; *k != '\0'; k++) {
        memset(&ev, 0, sizeof(ev));
        ev.codepoint = (u8)*k;
        (void)wp_keymap_feed_key(&g_c, ev, (u8)*k);
    }
}

void test_docs_vi_yank_crosses_to_another_document(void)
{
    begin(WP_KEYMAP_VI);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    vi_keys("yy");
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    vi_keys("p");
    ASSERT_TRUE(strstr(text(), "Beta") != NULL && strstr(text(), "Alpha") != NULL);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    vi_keys("p");                                         /* and still there */
    ASSERT_EQ_U32(g_d.sections[0].para_count, 2u);
    finish();
}

void test_docs_close_brings_back_the_one_before(void)
{
    begin(WP_KEYMAP_ATARIWORKS);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    type("x");
    ASSERT_TRUE(act(WP_ACT_FILE_CLOSE) == WP_OK);         /* the default: Cancel */
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    ASSERT_TRUE(shows("xBeta"));
    window_host_next_choice(0);                           /* Discard changes */
    ASSERT_TRUE(act(WP_ACT_FILE_CLOSE) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 1u);
    ASSERT_TRUE(shows("Alpha"));
    ASSERT_TRUE(act(WP_ACT_FILE_CLOSE) == WP_OK);         /* the last: a blank */
    ASSERT_EQ_U32(wp_docs_open(&g_c), 1u);
    ASSERT_EQ_STR(g_c.doc_path, "");
    ASSERT_TRUE(!shows("Alpha"));
    ASSERT_TRUE(!g_c.quit_requested);
    finish();
}

void test_docs_quit_asks_about_each(void)
{
    begin(WP_KEYMAP_MSWORD);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    type("x");
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    ASSERT_TRUE(there(REC));                              /* Alpha's copy, made as it was parked */
    wp_action_request_quit(&g_c);                         /* Beta is clean; Alpha is asked about */
    ASSERT_TRUE(!g_c.quit_requested);
    ASSERT_EQ_STR(window_host_last_title(), "Lose changes to test_docs_a.txt?");
    ASSERT_TRUE(there(REC));                              /* a no leaves the copy */
    wp_action_request_quit_after_save(&g_c);
    ASSERT_TRUE(!g_c.quit_requested);
    window_host_next_choice(0);
    wp_action_request_quit(&g_c);
    ASSERT_TRUE(g_c.quit_requested);
    ASSERT_TRUE(!there(REC));
    finish();
}

void test_docs_each_has_its_own_recovery_file(void)
{
    char path[WP_APP_PATH_MAX];

    begin(WP_KEYMAP_MSWORD);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    type("x");
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    type("y");
    ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);
    type("z");
    ASSERT_TRUE(wp_action_term_request(&g_c, NULL));      /* the system ends the program */
    ASSERT_TRUE(there(REC) && there(REC1) && there(REC2));

    /* The next start: each is offered, and Recover opens each. */
    wp_docs_free(&g_c);
    wp_keymap_free(&g_c);
    wp_undo_journal_free(&g_j);
    wp_document_free(&g_d);
    ASSERT_TRUE(format_txt_import((const u8 *)"Welcome", 7, &g_d) == WP_OK);
    wp_undo_journal_init(&g_j);
    wp_app_ctx_init(&g_c, WP_KEYMAP_MSWORD, &g_d, &g_j);
    g_c.doc_loaded = WP_TRUE;
    g_c.keep_open = WP_TRUE;
    g_c.recovery_path = REC;
    ASSERT_EQ_U32((u32)wp_recovery_offer(&g_c, NULL, path, (u32)sizeof(path)), (u32)WP_RECOVERY_RECOVERED);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 3u);
    ASSERT_TRUE(shows("z") && g_c.doc_path[0] == '\0');
    window_host_next_choice(0);
    ASSERT_TRUE(act(WP_ACT_FILE_CLOSE) == WP_OK);
    ASSERT_TRUE(!there(REC2));                            /* only its own copy goes */
    ASSERT_TRUE(shows("yBeta") && wp_document_is_modified(&g_d));
    ASSERT_TRUE(wp_action_save_file(&g_c, FB, NULL) == WP_OK);
    ASSERT_TRUE(!there(REC1) && there(REC));
    ASSERT_TRUE(act(WP_ACT_FILE_CLOSE) == WP_OK);
    ASSERT_TRUE(shows("xAlpha"));
    finish();
}

void test_docs_recover_one_and_reopen_the_other(void)
{
    begin(WP_KEYMAP_MSWORD);
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    type("x");
    ASSERT_TRUE(wp_action_load_file(&g_c, FB, NULL) == WP_OK);
    type("y");
    ASSERT_TRUE(wp_action_term_request(&g_c, NULL));
    wp_docs_free(&g_c);
    ASSERT_TRUE(wp_document_is_modified(&g_d));
    wp_document_mark_saved(&g_d);
    g_c.doc_path[0] = '\0';
    g_c.recovery_owned = WP_FALSE;
    window_host_next_choice(1);                           /* Alpha: Use saved */
    window_host_next_choice(0);                           /* Beta: Recover */
    ASSERT_EQ_U32((u32)wp_recovery_offer(&g_c, NULL, NULL, 0), (u32)WP_RECOVERY_RECOVERED);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 2u);
    ASSERT_TRUE(shows("yBeta"));
    ASSERT_TRUE(!there(REC) && there(REC1));
    window_host_next_choice(0);
    ASSERT_TRUE(act(WP_ACT_FILE_CLOSE) == WP_OK);
    ASSERT_TRUE(shows("Alpha") && !wp_document_is_modified(&g_d));
    finish();
}

void test_docs_eight_at_most(void)
{
    u32 i;

    begin(WP_KEYMAP_MSWORD);
    for (i = 0; i < WP_DOCS_MAX - 1u; i++) {
        type("n");
        ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);
    }
    type("last");
    ASSERT_EQ_U32(wp_docs_open(&g_c), WP_DOCS_MAX);
    ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), WP_DOCS_MAX);
    ASSERT_TRUE(shows("last"));
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) != WP_OK);
    ASSERT_TRUE(shows("last"));
    for (i = 1; i < WP_DOCS_MAX; i++) {                   /* every copy made on the way */
        char p[sizeof(REC)];
        wp_recovery_slot_name(REC, (u8)i, p, (u32)sizeof(p));
        gone(p);
    }
    finish();
}

void test_docs_off_replaces_as_before(void)
{
    begin(WP_KEYMAP_MSWORD);
    g_c.keep_open = WP_FALSE;
    ASSERT_TRUE(wp_action_load_file(&g_c, FA, NULL) == WP_OK);
    ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);
    ASSERT_EQ_U32(wp_docs_open(&g_c), 1u);
    type("x");
    ASSERT_TRUE(act(WP_ACT_FILE_NEW) == WP_OK);           /* asks; the default keeps it */
    ASSERT_TRUE(shows("x"));
    finish();
}
