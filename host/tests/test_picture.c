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
#include "drawshape.h"
#include "drawing.h"
#include "format_rtf.h"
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

static void press(rig *r, wp_special_key k)
{
    wp_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.special = (u16)k;
    (void)wp_keymap_feed_key(&r->ctx, ev, 0);
}

/* A picture placed on the page, deleted by either key: the text beside
   it stays in the text, and Undo puts the picture back in its place. */
void test_picture_delete_placed(void)
{
    static rig r;
    static const wp_special_key keys[2] = { WP_KEY_DELETE, WP_KEY_BACKSPACE };
    wp_section *sec;
    wp_frame f;
    u32 k;

    ASSERT_TRUE(rig_up(&r));
    ASSERT_TRUE(wp_action_picture_place(&r.ctx, 0, 1, 3000, 3000));
    ASSERT_TRUE(wp_edit_merge_paragraph(&r.doc, &r.j, 0, 2, NULL) == WP_OK);   /* the blank line */
    sec = &r.doc.sections[0];
    f = sec->paras[1].frame;
    ASSERT_TRUE(f != 0 && sec->para_count == 3);
    for (k = 0; k < 2; k++) {
        memset(wp_keymap_cursor(&r.ctx), 0, sizeof(wp_pos));
        wp_keymap_cursor(&r.ctx)->paragraph = 1;
        press(&r, keys[k]);
        ASSERT_EQ_U32(sec->para_count, 2);
        ASSERT_TRUE(sec->paras[0].frame == 0 && sec->paras[1].frame == 0);
        ASSERT_TRUE(sec->paras[0].run_count == 1 && sec->paras[1].run_count == 1);
        ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
        ASSERT_EQ_U32(sec->para_count, 3);
        ASSERT_TRUE(sec->paras[1].kind == WP_PARA_IMAGE && sec->paras[1].frame == f && sec->paras[2].frame == 0);
        ASSERT_TRUE(wp_edit_redo(&r.doc, &r.j) == WP_OK);
        ASSERT_EQ_U32(sec->para_count, 2);
        ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    }
    /* From the text beside it, before and after: the same. */
    for (k = 0; k < 2; k++) {
        ASSERT_TRUE(wp_edit_merge_paragraph(&r.doc, &r.j, 0, k, NULL) == WP_OK);
        ASSERT_EQ_U32(sec->para_count, 2);
        ASSERT_TRUE(sec->paras[0].frame == 0 && sec->paras[1].frame == 0 && sec->paras[1].run_count == 1);
        ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
        ASSERT_TRUE(sec->paras[1].frame == f && sec->paras[2].frame == 0);
    }
    rig_down(&r);
}

/* -- Shapes (M40 T40.3) ----------------------------------------------- */

static wp_bool shape_at(rig *r, u32 pi, wp_shape *s)
{
    const wp_section *sec = &r->doc.sections[0];
    if (pi >= sec->para_count || sec->paras[pi].kind != WP_PARA_IMAGE) return WP_FALSE;
    return wp_shape_read(&r->doc, wp_document_image_get(&r->doc, sec->paras[pi].image), s);
}

/* No picture: "One" and "Two". */
static wp_bool text_rig(rig *r)
{
    if (!rig_up(r)) return WP_FALSE;
    while (wp_edit_undo(&r->doc, &r->j) == WP_OK && r->doc.sections[0].para_count > 2) { }
    again(r);
    memset(wp_keymap_cursor(&r->ctx), 0, sizeof(wp_pos));
    return (wp_bool)(r->doc.sections[0].para_count == 2);
}

void test_shape_drawn_by_hand(void)
{
    static rig r;
    wp_shape s;
    wp_pagecanvas_picture p;
    const wp_frame_desc *fr;
    i32 px, py, pw, ph;
    u32 si, pi;

    ASSERT_TRUE(text_rig(&r));
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 0, &px, &py, &pw, &ph));
    g_left = 0;
    wp_draw_arm(WP_SHAPE_BOX);
    /* Off the paper: not a shape's, and the tool is kept. */
    ASSERT_TRUE(!drag(&r, px - 3, py + 50, 10, 10));
    ASSERT_TRUE(wp_draw_armed());
    ASSERT_TRUE(drag(&r, px + 300, py + 300, -100, -60));    /* up and to the left */
    ASSERT_TRUE(!wp_draw_armed());
    ASSERT_EQ_U32(g_left, 0);
    ASSERT_EQ_U32(r.doc.sections[0].para_count, 3);          /* no blank line beside it */
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.kind == WP_SHAPE_BOX && !s.filled);
    ASSERT_TRUE(s.w == 1500 && s.h == 900);
    fr = wp_document_frame_get(&r.doc, r.doc.sections[0].paras[1].frame);
    ASSERT_TRUE(fr != NULL && fr->behind && fr->x == 3000 && fr->y == 3600);
    ASSERT_EQ_U32(wp_keymap_cursor(&r.ctx)->paragraph, 1);   /* selected */

    /* No fill: its line is there to click, its inside is not. */
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 1, &p));
    ASSERT_TRUE(p.cx == px + 200 && p.cy == py + 240 && p.cw == 100 && p.ch == 60);
    ASSERT_TRUE(wp_pagecanvas_picture_at(&r.ctx.canvas, &r.doc, p.cx + 1, p.cy + 30, &si, &pi) && pi == 1);
    ASSERT_TRUE(!wp_pagecanvas_picture_at(&r.ctx.canvas, &r.doc, p.cx + 50, p.cy + 30, &si, &pi));
    /* Filled, all of it. */
    ASSERT_TRUE(wp_draw_set_pattern(&r.ctx, 80, 128));
    again(&r);
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.pen == 80 && s.filled && s.fill_rgb[0] == 128);
    ASSERT_TRUE(wp_pagecanvas_picture_at(&r.ctx.canvas, &r.doc, p.cx + 50, p.cy + 30, &si, &pi) && pi == 1);

    /* Hatched, and grey again. */
    ASSERT_TRUE(wp_draw_set_pattern(&r.ctx, 80, WP_FILL_HATCH(WP_DRAW_HATCH_GRID)));
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.filled == WP_DRAW_HATCH_GRID && s.fill_rgb[0] == 0);
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.filled == WP_DRAW_SOLID && s.fill_rgb[0] == 128);

    /* Sized, its line stays as thick; moved like any picture. */
    ASSERT_TRUE(drag(&r, p.cx + 99, p.cy + 30, 100, 0));
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.w == 3000 && s.h == 900 && s.pen == 80);
    ASSERT_TRUE(drag(&r, p.cx + 50, p.cy + 30, 40, 40));
    fr = wp_document_frame_get(&r.doc, r.doc.sections[0].paras[1].frame);
    ASSERT_TRUE(fr != NULL && fr->behind && fr->x == 3600 && fr->y == 4200);

    /* Drawn, filled, sized, moved: four steps, and no trace. */
    for (si = 0; si < 4; si++) ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_EQ_U32(r.doc.sections[0].para_count, 2);
    ASSERT_TRUE(wp_edit_redo(&r.doc, &r.j) == WP_OK);
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.w == 1500);
    (void)wp_draw_set_pattern(&r.ctx, 20, -1);
    rig_down(&r);
}

void test_shape_lines(void)
{
    static rig r;
    wp_shape s;
    const wp_frame_desc *fr;
    wp_image_desc d;
    i32 px, py, pw, ph;

    ASSERT_TRUE(text_rig(&r));
    (void)wp_draw_set_pattern(&r.ctx, 20, -1);
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 0, &px, &py, &pw, &ph));
    wp_draw_arm(WP_SHAPE_LINE);
    ASSERT_TRUE(drag(&r, px + 100, py + 300, 200, 1));       /* as good as level */
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.kind == WP_SHAPE_LINE && s.way == WP_SHAPE_FLAT);
    fr = wp_document_frame_get(&r.doc, r.doc.sections[0].paras[1].frame);
    ASSERT_TRUE(s.w == 3000 && fr->x == 1500 && fr->y + s.h / 2 == 4500);
    wp_draw_arm(WP_SHAPE_LINE);
    ASSERT_TRUE(drag(&r, px + 100, py + 400, 0, 100));
    ASSERT_TRUE(shape_at(&r, 2, &s) && s.way == WP_SHAPE_UPRIGHT && s.h == 1500);   /* over the first */
    wp_draw_arm(WP_SHAPE_LINE);
    ASSERT_TRUE(drag(&r, px + 100, py + 400, 100, -100));
    ASSERT_TRUE(shape_at(&r, 3, &s) && s.way == 0 && s.up && s.w == 1500 && s.h == 1500);
    /* On it, and in its box but off it. */
    d = *wp_document_image_get(&r.doc, r.doc.sections[0].paras[3].image);
    ASSERT_TRUE(wp_shape_hit(&r.doc, &d, 500, 1000, 60));
    ASSERT_TRUE(!wp_shape_hit(&r.doc, &d, 500, 500, 60));
    wp_draw_arm(WP_SHAPE_LINE);
    ASSERT_TRUE(drag(&r, px + 100, py + 300, 100, 100));
    ASSERT_TRUE(shape_at(&r, 4, &s) && s.way == 0 && !s.up);
    /* A line keeps a line, whatever is asked. */
    ASSERT_TRUE(wp_draw_set_pattern(&r.ctx, 0, 128));
    ASSERT_TRUE(shape_at(&r, 4, &s) && s.pen > 0);
    (void)wp_draw_set_pattern(&r.ctx, 20, -1);

    /* An oval's line. */
    wp_draw_arm(WP_SHAPE_OVAL);
    ASSERT_TRUE(drag(&r, px + 100, py + 300, 200, 100));
    d = *wp_document_image_get(&r.doc, r.doc.sections[0].paras[5].image);
    ASSERT_TRUE(wp_shape_hit(&r.doc, &d, 1500, 10, 60));
    ASSERT_TRUE(!wp_shape_hit(&r.doc, &d, 1500, 750, 60));
    ASSERT_TRUE(!wp_shape_hit(&r.doc, &d, 20, 20, 60));      /* its box's corner */

    /* The first of a run deleted: the first, not its neighbour. */
    memset(wp_keymap_cursor(&r.ctx), 0, sizeof(wp_pos));
    wp_keymap_cursor(&r.ctx)->paragraph = 1;
    press(&r, WP_KEY_DELETE);
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.way == WP_SHAPE_UPRIGHT);
    ASSERT_EQ_U32(r.doc.sections[0].para_count, 6);
    rig_down(&r);
}

/* A click alone, a document of one paragraph, and one whose first page
   is all one paragraph: a shape lands on the page it was drawn on. */
void test_shape_lands_on_its_page(void)
{
    static rig r;
    static char text[60000];
    wp_shape s;
    wp_pagecanvas_picture p;
    i32 px, py, pw, ph;
    u32 i, page, refused = 0;

    ASSERT_TRUE(text_rig(&r));
    ASSERT_TRUE(wp_edit_merge_paragraph(&r.doc, &r.j, 0, 0, NULL) == WP_OK);
    again(&r);
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 0, &px, &py, &pw, &ph));
    wp_draw_arm(WP_SHAPE_ROUND);
    ASSERT_TRUE(drag(&r, px + 200, py + 200, 0, 0));
    ASSERT_TRUE(shape_at(&r, 0, &s) && s.kind == WP_SHAPE_ROUND && s.w == 2160 && s.h == 1440 && s.corner > 0);
    rig_down(&r);

    /* A long paragraph over three pages, then short ones. */
    for (i = 0; i < 58000; i++) text[i] = (char)(i % 6 == 5 ? ' ' : 'x');
    for (; i < 58400; i++) text[i] = (char)(i % 4 == 3 ? '\n' : 'y');
    ASSERT_TRUE(format_txt_import((const u8 *)text, i, &r.doc) == WP_OK);
    wp_undo_journal_init(&r.j);
    wp_app_ctx_init(&r.ctx, WP_KEYMAP_ATARIWORKS, &r.doc, &r.j);
    r.ctx.doc_loaded = r.ctx.page_view = WP_TRUE;
    wp_pagecanvas_init(&r.ctx.canvas, px15, px15, tw15, tw15);
    r.ctx.canvas.fit = WP_ZOOM_FIXED;
    r.ctx.canvas.set_zoom = 100;
    again(&r);
    ASSERT_TRUE(r.ctx.canvas.page_count > 2);
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 0, &px, &py, &pw, &ph));
    wp_draw_arm(WP_SHAPE_BOX);
    ASSERT_TRUE(drag(&r, px + 200, py + 200, 100, 100));
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 0, &p) && p.cy == py + 200);
    for (page = 1; page < r.ctx.canvas.page_count; page++) {
        ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, page, &px, &py, &pw, &ph));
        i = r.doc.sections[0].para_count;
        wp_draw_arm(WP_SHAPE_BOX);
        if (drag(&r, px + 200, py + 200, 100, 100)) {
            ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0,
                                                   wp_keymap_cursor(&r.ctx)->paragraph, &p));
            ASSERT_TRUE(p.cx == px + 200 && p.cy == py + 200);
        } else {
            ASSERT_TRUE(page + 1 < r.ctx.canvas.page_count);   /* refused, and nothing added */
            ASSERT_EQ_U32(r.doc.sections[0].para_count, i);
            refused++;
        }
    }
    ASSERT_TRUE(refused > 0);
    ASSERT_EQ_U32(g_left, 0);
    rig_down(&r);
}

/* Saved and read back, each is the shape it was. */
void test_shape_saved(void)
{
    static rig r;
    static u8 file[20000];
    wp_document back;
    wp_shape a, b;
    i32 px, py, pw, ph;
    u32 len = 0, k;

    ASSERT_TRUE(text_rig(&r));
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 0, &px, &py, &pw, &ph));
    for (k = 0; k < 4; k++) {
        memset(wp_keymap_cursor(&r.ctx), 0, sizeof(wp_pos));
        (void)wp_draw_set_pattern(&r.ctx, k == 1 ? 0 : 40, k == 2 ? -1 : 192);
        wp_draw_arm((wp_shape_kind)k);
        ASSERT_TRUE(drag(&r, px + 100, py + 200 + (i32)k * 40, 150, 90));
    }
    ASSERT_TRUE(format_rtf_export(&r.doc, file, sizeof(file), &len) == WP_OK);
    ASSERT_TRUE(format_rtf_import(file, len, &back) == WP_OK);
    ASSERT_EQ_U32(back.sections[0].para_count, r.doc.sections[0].para_count);
    for (k = 1; k <= 4; k++) {
        const wp_frame_desc *fa = wp_document_frame_get(&r.doc, r.doc.sections[0].paras[k].frame);
        const wp_frame_desc *fb = wp_document_frame_get(&back, back.sections[0].paras[k].frame);
        ASSERT_TRUE(shape_at(&r, k, &a));
        ASSERT_TRUE(wp_shape_read(&back, wp_document_image_get(&back, back.sections[0].paras[k].image), &b));
        ASSERT_TRUE(memcmp(&a, &b, sizeof(a)) == 0);
        ASSERT_TRUE(fa != NULL && fb != NULL && fa->x == fb->x && fa->y == fb->y && fa->behind == fb->behind);
    }
    (void)wp_draw_set_pattern(&r.ctx, 20, -1);
    wp_document_free(&back);
    rig_down(&r);
}

/* Edit > Draw... arms the shape chosen, in page view; ^D is Draw Pattern. */
void test_shape_menu(void)
{
    static rig r;
    wp_shape s;
    wp_key_event ev;
    wp_keymap_outcome out;

    ASSERT_TRUE(text_rig(&r));
    r.ctx.page_view_able = WP_TRUE;
    r.ctx.page_view = WP_FALSE;
    window_host_next_choice(3);
    ASSERT_TRUE(wp_action_find(WP_ACT_EDIT_DRAW)->handler(&r.ctx) == WP_OK);
    ASSERT_TRUE(wp_draw_armed() && wp_draw_tool() == WP_SHAPE_OVAL && r.ctx.page_view);
    ASSERT_TRUE(wp_draw_place(&r.ctx, 0, 1000, 1000, 3000, 2000));
    ASSERT_TRUE(shape_at(&r, 1, &s) && s.kind == WP_SHAPE_OVAL);
    memset(&ev, 0, sizeof(ev));
    ev.codepoint = 'd';
    ev.mods = (u8)WP_MOD_CTRL;
    out = wp_keymap_feed_key(&r.ctx, ev, 4);
    ASSERT_EQ_U32((u32)WP_ACT_EDIT_DRAWPATTERN, out.action_id);
    rig_down(&r);
}

/* A picture dragged onto the next page, from the text and then back from
   its frame; each one undo step. */
void test_picture_drag_to_page(void)
{
    static rig r;
    wp_pagecanvas_picture a, b;
    i32 px, py, pw, ph, qx, qy;
    wp_pos at;
    u32 i, paras, pi, si;

    ASSERT_TRUE(rig_up(&r));
    /* Text enough for three pages after the picture. */
    memset(&at, 0, sizeof(at));
    at.paragraph = 2;
    for (i = 0; i < 150; i++) {
        ASSERT_TRUE(wp_edit_split_paragraph(&r.doc, &r.j, at, NULL) == WP_OK);
        ASSERT_TRUE(wp_edit_insert_text(&r.doc, &r.j, at, (const u8 *)"Line", 4, NULL) == WP_OK);
    }
    again(&r);
    ASSERT_TRUE(r.ctx.canvas.page_count >= 3);
    paras = r.doc.sections[0].para_count;
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, 1, &a));
    ASSERT_EQ_U32(a.page, 0);
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 0, &qx, &qy, &pw, &ph));
    ASSERT_TRUE(wp_pagecanvas_page_rect(&r.ctx.canvas, 1, &px, &py, &pw, &ph));
    /* To 200, 300 pixels from the second page's corner. */
    ASSERT_TRUE(drag(&r, a.cx + 20, a.cy + 20, px + 200 - a.cx, py + 300 - a.cy));
    ASSERT_EQ_U32(r.doc.sections[0].para_count, paras);
    si = wp_keymap_cursor(&r.ctx)->section;
    pi = wp_keymap_cursor(&r.ctx)->paragraph;
    ASSERT_TRUE(pi > 1);
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, si, pi, &b));
    ASSERT_EQ_U32(b.page, 1);
    ASSERT_EQ_U32((u32)(b.cx - px), 200);
    ASSERT_EQ_U32((u32)(b.cy - py), 300);
    /* And back. */
    ASSERT_TRUE(drag(&r, b.cx + 20, b.cy + 20, qx + 250 - b.cx, qy + 400 - b.cy));
    ASSERT_TRUE(wp_pagecanvas_picture_rect(&r.ctx.canvas, &r.doc, 0, wp_keymap_cursor(&r.ctx)->paragraph, &b));
    ASSERT_EQ_U32(b.page, 0);
    ASSERT_EQ_U32((u32)(b.cx - qx), 250);
    ASSERT_EQ_U32((u32)(b.cy - qy), 400);
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    again(&r);
    ASSERT_EQ_U32(r.doc.sections[0].para_count, paras);
    ASSERT_EQ_U32(r.doc.sections[0].paras[1].kind, WP_PARA_IMAGE);
    ASSERT_EQ_U32(r.doc.sections[0].paras[1].frame, 0);
    ASSERT_TRUE(wp_edit_redo(&r.doc, &r.j) == WP_OK);
    ASSERT_TRUE(r.doc.sections[0].paras[1].kind != WP_PARA_IMAGE);
    ASSERT_EQ_U32(g_left, 0);
    rig_down(&r);
}

/* Arrange > Hide Picture... asks a name, Show Picture brings it back;
   RTF keeps both. */
void test_picture_hide(void)
{
    static rig r;
    const wp_action *act = wp_action_find(WP_ACT_EDIT_ARRANGE);
    static u8 rtf[65536];
    wp_document back;
    wp_drawing_builder b;
    static const i16 box[4] = { 0, 0, 100, 100 };
    wp_image h;
    u32 len = 0, i, found = 0;
    wp_key_event ev;
    const char *t;

    ASSERT_TRUE(rig_up(&r) && act != NULL);
    wp_keymap_cursor(&r.ctx)->paragraph = 1;
    window_host_next_choice(2);
    ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);
    ASSERT_TRUE(r.ctx.prompt.active);
    memset(&ev, 0, sizeof(ev));
    ev.special = (u16)WP_KEY_BACKSPACE;
    for (i = 0; i < 64; i++) (void)wp_keymap_feed_key(&r.ctx, ev, 0);
    for (t = "Lo{go"; *t; t++) {
        memset(&ev, 0, sizeof(ev));
        ev.codepoint = (u8)*t;
        (void)wp_keymap_feed_key(&r.ctx, ev, 0);
    }
    press(&r, WP_KEY_ENTER);
    ASSERT_EQ_U32(shown(&r.doc)->hidden, 1);
    ASSERT_EQ_U32(shown(&r.doc)->source_name.length, 5);
    /* Sized, it stays hidden; shown again, it keeps its name. */
    ASSERT_TRUE(wp_action_picture_size(&r.ctx, 0, 1, 2000, 1000));
    ASSERT_EQ_U32(shown(&r.doc)->hidden, 1);
    window_host_next_choice(2);
    ASSERT_TRUE(act->handler(&r.ctx) == WP_OK);
    ASSERT_EQ_U32(shown(&r.doc)->hidden, 0);
    ASSERT_EQ_U32(shown(&r.doc)->source_name.length, 5);
    ASSERT_TRUE(wp_edit_undo(&r.doc, &r.j) == WP_OK);
    ASSERT_EQ_U32(shown(&r.doc)->hidden, 1);

    /* Two drawings, the first hidden: RTF says which. */
    wp_drawing_builder_init(&b);
    wp_drawing_shape(&b, WP_DRAW_RECT, box);
    ASSERT_TRUE(b.error == WP_OK);
    for (i = 0; i < 2; i++) {
        ASSERT_TRUE(wp_document_drawing_add(&r.doc, b.bytes, b.length, 100, 100, 1440, 1440, "A", &h) == WP_OK);
        r.doc.images[h].hidden = (u8)(i == 0);
        ASSERT_TRUE(wp_edit_add_image(&r.doc, &r.j, 0, 2 + i, wp_document_image_get(&r.doc, h), 0) == WP_OK);
    }
    wp_drawing_builder_free(&b);
    ASSERT_TRUE(format_rtf_export(&r.doc, rtf, sizeof(rtf), &len) == WP_OK);
    ASSERT_TRUE(format_rtf_import(rtf, len, &back) == WP_OK);
    for (i = 0; i < back.sections[0].para_count; i++) {
        const wp_paragraph *p = &back.sections[0].paras[i];
        const wp_image_desc *d;
        if (p->kind != (u8)WP_PARA_IMAGE) continue;
        d = wp_document_image_get(&back, p->image);
        ASSERT_EQ_U32(d->hidden, found == 0);
        ASSERT_EQ_U32(d->source_name.length, found == 0);
        found++;
    }
    ASSERT_EQ_U32(found, 2);
    wp_document_free(&back);
    rig_down(&r);
}
