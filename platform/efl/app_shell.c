/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Elementary.h>
#include <Ecore_Input.h>

#include "platform.h"
#include "app_shell.h"
#include "docmodel.h"
#include "strpool.h"
#include "layout.h"
#include "devout.h"
#include "format_txt.h"
#include "editing.h"
#include "keyevent.h"
#include "keymap.h"
#include "app_ctx.h"
#include "actions.h"
#include "appname.h"
#include "recovery.h"
#include "autosave.h"
#include "settings.h"
#include "cisummary.h"
#include "imgcache.h"
#include "pageview.h"
#include "pagecanvas.h"
#include "picdrag.h"
#include "drawpaint.h"
#include "drawing.h"
#include "paraborder.h"
#include "rulerbar.h"
#include "selspan.h"
#include "screenline.h"
#include "viewport.h"
#include "tools.h"
#include "menubar.h"
#include "offload.h"
#include "config.h"
#include "help_doc.h"
#include "help_view.h"
#include "statusline.h"
#include "help_retrowp.h"
#include "utf8.h"
#include "ft_internal.h"
#include "efl_internal.h"

/* RetroWP on the Enlightenment libraries (M39), for a desktop made of
   them. A window with Elementary's own menu bar, built from the shared
   action registry, and Elementary's scroller holding one image, the
   document: painted through retroplat's FreeType backend (backends/ft)
   into a buffer the size of what shows. Dialogs, the file selector and
   the clipboard are retroplat's EFL backend. No theme code: the widgets
   are plain ones and wear the desktop's theme.

   It follows the Motif shell (platform/motif/app_shell.c), which follows
   the Mac's; the differences are the toolkit's. EFL's callbacks only
   note down what happened (note()), and the loop in app_shell_main acts
   on it, so a dialog can wait for its answer without nesting one EFL
   callback in another (efl_internal.h).

   The keys are Word's to begin with -- Ctrl+S, Ctrl+C, Ctrl+Z, what a
   Linux desktop's programs use -- until Settings say otherwise; the
   settings file is the terminal version's, so a scheme chosen there is
   used here. */

/* ---- The application's state ------------------------------------------ */
static wp_document     g_doc;
static wp_undo_journal g_journal;
static wp_app_ctx      g_ctx;
static wp_bool         g_quit = WP_FALSE;

static Evas_Object *g_win, *g_scroller, *g_img, *g_menu;
static ft_pixel *g_buf = NULL;            /* the paint: g_buf_w x g_buf_h pixels */
static i32 g_buf_w = 0, g_buf_h = 0;
static ft_gc g_pgc;

static char g_home[WP_APP_PATH_MAX];
static const char *g_start_file = NULL;
static char g_clipart_path[WP_APP_PATH_MAX];
static char g_cjk_font_path[WP_APP_PATH_MAX];
static char g_kana_dict_path[WP_APP_PATH_MAX];
static char g_config_path[WP_APP_PATH_MAX];
static char g_recovery_path[WP_APP_PATH_MAX];

static wp_help_doc        g_help_doc;
static wp_bool            g_help_doc_loaded = WP_FALSE;
static wp_help_view_state g_help_view;
static wp_bool            g_help_active = WP_FALSE;

static i32 g_content_width_twips = 0;
static i32 g_ui_scale = 1;
static u32 g_painted_frags = 0;
static wp_bool g_ci_active = WP_FALSE;
static u32 g_ci_events = 0;
static u8 g_last_ascii = 0;

/* Ten points, grown only by the part of the UI scale that the screen's
   own scaling (ft_set_dpi) has not already given it. */
static i32 g_status_twips = 200;
#define WP_EFL_STATUS_TWIPS   (g_status_twips)
#define WP_EFL_HELP_TWIPS   240
#define WP_DOC_LEFT_MARGIN_PX  6
#define WP_DOC_RIGHT_MARGIN_PX 4
#define WP_DOC_TOP_MARGIN_PX   8
#define WP_DOC_MIN_CONTENT_PX  20

#define WP_EFL_OFFLOAD_ENDPOINT "serial:/dev/ttyUSB0:9600"
#define WP_EFL_PRINTER          "|lp -s 2>/dev/null"

/* A rectangle, edges exclusive at right and bottom, as QuickDraw's. */
typedef struct { i32 left, top, right, bottom; } mrect;

/* ---- Where the program's files are -------------------------------------
   Beside the program (argv[0]): the clipart and the Japanese files a
   package puts there. In the user's home, dotted, or in RETROWP_HOME,
   undotted, which the gates set: the settings, the recovery file, the
   picture cache and the gates' markers -- the same files the terminal
   version uses, so the two share their settings. */
static void app_shell_set_home(const char *program)
{
    u32 n = program != NULL ? (u32)strlen(program) : 0;

    while (n > 0 && program[n - 1] != '/') n--;
    if (n >= sizeof(g_home)) n = 0;
    memcpy(g_home, program != NULL ? program : "", (size_t)n);
    g_home[n] = '\0';
}

static void home_file(const char *name, char *out, size_t cap)
{
    if (strlen(g_home) + strlen(name) >= cap) { out[0] = '\0'; return; }
    strcpy(out, g_home);
    strcat(out, name);
}

static void in_home(const char *name, char *out, size_t cap)
{
    const char *dir = getenv("RETROWP_HOME");
    wp_bool dot = WP_FALSE;

    if (dir == NULL || dir[0] == '\0') {
        dir = getenv("HOME");
        dot = WP_TRUE;
        if (dir == NULL || dir[0] == '\0') dir = ".";
    }
    if (strlen(dir) + strlen(name) + 3 > cap) { out[0] = '\0'; return; }
    strcpy(out, dir);
    strcat(out, dot ? "/." : "/");
    strcat(out, name);
}

/* Whether the spooler has somewhere to send a printout (as the terminal
   version asks: platform/unix/sys_unix.c). */
static wp_bool shell_printer_ready(void)
{
    const char *e = getenv("LPDEST");
    char line[160];
    wp_bool ready = WP_FALSE;
    FILE *p;

    if (e == NULL || e[0] == '\0') e = getenv("PRINTER");
    if (e != NULL && e[0] != '\0') return WP_TRUE;
    p = popen("lpstat -d 2>/dev/null", "r");
    if (p == NULL) return WP_FALSE;
    while (fgets(line, (int)sizeof(line), p) != NULL) {
        if (strstr(line, "destination:") != NULL) ready = WP_TRUE;
    }
    (void)pclose(p);
    return ready;
}

/* ---- The gateway ------------------------------------------------------- */
static wp_bool g_offload_tried = WP_FALSE;

static wp_bool ensure_offload(void)
{
    if (!g_offload_tried || g_ctx.offload_retry) {
        g_offload_tried = WP_TRUE;
        g_ctx.offload_retry = WP_FALSE;
        offload_init(wp_settings_offload(&g_ctx));
    }
    return offload_available();
}

/* ---- Fonts and the bars' sizes ---------------------------------------- */
static i32 font_line_height_px(i32 size_twips)
{
    plat_font *font;
    plat_font_metrics fm;
    i32 h;

    if (plat_font_open((const u8 *)"", 0, size_twips, 0, &font) != WP_OK) return 0;
    plat_font_metrics_get(font, &fm);
    h = ft_twips_to_px(fm.ascent + fm.descent + fm.leading);
    plat_font_close(font);
    return h;
}

static i32 statusline_height_px(void)
{
    return font_line_height_px(WP_EFL_STATUS_TWIPS) + 2;
}

static void relayout_document(i32 content_width_twips)
{
    g_content_width_twips = content_width_twips;
    (void)wp_pageview_relayout(&g_doc, content_width_twips);
}

static void load_sample_document(void)
{
    static const char text[] =
        WP_APP_NAME "\n"
        "\n"
        "This is the word processor of the Atari ST, the Amiga, the Mac and "
        "DOS, in a window of the Enlightenment libraries. It opens and saves "
        "RTF, Markdown and plain text, and the same files go to and from "
        "every one of those machines.\n"
        "\n"
        "Help is F1. File, Settings chooses whose keys it answers to: Word's, "
        "WordStar's, WordPerfect's and more.\n";
    wp_document nd;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &nd) == WP_OK)
        wp_action_replace_document(&g_ctx, &nd);
}

/* ---- The window's areas ------------------------------------------------ */
/* What shows of the document: the scroller less its bars. */
static mrect area_rect(void)
{
    mrect r;
    int w = 0, h = 0;

    elm_scroller_region_get(g_scroller, NULL, NULL, &w, &h);
    r.left = 0;
    r.top = 0;
    r.right = (i32)w;
    r.bottom = (i32)h;
    return r;
}

static i32 pv_twips_to_x(i32 t) { return wp_pagecanvas_zx(&g_ctx.canvas, t); }
static i32 pv_x_to_twips(i32 x) { return wp_pagecanvas_tx(&g_ctx.canvas, x); }

static wp_bool shell_rulerbar(mrect r, wp_rulerbar *rb)
{
    rb->x = r.left + 2;
    rb->y = r.top + 2;
    rb->w = r.right - r.left - 4;
    rb->icon_rows = 16;
    rb->colors = 16;
    rb->bevel = WP_TRUE;
    rb->scale = g_ui_scale;
    rb->button_w = 20 * g_ui_scale;
    rb->button_h = 18 * g_ui_scale;
    rb->scale_h = statusline_height_px() + 4 * g_ui_scale;
    rb->origin_x = r.left + WP_DOC_LEFT_MARGIN_PX;
    rb->twips_to_x = ft_twips_to_px;
    rb->x_to_twips = ft_px_to_twips;
    if (g_ctx.page_view && g_ctx.canvas.page_count > 0) {
        const wp_pos *cur = wp_keymap_cursor(&g_ctx);
        const wp_section *sec = &g_doc.sections[cur->section < g_doc.section_count ? cur->section : 0];
        i32 pw = wp_pagecanvas_zx(&g_ctx.canvas, sec->page_width);
        rb->origin_x = r.left + (g_ctx.canvas.canvas_w - pw) / 2 - g_ctx.canvas.scroll_x +
                       wp_pagecanvas_zx(&g_ctx.canvas, sec->margin_left);
        rb->twips_to_x = pv_twips_to_x;
        rb->x_to_twips = pv_x_to_twips;
    }
    return (wp_bool)(wp_rulerbar_height(rb) * 3 < r.bottom - r.top);
}

static i32 doc_top(mrect r)
{
    wp_rulerbar rb;
    i32 top = r.top + WP_DOC_TOP_MARGIN_PX;

    if (shell_rulerbar(r, &rb)) top += wp_rulerbar_height(&rb) + 2;
    return top;
}

/* ---- Painting ---------------------------------------------------------- */
static void invert_rect(i32 x, i32 y, i32 w, i32 h) { ft_invert_rect(&g_pgc, x, y, w, h); }

static void paint_status_line(mrect full, i32 bar_h)
{
    plat_font *font;
    wp_vi_status_view view;
    char mode_buf[96];

    if (!g_ctx.doc_loaded || bar_h <= 0 || bar_h > full.bottom - full.top) return;
    if (plat_font_open((const u8 *)"", 0, WP_EFL_STATUS_TWIPS, 0, &font) == WP_OK) {
        wp_keymap_get_status_view(&g_ctx, mode_buf, (u32)sizeof(mode_buf), &view);
        wp_statusline_paint((plat_gc *)&g_pgc, font, full.left, full.bottom - bar_h,
                            full.right - full.left, bar_h, &view);
        plat_font_close(font);
    }
}

static void paint_help(mrect full)
{
    plat_font *body;
    i32 hint_h, body_h, total_h = full.bottom - full.top, w = full.right - full.left;

    hint_h = statusline_height_px();
    if (hint_h > total_h) hint_h = 0;
    body_h = total_h - hint_h;
    if (body_h < 0) body_h = 0;
    if (plat_font_open((const u8 *)"", 0, WP_EFL_HELP_TWIPS, 0, &body) == WP_OK) {
        plat_font_metrics fm;
        i32 ascent = 0;

        if (plat_font_metrics_get(body, &fm) == WP_OK) ascent = ft_twips_to_px(fm.ascent);
        wp_help_view_paint((plat_gc *)&g_pgc, body, full.left + 4, full.top + 4, w - 8, body_h - 4,
                           ft_px_to_twips(w - 8), font_line_height_px(WP_EFL_HELP_TWIPS), ascent,
                           &g_help_view);
        plat_font_close(body);
    }
    if (hint_h > 0) {
        plat_font *hf;
        wp_vi_status_view view;
        static const u8 hint[] = "HELP -- j/k select, Enter follow, Backspace back, Esc/q close";

        if (plat_font_open((const u8 *)"", 0, WP_EFL_STATUS_TWIPS, 0, &hf) == WP_OK) {
            view.mode_label_utf8 = hint;
            view.mode_label_len = (u32)(sizeof(hint) - 1);
            view.pending_count = 0;
            view.pending_cmd_utf8 = NULL;
            view.pending_cmd_len = 0;
            view.where_utf8 = NULL;
            view.where_len = 0;
            wp_statusline_paint((plat_gc *)&g_pgc, hf, full.left, full.bottom - hint_h, w, hint_h, &view);
            plat_font_close(hf);
        }
    }
}

static void paint_rulerbar(mrect r)
{
    wp_rulerbar rb;
    plat_font *bf;
    plat_font_metrics bfm;

    if (shell_rulerbar(r, &rb) &&
        plat_font_open((const u8 *)"", 0, WP_EFL_STATUS_TWIPS, 0, &bf) == WP_OK) {
        plat_font_metrics_get(bf, &bfm);
        wp_rulerbar_paint((plat_gc *)&g_pgc, bf, ft_twips_to_px(bfm.ascent), &rb, &g_ctx);
        plat_font_close(bf);
    }
}

typedef struct { i32 left, top; } pv_origin;

static void pv_invert(void *user, i32 cx, i32 cy, i32 w, i32 h)
{
    const pv_origin *o = (const pv_origin *)user;
    invert_rect(o->left + cx, o->top + cy, w, h);
}

static void draw_page_view(mrect r, i32 doc_bottom)
{
    wp_pagecanvas *c = &g_ctx.canvas;
    i32 top = doc_top(r), cx, cy, ch;
    wp_selection sel;
    pv_origin o;

    (void)wp_pagecanvas_update(c, &g_doc, r.right - r.left, doc_bottom - top);
    if (!g_ctx.view.manual) (void)wp_pagecanvas_follow(c, &g_doc, wp_keymap_cursor(&g_ctx));
    paint_rulerbar(r);
    wp_pagecanvas_paint(c, &g_doc, (plat_gc *)&g_pgc, r.left, top, r.left, top,
                        r.right - r.left, doc_bottom - top);
    o.left = r.left - c->scroll_x;
    o.top = top - c->scroll_y;
    if (wp_pagecanvas_caret(c, &g_doc, wp_keymap_cursor(&g_ctx), &cx, &cy, &ch))
        plat_fill_rect((plat_gc *)&g_pgc, o.left + cx, o.top + cy, 2, ch, 0, 0, 0);
    if (wp_keymap_selection(&g_ctx, &sel)) wp_pagecanvas_selection(c, &g_doc, sel, pv_invert, &o);
    wp_picdrag_paint(&g_ctx, (plat_gc *)&g_pgc, r.left, top, r.left, top, r.right - r.left, doc_bottom - top);
}

static wp_bool line_contains_pos(const wp_line *line, u32 run, u32 offset)
{
    if (run < line->start_run || run > line->end_run) return WP_FALSE;
    if (run == line->start_run && offset < line->start_offset) return WP_FALSE;
    if (run == line->end_run && offset > line->end_offset) return WP_FALSE;
    return WP_TRUE;
}

static wp_screenline g_sl;
static wp_screen_fonts g_sfonts;

/* A picture paragraph's bitmap, from its cache file. */
static void draw_picture(const wp_image_desc *img, i32 x, i32 y, i32 w, i32 h)
{
    wp_bool drew = WP_FALSE;

    if (img->blob_path.length > 0 && img->blob_path.length < 256) {
        char path[256];
        plat_file *f;

        memcpy(path, wp_strpool_get(&g_doc.strings, img->blob_path), img->blob_path.length);
        path[img->blob_path.length] = '\0';
        if (plat_file_open(path, PLAT_FILE_READ, &f) == WP_OK) {
            u32 len = (((u32)img->width_px + 1u) / 2u) * (u32)img->height_px, got;
            u8 *px = (u8 *)mem_alloc(len);

            if (px != NULL) {
                if (plat_file_read(f, px, len, &got) == WP_OK && got == len &&
                    plat_draw_image((plat_gc *)&g_pgc, x, y, w, h, px, img->width_px, img->height_px,
                                    img->palette, img->palette_count) == WP_OK) drew = WP_TRUE;
                mem_free(px);
            }
            plat_file_close(f);
        }
    }
    if (!drew)
        plat_fill_rect((plat_gc *)&g_pgc, x, y, w, h, img->palette[0][0], img->palette[0][1], img->palette[0][2]);
}

static void draw_content(void)
{
    mrect r = area_rect();
    i32 y, view_top, doc_bottom, bar_h, content_w_px;
    wp_line_walk walk;
    u32 top_page, si, pi, li, flat = 0;
    wp_paint_passes passes;
    u16 pass;
    u16 sl_k = 0;
    plat_font *font = NULL;
    wp_cstyle cached_style = 0;
    wp_bool have_font = WP_FALSE;
    i32 own_ascent_tw = 0;
    u16 run_flags = 0;
    u8 tr = 0, tg = 0, tb = 0;
    wp_selection sel;
    wp_pos sel_from, sel_to;
    wp_bool have_sel;

    plat_fill_rect((plat_gc *)&g_pgc, 0, 0, r.right, r.bottom, 255, 255, 255);
    if (g_help_active) { paint_help(r); return; }
    if (!g_ctx.doc_loaded) return;
    have_sel = wp_keymap_selection(&g_ctx, &sel);

    bar_h = statusline_height_px();
    if (bar_h > r.bottom - r.top) bar_h = 0;
    doc_bottom = r.bottom - bar_h;
    content_w_px = r.right - r.left - WP_DOC_LEFT_MARGIN_PX - WP_DOC_RIGHT_MARGIN_PX;
    if (content_w_px < WP_DOC_MIN_CONTENT_PX) content_w_px = WP_DOC_MIN_CONTENT_PX;
    relayout_document(g_ctx.page_view ? 0 : ft_px_to_twips(content_w_px));

    if (g_ctx.page_view) {
        draw_page_view(r, doc_bottom);
        paint_status_line(r, bar_h);
        return;
    }
    paint_rulerbar(r);
    y = doc_top(r);
    g_ctx.view.view_h_px = doc_bottom - y;
    wp_viewport_follow_cursor(&g_ctx.view, &g_doc, wp_keymap_cursor(&g_ctx));

    view_top = y;
    wp_line_walk_start_view(&walk, view_top, &g_doc, g_ctx.view.top_line, ft_twips_to_px, &top_page);
    /* Frames behind the text, the text, frames in front: one walk per
       stacking pass (pageview.h; a document without frames has one).
       The pass loop is not indented, to keep the walk below as it was. */
    wp_paint_passes_init(&g_doc, &passes);
    for (pass = 0; pass < passes.count; pass++) {
    if (pass > 0) {
        flat = 0;
        wp_line_walk_start_view(&walk, view_top, &g_doc, g_ctx.view.top_line, ft_twips_to_px, &top_page);
    }
    for (si = 0; si < g_doc.section_count && walk.y <= doc_bottom; si++) {
        wp_section *sec = wp_document_section_get(&g_doc, si);
        u32 pc = (sec != NULL) ? sec->para_count : 0;

        for (pi = 0; pi < pc && walk.y <= doc_bottom; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;
            const wp_para_style *ps = wp_document_pstyle_get(&g_doc, para->style);
            u8 align = (ps != NULL) ? ps->align : WP_ALIGN_LEFT;
            const wp_pos *cur = wp_keymap_cursor(&g_ctx);
            wp_bool is_cursor_para = (wp_bool)(cur->section == si && cur->paragraph == pi);
            u32 cursor_line = 0;

            if (layout == NULL) continue;
            if (is_cursor_para && layout->line_count > 0) {
                cursor_line = layout->line_count - 1;
                for (li = 0; li < layout->line_count; li++) {
                    if (line_contains_pos(&layout->lines[li], cur->run, cur->offset)) { cursor_line = li; break; }
                }
            }

            for (li = 0; li < layout->line_count && walk.y <= doc_bottom; li++) {
                wp_line *line = &layout->lines[li];
                i32 x_px = r.left + WP_DOC_LEFT_MARGIN_PX, origin, text_y, text_h, extra;
                wp_line_fragment_iter iter;
                wp_line_fragment frag;

                if (flat++ < g_ctx.view.top_line &&
                    !((line->flags & WP_LINE_FRAME) && line->page == top_page)) continue;
                y = wp_line_walk_next(&walk, line, ft_twips_to_px);
                /* Stacking (pageview.h): each pass draws only its own lines. */
                if (!wp_paint_in_pass(&g_doc, para, &passes, pass)) continue;
                if ((line->flags & WP_LINE_FRAME) && (y < view_top || y > doc_bottom)) continue;
                if (line->flags & WP_LINE_ROW_FIRST) {
                    wp_border_draw_row((plat_gc *)&g_pgc, wp_document_trow_get(&g_doc, para->trow),
                                       line->row_h_twips,
                                       (wp_bool)(pi > 0 && sec->paras[pi - 1].trow != 0 && flat > g_ctx.view.top_line + 1),
                                       r.left + WP_DOC_LEFT_MARGIN_PX, y,
                                       ft_twips_to_px, ft_twips_to_px, r.left, r.right);
                }
                x_px += ft_twips_to_px(line->cell_x0 + line->x_twips);
                origin = x_px;
                text_y = y + ft_twips_to_px(line->text_top_twips);
                text_h = ft_twips_to_px(line->text_height_twips);
                if (line->page_start && line->page > 0)
                    wp_pageview_draw_break((plat_gc *)&g_pgc, r.left, y, r.right - r.left);
                {
                    wp_border_slice bs;
                    if (wp_line_border_slice(&g_doc, para, line, (wp_bool)(li == 0),
                                             (wp_bool)(li == layout->line_count - 1), layout->wrap_twips, &bs))
                        wp_border_draw_slice((plat_gc *)&g_pgc, &bs,
                                             r.left + WP_DOC_LEFT_MARGIN_PX + ft_twips_to_px(line->cell_x0), y,
                                             ft_twips_to_px, ft_twips_to_px, r.left, r.right);
                }
                if (para->kind == (u8)WP_PARA_IMAGE) {
                    const wp_image_desc *img = wp_document_image_get(&g_doc, para->image);
                    if (img != NULL && WP_IMAGE_IS_DRAWING(img))
                        (void)wp_paint_drawing((plat_gc *)&g_pgc, &g_doc, img, x_px, text_y,
                                               ft_twips_to_px(line->width_twips), text_h);
                    else if (img != NULL && img->palette_count > 0)
                        draw_picture(img, x_px, text_y, ft_twips_to_px(line->width_twips), text_h);
                    continue;
                }

                extra = wp_justify_space_extra_twips(&g_doc, para, line, align,
                                                     (wp_bool)(li == layout->line_count - 1), line->avail_twips);
                wp_screenline_build(&g_sl, &g_doc, para, line, align, extra,
                                    wp_screenline_measure_screen, &g_sfonts);
                sl_k = 0;
                wp_line_fragment_iter_init(&iter, line);
                while (wp_line_next_fragment(&g_doc, para, line, &iter, &frag)) {
                    wp_run *run = wp_paragraph_run_get(para, (u16)frag.run_index);
                    const u8 *bytes;
                    u32 flen = frag.byte_end - frag.byte_start;
                    i32 fw = 0;

                    if (frag.is_tab) {
                        /* Its leader (M30 T30.5), in the face of the text before it. */
                        if (frag.leader != (u8)WP_LEADER_NONE && font != NULL) {
                            u8 ch = wp_tab_leader_char(frag.leader);
                            i32 cw = 0, start = 0;
                            u32 n = 0;
                            const u8 *fill;
                            cw = wp_dev_leader_char_twips(font, ch);
                            fill = wp_tab_leader_fill(frag.leader, frag.tab_twips, cw, &n, &start);
                            if (fill != NULL)
                                wp_dev_text((plat_gc *)&g_pgc, font, NULL, NULL, x_px + ft_twips_to_px(start),
                                            text_y + ft_twips_to_px(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                            ft_twips_to_px((i32)n * cw), 0, fill, n, tr, tg, tb);
                        }
                        x_px += ft_twips_to_px(frag.tab_twips);
                        continue;
                    }
                    if (run == NULL) continue;
                    bytes = wp_strpool_get(&g_doc.strings, run->text);
                    if (bytes == NULL) continue;
                    if (!have_font || run->style != cached_style) {
                        const wp_char_style *cs = wp_document_cstyle_get(&g_doc, run->style);
                        if (cs != NULL) {
                            plat_font_metrics fm;
                            if (font != NULL) { plat_font_close(font); font = NULL; }
                            have_font = WP_FALSE;
                            if (wp_cstyle_font_open(&g_doc, cs, &font) == WP_OK &&
                                plat_font_metrics_get(font, &fm) == WP_OK) {
                                own_ascent_tw = fm.ascent;
                                run_flags = cs->flags;
                                cached_style = run->style;
                                have_font = WP_TRUE;
                                tr = cs->color_r; tg = cs->color_g; tb = cs->color_b;
                            } else {
                                font = NULL;
                            }
                        }
                    }
                    if (flen == 0 || font == NULL) continue;
                    plat_measure_text(font, bytes + frag.byte_start, flen, &fw);
                    if (!frag.is_space) {
                        const wp_screen_word *sw = wp_screenline_word(&g_sl, &sl_k, frag.run_index, frag.byte_start);
                        i32 ink = sw != NULL ? sw->ink_full : wp_dev_ink_twips(font, bytes + frag.byte_start, flen);
                        g_painted_frags++;
                        wp_dev_text_fit((plat_gc *)&g_pgc, font, NULL, NULL,
                                        sw != NULL ? origin + ft_twips_to_px(sw->screen_x) : x_px,
                                        text_y + ft_twips_to_px(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                        ft_twips_to_px(fw), 0, ink >= 0 ? ft_twips_to_px(ink) : 0,
                                        bytes + frag.byte_start, flen, tr, tg, tb);
                    }
                    x_px += ft_twips_to_px(fw);
                    if (frag.is_space) x_px += ft_twips_to_px(extra);
                }

                if (is_cursor_para && li == cursor_line) {
                    i32 cx = origin + ft_twips_to_px(
                        wp_screenline_x(&g_sl, wp_line_cursor_x_twips(&g_doc, para, line, cur->run, cur->offset, extra)));
                    plat_fill_rect((plat_gc *)&g_pgc, cx, text_y, 2,
                                   ft_twips_to_px(line->text_ascent_twips) + 2, 0, 0, 0);
                }
                if (have_sel && wp_selspan_for_line(sel, si, pi, line, &sel_from, &sel_to)) {
                    i32 hx0 = origin + ft_twips_to_px(wp_screenline_x(&g_sl,
                        wp_line_cursor_x_twips(&g_doc, para, line, sel_from.run, sel_from.offset, extra)));
                    i32 hx1 = origin + ft_twips_to_px(wp_screenline_x(&g_sl,
                        wp_line_cursor_x_twips(&g_doc, para, line, sel_to.run, sel_to.offset, extra)));
                    invert_rect(hx0, text_y, hx1 - hx0, text_h);
                }
            }
        }
    }
    }   /* the stacking passes */
    if (font != NULL) plat_font_close(font);
    wp_screen_fonts_close(&g_sfonts);
    paint_status_line(r, bar_h);
}

/* ---- What has happened, noted down for the main loop -------------------- */
enum { EV_ACTION, EV_KEY, EV_DOWN, EV_UP, EV_MOVE, EV_SCROLL, EV_TICK, EV_CLOSE, EV_MENU };

typedef struct {
    u8 kind;
    u8 action;         /* EV_ACTION; EV_MENU: which title */
    u8 mods;           /* WP_MOD_* */
    i32 x, y;          /* EV_DOWN, EV_MOVE: in what shows of the document */
    wp_key_event key;  /* EV_KEY, with the registry's shortcut byte */
    u8 ascii;
} noted;

#define MAX_NOTED 256u
static noted g_noted[MAX_NOTED];
static u32 g_noted_first = 0, g_noted_count = 0;

static noted *note(int kind)
{
    static noted lost;
    noted *n;

    /* A dialog is up: whatever this was, it was not for the document. */
    if (efl_modal() && kind != EV_SCROLL) return &lost;
    if (g_noted_count > 0) {   /* one of a run of moves is enough */
        n = &g_noted[(g_noted_first + g_noted_count - 1u) % MAX_NOTED];
        if ((kind == EV_MOVE || kind == EV_SCROLL || kind == EV_TICK) && n->kind == (u8)kind) return n;
    }
    if (g_noted_count == MAX_NOTED) return &lost;
    n = &g_noted[(g_noted_first + g_noted_count++) % MAX_NOTED];
    memset(n, 0, sizeof *n);
    n->kind = (u8)kind;
    return n;
}

/* ---- The scroller ----------------------------------------------------------
   Its content is the one image, as tall as the whole document would be
   (and in page view as wide): in pixels in page view, in lines of
   line_step() pixels otherwise. The picture on it is only as big as what
   shows, and is put where the scroller is looking. */
static i32 g_content_w = 0, g_content_h = 0;
static wp_bool g_moving = WP_FALSE;     /* update_bars, not the writer */

static i32 line_step(void) { return statusline_height_px(); }

static void place_picture(void)
{
    int x = 0, y = 0;

    elm_scroller_region_get(g_scroller, &x, &y, NULL, NULL);
    if (g_buf_w > 0) evas_object_image_fill_set(g_img, x, y, g_buf_w, g_buf_h);
}

static void scroll_cb(void *data, Evas_Object *o, void *ev)
{
    WP_UNUSED(data); WP_UNUSED(o); WP_UNUSED(ev);
    place_picture();   /* at once, or it would slide away for a frame */
    if (!g_moving) (void)note(EV_SCROLL);
}

static void update_bars(void)
{
    mrect r = area_rect();
    i32 w = 0, h = 0, x = 0, y = 0;
    int at_x = 0, at_y = 0;

    if (g_ctx.doc_loaded && !g_help_active) {
        if (g_ctx.page_view) {
            const wp_pagecanvas *c = &g_ctx.canvas;
            w = r.right + (c->canvas_w > c->view_w ? c->canvas_w - c->view_w : 0);
            h = r.bottom + (c->canvas_h > c->view_h ? c->canvas_h - c->view_h : 0);
            if (w == r.right) w = 0;
            x = c->scroll_x;
            y = c->scroll_y;
        } else {
            h = r.bottom + (i32)wp_viewport_max_top(&g_ctx.view, &g_doc) * line_step();
            y = (i32)g_ctx.view.top_line * line_step();
        }
    }
    g_moving = WP_TRUE;
    if (w != g_content_w || h != g_content_h) {
        g_content_w = w;
        g_content_h = h;
        evas_object_size_hint_min_set(g_img, (int)w, (int)h);
        evas_smart_objects_calculate(evas_object_evas_get(g_win));
    }
    elm_scroller_region_get(g_scroller, &at_x, &at_y, NULL, NULL);
    /* Within the same line is where it should be: a wheel's step or a
       drag may stop between two. */
    if (at_x != x || (g_ctx.page_view ? at_y != y : at_y / line_step() != y / line_step()))
        elm_scroller_region_show(g_scroller, x, y, r.right, r.bottom);
    g_moving = WP_FALSE;
}

/* The scroller has been moved by the writer. */
static void scrolled(void)
{
    int x = 0, y = 0;

    if (!g_ctx.doc_loaded || g_help_active) return;
    elm_scroller_region_get(g_scroller, &x, &y, NULL, NULL);
    if (g_ctx.page_view) {
        wp_pagecanvas_scroll_to(&g_ctx.canvas, x, y);
        g_ctx.view.manual = WP_TRUE;
    } else {
        i32 top = (y + line_step() / 2) / line_step();
        if ((u32)top != g_ctx.view.top_line) wp_viewport_scroll_to(&g_ctx.view, &g_doc, (u32)top);
    }
}

/* The buffer onto the screen. */
static void show_buffer(void)
{
    evas_object_image_size_set(g_img, g_buf_w, g_buf_h);
    evas_object_image_data_copy_set(g_img, g_buf);
    evas_object_image_data_update_add(g_img, 0, 0, g_buf_w, g_buf_h);
    place_picture();
}

static void redraw(void)
{
    mrect r = area_rect();

    if (r.right <= 0 || r.bottom <= 0) return;
    if (g_buf == NULL || g_buf_w != r.right || g_buf_h != r.bottom) {
        ft_pixel *b = (ft_pixel *)malloc((size_t)r.right * (size_t)r.bottom * sizeof(ft_pixel));
        if (b == NULL) return;
        free(g_buf);
        g_buf = b;
        g_buf_w = r.right;
        g_buf_h = r.bottom;
    }
    g_pgc.px = g_buf;
    g_pgc.w = g_buf_w;
    g_pgc.h = g_buf_h;
    g_pgc.stride = g_buf_w;
    draw_content();
    update_bars();
    show_buffer();
}

static void show_document_name(void)
{
    static char shown[WP_APP_NAME_LEN + 3 + 54];
    char name[54];
    char title[WP_APP_NAME_LEN + 3 + 54];

    wp_action_title_name(&g_ctx, name, sizeof(name));
    strcpy(title, WP_APP_NAME);
    if (name[0] != '\0') { strcat(title, " - "); strcat(title, name); }
    if (strcmp(shown, title) == 0) return;
    strcpy(shown, title);
    elm_win_title_set(g_win, title);
}

/* ---- Files ------------------------------------------------------------- */
static u32 g_image_counter = 0;

static void format_image_cache_path(char *out, u32 counter)
{
    char name[16];

    sprintf(name, "wpimg%03u.tmp", (unsigned)(counter % 1000u));
    in_home(name, out, WP_APP_PATH_MAX);
}

/* The file selector, beginning in the document's own folder, and to save
   with its own name offered. */
static wp_bool shell_pick_path(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    char dir[WP_APP_PATH_MAX];
    const char *slash = strrchr(ctx->doc_path, '/');
    const char *name = slash != NULL ? slash + 1 : ctx->doc_path;
    size_t n = slash != NULL ? (size_t)(slash - ctx->doc_path) : 0;

    memcpy(dir, ctx->doc_path, n);
    dir[n] = '\0';
    return efl_pick_file(save ? "Save As" : "Open", save, dir, name[0] != '\0' ? name : "untitled.rtf", out, cap);
}

static void do_file_open(void)
{
    wp_image_sink sink;
    wp_image_cache_sink(&sink, format_image_cache_path, &g_image_counter);
    (void)wp_action_file_open(&g_ctx, shell_pick_path, &sink);
}

static void do_file_save(wp_bool save_as)
{
    wp_image_source src;
    wp_image_cache_source(&src, &g_doc);
    (void)wp_action_file_save(&g_ctx, save_as, shell_pick_path, &src);
}

/* Insert Image: a drawing, an SVG or a bitmap this machine reads itself
   (actions.h); the picture gateway's conversions are the other ports'
   and come here with the gateway work of T25. */
static void do_insert_image(void)
{
    char path[WP_APP_PATH_MAX];
    wp_image_sink sink;
    wp_picture_target pt;

    if (!g_ctx.doc_loaded || !shell_pick_path(&g_ctx, WP_FALSE, path, (u32)sizeof(path))) return;
    wp_image_cache_sink(&sink, format_image_cache_path, &g_image_counter);
    pt.sink = &sink;
    pt.colors = 16u;
    pt.max_w = 320;
    pt.max_h = 200;
    pt.px_to_twips_x = ft_px_to_twips;
    pt.px_to_twips_y = ft_px_to_twips;
    if (!wp_action_insert_picture_file(&g_ctx, path, &pt))
        wp_action_tell(&g_ctx, "That picture needs the gateway, which this version does not ask yet.");
}

/* ---- Help ---------------------------------------------------------------- */
static wp_bool help_doc_ensure(void)
{
    if (g_help_doc_loaded) return WP_TRUE;
    g_help_doc_loaded = (wp_bool)(wp_help_doc_parse(g_help_source_retrowp, (u32)g_help_source_retrowp_len,
                                                     &g_help_doc) == WP_OK);
    if (!g_help_doc_loaded) wp_action_tell(&g_ctx, "Not enough memory to open Help.");
    return g_help_doc_loaded;
}

static void help_doc_release(void)
{
    if (!g_help_doc_loaded) return;
    wp_help_doc_free(&g_help_doc);
    g_help_doc_loaded = WP_FALSE;
}

static void open_help_node(const char *name, u32 len)
{
    u32 node;

    if (!help_doc_ensure()) return;
    node = wp_help_doc_find_node(&g_help_doc, (const u8 *)name, len);
    wp_help_view_init(&g_help_view, &g_help_doc, node != WP_HELP_NODE_NONE ? node : 0);
    g_help_active = WP_TRUE;
}

/* ---- Actions ------------------------------------------------------------- */
static void tools_show(wp_app_ctx *ctx, const char *title, const char *msg)
{
    WP_UNUSED(title);
    wp_action_tell(ctx, msg);
}

static void invoke_backend_action(wp_action_id id)
{
    u32 node_len = 0;
    const char *node = wp_action_help_node(id, &node_len);

    if (node != NULL) { open_help_node(node, node_len); return; }
    switch (id) {
    case WP_ACT_FILE_OPEN:         do_file_open(); break;
    case WP_ACT_FILE_SAVE:         do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_SAVE_AS:      do_file_save(WP_TRUE); break;
    case WP_ACT_FILE_SAVE_TO_PI:   g_ctx.to_pi = WP_TRUE; do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_OPEN_FROM_PI: g_ctx.from_pi = WP_TRUE; do_file_open(); break;
    case WP_ACT_TOOLS_INSERTIMAGE: do_insert_image(); break;
    case WP_ACT_TOOLS_SPELLCHECK: {
        char dict[WP_APP_PATH_MAX];
        if (!wp_settings_data_file(&g_ctx, "wpspell.dic", dict, (u32)sizeof(dict)))
            in_home("wpspell.dic", dict, sizeof(dict));
        (void)wp_tools_spell_check(&g_ctx, dict, tools_show);
        break;
    }
    case WP_ACT_TOOLS_THESAURUS:    (void)ensure_offload(); (void)wp_tools_thesaurus(&g_ctx, tools_show); break;
    case WP_ACT_TOOLS_GRAMMARCHECK: (void)ensure_offload(); (void)wp_tools_grammar_check(&g_ctx, tools_show); break;
    case WP_ACT_TOOLS_CHAT:         (void)ensure_offload(); (void)wp_tools_chat(&g_ctx, tools_show); break;
    case WP_ACT_TOOLS_DICTATE:
        if (!ensure_offload()) wp_action_tell(&g_ctx, "No offload device available.");
        else (void)wp_action_dictate(&g_ctx);
        break;
    default:
        break;
    }
}

static void invoke_action(const wp_action *act)
{
    if (act == NULL) return;
    if (g_help_active && act->id != WP_ACT_FILE_QUIT) return;
    g_ctx.view.manual = WP_FALSE;
    if (act->handler != NULL) act->handler(&g_ctx);
    else invoke_backend_action(act->id);
    show_document_name();
}

/* ---- The menu bar -------------------------------------------------------- */
static wp_menubar g_menubar;
static const u8 k_groups[] = {
    WP_MENU_FILE, WP_MENU_EDIT, WP_MENU_VIEW, WP_MENU_FORMAT, WP_MENU_STYLE, WP_MENU_TOOLS, WP_MENU_HELP
};
static const char *const k_titles[] = { "File", "Edit", "View", "Format", "Style", "Tools", "Help" };

/* The key beside an item: what does it here under the scheme in use;
   the menu does not guess the others' (the terminal shell's rule). */
static const char *menu_hint(wp_action_id id)
{
    const wp_action *a;
    wp_keymap_id k = (wp_keymap_id)g_ctx.keymap_id;

    switch (id) {
    case WP_ACT_FILE_QUIT:
        switch (k) {
        case WP_KEYMAP_WORDSTAR:    return "Ctrl+K Q";
        case WP_KEYMAP_EMACS:       return "Ctrl+X Ctrl+C";
        case WP_KEYMAP_WORDPERFECT: return "F7";
        case WP_KEYMAP_FINALWRITER: return "";
        default:                    return "Ctrl+Q";
        }
    case WP_ACT_FORMAT_OUTLINE:
        return k == WP_KEYMAP_ATARIWORKS ? "Ctrl+E" : "";
    case WP_ACT_FILE_PRINT:
        if (k == WP_KEYMAP_FINALWRITER) return "";
        return (k == WP_KEYMAP_MSWORD || k == WP_KEYMAP_ATARIWORKS) ? "Ctrl+P" : "Shift+F7";
    case WP_ACT_HELP_CONTENTS:
        switch (wp_keymap_help_fkey(k)) {
        case 1: return "F1";
        case 3: return "F3";
        default: return "";
        }
    default: break;
    }
    a = wp_action_find(id);
    if (a == NULL || a->key_hint_utf8 == NULL) return "";
    if (k == WP_KEYMAP_VI) return a->key_hint_utf8;
    if (k == WP_KEYMAP_MSWORD) {
        switch (id) {
        case WP_ACT_FILE_OPEN: case WP_ACT_FILE_SAVE:
        case WP_ACT_EDIT_CUT: case WP_ACT_EDIT_COPY: case WP_ACT_EDIT_PASTE:
        case WP_ACT_FORMAT_BOLD: case WP_ACT_FORMAT_ITALIC: case WP_ACT_FORMAT_UNDERLINE:
            return a->key_hint_utf8;
        case WP_ACT_EDIT_UNDO:
            return "Ctrl+Z";
        default: break;
        }
    }
    return "";
}

/* Elementary's menu bar opens its menus by mouse alone and has no way to
   ask which is down. So the bar holds the titles, and each opens a menu
   of its own (elm_menu) under it, which the keyboard can walk too. */
static Elm_Object_Item *g_titles[WP_MENUBAR_MAX_TITLES];   /* on the bar */
static Evas_Object *g_drop[WP_MENUBAR_MAX_TITLES];         /* the menus */
static Elm_Object_Item *g_items[WP_ACT_COUNT];             /* as g_menubar.items */
static int g_down = -1;                                    /* the menu that is down */
static int g_shut = -1;                                    /* the one just shut by a click on its title */
static int g_lit = -1;                                     /* its lit item, in g_items */

static void light(int item)
{
    if (g_lit >= 0) elm_menu_item_selected_set(g_items[g_lit], EINA_FALSE);
    g_lit = item;
    if (g_lit >= 0) elm_menu_item_selected_set(g_items[g_lit], EINA_TRUE);
}

static void menu_up(void)
{
    int t = g_down;

    if (t < 0) return;
    light(-1);
    g_down = -1;
    elm_menu_close(g_drop[t]);
}

static void title_place(u32 t, int *x, int *y, int *w, int *h)
{
    Evas_Object *o = elm_object_item_track(g_titles[t]);

    *x = *y = *w = *h = 0;
    if (o == NULL) return;
    evas_object_geometry_get(o, x, y, w, h);
    elm_object_item_untrack(g_titles[t]);
}

static void menu_down(int t)
{
    int x, y, w, h;

    if (t == g_down) return;
    g_shut = -1;
    menu_up();
    title_place((u32)t, &x, &y, &w, &h);
    elm_menu_move(g_drop[t], x, y + h);
    evas_object_show(g_drop[t]);
    g_down = t;
}

static void title_cb(void *data, Evas_Object *o, void *ev)
{
    int was = g_shut;

    WP_UNUSED(o); WP_UNUSED(ev);
    g_shut = -1;
    if (was != (int)(long)data) note(EV_MENU)->action = (u8)(long)data;
}

static void menu_cb(void *data, Evas_Object *o, void *ev)
{
    WP_UNUSED(o); WP_UNUSED(ev);
    light(-1);
    g_down = -1;
    note(EV_ACTION)->action = (u8)(long)data;
}

/* A click outside the menu. On another title it is meant for that one;
   on its own, which will say it was clicked too, for shutting it. */
static void dismissed_cb(void *data, Evas_Object *o, void *ev)
{
    int px, py, x, y, w, h, was = g_down;
    u32 t;

    WP_UNUSED(data); WP_UNUSED(o); WP_UNUSED(ev);
    if (was < 0) return;
    light(-1);
    g_down = -1;
    evas_pointer_canvas_xy_get(evas_object_evas_get(g_win), &px, &py);
    for (t = 0; t < g_menubar.title_count; t++) {
        title_place(t, &x, &y, &w, &h);
        if (px < x || px >= x + w || py < y || py >= y + h) continue;
        if ((int)t == was) g_shut = was;
        else note(EV_MENU)->action = (u8)t;
    }
}

/* A key while a menu is down: the arrows, Return, Escape, or the letter
   the item has on every other port. */
static void menu_key(const char *key)
{
    const wp_menubar_title *mt = &g_menubar.titles[g_down];
    int first = mt->first, n = mt->count, titles = g_menubar.title_count, i;

    if (strcmp(key, "Escape") == 0) menu_up();
    else if (strcmp(key, "Left") == 0) menu_down((g_down + titles - 1) % titles);
    else if (strcmp(key, "Right") == 0) menu_down((g_down + 1) % titles);
    else if (strcmp(key, "Down") == 0) light(g_lit < 0 ? first : first + (g_lit - first + 1) % n);
    else if (strcmp(key, "Up") == 0) light(g_lit < 0 ? first + n - 1 : first + (g_lit - first + n - 1) % n);
    else if (strcmp(key, "Return") == 0 || strcmp(key, "KP_Enter") == 0) {
        i = g_lit;
        menu_up();
        if (i >= 0) note(EV_ACTION)->action = g_menubar.items[i].action;
    } else if (key[1] == '\0') {
        for (i = first; i < first + n; i++) {
            const wp_menubar_item *it = &g_menubar.items[i];
            if (it->letter != WP_MENUBAR_NO_LETTER && (it->label[it->letter] | 32) == (key[0] | 32)) {
                menu_up();
                note(EV_ACTION)->action = it->action;
                return;
            }
        }
    }
}

/* An item's text: its label, and the key for it under the scheme in use.
   Elementary's menus have no column for one. */
static void item_text(const wp_menubar_item *it, char *out, size_t cap)
{
    const char *hint = menu_hint((wp_action_id)it->action);
    char plain[120];
    char *m;

    sprintf(plain, "%.70s%s%.30s%s", it->label, hint[0] != '\0' ? "  (" : "", hint, hint[0] != '\0' ? ")" : "");
    m = efl_markup((const u8 *)plain, (u32)strlen(plain));
    out[0] = '\0';
    if (m != NULL && strlen(m) < cap) strcpy(out, m);
    free(m);
}

/* The keys shown follow the scheme when Settings change it. */
static void menu_labels(void)
{
    static int shown = -1;
    u32 i;
    char text[256];

    if (shown == (int)g_ctx.keymap_id) return;
    shown = (int)g_ctx.keymap_id;
    for (i = 0; i < g_menubar.item_count; i++) {
        item_text(&g_menubar.items[i], text, sizeof text);
        elm_object_item_text_set(g_items[i], text);
    }
}

static void build_menus(void)
{
    u32 t, i;

    wp_menubar_build(&g_menubar, k_groups, k_titles, (u32)sizeof(k_groups), NULL);
    g_menu = elm_win_main_menu_get(g_win);
    for (t = 0; t < g_menubar.title_count; t++) {
        const wp_menubar_title *mt = &g_menubar.titles[t];

        g_titles[t] = elm_menu_item_add(g_menu, NULL, NULL, mt->label, title_cb, (void *)(long)t);
        g_drop[t] = elm_menu_add(g_win);
        evas_object_smart_callback_add(g_drop[t], "dismissed", dismissed_cb, NULL);
        for (i = mt->first; i < (u32)mt->first + mt->count; i++) {
            const wp_menubar_item *it = &g_menubar.items[i];

            if (it->rule_before) (void)elm_menu_item_separator_add(g_drop[t], NULL);
            g_items[i] = elm_menu_item_add(g_drop[t], NULL, NULL, it->label, menu_cb, (void *)(long)it->action);
        }
    }
    menu_labels();
}

/* ---- Keys ---------------------------------------------------------------- */
static const struct { const char *name; u16 key; } k_keys[] = {
    { "Return", WP_KEY_ENTER },     { "KP_Enter", WP_KEY_ENTER },
    { "Tab", WP_KEY_TAB },          { "ISO_Left_Tab", WP_KEY_TAB },
    { "BackSpace", WP_KEY_BACKSPACE },
    { "Delete", WP_KEY_DELETE },    { "KP_Delete", WP_KEY_DELETE },
    { "Escape", WP_KEY_ESCAPE },
    { "Up", WP_KEY_UP },            { "KP_Up", WP_KEY_UP },
    { "Down", WP_KEY_DOWN },        { "KP_Down", WP_KEY_DOWN },
    { "Left", WP_KEY_LEFT },        { "KP_Left", WP_KEY_LEFT },
    { "Right", WP_KEY_RIGHT },      { "KP_Right", WP_KEY_RIGHT },
    { "Home", WP_KEY_HOME },        { "KP_Home", WP_KEY_HOME },
    { "End", WP_KEY_END },          { "KP_End", WP_KEY_END },
    { "Prior", WP_KEY_PAGE_UP },    { "KP_Prior", WP_KEY_PAGE_UP },
    { "Next", WP_KEY_PAGE_DOWN },   { "KP_Next", WP_KEY_PAGE_DOWN },
    { "Help", WP_KEY_HELP },        { "Undo", WP_KEY_UNDO }
};

static u8 mods_of(unsigned int m)
{
    return (u8)(((m & ECORE_EVENT_MODIFIER_SHIFT) ? WP_MOD_SHIFT : 0) |
                ((m & ECORE_EVENT_MODIFIER_CTRL) ? WP_MOD_CTRL : 0) |
                ((m & ECORE_EVENT_MODIFIER_ALT) ? WP_MOD_ALT : 0));
}

static void note_key(u32 cp, u16 special, u8 mods, u8 ascii)
{
    noted *n = note(EV_KEY);
    n->key.codepoint = cp;
    n->key.special = special;
    n->key.mods = mods;
    n->key._pad = 0;
    n->ascii = ascii;
}

/* The script keyboard's chords (keymap.h): Alt+Right Shift for the chosen
   script, Alt+Left Shift for Latin, as on every other machine. They are
   modifiers alone, so what is held is kept here from their own presses
   and releases; any other key brings it back in step. */
static void kbd_chord(const Ecore_Event_Key *e, wp_bool down)
{
    static u8 last = 0, held = 0;
    u8 bit = 0;
    int to;

    if (strcmp(e->keyname, "Shift_L") == 0) bit = (u8)WP_CHORD_LSHIFT;
    else if (strcmp(e->keyname, "Shift_R") == 0) bit = (u8)WP_CHORD_RSHIFT;
    else if (strncmp(e->keyname, "Alt_", 4) == 0 || strncmp(e->keyname, "Meta_", 5) == 0) bit = (u8)WP_CHORD_ALT;
    if (bit == 0) {
        u8 m = mods_of(e->modifiers);
        held = (u8)(((m & WP_MOD_ALT) ? WP_CHORD_ALT : 0) |
                    ((m & WP_MOD_SHIFT) ? (held & (WP_CHORD_LSHIFT | WP_CHORD_RSHIFT)) : 0));
        last = held;
        return;
    }
    held = down ? (u8)(held | bit) : (u8)(held & ~bit);
    to = wp_keymap_kbd_chord(&last, held);
    if (!g_help_active && g_ctx.doc_loaded &&
        ((to == WP_CHORD_TO_SCRIPT && !g_ctx.kbd.on) || (to == WP_CHORD_TO_LATIN && g_ctx.kbd.on)))
        note(EV_ACTION)->action = (u8)WP_ACT_TOOLS_KBD_SWITCH;
}

/* Keys are taken from the event loop rather than from a widget, so none
   has to have the focus: the document always does. */
static Eina_Bool key_cb(void *data, int type, void *event)
{
    const Ecore_Event_Key *e = (const Ecore_Event_Key *)event;
    const char *text;
    u8 mods = mods_of(e->modifiers);
    u32 i;

    WP_UNUSED(data);
    if (efl_modal() || (e->window != elm_win_window_id_get(g_win) && e->event_window != elm_win_window_id_get(g_win)))
        return ECORE_CALLBACK_PASS_ON;
    kbd_chord(e, (wp_bool)(type == ECORE_EVENT_KEY_DOWN));
    if (type != ECORE_EVENT_KEY_DOWN) return ECORE_CALLBACK_PASS_ON;
    if (g_down >= 0) { menu_key(e->key); return ECORE_CALLBACK_PASS_ON; }
    for (i = 0; i < sizeof k_keys / sizeof k_keys[0]; i++)
        if (strcmp(e->key, k_keys[i].name) == 0) { note_key(0, k_keys[i].key, mods, 0); return ECORE_CALLBACK_PASS_ON; }
    if (e->key[0] == 'F' && e->key[1] >= '1' && e->key[1] <= '9' && (e->key[2] == '\0' || strcmp(e->key, "F10") == 0)) {
        note_key(0, (u16)(WP_KEY_F1 + atoi(e->key + 1) - 1), mods, 0);
        return ECORE_CALLBACK_PASS_ON;
    }
    if ((mods & WP_MOD_CTRL) != 0) {
        char c = e->key[0];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c >= 'a' && c <= 'z' && e->key[1] == '\0') {
            note_key((u32)c, (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL, (u8)(c - 'a' + 1));
            return ECORE_CALLBACK_PASS_ON;
        }
    }
    if (mods == (u8)WP_MOD_ALT && e->key[1] == '\0') {   /* a menu's letter */
        for (i = 0; i < g_menubar.title_count; i++) {
            const wp_menubar_title *mt = &g_menubar.titles[i];
            if (mt->letter != WP_MENUBAR_NO_LETTER && (mt->label[mt->letter] | 32) == (e->key[0] | 32)) {
                note(EV_MENU)->action = (u8)i;
                return ECORE_CALLBACK_PASS_ON;
            }
        }
    }
    text = e->compose != NULL ? e->compose : e->string;
    if (text != NULL) {
        u32 len = (u32)strlen(text), pos = 0;
        while (pos < len) {
            u32 cp, n = utf8_decode((const u8 *)text + pos, len - pos, &cp);
            if (n == 0) {   /* X11 without an input method: Latin-1 for an accented letter */
                n = 1;
                cp = ((const u8 *)text)[pos];
                if (cp < 0xA0) break;
            }
            pos += n;
            if (cp < 0x20 || cp == 0x7F) {
                if (cp != 0 && cp < 0x1B) note_key(cp + ('a' - 1), (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL, (u8)cp);
                continue;
            }
            note_key(cp, (u16)WP_KEY_NONE, (u8)(mods & WP_MOD_ALT), cp < 0x80 ? (u8)cp : 0);
        }
    }
    return ECORE_CALLBACK_PASS_ON;
}

static void dispatch_key(wp_key_event ev)
{
    wp_keymap_outcome outcome;
    wp_pos before;

    if (g_help_active) {
        if (wp_help_view_feed_key(&g_help_view, ev)) {
            g_help_active = WP_FALSE;
            help_doc_release();
        }
        return;
    }
    /* Help: the Help key; F1 where the scheme leaves it free; F3 where
       it does not -- WordPerfect's own Help key (the terminal shell's
       rule, platform/text). */
    if (ev.special == (u16)WP_KEY_HELP ||
        (ev.special == (u16)WP_KEY_F1 && !wp_keymap_claims_f1((wp_keymap_id)g_ctx.keymap_id)) ||
        (ev.special == (u16)WP_KEY_F3 && ev.mods == 0 && wp_keymap_help_fkey((wp_keymap_id)g_ctx.keymap_id) == 3)) {
        open_help_node("Main", 4);
        return;
    }
    if (!g_ctx.doc_loaded) return;
    before = *wp_keymap_cursor(&g_ctx);
    outcome = wp_keymap_feed_key(&g_ctx, ev, ev.special != (u16)WP_KEY_NONE ? (u8)0 : g_last_ascii);
    wp_action_after_key(&g_ctx, before, outcome.inserted_char);
    switch ((wp_keymap_result_kind)outcome.kind) {
    case WP_KEYMAP_RESULT_QUIT:
        wp_action_request_quit(&g_ctx);
        break;
    case WP_KEYMAP_RESULT_SAVE_QUIT:
        do_file_save(WP_FALSE);
        wp_action_request_quit_after_save(&g_ctx);
        break;
    case WP_KEYMAP_RESULT_ACTION:
        wp_keymap_set_pending_path(outcome.path, (u32)outcome.path_len);
        invoke_action(wp_action_find((wp_action_id)outcome.action_id));
        break;
    default:
        break;
    }
}

/* ---- The CI marker (T169's contract, as the other shells') ------------- */
static char g_ci_trigger[WP_APP_PATH_MAX], g_ci_alive[WP_APP_PATH_MAX];

static wp_bool ci_mode(void)
{
    plat_file *f;

    in_home("retrowp.ci", g_ci_trigger, sizeof(g_ci_trigger));
    in_home("retrowp.alv", g_ci_alive, sizeof(g_ci_alive));
    if (plat_file_open(g_ci_trigger, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    plat_file_close(f);
    return WP_TRUE;
}

static void ci_write_alive(void)
{
    char buf[40];
    plat_file *f;

    if (plat_file_open(g_ci_alive, PLAT_FILE_WRITE, &f) != WP_OK) return;
    sprintf(buf, "%lu %lu\n", (unsigned long)g_ci_events, (unsigned long)g_painted_frags);
    plat_file_write(f, (const u8 *)buf, (u32)strlen(buf));
    {
        char sum[96];
        u32 n = wp_ci_doc_summary(&g_doc, sum, (u32)sizeof(sum));
        plat_file_write(f, (const u8 *)sum, n);
    }
    plat_file_close(f);
}

static void after_event(void)
{
    if (wp_pageview_short_news()) wp_action_tell(&g_ctx, WP_PAGEVIEW_SHORT_MSG);
    if (g_ctx.quit_requested) g_quit = WP_TRUE;
    show_document_name();
    menu_labels();
    if (!g_quit) redraw();
    if (g_ci_active && !g_quit) {
        g_ci_events++;
        ci_write_alive();
    }
}

/* ---- The mouse ------------------------------------------------------------ */
static wp_bool g_dragging = WP_FALSE;      /* a selection, button 1 held */
static wp_bool g_ruler_dragging = WP_FALSE;
static wp_rulerbar g_drag_rb;
static wp_rulerbar_drag g_drag;
static wp_bool g_pic_dragging = WP_FALSE;
static wp_picdrag g_picdrag;

/* A picture dragged (picdrag.h): its outline follows the mouse. */
static void picture_drag_to(i32 x, i32 y)
{
    mrect cr = area_rect();
    pv_origin o;

    o.left = cr.left - g_ctx.canvas.scroll_x;
    o.top = doc_top(cr) - g_ctx.canvas.scroll_y;
    wp_picdrag_move(&g_ctx, &g_picdrag, x - o.left, y - o.top, pv_invert, &o);
    if (g_buf != NULL) show_buffer();
}

static void picture_let_go(void)
{
    mrect cr = area_rect();
    pv_origin o;

    g_pic_dragging = WP_FALSE;
    o.left = cr.left - g_ctx.canvas.scroll_x;
    o.top = doc_top(cr) - g_ctx.canvas.scroll_y;
    (void)wp_picdrag_end(&g_ctx, &g_picdrag, pv_invert, &o);
}

static void click_at(i32 x, i32 y, wp_bool extend)
{
    mrect cr = area_rect();
    wp_pos pos;

    if (!g_ctx.doc_loaded || g_help_active || (g_content_width_twips <= 0 && !g_ctx.page_view)) return;
    if (y >= cr.bottom - statusline_height_px()) return;
    if (!extend) {
        wp_rulerbar rb;
        if (shell_rulerbar(cr, &rb) && y < rb.y + wp_rulerbar_height(&rb)) {
            wp_rulerbar_hit hit;
            if (wp_rulerbar_hit_test(&rb, x, y, &hit)) {
                if (hit.kind == (u8)WP_RULERBAR_BUTTON) {
                    invoke_action(wp_action_find(hit.action));
                } else if (hit.kind == (u8)WP_RULERBAR_RULER &&
                           wp_rulerbar_drag_begin(&rb, &g_ctx, x, y, &g_drag)) {
                    g_drag_rb = rb;
                    g_ruler_dragging = WP_TRUE;
                }
            }
            return;
        }
    }
    if (g_ctx.page_view) {
        if (!extend && wp_picdrag_begin(&g_ctx, x - cr.left + g_ctx.canvas.scroll_x,
                                        y - doc_top(cr) + g_ctx.canvas.scroll_y, &g_picdrag)) {
            g_pic_dragging = WP_TRUE;
            return;
        }
        if (wp_pagecanvas_hit(&g_ctx.canvas, &g_doc, x - cr.left + g_ctx.canvas.scroll_x,
                              y - doc_top(cr) + g_ctx.canvas.scroll_y, &pos))
            wp_keymap_click(&g_ctx, pos, extend);
        g_dragging = WP_TRUE;
        return;
    }
    if (!wp_viewport_hit_test(&g_ctx.view, &g_doc, g_content_width_twips, x - WP_DOC_LEFT_MARGIN_PX,
                              y - doc_top(cr), ft_px_to_twips, ft_twips_to_px, &pos)) return;
    wp_keymap_click(&g_ctx, pos, extend);
    g_dragging = WP_TRUE;
}

/* Button 1 held and moved: the selection follows, or the ruler's marker. */
static void drag_to(i32 x, i32 y)
{
    if (g_ruler_dragging) {
        plat_font *f;
        plat_font_metrics fm;
        if (wp_rulerbar_drag_move(&g_drag_rb, &g_drag, x, y) && g_buf != NULL &&
            plat_font_open((const u8 *)"", 0, WP_EFL_STATUS_TWIPS, 0, &f) == WP_OK) {
            plat_font_metrics_get(f, &fm);
            wp_rulerbar_paint_scale((plat_gc *)&g_pgc, f, ft_twips_to_px(fm.ascent), &g_drag_rb, &g_ctx, &g_drag);
            plat_font_close(f);
            show_buffer();
        }
        return;
    }
    if (g_pic_dragging) { picture_drag_to(x, y); return; }
    if (!g_dragging) return;
    click_at(x, y, WP_TRUE);
    redraw();
}

static void let_go(void)
{
    g_dragging = WP_FALSE;
    if (g_pic_dragging) {
        picture_let_go();
        after_event();
        return;
    }
    if (!g_ruler_dragging) return;
    g_ruler_dragging = WP_FALSE;
    (void)wp_rulerbar_drag_end(&g_ctx, &g_drag);
    after_event();
}

/* From the window's coordinates to what shows of the document's. */
static void note_at(int kind, int x, int y, wp_bool shift)
{
    int ox = 0, oy = 0, rx = 0, ry = 0;
    noted *n = note(kind);

    evas_object_geometry_get(g_img, &ox, &oy, NULL, NULL);
    elm_scroller_region_get(g_scroller, &rx, &ry, NULL, NULL);
    n->x = (i32)(x - ox - rx);
    n->y = (i32)(y - oy - ry);
    n->mods = shift ? (u8)WP_MOD_SHIFT : 0;
}

static void down_cb(void *data, Evas *e, Evas_Object *o, void *event)
{
    const Evas_Event_Mouse_Down *ev = (const Evas_Event_Mouse_Down *)event;
    WP_UNUSED(data); WP_UNUSED(e); WP_UNUSED(o);
    if (ev->button == 1)
        note_at(EV_DOWN, ev->canvas.x, ev->canvas.y, (wp_bool)evas_key_modifier_is_set(ev->modifiers, "Shift"));
}

static void move_cb(void *data, Evas *e, Evas_Object *o, void *event)
{
    const Evas_Event_Mouse_Move *ev = (const Evas_Event_Mouse_Move *)event;
    WP_UNUSED(data); WP_UNUSED(e); WP_UNUSED(o);
    if (ev->buttons & 1) note_at(EV_MOVE, ev->cur.canvas.x, ev->cur.canvas.y, WP_FALSE);
}

static void up_cb(void *data, Evas *e, Evas_Object *o, void *event)
{
    const Evas_Event_Mouse_Up *ev = (const Evas_Event_Mouse_Up *)event;
    WP_UNUSED(data); WP_UNUSED(e); WP_UNUSED(o);
    if (ev->button == 1) (void)note(EV_UP);
}

/* The window's close button: File > Quit's question. */
static void close_cb(void *data, Evas_Object *o, void *ev)
{
    WP_UNUSED(data); WP_UNUSED(o); WP_UNUSED(ev);
    (void)note(EV_CLOSE);
}

static Eina_Bool tick_cb(void *data)
{
    WP_UNUSED(data);
    (void)note(EV_TICK);
    return ECORE_CALLBACK_RENEW;
}

/* Autosave looks every half second, as the other shells' idle loops do. */
static void tick(void)
{
    wp_image_source src;
    wp_bool told = g_ctx.autosave.told;

    wp_image_cache_source(&src, &g_doc);
    (void)wp_autosave_poll(&g_ctx, &src);
    if (g_ctx.autosave.told && !told) redraw();
    show_document_name();
}

static void act_on(const noted *n)
{
    switch (n->kind) {
    case EV_ACTION: invoke_action(wp_action_find((wp_action_id)n->action)); after_event(); break;
    case EV_KEY:    g_last_ascii = n->ascii; dispatch_key(n->key); after_event(); break;
    case EV_DOWN:   click_at(n->x, n->y, (wp_bool)((n->mods & WP_MOD_SHIFT) != 0)); after_event(); break;
    case EV_MOVE:   drag_to(n->x, n->y); break;
    case EV_UP:     let_go(); break;
    case EV_SCROLL: scrolled(); redraw(); break;
    case EV_TICK:   tick(); break;
    case EV_MENU:   menu_down(n->action); break;
    case EV_CLOSE:  wp_action_request_quit(&g_ctx); after_event(); break;
    default: break;
    }
}

/* What is looked at after every turn of the loop: things EFL (1.29) does
   not report, or leaves wrong. */
static void look_round(void)
{
    static int told_h = 0;
    mrect r;
    int win_h = 0, y = 0, h = 0;

    /* Shrunk, the window lays its contents out as if it had no menu bar,
       the bottom of them past its own edge, until something else changes:
       so have it do them again, once for each height. */
    evas_object_geometry_get(g_win, NULL, NULL, NULL, &win_h);
    evas_object_geometry_get(g_scroller, NULL, &y, NULL, &h);
    if (y + h > win_h && told_h != win_h) {
        /* The title belongs to the frame that holds the menu bar and the
           contents: changing it is what gets that laid out. */
        char *title = strdup(elm_win_title_get(g_win));
        told_h = win_h;
        elm_win_title_set(g_win, "");
        if (title != NULL) elm_win_title_set(g_win, title);
        free(title);
    } else if (y + h <= win_h) {
        told_h = 0;
    }
    /* Resized, or a scroll bar has come or gone. */
    r = area_rect();
    if (r.right != g_buf_w || r.bottom != g_buf_h) redraw();
    /* The scroller settles after a resize without saying so. */
    place_picture();
}

/* ---- Start-up ------------------------------------------------------------ */
int app_shell_main(int argc, char **argv)
{
    wp_config cfg;
    Evas_Object *box;
    double scale;
    int i;

    elm_init(argc, argv);
    app_shell_set_home(argc > 0 ? argv[0] : NULL);
    for (i = 1; i < argc; i++)
        if (argv[i][0] != '-') { g_start_file = argv[i]; break; }
    elm_config_scroll_thumbscroll_enabled_set(EINA_FALSE);
    scale = elm_config_scale_get();

    in_home("retrowp.cfg", g_config_path, sizeof(g_config_path));
    in_home("retrowp.rec", g_recovery_path, sizeof(g_recovery_path));
    wp_config_load(g_config_path, &cfg);
    if (!cfg.keymap_set) cfg.keymap_id = (u8)WP_KEYMAP_MSWORD;
    ft_set_dpi((i32)(96.0 * scale + 0.5));
    g_ui_scale = cfg.ui_scale >= 1 && cfg.ui_scale <= 3 ? (i32)cfg.ui_scale : (scale >= 2.5 ? 3 : scale >= 1.5 ? 2 : 1);
    if ((double)g_ui_scale > scale) g_status_twips = (i32)(200.0 * (double)g_ui_scale / scale);

    wp_app_ctx_init(&g_ctx, (wp_keymap_id)cfg.keymap_id, &g_doc, &g_journal);
    g_ctx.keep_open = WP_TRUE;   /* New and Open keep the document they find (docs.h) */
    {   /* a parked document's recovery copy, and a translation's save, keep their pictures */
        static wp_image_source img_src;
        wp_image_cache_source(&img_src, &g_doc);
        g_ctx.image_source = &img_src;
    }
    g_ctx.ensure_offload = ensure_offload;
    home_file("clipart/", g_clipart_path, sizeof(g_clipart_path));
    g_ctx.clipart_dir = g_clipart_path;
    g_ctx.pick_path = shell_pick_path;
    g_ctx.printer_path = WP_EFL_PRINTER;
    g_ctx.printer_codepage = 1252;
    g_ctx.printer_ready = shell_printer_ready;
    g_ctx.printer_driver = cfg.printer_driver;
    g_ctx.printer_sides = cfg.printer_sides;
    g_ctx.printer_choosable = WP_TRUE;
    g_ctx.view.line_px = ft_twips_to_px;
    g_ctx.canvas.x_px = ft_twips_to_px;
    g_ctx.canvas.y_px = ft_twips_to_px;
    g_ctx.canvas.x_tw = ft_px_to_twips;
    g_ctx.canvas.y_tw = ft_px_to_twips;
    g_ctx.page_view_able = WP_TRUE;
    g_ctx.config_path = g_config_path;
    g_ctx.recovery_default = g_recovery_path;
    g_ctx.offload_default = WP_EFL_OFFLOAD_ENDPOINT;
    g_ctx.machine_default = "LINUX";
    g_ctx.clipart_default = g_clipart_path;
    home_file("WPCJK.FNT", g_cjk_font_path, sizeof(g_cjk_font_path));
    home_file("WPSKK.DIC", g_kana_dict_path, sizeof(g_kana_dict_path));
    g_ctx.cjk_font_default = g_cjk_font_path;
    g_ctx.kana_dict_default = g_kana_dict_path;
    g_ctx.path_sep = '/';
    g_ctx.settings = cfg.settings;
    wp_settings_apply(&g_ctx);
    wp_config_view_apply(&cfg, &g_ctx);
    wp_pageview_metrics(cfg.paper_metrics != 0 ? WP_METRICS_PAPER : WP_METRICS_SCREEN);
    load_sample_document();

    g_win = elm_win_util_standard_add("retrowp", WP_APP_NAME);
    if (g_win == NULL) {
        fprintf(stderr, WP_APP_NAME ": no display to open a window on.\n");
        elm_shutdown();
        return 1;
    }
    evas_object_smart_callback_add(g_win, "delete,request", close_cb, NULL);
    efl_init(g_win, look_round);
    build_menus();
    box = elm_box_add(g_win);
    evas_object_size_hint_weight_set(box, EVAS_HINT_EXPAND, EVAS_HINT_EXPAND);
    elm_win_resize_object_add(g_win, box);
    evas_object_show(box);
    g_scroller = elm_scroller_add(box);
    elm_scroller_bounce_set(g_scroller, EINA_FALSE, EINA_FALSE);
    elm_scroller_policy_set(g_scroller, ELM_SCROLLER_POLICY_AUTO, ELM_SCROLLER_POLICY_ON);
    elm_scroller_step_size_set(g_scroller, line_step(), line_step());
    elm_object_focus_allow_set(g_scroller, EINA_FALSE);
    evas_object_size_hint_weight_set(g_scroller, EVAS_HINT_EXPAND, EVAS_HINT_EXPAND);
    evas_object_size_hint_align_set(g_scroller, EVAS_HINT_FILL, EVAS_HINT_FILL);
    elm_box_pack_end(box, g_scroller);
    evas_object_show(g_scroller);
    g_img = evas_object_image_add(evas_object_evas_get(g_win));
    evas_object_image_colorspace_set(g_img, EVAS_COLORSPACE_ARGB8888);
    evas_object_image_alpha_set(g_img, EINA_FALSE);
    evas_object_size_hint_weight_set(g_img, EVAS_HINT_EXPAND, EVAS_HINT_EXPAND);
    evas_object_size_hint_align_set(g_img, EVAS_HINT_FILL, EVAS_HINT_FILL);
    elm_object_content_set(g_scroller, g_img);
    evas_object_show(g_img);
    evas_object_smart_callback_add(g_scroller, "scroll", scroll_cb, NULL);
    evas_object_event_callback_add(g_img, EVAS_CALLBACK_MOUSE_DOWN, down_cb, NULL);
    evas_object_event_callback_add(g_img, EVAS_CALLBACK_MOUSE_MOVE, move_cb, NULL);
    evas_object_event_callback_add(g_img, EVAS_CALLBACK_MOUSE_UP, up_cb, NULL);
    ecore_event_handler_add(ECORE_EVENT_KEY_DOWN, key_cb, NULL);
    ecore_event_handler_add(ECORE_EVENT_KEY_UP, key_cb, NULL);
    evas_object_resize(g_win, ELM_SCALE_SIZE(740), ELM_SCALE_SIZE(600));
    show_document_name();
    evas_object_show(g_win);

    /* The last run ended with work unsaved (recovery.h): offered before
       anything else is opened, and over a file named on the command line. */
    {
        wp_image_sink sink;
        char saved[WP_APP_PATH_MAX];
        wp_recovery_answer ans;

        wp_image_cache_sink(&sink, format_image_cache_path, &g_image_counter);
        ans = wp_recovery_offer(&g_ctx, &sink, saved, (u32)sizeof(saved));
        if (ans == WP_RECOVERY_RECOVERED) {
            g_start_file = NULL;
        } else if (ans == WP_RECOVERY_USE_SAVED && saved[0] != '\0' &&
                   (g_start_file == NULL || g_start_file[0] == '\0')) {
            (void)wp_action_load_file(&g_ctx, saved, &sink);
        }
        if (g_start_file != NULL && g_start_file[0] != '\0')
            (void)wp_action_load_file(&g_ctx, g_start_file, &sink);
    }
    show_document_name();
    redraw();

    g_ci_active = ci_mode();
    if (g_ci_active) ci_write_alive();
    ecore_timer_add(0.5, tick_cb, NULL);

    while (!g_quit) {
        (void)ecore_main_loop_iterate_may_block(1);
        while (g_noted_count > 0 && !g_quit) {
            noted n = g_noted[g_noted_first];
            g_noted_first = (g_noted_first + 1u) % MAX_NOTED;
            g_noted_count--;
            act_on(&n);
        }
        if (!g_quit) look_round();
    }

    wp_docs_free(&g_ctx);
    if (g_ctx.doc_loaded) {
        wp_keymap_free(&g_ctx);
        wp_undo_journal_free(&g_journal);
        wp_document_free(&g_doc);
        g_ctx.doc_loaded = WP_FALSE;
    }
    help_doc_release();
    wp_tools_shutdown();
    evas_object_del(g_win);
    free(g_buf);
    ft_shutdown();
    elm_shutdown();
    return 0;
}
