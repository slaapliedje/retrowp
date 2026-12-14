/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Type macros (typemacro.h, M30 T30.1): Atari Works' Font/Style/Size
   macros -- their file, its place beside the configuration, applying
   one to the selection or to what is typed next, the function keys in
   the Atari Works keymap, and the Define form. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "test.h"
#include "typemacro.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"
#include "docmodel.h"
#include "format_txt.h"
#include "window_host.h"

#define TM_DIR "build/typemacro"
#define TM_CFG TM_DIR "/RETROWP.CFG"
#define TM_STY TM_DIR "/RETROWP.STY"

static const char g_file[] =
    "# a comment\n"
    "macro1=Titles|Dutch 801 Bold|24|b\r\n"
    "macro3 = Body Text ||12|\n"
    "MACRO20=Notes|Swiss|10.5|iu+-\n"
    "macro21=Too far||12|b\n"
    "macro4=||12|b\n"
    "keymap=vi\n";

void test_typemacro_file_reads_back_what_it_wrote(void)
{
    wp_type_macro set[WP_TYPE_MACROS], again[WP_TYPE_MACROS];
    u8 out[1024];
    u32 n, i;

    wp_type_macros_parse((const u8 *)g_file, (u32)strlen(g_file), set);
    ASSERT_EQ_STR("Titles", set[0].name);
    ASSERT_EQ_STR("Dutch 801 Bold", set[0].face);
    ASSERT_EQ_U32(480, (u32)set[0].size_twips);
    ASSERT_EQ_U32(WP_STYLE_BOLD, set[0].flags);
    ASSERT_EQ_STR("", set[1].name);
    ASSERT_EQ_STR("Body Text", set[2].name);              /* trimmed */
    ASSERT_EQ_STR("", set[2].face);
    ASSERT_EQ_U32(240, (u32)set[2].size_twips);
    ASSERT_EQ_U32(0, set[2].flags);
    ASSERT_EQ_STR("", set[3].name);                       /* no name: empty */
    ASSERT_EQ_U32(210, (u32)set[19].size_twips);          /* 10.5 pt */
    /* Superscript and subscript both asked for: superscript. */
    ASSERT_EQ_U32(WP_STYLE_ITALIC | WP_STYLE_UNDERLINE | WP_STYLE_SUPER, set[19].flags);

    n = wp_type_macros_format(set, out, (u32)sizeof(out));
    ASSERT_TRUE(n > 0);
    out[n] = '\0';
    ASSERT_TRUE(strstr((const char *)out, "macro1=Titles|Dutch 801 Bold|24|b\n") != NULL);
    ASSERT_TRUE(strstr((const char *)out, "macro20=Notes|Swiss|10.5|iu+\n") != NULL);
    wp_type_macros_parse(out, n, again);
    for (i = 0; i < WP_TYPE_MACROS; i++) {
        ASSERT_EQ_STR(set[i].name, again[i].name);
        ASSERT_EQ_STR(set[i].face, again[i].face);
        ASSERT_EQ_U32((u32)set[i].size_twips, (u32)again[i].size_twips);
        ASSERT_EQ_U32(set[i].flags, again[i].flags);
    }
    ASSERT_EQ_U32(0, wp_type_macros_format(set, out, 20));   /* too small */
}

void test_typemacro_file_sits_beside_the_configuration(void)
{
    char p[64];

    ASSERT_TRUE(wp_type_macros_path("C:\\RETROWP.CFG", p, (u32)sizeof(p)) == WP_OK);
    ASSERT_EQ_STR("C:\\RETROWP.STY", p);
    ASSERT_TRUE(wp_type_macros_path("PROGDIR:RetroWP.cfg", p, (u32)sizeof(p)) == WP_OK);
    ASSERT_EQ_STR("PROGDIR:RetroWP.sty", p);
    ASSERT_TRUE(wp_type_macros_path("retrowp.ini", p, (u32)sizeof(p)) == WP_RANGE);
    ASSERT_TRUE(wp_type_macros_path("C:\\RETROWP.CFG", p, 8) == WP_RANGE);
    ASSERT_TRUE(wp_type_macros_path(NULL, p, (u32)sizeof(p)) == WP_RANGE);
}

static const wp_char_style *style_at(wp_document *doc, u32 byte)
{
    wp_paragraph *para = &doc->sections[0].paras[0];
    u32 at = 0;
    u16 i;

    for (i = 0; i < para->run_count; i++) {
        if (byte < at + para->runs[i].text.length) return wp_document_cstyle_get(doc, para->runs[i].style);
        at += para->runs[i].text.length;
    }
    return NULL;
}

static wp_key_event key(u16 special, u32 cp, u8 mods)
{
    wp_key_event k;
    k.codepoint = cp;
    k.special = special;
    k.mods = mods;
    k._pad = 0;
    return k;
}

static void write_sty(const char *text)
{
    FILE *fp = fopen(TM_STY, "wb");
    if (fp != NULL) {
        fputs(text, fp);
        fclose(fp);
    }
}

static void setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx, const char *sty)
{
    (void)mkdir(TM_DIR, 0777);
    remove(TM_STY);
    if (sty != NULL) write_sty(sty);
    ASSERT_TRUE(format_txt_import((const u8 *)"Hello world\n", 12, doc) == WP_OK);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_ATARIWORKS, doc, journal);
    ctx->doc_loaded = WP_TRUE;
    ctx->config_path = TM_CFG;
    /* The program's table is read once; start each test from the file. */
    wp_type_macros_parse(NULL, 0, wp_type_macros(ctx));
    if (sty != NULL) wp_type_macros_parse((const u8 *)sty, (u32)strlen(sty), wp_type_macros(ctx));
}

static void teardown(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_keymap_free(ctx);
    wp_undo_journal_free(journal);
    wp_document_free(doc);
    remove(TM_STY);
}

/* F1 over "Hello": its face, size and bold, the rest of the line as it
   was -- and one Undo puts it all back. Shift+F1 is macro 11. */
void test_typemacro_function_key_styles_the_selection(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_char_style *cs;
    const wp_font_desc *fd;
    u32 i;

    setup(&doc, &journal, &ctx, "macro1=Titles|Dutch 801 Bold|24|b\nmacro11=Small||8|i\n");
    for (i = 0; i < 5; i++) (void)wp_keymap_feed_key(&ctx, key((u16)WP_KEY_RIGHT, 0, (u8)WP_MOD_SHIFT), 0);
    (void)wp_keymap_feed_key(&ctx, key((u16)WP_KEY_F1, 0, 0), 0);

    cs = style_at(&doc, 0);
    ASSERT_TRUE(cs != NULL);
    ASSERT_EQ_U32(480, (u32)cs->size_twips);
    ASSERT_EQ_U32(WP_STYLE_BOLD, cs->flags);
    fd = wp_document_font_get(&doc, cs->font);
    ASSERT_TRUE(fd != NULL);
    ASSERT_TRUE(fd->name.length == 14 && memcmp(wp_strpool_get(&doc.strings, fd->name), "Dutch 801 Bold", 14) == 0);
    cs = style_at(&doc, 6);
    ASSERT_EQ_U32(240, (u32)cs->size_twips);
    ASSERT_EQ_U32(0, cs->flags);

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    cs = style_at(&doc, 0);
    ASSERT_EQ_U32(240, (u32)cs->size_twips);
    ASSERT_EQ_U32(0, cs->flags);

    /* Shift+F1: macro 11, italic and 8 pt, bold turned off. */
    (void)wp_keymap_feed_key(&ctx, key((u16)WP_KEY_F1, 0, 0), 0);
    (void)wp_keymap_feed_key(&ctx, key((u16)WP_KEY_F1, 0, (u8)WP_MOD_SHIFT), 0);
    cs = style_at(&doc, 0);
    ASSERT_EQ_U32(160, (u32)cs->size_twips);
    ASSERT_EQ_U32(WP_STYLE_ITALIC, cs->flags);
    teardown(&doc, &journal, &ctx);
}

/* With nothing selected, a macro is what typing gets next. */
void test_typemacro_without_a_selection_sets_the_typing(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;

    setup(&doc, &journal, &ctx, "macro2=Sub|Swiss|14|u\n");
    ctx.style_flags = WP_STYLE_BOLD;
    ASSERT_TRUE(wp_type_macro_apply(&ctx, 1) == WP_OK);
    ASSERT_EQ_U32(WP_STYLE_UNDERLINE, ctx.style_flags);
    ASSERT_EQ_U32(280, (u32)ctx.current_size_twips);
    ASSERT_TRUE(ctx.current_font != 0);
    ASSERT_TRUE(ctx.input_armed);
    teardown(&doc, &journal, &ctx);
}

/* An empty key says so, and changes nothing. */
void test_typemacro_empty_key_says_so(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_char_style *cs;

    setup(&doc, &journal, &ctx, NULL);
    ASSERT_TRUE(wp_type_macro_apply(&ctx, 4) == WP_OK);
    ASSERT_EQ_STR("No type macro on F5", window_host_last_title());
    cs = style_at(&doc, 0);
    ASSERT_EQ_U32(0, cs->flags);
    ASSERT_TRUE(wp_type_macro_apply(&ctx, 20) == WP_RANGE);
    teardown(&doc, &journal, &ctx);
}

/* Format > Type Macros > Define...: the key, then the form; OK keeps it
   in RETROWP.STY, and the list then offers it to apply. */
void test_typemacro_define_writes_the_file(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[512];
    FILE *fp;
    u32 n = 0;

    setup(&doc, &journal, &ctx, NULL);
    window_host_next_choice(0);                 /* the list: only Define... */
    window_host_next_choice(2);                 /* the key: F3 */
    window_host_form_edit(0, "Body Text", -1);
    window_host_form_edit(1, "Dutch 801 Roman", -1);
    window_host_form_edit(2, "12", -1);
    window_host_form_edit(4, NULL, 1);          /* italic */
    window_host_form_edit(7, NULL, 1);          /* outline */
    window_host_form_edit(8, NULL, 2);          /* subscript */
    ASSERT_TRUE(wp_type_macros_dialog(&ctx) == WP_OK);
    ASSERT_EQ_STR("Type Macro F3", window_host_last_title());

    fp = fopen(TM_STY, "rb");
    ASSERT_TRUE(fp != NULL);
    if (fp != NULL) { n = (u32)fread(text, 1, sizeof(text) - 1, fp); fclose(fp); }
    text[n] = '\0';
    ASSERT_TRUE(strstr(text, "macro3=Body Text|Dutch 801 Roman|12|io-\n") != NULL);

    /* Now the list offers it first: choosing it applies it (to typing). */
    window_host_next_choice(0);
    ASSERT_TRUE(wp_type_macros_dialog(&ctx) == WP_OK);
    ASSERT_EQ_U32(WP_STYLE_ITALIC | WP_STYLE_OUTLINE | WP_STYLE_SUB, ctx.style_flags);
    teardown(&doc, &journal, &ctx);
}

/* Cancel in the form changes nothing and writes nothing. */
void test_typemacro_define_cancel_writes_nothing(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    FILE *fp;

    setup(&doc, &journal, &ctx, NULL);
    window_host_next_choice(0);
    window_host_next_choice(0);
    window_host_form_edit(0, "Titles", -1);
    window_host_form_cancel();
    ASSERT_TRUE(wp_type_macros_dialog(&ctx) == WP_OK);
    ASSERT_EQ_STR("", wp_type_macros(&ctx)[0].name);
    fp = fopen(TM_STY, "rb");
    ASSERT_TRUE(fp == NULL);
    if (fp != NULL) fclose(fp);
    teardown(&doc, &journal, &ctx);
}
