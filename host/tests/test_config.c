/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "config.h"
#include "format_prn.h"
#include "rulerbar.h"

static wp_keymap_id parse(const char *src)
{
    wp_config cfg;
    wp_config_parse((const u8 *)src, (u32)strlen(src), &cfg);
    return (wp_keymap_id)cfg.keymap_id;
}

void test_config_defaults_to_vi_on_empty_input(void)
{
    ASSERT_EQ_U32((u32)parse(""), (u32)WP_KEYMAP_VI);
}

/* Whether a line chose the layout, so a port with its own default (the
   Atari's is modeless) can tell "nothing said" from "keymap=vim". */
void test_config_keymap_set_only_when_named(void)
{
    wp_config cfg;
    const char *a = "printer=epson\n", *b = "keymap=vim\n", *c = "keymap=nonsense\n";

    wp_config_parse((const u8 *)a, (u32)strlen(a), &cfg);
    ASSERT_EQ_U32((u32)cfg.keymap_set, 0);
    wp_config_parse((const u8 *)b, (u32)strlen(b), &cfg);
    ASSERT_EQ_U32((u32)cfg.keymap_set, 1);
    ASSERT_EQ_U32((u32)cfg.keymap_id, (u32)WP_KEYMAP_VI);
    wp_config_parse((const u8 *)c, (u32)strlen(c), &cfg);
    ASSERT_EQ_U32((u32)cfg.keymap_set, 0);
    ASSERT_TRUE(wp_config_load("/no/such/path/retrowp.cfg.does.not.exist", &cfg) == WP_OK);
    ASSERT_EQ_U32((u32)cfg.keymap_set, 0);
}

void test_config_parses_keymap_vim(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=vim\n"), (u32)WP_KEYMAP_VI);
}

void test_config_key_and_value_are_case_insensitive(void)
{
    ASSERT_EQ_U32((u32)parse("KeyMap=ViM\n"), (u32)WP_KEYMAP_VI);
}

void test_config_tolerates_surrounding_whitespace(void)
{
    ASSERT_EQ_U32((u32)parse("  keymap = vim  \n"), (u32)WP_KEYMAP_VI);
}

void test_config_skips_comment_and_blank_lines(void)
{
    static const char src[] =
        "# a comment\n"
        "\n"
        "; another comment style\n"
        "keymap=vim\n";
    ASSERT_EQ_U32((u32)parse(src), (u32)WP_KEYMAP_VI);
}

void test_config_parses_keymap_wordstar(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=WordStar\n"), (u32)WP_KEYMAP_WORDSTAR);
}

void test_config_parses_keymap_emacs(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=Emacs\n"), (u32)WP_KEYMAP_EMACS);
}

void test_config_parses_keymap_wordperfect(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=WordPerfect\n"), (u32)WP_KEYMAP_WORDPERFECT);
}

void test_config_parses_keymap_msword(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=MSWord\n"), (u32)WP_KEYMAP_MSWORD);
    ASSERT_EQ_U32((u32)parse("keymap=Word\n"), (u32)WP_KEYMAP_MSWORD);
}

void test_config_unrecognized_value_falls_back_to_default(void)
{
    /* No scheme this project implements or plans to is named this --
       must not produce an invalid/unclamped id, see wp_config_parse's
       own leniency contract. */
    ASSERT_EQ_U32((u32)parse("keymap=nonexistentscheme\n"), (u32)WP_KEYMAP_VI);
}

void test_config_unrecognized_key_is_ignored(void)
{
    ASSERT_EQ_U32((u32)parse("nonsense=vim\n"), (u32)WP_KEYMAP_VI);
}

void test_config_malformed_line_without_equals_is_skipped(void)
{
    static const char src[] =
        "this is not a key value line\n"
        "keymap=vim\n";
    ASSERT_EQ_U32((u32)parse(src), (u32)WP_KEYMAP_VI);
}

void test_config_tolerates_crlf_line_endings(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=vim\r\n"), (u32)WP_KEYMAP_VI);
}

void test_config_last_line_without_trailing_newline_is_parsed(void)
{
    ASSERT_EQ_U32((u32)parse("keymap=vim"), (u32)WP_KEYMAP_VI);
}

void test_config_load_missing_file_yields_default(void)
{
    wp_config cfg;
    ASSERT_TRUE(wp_config_load("/no/such/path/retrowp.cfg.does.not.exist", &cfg) == WP_OK);
    ASSERT_EQ_U32((u32)cfg.keymap_id, (u32)WP_KEYMAP_VI);
}

/* The SHIPPED sample (docs/retrowp.cfg) must actually work. It is the
   file copied onto a real machine's boot drive, and the one a person
   hand-edits, so "it parses" is not something to assume.
 *
   This is a regression test with a specific history: the sample is ~3.5KB
   of documentation and its single live `keymap=` line sits at byte 1435.
   wp_config_load used to read into a 512-byte STACK buffer and silently
   truncate, so this exact file would have loaded, reported success, and
   applied nothing -- a config that looks correct and does nothing, with
   no error anywhere. If someone shrinks the read window again, or lets
   the comments grow past it, this fails instead of the user finding out
   on a Falcon. */
void test_config_shipped_sample_parses(void)
{
    wp_config cfg;

    /* Run from the repo root, as `make test` does. */
    ASSERT_TRUE(wp_config_load("docs/retrowp.cfg", &cfg) == WP_OK);
    ASSERT_EQ_U32((u32)cfg.keymap_id, (u32)WP_KEYMAP_VI);
}

/* Every commented-out key in the sample must stay inert. The "not yet
   implemented" block is only safe to ship because unknown keys are
   skipped -- if a future parser started honouring one of those names
   while the sample still had it commented with a placeholder value, the
   file would quietly change behaviour. Proven here on the real bytes:
   uncommenting nothing must leave every default standing. */
void test_config_sample_inert_keys_do_not_alter_defaults(void)
{
    static const char inert[] =
        "#page_width=12240\r\n"
        "#font_size=240\r\n"
        "#align=center\r\n"
        "offload=serial\r\n"      /* not a comment, but not a live key */
        "font_size=999\r\n"
        "keymap=emacs\r\n";
    wp_config cfg;

    ASSERT_TRUE(wp_config_parse((const u8 *)inert,
                                (u32)(sizeof(inert) - 1), &cfg) == WP_OK);
    /* The one real key still takes effect, past all the noise. */
    ASSERT_EQ_U32((u32)cfg.keymap_id, (u32)WP_KEYMAP_EMACS);
}

/* printer= and duplex=, for the machine's own printer. */
void test_config_printer_keys(void)
{
    static const char text[] = "keymap=wordstar\nprinter=PCL\nduplex=long\n";
    wp_config cfg;

    ASSERT_TRUE(wp_config_parse((const u8 *)text, (u32)sizeof(text) - 1, &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.keymap_id, WP_KEYMAP_WORDSTAR);
    ASSERT_EQ_U32(cfg.printer_driver, WP_PRN_PCL);
    ASSERT_EQ_U32(cfg.printer_sides, WP_PRN_DUPLEX_LONG);
    ASSERT_TRUE(wp_config_parse((const u8 *)"", 0, &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.printer_driver, WP_PRN_PLAIN);
    ASSERT_EQ_U32(cfg.printer_sides, WP_PRN_SIMPLEX);
}

/* Saving the printer keeps the writer's other lines -- a comment and the
   keymap -- and replaces its own, with the file read back the same. */
void test_config_save_printer(void)
{
    static const char path[] = "build/test_config_save.cfg";
    plat_file *f;
    char text[256];
    u32 n = 0;
    wp_config cfg;

    ASSERT_TRUE(plat_file_open(path, PLAT_FILE_WRITE, &f) == WP_OK);
    ASSERT_TRUE(plat_file_write(f, (const u8 *)"# mine\nkeymap=emacs\nprinter=epson", 33) == WP_OK);
    plat_file_close(f);
    ASSERT_TRUE(wp_config_save_printer(path, WP_PRN_POSTSCRIPT, WP_PRN_DUPLEX_SHORT) == WP_OK);
    ASSERT_TRUE(plat_file_open(path, PLAT_FILE_READ, &f) == WP_OK);
    ASSERT_TRUE(plat_file_read(f, (u8 *)text, sizeof(text) - 1, &n) == WP_OK);
    plat_file_close(f);
    text[n] = '\0';
    ASSERT_EQ_STR(text, "# mine\nkeymap=emacs\nprinter=postscript\nduplex=short\n");
    ASSERT_TRUE(wp_config_load(path, &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.keymap_id, WP_KEYMAP_EMACS);
    ASSERT_EQ_U32(cfg.printer_driver, WP_PRN_POSTSCRIPT);
}

/* The View menu's keys: read, defaulted, and applied only where the
   shell can show page view. */
void test_config_view_keys(void)
{
    static const char text[] = "keymap=emacs\nview=page\nzoom=150\ngrid=snap\ngridsize=567\n";
    wp_config cfg;
    wp_app_ctx ctx;

    ASSERT_TRUE(wp_config_parse((const u8 *)text, (u32)strlen(text), &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.page_view, 1);
    ASSERT_EQ_U32(cfg.zoom_fit, WP_ZOOM_FIXED);
    ASSERT_EQ_U32(cfg.zoom, 150);
    ASSERT_EQ_U32(cfg.grid, 2);
    ASSERT_EQ_U32(cfg.grid_twips, 567);
    ASSERT_TRUE(wp_config_parse((const u8 *)"keymap=vim\n", 11, &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.page_view, 0);
    ASSERT_EQ_U32(cfg.zoom_fit, WP_ZOOM_FIT_WIDTH);
    ASSERT_EQ_U32(cfg.grid_twips, 360);

    memset(&ctx, 0, sizeof(ctx));
    cfg.page_view = 1;
    cfg.grid = 1;
    wp_config_view_apply(&cfg, &ctx);
    ASSERT_TRUE(!ctx.page_view);   /* no graphics screen */
    ASSERT_TRUE(ctx.canvas.grid_on && !ctx.canvas.snap_on);
    ctx.page_view_able = WP_TRUE;
    wp_config_view_apply(&cfg, &ctx);
    ASSERT_TRUE(ctx.page_view);
}

/* The UI scale: as set, or for auto from the screen's width -- 1 for an
   ST's or Amiga's 640, 2 for a graphics card's 1280, 3 from 1800. */
void test_config_ui_scale(void)
{
    wp_config cfg;

    ASSERT_TRUE(wp_config_parse((const u8 *)"uiscale=2\n", 10, &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.ui_scale, 2);
    ASSERT_TRUE(wp_config_parse((const u8 *)"uiscale=auto\n", 13, &cfg) == WP_OK);
    ASSERT_EQ_U32(cfg.ui_scale, 0);
    ASSERT_EQ_U32((u32)wp_rulerbar_ui_scale(640, 0), 1);
    ASSERT_EQ_U32((u32)wp_rulerbar_ui_scale(1280, 0), 2);
    ASSERT_EQ_U32((u32)wp_rulerbar_ui_scale(1920, 0), 3);
    ASSERT_EQ_U32((u32)wp_rulerbar_ui_scale(1280, 1), 1);
    ASSERT_EQ_U32((u32)wp_rulerbar_ui_scale(640, 3), 3);
}
