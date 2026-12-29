/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Preferences (prefs.h, M40 T40.6): the dialog, the configuration file,
   and what each one changes. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "prefs.h"
#include "config.h"
#include "app_ctx.h"
#include "actions.h"
#include "format_txt.h"
#include "format_rtf.h"
#include "strpool.h"
#include "platform.h"
#include "window_host.h"
#include "offload.h"

#define CFG "build/test_prefs.cfg"
enum { P_SIZE, P_UNITS, P_DATES, P_ENDS, P_FONT };

static void back_to_defaults(void)
{
    wp_settings s;
    wp_settings_defaults(&s);
    wp_prefs_apply(&s);
    offload_set_speed_limit(0);
}

/* Settings > Preferences..., everything changed: in effect at once, the
   empty document in the new size, and read back from the file. */
void test_prefs_dialog_and_config(void)
{
    static char text[1024];
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_config cfg;
    FILE *fp;
    u32 n;

    (void)remove(CFG);
    ASSERT_TRUE(format_txt_import((const u8 *)"\n", 1, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    ctx.config_path = CFG;
    window_host_next_choice(1);   /* Preferences... */
    window_host_form_edit(P_SIZE, "10.5", -1);
    window_host_form_edit(P_UNITS, NULL, 1);
    window_host_form_edit(P_DATES, NULL, WP_DATES_ISO);
    window_host_form_edit(P_ENDS, NULL, 1);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_SETTINGS)->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Preferences", window_host_last_title());
    ASSERT_TRUE(wp_prefs_metric());
    ASSERT_EQ_U32(210, (u32)ctx.current_size_twips);
    ASSERT_EQ_U32(210, (u32)wp_document_cstyle_get(&doc, doc.default_cstyle)->size_twips);

    fp = fopen(CFG, "rb");
    ASSERT_TRUE(fp != NULL);
    n = fp != NULL ? (u32)fread(text, 1, sizeof(text) - 1, fp) : 0;
    if (fp != NULL) fclose(fp);
    text[n] = '\0';
    ASSERT_TRUE(strstr(text, "units=cm\n") != NULL && strstr(text, "fontsize=21\n") != NULL);
    ASSERT_TRUE(wp_config_parse((const u8 *)text, n, &cfg) == WP_OK);
    ASSERT_EQ_U32(21, cfg.settings.font_half_points);
    ASSERT_EQ_U32(1, cfg.settings.metric);
    ASSERT_EQ_U32(WP_DATES_ISO, cfg.settings.date_style);
    ASSERT_EQ_U32(WP_TXT_CRLF, cfg.settings.line_end);

    /* A bad size changes nothing, and nothing a file says wrongly does. */
    window_host_next_choice(1);
    window_host_form_edit(P_SIZE, "0", -1);
    window_host_form_edit(P_UNITS, NULL, 0);
    ASSERT_TRUE(wp_action_find(WP_ACT_FILE_SETTINGS)->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(1, ctx.settings.metric);
    ASSERT_TRUE(wp_config_parse((const u8 *)"units=miles\nfontsize=999\ndates=x\nlineends=y\n", 43, &cfg) == WP_OK);
    ASSERT_EQ_U32(0, cfg.settings.metric + cfg.settings.font_half_points + cfg.settings.date_style + cfg.settings.line_end);

    back_to_defaults();
    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
    (void)remove(CFG);
}

/* A new document's face and size are its default text's; a document with
   text in it keeps its own. A plain header in it keeps its size in RTF. */
void test_prefs_new_document_look(void)
{
    static u8 rtf[4096];
    wp_settings s;
    wp_document doc, back;
    const wp_char_style *cs;
    u32 len = 0;

    wp_settings_defaults(&s);
    strcpy(s.font, "Times");
    s.font_half_points = 20;
    ASSERT_TRUE(format_txt_import((const u8 *)"Text\n", 5, &doc) == WP_OK);
    wp_prefs_new_document(&s, &doc);
    ASSERT_EQ_U32(240, (u32)wp_document_cstyle_get(&doc, doc.default_cstyle)->size_twips);
    wp_document_free(&doc);

    ASSERT_TRUE(format_txt_import((const u8 *)"\n", 1, &doc) == WP_OK);
    wp_prefs_new_document(&s, &doc);
    cs = wp_document_cstyle_get(&doc, doc.default_cstyle);
    ASSERT_EQ_U32(200, (u32)cs->size_twips);
    ASSERT_TRUE(cs->font != 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Head", 4, &doc.sections[0].header) == WP_OK);
    ASSERT_TRUE(format_rtf_export(&doc, rtf, sizeof(rtf), &len) == WP_OK);
    ASSERT_TRUE(format_rtf_import(rtf, len, &back) == WP_OK);
    cs = wp_document_cstyle_get(&back, back.sections[0].header_style[0]);
    ASSERT_TRUE(back.sections[0].header_style[0] != 0 && cs != NULL && cs->size_twips == 200 && cs->font != 0);
    wp_document_free(&back);
    wp_document_free(&doc);
}

/* A text file's line ends as chosen, whole and streamed the same, and
   each kind read back to the same lines, an old Mac's lone CR too. */
static u8 g_got[64];
static u32 g_got_n;
static wp_status take(void *user, const u8 *b, u32 n)
{
    (void)user;
    if (g_got_n + n > sizeof(g_got)) return WP_RANGE;
    memcpy(g_got + g_got_n, b, n);
    g_got_n += n;
    return WP_OK;
}

void test_prefs_line_ends(void)
{
    static const char *const want[3] = { "One\nTwo\n", "One\r\nTwo\r\n", "One\rTwo\r" };
    u8 k;

    for (k = 0; k < 3; k++) {
        wp_document doc, back;
        u8 out[64];
        u32 len = 0;
        ASSERT_TRUE(format_txt_import((const u8 *)"One\nTwo\n", 8, &doc) == WP_OK);
        format_txt_set_line_end(k);
        ASSERT_TRUE(format_txt_export(&doc, out, sizeof(out), &len) == WP_OK);
        ASSERT_EQ_U32((u32)strlen(want[k]), len);
        ASSERT_MEM_EQ(out, want[k], len);
        g_got_n = 0;
        ASSERT_TRUE(format_txt_export_stream(&doc, take, NULL, NULL) == WP_OK);
        ASSERT_EQ_U32(len, g_got_n);
        ASSERT_MEM_EQ(g_got, want[k], len);
        ASSERT_TRUE(format_txt_import(out, len, &back) == WP_OK);
        ASSERT_EQ_U32(2, back.sections[0].para_count);
        wp_document_free(&back);
        wp_document_free(&doc);
    }
    format_txt_set_line_end(WP_TXT_LF);
}

void test_prefs_dates(void)
{
    static const char *const want[WP_DATES_COUNT] = {
        "4 December 2026", "December 4, 2026", "04/12/2026", "12/04/2026", "2026-12-04"
    };
    plat_datetime t;
    char text[24];
    u8 k;

    memset(&t, 0, sizeof(t));
    t.year = 2026; t.month = 12; t.day = 4;
    for (k = 0; k < WP_DATES_COUNT; k++) {
        ASSERT_EQ_U32((u32)strlen(want[k]), wp_action_date_text(&t, k, text, sizeof(text)));
        ASSERT_EQ_STR(want[k], text);
    }
}

/* Centimetres: a length offered in them and typed without a unit is in
   them; the same one accepted is no change, and "in" still means inches. */
void test_prefs_metric_lengths(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_settings s;
    const wp_action *a = wp_action_find(WP_ACT_PAGE_MARGINLINES);

    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"H", 1, &doc.sections[0].header) == WP_OK);
    wp_settings_defaults(&s);
    s.metric = 1;
    wp_prefs_apply(&s);
    doc.sections[0].header_dist = 1440;
    window_host_next_choice(2);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);              /* 2.54 offered, accepted */
    ASSERT_EQ_U32(1440, (u32)doc.sections[0].header_dist);
    window_host_next_choice(2);
    window_host_form_edit(3, "1", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(567, (u32)doc.sections[0].header_dist);
    window_host_next_choice(2);
    window_host_form_edit(3, "0.5 in", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(720, (u32)doc.sections[0].header_dist);
    back_to_defaults();
    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
