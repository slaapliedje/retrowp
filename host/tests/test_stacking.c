/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Stacking (M30 T30.9; docs/document-model.md, "Stacking"): frames behind
   the text, the text, frames in front, each layer by z and then in the
   order placed; Edit > Arrange; the frame change undone; RTF. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "editing.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "pageview.h"
#include "pageprint.h"
#include "draw_host.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "window_host.h"

/* Body text, then three frames in this order: "Low" in front at z 0,
   "Under" behind the text, "High" in front at z 1. */
static const char g_stack[] =
    "{\\rtf1\\ansi Body\\par"
    "\\pard\\phpg\\pvpg\\posx2000\\posy2000\\absw3000 Low\\par"
    "\\pard\\phpg\\pvpg\\posx2000\\posy2000\\absw3000{\\*\\rwpstack256} Under\\par"
    "\\pard\\phpg\\pvpg\\posx2000\\posy2000\\absw3000{\\*\\rwpstack1} High\\par}";

static wp_status no_end(void *user) { WP_UNUSED(user); return WP_OK; }
static i32 tw(i32 t) { return t; }

static const wp_frame_desc *frame_of(wp_document *doc, u32 pi)
{
    return wp_document_frame_get(doc, doc->sections[0].paras[pi].frame);
}

void test_stacking_rtf_reads_and_writes_the_stack(void)
{
    wp_document doc, back;
    u8 out[2048];
    u32 len = 0;

    ASSERT_TRUE(format_rtf_import((const u8 *)g_stack, (u32)strlen(g_stack), &doc) == WP_OK);
    ASSERT_TRUE(frame_of(&doc, 1) != NULL && frame_of(&doc, 2) != NULL && frame_of(&doc, 3) != NULL);
    if (frame_of(&doc, 3) == NULL) { wp_document_free(&doc); return; }
    ASSERT_EQ_U32(frame_of(&doc, 1)->behind, 0);
    ASSERT_EQ_U32(frame_of(&doc, 1)->z, 0);
    ASSERT_EQ_U32(frame_of(&doc, 2)->behind, 1);
    ASSERT_EQ_U32(frame_of(&doc, 3)->z, 1);
    ASSERT_TRUE(format_rtf_export(&doc, out, sizeof(out) - 1, &len) == WP_OK);
    out[len] = '\0';
    ASSERT_TRUE(strstr((const char *)out, "{\\*\\rwpstack256}") != NULL);
    ASSERT_TRUE(strstr((const char *)out, "{\\*\\rwpstack1}") != NULL);
    ASSERT_TRUE(format_rtf_import(out, len, &back) == WP_OK);
    ASSERT_EQ_U32(frame_of(&back, 2)->behind, 1);
    ASSERT_EQ_U32(frame_of(&back, 3)->z, 1);
    ASSERT_EQ_U32(frame_of(&back, 1)->behind, 0);
    wp_document_free(&back);
    wp_document_free(&doc);
}

void test_stacking_passes(void)
{
    wp_document doc;
    wp_paint_passes ps;
    u16 i;

    /* No frames: one pass, everything in it. */
    ASSERT_TRUE(format_txt_import((const u8 *)"One\nTwo\n", 8, &doc) == WP_OK);
    wp_paint_passes_init(&doc, &ps);
    ASSERT_EQ_U32(ps.count, 1);
    ASSERT_TRUE(wp_paint_in_pass(&doc, &doc.sections[0].paras[0], &ps, 0));
    wp_document_free(&doc);

    /* Behind, text, front z 0, front z 1: four passes, one each. */
    ASSERT_TRUE(format_rtf_import((const u8 *)g_stack, (u32)strlen(g_stack), &doc) == WP_OK);
    wp_paint_passes_init(&doc, &ps);
    ASSERT_EQ_U32(ps.count, 4);
    for (i = 0; i < ps.count; i++) {
        ASSERT_EQ_U32(wp_paint_in_pass(&doc, &doc.sections[0].paras[2], &ps, i), i == 0);   /* Under */
        ASSERT_EQ_U32(wp_paint_in_pass(&doc, &doc.sections[0].paras[0], &ps, i), i == 1);   /* Body */
        ASSERT_EQ_U32(wp_paint_in_pass(&doc, &doc.sections[0].paras[1], &ps, i), i == 2);   /* Low */
        ASSERT_EQ_U32(wp_paint_in_pass(&doc, &doc.sections[0].paras[3], &ps, i), i == 3);   /* High */
    }
    wp_document_free(&doc);
}

/* Printed: what is behind first, then the text, then the frames in front
   lowest first -- whatever order the paragraphs come in. */
void test_stacking_prints_in_stack_order(void)
{
    static const char *const want[] = { "Under", "Body", "Low", "High" };
    wp_document doc;
    wp_page_device dev;
    u32 pages = 0, i;
    i32 x, y;

    ASSERT_TRUE(format_rtf_import((const u8 *)g_stack, (u32)strlen(g_stack), &doc) == WP_OK);
    memset(&dev, 0, sizeof(dev));
    dev.gc = (plat_gc *)&dev;
    dev.x_px = tw;
    dev.y_px = tw;
    dev.end_page = no_end;
    draw_host_reset_text();
    ASSERT_TRUE(wp_pageprint(&doc, &dev, &pages) == WP_OK);
    ASSERT_EQ_U32(pages, 1);
    ASSERT_EQ_U32(draw_host_text_count(), 4);
    for (i = 0; i < 4 && i < draw_host_text_count(); i++) {
        ASSERT_EQ_STR(draw_host_text_at(i, &x, &y), want[i]);
    }
    wp_document_free(&doc);
}

void test_stacking_set_frame_undo_redo(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_frame_desc d;
    wp_frame f = 0;

    ASSERT_TRUE(format_txt_import((const u8 *)"One\nTwo\n", 8, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    memset(&d, 0, sizeof(d));
    d.x = 100;
    d.behind = 1;
    ASSERT_TRUE(wp_document_frame_find_or_add(&doc, &d, &f) == WP_OK);
    ASSERT_TRUE(wp_edit_set_frame(&doc, &journal, 0, 1, f) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].paras[1].frame, f);
    ASSERT_TRUE(wp_document_is_modified(&doc));
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].paras[1].frame, 0);
    ASSERT_TRUE(wp_edit_redo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].paras[1].frame, f);
    ASSERT_TRUE(wp_edit_set_frame(&doc, &journal, 0, 1, (wp_frame)99) == WP_RANGE);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

static wp_key_event key_char(u32 cp)
{
    wp_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.codepoint = cp;
    return ev;
}

static wp_key_event key_special(wp_special_key k)
{
    wp_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.special = (u16)k;
    return ev;
}

static void caret_to(wp_app_ctx *ctx, u32 pi)
{
    wp_pos *c = wp_keymap_cursor(ctx);
    memset(c, 0, sizeof(*c));
    c->paragraph = pi;
}

/* Edit > Arrange: a paragraph placed on the page; another sent behind
   the text; the first brought to the front of a later one; Send to Back
   with nothing lower raises the others; back in the text; all undone. */
void test_stacking_arrange_action(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    const wp_action *a = wp_action_find(WP_ACT_EDIT_ARRANGE);
    u32 i;
    const char *t;

    ASSERT_TRUE(a != NULL && a->group == WP_MENU_EDIT && a->handler != NULL);
    if (a == NULL || a->handler == NULL) return;
    ASSERT_TRUE(format_txt_import((const u8 *)"Body\nPic one\nPic two\n", 21, &doc) == WP_OK);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_ATARIWORKS, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;

    /* Not in a frame: Arrange goes straight to the position prompt. */
    caret_to(&ctx, 1);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    for (i = 0; i < 30; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    for (t = "2 3 1.5"; *t; t++) (void)wp_keymap_feed_key(&ctx, key_char((u8)*t), 0);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_TRUE(frame_of(&doc, 1) != NULL);
    if (frame_of(&doc, 1) == NULL) goto out;
    ASSERT_EQ_U32((u32)frame_of(&doc, 1)->x, 2880);
    ASSERT_EQ_U32((u32)frame_of(&doc, 1)->y, 4320);
    ASSERT_EQ_U32((u32)frame_of(&doc, 1)->w, 2160);
    ASSERT_EQ_U32(frame_of(&doc, 1)->xref, WP_FRAME_X_PAGE);
    ASSERT_EQ_U32(frame_of(&doc, 1)->yref, WP_FRAME_Y_PAGE);

    /* The second placed too (a width of the column's), then behind. */
    caret_to(&ctx, 2);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    for (i = 0; i < 30; i++) (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_BACKSPACE), 0);
    for (t = "2 3"; *t; t++) (void)wp_keymap_feed_key(&ctx, key_char((u8)*t), 0);
    (void)wp_keymap_feed_key(&ctx, key_special(WP_KEY_ENTER), 0);
    ASSERT_TRUE(frame_of(&doc, 2) != NULL && frame_of(&doc, 2)->w == 0);
    window_host_next_choice(3);                         /* Behind Text */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(frame_of(&doc, 2)->behind, 1);
    window_host_next_choice(4);                         /* In Front of Text */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(frame_of(&doc, 2)->behind, 0);

    /* Both in front at z 0: the first to the front goes above. */
    caret_to(&ctx, 1);
    window_host_next_choice(1);                         /* Bring to Front */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(frame_of(&doc, 1)->z, 1);
    ASSERT_EQ_U32(frame_of(&doc, 2)->z, 0);
    /* The second sent to the back: the first is at 1, so 0 is under it
       and nothing else moves. */
    caret_to(&ctx, 2);
    window_host_next_choice(2);                         /* Send to Back */
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(frame_of(&doc, 2)->z, 0);
    ASSERT_EQ_U32(frame_of(&doc, 1)->z, 1);
    /* And the first sent to the back: the other is at 0, so it is
       lifted to 1 and this one goes to 0. */
    caret_to(&ctx, 1);
    window_host_next_choice(2);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(frame_of(&doc, 1)->z, 0);
    ASSERT_EQ_U32(frame_of(&doc, 2)->z, 1);

    /* Back in the text, then every step undone to plain paragraphs. */
    window_host_next_choice(5);
    ASSERT_TRUE(a->handler(&ctx) == WP_OK);
    ASSERT_EQ_U32(doc.sections[0].paras[1].frame, 0);
    while (wp_edit_undo(&doc, &journal) == WP_OK) ;
    ASSERT_EQ_U32(doc.sections[0].paras[1].frame, 0);
    ASSERT_EQ_U32(doc.sections[0].paras[2].frame, 0);
out:
    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
