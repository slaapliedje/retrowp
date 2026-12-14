/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "format_prn.h"
#include "format_txt.h"
#include "format_rtf.h"
#include "platform.h"

/* format_prn's printouts, worked out by hand at 10 cpi and 6 lpi: 144
   twips a column, 240 a line. */

typedef struct {
    u8  buf[8192];
    u32 len;
} prn_sink;

static wp_status sink_write(void *user, const u8 *bytes, u32 len)
{
    prn_sink *k = (prn_sink *)user;
    if (k->len + len > sizeof(k->buf)) return WP_RANGE;
    memcpy(k->buf + k->len, bytes, len);
    k->len += len;
    return WP_OK;
}

/* A document of txt's paragraphs on a page `cols` columns wide and
   `lines` lines high, every margin `margin_cols`/`margin_lines`. */
static void make_doc(wp_document *doc, const char *txt, u32 cols, u32 lines,
                     u32 margin_cols, u32 margin_lines)
{
    wp_section *sec;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), doc) == WP_OK);
    sec = wp_document_section_get(doc, 0);
    sec->page_width = (i32)((cols + 2u * margin_cols) * 144u);
    sec->page_height = (i32)(lines * 240u);
    sec->margin_left = sec->margin_right = (i32)(margin_cols * 144u);
    sec->margin_top = sec->margin_bottom = (i32)(margin_lines * 240u);
}

static void set_para_style(wp_document *doc, u32 para, const wp_para_style *ps)
{
    wp_pstyle h;
    ASSERT_TRUE(wp_document_pstyle_find_or_add(doc, ps, &h) == WP_OK);
    wp_paragraph_pstyle_set(wp_section_paragraph_get(wp_document_section_get(doc, 0), para), h);
}

static wp_para_style base_style(const wp_document *doc)
{
    return *wp_document_pstyle_get(doc, doc->default_pstyle);
}

static void print_doc(const wp_document *doc, u16 codepage, prn_sink *k, u32 *pages)
{
    wp_prn_options opt;

    memset(&opt, 0, sizeof(opt));
    opt.codepage = codepage;
    k->len = 0;
    ASSERT_TRUE(format_prn_export(doc, &opt, sink_write, k, pages) == WP_OK);
}

static void assert_out(const prn_sink *k, const char *want)
{
    u32 n = (u32)strlen(want);
    ASSERT_EQ_U32(k->len, n);
    ASSERT_MEM_EQ(k->buf, want, n);
}

void test_format_prn_letter_page(void)
{
    wp_document doc;
    prn_sink k;
    u32 pages;

    /* Letter with inch margins: 65 columns from column 10, six lines of
       top margin, then the text, then the form feed. */
    make_doc(&doc, "Hello world\n", 65, 66, 10, 6);
    print_doc(&doc, 0, &k, &pages);
    ASSERT_EQ_U32(pages, 1);
    assert_out(&k, "\n\n\n\n\n\n          Hello world\n\f");
    wp_document_free(&doc);
}

void test_format_prn_crlf(void)
{
    wp_document doc;
    wp_prn_options opt;
    prn_sink k;

    make_doc(&doc, "a\nb\n", 20, 10, 0, 0);
    memset(&opt, 0, sizeof(opt));
    opt.crlf = WP_TRUE;
    k.len = 0;
    ASSERT_TRUE(format_prn_export(&doc, &opt, sink_write, &k, NULL) == WP_OK);
    assert_out(&k, "a\r\nb\r\n\f");
    wp_document_free(&doc);
}

void test_format_prn_wraps_at_words(void)
{
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "the quick brown fox jumps over the lazy dog\n", 20, 10, 0, 0);
    print_doc(&doc, 0, &k, NULL);
    assert_out(&k, "the quick brown fox\njumps over the lazy\ndog\n\f");
    wp_document_free(&doc);
}

void test_format_prn_cuts_a_long_word(void)
{
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "abcdefghijklmnopqrstuvwxy z\n", 10, 10, 0, 0);
    print_doc(&doc, 0, &k, NULL);
    assert_out(&k, "abcdefghij\nklmnopqrst\nuvwxy z\n\f");
    wp_document_free(&doc);
}

void test_format_prn_alignment(void)
{
    wp_document doc;
    wp_para_style ps;
    prn_sink k;

    make_doc(&doc, "mid\nend\none two three four\nlast line\n", 12, 20, 0, 0);
    ps = base_style(&doc);
    ps.align = WP_ALIGN_CENTER;  set_para_style(&doc, 0, &ps);
    ps.align = WP_ALIGN_RIGHT;   set_para_style(&doc, 1, &ps);
    ps.align = WP_ALIGN_JUSTIFY; set_para_style(&doc, 2, &ps);
    set_para_style(&doc, 3, &ps);
    print_doc(&doc, 0, &k, NULL);
    /* "one two" is stretched to 12 by its one gap; a paragraph's last
       line, and a one-line paragraph, are never stretched. */
    assert_out(&k, "    mid\n         end\none      two\nthree four\nlast line\n\f");
    wp_document_free(&doc);
}

void test_format_prn_indents_and_tabs(void)
{
    wp_document doc;
    wp_para_style ps;
    prn_sink k;

    make_doc(&doc, "aa bb cc dd ee\nx\ty\n", 10, 20, 0, 0);
    ps = base_style(&doc);
    ps.indent_left = 2 * 144;
    ps.indent_first = 2 * 144;
    ps.indent_right = 1 * 144;
    set_para_style(&doc, 0, &ps);
    ps = base_style(&doc);
    ps.tab_count = 1;
    ps.tab_kind[0] = WP_TAB_LEFT;
    ps.tab_pos[0] = 7 * 144;
    set_para_style(&doc, 1, &ps);
    print_doc(&doc, 0, &k, NULL);
    /* First line from column 4, the rest from 2, all ending by 9. */
    assert_out(&k, "    aa bb\n  cc dd\n  ee\nx      y\n\f");
    wp_document_free(&doc);
}

void test_format_prn_spacing(void)
{
    wp_document doc;
    wp_para_style ps;
    prn_sink k;

    make_doc(&doc, "one\ntwo\nthree\n", 20, 20, 0, 0);
    ps = base_style(&doc);
    ps.space_after = 240;        /* a line after "one" */
    set_para_style(&doc, 0, &ps);
    ps = base_style(&doc);
    ps.line_spacing = 480;       /* double: a line below each */
    set_para_style(&doc, 1, &ps);
    print_doc(&doc, 0, &k, NULL);
    assert_out(&k, "one\n\ntwo\n\nthree\n\f");
    wp_document_free(&doc);
}

void test_format_prn_pages_header_footer(void)
{
    wp_document doc;
    wp_section *sec;
    wp_span span;
    prn_sink k;
    u32 pages;

    /* Six lines a page: one of top margin, four of text, one of bottom. */
    make_doc(&doc, "1\n2\n3\n4\n5\n", 12, 6, 0, 1);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Doc|#", 5, &span) == WP_OK);
    sec->header = span;
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"- # -", 5, &span) == WP_OK);
    sec->footer = span;
    print_doc(&doc, 0, &k, &pages);
    ASSERT_EQ_U32(pages, 2);
    assert_out(&k,
        "Doc        1\n1\n2\n3\n4\n   - 1 -\n\f"
        "Doc        2\n5\n\n\n\n   - 2 -\n\f");
    wp_document_free(&doc);
}

/* A title page (M30 T30.4): the section's first page without header and
   footer, blank lines where they would be; the second has both, its
   number still 2. */
void test_format_prn_title_page(void)
{
    wp_document doc;
    wp_section *sec;
    wp_span span;
    prn_sink k;
    u32 pages;

    make_doc(&doc, "1\n2\n3\n4\n5\n", 12, 6, 0, 1);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Doc|#", 5, &span) == WP_OK);
    sec->header = span;
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"- # -", 5, &span) == WP_OK);
    sec->footer = span;
    sec->title_page = 1;
    print_doc(&doc, 0, &k, &pages);
    ASSERT_EQ_U32(pages, 2);
    assert_out(&k,
        "\n1\n2\n3\n4\n\f"
        "Doc        2\n5\n\n\n\n   - 2 -\n\f");
    wp_document_free(&doc);
}

void test_format_prn_page_break_and_top_space(void)
{
    wp_document doc;
    wp_para_style ps;
    prn_sink k;
    u32 pages;

    make_doc(&doc, "a\nb\n", 10, 10, 0, 0);
    ps = base_style(&doc);
    ps.page_break_before = 1;
    ps.space_before = 480;       /* dropped at the top of the new page */
    set_para_style(&doc, 1, &ps);
    print_doc(&doc, 0, &k, &pages);
    ASSERT_EQ_U32(pages, 2);
    assert_out(&k, "a\n\fb\n\f");
    wp_document_free(&doc);
}

void test_format_prn_encodings(void)
{
    wp_document doc;
    prn_sink k;
    /* café “ok”… € */
    const char *txt = "caf\xc3\xa9 \xe2\x80\x9cok\xe2\x80\x9d\xe2\x80\xa6 \xe2\x82\xac\n";

    make_doc(&doc, txt, 40, 10, 0, 0);
    print_doc(&doc, 0, &k, NULL);
    assert_out(&k, "caf? \"ok\"... ?\n\f");
    print_doc(&doc, 437, &k, NULL);
    assert_out(&k, "caf\x82 \"ok\"... ?\n\f");
    /* 1252 has the euro at 0x80, which a Latin-1 printer takes for a
       control code: the nearest ASCII instead. */
    print_doc(&doc, 1252, &k, NULL);
    assert_out(&k, "caf\xe9 \"ok\"... ?\n\f");
    wp_document_free(&doc);
}

void test_format_prn_empty_document(void)
{
    wp_document doc;
    prn_sink k;
    u32 pages = 99;

    make_doc(&doc, "", 20, 10, 0, 0);
    print_doc(&doc, 0, &k, &pages);
    ASSERT_EQ_U32(pages, 0);
    ASSERT_EQ_U32(k.len, 0);
    wp_document_free(&doc);
}

/* ---- Drivers ---------------------------------------------------------- */

/* Appends a run of `text` in `flags` (WP_STYLE_*) to paragraph 0. */
static void add_run(wp_document *doc, const char *text, u16 flags)
{
    wp_char_style cs = *wp_document_cstyle_get(doc, doc->default_cstyle);
    wp_cstyle h;
    wp_span span;
    u16 ri;

    cs.flags = flags;
    ASSERT_TRUE(wp_document_cstyle_find_or_add(doc, &cs, &h) == WP_OK);
    ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)text, (u32)strlen(text), &span) == WP_OK);
    ASSERT_TRUE(wp_paragraph_run_add(wp_section_paragraph_get(wp_document_section_get(doc, 0), 0),
                                     span, h, &ri) == WP_OK);
}

static void print_with(const wp_document *doc, u8 driver, u8 sides, prn_sink *k)
{
    wp_prn_options opt;

    memset(&opt, 0, sizeof(opt));
    opt.driver = driver;
    opt.sides = sides;
    k->len = 0;
    ASSERT_TRUE(format_prn_export(doc, &opt, sink_write, k, NULL) == WP_OK);
}

/* "a " then a bold "b": each driver's own codes around the bold, back to
   none by the line's end. */
void test_format_prn_epson(void)
{
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "a \n", 20, 10, 0, 0);
    add_run(&doc, "b", WP_STYLE_BOLD);
    add_run(&doc, "c", (u16)(WP_STYLE_ITALIC | WP_STYLE_UNDERLINE));
    print_with(&doc, WP_PRN_EPSON, 0, &k);
    /* reset, 1/6" lines, 10 cpi, page length 10 lines, then the line */
    assert_out(&k, "\033@\0332\033P\033C\012a \033Eb\033F\0334\033-1c\0335\033-0\n\f");
    wp_document_free(&doc);
}

void test_format_prn_pcl(void)
{
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "a \n", 20, 30, 0, 0);     /* taller than wide: portrait */
    add_run(&doc, "b", WP_STYLE_BOLD);
    print_with(&doc, WP_PRN_PCL, WP_PRN_DUPLEX_LONG, &k);
    assert_out(&k, "\033E\033&l1S\033&l0L\033&l6D\033(10U\033(s0p10h0s0b3T"
                   "\033&l0O\033&l0E"
                   "a \033(s3Bb\033(s0B\n\f\033E");
    wp_document_free(&doc);
}

/* Greek the code page lacks goes out in ISO 8859-7 through the
   printer's Greek table: Epson's table 3 (assigned once by ESC ( t),
   PCL's symbol set 12N. 437's own alpha needs no switch. */
static void print_437(const wp_document *doc, u8 driver, prn_sink *k)
{
    wp_prn_options opt;

    memset(&opt, 0, sizeof(opt));
    opt.driver = driver;
    opt.codepage = 437;
    k->len = 0;
    ASSERT_TRUE(format_prn_export(doc, &opt, sink_write, k, NULL) == WP_OK);
}

void test_format_prn_greek(void)
{
    static const u8 epson[] = "\033@\0332\033P\033C\012"
        "x\340\033(t\003\000\003\035\007\033t\003\353\033t\001y "
        "\033t\003\342\033t\001\n\f";
    static const char *pcl_line = "x\340\033(12N\353\033(10Uy \033(12N\342\033(10U\n";
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "x\xce\xb1\xce\xbby \xce\xb2\n", 20, 10, 0, 0);   /* x alpha lambda y beta */
    print_437(&doc, WP_PRN_EPSON, &k);
    ASSERT_EQ_U32(k.len, (u32)sizeof(epson) - 1u);
    ASSERT_MEM_EQ(k.buf, epson, sizeof(epson) - 1u);
    print_437(&doc, WP_PRN_PCL, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, pcl_line) != NULL);
    print_437(&doc, WP_PRN_PLAIN, &k);           /* no table to switch to */
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "x\340?y ?") != NULL);
    wp_document_free(&doc);
}

/* PostScript's Greek is Symbol's (ps_greek.h), a cell a letter like the
   Courier around it and centred in its cell (the prolog's G); an accent is Courier's, over its letter's cell, and
   bold Greek is shown twice. */
void test_format_prn_greek_postscript(void)
{
    wp_document doc;
    prn_sink k;
    const char *t;
    FILE *f;

    make_doc(&doc, "x\xce\xb1\xce\xbb \xce\xac\xce\x90\n", 20, 10, 1, 1);   /* x alpha lambda, alpha-tonos iota-dialytika-tonos */
    add_run(&doc, "\xce\xb2", WP_STYLE_BOLD);                                    /* bold beta */
    print_with(&doc, WP_PRN_POSTSCRIPT, 0, &k);
    ASSERT_TRUE(k.len < sizeof(k.buf));
    k.buf[k.len] = 0;
    t = (const char *)k.buf;
    ASSERT_TRUE(strstr(t, "/FG { /Symbol findfont 12.0 scalefont setfont } bind def\n") != NULL);
    ASSERT_TRUE(strstr(t, "F0 7.2 99.0 M (x) S\nFG 14.4 99.0 M (al) G\n") != NULL);
    ASSERT_TRUE(strstr(t, "FG 36.0 99.0 M (a) G\nF0 36.0 99.8 M (\\264) S\n") != NULL);
    ASSERT_TRUE(strstr(t, "FG 43.2 99.0 M (i) G\nF0 43.2 99.0 M (\\250) S\nF0 43.2 101.5 M (\\264) S\n") != NULL);
    ASSERT_TRUE(strstr(t, "FG 50.4 99.0 M (b) G\nFG 50.8 99.0 M (b) G\n") != NULL);
    f = fopen("build/test_format_prn_greek.ps", "wb");
    if (f != NULL) { (void)fwrite(k.buf, 1, k.len, f); (void)fclose(f); }
    wp_document_free(&doc);
}

/* Cyrillic the code page lacks goes out through the printer's Cyrillic
   set: Epson's table 2 made PC866 (ESC ( t 3 0 2 14 0, once), PCL's
   ISO 8859-5 (10N). With no set, a letter the shape of a Latin one is
   that letter, and the rest '?'. */
void test_format_prn_cyrillic(void)
{
    static const u8 epson[] = "\033@\0332\033P\033C\012"
        "x\033(t\003\000\002\016\000\033t\002\214\250\033t\001y "
        "\033t\002\206\033t\001\n\f";
    static const char *pcl_line = "x\033(10N\274\330\033(10Uy \033(10N\266\033(10U\n";
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "x\xd0\x9c\xd0\xb8y \xd0\x96\n", 20, 10, 0, 0);   /* x Ми y Ж */
    print_437(&doc, WP_PRN_EPSON, &k);
    ASSERT_EQ_U32(k.len, (u32)sizeof(epson) - 1u);
    ASSERT_MEM_EQ(k.buf, epson, sizeof(epson) - 1u);
    print_437(&doc, WP_PRN_PCL, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, pcl_line) != NULL);
    print_437(&doc, WP_PRN_PLAIN, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "xM?y ?") != NULL);
    wp_document_free(&doc);

    /* The numero sign is in both sets: PC866's FC, ISO 8859-5's F0. */
    make_doc(&doc, "\xe2\x84\x96" "5\n", 20, 10, 0, 0);
    print_437(&doc, WP_PRN_PCL, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "\033(10N\360\033(10U5") != NULL);
    print_437(&doc, WP_PRN_EPSON, &k);                /* its table assignment has NULs: the end */
    ASSERT_TRUE(k.len > 10 && memcmp(k.buf + k.len - 10, "\033t\002\374\033t\0015\n\f", 10) == 0);
    wp_document_free(&doc);
}

/* PostScript's Cyrillic is /WPCyrG, RetroWP's own letters 128 up from
   /WPCyr's codes, centred in Courier's cells; a Latin-shaped letter is
   Courier's, and Ё is Courier's E with /WPCyr's dialytika over it. A
   Latin document carries no Cyrillic font. */
void test_format_prn_cyrillic_postscript(void)
{
    wp_document doc;
    prn_sink k;
    const char *t;
    FILE *f;

    make_doc(&doc, "x\xd0\x9c\xd0\xb8 \xd0\x81\xd0\xb6\n", 20, 10, 1, 1);   /* x Ми Ёж */
    add_run(&doc, "\xd0\x96", WP_STYLE_BOLD);                                    /* bold Ж */
    print_with(&doc, WP_PRN_POSTSCRIPT, 0, &k);
    ASSERT_TRUE(k.len < sizeof(k.buf));
    k.buf[k.len] = 0;
    t = (const char *)k.buf;
    ASSERT_TRUE(strstr(t, "/WPCyr 8 dict") != NULL);
    ASSERT_TRUE(strstr(t, "/WPCyrG exch definefont pop /WPCyrGO /WPCyrG RO\n") != NULL);
    ASSERT_TRUE(strstr(t, "/FC { /WPCyrG findfont 9.3 scalefont setfont } bind def\n") != NULL);
    ASSERT_TRUE(strstr(t, "F0 7.2 99.0 M (xM) S\nFC 21.6 99.0 M (\\") != NULL);
    ASSERT_TRUE(strstr(t, "F0 36.0 99.0 M (E) G\nFC 36.0 99.0 M (\\") != NULL);
    ASSERT_TRUE(strstr(t, "FC 50.4 99.0 M (\\") != NULL && strstr(t, "FC 50.8 99.0 M (\\") != NULL);
    f = fopen("build/test_format_prn_cyrillic.ps", "wb");
    if (f != NULL) { (void)fwrite(k.buf, 1, k.len, f); (void)fclose(f); }
    wp_document_free(&doc);

    make_doc(&doc, "plain\n", 20, 10, 1, 1);
    print_with(&doc, WP_PRN_POSTSCRIPT, 0, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "WPCyr") == NULL);
    wp_document_free(&doc);
}

/* PCL's paper code follows the section's page: Letter is 2, A4 26, and a
   page wider than tall is landscape. */
void test_format_prn_pcl_paper(void)
{
    wp_document doc;
    wp_section *sec;
    prn_sink k;

    make_doc(&doc, "a\n", 20, 10, 0, 0);
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 16838;  sec->page_height = 11906;     /* A4, on its side */
    print_with(&doc, WP_PRN_PCL, 0, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "\033&l26A\033&l1O") != NULL);
    ASSERT_TRUE(strstr((const char *)k.buf, "\033&l0S") != NULL);
    wp_document_free(&doc);
}

void test_format_prn_amiga(void)
{
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "a \n", 20, 10, 0, 0);
    add_run(&doc, "b", WP_STYLE_BOLD);
    print_with(&doc, WP_PRN_AMIGA, 0, &k);
    assert_out(&k, "\033#1\033[0w\033[1z" "a \033[1mb\033[22m\n\f");
    wp_document_free(&doc);
}

/* PostScript: a page description on the same grid -- Courier faces,
   each line moved to its place, duplex through setpagedevice, a page
   per showpage. Checked by its parts, not byte for byte. */
void test_format_prn_postscript(void)
{
    wp_document doc;
    prn_sink k;
    const char *t;

    make_doc(&doc, "a (x)\n", 20, 10, 1, 1);
    add_run(&doc, "b", WP_STYLE_BOLD);
    add_run(&doc, "u", WP_STYLE_UNDERLINE);
    print_with(&doc, WP_PRN_POSTSCRIPT, WP_PRN_DUPLEX_SHORT, &k);
    ASSERT_TRUE(k.len < sizeof(k.buf));
    k.buf[k.len] = 0;
    t = (const char *)k.buf;
    ASSERT_TRUE(strncmp(t, "%!PS-Adobe-3.0\n", 15) == 0);
    ASSERT_TRUE(strstr(t, "/F1n /Courier-Bold RE") != NULL);
    ASSERT_TRUE(strstr(t, "<< /Duplex true /Tumble true >> setpagedevice") != NULL);
    /* 22 columns of 7.2 pt by 10 lines of 12 pt */
    ASSERT_TRUE(strstr(t, "%%Page: 1 1\n<< /PageSize [158.4 120.0] >> setpagedevice") != NULL);
    /* a left margin of one column (7.2 pt); one line of top margin, then
       the baseline 9 pt into its 12 pt line: 120 - 12 - 9 = 99 */
    ASSERT_TRUE(strstr(t, "F0 7.2 99.0 M (a \\(x\\)) S\n") != NULL);
    ASSERT_TRUE(strstr(t, "F1 43.2 99.0 M (b) S\n") != NULL);
    ASSERT_TRUE(strstr(t, "7.2 50.4 97.5 U F0 50.4 99.0 M (u) S\n") != NULL);
    ASSERT_TRUE(strstr(t, "showpage\n%%EOF\n") != NULL);
    wp_document_free(&doc);
}

/* No pages, no bytes -- not even a driver's reset. */
void test_format_prn_driver_empty(void)
{
    wp_document doc;
    prn_sink k;

    make_doc(&doc, "", 20, 10, 0, 0);
    print_with(&doc, WP_PRN_PCL, 0, &k);
    ASSERT_EQ_U32(k.len, 0);
    wp_document_free(&doc);
}

static wp_status file_write(void *user, const u8 *bytes, u32 len)
{
    return plat_file_write((plat_file *)user, bytes, len);
}

/* A Letter page in PostScript, kept as build/test_format_prn.ps for an
   interpreter to render (Ghostscript checks it as a real program). */
void test_format_prn_postscript_file(void)
{
    wp_document doc;
    wp_section *sec;
    wp_para_style ps;
    wp_span span;
    wp_prn_options opt;
    plat_file *f;
    u32 pages = 0;

    make_doc(&doc, "RetroWP\nThis line has \n", 65, 66, 10, 6);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"RetroWP|PostScript test", 23, &span) == WP_OK);
    sec->header = span;
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Page #", 6, &span) == WP_OK);
    sec->footer = span;
    ps = base_style(&doc);
    ps.align = WP_ALIGN_CENTER;
    set_para_style(&doc, 0, &ps);
    {
        /* paragraph 0 bold; paragraph 1 gets bold, italic, underline runs */
        wp_paragraph *p0 = wp_section_paragraph_get(sec, 0);
        wp_char_style cs = *wp_document_cstyle_get(&doc, doc.default_cstyle);
        wp_cstyle h;
        wp_paragraph *p1 = wp_section_paragraph_get(sec, 1);
        u16 ri;
        cs.flags = WP_STYLE_BOLD;
        ASSERT_TRUE(wp_document_cstyle_find_or_add(&doc, &cs, &h) == WP_OK);
        wp_run_cstyle_set(p0, 0, h);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"bold", 4, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(p1, span, h, &ri) == WP_OK);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)", ", 2, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(p1, span, doc.default_cstyle, &ri) == WP_OK);
        cs.flags = WP_STYLE_ITALIC;
        ASSERT_TRUE(wp_document_cstyle_find_or_add(&doc, &cs, &h) == WP_OK);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"italic", 6, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(p1, span, h, &ri) == WP_OK);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)" and ", 5, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(p1, span, doc.default_cstyle, &ri) == WP_OK);
        cs.flags = WP_STYLE_UNDERLINE;
        ASSERT_TRUE(wp_document_cstyle_find_or_add(&doc, &cs, &h) == WP_OK);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"underlined words", 16, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(p1, span, h, &ri) == WP_OK);
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)" -- caf\xc3\xa9.", 10, &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(p1, span, doc.default_cstyle, &ri) == WP_OK);
    }
    memset(&opt, 0, sizeof(opt));
    opt.driver = WP_PRN_POSTSCRIPT;
    ASSERT_TRUE(plat_file_open("build/test_format_prn.ps", PLAT_FILE_WRITE, &f) == WP_OK);
    ASSERT_TRUE(format_prn_export(&doc, &opt, file_write, f, &pages) == WP_OK);
    plat_file_close(f);
    ASSERT_EQ_U32(pages, 1);
    wp_document_free(&doc);
}

/* A boxed paragraph on a 20-column page, indented two columns each side
   with no spacing to the rules: the left rule in column 1, the right in
   column 18 (the text column's end), the top and bottom rules lines of
   their own. Code page 437 draws them in box-drawing characters; plain
   ASCII in + - |. Lines end LF (crlf off). */
void test_format_prn_border_box(void)
{
    wp_document doc;
    prn_sink k;
    u32 pages;
    wp_para_style ps;

    make_doc(&doc, "Alpha\n", 20, 10, 0, 0);
    ps = base_style(&doc);
    ps.indent_left = ps.indent_right = 288;
    ps.border_sides = WP_BORDER_BOX;
    set_para_style(&doc, 0, &ps);

    print_doc(&doc, 437, &k, &pages);
    assert_out(&k, " \xDA\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xBF\n"
                   " \xB3" "Alpha           \xB3\n"
                   " \xC0\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xD9\n\f");
    print_doc(&doc, 0, &k, &pages);
    assert_out(&k, " +----------------+\n"
                   " |Alpha           |\n"
                   " +----------------+\n\f");
    wp_document_free(&doc);
}

/* A table row on a 20-column page: two ruled cells of 10 columns, no
   gap, side by side -- the rules at each cell's edge, a rule line above
   and below; box drawing in code page 437, + - | in ASCII. */
void test_format_prn_table(void)
{
    static const char rtf[] =
        "{\\rtf1\\ansi\\trowd"
        "\\clbrdrt\\brdrs\\clbrdrl\\brdrs\\clbrdrb\\brdrs\\clbrdrr\\brdrs\\cellx1440"
        "\\clbrdrt\\brdrs\\clbrdrl\\brdrs\\clbrdrb\\brdrs\\clbrdrr\\brdrs\\cellx2880"
        "\\intbl Alpha\\cell B\\cell\\row}";
    wp_document doc;
    wp_section *sec;
    prn_sink k;
    u32 pages;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    sec->page_width = 20 * 144;
    sec->page_height = 10 * 240;
    sec->margin_left = sec->margin_right = sec->margin_top = sec->margin_bottom = 0;
    print_doc(&doc, 437, &k, &pages);
    assert_out(&k, "\xDA\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC2\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xBF\n"
                   "\xB3" "Alpha    \xB3" "B        \xB3\n"
                   "\xC0\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC1\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xD9\n\f");
    print_doc(&doc, 0, &k, &pages);
    assert_out(&k, "+---------+---------+\n"
                   "|Alpha    |B        |\n"
                   "+---------+---------+\n\f");
    wp_document_free(&doc);
}

/* -- Japanese (M27 T27.6) --------------------------------------------- */

#include "wideglyph.h"

static void dump(const char *path, const prn_sink *k)
{
    FILE *f = fopen(path, "wb");
    if (f != NULL) { (void)fwrite(k->buf, 1, k->len, f); (void)fclose(f); }
}

static const u8 *find_bytes(const u8 *hay, u32 n, const u8 *pat, u32 m)
{
    u32 i;
    for (i = 0; i + m <= n; i++) if (memcmp(hay + i, pat, m) == 0) return hay + i;
    return NULL;
}

/* A character is two cells, drawn: 24-pin graphics of exactly two cells'
   dots (Epson), raster with the cursor put back and two spaces (PCL), a
   Type 3 glyph (PostScript); "??" where the driver has no way. The
   letters either side keep their columns. */
void test_format_prn_japanese(void)
{
    static const char text[] = "a\xe6\xbc\xa2" "b\n";              /* a漢b */
    static const u8 ehead[] = { 'a', 0x1B, '*', 39, 36, 0 };
    wp_document doc;
    prn_sink k;
    const u8 *p;
    const u16 *g;
    u16 rows[16];
    u32 r;

    rp_wide_set_file("build/WPCJK.FNT");
    g = rp_wide_rows(0x6F22);
    ASSERT_TRUE(g != NULL);
    memcpy(rows, g, sizeof(rows));
    make_doc(&doc, text, 20, 10, 1, 1);

    print_437(&doc, WP_PRN_EPSON, &k);
    dump("build/test_prn_ja.esc", &k);
    p = find_bytes(k.buf, k.len, ehead, sizeof(ehead));
    ASSERT_TRUE(p != NULL);
    ASSERT_EQ_U32(p[6 + 36 * 3], 'b');                              /* 36 columns, then b */
    /* column 7's first pin is row 0's bit 0 (6 blank columns): rows[0] = 0x1110 */
    for (r = 0; r < 24; r++) {
        u32 pin = p[6 + (6 + 3 * 24 / 16 + 1) * 3 + (r >> 3)] & (0x80u >> (r & 7u));
        u32 col = (3u * 24u / 16u + 1u) * 16u / 24u;
        ASSERT_TRUE((pin != 0) == ((rows[r * 2u / 3u] & (0x8000u >> col)) != 0));
    }

    print_437(&doc, WP_PRN_PCL, &k);
    dump("build/test_prn_ja.pcl", &k);
    k.buf[k.len] = 0;
    p = find_bytes(k.buf, k.len, (const u8 *)"a\033&f0S\033*p-42y+6X\033*t100R\033*r1A\033*b3W", 33);
    ASSERT_TRUE(p != NULL);
    ASSERT_EQ_U32(p[33], rows[0] >> 8);
    ASSERT_EQ_U32(p[34], rows[0] & 0xFF);
    ASSERT_TRUE(find_bytes(k.buf, k.len, (const u8 *)"\033*rB\033&f1S  b", 12) != NULL);

    print_with(&doc, WP_PRN_POSTSCRIPT, 0, &k);
    dump("build/test_prn_ja.ps", &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "/WPJ6F JN 16#22 <") != NULL);
    ASSERT_TRUE(strstr((const char *)k.buf, "/WPJ6F 12.0 JF") != NULL);
    ASSERT_TRUE(strstr((const char *)k.buf, "(\\042)") != NULL || strstr((const char *)k.buf, "(\") S") != NULL);

    print_437(&doc, WP_PRN_PLAIN, &k);
    k.buf[k.len] = 0;
    ASSERT_TRUE(strstr((const char *)k.buf, "a??b") != NULL);
    wp_document_free(&doc);
    rp_wide_release();
}

/* Lines break between characters, two cells each, by the kinsoku rules:
   あいうえお。か at ten columns (five characters) is あいうえ / お。か, the
   stop kept off the line's start. */
void test_format_prn_japanese_wraps(void)
{
    wp_document doc;
    prn_sink k;
    u32 lines = 0, i, seen = 0, at1 = 0;

    rp_wide_set_file("build/WPCJK.FNT");
    make_doc(&doc, "\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\xe3\x80\x82\xe3\x81\x8b\n", 10, 10, 1, 1);
    print_437(&doc, WP_PRN_EPSON, &k);
    for (i = 0; i + 4 < k.len; i++) {
        if (k.buf[i] == 0x1B && k.buf[i + 1] == '*') {
            seen++;
            if (lines == 0) at1 = seen;
            i += 4 + k.buf[i + 3] * 3u;
        } else if (k.buf[i] == '\n' && seen > 0) lines++;
    }
    ASSERT_EQ_U32(seen, 7);
    ASSERT_EQ_U32(at1, 4);
    ASSERT_TRUE(lines >= 1);
    wp_document_free(&doc);
    rp_wide_release();
}
