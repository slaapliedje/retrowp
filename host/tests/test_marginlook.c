/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A header's and footer's look (M40 T40.4, T40.8): a character style for
   each part and its distance from the paper's edge -- in RTF both ways, in
   page view, on a printer, and through Format > Headers.... Atari Works'
   own is in test_format_stw.c. */
#include <string.h>
#include "test.h"
#include "actions.h"
#include "app_ctx.h"
#include "docmodel.h"
#include "editing.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "format_prn.h"
#include "keymap.h"
#include "marginline.h"
#include "timer_host.h"
#include "pageprint.h"
#include "platform.h"
#include "strpool.h"
#include "window_host.h"
#include "draw_host.h"

#define ASSERT_EQ_I32(a, b) ASSERT_TRUE((i32)(a) == (i32)(b))

static wp_status import_rtf(const char *s, wp_document *doc)
{
    return format_rtf_import((const u8 *)s, (u32)strlen(s), doc);
}

static wp_bool face_is(wp_document *doc, const wp_char_style *cs, const char *name)
{
    const wp_font_desc *fd = wp_document_font_get(doc, cs->font);
    u32 n = (u32)strlen(name);
    return (wp_bool)(cs->font != 0 && fd != NULL && fd->name.length == n &&
                     memcmp(wp_strpool_get(&doc->strings, fd->name), name, n) == 0);
}

static void check_look(wp_document *doc)
{
    const wp_section *s = &doc->sections[0];
    const wp_char_style *h, *f;

    ASSERT_TRUE(s->header_style[0] != 0 && s->footer_style[0] != 0);
    h = wp_document_cstyle_get(doc, s->header_style[0]);
    f = wp_document_cstyle_get(doc, s->footer_style[0]);
    ASSERT_TRUE(h != NULL && f != NULL);
    if (h == NULL || f == NULL) return;
    ASSERT_EQ_I32(180, h->size_twips);
    ASSERT_EQ_U32(WP_STYLE_BOLD | WP_STYLE_ITALIC, h->flags);
    ASSERT_TRUE(face_is(doc, h, "Times New Roman"));
    ASSERT_EQ_U32(200, h->color_r);
    ASSERT_EQ_I32(280, f->size_twips);
    ASSERT_EQ_U32(WP_STYLE_UNDERLINE, f->flags);
    ASSERT_EQ_I32(360, s->header_dist);
    ASSERT_EQ_I32(503, s->footer_dist);
}

/* A part's first letter's format is the part's, whatever comes after it; the
   body's own format is untouched by it; a \sectd puts the distances back
   and a section with no header of its own keeps the last one's look. */
void test_marginlook_rtf_both_ways(void)
{
    static u8 out[8192];
    wp_document doc, back;
    const wp_char_style *body;
    u32 len = 0;

    ASSERT_TRUE(import_rtf("{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Arial;}{\\f1\\froman Times New Roman;}}"
                           "{\\colortbl;\\red200\\green0\\blue0;}\\headery360\\footery503"
                           "{\\header\\pard\\plain  \\f1\\fs18\\b\\i\\cf1 Report\\b0\\tab \\fs40 \\chpgn\\par}"
                           "{\\footer\\pard\\plain\\fs28\\ul {\\field{\\*\\fldinst PAGE}{\\fldrslt 1}}}"
                           "\\pard Body\\par\\sect\\sectd\\pard Two\\par}", &doc) == WP_OK);
    check_look(&doc);
    body = wp_document_cstyle_get(&doc, doc.sections[0].paras[0].runs[0].style);
    ASSERT_EQ_U32(0, body->flags);
    ASSERT_EQ_I32(240, body->size_twips);
    ASSERT_EQ_U32(doc.sections[0].header_style[0], doc.sections[1].header_style[0]);
    ASSERT_EQ_I32(0, doc.sections[1].header_dist);

    /* No run is in Times: the font table has it for the header's sake. */
    ASSERT_TRUE(format_rtf_export(&doc, out, sizeof(out) - 1, &len) == WP_OK);
    out[len] = 0;
    ASSERT_TRUE(strstr((const char *)out, "Times New Roman") != NULL);
    ASSERT_TRUE(format_rtf_import(out, len, &back) == WP_OK);
    check_look(&back);
    ASSERT_EQ_I32(0, back.sections[1].header_dist);
    wp_document_free(&back);
    wp_document_free(&doc);
}

/* One without formatting is the default's, and writes no more than it did. */
void test_marginlook_plain_stays_plain(void)
{
    static u8 out[4096];
    wp_document doc;
    u32 len = 0;

    ASSERT_TRUE(import_rtf("{\\rtf1\\ansi{\\*\\generator RetroWP;}{\\header\\pard\\plain\\qc Title\\par}\\pard Body\\par}",
                           &doc) == WP_OK);
    ASSERT_EQ_U32(0, doc.sections[0].header_style[0]);
    ASSERT_TRUE(format_rtf_export(&doc, out, sizeof(out) - 1, &len) == WP_OK);
    out[len] = 0;
    ASSERT_TRUE(strstr((const char *)out, "{\\header\\pard\\plain\\qc Title\\par}") != NULL);
    ASSERT_TRUE(strstr((const char *)out, "\\headery") == NULL);
    wp_document_free(&doc);
}

/* Where the line goes: the margin's middle by default, its distance when
   it has one, and never into the text. */
void test_marginlook_place(void)
{
    wp_section s;

    memset(&s, 0, sizeof(s));
    s.page_height = 10000;
    s.margin_top = 1440;
    s.margin_bottom = 1000;
    ASSERT_EQ_I32(720 - 150, wp_section_margin_line_top(&s, WP_TRUE, 300));
    ASSERT_EQ_I32(10000 - 500 - 150, wp_section_margin_line_top(&s, WP_FALSE, 300));
    s.header_dist = 360;
    s.footer_dist = 200;
    ASSERT_EQ_I32(360, wp_section_margin_line_top(&s, WP_TRUE, 300));
    ASSERT_EQ_I32(10000 - 200 - 300, wp_section_margin_line_top(&s, WP_FALSE, 300));
    s.header_dist = 5000;
    s.footer_dist = 900;
    ASSERT_EQ_I32(1140, wp_section_margin_line_top(&s, WP_TRUE, 300));
    ASSERT_EQ_I32(9000, wp_section_margin_line_top(&s, WP_FALSE, 300));
    ASSERT_EQ_I32(0, wp_section_margin_line_top(&s, WP_TRUE, 2000));   /* taller than the margin */
}

static i32 same(i32 twips) { return twips; }

void test_marginlook_page_view(void)
{
    wp_document doc;
    wp_page_device dev;
    wp_section *sec;
    wp_char_style cs;
    u32 pages = 0;
    i32 x = 0, y0 = 0, y1 = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Head", 4, &sec->header) == WP_OK);
    cs = *wp_document_cstyle_get(&doc, doc.default_cstyle);
    cs.size_twips = 480;
    ASSERT_TRUE(wp_document_cstyle_find_or_add(&doc, &cs, &sec->header_style[0]) == WP_OK);
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&dev;
    dev.x_px = same;
    dev.y_px = same;
    sec->header_dist = 200;
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_STR("Head", draw_host_text_at(0, &x, &y0));
    sec->header_dist = 500;
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_STR("Head", draw_host_text_at(0, &x, &y1));
    ASSERT_EQ_I32(300, y1 - y0);
    wp_document_free(&doc);
}

typedef struct { u8 b[4096]; u32 n; } sink;
static wp_status put_sink(void *user, const u8 *b, u32 n)
{
    sink *k = (sink *)user;
    if (k->n + n >= sizeof(k->b)) return WP_RANGE;
    memcpy(k->b + k->n, b, n);
    k->n += n;
    k->b[k->n] = 0;
    return WP_OK;
}

/* On paper six lines to the inch: the header on the line its distance
   says, the footer as far from the foot, both bold on an Epson. */
void test_marginlook_printer(void)
{
    static sink k;
    wp_document doc;
    wp_section *sec;
    wp_char_style cs;
    wp_prn_options opt;
    u32 pages = 0, i, before = 0;
    const char *at;

    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Head", 4, &sec->header) == WP_OK);
    cs = *wp_document_cstyle_get(&doc, doc.default_cstyle);
    cs.flags = WP_STYLE_BOLD;
    ASSERT_TRUE(wp_document_cstyle_find_or_add(&doc, &cs, &sec->header_style[0]) == WP_OK);
    sec->header_dist = 480;   /* a third of an inch: two lines */
    memset(&opt, 0, sizeof(opt));
    opt.driver = WP_PRN_EPSON;
    k.n = 0;
    ASSERT_TRUE(format_prn_export(&doc, &opt, put_sink, &k, &pages) == WP_OK);
    at = strstr((const char *)k.b, "Head");
    ASSERT_TRUE(at != NULL);
    if (at != NULL) {
        for (i = 0; i < (u32)(at - (const char *)k.b); i++) if (k.b[i] == '\n') before++;
        ASSERT_EQ_U32(2, before);
        ASSERT_TRUE(at - (const char *)k.b >= 2 && (at[-2] == 27 || at[-1] == 'E' || at[-1] == 'G'));
    }
    wp_document_free(&doc);
}

/* Format > Headers...: a look needs a line to wear it; the dialog sets
   every section still carrying the line; Undo takes it back whole. */
void test_marginlook_dialog(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_PAGE_MARGINLINES);
    const wp_char_style *cs;
    wp_span sp;
    u32 idx;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_FORMAT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(&doc, &idx) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(&doc, &idx) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    window_host_next_choice(2);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("There is no header yet: give its text first", window_host_last_title());

    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Same", 4, &sp) == WP_OK);
    doc.sections[0].header = doc.sections[1].header = sp;

    window_host_next_choice(2);
    window_host_form_edit(0, "9.5", -1);
    window_host_form_edit(1, "", 3);
    window_host_form_edit(2, "", 1);
    window_host_form_edit(3, "0.25", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Header Style", window_host_last_title());
    cs = wp_document_cstyle_get(&doc, doc.sections[0].header_style[0]);
    ASSERT_TRUE(doc.sections[0].header_style[0] != 0 && cs != NULL);
    if (cs != NULL) {
        ASSERT_EQ_I32(190, cs->size_twips);
        ASSERT_EQ_U32(WP_STYLE_BOLD | WP_STYLE_ITALIC | WP_STYLE_UNDERLINE, cs->flags);
    }
    ASSERT_EQ_I32(360, doc.sections[0].header_dist);
    ASSERT_EQ_I32(360, doc.sections[1].header_dist);   /* the same line goes on */
    ASSERT_EQ_I32(0, doc.sections[2].header_dist);     /* one without it does not */
    ASSERT_EQ_U32(0, doc.sections[0].footer_style[0]);

    /* An empty distance is the middle of the margin again. */
    window_host_next_choice(2);
    window_host_form_edit(3, "", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_I32(0, doc.sections[1].header_dist);
    /* A bad size changes nothing and says why. */
    window_host_next_choice(2);
    window_host_form_edit(0, "200", -1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Give a size from 1 to 144 points, as 11 or 10.5", window_host_last_title());

    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_I32(360, doc.sections[1].header_dist);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(0, doc.sections[0].header_style[0]);
    ASSERT_EQ_U32(0, doc.sections[1].header_style[0]);
    ASSERT_EQ_I32(0, doc.sections[0].header_dist);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

static void clock_at(u16 year, u8 month, u8 day)
{
    static plat_datetime t;
    memset(&t, 0, sizeof(t));
    t.year = year; t.month = month; t.day = day;
    timer_host_set_clock(&t);
}

static wp_bool header_is(wp_document *doc, const char *want)
{
    const wp_section *s = &doc->sections[0];
    return (wp_bool)(s->header.length == strlen(want) &&
                     memcmp(wp_strpool_get(&doc->strings, s->header), want, strlen(want)) == 0);
}

/* The marks: parts, the page number, the date -- and what is not one. */
void test_marginline_marks(void)
{
    static const char *const want[WP_DATES_COUNT] = {
        "5 March 2027", "March 5, 2027", "05/03/2027", "03/05/2027", "2027-03-05"
    };
    const u8 *t = (const u8 *)"#Draft|p. #, #D.|a|b #D";
    u8 out[64];
    char day[24];
    u32 len = (u32)strlen((const char *)t), pos = 0, n;
    u8 k;

    clock_at(2027, 3, 5);
    ASSERT_EQ_U32(3, wp_margin_parts(t, len));
    n = wp_margin_part(t, len, &pos, WP_FALSE, 12, out, sizeof(out) - 1); out[n] = 0;
    ASSERT_EQ_STR("12Draft", (const char *)out);
    n = wp_margin_part(t, len, &pos, WP_FALSE, 12, out, sizeof(out) - 1); out[n] = 0;
    ASSERT_EQ_STR("p. 12, 5 March 2027.", (const char *)out);
    n = wp_margin_part(t, len, &pos, WP_TRUE, 12, out, sizeof(out) - 1); out[n] = 0;
    ASSERT_EQ_STR("a|b 5 March 2027", (const char *)out);
    pos = 0;
    ASSERT_EQ_U32(4, wp_margin_part((const u8 *)"abcdefgh", 8, &pos, WP_FALSE, 1, out, 4));   /* never past cap */
    for (k = 0; k < WP_DATES_COUNT; k++) {
        wp_margin_date_style(k);
        ASSERT_TRUE(wp_margin_today(day, sizeof(day)) > 0);
        ASSERT_EQ_STR(want[k], day);
    }
    wp_margin_date_style(0);
    clock_at(0, 0, 0);   /* no clock: nothing, not rubbish */
    ASSERT_EQ_U32(0, wp_margin_today(day, sizeof(day)));
    timer_host_set_clock(NULL);
}

/* Each part's own format, and the date, in RTF both ways; other
   programs' ways of writing a date; and dates that are not today's. */
void test_marginlook_parts_rtf(void)
{
    static u8 out[8192];
    wp_document doc, back;
    const wp_cstyle *st;
    u32 len = 0;

    clock_at(2027, 3, 5);
    ASSERT_TRUE(import_rtf("{\\rtf1\\ansi{\\*\\generator RetroWP;}"
                           "{\\header\\pard\\plain\\b Title\\tab\\plain  \\chpgn\\tab\\plain\\i\\fs18 \\chdate now}"
                           "\\pard Body\\par}", &doc) == WP_OK);
    ASSERT_TRUE(header_is(&doc, "Title| #|#D now"));
    st = doc.sections[0].header_style;
    ASSERT_EQ_U32(WP_STYLE_BOLD, wp_document_cstyle_get(&doc, st[0])->flags);
    ASSERT_EQ_U32(0, st[1]);
    ASSERT_EQ_U32(WP_STYLE_ITALIC, wp_document_cstyle_get(&doc, st[2])->flags);
    ASSERT_EQ_I32(180, wp_document_cstyle_get(&doc, st[2])->size_twips);

    ASSERT_TRUE(format_rtf_export(&doc, out, sizeof(out) - 1, &len) == WP_OK);
    out[len] = 0;
    ASSERT_TRUE(strstr((const char *)out, "{\\field{\\*\\fldinst DATE \\\\@ \"d MMMM yyyy\"}{\\fldrslt 5 March 2027}}") != NULL);
    ASSERT_TRUE(format_rtf_import(out, len, &back) == WP_OK);
    ASSERT_TRUE(header_is(&back, "Title| #|#D now"));
    st = back.sections[0].header_style;
    ASSERT_EQ_U32(WP_STYLE_BOLD, wp_document_cstyle_get(&back, st[0])->flags);
    ASSERT_EQ_U32(0, st[1]);
    ASSERT_EQ_U32(WP_STYLE_ITALIC, wp_document_cstyle_get(&back, st[2])->flags);
    wp_document_free(&back);
    wp_document_free(&doc);

    ASSERT_TRUE(import_rtf("{\\rtf1{\\header {\\field{\\*\\fldinst  DATE \\\\@ \"M/d/yy\" }{\\fldrslt 1/2/99}}x "
                           "{\\field{\\*\\fldinst SAVEDATE}{\\fldrslt 3/4/98}}}\\pard B\\par}", &doc) == WP_OK);
    ASSERT_TRUE(header_is(&doc, "#D x 3/4/98"));   /* the x kept off the mark */
    wp_document_free(&doc);
    timer_host_set_clock(NULL);
}

/* On the page the parts share a baseline and the taller sets the line's
   height; on a printer each has its own weight. */
void test_marginlook_parts_drawn(void)
{
    static sink k;
    wp_document doc;
    wp_page_device dev;
    wp_prn_options opt;
    wp_section *sec;
    wp_char_style cs;
    u32 pages = 0;
    i32 x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    const char *at;

    clock_at(2027, 3, 5);
    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Head|#D", 7, &sec->header) == WP_OK);
    cs = *wp_document_cstyle_get(&doc, doc.default_cstyle);
    cs.size_twips = 480;
    cs.flags = WP_STYLE_BOLD;
    ASSERT_TRUE(wp_document_cstyle_find_or_add(&doc, &cs, &sec->header_style[1]) == WP_OK);
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&dev;
    dev.x_px = same;
    dev.y_px = same;
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_STR("Head", draw_host_text_at(0, &x0, &y0));
    ASSERT_EQ_STR("5 March 2027", draw_host_text_at(1, &x1, &y1));
    ASSERT_EQ_I32(y0, y1);
    ASSERT_TRUE(x1 > x0);

    memset(&opt, 0, sizeof(opt));
    opt.driver = WP_PRN_EPSON;
    k.n = 0;
    ASSERT_TRUE(format_prn_export(&doc, &opt, put_sink, &k, &pages) == WP_OK);
    at = strstr((const char *)k.b, "5 March 2027");
    ASSERT_TRUE(at != NULL && strstr((const char *)k.b, "Head") != NULL);
    if (at != NULL) ASSERT_TRUE(at[-2] == 27 && (at[-1] == 'E' || at[-1] == 'G'));   /* bold starts at the date */
    wp_document_free(&doc);
    timer_host_set_clock(NULL);
}

/* The dialog on a line in parts asks which; a part added by typing
   starts as the one before it. */
void test_marginlook_parts_dialog(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_PAGE_MARGINLINES);
    const wp_cstyle *st;
    wp_span sp;

    ASSERT_TRUE(format_txt_import((const u8 *)"One\n", 4, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"A|B", 3, &sp) == WP_OK);
    doc.sections[0].header = sp;
    st = doc.sections[0].header_style;

    window_host_next_choice(2);   /* Header style */
    window_host_next_choice(2);   /* Right: the second of two */
    window_host_form_edit(1, "", 1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(0, st[0]);
    ASSERT_TRUE(st[1] != 0 && st[2] == 0);

    window_host_next_choice(2);
    window_host_next_choice(0);   /* the whole line */
    window_host_form_edit(1, "", 2);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_TRUE(st[0] != 0 && st[0] == st[1] && st[1] == st[2]);
    ASSERT_EQ_U32(WP_STYLE_ITALIC, wp_document_cstyle_get(&doc, st[0])->flags);
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_TRUE(st[0] == 0 && st[1] != 0);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
