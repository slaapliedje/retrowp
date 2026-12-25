/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Pictures by hand (M40 T40.2): a picture's size changed and undone;
   dragged and resized in page view; Edit > Arrange > Size. */
#include <string.h>
#include "test.h"
#include "docmodel.h"
#include "editing.h"
#include "format_txt.h"
#include "pageview.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "picdrag.h"
#include "window_host.h"

/* "One", a 40 by 20 picture shown 600 by 300 twips, "Two". */
static wp_bool picture_doc(wp_document *doc, wp_undo_journal *j)
{
    wp_image_desc d;
    wp_pos at;

    if (format_txt_import((const u8 *)"One\nTwo\n", 8, doc) != WP_OK) return WP_FALSE;
    wp_undo_journal_init(j);
    memset(&d, 0, sizeof(d));
    d.width_px = 40;
    d.height_px = 20;
    d.display_width_twips = 600;
    d.display_height_twips = 300;
    d.palette_count = 2;
    memset(&at, 0, sizeof(at));
    at.offset = 3;
    return (wp_bool)(wp_edit_insert_image(doc, j, at, &d) == WP_OK);
}

static const wp_image_desc *shown(wp_document *doc)
{
    return wp_document_image_get(doc, doc->sections[0].paras[1].image);
}

void test_picture_size_undo_redo(void)
{
    wp_document doc;
    wp_undo_journal j;
    u16 count;

    ASSERT_TRUE(picture_doc(&doc, &j));
    ASSERT_EQ_U32(doc.sections[0].paras[1].kind, WP_PARA_IMAGE);
    ASSERT_TRUE(wp_edit_set_image_size(&doc, &j, 0, 1, 1200, 900) == WP_OK);
    ASSERT_EQ_U32(shown(&doc)->display_width_twips, 1200);
    ASSERT_EQ_U32(shown(&doc)->display_height_twips, 900);
    ASSERT_EQ_U32(shown(&doc)->width_px, 40);
    ASSERT_TRUE(wp_edit_undo(&doc, &j) == WP_OK);
    ASSERT_EQ_U32(shown(&doc)->display_width_twips, 600);
    ASSERT_TRUE(wp_edit_redo(&doc, &j) == WP_OK);
    ASSERT_EQ_U32(shown(&doc)->display_width_twips, 1200);

    /* A size it has had is found again, not added. */
    count = doc.image_count;
    ASSERT_TRUE(wp_edit_set_image_size(&doc, &j, 0, 1, 600, 300) == WP_OK);
    ASSERT_TRUE(wp_edit_set_image_size(&doc, &j, 0, 1, 1200, 900) == WP_OK);
    ASSERT_EQ_U32(doc.image_count, count);

    ASSERT_TRUE(wp_edit_set_image_size(&doc, &j, 0, 0, 600, 300) == WP_RANGE);
    ASSERT_TRUE(wp_edit_set_image_size(&doc, &j, 0, 1, 0, 300) == WP_RANGE);
    ASSERT_TRUE(wp_edit_set_image_size(&doc, &j, 0, 99, 600, 300) == WP_RANGE);
    wp_undo_journal_free(&j);
    wp_document_free(&doc);
}

/* -- By hand, in page view -------------------------------------------- */

static i32 px15(i32 t) { return t / 15; }
static i32 tw15(i32 p) { return p * 15; }

/* Every inverted pixel counted twice is no pixel: the outline is gone. */
static u8 g_ink[600][800];
static void ink(void *user, i32 x, i32 y, i32 w, i32 h)
{
    i32 i, k;
    WP_UNUSED(user);
    for (k = y; k < y + h; k++)
        for (i = x; i < x + w; i++)
            if (k >= 0 && k < 600 && i >= 0 && i < 800) g_ink[k][i] ^= 1;
}
static u32 inked(void)
{
    u32 n = 0, i;
    for (i = 0; i < sizeof(g_ink); i++) n += ((const u8 *)g_ink)[i];
    return n;
}

typedef struct { wp_document doc; wp_undo_journal j; wp_app_ctx ctx; } rig;

static wp_bool rig_up(rig *r)
{
    if (!picture_doc(&r->doc, &r->j)) return WP_FALSE;
    /* 1500 by 750 twips: 100 by 50 pixels at 100 percent. */
    if (wp_edit_set_image_size(&r->doc, &r->j, 0, 1, 1500, 750) != WP_OK) return WP_FALSE;
    wp_app_ctx_init(&r->ctx, WP_KEYMAP_ATARIWORKS, &r->doc, &r->j);
    r->ctx.doc_loaded = WP_TRUE;
    r->ctx.page_view = WP_TRUE;
    wp_pagecanvas_init(&r->ctx.canvas, px15, px15, tw15, tw15);
    r->ctx.canvas.fit = WP_ZOOM_FIXED;
    r->ctx.canvas.set_zoom = 100;
    (void)wp_pageview_relayout(&r->doc, 0);
    return (wp_bool)(wp_pagecanvas_update(&r->ctx.canvas, &r->doc, 800, 600) == WP_OK);
}

static void again(rig *r)
{
    (void)wp_pageview_relayout(&r->doc, 0);
    (void)wp_pagecanvas_update(&r->ctx.canvas, &r->doc, 800, 600);
}

static void rig_down(rig *r)
{
    wp_pagecanvas_free(&r->ctx.canvas);
    wp_undo_journal_free(&r->j);
    wp_document_free(&r->doc);
}

static u32 g_left;   /* outline pixels any drag left behind */

static wp_bool drag(rig *r, i32 x, i32 y, i32 dx, i32 dy)
{
    wp_picdrag d;
    wp_bool changed;
    if (!wp_picdrag_begin(&r->ctx, x, y, &d)) return WP_FALSE;
    memset(g_ink, 0, sizeof(g_ink));
    wp_picdrag_move(&r->ctx, &d, x + dx / 2, y + dy / 2, ink, NULL);
    wp_picdrag_move(&r->ctx, &d, x + dx, y + dy, ink, NULL);
    changed = wp_picdrag_end(&r->ctx, &d, ink, NULL);
    g_left += inked();
    again(r);
    return changed;
}

void test_picture_drag_moves(void)
{
    static rig r;
    wp_pagecanvas_picture a, b;
    const wp_frame_desc *fr;

    ASSERT_TRUE(rig_up(&r));
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 1, &a));
    ASSERT_EQ_U32((u32)a.cw, 100);
    ASSERT_EQ_U32((u32)a.ch, 50);
    ASSERT_TRUE(!wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 0, &b));

    /* A click selects it and changes nothing. */
    ASSERT_TRUE(!drag(&r, a.cx + 20, a.cy + 20, 2, 1));
    ASSERT_EQ_U32(wp_keymap_cursor(&r.ctx)->paragraph, 1);
    ASSERT_EQ_U32(r.doc.sections[0].paras[1].frame, 0);

    /* Dragged, it lands where the outline was let go. */
    ASSERT_TRUE(drag(&r, a.cx + 20, a.cy + 20, 120, 80));
    fr = wp_document_frame_get(&r.doc, r.doc.sections[0].paras[1].frame);
    ASSERT_TRUE(fr != NULL && fr->xref == WP_FRAME_X_PAGE && fr->yref == WP_FRAME_Y_PAGE);
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 1, &b));
    ASSERT_EQ_U32((u32)b.cx, (u32)(a.cx + 120));
    ASSERT_EQ_U32((u32)b.cy, (u32)(a.cy + 80));
    /* And again from its frame: no creep. */
    ASSERT_TRUE(drag(&r, b.cx + 20, b.cy + 20, -40, 30));
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 1, &b));
    ASSERT_EQ_U32((u32)b.cx, (u32)(a.cx + 80));
    ASSERT_EQ_U32((u32)b.cy, (u32)(a.cy + 110));
    /* Off the paper: kept on it. */
    ASSERT_TRUE(drag(&r, b.cx + 20, b.cy + 20, -5000, -5000));
    fr = wp_document_frame_get(&r.doc, r.doc.sections[0].paras[1].frame);
    ASSERT_TRUE(fr != NULL && fr->x == 0 && fr->y == 0);

    /* Three drags, three undo steps, back in the text. */
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_EQ_U32(r.doc.sections[0].paras[1].frame, 0);
    ASSERT_EQ_U32(g_left, 0);
    rig_down(&r);
}

void test_picture_drag_handles(void)
{
    static rig r;
    wp_pagecanvas_picture a;
    wp_picdrag d;

    ASSERT_TRUE(rig_up(&r));
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 1, &a));
    /* Not selected yet: past its corner is not a handle. */
    ASSERT_TRUE(!wp_picdrag_begin(&r.ctx, a.cx + a.cw + 2, a.cy + a.ch + 2, &d));
    ASSERT_TRUE(!drag(&r, a.cx + 20, a.cy + 20, 0, 0));      /* selected */

    ASSERT_TRUE(drag(&r, a.cx + 99, a.cy + 49, 50, 10));     /* the corner: in proportion */
    ASSERT_EQ_U32((u32)shown(&r.doc)->display_width_twips, 2250);
    ASSERT_EQ_U32((u32)shown(&r.doc)->display_height_twips, 1125);
    ASSERT_EQ_U32(r.doc.sections[0].paras[1].frame, 0);      /* sized, not moved */
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    again(&r);
    ASSERT_TRUE(drag(&r, a.cx + 99, a.cy + 25, 40, 30));     /* the right edge */
    ASSERT_EQ_U32((u32)shown(&r.doc)->display_width_twips, 2100);
    ASSERT_EQ_U32((u32)shown(&r.doc)->display_height_twips, 750);
    ASSERT_TRUE(drag(&r, a.cx + 70, a.cy + 49, 40, 30));     /* the bottom edge */
    ASSERT_EQ_U32((u32)shown(&r.doc)->display_width_twips, 2100);
    ASSERT_EQ_U32((u32)shown(&r.doc)->display_height_twips, 1200);
    /* Pulled through itself: small, still there to pick up. */
    ASSERT_TRUE(drag(&r, a.cx + 139, a.cy + 79, -900, -900));
    ASSERT_TRUE(shown(&r.doc)->display_width_twips >= 144);
    ASSERT_TRUE(shown(&r.doc)->display_height_twips >= 144);
    ASSERT_EQ_U32(g_left, 0);
    rig_down(&r);
}

/* Arrange > Size... from the keyboard, a width alone and both. */
void test_picture_arrange_size(void)
{
    static rig r;
    const wp_action *act = wp_action_find(WP_ACT_EDIT_ARRANGE);
    static const char *const typed[2] = { "2", "3 0.5" };
    static const i32 want[2][2] = { { 2880, 1440 }, { 4320, 720 } };
    wp_key_event ev;
    const char *t;
    int k, i;

    ASSERT_TRUE(rig_up(&r) && act != NULL);
    wp_keymap_cursor(&r.ctx)->paragraph = 1;
    wp_keymap_cursor(&r.ctx)->offset = 0;
    for (k = 0; k < 2; k++) {
        window_host_next_choice(1);
        ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);
        for (i = 0; i < 30; i++) {
            memset(&ev, 0, sizeof(ev));
            ev.special = (u16)WP_KEY_BACKSPACE;
            (void)wp_keymap_feed_key(&r.ctx, ev, 0);
        }
        for (t = typed[k]; *t; t++) {
            memset(&ev, 0, sizeof(ev));
            ev.codepoint = (u8)*t;
            (void)wp_keymap_feed_key(&r.ctx, ev, 0);
        }
        memset(&ev, 0, sizeof(ev));
        ev.special = (u16)WP_KEY_ENTER;
        (void)wp_keymap_feed_key(&r.ctx, ev, 0);
        ASSERT_EQ_U32((u32)shown(&r.doc)->display_width_twips, (u32)want[k][0]);
        ASSERT_EQ_U32((u32)shown(&r.doc)->display_height_twips, (u32)want[k][1]);
    }
    ASSERT_EQ_U32(g_left, 0);
    rig_down(&r);
}

/* ^Z under Atari Works' keys: the next picture, round past the end. */
void test_picture_select_next(void)
{
    static rig r;
    const wp_action *act = wp_action_find(WP_ACT_EDIT_SELECTPICTURE);

    ASSERT_TRUE(rig_up(&r) && act != NULL);
    memset(wp_keymap_cursor(&r.ctx), 0, sizeof(wp_pos));
    ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);
    ASSERT_EQ_U32(wp_keymap_cursor(&r.ctx)->paragraph, 1);
    ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);              /* the only one: itself */
    ASSERT_EQ_U32(wp_keymap_cursor(&r.ctx)->paragraph, 1);
    wp_keymap_cursor(&r.ctx)->paragraph = 2;
    ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);
    ASSERT_EQ_U32(wp_keymap_cursor(&r.ctx)->paragraph, 1);
    rig_down(&r);
    /* None: the caret stays. */
    ASSERT_TRUE(format_txt_import((const u8 *)"One\nTwo\n", 8, &r.doc) == WP_OK);
    wp_undo_journal_init(&r.j);
    wp_app_ctx_init(&r.ctx, WP_KEYMAP_ATARIWORKS, &r.doc, &r.j);
    r.ctx.doc_loaded = WP_TRUE;
    ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);
    ASSERT_EQ_U32(wp_keymap_cursor(&r.ctx)->paragraph, 0);
    wp_undo_journal_free(&r.j);
    wp_document_free(&r.doc);
}
