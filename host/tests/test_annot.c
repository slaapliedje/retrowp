/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Margin notes (M30 T30.8; annot.h): a note on a stretch of text, found
   from anywhere in it or just past it, changed, taken off, one Undo
   step each; Next Note goes round them; RTF keeps them as Word's
   comments and reads Word's; page view knows which lines start one. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "layout.h"
#include "annot.h"
#include "format_txt.h"
#include "format_rtf.h"
#include "editing.h"
#include "pageview.h"

static wp_pos an_pos(u32 pi, u32 off)
{
    wp_pos p;
    p.section = 0; p.paragraph = pi; p.run = 0; p.offset = off;
    return p;
}

/* A position as a byte offset in its paragraph. */
static u32 an_off(wp_document *doc, wp_pos p)
{
    wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(doc, p.section), p.paragraph);
    u32 n = 0, ri;
    for (ri = 0; ri < p.run; ri++) n += para->runs[ri].text.length;
    return n + p.offset;
}

/* The note at (pi, off): its text into t and its extent's offsets. */
static u16 an_note(wp_document *doc, u32 pi, u32 off, char *t, u32 cap, u32 *from, u32 *to)
{
    wp_pos s, e;
    u16 id = wp_annot_at(doc, an_pos(pi, off), &s, &e);
    const wp_span *sp;
    t[0] = '\0';
    if (id == 0) return 0;
    sp = wp_document_cmt_get(doc, id);
    if (sp == NULL) return 0;
    if (sp->length < cap) {
        memcpy(t, wp_strpool_get(&doc->strings, *sp), sp->length);
        t[sp->length] = '\0';
    }
    if (from != NULL) *from = an_off(doc, s);
    if (to != NULL) *to = an_off(doc, e);
    if (from != NULL && s.paragraph != pi) *from += 1000u * s.paragraph;
    if (to != NULL && e.paragraph != pi) *to += 1000u * e.paragraph;
    return id;
}

static void an_set(wp_document *doc, wp_undo_journal *j, u32 pi, u32 from, u32 to, const char *text)
{
    ASSERT_TRUE(wp_annot_set(doc, j, an_pos(pi, from), an_pos(pi, to),
                             (const u8 *)text, (u32)strlen(text), NULL) == WP_OK);
}

void test_annot_set_find_change_remove(void)
{
    static const char txt[] = "The quick brown fox jumps.\nSecond line here.\n";
    wp_document doc;
    wp_undo_journal j;
    wp_pos s, e;
    char t[64];
    u32 from = 0, to = 0;
    u16 id;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), &doc) == WP_OK);
    wp_undo_journal_init(&j);
    ASSERT_EQ_U32(wp_annot_count(&doc), 0u);
    an_set(&doc, &j, 0, 4, 15, "Too slow?");        /* "quick brown" */
    ASSERT_EQ_U32(wp_annot_count(&doc), 1u);
    /* From inside it, and from just past it. */
    id = an_note(&doc, 0, 7, t, sizeof(t), &from, &to);
    ASSERT_TRUE(id != 0);
    ASSERT_EQ_STR("Too slow?", t);
    ASSERT_EQ_U32(from, 4u);
    ASSERT_EQ_U32(to, 15u);
    ASSERT_TRUE(an_note(&doc, 0, 15, t, sizeof(t), NULL, NULL) == id);
    ASSERT_TRUE(an_note(&doc, 0, 4, t, sizeof(t), NULL, NULL) == id);
    ASSERT_TRUE(an_note(&doc, 0, 3, t, sizeof(t), NULL, NULL) == 0);
    ASSERT_TRUE(an_note(&doc, 0, 17, t, sizeof(t), NULL, NULL) == 0);
    ASSERT_TRUE(doc.modified);

    /* Changed: a new text over the same words. */
    ASSERT_TRUE(wp_annot_at(&doc, an_pos(0, 7), &s, &e) == id);
    ASSERT_TRUE(wp_annot_set(&doc, &j, s, e, (const u8 *)"Fine.", 5, NULL) == WP_OK);
    an_note(&doc, 0, 7, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Fine.", t);
    ASSERT_EQ_U32(from, 4u);
    ASSERT_EQ_U32(to, 15u);
    /* One Undo brings the old text back; another takes the note off. */
    ASSERT_TRUE(wp_edit_undo(&doc, &j) == WP_OK);
    an_note(&doc, 0, 7, t, sizeof(t), NULL, NULL);
    ASSERT_EQ_STR("Too slow?", t);
    ASSERT_TRUE(wp_edit_undo(&doc, &j) == WP_OK);
    ASSERT_TRUE(an_note(&doc, 0, 7, t, sizeof(t), NULL, NULL) == 0);
    ASSERT_TRUE(wp_edit_redo(&doc, &j) == WP_OK);
    an_note(&doc, 0, 7, t, sizeof(t), NULL, NULL);
    ASSERT_EQ_STR("Too slow?", t);

    /* Removed: nothing left on the words. */
    ASSERT_TRUE(wp_annot_at(&doc, an_pos(0, 7), &s, &e) != 0);
    ASSERT_TRUE(wp_annot_set(&doc, &j, s, e, NULL, 0, NULL) == WP_OK);
    ASSERT_TRUE(an_note(&doc, 0, 7, t, sizeof(t), NULL, NULL) == 0);
    ASSERT_EQ_U32(wp_annot_count(&doc), 0u);

    wp_undo_journal_free(&j);
    wp_document_free(&doc);
}

/* Text typed in or beside a note is not under it. */
void test_annot_typing_beside_a_note(void)
{
    static const char txt[] = "red green blue\n";
    wp_document doc;
    wp_undo_journal j;
    wp_pos out;
    char t[32];
    u32 from = 0, to = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), &doc) == WP_OK);
    wp_undo_journal_init(&j);
    an_set(&doc, &j, 0, 4, 9, "colour");           /* "green" */
    ASSERT_TRUE(wp_annot_at(&doc, an_pos(0, 6), NULL, &out) != 0);   /* just past "green" */
    ASSERT_TRUE(wp_edit_insert_text(&doc, &j, out, (const u8 *)"ish", 3, &out) == WP_OK);
    an_note(&doc, 0, 6, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("colour", t);
    ASSERT_EQ_U32(from, 4u);
    ASSERT_EQ_U32(to, 9u);
    ASSERT_TRUE(an_note(&doc, 0, 11, t, sizeof(t), NULL, NULL) == 0);   /* "ish" */
    wp_undo_journal_free(&j);
    wp_document_free(&doc);
}

void test_annot_next_goes_round(void)
{
    static const char txt[] = "one two three\nfour five\n";
    wp_document doc;
    wp_undo_journal j;
    wp_pos at;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), &doc) == WP_OK);
    wp_undo_journal_init(&j);
    ASSERT_TRUE(!wp_annot_next(&doc, an_pos(0, 0), &at));
    an_set(&doc, &j, 0, 4, 7, "A");    /* two */
    an_set(&doc, &j, 1, 5, 9, "B");    /* five */
    ASSERT_TRUE(wp_annot_next(&doc, an_pos(0, 0), &at));
    ASSERT_EQ_U32(at.paragraph, 0u);
    ASSERT_EQ_U32(an_off(&doc, at), 4u);
    ASSERT_TRUE(wp_annot_next(&doc, an_pos(0, 5), &at));      /* from inside the first */
    ASSERT_EQ_U32(at.paragraph, 1u);
    ASSERT_EQ_U32(an_off(&doc, at), 5u);
    ASSERT_TRUE(wp_annot_next(&doc, at, &at));                /* round to the first */
    ASSERT_EQ_U32(at.paragraph, 0u);
    ASSERT_EQ_U32(an_off(&doc, at), 4u);
    ASSERT_EQ_U32(wp_annot_count(&doc), 2u);
    wp_undo_journal_free(&j);
    wp_document_free(&doc);
}

/* RetroWP's notes out and back, one across two paragraphs. */
void test_annot_rtf_round_trip(void)
{
    static const char txt[] = "Alpha beta gamma\ndelta epsilon\nzeta\n";
    static u8 buf[4096];
    wp_document doc, doc2;
    wp_undo_journal j;
    char t[64];
    u32 needed = 0, from = 0, to = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), &doc) == WP_OK);
    wp_undo_journal_init(&j);
    an_set(&doc, &j, 0, 6, 10, "Second letter");                   /* beta */
    ASSERT_TRUE(wp_annot_set(&doc, &j, an_pos(0, 11), an_pos(1, 5),
                             (const u8 *)"Spans \xce\xb3 to \xce\xb4", 14, NULL) == WP_OK);   /* gamma..delta */
    ASSERT_TRUE(format_rtf_export(&doc, buf, sizeof(buf), &needed) == WP_OK);
    ASSERT_TRUE(needed < sizeof(buf));
    buf[needed < sizeof(buf) ? needed : sizeof(buf) - 1] = '\0';
    ASSERT_TRUE(strstr((const char *)buf, "{\\*\\atrfstart ") != NULL);
    ASSERT_TRUE(strstr((const char *)buf, "{\\*\\annotation{\\*\\atnref ") != NULL);
    ASSERT_TRUE(format_rtf_import(buf, needed, &doc2) == WP_OK);
    an_note(&doc2, 0, 7, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Second letter", t);
    ASSERT_EQ_U32(from, 6u);
    ASSERT_EQ_U32(to, 10u);
    an_note(&doc2, 0, 12, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Spans \xce\xb3 to \xce\xb4", t);
    ASSERT_EQ_U32(from, 11u);
    ASSERT_EQ_U32(to, 1005u);                                       /* paragraph 1, byte 5 */
    ASSERT_EQ_U32(wp_annot_count(&doc2), 2u);
    /* The notes' words are not in the text. */
    {
        wp_paragraph *para = wp_section_paragraph_get(wp_document_section_get(&doc2, 0), 0);
        u32 n = 0, ri;
        for (ri = 0; ri < para->run_count; ri++) n += para->runs[ri].text.length;
        ASSERT_EQ_U32(n, 16u);
        ASSERT_EQ_U32(wp_document_section_get(&doc2, 0)->para_count, 3u);
    }
    ASSERT_TRUE(!doc2.modified);
    wp_document_free(&doc2);
    wp_undo_journal_free(&j);
    wp_document_free(&doc);
}

/* As Word writes them: \atrfstart/\atrfend round the words, and one with
   no range, which takes the word before it. */
void test_annot_rtf_from_word(void)
{
    static const char rtf[] =
        "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}\\pard Hello {\\*\\atrfstart 3}big{\\*\\atrfend 3} world"
        "{\\*\\atnid AB}{\\*\\atnauthor Ann}\\chatn {\\*\\annotation{\\*\\atnref 3}{\\*\\atndate 123}"
        "\\pard\\plain {\\field{\\*\\fldinst {\\chatn }}{\\fldrslt }}Too {\\b loud}\\par Really.\\par}\\par\n"
        "\\pard Just here{\\*\\atnid AB}\\chatn {\\*\\annotation\\pard\\plain Plain note}.\\par\n}";
    wp_document doc;
    char t[64];
    u32 from = 0, to = 0;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    ASSERT_EQ_U32(wp_document_section_get(&doc, 0)->para_count, 2u);
    an_note(&doc, 0, 7, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Too loud Really.", t);
    ASSERT_EQ_U32(from, 6u);
    ASSERT_EQ_U32(to, 9u);
    an_note(&doc, 1, 7, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Plain note", t);
    ASSERT_EQ_U32(from, 5u);
    ASSERT_EQ_U32(to, 9u);
    ASSERT_TRUE(an_note(&doc, 0, 1, t, sizeof(t), NULL, NULL) == 0);
    ASSERT_TRUE(!doc.modified);
    wp_document_free(&doc);
}

/* As LibreOffice writes them: the ids inside the runs' own groups, the
   comment nested two groups down, its text in a group of its own. */
void test_annot_rtf_from_libreoffice(void)
{
    static const char rtf[] =
        "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f3\\fswiss Liberation Sans;}}\\pard\\plain \\s0\\ltrpar{\\fs24\n"
        "Alpha }{{\\*\\atrfstart 0}\\fs24\nbeta}{\n}{{\\*\\atrfend 0}\\fs24\n"
        "{{\\*\\atnid }{\\*\\atnauthor RetroWP}\\chatn{\\*\\annotation{\\*\\atnref 0}{\\*\\atndate 0}\\ltrpar{\n"
        "Second letter}}} }{{\\*\\atrfstart 1}\\fs24\ngamma}\n"
        "\\par \\pard\\plain \\s0\\ltrpar{\\fs24\ndelta}{\n}{{\\*\\atrfend 1}\\fs24\n"
        "{{\\*\\atnid }{\\*\\atnauthor RetroWP}\\chatn{\\*\\annotation{\\*\\atnref 1}{\\*\\atndate 0}\\ltrpar{\n"
        "Spans \\uc2 \\u947\\'ce\\'b3 to \\u948\\'ce\\'b4\\uc1 }}} epsilon}\n"
        "\\par \\pard\\plain \\s0\\ltrpar{\\fs24\nzeta}\n{\\fs24\\par}}";
    wp_document doc;
    char t[64];
    u32 from = 0, to = 0;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    an_note(&doc, 0, 7, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Second letter", t);
    ASSERT_EQ_U32(from, 6u);
    ASSERT_EQ_U32(to, 10u);
    an_note(&doc, 0, 12, t, sizeof(t), &from, &to);
    ASSERT_EQ_STR("Spans \xce\xb3 to \xce\xb4", t);
    ASSERT_EQ_U32(from, 11u);
    ASSERT_EQ_U32(to, 1005u);
    ASSERT_EQ_U32(wp_annot_count(&doc), 2u);
    wp_document_free(&doc);
}

void test_annot_wrap_for_the_form(void)
{
    static const char a[] = "one two three four";
    u32 st[4], ln[4], n;

    static const char b[] = "abcdefghijkl";
    static const char g[] = "\xce\xb1\xce\xb2\xce\xb3 \xce\xb4";   /* four Greek letters, a space */

    n = wp_annot_wrap((const u8 *)a, (u32)strlen(a), 9, st, ln, 4);
    ASSERT_EQ_U32(n, 3u);
    ASSERT_EQ_U32(st[0], 0u); ASSERT_EQ_U32(ln[0], 7u);          /* "one two" */
    ASSERT_EQ_U32(st[1], 8u); ASSERT_EQ_U32(ln[1], 5u);          /* "three" */
    ASSERT_EQ_U32(st[2], 14u); ASSERT_EQ_U32(ln[2], 4u);         /* "four" */
    /* A word longer than a line is cut; too many lines says so. */
    n = wp_annot_wrap((const u8 *)b, (u32)strlen(b), 5, st, ln, 2);
    ASSERT_EQ_U32(n, 3u);
    ASSERT_EQ_U32(ln[0], 5u);
    ASSERT_EQ_U32(st[1], 5u);
    /* Characters, not bytes. */
    n = wp_annot_wrap((const u8 *)g, (u32)strlen(g), 4, st, ln, 4);
    ASSERT_EQ_U32(n, 2u);
    ASSERT_EQ_U32(ln[0], 6u);
    ASSERT_EQ_U32(st[1], 7u);
}

void test_annot_page_view_mark(void)
{
    static const char txt[] = "plain line\nnoted line\n";
    wp_document doc;
    wp_undo_journal j;
    wp_paragraph *p0, *p1;
    const wp_paragraph_layout *l0, *l1;

    ASSERT_TRUE(format_txt_import((const u8 *)txt, (u32)strlen(txt), &doc) == WP_OK);
    wp_undo_journal_init(&j);
    an_set(&doc, &j, 1, 6, 10, "here");
    (void)wp_pageview_relayout(&doc, 0);
    p0 = wp_section_paragraph_get(wp_document_section_get(&doc, 0), 0);
    p1 = wp_section_paragraph_get(wp_document_section_get(&doc, 0), 1);
    l0 = (const wp_paragraph_layout *)p0->layout;
    l1 = (const wp_paragraph_layout *)p1->layout;
    ASSERT_TRUE(l0 != NULL && l1 != NULL);
    if (l0 != NULL && l1 != NULL) {
        ASSERT_TRUE(!wp_annot_line_has_start(&doc, 0, 0, &l0->lines[0]));
        ASSERT_TRUE(wp_annot_line_has_start(&doc, 0, 1, &l1->lines[0]));
    }
    wp_undo_journal_free(&j);
    wp_document_free(&doc);
}
