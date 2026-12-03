/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "test.h"
#include "format_txt.h"
#include "platform.h"

#define FIXTURE_CAP 4096

static wp_status read_fixture(const char *path, u8 *buf, u32 cap, u32 *out_len)
{
    plat_file *f;
    wp_status st;

    st = plat_file_open(path, PLAT_FILE_READ, &f);
    if (st != WP_OK) return st;
    st = plat_file_read(f, buf, cap, out_len);
    plat_file_close(f);
    return st;
}

/* Fixtures already in canonical form (LF-only, every line including the
   last terminated by '\n') must round-trip byte-for-byte through
   export -> import -> export. See docs/formats/txt.md. */
static void assert_roundtrips(const char *path)
{
    u8 original[FIXTURE_CAP];
    u32 original_len;
    wp_document doc;
    u8 exported[FIXTURE_CAP];
    u32 exported_len;

    ASSERT_TRUE(read_fixture(path, original, FIXTURE_CAP, &original_len) == WP_OK);
    ASSERT_TRUE(format_txt_import(original, original_len, &doc) == WP_OK);
    ASSERT_TRUE(format_txt_export(&doc, exported, FIXTURE_CAP, &exported_len) == WP_OK);

    ASSERT_EQ_U32(exported_len, original_len);
    ASSERT_MEM_EQ(exported, original, original_len);

    wp_document_free(&doc);
}

void test_format_txt_roundtrip_simple(void)
{
    assert_roundtrips("host/tests/fixtures/simple.txt");
}

void test_format_txt_roundtrip_empty(void)
{
    assert_roundtrips("host/tests/fixtures/empty.txt");
}

void test_format_txt_roundtrip_multi_para(void)
{
    assert_roundtrips("host/tests/fixtures/multi_para.txt");
}

void test_format_txt_roundtrip_blank_lines(void)
{
    assert_roundtrips("host/tests/fixtures/blank_lines.txt");
}

void test_format_txt_roundtrip_unicode(void)
{
    assert_roundtrips("host/tests/fixtures/unicode.txt");
}

void test_format_txt_import_no_trailing_newline(void)
{
    u8 original[FIXTURE_CAP];
    u32 original_len;
    wp_document doc;
    wp_section *sec;
    wp_paragraph *para;
    wp_run *run;

    ASSERT_TRUE(read_fixture("host/tests/fixtures/no_trailing_newline.txt",
                             original, FIXTURE_CAP, &original_len) == WP_OK);
    ASSERT_TRUE(format_txt_import(original, original_len, &doc) == WP_OK);

    ASSERT_EQ_U32(doc.section_count, 1);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(sec->para_count, 1);

    para = wp_section_paragraph_get(sec, 0);
    ASSERT_EQ_U32(para->run_count, 1);
    run = wp_paragraph_run_get(para, 0);
    ASSERT_EQ_U32(run->text.length, 17);
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, run->text), "No newline at end", 17);

    wp_document_free(&doc);
}

void test_format_txt_import_crlf(void)
{
    u8 original[FIXTURE_CAP];
    u32 original_len;
    wp_document doc;
    wp_section *sec;
    wp_paragraph *para;
    wp_run *run;

    ASSERT_TRUE(read_fixture("host/tests/fixtures/crlf.txt",
                             original, FIXTURE_CAP, &original_len) == WP_OK);
    ASSERT_TRUE(format_txt_import(original, original_len, &doc) == WP_OK);

    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(sec->para_count, 2);

    para = wp_section_paragraph_get(sec, 0);
    run = wp_paragraph_run_get(para, 0);
    ASSERT_EQ_U32(run->text.length, 13); /* "CRLF line one" -- no \r included */
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, run->text), "CRLF line one", 13);

    para = wp_section_paragraph_get(sec, 1);
    run = wp_paragraph_run_get(para, 0);
    ASSERT_EQ_U32(run->text.length, 13);
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, run->text), "CRLF line two", 13);

    wp_document_free(&doc);
}

void test_format_txt_import_empty_creates_zero_paragraphs(void)
{
    wp_document doc;
    wp_section *sec;

    ASSERT_TRUE(format_txt_import((const u8 *)"", 0, &doc) == WP_OK);
    ASSERT_EQ_U32(doc.section_count, 1);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(sec->para_count, 0);

    wp_document_free(&doc);
}

void test_format_txt_export_reports_size_on_overflow(void)
{
    wp_document doc;
    u8 tiny[1];
    u32 needed;

    ASSERT_TRUE(format_txt_import((const u8 *)"hi\n", 3, &doc) == WP_OK);

    ASSERT_TRUE(format_txt_export(&doc, tiny, 0, &needed) == WP_RANGE);
    ASSERT_EQ_U32(needed, 3);

    ASSERT_TRUE(format_txt_export(&doc, tiny, 1, &needed) == WP_RANGE);
    ASSERT_EQ_U32(needed, 3);

    wp_document_free(&doc);
}

/* A Russian text file in 866, 1251 or KOI8-R is told by its small
   letters and turned to UTF-8; UTF-8 and a western file's accents are
   left as they are. */
void test_format_txt_guesses_cyrillic_code_pages(void)
{
    static const char ru866[] = "\x91\xea\xa5\xe8\xec \xa6\xa5 \xa5\xe9\xf1 \xed\xe2\xa8\xe5 \xac\xef\xa3\xaa\xa8\xe5 \xe4\xe0\xa0\xad\xe6\xe3\xa7\xe1\xaa\xa8\xe5 \xa1\xe3\xab\xae\xaa, \xa4\xa0 \xa2\xeb\xaf\xa5\xa9 \xe7\xa0\xee.";
    static const char ru1251[] = "\xd1\xfa\xe5\xf8\xfc \xe6\xe5 \xe5\xf9\xb8 \xfd\xf2\xe8\xf5 \xec\xff\xe3\xea\xe8\xf5 \xf4\xf0\xe0\xed\xf6\xf3\xe7\xf1\xea\xe8\xf5 \xe1\xf3\xeb\xee\xea, \xe4\xe0 \xe2\xfb\xef\xe5\xe9 \xf7\xe0\xfe.";
    static const char rukoi8[] = "\xf3\xdf\xc5\xdb\xd8 \xd6\xc5 \xc5\xdd\xa3 \xdc\xd4\xc9\xc8 \xcd\xd1\xc7\xcb\xc9\xc8 \xc6\xd2\xc1\xce\xc3\xd5\xda\xd3\xcb\xc9\xc8 \xc2\xd5\xcc\xcf\xcb, \xc4\xc1 \xd7\xd9\xd0\xc5\xca \xde\xc1\xc0.";
    static const char uk1251[] = "\xd7\xf3\xba\xf8 \xbf\xf5, \xe4\xee\xf6\xfe, \xe3\xe0\? \xca\xf3\xec\xe5\xe4\xed\xe0 \xe6 \xf2\xe8, \xef\xf0\xee\xf9\xe0\xe9\xf1\xff \xe1\xe5\xe7 \xb4\xee\xeb\xfc\xf4\xb3\xe2!";
    static const char fr8859[] = "Le caf\xe9 \xe9tait tr\xe8s pr\xe8s de la fen\xeatre, o\xf9 la t\xeate";
    static const char ru_utf8[] = "\xd0\xa1\xd1\x8a\xd0\xb5\xd1\x88\xd1\x8c \xd0\xb6\xd0\xb5 \xd0\xb5\xd1\x89\xd1\x91 \xd1\x8d\xd1\x82\xd0\xb8\xd1\x85 \xd0\xbc\xd1\x8f\xd0\xb3\xd0\xba\xd0\xb8\xd1\x85 \xd1\x84\xd1\x80\xd0\xb0\xd0\xbd\xd1\x86\xd1\x83\xd0\xb7\xd1\x81\xd0\xba\xd0\xb8\xd1\x85 \xd0\xb1\xd1\x83\xd0\xbb\xd0\xbe\xd0\xba, \xd0\xb4\xd0\xb0 \xd0\xb2\xd1\x8b\xd0\xbf\xd0\xb5\xd0\xb9 \xd1\x87\xd0\xb0\xd1\x8e.";
    static const char ja_utf8[] = "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x81\xae\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88\xe3\x80\x82\xe3\x80\x8c\xe3\x81\x93\xe3\x82\x93\xe3\x81\xab\xe3\x81\xa1\xe3\x81\xaf\xe3\x80\x81\xe4\xb8\x96\xe7\x95\x8c\xef\xbc\x81\xe3\x80\x8d\x0a\xe3\x81\xb2\xe3\x82\x89\xe3\x81\x8c\xe3\x81\xaa\xe3\x80\x80\xe3\x82\xab\xe3\x82\xbf\xe3\x82\xab\xe3\x83\x8a\xe3\x80\x80\xe6\xbc\xa2\xe5\xad\x97 ABC xyz\x0a\xe5\x90\xbe\xe8\xbc\xa9\xe3\x81\xaf\xe7\x8c\xab\xe3\x81\xa7\xe3\x81\x82\xe3\x82\x8b\xe3\x80\x82\xe5\x90\x8d\xe5\x89\x8d\xe3\x81\xaf\xe3\x81\xbe\xe3\x81\xa0\xe7\x84\xa1\xe3\x81\x84\xe3\x80\x82\xe3\x81\xa9\xe3\x81\x93\xe3\x81\xa7\xe7\x94\x9f\xe3\x82\x8c\xe3\x81\x9f\xe3\x81\x8b\xe3\x81\xa8\xe3\x82\x93\xe3\x81\xa8\xe8\xa6\x8b\xe5\xbd\x93\xe3\x81\x8c\xe3\x81\xa4\xe3\x81\x8b\xe3\x81\xac\xe3\x80\x82\xe4\xbd\x95\xe3\x81\xa7\xe3\x82\x82\xe8\x96\x84\xe6\x9a\x97\xe3\x81\x84\xe3\x81\x98\xe3\x82\x81\xe3\x81\x98\xe3\x82\x81\xe3\x81\x97\xe3\x81\x9f\xe6\x89\x80\xe3\x81\xa7\xe3\x83\x8b\xe3\x83\xa3\xe3\x83\xbc\xe3\x83\x8b\xe3\x83\xa3\xe3\x83\xbc\xe6\xb3\xa3\xe3\x81\x84\xe3\x81\xa6\xe3\x81\x84\xe3\x81\x9f\xe4\xba\x8b\xe3\x81\xa0\xe3\x81\x91\xe3\x81\xaf\xe8\xa8\x98\xe6\x86\xb6\xe3\x81\x97\xe3\x81\xa6\xe3\x81\x84\xe3\x82\x8b\xe3\x80\x82\x0a\xef\xbc\xa6\xef\xbd\x95\xef\xbd\x8c\xef\xbd\x8c\xe3\x80\x80\xef\xbd\x97\xef\xbd\x89\xef\xbd\x84\xef\xbd\x94\xef\xbd\x88\xe3\x80\x80\xef\xbc\x91\xef\xbc\x92\xef\xbc\x93 and \xce\x95\xce\xbb\xce\xbb\xce\xb7\xce\xbd\xce\xb9\xce\xba\xce\xac, \xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82.\x0a";
    wp_document doc;
    const wp_paragraph *para;
    u32 len;

    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)ru866, (u32)strlen(ru866)), 866);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)ru1251, (u32)strlen(ru1251)), 1251);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)rukoi8, (u32)strlen(rukoi8)), 20866);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)uk1251, (u32)strlen(uk1251)), 1251);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)fr8859, (u32)strlen(fr8859)), 0);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)ru_utf8, (u32)strlen(ru_utf8)), 0);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)"plain", 5), 0);
    /* Japanese in UTF-8, ideographic space and fullwidth forms too (M27):
       not a Cyrillic code page. */
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)ja_utf8, (u32)strlen(ja_utf8)), 0);

    ASSERT_TRUE(format_txt_import_codepage((const u8 *)rukoi8, (u32)strlen(rukoi8), 20866, &doc) == WP_OK);
    para = &doc.sections[0].paras[0];
    len = para->runs[0].text.length;
    ASSERT_EQ_U32(len, (u32)strlen(ru_utf8));
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, para->runs[0].text), ru_utf8, len);
    wp_document_free(&doc);
}

/* -- Japanese's old sets (M27 T27.7) ---------------------------------- */

#include "jis.h"
#include "format_ws.h"

static void ja_reads(const char *bytes, u32 len, u16 set, const char *want)
{
    wp_document doc;
    const wp_paragraph *para;
    u32 n;

    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)bytes, len), set);
    ASSERT_TRUE(format_ws_looks_like((const u8 *)bytes, len) == WP_FALSE);
    ASSERT_TRUE(format_txt_import_codepage((const u8 *)bytes, len, set, &doc) == WP_OK);
    para = &doc.sections[0].paras[0];
    n = para->runs[0].text.length;
    ASSERT_EQ_U32(n, (u32)strlen(want) - 1u);                   /* less the newline */
    ASSERT_MEM_EQ(wp_strpool_get(&doc.strings, para->runs[0].text), want, n);
    wp_document_free(&doc);
}

/* The same text in Shift-JIS, EUC-JP and ISO-2022-JP, told apart and read;
   with no table it says so; a UTF-8 file is UTF-8. */
void test_format_txt_japanese_sets(void)
{
    static const char sj[] = "\x93""\xfa""\x96""{\x8c""\xea""\x82""\xcc""\x95""\xb6""\x8f""\xcd""\x81""B\x81""u\x8c""\xe1""\x94""y\x82""\xcd""\x94""L\x82""\xc5""\x82""\xa0""\x82""\xe9""\x81""v\x82""\xc6""\x8c""\xbe""\x82""\xc1""\x82""\xbd""\x81""B\x96""\xbc""\x91""O\x82""\xcd""\x82""\xdc""\x82""\xbe""\x96""\xb3""\x82""\xa2""\x81""B\xca""\xdd""\xb6""\xb8"" ABC \x81""`\x87""@\x0a""";
    static const char eu[] = "\xc6""\xfc""\xcb""\xdc""\xb8""\xec""\xa4""\xce""\xca""\xb8""\xbe""\xcf""\xa1""\xa3""\xa1""\xd6""\xb8""\xe3""\xc7""\xda""\xa4""\xcf""\xc7""\xad""\xa4""\xc7""\xa4""\xa2""\xa4""\xeb""\xa1""\xd7""\xa4""\xc8""\xb8""\xc0""\xa4""\xc3""\xa4""\xbf""\xa1""\xa3""\xcc""\xbe""\xc1""\xb0""\xa4""\xcf""\xa4""\xde""\xa4""\xc0""\xcc""\xb5""\xa4""\xa4""\xa1""\xa3""\x8e""\xca""\x8e""\xdd""\x8e""\xb6""\x8e""\xb8"" ABC \xa1""\xc1""\x0a""";
    static const char iso[] = "\x1b""$BF|K\x5c""8l$NJ8>O!#!V8cGZ$OG-$G$\x22""$k!W$H8@$C$\x3f""!#L>A0$O$^$@L5$$!#\x1b""(B ABC \x1b""$B!A\x1b""(B\x0a""";
    static const char u8sj[] = "\xe6""\x97""\xa5""\xe6""\x9c""\xac""\xe8""\xaa""\x9e""\xe3""\x81""\xae""\xe6""\x96""\x87""\xe7""\xab""\xa0""\xe3""\x80""\x82""\xe3""\x80""\x8c""\xe5""\x90""\xbe""\xe8""\xbc""\xa9""\xe3""\x81""\xaf""\xe7""\x8c""\xab""\xe3""\x81""\xa7""\xe3""\x81""\x82""\xe3""\x82""\x8b""\xe3""\x80""\x8d""\xe3""\x81""\xa8""\xe8""\xa8""\x80""\xe3""\x81""\xa3""\xe3""\x81""\x9f""\xe3""\x80""\x82""\xe5""\x90""\x8d""\xe5""\x89""\x8d""\xe3""\x81""\xaf""\xe3""\x81""\xbe""\xe3""\x81""\xa0""\xe7""\x84""\xa1""\xe3""\x81""\x84""\xe3""\x80""\x82""\xef""\xbe""\x8a""\xef""\xbe""\x9d""\xef""\xbd""\xb6""\xef""\xbd""\xb8"" ABC \xef""\xbd""\x9e""\xe2""\x91""\xa0""\x0a""";
    static const char u8eu[] = "\xe6""\x97""\xa5""\xe6""\x9c""\xac""\xe8""\xaa""\x9e""\xe3""\x81""\xae""\xe6""\x96""\x87""\xe7""\xab""\xa0""\xe3""\x80""\x82""\xe3""\x80""\x8c""\xe5""\x90""\xbe""\xe8""\xbc""\xa9""\xe3""\x81""\xaf""\xe7""\x8c""\xab""\xe3""\x81""\xa7""\xe3""\x81""\x82""\xe3""\x82""\x8b""\xe3""\x80""\x8d""\xe3""\x81""\xa8""\xe8""\xa8""\x80""\xe3""\x81""\xa3""\xe3""\x81""\x9f""\xe3""\x80""\x82""\xe5""\x90""\x8d""\xe5""\x89""\x8d""\xe3""\x81""\xaf""\xe3""\x81""\xbe""\xe3""\x81""\xa0""\xe7""\x84""\xa1""\xe3""\x81""\x84""\xe3""\x80""\x82""\xef""\xbe""\x8a""\xef""\xbe""\x9d""\xef""\xbd""\xb6""\xef""\xbd""\xb8"" ABC \xef""\xbd""\x9e""\x0a""";
    static const char u8iso[] = "\xe6""\x97""\xa5""\xe6""\x9c""\xac""\xe8""\xaa""\x9e""\xe3""\x81""\xae""\xe6""\x96""\x87""\xe7""\xab""\xa0""\xe3""\x80""\x82""\xe3""\x80""\x8c""\xe5""\x90""\xbe""\xe8""\xbc""\xa9""\xe3""\x81""\xaf""\xe7""\x8c""\xab""\xe3""\x81""\xa7""\xe3""\x81""\x82""\xe3""\x82""\x8b""\xe3""\x80""\x8d""\xe3""\x81""\xa8""\xe8""\xa8""\x80""\xe3""\x81""\xa3""\xe3""\x81""\x9f""\xe3""\x80""\x82""\xe5""\x90""\x8d""\xe5""\x89""\x8d""\xe3""\x81""\xaf""\xe3""\x81""\xbe""\xe3""\x81""\xa0""\xe7""\x84""\xa1""\xe3""\x81""\x84""\xe3""\x80""\x82"" ABC \xef""\xbd""\x9e""\x0a""";
    wp_document doc;

    wp_jis_set_file("build/WPJIS.TBL");
    ja_reads(sj, sizeof(sj) - 1u, (u16)WP_CP_SJIS, u8sj);
    ja_reads(eu, sizeof(eu) - 1u, (u16)WP_CP_EUCJP, u8eu);
    ja_reads(iso, sizeof(iso) - 1u, (u16)WP_CP_2022JP, u8iso);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)u8sj, sizeof(u8sj) - 1u), 0);
    ASSERT_EQ_U32(format_txt_guess_codepage((const u8 *)"\xe9t\xe9 \xe0 la plage", 14), 0);
    wp_jis_set_file("build/NOSUCH.TBL");
    ASSERT_TRUE(format_txt_import_codepage((const u8 *)sj, sizeof(sj) - 1u, (u16)WP_CP_SJIS, &doc) == WP_UNSUPPORTED);
    wp_jis_set_file(NULL);
}

/* Every character of the table, out as Shift-JIS by Python, is this
   one's: the row and cell arithmetic at its edges. */
void test_jis_pairs(void)
{
    wp_jis_set_file("build/WPJIS.TBL");
    ASSERT_TRUE(wp_jis_open());
    ASSERT_EQ_U32(wp_jis_sjis(0x81, 0x40), 0x3000);
    ASSERT_EQ_U32(wp_jis_sjis(0x81, 0x7E), 0x00D7);
    ASSERT_EQ_U32(wp_jis_sjis(0x81, 0x80), 0x00F7);
    ASSERT_EQ_U32(wp_jis_sjis(0x82, 0xA0), 0x3042);
    ASSERT_EQ_U32(wp_jis_sjis(0x9F, 0xFC), 0x6ECC);
    ASSERT_EQ_U32(wp_jis_sjis(0xE0, 0x40), 0x6F3E);
    ASSERT_EQ_U32(wp_jis_sjis(0x83, 0x5C), 0x30BD);             /* its second byte a backslash */
    ASSERT_EQ_U32(wp_jis_sjis(0x81, 0x7F), 0);
    wp_jis_set_file(NULL);
}
