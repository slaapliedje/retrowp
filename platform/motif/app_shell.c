/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Intrinsic.h>
#include <X11/StringDefs.h>
#include <X11/keysym.h>
#include <X11/Xutil.h>
#include <Xm/Xm.h>
#include <Xm/MainW.h>
#include <Xm/Form.h>
#include <Xm/DrawingA.h>
#include <Xm/ScrollBar.h>
#include <Xm/RowColumn.h>
#include <Xm/CascadeB.h>
#include <Xm/PushB.h>
#include <Xm/Separator.h>
#include <Xm/FileSB.h>
#include <Xm/Protocols.h>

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
#include "x11_internal.h"
#include "motif_internal.h"

/* RetroWP under Motif (M28 T28.4): Atari System V's and AMIX's X11
   desktop, and any other. A main window with a menu bar built from the
   shared action registry (menubar.h gives each title and item its
   letter, Motif's mnemonic), a drawing area the document is painted
   into through retroplat's X11 backend, and the window's own scroll
   bars; dialogs and the clipboard are retroplat's Motif backend.

   It follows the Mac's shell (platform/mac/app_shell.c) step for step --
   both are a window of square pixels with a point to the pixel -- and
   where Motif does a thing its own way, that is said where it happens.
   The paint goes into a pixmap and is copied to the window whole, so an
   edit never flickers on a TT's monochrome screen.

   The keys are WordPerfect's, as on the Unix terminal (the word
   processor Unix workstations had, under X too); Alt with a letter opens
   a menu, Motif's convention and the terminal shell's. */

/* ---- The application's state ------------------------------------------ */
static wp_document     g_doc;
static wp_undo_journal g_journal;
static wp_app_ctx      g_ctx;
static wp_bool         g_quit = WP_FALSE;

static XtAppContext g_app;
static Widget g_top, g_main, g_area, g_vbar, g_hbar;
static Display *g_dpy;
static GC g_xgc;
static Pixmap g_pix = 0;
static int g_pix_w = 0, g_pix_h = 0;
static int g_depth = 1;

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

#define WP_MOTIF_STATUS_TWIPS (200 * g_ui_scale)
#define WP_MOTIF_HELP_TWIPS   240
#define WP_DOC_LEFT_MARGIN_PX  6
#define WP_DOC_RIGHT_MARGIN_PX 4
#define WP_DOC_TOP_MARGIN_PX   8
#define WP_DOC_MIN_CONTENT_PX  20

#define WP_MOTIF_OFFLOAD_ENDPOINT "serial:/dev/tty00:9600"
#define WP_MOTIF_PRINTER          "|lp -s 2>/dev/null"

/* A rectangle, edges exclusive at right and bottom, as QuickDraw's. */
typedef struct { i32 left, top, right, bottom; } mrect;

/* ---- Where the program's files are -------------------------------------
   Beside the program (argv[0]): the clipart and the Japanese files a
   package puts there. In the user's home, dotted, or in RETROWP_HOME,
   undotted, which the gates set: the settings, the recovery file, the
   picture cache and the gates' markers -- the same files the terminal
   version uses, so the two share their settings. */
void app_shell_set_home(const char *program)
{
    u32 n = program != NULL ? (u32)strlen(program) : 0;

    while (n > 0 && program[n - 1] != '/') n--;
    if (n >= sizeof(g_home)) n = 0;
    memcpy(g_home, program != NULL ? program : "", (size_t)n);
    g_home[n] = '\0';
}

void app_shell_set_start_file(const char *path) { g_start_file = path; }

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

FILE *popen(const char *command, const char *mode);
int pclose(FILE *stream);

/* Whether the spooler has somewhere to send a printout (as the terminal
   version asks: platform/unix/sys_unix.c). */
static wp_bool motif_printer_ready(void)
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
    h = x11_twips_to_px(fm.ascent + fm.descent + fm.leading);
    plat_font_close(font);
    return h;
}

static i32 statusline_height_px(void)
{
    return font_line_height_px(WP_MOTIF_STATUS_TWIPS) + 2;
}

static void relayout_document(i32 content_width_twips)
{
    g_content_width_twips = content_width_twips;
    (void)wp_pageview_relayout(&g_doc, content_width_twips);
}

static void load_sample_document(void)
{
    static const char text[] =
        WP_APP_NAME " under Motif\n"
        "\n"
        "This is the word processor of the Atari ST, the Amiga, the Mac and "
        "DOS, in an X11 window: Atari System V and AMIX, and any Unix with "
        "Motif. Word wrap and the page are drawn through the platform.h "
        "metrics seam -- the engine has never heard of X.\n"
        "\n"
        "The keys are WordPerfect's: F7 to exit, F3 for help, Shift+F7 to "
        "print. Alt with a menu's letter opens it.\n";
    wp_document nd;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &nd) == WP_OK)
        wp_action_replace_document(&g_ctx, &nd);
}

/* ---- The window's areas ------------------------------------------------ */
static mrect area_rect(void)
{
    mrect r;
    Dimension w = 0, h = 0;

    XtVaGetValues(g_area, XmNwidth, &w, XmNheight, &h, NULL);
    r.left = 0;
    r.top = 0;
    r.right = (i32)w;
    r.bottom = (i32)h;
    return r;
}

static i32 pv_twips_to_x(i32 t) { return wp_pagecanvas_zx(&g_ctx.canvas, t); }
static i32 pv_x_to_twips(i32 x) { return wp_pagecanvas_tx(&g_ctx.canvas, x); }

static wp_bool motif_rulerbar(mrect r, wp_rulerbar *rb)
{
    rb->x = r.left + 2;
    rb->y = r.top + 2;
    rb->w = r.right - r.left - 4;
    rb->icon_rows = 16;
    rb->colors = g_depth >= 4 ? 16 : 2;
    rb->bevel = (wp_bool)(g_depth >= 4);
    rb->scale = g_ui_scale;
    rb->button_w = 20 * g_ui_scale;
    rb->button_h = 18 * g_ui_scale;
    rb->scale_h = statusline_height_px() + 4 * g_ui_scale;
    rb->origin_x = r.left + WP_DOC_LEFT_MARGIN_PX;
    rb->twips_to_x = x11_twips_to_px;
    rb->x_to_twips = x11_px_to_twips;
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

    if (motif_rulerbar(r, &rb)) top += wp_rulerbar_height(&rb) + 2;
    return top;
}

/* ---- Painting ---------------------------------------------------------- */
static x11_gc g_pgc;   /* what the backend draws through: the pixmap */

/* Inverted, for the selection: an exclusive-or with black^white, which
   swaps the two on any screen, monochrome or colour. */
static void invert_rect(i32 x, i32 y, i32 w, i32 h)
{
    int scr = DefaultScreen(g_dpy);

    if (w <= 0 || h <= 0) return;
    XSetFunction(g_dpy, g_xgc, GXxor);
    XSetFillStyle(g_dpy, g_xgc, FillSolid);
    XSetForeground(g_dpy, g_xgc, BlackPixel(g_dpy, scr) ^ WhitePixel(g_dpy, scr));
    XFillRectangle(g_dpy, g_pix, g_xgc, (int)x, (int)y, (unsigned)w, (unsigned)h);
    XSetFunction(g_dpy, g_xgc, GXcopy);
}

static void paint_status_line(mrect full, i32 bar_h)
{
    plat_font *font;
    wp_vi_status_view view;
    char mode_buf[96];

    if (!g_ctx.doc_loaded || bar_h <= 0 || bar_h > full.bottom - full.top) return;
    if (plat_font_open((const u8 *)"", 0, WP_MOTIF_STATUS_TWIPS, 0, &font) == WP_OK) {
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
    if (plat_font_open((const u8 *)"", 0, WP_MOTIF_HELP_TWIPS, 0, &body) == WP_OK) {
        plat_font_metrics fm;
        i32 ascent = 0;

        if (plat_font_metrics_get(body, &fm) == WP_OK) ascent = x11_twips_to_px(fm.ascent);
        wp_help_view_paint((plat_gc *)&g_pgc, body, full.left + 4, full.top + 4, w - 8, body_h - 4,
                           x11_px_to_twips(w - 8), font_line_height_px(WP_MOTIF_HELP_TWIPS), ascent,
                           &g_help_view);
        plat_font_close(body);
    }
    if (hint_h > 0) {
        plat_font *hf;
        wp_vi_status_view view;
        static const u8 hint[] = "HELP -- j/k select, Enter follow, Backspace back, Esc/q close";

        if (plat_font_open((const u8 *)"", 0, WP_MOTIF_STATUS_TWIPS, 0, &hf) == WP_OK) {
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

    if (motif_rulerbar(r, &rb) &&
        plat_font_open((const u8 *)"", 0, WP_MOTIF_STATUS_TWIPS, 0, &bf) == WP_OK) {
        plat_font_metrics_get(bf, &bfm);
        wp_rulerbar_paint((plat_gc *)&g_pgc, bf, x11_twips_to_px(bfm.ascent), &rb, &g_ctx);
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
    relayout_document(g_ctx.page_view ? 0 : x11_px_to_twips(content_w_px));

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
    wp_line_walk_start_view(&walk, view_top, &g_doc, g_ctx.view.top_line, x11_twips_to_px, &top_page);
    /* Frames behind the text, the text, frames in front: one walk per
       stacking pass (pageview.h; a document without frames has one).
       The pass loop is not indented, to keep the walk below as it was. */
    wp_paint_passes_init(&g_doc, &passes);
    for (pass = 0; pass < passes.count; pass++) {
    if (pass > 0) {
        flat = 0;
        wp_line_walk_start_view(&walk, view_top, &g_doc, g_ctx.view.top_line, x11_twips_to_px, &top_page);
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
                y = wp_line_walk_next(&walk, line, x11_twips_to_px);
                /* Stacking (pageview.h): each pass draws only its own lines. */
                if (!wp_paint_in_pass(&g_doc, para, &passes, pass)) continue;
                if ((line->flags & WP_LINE_FRAME) && (y < view_top || y > doc_bottom)) continue;
                if (line->flags & WP_LINE_ROW_FIRST) {
                    wp_border_draw_row((plat_gc *)&g_pgc, wp_document_trow_get(&g_doc, para->trow),
                                       line->row_h_twips,
                                       (wp_bool)(pi > 0 && sec->paras[pi - 1].trow != 0 && flat > g_ctx.view.top_line + 1),
                                       r.left + WP_DOC_LEFT_MARGIN_PX, y,
                                       x11_twips_to_px, x11_twips_to_px, r.left, r.right);
                }
                x_px += x11_twips_to_px(line->cell_x0 + line->x_twips);
                origin = x_px;
                text_y = y + x11_twips_to_px(line->text_top_twips);
                text_h = x11_twips_to_px(line->text_height_twips);
                if (line->page_start && line->page > 0)
                    wp_pageview_draw_break((plat_gc *)&g_pgc, r.left, y, r.right - r.left);
                {
                    wp_border_slice bs;
                    if (wp_line_border_slice(&g_doc, para, line, (wp_bool)(li == 0),
                                             (wp_bool)(li == layout->line_count - 1), layout->wrap_twips, &bs))
                        wp_border_draw_slice((plat_gc *)&g_pgc, &bs,
                                             r.left + WP_DOC_LEFT_MARGIN_PX + x11_twips_to_px(line->cell_x0), y,
                                             x11_twips_to_px, x11_twips_to_px, r.left, r.right);
                }
                if (para->kind == (u8)WP_PARA_IMAGE) {
                    const wp_image_desc *img = wp_document_image_get(&g_doc, para->image);
                    if (img != NULL && WP_IMAGE_IS_DRAWING(img))
                        (void)wp_paint_drawing((plat_gc *)&g_pgc, &g_doc, img, x_px, text_y,
                                               x11_twips_to_px(line->width_twips), text_h);
                    else if (img != NULL && img->palette_count > 0)
                        draw_picture(img, x_px, text_y, x11_twips_to_px(line->width_twips), text_h);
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
                                wp_dev_text((plat_gc *)&g_pgc, font, NULL, NULL, x_px + x11_twips_to_px(start),
                                            text_y + x11_twips_to_px(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                            x11_twips_to_px((i32)n * cw), 0, fill, n, tr, tg, tb);
                        }
                        x_px += x11_twips_to_px(frag.tab_twips);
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
                                        sw != NULL ? origin + x11_twips_to_px(sw->screen_x) : x_px,
                                        text_y + x11_twips_to_px(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                        x11_twips_to_px(fw), 0, ink >= 0 ? x11_twips_to_px(ink) : 0,
                                        bytes + frag.byte_start, flen, tr, tg, tb);
                    }
                    x_px += x11_twips_to_px(fw);
                    if (frag.is_space) x_px += x11_twips_to_px(extra);
                }

                if (is_cursor_para && li == cursor_line) {
                    i32 cx = origin + x11_twips_to_px(
                        wp_screenline_x(&g_sl, wp_line_cursor_x_twips(&g_doc, para, line, cur->run, cur->offset, extra)));
                    plat_fill_rect((plat_gc *)&g_pgc, cx, text_y, 2,
                                   x11_twips_to_px(line->text_ascent_twips) + 2, 0, 0, 0);
                }
                if (have_sel && wp_selspan_for_line(sel, si, pi, line, &sel_from, &sel_to)) {
                    i32 hx0 = origin + x11_twips_to_px(wp_screenline_x(&g_sl,
                        wp_line_cursor_x_twips(&g_doc, para, line, sel_from.run, sel_from.offset, extra)));
                    i32 hx1 = origin + x11_twips_to_px(wp_screenline_x(&g_sl,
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

/* ---- The scroll bars --------------------------------------------------- */
static wp_bool g_setting_bars = WP_FALSE;

static void set_bar(Widget bar, i32 pos, i32 max, i32 page)
{
    if (max < 0) max = 0;
    if (pos < 0) pos = 0;
    if (pos > max) pos = max;
    if (page < 1) page = 1;
    g_setting_bars = WP_TRUE;
    XtVaSetValues(bar, XmNminimum, 0, XmNmaximum, (int)(max + page), XmNsliderSize, (int)page,
                  XmNvalue, (int)pos, XmNpageIncrement, (int)(page > 1 ? page - 1 : 1),
                  XmNsensitive, (Boolean)(max > 0), NULL);
    g_setting_bars = WP_FALSE;
}

static void update_bars(void)
{
    if (!g_ctx.doc_loaded || g_help_active) {
        set_bar(g_vbar, 0, 0, 1);
        set_bar(g_hbar, 0, 0, 1);
    } else if (g_ctx.page_view) {
        const wp_pagecanvas *c = &g_ctx.canvas;
        set_bar(g_vbar, c->scroll_y, c->canvas_h - c->view_h, c->view_h);
        set_bar(g_hbar, c->scroll_x, c->canvas_w - c->view_w, c->view_w);
        XtVaSetValues(g_vbar, XmNincrement, (int)statusline_height_px(), NULL);
        XtVaSetValues(g_hbar, XmNincrement, (int)statusline_height_px(), NULL);
    } else {
        i32 page = (i32)wp_viewport_page_lines(&g_ctx.view, &g_doc);
        set_bar(g_vbar, (i32)g_ctx.view.top_line, (i32)wp_viewport_max_top(&g_ctx.view, &g_doc), page);
        XtVaSetValues(g_vbar, XmNincrement, 1, NULL);
        set_bar(g_hbar, 0, 0, 1);
    }
}

/* The paint, into the pixmap, then onto the window. */
static void redraw(void)
{
    mrect r;
    Window win;

    if (g_area == NULL || !XtIsRealized(g_area)) return;
    win = XtWindow(g_area);
    r = area_rect();
    if (r.right <= 0 || r.bottom <= 0) return;
    if (g_pix == 0 || g_pix_w != r.right || g_pix_h != r.bottom) {
        if (g_pix != 0) XFreePixmap(g_dpy, g_pix);
        g_pix = XCreatePixmap(g_dpy, win, (unsigned)r.right, (unsigned)r.bottom, (unsigned)g_depth);
        g_pix_w = r.right;
        g_pix_h = r.bottom;
    }
    g_pgc.dpy = g_dpy;
    g_pgc.d = g_pix;
    g_pgc.gc = g_xgc;
    g_pgc.cmap = DefaultColormap(g_dpy, DefaultScreen(g_dpy));
    g_pgc.depth = g_depth;
    draw_content();
    XCopyArea(g_dpy, g_pix, win, g_xgc, 0, 0, (unsigned)r.right, (unsigned)r.bottom, 0, 0);
    update_bars();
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
    XtVaSetValues(g_top, XmNtitle, title, XmNiconName, title, NULL);
}

static void bar_moved(Widget w, XtPointer client, XtPointer call)
{
    XmScrollBarCallbackStruct *cb = (XmScrollBarCallbackStruct *)call;
    wp_bool vert = (wp_bool)(client != NULL);

    WP_UNUSED(w);
    if (g_setting_bars || !g_ctx.doc_loaded || g_help_active) return;
    if (g_ctx.page_view) {
        wp_pagecanvas *c = &g_ctx.canvas;
        if (vert) wp_pagecanvas_scroll_to(c, c->scroll_x, (i32)cb->value);
        else      wp_pagecanvas_scroll_to(c, (i32)cb->value, c->scroll_y);
        g_ctx.view.manual = WP_TRUE;
    } else if (vert) {
        wp_viewport_scroll_to(&g_ctx.view, &g_doc, (u32)cb->value);
    }
    redraw();
}

/* ---- Files ------------------------------------------------------------- */
static u32 g_image_counter = 0;

static void format_image_cache_path(char *out, u32 counter)
{
    char name[16];

    sprintf(name, "wpimg%03u.tmp", (unsigned)(counter % 1000u));
    in_home(name, out, WP_APP_PATH_MAX);
}

/* Motif's file selection box, application-modal. */
static int g_fsb_done;
static wp_bool g_fsb_ok;
static char g_fsb_path[WP_APP_PATH_MAX];

static void fsb_cb(Widget w, XtPointer client, XtPointer call)
{
    XmFileSelectionBoxCallbackStruct *cb = (XmFileSelectionBoxCallbackStruct *)call;

    WP_UNUSED(w);
    g_fsb_ok = (wp_bool)(client != NULL);
    g_fsb_path[0] = '\0';
    if (g_fsb_ok && cb != NULL && cb->value != NULL) {
        char *s = NULL;
        if (XmStringGetLtoR(cb->value, XmSTRING_DEFAULT_CHARSET, &s) && s != NULL) {
            strncpy(g_fsb_path, s, sizeof(g_fsb_path) - 1);
            g_fsb_path[sizeof(g_fsb_path) - 1] = '\0';
            XtFree(s);
        }
        if (g_fsb_path[0] == '\0' || g_fsb_path[strlen(g_fsb_path) - 1] == '/') g_fsb_ok = WP_FALSE;
    }
    g_fsb_done = 1;
}

static wp_bool motif_pick_path(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    Widget fsb;
    Arg a[3];
    XmString title = XmStringCreateLtoR(save ? (char *)"Save As" : (char *)"Open",
                                        XmSTRING_DEFAULT_CHARSET);

    WP_UNUSED(ctx);
    XtSetArg(a[0], XmNdialogTitle, title);
    XtSetArg(a[1], XmNdialogStyle, XmDIALOG_FULL_APPLICATION_MODAL);
    XtSetArg(a[2], XmNautoUnmanage, False);
    fsb = XmCreateFileSelectionDialog(g_top, "files", a, 3);
    XmStringFree(title);
    XtAddCallback(fsb, XmNokCallback, fsb_cb, (XtPointer)1);
    XtAddCallback(fsb, XmNcancelCallback, fsb_cb, NULL);
    XtUnmanageChild(XmFileSelectionBoxGetChild(fsb, XmDIALOG_HELP_BUTTON));
    g_fsb_done = 0;
    g_fsb_ok = WP_FALSE;
    XtManageChild(fsb);
    motif_modal_loop(&g_fsb_done);
    XtDestroyWidget(XtParent(fsb));
    redraw();
    if (!g_fsb_ok || strlen(g_fsb_path) >= cap) return WP_FALSE;
    strcpy(out, g_fsb_path);
    return WP_TRUE;
}

static void do_file_open(void)
{
    wp_image_sink sink;
    wp_image_cache_sink(&sink, format_image_cache_path, &g_image_counter);
    (void)wp_action_file_open(&g_ctx, motif_pick_path, &sink);
}

static void do_file_save(wp_bool save_as)
{
    wp_image_source src;
    wp_image_cache_source(&src, &g_doc);
    (void)wp_action_file_save(&g_ctx, save_as, motif_pick_path, &src);
}

/* Insert Image: a drawing, an SVG or a bitmap this machine reads itself
   (actions.h); the picture gateway's conversions are the other ports'
   and come here with the gateway work of T25. */
static void do_insert_image(void)
{
    char path[WP_APP_PATH_MAX];
    wp_image_sink sink;
    wp_picture_target pt;

    if (!g_ctx.doc_loaded || !motif_pick_path(&g_ctx, WP_FALSE, path, (u32)sizeof(path))) return;
    wp_image_cache_sink(&sink, format_image_cache_path, &g_image_counter);
    pt.sink = &sink;
    pt.colors = g_depth >= 4 ? 16u : 2u;
    pt.max_w = 320;
    pt.max_h = 200;
    pt.px_to_twips_x = x11_px_to_twips;
    pt.px_to_twips_y = x11_px_to_twips;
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
        XBell(g_dpy, 0);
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

/* Quit is Exit, as in a Motif program's File menu. */
static const char *menu_label(wp_action_id id)
{
    return id == WP_ACT_FILE_QUIT ? "Exit" : NULL;
}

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

static void menu_cb(Widget w, XtPointer client, XtPointer call)
{
    WP_UNUSED(w);
    WP_UNUSED(call);
    invoke_action(wp_action_find((wp_action_id)(long)client));
    redraw();
}

static KeySym letter_of(const char *label, u8 at)
{
    if (at == WP_MENUBAR_NO_LETTER || at >= strlen(label)) return NoSymbol;
    return (KeySym)(unsigned char)label[at];
}

/* F10 posts a Motif menu bar -- except under a scheme whose own F10 it
   is (WordPerfect's Save), where Alt and a menu's letter still open one.
   Set again whenever Settings change the scheme. */
static Widget g_menubar_w;
static int g_menubar_keymap = -1;

static void menubar_f10(void)
{
    if (g_menubar_keymap == (int)g_ctx.keymap_id) return;
    g_menubar_keymap = (int)g_ctx.keymap_id;
    XtVaSetValues(g_menubar_w, XmNmenuAccelerator,
                  wp_keymap_claims_f10((wp_keymap_id)g_ctx.keymap_id) ? "" : "<Key>F10", NULL);
}

static Widget build_menubar(Widget parent)
{
    Widget bar = XmCreateMenuBar(parent, "menubar", NULL, 0);
    u32 t, i;

    g_menubar_w = bar;

    wp_menubar_build(&g_menubar, k_groups, k_titles, (u32)sizeof(k_groups), menu_label);
    for (t = 0; t < g_menubar.title_count; t++) {
        const wp_menubar_title *mt = &g_menubar.titles[t];
        Widget pull = XmCreatePulldownMenu(bar, "pulldown", NULL, 0);
        Widget casc;
        Arg a[3];
        XmString s = XmStringCreateLtoR((char *)mt->label, XmSTRING_DEFAULT_CHARSET);

        XtSetArg(a[0], XmNsubMenuId, pull);
        XtSetArg(a[1], XmNlabelString, s);
        XtSetArg(a[2], XmNmnemonic, letter_of(mt->label, mt->letter));
        casc = XmCreateCascadeButton(bar, (char *)mt->label, a, 3);
        XmStringFree(s);
        XtManageChild(casc);
        if (mt->group == WP_MENU_HELP) XtVaSetValues(bar, XmNmenuHelpWidget, casc, NULL);

        for (i = mt->first; i < (u32)mt->first + mt->count; i++) {
            const wp_menubar_item *it = &g_menubar.items[i];
            const char *hint = menu_hint((wp_action_id)it->action);
            Widget b;
            int n = 0;
            Arg ia[3];
            XmString ls = XmStringCreateLtoR((char *)it->label, XmSTRING_DEFAULT_CHARSET);
            XmString hs = NULL;

            if (it->rule_before) XtManageChild(XmCreateSeparator(pull, "sep", NULL, 0));
            XtSetArg(ia[n], XmNlabelString, ls); n++;
            XtSetArg(ia[n], XmNmnemonic, letter_of(it->label, it->letter)); n++;
            if (hint != NULL && hint[0] != '\0') {
                hs = XmStringCreateLtoR((char *)hint, XmSTRING_DEFAULT_CHARSET);
                XtSetArg(ia[n], XmNacceleratorText, hs); n++;
            }
            b = XmCreatePushButton(pull, "item", ia, (Cardinal)n);
            XmStringFree(ls);
            if (hs != NULL) XmStringFree(hs);
            XtAddCallback(b, XmNactivateCallback, menu_cb, (XtPointer)(long)it->action);
            XtManageChild(b);
        }
    }
    return bar;
}

/* ---- Keys ---------------------------------------------------------------- */
static u8 mods_of(unsigned int state)
{
    u8 m = 0;
    if (state & ShiftMask)   m |= (u8)WP_MOD_SHIFT;
    if (state & ControlMask) m |= (u8)WP_MOD_CTRL;
    if (state & Mod1Mask)    m |= (u8)WP_MOD_ALT;
    return m;
}

/* An X key press as the engine's event; WP_FALSE for a key that is not
   one (a modifier alone). The raw byte is the registry's shortcut byte
   space (actions.h): printable ASCII, or Ctrl+letter's control code. */
static wp_bool translate_key(XKeyEvent *e, wp_key_event *out)
{
    char buf[8];
    KeySym ks = NoSymbol;
    int n = XLookupString(e, buf, (int)sizeof(buf), &ks, NULL);
    u16 sp = (u16)WP_KEY_NONE;

    out->codepoint = 0;
    out->special = (u16)WP_KEY_NONE;
    out->mods = 0;
    out->_pad = 0;
    g_last_ascii = 0;
    switch (ks) {
    case XK_Return: case XK_KP_Enter: sp = (u16)WP_KEY_ENTER; break;
    case XK_Tab:                      sp = (u16)WP_KEY_TAB; break;
#ifdef XK_ISO_Left_Tab
    case XK_ISO_Left_Tab:             sp = (u16)WP_KEY_TAB; break;
#endif
    case XK_BackSpace:                sp = (u16)WP_KEY_BACKSPACE; break;
    case XK_Delete:                   sp = (u16)WP_KEY_DELETE; break;
    case XK_Escape:                   sp = (u16)WP_KEY_ESCAPE; break;
    case XK_Up:                       sp = (u16)WP_KEY_UP; break;
    case XK_Down:                     sp = (u16)WP_KEY_DOWN; break;
    case XK_Left:                     sp = (u16)WP_KEY_LEFT; break;
    case XK_Right:                    sp = (u16)WP_KEY_RIGHT; break;
    case XK_Home:                     sp = (u16)WP_KEY_HOME; break;
    case XK_End:                      sp = (u16)WP_KEY_END; break;
    case XK_Prior:                    sp = (u16)WP_KEY_PAGE_UP; break;
    case XK_Next:                     sp = (u16)WP_KEY_PAGE_DOWN; break;
    /* The keypad's own names came with X11R6; X11R4 (Atari System V)
       sends the plain ones, and has none of these. */
#ifdef XK_KP_Delete
    case XK_KP_Delete: sp = (u16)WP_KEY_DELETE; break;
    case XK_KP_Up:     sp = (u16)WP_KEY_UP; break;
    case XK_KP_Down:   sp = (u16)WP_KEY_DOWN; break;
    case XK_KP_Left:   sp = (u16)WP_KEY_LEFT; break;
    case XK_KP_Right:  sp = (u16)WP_KEY_RIGHT; break;
    case XK_KP_Home:   sp = (u16)WP_KEY_HOME; break;
    case XK_KP_End:    sp = (u16)WP_KEY_END; break;
    case XK_KP_Prior:  sp = (u16)WP_KEY_PAGE_UP; break;
    case XK_KP_Next:   sp = (u16)WP_KEY_PAGE_DOWN; break;
#endif
    case XK_Help:                     sp = (u16)WP_KEY_HELP; break;
    case XK_Undo:                     sp = (u16)WP_KEY_UNDO; break;
    default:
        if (ks >= XK_F1 && ks <= XK_F10) sp = (u16)((u16)WP_KEY_F1 + (u16)(ks - XK_F1));
        break;
    }
    if (sp != (u16)WP_KEY_NONE) {
        out->special = sp;
        out->mods = mods_of(e->state);
        return WP_TRUE;
    }
    if (e->state & ControlMask) {
        if (ks >= XK_a && ks <= XK_z) {
            out->codepoint = (u32)ks;
            out->mods = (u8)WP_MOD_CTRL;
            g_last_ascii = (u8)(ks - XK_a + 1);
            return WP_TRUE;
        }
        if (ks >= XK_A && ks <= XK_Z) {
            out->codepoint = (u32)(ks - XK_A + XK_a);
            out->mods = (u8)WP_MOD_CTRL;
            g_last_ascii = (u8)(ks - XK_A + 1);
            return WP_TRUE;
        }
    }
    if (n == 1 && (unsigned char)buf[0] >= 0x20 && (unsigned char)buf[0] != 0x7F) {
        /* Latin-1, which is Unicode's first 256: shift already applied. */
        out->codepoint = (u32)(unsigned char)buf[0];
        if (e->state & Mod1Mask) out->mods = (u8)WP_MOD_ALT;
        if ((unsigned char)buf[0] < 0x80) g_last_ascii = (u8)buf[0];
        return WP_TRUE;
    }
    if (n == 1 && (unsigned char)buf[0] < 0x20 && buf[0] != 0) {
        out->codepoint = (u32)((unsigned char)buf[0] + ('a' - 1));
        out->mods = (u8)WP_MOD_CTRL;
        g_last_ascii = (u8)buf[0];
        return WP_TRUE;
    }
    return WP_FALSE;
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
    menubar_f10();
    if (!g_quit) redraw();
    if (g_ci_active && !g_quit) {
        g_ci_events++;
        ci_write_alive();
    }
}

/* ---- The drawing area's callbacks ---------------------------------------- */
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
    if (g_pix != 0) XCopyArea(g_dpy, g_pix, XtWindow(g_area), g_xgc, 0, 0, (unsigned)g_pix_w, (unsigned)g_pix_h, 0, 0);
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
        if (motif_rulerbar(cr, &rb) && y < rb.y + wp_rulerbar_height(&rb)) {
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
                              y - doc_top(cr), x11_px_to_twips, x11_twips_to_px, &pos)) return;
    wp_keymap_click(&g_ctx, pos, extend);
    g_dragging = WP_TRUE;
}

/* The script keyboard's chords (keymap.h): Alt+Right Shift for the
   chosen script, Alt+Left Shift for Latin, as on DOS, the ST and the
   Amiga. They are modifier keys alone, which translate_key passes over,
   and an X key event's state is the state BEFORE it, so the held set is
   kept here from the modifiers' own presses and releases; any other
   key brings it back in step with its state (a release missed while
   the window was not focused). WP_TRUE when it switched. */
static wp_bool x_kbd_chord(XKeyEvent *e)
{
    static u8 last = 0;
    static u8 held = 0;
    KeySym ks = XLookupKeysym(e, 0);
    u8 bit = 0;
    int to;

    if (ks == XK_Shift_L) bit = (u8)WP_CHORD_LSHIFT;
    else if (ks == XK_Shift_R) bit = (u8)WP_CHORD_RSHIFT;
    else if (ks == XK_Alt_L || ks == XK_Alt_R || ks == XK_Meta_L || ks == XK_Meta_R) bit = (u8)WP_CHORD_ALT;
    if (bit == 0) {
        held = (u8)(((e->state & Mod1Mask) ? WP_CHORD_ALT : 0) |
                    ((e->state & ShiftMask) ? (held & (WP_CHORD_LSHIFT | WP_CHORD_RSHIFT)) : 0));
        last = held;
        return WP_FALSE;
    }
    held = e->type == KeyPress ? (u8)(held | bit) : (u8)(held & ~bit);
    to = wp_keymap_kbd_chord(&last, held);
    if (!g_help_active && g_ctx.doc_loaded &&
        ((to == WP_CHORD_TO_SCRIPT && !g_ctx.kbd.on) || (to == WP_CHORD_TO_LATIN && g_ctx.kbd.on))) {
        invoke_action(wp_action_find(WP_ACT_TOOLS_KBD_SWITCH));
        return WP_TRUE;
    }
    return WP_FALSE;
}

static void area_input(Widget w, XtPointer client, XtPointer call)
{
    XmDrawingAreaCallbackStruct *cb = (XmDrawingAreaCallbackStruct *)call;
    XEvent *e = cb->event;

    WP_UNUSED(w);
    WP_UNUSED(client);
    if (e == NULL) return;
    if (e->type == KeyPress || e->type == KeyRelease) {
        if (x_kbd_chord(&e->xkey)) {
            after_event();
            return;
        }
    }
    if (e->type == KeyPress) {
        wp_key_event ev;
        if (!translate_key(&e->xkey, &ev)) return;
        dispatch_key(ev);
        after_event();
    } else if (e->type == ButtonPress) {
        XmProcessTraversal(g_area, XmTRAVERSE_CURRENT);
        if (e->xbutton.button == Button1) {
            click_at((i32)e->xbutton.x, (i32)e->xbutton.y, (wp_bool)((e->xbutton.state & ShiftMask) != 0));
        } else if ((e->xbutton.button == Button4 || e->xbutton.button == Button5) &&
                   g_ctx.doc_loaded && !g_help_active) {
            i32 d = e->xbutton.button == Button4 ? -3 : 3;
            if (g_ctx.page_view) {
                wp_pagecanvas_scroll_by(&g_ctx.canvas, 0, d * statusline_height_px());
                g_ctx.view.manual = WP_TRUE;
            } else {
                wp_viewport_scroll_by(&g_ctx.view, &g_doc, d);
            }
        }
        after_event();
    } else if (e->type == ButtonRelease && e->xbutton.button == Button1) {
        g_dragging = WP_FALSE;
        if (g_pic_dragging) {
            picture_let_go();
            after_event();
        }
        if (g_ruler_dragging) {
            g_ruler_dragging = WP_FALSE;
            (void)wp_rulerbar_drag_end(&g_ctx, &g_drag);
            after_event();
        }
    }
}

/* Button 1 held and moved: the selection follows, or the ruler's marker. */
static void area_motion(Widget w, XtPointer client, XEvent *e, Boolean *go_on)
{
    WP_UNUSED(w);
    WP_UNUSED(client);
    WP_UNUSED(go_on);
    if (e->type != MotionNotify || !(e->xmotion.state & Button1Mask)) return;
    if (g_ruler_dragging) {
        plat_font *f;
        plat_font_metrics fm;
        if (wp_rulerbar_drag_move(&g_drag_rb, &g_drag, (i32)e->xmotion.x, (i32)e->xmotion.y) &&
            g_pix != 0 && plat_font_open((const u8 *)"", 0, WP_MOTIF_STATUS_TWIPS, 0, &f) == WP_OK) {
            plat_font_metrics_get(f, &fm);
            wp_rulerbar_paint_scale((plat_gc *)&g_pgc, f, x11_twips_to_px(fm.ascent), &g_drag_rb, &g_ctx, &g_drag);
            plat_font_close(f);
            XCopyArea(g_dpy, g_pix, XtWindow(g_area), g_xgc, 0, 0, (unsigned)g_pix_w, (unsigned)g_pix_h, 0, 0);
        }
        return;
    }
    if (g_pic_dragging) { picture_drag_to((i32)e->xmotion.x, (i32)e->xmotion.y); return; }
    if (!g_dragging) return;
    click_at((i32)e->xmotion.x, (i32)e->xmotion.y, WP_TRUE);
    redraw();
}

static void area_expose(Widget w, XtPointer client, XtPointer call)
{
    XmDrawingAreaCallbackStruct *cb = (XmDrawingAreaCallbackStruct *)call;

    WP_UNUSED(w);
    WP_UNUSED(client);
    if (cb->event != NULL && cb->event->type == Expose && cb->event->xexpose.count > 0) return;
    if (g_pix != 0) {
        mrect r = area_rect();
        if (r.right == g_pix_w && r.bottom == g_pix_h) {
            XCopyArea(g_dpy, g_pix, XtWindow(g_area), g_xgc, 0, 0, (unsigned)g_pix_w, (unsigned)g_pix_h, 0, 0);
            return;
        }
    }
    redraw();
}

static void area_resize(Widget w, XtPointer client, XtPointer call)
{
    WP_UNUSED(w);
    WP_UNUSED(client);
    WP_UNUSED(call);
    redraw();
}

/* The window manager's close: File > Exit's question. */
static void wm_delete(Widget w, XtPointer client, XtPointer call)
{
    WP_UNUSED(w);
    WP_UNUSED(client);
    WP_UNUSED(call);
    wp_action_request_quit(&g_ctx);
    after_event();
}

/* Autosave looks every half second, as the other shells' idle loops do. */
static void tick(XtPointer client, XtIntervalId *id)
{
    wp_image_source src;
    wp_bool told = g_ctx.autosave.told;

    WP_UNUSED(client);
    WP_UNUSED(id);
    wp_image_cache_source(&src, &g_doc);
    (void)wp_autosave_poll(&g_ctx, &src);
    if (g_ctx.autosave.told && !told) redraw();
    show_document_name();
    if (!g_quit) XtAppAddTimeOut(g_app, 500, tick, NULL);
}

/* ---- Start-up ------------------------------------------------------------ */
static String k_fallback[] = {
    "RetroWP*area.background: white",
    "RetroWP*area.foreground: black",
    NULL
};

void app_shell_main(int argc, char **argv)
{
    Widget form;
    Arg a[8];
    int n;
    wp_config cfg;
    XEvent ev;
    Atom wm_delete_window;

    app_shell_set_home(argc > 0 ? argv[0] : NULL);
    g_top = XtAppInitialize(&g_app, "RetroWP", NULL, 0, &argc, argv, k_fallback, NULL, 0);
    app_shell_set_start_file(argc > 1 ? argv[1] : NULL);
    g_dpy = XtDisplay(g_top);
    g_depth = DefaultDepth(g_dpy, DefaultScreen(g_dpy));
    x11_metrics_init(g_dpy);
    motif_init(g_top, g_app);

    in_home("retrowp.cfg", g_config_path, sizeof(g_config_path));
    in_home("retrowp.rec", g_recovery_path, sizeof(g_recovery_path));
    wp_config_load(g_config_path, &cfg);
    if (!cfg.keymap_set) cfg.keymap_id = (u8)WP_KEYMAP_WORDPERFECT;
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
    g_ctx.pick_path = motif_pick_path;
    g_ctx.printer_path = WP_MOTIF_PRINTER;
    g_ctx.printer_codepage = 1252;
    g_ctx.printer_ready = motif_printer_ready;
    g_ctx.printer_driver = cfg.printer_driver;
    g_ctx.printer_sides = cfg.printer_sides;
    g_ctx.printer_choosable = WP_TRUE;
    g_ctx.view.line_px = x11_twips_to_px;
    g_ctx.canvas.x_px = x11_twips_to_px;
    g_ctx.canvas.y_px = x11_twips_to_px;
    g_ctx.canvas.x_tw = x11_px_to_twips;
    g_ctx.canvas.y_tw = x11_px_to_twips;
    g_ctx.page_view_able = WP_TRUE;
    g_ctx.config_path = g_config_path;
    g_ctx.recovery_default = g_recovery_path;
    g_ctx.offload_default = WP_MOTIF_OFFLOAD_ENDPOINT;
    g_ctx.machine_default = "UNIX";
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
    g_ui_scale = wp_rulerbar_ui_scale((i32)DisplayWidth(g_dpy, DefaultScreen(g_dpy)), cfg.ui_scale);
    load_sample_document();

    /* The main window: the menu bar, and a form holding the drawing area
       with its scroll bars along the right and the bottom. */
    g_main = XmCreateMainWindow(g_top, "main", NULL, 0);
    XtManageChild(g_main);
    {
        Widget bar = build_menubar(g_main);
        XtManageChild(bar);
        menubar_f10();
        form = XmCreateForm(g_main, "work", NULL, 0);
        XmMainWindowSetAreas(g_main, bar, NULL, NULL, NULL, form);
    }
    n = 0;
    XtSetArg(a[n], XmNorientation, XmVERTICAL); n++;
    XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNbottomOffset, 18); n++;
    g_vbar = XmCreateScrollBar(form, "vbar", a, (Cardinal)n);
    n = 0;
    XtSetArg(a[n], XmNorientation, XmHORIZONTAL); n++;
    XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNrightOffset, 18); n++;
    XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
    g_hbar = XmCreateScrollBar(form, "hbar", a, (Cardinal)n);
    XtVaSetValues(g_vbar, XmNwidth, 16, NULL);
    XtVaSetValues(g_hbar, XmNheight, 16, NULL);
    n = 0;
    XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
    XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
    XtSetArg(a[n], XmNrightWidget, g_vbar); n++;
    XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
    XtSetArg(a[n], XmNbottomWidget, g_hbar); n++;
    XtSetArg(a[n], XmNwidth, 640); n++;
    XtSetArg(a[n], XmNheight, 440); n++;
    g_area = XmCreateDrawingArea(form, "area", a, (Cardinal)n);
    XtAddCallback(g_area, XmNexposeCallback, area_expose, NULL);
    XtAddCallback(g_area, XmNresizeCallback, area_resize, NULL);
    XtAddCallback(g_area, XmNinputCallback, area_input, NULL);
    XtAddEventHandler(g_area, Button1MotionMask, False, area_motion, NULL);
    XtAddCallback(g_vbar, XmNvalueChangedCallback, bar_moved, (XtPointer)1);
    XtAddCallback(g_vbar, XmNdragCallback, bar_moved, (XtPointer)1);
    XtAddCallback(g_hbar, XmNvalueChangedCallback, bar_moved, NULL);
    XtAddCallback(g_hbar, XmNdragCallback, bar_moved, NULL);
    XtManageChild(g_vbar);
    XtManageChild(g_hbar);
    XtManageChild(g_area);
    XtManageChild(form);

    wm_delete_window = XmInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
    XtVaSetValues(g_top, XmNdeleteResponse, XmDO_NOTHING, NULL);
    XmAddWMProtocolCallback(g_top, wm_delete_window, wm_delete, NULL);

    XtRealizeWidget(g_top);
    g_xgc = XCreateGC(g_dpy, XtWindow(g_area), 0, NULL);
    show_document_name();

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
    XtAppAddTimeOut(g_app, 500, tick, NULL);

    while (!g_quit) {
        XtAppNextEvent(g_app, &ev);
        XtDispatchEvent(&ev);
        if (g_ctx.quit_requested) g_quit = WP_TRUE;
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
    if (g_pix != 0) XFreePixmap(g_dpy, g_pix);
    XFreeGC(g_dpy, g_xgc);
    XtDestroyWidget(g_top);
}
