/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Style sheets (M30 T30.2): a document's named styles as text
   (stylefile.h), and Format > Style Sheet's Load and Save with the
   default sheet beside the configuration (typemacro.h). */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "test.h"
#include "stylefile.h"
#include "styles.h"
#include "typemacro.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "docmodel.h"
#include "strpool.h"
#include "format_txt.h"
#include "window_host.h"

#define SS_DIR   "build/stylesheet"
#define SS_CFG   SS_DIR "/RETROWP.CFG"
#define SS_STY   SS_DIR "/RETROWP.STY"
#define SS_SHEET SS_DIR "/LETTERS.STY"

static void write_text(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    if (fp != NULL) {
        fputs(text, fp);
        fclose(fp);
    }
}

static char g_read[4096];
static const char *read_text(const char *path)
{
    FILE *fp = fopen(path, "rb");
    size_t n = 0;
    g_read[0] = '\0';
    if (fp != NULL) {
        n = fread(g_read, 1, sizeof(g_read) - 1, fp);
        fclose(fp);
    }
    g_read[n] = '\0';
    return g_read;
}

static const char *g_pick;
static wp_bool pick(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    (void)ctx;
    (void)save;
    if (g_pick == NULL || strlen(g_pick) >= cap) return WP_FALSE;
    strcpy(out, g_pick);
    return WP_TRUE;
}

static void setup(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx, const char *text)
{
    (void)mkdir(SS_DIR, 0777);
    remove(SS_STY);
    remove(SS_SHEET);
    ASSERT_TRUE(format_txt_import((const u8 *)text, (u32)strlen(text), doc) == WP_OK);
    wp_undo_journal_init(journal);
    wp_app_ctx_init(ctx, WP_KEYMAP_ATARIWORKS, doc, journal);
    ctx->doc_loaded = WP_TRUE;
    ctx->config_path = SS_CFG;
    ctx->pick_path = pick;
    wp_type_macros_parse(NULL, 0, wp_type_macros(ctx));   /* the program's table, empty */
}

static void teardown(wp_document *doc, wp_undo_journal *journal, wp_app_ctx *ctx)
{
    wp_keymap_free(ctx);
    wp_undo_journal_free(journal);
    wp_document_free(doc);
    remove(SS_STY);
    remove(SS_SHEET);
    g_pick = NULL;
}

/* A style with every field set: written, read into another document,
   and the same there. */
void test_stylefile_reads_back_what_it_wrote(void)
{
    wp_document a, b;
    wp_para_style ps;
    wp_char_style cs;
    const wp_para_style *got;
    const wp_char_style *gotc;
    const wp_font_desc *fd;
    u8 out[1024];
    u32 n = 0, defined = 0;
    u16 id;

    ASSERT_TRUE(format_txt_import((const u8 *)"x\n", 2, &a) == WP_OK);
    ASSERT_TRUE(format_txt_import((const u8 *)"y\n", 2, &b) == WP_OK);
    memset(&ps, 0, sizeof(ps));
    memset(&cs, 0, sizeof(cs));
    ps.align = WP_ALIGN_JUSTIFY;
    ps.indent_left = 720;
    ps.indent_right = 360;
    ps.indent_first = -360;
    ps.space_before = 240;
    ps.space_after = 120;
    ps.line_spacing = 360;
    ps.page_break_before = WP_BREAK_PAGE;
    ps.tab_count = 3;
    ps.tab_kind[0] = WP_TAB_LEFT;    ps.tab_pos[0] = 720;
    ps.tab_kind[1] = WP_TAB_CENTER;  ps.tab_pos[1] = 2880;
    ps.tab_kind[2] = WP_TAB_DECIMAL; ps.tab_pos[2] = 5040;
    ps.border_sides = WP_BORDER_BOX;
    ps.border_kind = WP_BORDER_DOUBLE;
    ps.border_width = 30;
    ps.border_space = 60;
    ps.shading = 20;
    cs.size_twips = 210;
    cs.flags = WP_STYLE_BOLD | WP_STYLE_ITALIC | WP_STYLE_SUPER;
    cs.color_r = 0x12; cs.color_g = 0xab; cs.color_b = 0xff;
    ASSERT_TRUE(wp_document_font_find_or_add(&a, (const u8 *)"Dutch 801", 9, 0, &cs.font) == WP_OK);
    ASSERT_TRUE(wp_style_define(&a, (const u8 *)"Hanging|List", 12, &ps, &cs, &id) == WP_OK);

    ASSERT_TRUE(wp_stylefile_format(&a, out, (u32)sizeof(out), &n) == WP_OK);
    out[n] = '\0';
    {
        static const char head[] = "style=Hanging/List|font=Dutch 801|size=10.5|styles=bi+|color=12abff|align=justify|";
        ASSERT_TRUE(strncmp((const char *)out, head, strlen(head)) == 0);
    }
    ASSERT_TRUE(strstr((const char *)out, "|first=-360|") != NULL);
    ASSERT_TRUE(strstr((const char *)out, "|tabs=L720,C2880,D5040|") != NULL);

    ASSERT_TRUE(wp_stylefile_read(&b, out, n, &defined) == WP_OK);
    ASSERT_EQ_U32(1, defined);
    id = wp_style_find(&b, (const u8 *)"Hanging/List", 12);
    ASSERT_TRUE(id != 0);
    got = wp_document_pstyle_get(&b, b.named[id].para);
    gotc = wp_document_cstyle_get(&b, b.named[id].chars);
    ASSERT_EQ_U32(WP_ALIGN_JUSTIFY, got->align);
    ASSERT_EQ_U32(720, (u32)got->indent_left);
    ASSERT_EQ_U32(360, (u32)got->indent_right);
    ASSERT_TRUE(got->indent_first == -360);
    ASSERT_EQ_U32(240, (u32)got->space_before);
    ASSERT_EQ_U32(120, (u32)got->space_after);
    ASSERT_EQ_U32(360, (u32)got->line_spacing);
    ASSERT_EQ_U32(WP_BREAK_PAGE, got->page_break_before);
    ASSERT_EQ_U32(3, got->tab_count);
    ASSERT_EQ_U32(WP_TAB_CENTER, got->tab_kind[1]);
    ASSERT_EQ_U32(5040, (u32)got->tab_pos[2]);
    ASSERT_EQ_U32(WP_TAB_DECIMAL, got->tab_kind[2]);
    ASSERT_EQ_U32(WP_BORDER_BOX, got->border_sides);
    ASSERT_EQ_U32(WP_BORDER_DOUBLE, got->border_kind);
    ASSERT_EQ_U32(30, (u32)got->border_width);
    ASSERT_EQ_U32(60, (u32)got->border_space);
    ASSERT_EQ_U32(20, got->shading);
    ASSERT_EQ_U32(210, (u32)gotc->size_twips);
    ASSERT_EQ_U32(WP_STYLE_BOLD | WP_STYLE_ITALIC | WP_STYLE_SUPER, gotc->flags);
    ASSERT_EQ_U32(0xab, gotc->color_g);
    fd = wp_document_font_get(&b, gotc->font);
    ASSERT_TRUE(fd != NULL && fd->name.length == 9 && memcmp(wp_strpool_get(&b.strings, fd->name), "Dutch 801", 9) == 0);

    ASSERT_TRUE(wp_stylefile_format(&a, out, 20, &n) == WP_RANGE);   /* too small */
    wp_document_free(&a);
    wp_document_free(&b);
}

/* Reading into a document that has the style restyles its paragraphs;
   other lines, a nameless style and unknown keys are passed over. */
void test_stylefile_read_restyles_and_skips_the_rest(void)
{
    static const char sheet[] =
        "# a comment\n"
        "macro1=Titles||24|b\n"
        "style=|size=30\n"
        "style= Heading 1 |size=20|styles=b|align=center|sparkle=yes\r\n";
    wp_document doc;
    wp_para_style ps;
    wp_char_style cs;
    const wp_para_style *got;
    const wp_char_style *gotc;
    u32 defined = 0;
    u16 id;

    ASSERT_TRUE(format_txt_import((const u8 *)"Title\nBody\n", 11, &doc) == WP_OK);
    memset(&ps, 0, sizeof(ps));
    memset(&cs, 0, sizeof(cs));
    cs.size_twips = 240;
    ASSERT_TRUE(wp_style_define(&doc, (const u8 *)"Heading 1", 9, &ps, &cs, &id) == WP_OK);
    ASSERT_TRUE(wp_style_apply(&doc, 0, 0, id) == WP_OK);

    ASSERT_TRUE(wp_stylefile_read(&doc, (const u8 *)sheet, (u32)strlen(sheet), &defined) == WP_OK);
    ASSERT_EQ_U32(1, defined);
    ASSERT_EQ_U32(id, wp_style_find(&doc, (const u8 *)"heading 1", 9));   /* the same style, not a second */
    got = wp_document_pstyle_get(&doc, doc.sections[0].paras[0].style);
    gotc = wp_document_cstyle_get(&doc, doc.sections[0].paras[0].runs[0].style);
    ASSERT_EQ_U32(WP_ALIGN_CENTER, got->align);
    ASSERT_EQ_U32(400, (u32)gotc->size_twips);
    ASSERT_EQ_U32(WP_STYLE_BOLD, gotc->flags);
    got = wp_document_pstyle_get(&doc, doc.sections[0].paras[1].style);
    ASSERT_EQ_U32(WP_ALIGN_LEFT, got->align);                            /* Body is in no style */
    wp_document_free(&doc);
}

/* Save: the writer's macros and the document's styles, to the chosen
   file. */
void test_stylesheet_save_writes_macros_and_styles(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_para_style ps;
    wp_char_style cs;
    u16 id;
    const char *text;

    setup(&doc, &journal, &ctx, "Hello\n");
    wp_type_macros_parse((const u8 *)"macro2=Body||12|i\n", 18, wp_type_macros(&ctx));
    memset(&ps, 0, sizeof(ps));
    memset(&cs, 0, sizeof(cs));
    cs.size_twips = 280;
    ps.space_after = 120;
    ASSERT_TRUE(wp_style_define(&doc, (const u8 *)"Letterhead", 10, &ps, &cs, &id) == WP_OK);

    g_pick = SS_SHEET;
    window_host_next_choice(1);   /* Save Style Sheet... */
    ASSERT_TRUE(wp_style_sheet_dialog(&ctx) == WP_OK);
    text = read_text(SS_SHEET);
    ASSERT_TRUE(strstr(text, "macro2=Body||12|i\n") != NULL);
    ASSERT_TRUE(strstr(text, "style=Letterhead|size=14|after=120\n") != NULL);
    teardown(&doc, &journal, &ctx);
}

/* Load: its macros the writer's, its styles the document's, and it the
   default sheet (RETROWP.STY) with both. */
void test_stylesheet_load_takes_macros_and_styles(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const char *text;

    setup(&doc, &journal, &ctx, "Hello\n");
    wp_type_macros_parse((const u8 *)"macro1=Old||10|\n", 16, wp_type_macros(&ctx));
    write_text(SS_SHEET, "macro5=New|Swiss|18|b\nstyle=Letterhead|size=14|align=right\n");
    g_pick = SS_SHEET;
    window_host_next_choice(0);   /* Load Style Sheet... */
    ASSERT_TRUE(wp_style_sheet_dialog(&ctx) == WP_OK);

    ASSERT_EQ_STR("", wp_type_macros(&ctx)[0].name);          /* replaced, as Atari Works did */
    ASSERT_EQ_STR("New", wp_type_macros(&ctx)[4].name);
    ASSERT_TRUE(wp_style_find(&doc, (const u8 *)"Letterhead", 10) != 0);
    ASSERT_TRUE(doc.modified);
    text = read_text(SS_STY);
    ASSERT_TRUE(strstr(text, "macro5=New|Swiss|18|b\n") != NULL);
    ASSERT_TRUE(strstr(text, "style=Letterhead|size=14|align=right\n") != NULL);

    /* A file with neither: says so, and the default stays. */
    write_text(SS_SHEET, "keymap=vi\n");
    window_host_next_choice(0);
    ASSERT_TRUE(wp_style_sheet_dialog(&ctx) == WP_OK);
    ASSERT_EQ_STR("That file has no styles or type macros", window_host_last_title());
    ASSERT_TRUE(strstr(read_text(SS_STY), "macro5=New") != NULL);
    teardown(&doc, &journal, &ctx);
}

/* Defining a macro keeps the default sheet's styles; File > New puts
   them in the new document, which is still unmodified. */
void test_stylesheet_default_reaches_new_documents(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a;

    setup(&doc, &journal, &ctx, "Hello\n");
    write_text(SS_STY, "macro1=Old||10|\nstyle=Letterhead|size=14\n");
    wp_type_macros_parse((const u8 *)"macro3=Third||12|u\n", 19, wp_type_macros(&ctx));
    ASSERT_TRUE(wp_type_macros_save(&ctx) == WP_OK);
    ASSERT_TRUE(strstr(read_text(SS_STY), "macro3=Third||12|u\n") != NULL);
    ASSERT_TRUE(strstr(read_text(SS_STY), "style=Letterhead|size=14\n") != NULL);
    ASSERT_TRUE(strstr(read_text(SS_STY), "macro1=") == NULL);

    a = wp_action_find(WP_ACT_FILE_NEW);
    ASSERT_TRUE(a != NULL && a->handler != NULL);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(wp_style_find(ctx.doc, (const u8 *)"Letterhead", 10) != 0);
    ASSERT_TRUE(!ctx.doc->modified);
    teardown(&doc, &journal, &ctx);
}
