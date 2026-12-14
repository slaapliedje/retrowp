/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Tab leaders (M30 T30.5): dots, dashes or a line filling a tab's gap.
   Kept by RTF (\tldot \tlhyph \tlul) and by style sheets ("R.8640"),
   laid out beside each tab's width, worked out by wp_tab_leader_fill,
   printed by the dot-matrix printer, and set by Format > Tab Marks. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "layout.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "format_prn.h"
#include "stylefile.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"
#include "window_host.h"

typedef struct { u8 buf[512]; u32 len; } tl_sink;

static wp_status tableader_sink(void *user, const u8 *bytes, u32 len)
{
    tl_sink *k = (tl_sink *)user;
    if (k->len + len > sizeof(k->buf)) return WP_RANGE;
    memcpy(k->buf + k->len, bytes, len);
    k->len += len;
    return WP_OK;
}

static const wp_para_style *para_style(wp_document *doc, u32 pi)
{
    wp_section *sec = wp_document_section_get(doc, 0);
    return wp_document_pstyle_get(doc, sec->paras[pi].style);
}

void test_tableader_rtf_round_trip(void)
{
    static const char rtf[] = "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}"
                              "\\pard\\tldot\\tqr\\tx8640\\tlhyph\\tx4320\\tlul\\tqc\\tx6000\\tx7000\\f0 a\\tab b\\par}";
    wp_document doc, doc2;
    const wp_para_style *ps;
    u8 buf[4096];
    u32 needed = 0;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    ps = para_style(&doc, 0);
    ASSERT_EQ_U32(4, ps->tab_count);
    ASSERT_EQ_U32(4320, (u32)ps->tab_pos[0]);  ASSERT_EQ_U32(WP_LEADER_DASHES, ps->tab_leader[0]);
    ASSERT_EQ_U32(6000, (u32)ps->tab_pos[1]);  ASSERT_EQ_U32(WP_LEADER_LINE, ps->tab_leader[1]);
    ASSERT_EQ_U32(WP_TAB_CENTER, ps->tab_kind[1]);
    ASSERT_EQ_U32(7000, (u32)ps->tab_pos[2]);  ASSERT_EQ_U32(WP_LEADER_NONE, ps->tab_leader[2]);
    ASSERT_EQ_U32(8640, (u32)ps->tab_pos[3]);  ASSERT_EQ_U32(WP_LEADER_DOTS, ps->tab_leader[3]);
    ASSERT_EQ_U32(WP_TAB_RIGHT, ps->tab_kind[3]);

    ASSERT_TRUE(format_rtf_export(&doc, buf, sizeof(buf) - 1, &needed) == WP_OK);
    ASSERT_TRUE(needed < sizeof(buf));
    buf[needed] = 0;
    ASSERT_TRUE(strstr((const char *)buf, "\\tldot\\tqr\\tx8640") != NULL);
    ASSERT_TRUE(strstr((const char *)buf, "\\tlhyph\\tx4320") != NULL);
    ASSERT_TRUE(strstr((const char *)buf, "\\tlul\\tqc\\tx6000") != NULL);
    ASSERT_TRUE(format_rtf_import(buf, needed, &doc2) == WP_OK);
    ps = para_style(&doc2, 0);
    ASSERT_EQ_U32(4, ps->tab_count);
    ASSERT_EQ_U32(WP_LEADER_DASHES, ps->tab_leader[0]);
    ASSERT_EQ_U32(WP_LEADER_LINE, ps->tab_leader[1]);
    ASSERT_EQ_U32(WP_LEADER_NONE, ps->tab_leader[2]);
    ASSERT_EQ_U32(WP_LEADER_DOTS, ps->tab_leader[3]);
    wp_document_free(&doc2);
    wp_document_free(&doc);
}

void test_tableader_style_sheet(void)
{
    static const char sheet[] = "style=Contents|tabs=L720,C-4000,D_5000,R.8640,-300\n";
    wp_document doc;
    u8 out[1024];
    u32 defined = 0, len = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)"x\n", 2, &doc) == WP_OK);
    ASSERT_TRUE(wp_stylefile_read(&doc, (const u8 *)sheet, (u32)strlen(sheet), &defined) == WP_OK);
    ASSERT_EQ_U32(1, defined);
    ASSERT_TRUE(wp_stylefile_format(&doc, out, (u32)sizeof(out) - 1, &len) == WP_OK);
    out[len] = 0;
    /* Each leader after its letter; "-300" (no letter) is a negative
       place, dropped as it always was, not a dash leader. */
    ASSERT_TRUE(strstr((const char *)out, "tabs=L720,C-4000,D_5000,R.8640") != NULL);
    wp_document_free(&doc);
}

void test_tableader_fill(void)
{
    u32 n = 0;
    i32 start = 0;
    const u8 *fill = wp_tab_leader_fill(WP_LEADER_DOTS, 1000, 100, &n, &start);

    ASSERT_TRUE(fill != NULL);
    ASSERT_EQ_U32(9, n);
    ASSERT_EQ_U32(50, (u32)start);            /* 1000 - 50 - 900: ends half a dot clear */
    ASSERT_TRUE(fill != NULL && fill[0] == '.' && fill[8] == '.');
    fill = wp_tab_leader_fill(WP_LEADER_LINE, 1000, 100, &n, &start);
    ASSERT_TRUE(fill != NULL && fill[0] == '_');
    ASSERT_TRUE(wp_tab_leader_fill(WP_LEADER_DASHES, 199, 100, &n, &start) == NULL);   /* no room */
    ASSERT_EQ_U32(0, n);
    ASSERT_TRUE(wp_tab_leader_fill(WP_LEADER_NONE, 1000, 100, &n, &start) == NULL);
    fill = wp_tab_leader_fill(WP_LEADER_DOTS, 100000, 10, &n, &start);
    ASSERT_EQ_U32(WP_LEADER_MAX, n);           /* capped */
}

/* Laid out: the tab's fragment carries its stop's leader; a paragraph
   with no leader never makes the array. */
void test_tableader_layout_fragment(void)
{
    static const char rtf[] = "{\\rtf1\\ansi\\pard\\tldot\\tqr\\tx8640 Intro\\tab 5\\par\\pard\\tqr\\tx8640 Plain\\tab 6\\par}";
    wp_document doc;
    wp_section *sec;
    wp_paragraph_layout *layout;
    wp_line_fragment_iter it;
    wp_line_fragment frag;
    u32 tabs = 0;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_paragraph_relayout(&doc, &sec->paras[0], 9360) == WP_OK);
    ASSERT_TRUE(wp_paragraph_relayout(&doc, &sec->paras[1], 9360) == WP_OK);
    layout = (wp_paragraph_layout *)sec->paras[0].layout;
    ASSERT_TRUE(layout != NULL && layout->tab_leaders != NULL);
    if (layout == NULL) { wp_document_free(&doc); return; }
    wp_line_fragment_iter_init(&it, &layout->lines[0]);
    while (wp_line_next_fragment(&doc, &sec->paras[0], &layout->lines[0], &it, &frag)) {
        if (frag.is_tab) { tabs++; ASSERT_EQ_U32(WP_LEADER_DOTS, frag.leader); ASSERT_TRUE(frag.tab_twips > 0); }
    }
    ASSERT_EQ_U32(1, tabs);
    layout = (wp_paragraph_layout *)sec->paras[1].layout;
    ASSERT_TRUE(layout != NULL && layout->tab_leaders == NULL);
    wp_document_free(&doc);
}

/* The dot-matrix printer: the gap filled a column clear each side. */
void test_tableader_dot_matrix(void)
{
    static const char rtf[] = "{\\rtf1\\ansi\\paperw2880\\paperh2400\\margl0\\margr0\\margt0\\margb0"
                              "\\pard\\tldot\\tx1440 ab\\tab c\\par}";
    wp_document doc;
    wp_prn_options opt;
    tl_sink k;
    const char *want = "ab ...... c";   /* the stop at column 10 */

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    memset(&opt, 0, sizeof(opt));
    k.len = 0;
    ASSERT_TRUE(format_prn_export(&doc, &opt, tableader_sink, &k, NULL) == WP_OK);
    ASSERT_TRUE(k.len >= strlen(want));
    ASSERT_MEM_EQ(k.buf, want, (u32)strlen(want));
    wp_document_free(&doc);
}

/* Format > Tab Marks: a right tab with dots at 6", then Remove. Like
   every paragraph format change (change_paragraphs), not journaled. */
void test_tableader_tab_marks_action(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_FORMAT_TABMARKS);
    const wp_para_style *ps;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_FORMAT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)"Intro\t5\n", 8, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    window_host_form_edit(0, "6", -1);
    window_host_form_edit(1, NULL, 2);         /* Right */
    window_host_form_edit(2, NULL, 1);         /* Dots */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_STR("Tab Marks", window_host_last_title());
    ps = para_style(&doc, 0);
    ASSERT_EQ_U32(1, ps->tab_count);
    ASSERT_EQ_U32(8640, (u32)ps->tab_pos[0]);
    ASSERT_EQ_U32(WP_TAB_RIGHT, ps->tab_kind[0]);
    ASSERT_EQ_U32(WP_LEADER_DOTS, ps->tab_leader[0]);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    /* Offered back as it is; Remove takes it out. */
    window_host_form_edit(1, NULL, 4);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(0, para_style(&doc, 0)->tab_count);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* A stop past the line's end -- a 5" stop in a 4" window -- is a right
   tab at the end: one line, ending at the edge, the leader inside it. */
void test_tableader_stop_past_the_line_end(void)
{
    static const char rtf[] = "{\\rtf1\\ansi\\pard\\tldot\\tx7200 Intro\\tab 5\\par}";
    wp_document doc;
    wp_section *sec;
    wp_paragraph_layout *layout;

    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), &doc) == WP_OK);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_TRUE(wp_paragraph_relayout(&doc, &sec->paras[0], 5760) == WP_OK);
    layout = (wp_paragraph_layout *)sec->paras[0].layout;
    ASSERT_TRUE(layout != NULL);
    if (layout == NULL) { wp_document_free(&doc); return; }
    ASSERT_EQ_U32(1, layout->line_count);
    ASSERT_EQ_U32(5760, (u32)layout->lines[0].width_twips);
    ASSERT_EQ_U32(1, layout->tab_count);
    ASSERT_TRUE(layout->tab_widths[0] > 0 && layout->tab_widths[0] < 5760);
    /* Where it fits, a left stop is still a left stop. */
    ASSERT_TRUE(wp_paragraph_relayout(&doc, &sec->paras[0], 9360) == WP_OK);
    layout = (wp_paragraph_layout *)sec->paras[0].layout;
    ASSERT_EQ_U32(1, layout->line_count);
    ASSERT_TRUE(layout->lines[0].width_twips > 7200 && layout->lines[0].width_twips < 9360);
    wp_document_free(&doc);
}
