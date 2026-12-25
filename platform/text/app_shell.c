/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdlib.h>
#include <string.h>
#include "app_shell.h"
#include "app_shell_internal.h"
#include "platform.h"
#include "utf8.h"
#include "docmodel.h"
#include "layout.h"
#include "drawing.h"
#include "editing.h"
#include "format_txt.h"
#include "format_ws.h"
#include "tcell.h"
#include "text_sys.h"
#include "offload.h"
#include "app_ctx.h"
#include "actions.h"
#include "appname.h"
#include "recovery.h"
#include "autosave.h"
#include "settings.h"
#include "cisummary.h"
#include "imgcache.h"
#include "pageview.h"
#include "rulerbar.h"
#include "selspan.h"
#include "tools.h"
#include "menucheck.h"
#include "menubar.h"
#include "config.h"
#include "statusline.h"
#include "help_doc.h"
#include "help_view.h"
#ifndef TEXT_SYS_HELP_FILE
#include "help_retrowp.h"
#endif
#include "endian.h"


/* Phase 1 (T14.1) proved the raw hardware seam alone. Phase 2 (T14.2)
   added the real engine+metrics+draw seam. Phase 5 (T14.5) replaces
   Phase 1's own raw keyboard-echo loop with the real thing: BIOS
   INT 16h scan+ASCII+shift-state translated to a portable wp_key_event
   and fed through platform/common/keymap.c's dispatch (the same
   vi-mode/WordStar/Emacs/WordPerfect/MS Word schemes every other
   backend already uses, zero scheme-side changes), plus the action
   registry, the shared status line, and the shared help pager -- all
   through the SAME plat_draw_text/plat_fill_rect seam Phase 2 already
   proved, just now driving a real editable document instead of one
   static fixture paragraph. */

/* The screen's size, from the seam: fixed at 80 x 25 on DOS, the
   terminal's on Unix, read again when it changes (TCELL_SCAN_RESIZE). */
static int g_tx_cols = 80;
static int g_tx_rows = 25;
#define TX_SCREEN_COLS   g_tx_cols
#define TX_SCREEN_ROWS   g_tx_rows
#define TX_TITLE_ROW     0
#define TX_BAR_ROW       1   /* the ruler bar's buttons (rulerbar.h) */
#define TX_RULER_ROW     2   /* and its ruler */
#define TX_DOC_TOP_ROW   3
#define TX_STATUS_ROW    (TX_SCREEN_ROWS - 1)
#define TX_DOC_BOTTOM_ROW (TX_STATUS_ROW - 1)

/* T169: how many text fragments the paint loop has actually drawn since
   startup. Reported through the CI marker so the gate can require the
   app to have rendered REAL DOCUMENT CONTENT, not merely to be alive --
   the signal that catches an app which comes up, paints its chrome, and
   shows an empty page. Costs one increment per drawn fragment. */
static u32 g_tx_painted_frags;

#define TX_ATTR_NORMAL   0x07  /* light gray on black -- the standard default */
#define TX_ATTR_TITLE    0x70  /* black on light gray -- reads as a title bar */

#define TX_KEY_ESC       27
#define TX_KEY_ENTER     13
#define TX_KEY_BACKSPACE 8

/* The screen, through the text-cell seam (retroplat tcell.h): B800
   and the BIOS on DOS, curses on Unix. Code page 437 characters. */
static void move_cursor(int row, int col)
{
    tcell_cursor(row, col);
}

static void put_char(int row, int col, char ch, unsigned char attr)
{
    tcell_put(row, col, (u8)ch, attr);
}

/* The selection highlight: the cells of one row from c0 up to c1 go
   black on light grey, the same inversion the title bar uses. The
   characters stay; only the attribute changes. */
static void invert_cells(int row, int c0, int c1)
{
    int c;

    if (c0 < 0) c0 = 0;
    if (c1 > TX_SCREEN_COLS) c1 = TX_SCREEN_COLS;
    for (c = c0; c < c1; c++) tcell_set_attr(row, c, TX_ATTR_TITLE);
}

static void clear_rows(int first_row, int last_row, unsigned char attr)
{
    int row, col;

    for (row = first_row; row <= last_row; row++) {
        for (col = 0; col < TX_SCREEN_COLS; col++) {
            put_char(row, col, ' ', attr);
        }
    }
}

static void draw_string(int row, int col, const char *s, unsigned char attr)
{
    while (*s != '\0' && col < TX_SCREEN_COLS) {
        put_char(row, col, *s, attr);
        s++;
        col++;
    }
}

/* Blocks until a key is available: its character in *ascii_out (0 for
   an extended/function key) and its PC scan code in *scan_out. */
static void read_key(unsigned char *ascii_out, unsigned char *scan_out)
{
    tcell_key(ascii_out, scan_out);
}

static wp_bool key_waiting(void)
{
    return tcell_key_waiting();
}

/* Bit 0 right Shift, bit 1 left Shift, bit 2 Ctrl, bit 3 Alt. */
static u8 get_shift_status(void)
{
    return tcell_shift();
}

/* Real PC scan codes (set 1) -- the standard, universally-documented
   reference, unlike the ST's own IKBD codes (atari_translate_key's own
   comment cites the Atari Compendium for those). Historically not a
   coincidence that the two tables overlap almost entirely: the ST's
   IKBD scan codes were themselves modeled on the IBM PC/XT keyboard's.
   Only Alt is consulted from the shift-status byte here, mirroring
   atari_translate_key's own choice exactly: Ctrl stays entirely ASCII-
   derived (a Ctrl+letter chord already arrives as a 0x01-0x1A control
   code from the BIOS itself, needing no separate modifier bit), and
   Shift is never set (already reflected in which ASCII character
   arrived, e.g. Shift+a -> 'A' -- no scheme in this project's own
   keymaps.md needs a separate Shift+special-key dimension yet). */
static wp_key_event tx_translate_key(u8 ascii, u8 scan, u8 shift_status)
{
    u8 alt = (shift_status & 0x08) ? (u8)WP_MOD_ALT : 0;
    wp_key_event ev;

    ev.codepoint = 0;
    ev.special = (u16)WP_KEY_NONE;
    ev.mods = 0;
    ev._pad = 0;

    /* A character past one byte, from a terminal that sends Unicode. */
    if (ascii == 0 && scan == TCELL_SCAN_UNICODE) {
        ev.codepoint = tcell_key_codepoint();
        goto done;
    }
    switch (scan) {
    case 0x01: ev.special = (u16)WP_KEY_ESCAPE; goto done;
    case 0x1C: ev.special = (u16)WP_KEY_ENTER; goto done;
    case 0x0F:   /* Shift+Tab: the previous table cell (keymap.c) */
        ev.special = (u16)WP_KEY_TAB;
        /* The BIOS's back-tab: Tab's scan code with no character (plain
           Tab brings 9) -- more reliable than the shift state, which a
           quick Shift may already have let go of by the time it is read. */
        if (ascii == 0 || (shift_status & 0x03)) ev.mods = (u8)WP_MOD_SHIFT;
        goto done;
    case 0x0E: ev.special = (u16)WP_KEY_BACKSPACE; goto done;
    case 0x53: ev.special = (u16)WP_KEY_DELETE; goto done;
    case 0x48: ev.special = (u16)WP_KEY_UP; goto done;
    case 0x50: ev.special = (u16)WP_KEY_DOWN; goto done;
    case 0x4B: ev.special = (u16)WP_KEY_LEFT; goto done;
    case 0x4D: ev.special = (u16)WP_KEY_RIGHT; goto done;
    case 0x47: ev.special = (u16)WP_KEY_HOME; goto done;
    case 0x4F: ev.special = (u16)WP_KEY_END; goto done;
    case 0x49: ev.special = (u16)WP_KEY_PAGE_UP; goto done;
    case 0x51: ev.special = (u16)WP_KEY_PAGE_DOWN; goto done;
    default: break;
    }
    if (scan >= 0x3B && scan <= 0x44) {
        ev.special = (u16)(WP_KEY_F1 + (scan - 0x3B));
        goto done;
    }
    /* F1-F10 with Shift, Ctrl or Alt: the BIOS gives each chord its own
       code, not F1's with a shift bit (WordPerfect's Alt+F4 Block and
       Ctrl+F4 Move, Word's Shift+F4). */
    if (scan >= 0x54 && scan <= 0x71) {
        static const u8 fmods[3] = { (u8)WP_MOD_SHIFT, (u8)WP_MOD_CTRL, (u8)WP_MOD_ALT };

        ev.special = (u16)(WP_KEY_F1 + (scan - 0x54) % 10);
        ev.mods = fmods[(scan - 0x54) / 10];
        goto done;
    }

    if (ascii == 0) goto done; /* unmapped special key -- WP_KEY_NONE, harmlessly ignored */
    if (ascii < 0x20) {
        ev.codepoint = (u32)(ascii + ('a' - 1));
        ev.mods = (u8)WP_MOD_CTRL;
        goto done;
    }
    ev.codepoint = (u32)ascii;

done:
    ev.mods |= alt;
    return ev;
}

/* ------------------------------------------------------------------ */
/* Application state (mirrors platform/atari/app_shell.c's own g_doc/  */
/* g_journal/g_ctx shape exactly)                                      */
/* ------------------------------------------------------------------ */

static wp_document     g_doc;
static wp_undo_journal g_journal;
static wp_app_ctx       g_ctx;
static i32              g_content_width_twips;

static wp_help_doc        g_help_doc;
static wp_bool             g_help_doc_loaded = WP_FALSE;
static wp_help_view_state g_help_view;
static wp_bool             g_help_active = WP_FALSE;

static const char g_sample_text[] =
    "This is " WP_APP_NAME ", the portable word processor engine, running on "
    TEXT_SYS_SAMPLE_WHERE "\n"
    "\n"
    "Press " TEXT_SYS_HELP_KEY " at any time for the built-in manual -- it covers the "
    "editing keys, formatting, and everything else. The Help menu "
    "opens the same manual at Editing Keys or Format Keys directly. "
    "File > New (Ctrl+N) starts a fresh, empty document.\n";


/* Relayouts only what actually needs it: a paragraph whose layout was
   never built (layout == NULL), one the engine marked layout_dirty (any
   content edit -- edit.c sets it on every insert/delete), or every
   paragraph when the column itself changed. wp_paragraph_relayout has
   no early-out of its own (it opens fonts, tokenizes and measures
   unconditionally -- see linebreak.c), so without this check the
   relayout-before-every-paint below would re-measure a completely
   unchanged document on every redraw. */
static void relayout_document(i32 content_width_twips)
{
    /* The page's text column, or the window when that is narrower
       (pageview.h), relaid only where something changed; then the page
       breaks are marked. */
    g_content_width_twips = content_width_twips;
    (void)wp_pageview_relayout(&g_doc, content_width_twips);
}

/* The screen changed size (a terminal window resized, TCELL_SCAN_RESIZE):
   the rows and columns read again, and the document laid out to the new
   width before the next repaint. */
static void tx_resize(void)
{
    g_tx_cols = tcell_cols();
    g_tx_rows = tcell_rows();
    if (g_ctx.doc_loaded) relayout_document(tcell_col_to_twips(g_tx_cols));
}

static wp_bool is_resize(u8 ascii, u8 scan)
{
    return (wp_bool)(ascii == 0 && scan == TCELL_SCAN_RESIZE);
}

/* Replaces the currently-open document with new_doc (already built and
   owned by the caller), resetting the cursor to end-of-document and the
   undo journal to empty. */
static void replace_document(wp_document *new_doc, i32 content_width_twips)
{
    /* The swap itself is the portable one every backend shares; what is
       left is the relayout and the cursor-at-the-end habit. */
    wp_action_replace_document(&g_ctx, new_doc);
    relayout_document(content_width_twips);
    (*wp_keymap_cursor(&g_ctx)) = wp_pos_doc_end(&g_doc);
}

static wp_bool set_document_from_text(const u8 *utf8, u32 len, i32 content_width_twips)
{
    wp_document new_doc;

    if (format_txt_import(utf8, len, &new_doc) != WP_OK) return WP_FALSE;
    replace_document(&new_doc, content_width_twips);
    return WP_TRUE;
}

static void load_sample_document(i32 content_width_twips)
{
    set_document_from_text((const u8 *)g_sample_text, (u32)strlen(g_sample_text),
                            content_width_twips);
}

static wp_bool line_contains_pos(const wp_line *line, u32 run, u32 offset)
{
    if (run < line->start_run || run > line->end_run) return WP_FALSE;
    if (run == line->start_run && offset < line->start_offset) return WP_FALSE;
    if (run == line->end_run && offset > line->end_offset) return WP_FALSE;
    return WP_TRUE;
}

/* Fixed-cell-specific simplification: since every glyph is exactly one
   column wide, the cursor's column within a line is a pure BYTE COUNT
   from the line's own start (no plat_measure_text call needed at all,
   unlike a real proportional-font backend) -- walks the line's run
   range, summing each run's segment length up to (not including) the
   cursor's own run, then adding the cursor's own in-run offset. Only
   ever called after line_contains_pos has already confirmed cursor_run/
   cursor_offset genuinely falls within this line. */
static int cursor_col_in_line(wp_paragraph *para, const wp_line *line, int origin_col,
                               u32 cursor_run, u32 cursor_offset, i32 extra_twips)
{
    /* The shared measurement every other backend uses, so tabs and a
       justified line's stretched gaps count here too; it used to count
       bytes, which only held while every byte was one cell. */
    return origin_col + (int)tcell_twips_to_col(
        wp_line_cursor_x_twips(&g_doc, para, line, cursor_run, cursor_offset, extra_twips));
}

/* No sprintf/stdio -- same portable-code discipline platform/common/
   statusline.c's own append_bytes/append_decimal already established
   (that pair is file-static there too, so this is a deliberate small
   duplication, not a missed shared-helper opportunity). */
static u32 tx_append_bytes(u8 *buf, u32 len, u32 cap, const u8 *src, u32 src_len)
{
    u32 i;

    for (i = 0; i < src_len && len < cap - 1; i++) buf[len++] = src[i];
    return len;
}

static u32 tx_append_decimal(u8 *buf, u32 len, u32 cap, u32 n)
{
    u8 digits[10];
    u32 digit_count = 0;

    if (n == 0) {
        digits[digit_count++] = '0';
    } else {
        while (n > 0 && digit_count < (u32)sizeof(digits)) {
            digits[digit_count++] = (u8)('0' + (n % 10));
            n /= 10;
        }
    }
    while (digit_count > 0 && len < cap - 1) buf[len++] = digits[--digit_count];
    return len;
}

/* M15 T15.6: builds "[image: NAME WxH]" (or "[image: WxH]" if
   source_name was never set -- see docmodel.h's wp_image_desc comment)
   into buf, returning the byte count written. The one and only place
   DOS ever surfaces an inserted image -- it has no addressable
   graphics to paint the real pixels into (docs/dos-platform.md), so
   this text marker via the ordinary plat_draw_text seam every other
   line already uses IS the rendering, not a temporary stand-in for it. */
static u32 tx_format_image_marker(u8 *buf, u32 cap, const wp_document *doc,
                                    const wp_image_desc *img)
{
    u32 len = 0;

    if (WP_IMAGE_IS_DRAWING(img)) {   /* its extent is not a size in pixels */
        len = tx_append_bytes(buf, len, cap, (const u8 *)"[drawing", 8);
        if (img->source_name.length > 0) {
            len = tx_append_bytes(buf, len, cap, (const u8 *)": ", 2);
            len = tx_append_bytes(buf, len, cap, wp_strpool_get(&doc->strings, img->source_name),
                                   img->source_name.length);
        }
        return tx_append_bytes(buf, len, cap, (const u8 *)"]", 1);
    }
    len = tx_append_bytes(buf, len, cap, (const u8 *)"[image: ", 8);
    if (img->source_name.length > 0) {
        const u8 *name = wp_strpool_get(&doc->strings, img->source_name);
        len = tx_append_bytes(buf, len, cap, name, img->source_name.length);
        len = tx_append_bytes(buf, len, cap, (const u8 *)" ", 1);
    }
    len = tx_append_decimal(buf, len, cap, (u32)img->width_px);
    len = tx_append_bytes(buf, len, cap, (const u8 *)"x", 1);
    len = tx_append_decimal(buf, len, cap, (u32)img->height_px);
    len = tx_append_bytes(buf, len, cap, (const u8 *)"]", 1);
    return len;
}

/* Paints every laid-out line of every paragraph, top to bottom, from
   row top_row -- through the SAME wp_line_next_fragment/wp_justify_
   space_extra_twips fragment walk M13a taught the other three real
   backends (T13.2), built in from day one here rather than starting
   with the old whole-line-buffer approach they each had to later fix.
   Column advances are a pure BYTE COUNT (frag.byte_end - frag.byte_
   start), not a plat_measure_text call -- correct specifically because
   DOS's font is genuinely, always monospace (see metrics_dos_
   internal.h), a simplification no proportional-font backend can make.
   Starts at the viewport's top display line (viewport.h) and stops at
   bottom_row: scrolling on a text screen is nothing more than which
   line lands on the first row. */

/* The viewport's height conversion for this backend: every display
   line is one text row, whatever its point size says. */
static i32 tx_line_rows(i32 height_twips)
{
    /* A line box is at least one row; whole extra rows of spacing --
       double spacing, a 12 pt gap after a paragraph -- become blank
       rows, as text-mode word processors always showed them. Less than
       a row of spacing cannot be shown in cells and is dropped. */
    i32 rows = tcell_twips_to_row(height_twips);
    return (rows < 1) ? 1 : rows;
}

/* The ruler bar on rows 1 and 2 (rulerbar.h), in cells: three-cell
   text buttons ("[B]") and a text ruler under them, from the column the
   document's lines start at. */
static i32 tx_bar_twips_to_col(i32 twips) { return tcell_twips_to_col(twips); }
static i32 tx_bar_col_to_twips(i32 col)   { return tcell_col_to_twips(col); }
static void tx_rulerbar(wp_rulerbar *rb)
{
    rb->x = 0;
    rb->y = TX_BAR_ROW;
    rb->w = TX_SCREEN_COLS;
    rb->button_w = 3;
    rb->button_h = 1;
    rb->icon_rows = 0;
    rb->colors = 0;
    rb->scale = 1;   /* cells: nothing to scale */
    rb->bevel = WP_FALSE;
    rb->scale_h = 1;
    rb->origin_x = 0;
    rb->twips_to_x = tx_bar_twips_to_col;
    rb->x_to_twips = tx_bar_col_to_twips;
}

/* A paragraph's border on one display line, in code page 437's
   box-drawing characters: rules in the columns just outside the text,
   a top or bottom rule only where the spacing gives it a row of its own
   (DOS has no half rows), and shading as plat_fill_shade's background.
   Drawn before the line's text, which keeps the background. */
static void tx_draw_border(plat_gc *gc, const wp_border_slice *bs, int row, int text_row,
                            int text_c0, int text_c1)
{
    /* single, double, thick: vertical, horizontal, four corners */
    static const char *const glyphs[3][6] = {
        { "\xE2\x94\x82", "\xE2\x94\x80", "\xE2\x94\x8C", "\xE2\x94\x90", "\xE2\x94\x94", "\xE2\x94\x98" },
        { "\xE2\x95\x91", "\xE2\x95\x90", "\xE2\x95\x94", "\xE2\x95\x97", "\xE2\x95\x9A", "\xE2\x95\x9D" },
        { "\xE2\x96\x88", "\xE2\x96\x80", "\xE2\x96\x88", "\xE2\x96\x88", "\xE2\x96\x88", "\xE2\x96\x88" }
    };
    const char *const *g = glyphs[bs->kind < 3 ? bs->kind : 0];
    int c0 = (int)tcell_twips_to_col(bs->x0), c1 = (int)tcell_twips_to_col(bs->x1) - 1;
    int r0 = row + (int)tcell_twips_to_row(bs->top), r1 = row + (int)tx_line_rows(bs->bottom) - 1;
    wp_bool top = WP_FALSE, bottom = WP_FALSE;
    plat_font *font;
    int r, c;

    /* Whole cells: the rules stand at least a column clear of the text
       [text_c0, text_c1), however the twips round. */
    if (c0 > text_c0 - 1) c0 = text_c0 - 1;
    if (c1 < text_c1) c1 = text_c1;
    if (c0 < 0) c0 = 0;
    if (c1 > TX_SCREEN_COLS - 1) c1 = TX_SCREEN_COLS - 1;
    if (r0 > text_row) r0 = text_row;
    if (r1 < text_row) r1 = text_row;
    if (c1 <= c0) return;
    if (bs->shading > 0) (void)plat_fill_shade(gc, c0, r0, c1 - c0 + 1, r1 - r0 + 1, bs->shading);
    if (bs->sides == 0 || plat_font_open((const u8 *)"", 0, 240, 0, &font) != WP_OK) return;
    top = (wp_bool)((bs->sides & WP_BORDER_TOP) && r0 < text_row);
    bottom = (wp_bool)((bs->sides & WP_BORDER_BOTTOM) && r1 > text_row);
    for (r = r0; r <= r1; r++) {
        wp_bool across = (wp_bool)((r == r0 && top) || (r == r1 && bottom));

        if (across) {
            for (c = c0; c <= c1; c++) plat_draw_text(gc, font, c, r, (const u8 *)g[1], 3, 0xAA, 0xAA, 0xAA);
        }
        if (bs->sides & WP_BORDER_LEFT) {
            const char *ch = (r == r0 && top) ? g[2] : (r == r1 && bottom) ? g[4] : g[0];
            plat_draw_text(gc, font, c0, r, (const u8 *)ch, 3, 0xAA, 0xAA, 0xAA);
        }
        if (bs->sides & WP_BORDER_RIGHT) {
            const char *ch = (r == r0 && top) ? g[3] : (r == r1 && bottom) ? g[5] : g[0];
            plat_draw_text(gc, font, c1, r, (const u8 *)ch, 3, 0xAA, 0xAA, 0xAA);
        }
    }
    plat_font_close(font);
}

/* The line walker's twips-to-rows (pageview.h): a line is at least a
   row, as tx_line_rows has it, but an offset of 0 stays 0 -- a table
   row's first lines are at its top. */
static i32 tx_walk_rows(i32 twips)
{
    return twips <= 0 ? 0 : tx_line_rows(twips);
}

/* A table row's cells, at its first line: each cell's shading, and its
   left and right rules as box characters down the row's rows -- not its
   top and bottom, which in text mode would cover a line of text. A
   shared edge is ruled once. */
static void tx_draw_row(plat_gc *gc, const wp_table_row *row, int top, int rows)
{
    u32 k;

    if (row == NULL) return;
    for (k = 0; k < row->cell_count && k < WP_MAX_CELLS; k++) {
        wp_border_slice s;
        i32 l, r;

        wp_table_cell_edges(row, k, &l, &r);
        s.x0 = l;
        s.x1 = r;
        s.top = 0;
        s.bottom = 0;
        s.rule = 0;
        s.thickness = 0;
        s.kind = row->border_kind;
        s.sides = (u8)(row->cell_borders[k] & (WP_BORDER_LEFT | WP_BORDER_RIGHT));
        if (k > 0 && (row->cell_borders[k - 1] & WP_BORDER_RIGHT)) s.sides = (u8)(s.sides & ~WP_BORDER_LEFT);
        s.shading = row->cell_shading[k];
        s._pad = 0;
        if (s.sides == 0 && s.shading == 0) continue;
        /* The text row passed is the row's last, so no top or bottom
           rule is drawn, and the cell's text columns are its edges. */
        tx_draw_border(gc, &s, top, top + rows - 1,
                        (int)tcell_twips_to_col(l) + 1, (int)tcell_twips_to_col(r) - 1);
    }
}

static void paint_document_body(int top_row, int bottom_row, plat_gc *gc,
                                 int *cursor_row_out, int *cursor_col_out)
{
    u32 si, pi;
    u32 flat = 0;   /* display-line index, the viewport's unit */
    int row = top_row;
    wp_line_walk walk;
    u32 top_page;
    int last_text_row = top_row;   /* the text row of the last line painted */
    wp_pos *cursor = wp_keymap_cursor(&g_ctx);
    wp_bool cursor_found = WP_FALSE;
    plat_font *font = NULL;
    wp_cstyle cached_style = 0;
    wp_bool have_font = WP_FALSE;
    u8 text_r = 0xAA, text_g = 0xAA, text_b = 0xAA;
    wp_selection sel;
    wp_pos sel_from, sel_to;
    wp_bool have_sel = wp_keymap_selection(&g_ctx, &sel);

    *cursor_row_out = top_row;
    *cursor_col_out = 0;

    wp_line_walk_start_view(&walk, top_row, &g_doc, g_ctx.view.top_line, tx_walk_rows, &top_page);
    for (si = 0; si < g_doc.section_count && walk.y <= bottom_row; si++) {
        wp_section *sec = wp_document_section_get(&g_doc, si);
        u32 pc = (sec != NULL) ? sec->para_count : 0;

        for (pi = 0; pi < pc && walk.y <= bottom_row; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;
            const wp_para_style *pstyle = wp_document_pstyle_get(&g_doc, para->style);
            u8 align = (pstyle != NULL) ? pstyle->align : WP_ALIGN_LEFT;
            u32 li;

            if (layout == NULL) continue;
            for (li = 0; li < layout->line_count && walk.y <= bottom_row; li++) {
                wp_line *line = &layout->lines[li];
                int col;
                int text_row;
                int sel_c0 = 0, sel_c1 = 0;
                wp_bool sel_here = WP_FALSE;
                i32 extra_twips;
                wp_line_fragment_iter iter;
                wp_line_fragment frag;

                /* Scrolled off the top: walked, not drawn, no row used --
                   but a frame on the top line's page is still drawn. */
                if (flat++ < g_ctx.view.top_line &&
                    !((line->flags & WP_LINE_FRAME) && line->page == top_page)) continue;
                /* The line's top row: the running row, or in a table its
                   row's top plus its place in the row (pageview.h). */
                row = (int)wp_line_walk_next(&walk, line, tx_walk_rows);

                /* Indent and alignment are the layout's; the text row
                   sits below any whole rows of space before it. */
                col = (int)tcell_twips_to_col(line->cell_x0 + line->x_twips);
                if (line->cell_x1 != 0) {
                    /* Whole cells: a column clear of the cell's left
                       edge, where its rule goes, however the gap rounds. */
                    const wp_table_row *tr = wp_document_trow_get(&g_doc, para->trow);
                    int edge = (int)tcell_twips_to_col(line->cell_x0 - (tr != NULL ? tr->gap : 0));
                    if (col <= edge) col = edge + 1;
                }
                text_row = row + (int)tcell_twips_to_row(line->text_top_twips);
                /* A frame line outside the view is not drawn: it may sit
                   above the text, under the bar, or below it. */
                if ((line->flags & WP_LINE_FRAME) && (row < top_row || text_row > bottom_row)) continue;
                if (text_row > bottom_row) {        /* spacing pushed it off the screen */
                    walk.y = bottom_row + 1;        /* and everything after it */
                    break;
                }
                if (line->flags & WP_LINE_ROW_FIRST) {
                    tx_draw_row(gc, wp_document_trow_get(&g_doc, para->trow), row,
                                 (int)wp_table_row_extent(sec, pi, tx_walk_rows));
                }

                {   /* the paragraph's border and shading, under its text */
                    wp_border_slice bs;
                    if (wp_line_border_slice(&g_doc, para, line, (wp_bool)(li == 0),
                                             (wp_bool)(li == layout->line_count - 1),
                                             layout->wrap_twips, &bs)) {
                        bs.x0 += line->cell_x0;
                        bs.x1 += line->cell_x0;
                        tx_draw_border(gc, &bs, row, text_row,
                                        (int)tcell_twips_to_col(line->cell_x0 + (pstyle != NULL ? pstyle->indent_left : 0)),
                                        (int)tcell_twips_to_col(line->cell_x0 + layout->wrap_twips -
                                                              (pstyle != NULL ? pstyle->indent_right : 0)));
                    }
                }

                if (para->kind == (u8)WP_PARA_IMAGE) {
                    const wp_image_desc *img = wp_document_image_get(&g_doc, para->image);

                    if (img != NULL) {
                        char marker[64];
                        u32 marker_len = tx_format_image_marker((u8 *)marker, (u32)sizeof(marker),
                                                                  &g_doc, img);
                        plat_font *marker_font;

                        if (plat_font_open((const u8 *)"", 0, 240, 0, &marker_font) == WP_OK) {
                            plat_draw_text(gc, marker_font, col, text_row, (const u8 *)marker, marker_len,
                                           0xAA, 0xAA, 0xAA);
                            plat_font_close(marker_font);
                        }
                    }
                    last_text_row = text_row;
                    continue;
                }

                /* Whole cells only: the gaps are stretched a cell at a
                   time, and the caret is measured with the same amount. */
                extra_twips = wp_justify_space_extra_twips(
                    &g_doc, para, line, align, (wp_bool)(li == layout->line_count - 1),
                    line->avail_twips);
                extra_twips = tcell_col_to_twips(tcell_twips_to_col(extra_twips));

                if (!cursor_found && cursor->section == si && cursor->paragraph == pi &&
                    line_contains_pos(line, cursor->run, cursor->offset)) {
                    *cursor_row_out = text_row;
                    *cursor_col_out = cursor_col_in_line(para, line, col, cursor->run, cursor->offset,
                                                         extra_twips);
                    cursor_found = WP_TRUE;
                }

                /* The selection's columns on this row (selspan.h), by
                   the same byte count the cursor column uses; the
                   cells are inverted once the text is on them. */
                if (have_sel && wp_selspan_for_line(sel, si, pi, line, &sel_from, &sel_to)) {
                    sel_c0 = cursor_col_in_line(para, line, col, sel_from.run, sel_from.offset, extra_twips);
                    sel_c1 = cursor_col_in_line(para, line, col, sel_to.run, sel_to.offset, extra_twips);
                    sel_here = (wp_bool)(sel_c1 > sel_c0);
                }

                wp_line_fragment_iter_init(&iter, line);
                while (wp_line_next_fragment(&g_doc, para, line, &iter, &frag)) {
                    wp_run *run = wp_paragraph_run_get(para, (u16)frag.run_index);
                    const u8 *bytes;
                    u32 frag_len = frag.byte_end - frag.byte_start;

                    /* A tab moves to its stop; a leader (M30 T30.5) fills
                       the cells between, a cell clear of the text each
                       side. */
                    if (frag.is_tab) {
                        int cells = (int)tcell_twips_to_col(frag.tab_twips);
                        if (frag.leader != (u8)WP_LEADER_NONE && font != NULL && cells >= 3) {
                            u32 n = 0;
                            i32 start = 0;
                            const u8 *fill = wp_tab_leader_fill(frag.leader, (i32)cells - 1, 1, &n, &start);
                            if (fill != NULL)
                                plat_draw_text(gc, font, col + (int)start, text_row, fill, n, text_r, text_g, text_b);
                        }
                        col += cells;
                        continue;
                    }

                    /* The layout is rebuilt from the current runs before
                       any paint, so an out-of-range run index should be
                       impossible here -- but this used to dereference the
                       result unchecked, which turned any future
                       stale-layout regression into a wild read rather than
                       a visibly wrong glyph. Cheap insurance on the one
                       path that walks engine-supplied indices. */
                    if (run == NULL) continue;
                    bytes = wp_strpool_get(&g_doc.strings, run->text);
                    if (bytes == NULL) continue;

                    if (!have_font || run->style != cached_style) {
                        const wp_char_style *cs = wp_document_cstyle_get(&g_doc, run->style);

                        if (cs != NULL) {
                            /* Clear `font` between the close and the open:
                               plat_font_open does NOT write *out when it
                               fails (WP_NOMEM), so leaving the old value in
                               place left a freed pointer that the
                               plat_font_close after this loop would free a
                               second time. Same fix applied to all four
                               backends. */
                            if (font != NULL) {
                                plat_font_close(font);
                                font = NULL;
                            }
                            have_font = WP_FALSE;
                            if (wp_cstyle_font_open(&g_doc, cs, &font) == WP_OK) {
                                cached_style = run->style;
                                have_font = WP_TRUE;
                                /* The run's colour, when it has one; black
                                   text keeps the screen's light grey,
                                   since black on black is nothing. */
                                if ((cs->color_r | cs->color_g | cs->color_b) != 0) {
                                    text_r = cs->color_r;
                                    text_g = cs->color_g;
                                    text_b = cs->color_b;
                                } else {
                                    text_r = text_g = text_b = 0xAA;
                                }
                            } else {
                                font = NULL;
                            }
                        }
                    }

                    if (frag_len > 0 && font != NULL && !frag.is_space) {
                        g_tx_painted_frags++;
                        plat_draw_text(gc, font, col, text_row, bytes + frag.byte_start, frag_len,
                                        text_r, text_g, text_b);
                    }

                    /* A cell a character, not a byte: an accented or
                       Greek letter is two bytes of UTF-8 and one cell;
                       a Japanese one three bytes and two cells. */
                    col += (int)tcell_text_cells(bytes + frag.byte_start, frag_len);
                    if (frag.is_space) col += tcell_twips_to_col(extra_twips);
                }

                if (sel_here) invert_cells(text_row, sel_c0, sel_c1);

                last_text_row = text_row;
            }

            if (!cursor_found && cursor->section == si && cursor->paragraph == pi) {
                /* Empty paragraph (one zero-width line) or cursor sits
                   exactly at the paragraph's own end -- park on the
                   last row this paragraph actually used. */
                *cursor_row_out = (last_text_row >= top_row) ? last_text_row : top_row;
                *cursor_col_out = 0;
            }
        }
    }

    if (font != NULL) plat_font_close(font);
}

static void paint_status_line(plat_gc *gc)
{
    plat_font *font;
    wp_vi_status_view view;
    char mode_buf[96];   /* the mode or prompt, then "Page N of M" after its terminator */

    if (!g_ctx.doc_loaded) return;

    if (plat_font_open((const u8 *)"", 0, 240, 0, &font) == WP_OK) {
        wp_keymap_get_status_view(&g_ctx, mode_buf, (u32)sizeof(mode_buf), &view);
        wp_statusline_paint(gc, font, 0, TX_STATUS_ROW, TX_SCREEN_COLS, 1, &view);
        plat_font_close(font);
    }
}

static void paint_help(plat_gc *gc)
{
    plat_font *font;
    static const u8 hint[] = "HELP -- j/k select, Enter follow, Backspace back, Esc/q close";

    if (plat_font_open((const u8 *)"", 0, 240, 0, &font) == WP_OK) {
        /* The manual takes the bar's rows too: it has none of its own. */
        wp_help_view_paint(gc, font, 0, TX_BAR_ROW, TX_SCREEN_COLS,
                            TX_DOC_BOTTOM_ROW - TX_BAR_ROW + 1,
                            tcell_col_to_twips(TX_SCREEN_COLS), 1, 0, &g_help_view);

        {
            wp_vi_status_view view;
            view.mode_label_utf8 = hint;
            view.mode_label_len = (u32)(sizeof(hint) - 1);
            view.pending_count = 0;
            view.pending_cmd_utf8 = NULL;
            view.pending_cmd_len = 0;
            view.where_utf8 = NULL;
            view.where_len = 0;
            wp_statusline_paint(gc, font, 0, TX_STATUS_ROW, TX_SCREEN_COLS, 1, &view);
        }
        plat_font_close(font);
    }
}

/* Full-screen repaint -- there is no damaged-rectangle tracking (no
   window manager, no partial-invalidate events), and an 80x25 text
   screen redraw is cheap enough that this project's other backends'
   own per-rectangle optimization has no real DOS equivalent worth
   building. */
/* The real "how do I get out of here" chord for the ACTIVE scheme, as
   each scheme actually implements it: wordstar's Ctrl+K prefix then Q
   (wordstar.c), emacs's Ctrl+X Ctrl+C (emacs.c), wordperfect's bare F7
   (wordperfect.c). vi and msword both land on Ctrl+Q. */
static const char *quit_key_hint(void)
{
    switch ((wp_keymap_id)g_ctx.keymap_id) {
    case WP_KEYMAP_WORDSTAR:    return "Ctrl+K Q";
    case WP_KEYMAP_EMACS:       return "Ctrl+X Ctrl+C";
    case WP_KEYMAP_WORDPERFECT: return "F7";
    case WP_KEYMAP_FINALWRITER: return "Alt+F";   /* its Quit is Right-Amiga+Q: on DOS, the File menu */
    default:                    return "Ctrl+Q";
    }
}

/* ------------------------------------------------------------------ */
/* The menu bar (menubar.h, M21 T21.5)                                  */
/* ------------------------------------------------------------------ */

/* The top row is a menu bar in the DOS convention -- MS-DOS Edit, Works
   for DOS: Alt (pressed and let go) or F10 lights it, Alt+letter opens a
   menu, the arrows walk it, Enter or an item's letter chooses, Esc
   leaves; a click on a title opens it. Every action the other ports have
   in a menu is in one here. */
static wp_menubar g_menubar;
static const u8 k_dos_menu_groups[] = {
    WP_MENU_FILE, WP_MENU_EDIT, WP_MENU_VIEW, WP_MENU_FORMAT, WP_MENU_STYLE, WP_MENU_TOOLS, WP_MENU_HELP
};
static const char *const k_dos_menu_titles[] = { "File", "Edit", "View", "Format", "Style", "Tools", "Help" };
#define DOS_MENU_TITLE_COUNT ((u32)(sizeof(k_dos_menu_groups) / sizeof(k_dos_menu_groups[0])))

#define TX_ATTR_LETTER     0x7F  /* a menu's letter: bright white on grey */
#define TX_ATTR_LIT        0x07  /* the lit title or item: grey on black, as Edit */
#define TX_ATTR_LIT_LETTER 0x0F

/* Quit is Exit on DOS, as it is in every DOS program's File menu. */
static const char *tx_menu_label(wp_action_id id)
{
    return id == WP_ACT_FILE_QUIT ? "Exit" : NULL;
}

/* The key beside an item: what really does it here, under the scheme in
   use. The registry's Ctrl+letters are vi's (its shortcut fallback,
   keymap.c) and, for the ones Word itself binds, Word's; the other
   schemes have keys of their own, and the menu does not guess them. */
static const char *tx_menu_hint(wp_action_id id)
{
    const wp_action *a;

    switch (id) {
    case WP_ACT_FILE_QUIT:            return quit_key_hint();
    case WP_ACT_FORMAT_OUTLINE:
        return (wp_keymap_id)g_ctx.keymap_id == WP_KEYMAP_ATARIWORKS ? "Ctrl+E" : "";
    case WP_ACT_FILE_PRINT:
        if ((wp_keymap_id)g_ctx.keymap_id == WP_KEYMAP_FINALWRITER) return "";
        return ((wp_keymap_id)g_ctx.keymap_id == WP_KEYMAP_MSWORD ||
                (wp_keymap_id)g_ctx.keymap_id == WP_KEYMAP_ATARIWORKS) ? "Ctrl+P" : "Shift+F7";
    case WP_ACT_HELP_CONTENTS:
        switch (wp_keymap_help_fkey((wp_keymap_id)g_ctx.keymap_id)) {
        case 1: return "F1";
        case 3: return "F3";
        default: return "";
        }
    case WP_ACT_FORMAT_BORDERS:       return "Alt+R";
    case WP_ACT_TOOLS_INSERTCLIPART:  return "Alt+K";
    case WP_ACT_FILE_MERGE:           return "Alt+M";
    case WP_ACT_TOOLS_INSERTFIELD:    return "Alt+I";
    case WP_ACT_FORMAT_DEFINESTYLE:   return "Alt+Y";
    case WP_ACT_TOOLS_INSERTFOOTNOTE: return "Alt+N";
    case WP_ACT_FORMAT_COLUMNS:       return "Alt+L";
    default: break;
    }
    a = wp_action_find(id);
    if (a == NULL || a->key_hint_utf8 == NULL) return "";
    if ((wp_keymap_id)g_ctx.keymap_id == WP_KEYMAP_VI) return a->key_hint_utf8;
    if ((wp_keymap_id)g_ctx.keymap_id == WP_KEYMAP_MSWORD) {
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

static void tx_menubar_init(void)
{
    wp_menubar_build(&g_menubar, k_dos_menu_groups, k_dos_menu_titles, DOS_MENU_TITLE_COUNT,
                     tx_menu_label);
}

/* A label with its letter picked out, from col; `width` cells in all,
   padded with spaces. */
static void tx_draw_label(int row, int col, int width, const char *label, u8 letter,
                           unsigned char attr, unsigned char letter_attr)
{
    int i;
    wp_bool past = WP_FALSE;

    for (i = 0; i < width && col + i < TX_SCREEN_COLS; i++) {
        char ch = ' ';

        if (!past && label[i] != '\0') ch = label[i];
        else past = WP_TRUE;
        put_char(row, col + i, ch, (!past && (u8)i == letter) ? letter_attr : attr);
    }
}

/* The top row: the titles, the lit one inverted; then, at the right, the
   document's file -- with a '*' while there are unsaved changes (T21.1)
   -- and the Help key. */
static void tx_draw_menubar(void)
{
    char right[TEXT_SYS_MAX_COLS + 1];
    char name[TEXT_SYS_MAX_COLS + 1];
    u32 t;
    int end = 0, n, rc;

    for (n = 0; n < TX_SCREEN_COLS; n++) put_char(TX_TITLE_ROW, n, ' ', TX_ATTR_TITLE);
    for (t = 0; t < g_menubar.title_count; t++) {
        const wp_menubar_title *ti = &g_menubar.titles[t];
        wp_bool lit = (wp_bool)(g_menubar.mode != (u8)WP_MENUBAR_CLOSED && g_menubar.title == t);
        int len = (int)strlen(ti->label);

        if (lit) put_char(TX_TITLE_ROW, ti->col - 1, ' ', TX_ATTR_LIT);
        tx_draw_label(TX_TITLE_ROW, ti->col, len + (lit ? 1 : 0), ti->label, ti->letter,
                       lit ? TX_ATTR_LIT : TX_ATTR_TITLE, lit ? TX_ATTR_LIT_LETTER : TX_ATTR_LETTER);
        end = ti->col + len + 1;
    }
    wp_action_title_name(&g_ctx, name, sizeof(name));
    right[0] = '\0';
    strcat(right, name);
    if (right[0] != '\0') strcat(right, "   ");
    switch (wp_keymap_help_fkey((wp_keymap_id)g_ctx.keymap_id)) {
    case 1: strcat(right, "F1=Help"); break;
    case 3: strcat(right, "F3=Help"); break;
    default: strcat(right, "Alt=Menu"); break;
    }
    n = (int)strlen(right);
    rc = TX_SCREEN_COLS - 1 - n;            /* one cell short of the edge */
    if (rc < end + 2) {                      /* a long name: its end shows */
        int cut = end + 2 - rc;
        if (cut >= n) return;
        memmove(right, right + cut, (size_t)(n - cut + 1));
        rc = end + 2;
    }
    draw_string(TX_TITLE_ROW, rc, right, TX_ATTR_TITLE);
}

static void redraw_screen(void)
{
    plat_window *win;
    plat_gc *gc;
    int cursor_row = TX_DOC_TOP_ROW;
    int cursor_col = 0;

    tcell_mouse_show(WP_FALSE);
    tcell_frame_begin();
    clear_rows(TX_TITLE_ROW, TX_SCREEN_ROWS - 1, TX_ATTR_NORMAL);
    /* The menu bar. Its title row used to name the program and the one
       quit key, because the menus it now holds did not exist; Exit's key
       for the scheme in use is in the File menu (quit_key_hint). */
    tx_draw_menubar();

    if (plat_window_create((const u8 *)"", 0, 0, 0, &win) != WP_OK) return;
    plat_window_get_gc(win, &gc);

    if (g_help_active) {
        paint_help(gc);
    } else if (g_ctx.doc_loaded) {
        /* A real bug found during Phase 5 visual verification: nothing
           in the engine's own edit path (vimode.c/edit.c) or platform/
           common/keymap.c re-relayouts a paragraph after a keystroke
           edits it -- only a whole-document replace (Cut/Paste, Open)
           does, via replace_document's own relayout_document call.
           Without this, typed text landed in the document model (a
           real wp_run byte-level edit) but never appeared on screen:
           paint_document_body was walking a STALE para->layout that
           simply didn't know about the new bytes yet.

           This was for a long time the ONLY backend carrying the fix.
           Atari, Amiga and Mac each kept their own version of the
           narrower "relayout on resize or whole-document replace" gate,
           which is blind to keystroke edits by construction -- so all
           three silently failed to show typed text (Amiga additionally
           rendered a row of 00 boxes, painting run/offset ranges that no
           longer described the reshaped run array). All four now do the
           same thing here. relayout_document itself consults
           layout_dirty, so an unchanged document costs one flag test
           per paragraph rather than a full re-measure. */
        relayout_document(g_content_width_twips);
        /* The view follows the caret before the body is painted, so a
           keystroke that took the caret below the last row scrolls the
           screen rather than hiding it (viewport.h). */
        g_ctx.view.view_h_px = TX_DOC_BOTTOM_ROW - TX_DOC_TOP_ROW + 1;
        wp_viewport_follow_cursor(&g_ctx.view, &g_doc, wp_keymap_cursor(&g_ctx));
        paint_document_body(TX_DOC_TOP_ROW, TX_DOC_BOTTOM_ROW, gc, &cursor_row, &cursor_col);
        {
            wp_rulerbar rb;
            plat_font *bar_font;

            tx_rulerbar(&rb);
            if (plat_font_open((const u8 *)"", 0, 240, 0, &bar_font) == WP_OK) {
                wp_rulerbar_paint(gc, bar_font, 0, &rb, &g_ctx);
                plat_font_close(bar_font);
            }
        }
        paint_status_line(gc);
    }

    plat_window_destroy(win);
    /* Greek on the screen loads the Greek code page into the font, and
       none puts 437 back (draw_dos.c); a change is painted again in it. */
    if (tcell_frame_end()) {
        tcell_mouse_show(WP_TRUE);
        redraw_screen();
        return;
    }
    move_cursor(cursor_row, cursor_col);
    tcell_mouse_show(WP_TRUE);
}

/* ------------------------------------------------------------------ */
/* Actions                                                              */
/* ------------------------------------------------------------------ */

/* Free-text filename entry on the status row -- platform.h's own
   plat_dialog_choice explicitly has "no free-text entry variant"
   (nothing else in this project needed one before File Open/Save), so
   this is backend-supplied, the same way Atari's fsel_input-based
   run_file_selector is entirely its own code, not a platform.h seam.
   Reads directly via the same low-level video/keyboard primitives the
   rest of this file uses -- Enter confirms, Escape cancels (returns
   WP_FALSE), Backspace edits. */
/* The typed name, its end in view when it is longer than the row: a
   Unix path outgrows eighty columns, and the row used to stop taking
   letters at its edge, so the name saved was cut short. */
static void prompt_field(int col0, const char *buf, u32 len)
{
    int width = TX_SCREEN_COLS - col0 - 1, c;
    u32 start = (width > 0 && len > (u32)width) ? len - (u32)width : 0;

    for (c = col0; c < TX_SCREEN_COLS; c++) {
        u32 i = start + (u32)(c - col0);
        put_char(TX_STATUS_ROW, c, i < len ? buf[i] : ' ', TX_ATTR_TITLE);
    }
    move_cursor(TX_STATUS_ROW, col0 + (int)(len - start));
}

/* out holds the text the field starts with ("" for none), which the
   writer can take with Enter or Backspace over. */
static wp_bool prompt_for_filename(const char *prompt, char *out, u32 out_cap)
{
    u32 len = (u32)strlen(out);
    int col0;

    clear_rows(TX_STATUS_ROW, TX_STATUS_ROW, TX_ATTR_TITLE);
    draw_string(TX_STATUS_ROW, 0, prompt, TX_ATTR_TITLE);
    col0 = (int)strlen(prompt);
    if (len + 1 > out_cap) len = 0;
    prompt_field(col0, out, len);

    for (;;) {
        unsigned char ascii, scan;

        read_key(&ascii, &scan);
        if (is_resize(ascii, scan)) {
            tx_resize();
            clear_rows(TX_STATUS_ROW, TX_STATUS_ROW, TX_ATTR_TITLE);
            draw_string(TX_STATUS_ROW, 0, prompt, TX_ATTR_TITLE);
            prompt_field(col0, out, len);
            continue;
        }
        if (ascii == TX_KEY_ESC) return WP_FALSE;
        if (ascii == TX_KEY_ENTER) {
            out[len] = '\0';
            return (wp_bool)(len > 0);
        }
        if (ascii == TX_KEY_BACKSPACE) {
            if (len > 0) len--;
        } else if (ascii >= 0x20 && ascii < 0x7F && len + 1 < out_cap) {
            out[len++] = (char)ascii;
        } else {
            continue;
        }
        prompt_field(col0, out, len);
    }
}

/* The status-row prompt, in the shape the shared file flow wants. */
/* A long job's progress (M32, Tools > Translate): the screen drawn
   again, its status line showing g_ctx.busy, and whether Esc was pressed
   since the last look. Other keys pressed meanwhile are dropped: nothing
   should be typed into a document being translated. */
static wp_bool tx_busy_poll(wp_app_ctx *ctx)
{
    u8 ascii, scan;

    (void)ctx;
    redraw_screen();
    while (tcell_key_waiting()) {
        tcell_key(&ascii, &scan);
        if (ascii == 0x1B) return WP_TRUE;
    }
    return WP_FALSE;
}

static wp_bool tx_pick_path(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    char typed[WP_APP_PATH_MAX];
    u32 i, dl;

    /* Save starts from the document's own name, as a file selector does
       (a translation's is the one suggested for it); Open from nothing. */
    typed[0] = '\0';
    if (save && strlen(ctx->doc_path) < sizeof(typed)) strcpy(typed, ctx->doc_path);
    if (!prompt_for_filename(save ? "Save: " : "Open: ", typed, (u32)sizeof(typed))) return WP_FALSE;
    /* A bare name goes in Settings' documents folder, when one is set. */
    dl = (u32)strlen(ctx->settings.docdir);
    for (i = 0; typed[i] != '\0' && typed[i] != '\\' && typed[i] != ':' && typed[i] != '/'; i++) { }
    if (typed[i] == '\0' && dl > 0 && dl + 1 + i + 1 <= cap) {
        strcpy(out, ctx->settings.docdir);
        if (out[dl - 1] != '\\' && out[dl - 1] != ':') strcat(out, "\\");
        strcat(out, typed);
        return WP_TRUE;
    }
    if (strlen(typed) + 1 > cap) return WP_FALSE;
    strcpy(out, typed);
    return WP_TRUE;
}

static const char *g_start_file = NULL;

/* The program's folder, with its separator; empty for the current one. */
static char g_home[128];
static char g_cjk_font_path[144];
static char g_kana_dict_path[144];
static char g_clipart_path[144];

void app_shell_set_home(const char *program)
{
    u32 n = program != NULL ? (u32)strlen(program) : 0;

    while (n > 0 && program[n - 1] != '\\' && program[n - 1] != ':' && program[n - 1] != '/') n--;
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

void app_shell_set_start_file(const char *path)
{
    g_start_file = path;
}

/* The picture cache's naming and counter, defined with Insert Image
   below; saving reads pictures back through imgcache.h. */
static void tx_format_image_cache_path(char *out, u32 counter);
static u32 g_tx_image_cache_counter;

static void do_file_open(void)
{
    /* The whole flow -- the unsaved-changes question, a name from an ex
       command or the prompt, the format by content and name (WordStar,
       RTF, Markdown, plain text; ODT and PDF through the gateway), the
       swap, the remembered name -- is shared (actions.c). The title row
       shows the name (redraw_screen). */
    /* A picture shows here as a one-line marker, but its pixels go to the
       picture cache as on every other machine, so a Save puts it back
       (they were dropped until 2026-12-22, and lost at the next Save). One
       too big for memory -- on DOS no block passes 64 KB -- is left out
       and the rest opens (format_rtf_import.c). */
    wp_image_sink sink;

    wp_image_cache_sink(&sink, tx_format_image_cache_path, &g_tx_image_cache_counter);
    (void)wp_action_file_open(&g_ctx, tx_pick_path, &sink);
}

static void do_file_save(wp_bool save_as)
{
    {   /* pictures read back from the cache, so the file keeps them */
        wp_image_source src;
        wp_image_cache_source(&src, &g_doc);
        (void)wp_action_file_save(&g_ctx, save_as, tx_pick_path, &src);
    }
}

static wp_bool g_tx_offload_init_attempted = WP_FALSE;

static wp_bool ensure_offload(void)
{
    /* offload_retry: Settings changed the link, so connect again. */
    if (!g_tx_offload_init_attempted || g_ctx.offload_retry) {
        g_tx_offload_init_attempted = WP_TRUE;
        g_ctx.offload_retry = WP_FALSE;
        offload_init(wp_settings_offload(&g_ctx)); /* result read back via offload_available() */
    }
    return offload_available();
}

static wp_bool offload_caps_supports(const offload_capabilities *caps, offload_op op)
{
    return (wp_bool)((caps->ops_supported & (1uL << (u32)op)) != 0);
}

static void tx_show_message(const char *msg)
{
    plat_dialog_message(NULL, PLAT_DIALOG_OK, (const u8 *)msg, (u32)strlen(msg), NULL);
}


/* The presenter for tools.h: the same message prompt. */
static void tx_tools_show(wp_app_ctx *ctx, const char *title, const char *msg)
{
    WP_UNUSED(ctx);
    WP_UNUSED(title);
    tx_show_message(msg);
}

/* Insert Image (M15 T15.4): prompt for a source path via the same
   numbered-prompt text entry do_file_open reuses, downconvert it
   through the real OFFLOAD_IMAGE op (do_chat's own CAPS-pre-check
   pattern on Atari/Amiga -- offload_query() + offload_caps_supports()
   BEFORE building a request), cache the returned packed pixel bytes to
   disk, and insert a WP_PARA_IMAGE paragraph at the cursor. DOS is
   pure 80x25 text mode with no addressable graphics at all (see
   docs/dos-platform.md) -- it still performs this exact same real
   round trip as every other backend (it's the only way to honestly
   learn width_px/height_px), it just never reads blob_path's pixel
   bytes back. Unlike the other three backends, display_width_twips/
   height_twips here are NOT derived from the image's real pixel size
   at all -- there is no pixel-proportional rendering to size for, only
   a single bracketed text marker (T15.6, a later phase) printed via
   the SAME plat_draw_text every other line already uses. A generous
   fixed 40-column-wide, one-row-tall box comfortably fits that marker
   regardless of which image was picked. */
#define TX_IMAGE_MAX_FILE_SIZE 65000uL /* wire frame's own WIRE_MAX_PAYLOAD (64K) minus the 6-byte request header */
#define TX_IMAGE_TIMEOUT_MS    60000uL
#define TX_IMAGE_TARGET_COLORS 16u   /* matches the CGA/EGA/VGA nearest-match draw_dos.c already does for text-cell colors -- reused if a future phase ever adds real DOS graphics-mode rendering */
#define TX_IMAGE_TARGET_MAX_W  320u  /* WP_IMAGE_MAX_WIDTH_PX -- the ST low-res ceiling every target clamps against */
#define TX_IMAGE_TARGET_MAX_H  200u
#define TX_IMAGE_MARKER_COLS   40u

static u32 g_tx_image_cache_counter = 0;

/* "C:\WPIMG###.TMP" -- 8.3-safe, counter-suffixed so a second Insert
   Image in one session can't silently overwrite the first image's
   still-referenced pixel cache file underneath it. out must be >= 16
   bytes. Wraps at 1000, a real, accepted session-scope limit. */
static void tx_format_image_cache_path(char *out, u32 counter)
{
    text_sys_image_cache_path(out, counter % 1000u);
}

static void do_insert_image(void)
{
    char path[64];
    plat_file *f;
    u32 size, read_len;
    u8 *req_buf;
    offload_capabilities caps;
    offload_request req;
    offload_response resp;

    if (!g_ctx.doc_loaded) return;
    path[0] = '\0';
    if (!prompt_for_filename("Insert Image: ", path, (u32)sizeof(path))) return;

    /* A drawing (GEM or Windows metafile) or an SVG needs no picture
       gateway (actions.h). Bitmaps still go to the gateway here: a file
       read whole can pass the 64 KB a block may be. */
    if (wp_action_insert_picture_file(&g_ctx, path, NULL)) {
        relayout_document(g_content_width_twips);
        return;
    }
    if (!ensure_offload()) {
        tx_show_message("No offload device available.");
        return;
    }
    if (offload_query(&caps) != WP_OK || !offload_caps_supports(&caps, OFFLOAD_IMAGE)) {
        tx_show_message("This gateway doesn't offer Insert Image.");
        return;
    }

    if (plat_file_open(path, PLAT_FILE_READ, &f) != WP_OK) {
        tx_show_message("Couldn't open that file.");
        return;
    }
    if (plat_file_size(f, &size) != WP_OK || size == 0 || size > TX_IMAGE_MAX_FILE_SIZE) {
        plat_file_close(f);
        tx_show_message("That image file is too large.");
        return;
    }

    req_buf = (u8 *)mem_alloc(size + 6);
    if (req_buf == NULL) { plat_file_close(f); return; }

    req_buf[0] = (u8)TX_IMAGE_TARGET_COLORS;
    req_buf[1] = 0; /* target_flags: color, not grayscale */
    be_write16(req_buf + 2, (u16)TX_IMAGE_TARGET_MAX_W);
    be_write16(req_buf + 4, (u16)TX_IMAGE_TARGET_MAX_H);

    if (plat_file_read(f, req_buf + 6, size, &read_len) != WP_OK) {
        mem_free(req_buf);
        plat_file_close(f);
        return;
    }
    plat_file_close(f);

    req.op = OFFLOAD_IMAGE;
    req.payload = req_buf;
    req.payload_len = read_len + 6;
    req.timeout_ms = (u32)TX_IMAGE_TIMEOUT_MS;

    if (offload_submit(&req, &resp) != WP_OK) {
        mem_free(req_buf);
        tx_show_message("Insert Image failed or timed out.");
        return;
    }
    mem_free(req_buf);

    if (resp.status != OFFLOAD_OK || resp.result_len < 5) {
        offload_response_free(&resp);
        tx_show_message("The gateway couldn't convert that image.");
        return;
    }

    {
        u16 width_px = be_read16(resp.result);
        u16 height_px = be_read16(resp.result + 2);
        u8 palette_count = resp.result[4];
        const u8 *palette = resp.result + 5;
        const u8 *packed_pixels = palette + (u32)palette_count * 3u;
        u32 row_bytes = ((u32)width_px + 1u) / 2u;
        u32 packed_len = row_bytes * (u32)height_px;
        char cache_path[WP_APP_PATH_MAX];
        wp_image_desc desc;
        wp_status st;
        u32 name_start, k;

        if (palette_count < 1 || palette_count > 16 ||
            resp.result_len != 5u + (u32)palette_count * 3u + packed_len) {
            offload_response_free(&resp);
            tx_show_message("The gateway's reply was malformed.");
            return;
        }

        tx_format_image_cache_path(cache_path, g_tx_image_cache_counter);

        if (plat_file_open(cache_path, PLAT_FILE_WRITE, &f) != WP_OK) {
            offload_response_free(&resp);
            tx_show_message("Couldn't write the image cache file.");
            return;
        }
        st = plat_file_write(f, packed_pixels, packed_len);
        plat_file_close(f);
        if (st != WP_OK) {
            offload_response_free(&resp);
            tx_show_message("Couldn't write the image cache file.");
            return;
        }
        g_tx_image_cache_counter++;

        memset(&desc, 0, sizeof(desc));
        memset(&desc, 0, sizeof(desc));   /* no field left unset, now or later */
        desc.width_px = (i32)width_px;
        desc.height_px = (i32)height_px;
        desc.display_width_twips = tcell_col_to_twips((i32)TX_IMAGE_MARKER_COLS);
        desc.display_height_twips = tcell_row_to_twips(1);
        desc.palette_count = palette_count;
        memcpy(desc.palette, palette, (u32)palette_count * 3u);
        if (wp_strpool_append(&g_doc.strings, (const u8 *)cache_path,
                               (u32)strlen(cache_path), &desc.blob_path) != WP_OK) {
            offload_response_free(&resp);
            return;
        }

        /* path's own final '\' marks where the bare filename starts --
           same convention DOS 8.3 paths always use. */
        name_start = 0;
        for (k = 0; path[k] != '\0'; k++) {
            if (path[k] == '\\') name_start = k + 1;
        }
        if (path[name_start] != '\0') {
            wp_strpool_append(&g_doc.strings, (const u8 *)(path + name_start),
                               (u32)strlen(path + name_start), &desc.source_name);
        }
        offload_response_free(&resp);

        if (wp_edit_insert_image(&g_doc, &g_journal, (*wp_keymap_cursor(&g_ctx)), &desc) != WP_OK) {
            tx_show_message("Couldn't insert that image.");
            return;
        }
        relayout_document(g_content_width_twips);
    }
}

/* The five backend-supplied (handler == NULL in g_wp_actions) actions
   actually reachable by keyboard shortcut -- mirrors platform/atari/
   app_shell.c's own invoke_backend_action exactly (same shape; every
   other Tools/Help action has shortcut_ascii == 0, menu-only on every
   backend, and DOS has no menu -- see docs/dos-platform.md. Insert
   Image (M15) is real Ctrl+G, not menu-only, for exactly that reason:
   it's the only way DOS could ever reach it at all). */
/* Defined just below, next to the F1 path. Forward-declared so the Help
   arm can sit in invoke_backend_action without reshuffling the file. */
static void open_help_node(const char *node_name, u32 node_name_len);

static void invoke_backend_action(wp_action_id id)
{
    /* DOS has no menu bar, so nothing dispatches a Help action here
       today -- F1 calls open_help_node directly and none of the
       WP_ACT_HELP_* entries carries a shortcut byte. Wired anyway, and
       through the same shared node mapping the other three backends
       use, so that a keymap scheme emitting one of these actions works
       here instead of silently doing nothing. */
    {
        u32 node_len = 0;
        const char *node = wp_action_help_node(id, &node_len);

        if (node != NULL) {
            open_help_node(node, node_len);
            return;
        }
    }

    switch (id) {
    case WP_ACT_FILE_OPEN:         do_file_open(); break;
    case WP_ACT_FILE_SAVE:         do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_SAVE_AS:      do_file_save(WP_TRUE); break;
    case WP_ACT_FILE_SAVE_TO_PI:   g_ctx.to_pi = WP_TRUE; do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_OPEN_FROM_PI: g_ctx.from_pi = WP_TRUE; do_file_open(); break;
    case WP_ACT_TOOLS_INSERTIMAGE: do_insert_image(); break;
    /* The four checks are the portable ones (tools.h); this shell adds
       the link, the dictionary's path and the message prompt. */
    case WP_ACT_TOOLS_SPELLCHECK: {
        char dict[WP_APP_PATH_MAX];   /* Settings' dictionary folder, or C:\ */
        if (!wp_settings_data_file(&g_ctx, "WPSPELL.DIC", dict, (u32)sizeof(dict))) strcpy(dict, text_sys_path(TEXT_SYS_SPELL_DICT));
        (void)wp_tools_spell_check(&g_ctx, dict, tx_tools_show);
        break;
    }
    case WP_ACT_TOOLS_THESAURUS:    (void)ensure_offload(); (void)wp_tools_thesaurus(&g_ctx, tx_tools_show); break;
    case WP_ACT_TOOLS_GRAMMARCHECK: (void)ensure_offload(); (void)wp_tools_grammar_check(&g_ctx, tx_tools_show); break;
    case WP_ACT_TOOLS_CHAT:         (void)ensure_offload(); (void)wp_tools_chat(&g_ctx, tx_tools_show); break;
    case WP_ACT_TOOLS_DICTATE:
        if (!ensure_offload()) {
            tx_show_message("No offload device available.");
        } else {
            (void)wp_action_dictate(&g_ctx);
        }
        break;
    default: break;
    }
}

static void invoke_action(wp_action_id id)
{
    const wp_action *act = wp_action_find(id);

    /* wp_action_find returns NULL for an out-of-range id, and id reaches
       us as a plain u8 out of wp_keymap_outcome -- so a stale or garbage
       action_id from any scheme would crash here rather than no-op. */
    if (act == NULL) return;

    if (act->handler != NULL) {
        act->handler(&g_ctx);
    } else {
        invoke_backend_action(id);
    }
}

/* -- The menus, while they are up ----------------------------------- */

/* The screen under the menus, kept while they are up and put back as
   each one moves or closes: every cell, character and attribute. */
static void tx_screen_keep(void)
{
    tcell_keep(0, 0, TX_SCREEN_ROWS);
}

static void tx_screen_back(void)
{
    tcell_back(0, 0, TX_SCREEN_ROWS);
}

/* The open menu: a single-line box (code page 437's box drawing, which
   every PC's character ROM has), its items, the lit one inverted, each
   item's key at the right, and a rule over Exit. */
static void tx_draw_dropdown(void)
{
    const wp_menubar_title *ti = &g_menubar.titles[g_menubar.title];
    wp_menubar_box box;
    int r, c, right, bottom;
    u32 i;

    wp_menubar_box_of(&g_menubar, g_menubar.title, tx_menu_hint, TX_SCREEN_COLS, &box);
    right = box.col + box.width - 1;
    bottom = box.row + box.height - 1;
    for (r = box.row; r <= bottom; r++) {
        for (c = box.col; c <= right; c++) {
            unsigned char ch = ' ';

            if (r == box.row || r == bottom) {
                ch = c == box.col ? (r == box.row ? 0xDA : 0xC0) :
                     c == right   ? (r == box.row ? 0xBF : 0xD9) : 0xC4;
            } else if (c == box.col || c == right) {
                ch = 0xB3;
            }
            put_char(r, c, (char)ch, TX_ATTR_TITLE);
        }
    }
    for (i = 0; i < ti->count; i++) {
        const wp_menubar_item *it = &g_menubar.items[ti->first + i];
        int row = (int)wp_menubar_item_row(&g_menubar, g_menubar.title, i, &box);
        wp_bool lit = (wp_bool)(g_menubar.mode == (u8)WP_MENUBAR_OPEN && g_menubar.item == i);
        unsigned char a = lit ? TX_ATTR_LIT : TX_ATTR_TITLE;
        const char *hint = tx_menu_hint((wp_action_id)it->action);

        if (it->rule_before) {
            put_char(row - 1, box.col, (char)0xC3, TX_ATTR_TITLE);
            for (c = box.col + 1; c < right; c++) put_char(row - 1, c, (char)0xC4, TX_ATTR_TITLE);
            put_char(row - 1, right, (char)0xB4, TX_ATTR_TITLE);
        }
        put_char(row, box.col + 1, ' ', a);
        tx_draw_label(row, box.col + 2, box.width - 3, it->label, it->letter, a,
                       lit ? TX_ATTR_LIT_LETTER : TX_ATTR_LETTER);
        if (hint != NULL && hint[0] != '\0') draw_string(row, box.hint_col, hint, a);
    }
}

/* Alt pressed and let go with nothing in between lights the bar, as in
   Edit. The BIOS gives no key for Alt alone, so the idle loop watches
   the shift state; any key or click while it is held cancels it. */
static wp_bool g_alt_down = WP_FALSE;
static wp_bool g_alt_alone = WP_FALSE;

static wp_bool tx_alt_tapped(void)
{
    if (get_shift_status() & 0x08) {
        if (!g_alt_down) {
            g_alt_down = WP_TRUE;
            g_alt_alone = WP_TRUE;
        }
        return WP_FALSE;
    }
    if (g_alt_down) {
        wp_bool tapped = g_alt_alone;

        g_alt_down = WP_FALSE;
        g_alt_alone = WP_FALSE;
        return tapped;
    }
    return WP_FALSE;
}

/* The script keyboard's chords, MS-DOS's own for its Greek and Russian
   keyboards (KEYB GK, RU): Alt+Right Shift for the chosen script,
   Alt+Left Shift for Latin
   (keymap.h). Shift keys alone, so watched from the idle loop like Alt
   above; Alt held with a Shift is the chord, never a tap that lights
   the bar. WP_TRUE when it switched. */
static wp_bool tx_kbd_chord(void)
{
    static u8 last = 0;
    u8 s = get_shift_status();
    u8 now = (u8)(((s & 0x08) ? WP_CHORD_ALT : 0) |
                  ((s & 0x02) ? WP_CHORD_LSHIFT : 0) |
                  ((s & 0x01) ? WP_CHORD_RSHIFT : 0));
    int to = wp_keymap_kbd_chord(&last, now);

    if ((s & 0x08) && (s & 0x03)) g_alt_alone = WP_FALSE;
    if ((to == WP_CHORD_TO_SCRIPT && !g_ctx.kbd.on) ||
        (to == WP_CHORD_TO_LATIN && g_ctx.kbd.on)) {
        invoke_action(WP_ACT_TOOLS_KBD_SWITCH);
        return WP_TRUE;
    }
    return WP_FALSE;
}

/* The letter of an Alt+letter key, which the BIOS reports by its scan
   code alone (no character): the three letter rows of a PC keyboard. */
static u8 tx_alt_letter(u8 scan)
{
    static const char row_q[] = "QWERTYUIOP";
    static const char row_a[] = "ASDFGHJKL";
    static const char row_z[] = "ZXCVBNM";

    if (scan >= 0x10 && scan <= 0x19) return (u8)row_q[scan - 0x10];
    if (scan >= 0x1E && scan <= 0x26) return (u8)row_a[scan - 0x1E];
    if (scan >= 0x2C && scan <= 0x32) return (u8)row_z[scan - 0x2C];
    return 0;
}

/* Without a document, only what makes or finds one, Help, Settings and
   Exit mean anything -- the same few the keyboard path lets through. */
static wp_bool tx_menu_action_ok(wp_action_id id)
{
    if (g_ctx.doc_loaded) return WP_TRUE;
    return (wp_bool)(id == WP_ACT_FILE_QUIT || id == WP_ACT_FILE_OPEN ||
                     id == WP_ACT_FILE_SETTINGS || wp_action_help_node(id, NULL) != NULL);
}

/* The menus, from the bar lit (Alt, F10) or a menu open (Alt+letter, a
   click on a title), until something is chosen or they are left; then
   the screen as it was, and the choice run. WP_TRUE to quit. */
static wp_bool tx_menu_run(void)
{
    u8 chosen = 0xFF;

    /* The driver counts hides and shows: every hide here is matched, or
       the pointer stays gone after the menus close. Hidden while the
       screen is kept, so its block is not kept with it. */
    tcell_mouse_show(WP_FALSE);
    tx_screen_keep();
    tcell_mouse_show(WP_TRUE);
    /* Entered by Alt+letter, Alt is still down: letting it go is not a tap. */
    g_alt_down = (wp_bool)((get_shift_status() & 0x08) != 0);
    g_alt_alone = WP_FALSE;
    while (g_menubar.mode != (u8)WP_MENUBAR_CLOSED) {
        int col, row;

        tcell_mouse_show(WP_FALSE);
        tx_screen_back();
        tx_draw_menubar();
        if (g_menubar.mode == (u8)WP_MENUBAR_OPEN) tx_draw_dropdown();
        move_cursor(TX_SCREEN_ROWS, 0);          /* off the screen while the menus are up */
        tcell_mouse_show(WP_TRUE);
        for (;;) {
            if (key_waiting()) {
                unsigned char ascii, scan;
                u8 shift;
                wp_key_event ev;

                read_key(&ascii, &scan);
                g_alt_alone = WP_FALSE;
                shift = get_shift_status();
                if (is_resize(ascii, scan)) {      /* the menus close; the screen is drawn anew */
                    tx_resize();
                    wp_menubar_close(&g_menubar);
                    break;
                }
                if (ascii == 0 && scan == 0x44) {  /* F10 again: leave */
                    wp_menubar_close(&g_menubar);
                    break;
                }
                ev = tx_translate_key(ascii, scan, shift);
                if (ascii == 0 && (shift & 0x08)) {
                    u8 l = tx_alt_letter(scan);
                    if (l != 0) ev.codepoint = l;
                }
                {
                    wp_menubar_outcome o = wp_menubar_feed(&g_menubar, ev);
                    if (o.result == (u8)WP_MENUBAR_CHOSEN) chosen = o.action;
                }
                break;
            }
            if (tcell_mouse_pressed(&col, &row)) {
                g_alt_alone = WP_FALSE;
                if (row == TX_TITLE_ROW) {
                    i32 t = wp_menubar_title_at(&g_menubar, (u32)col);
                    if (t < 0 || (g_menubar.mode == (u8)WP_MENUBAR_OPEN && g_menubar.title == (u8)t)) {
                        wp_menubar_close(&g_menubar);
                    } else {
                        wp_menubar_open(&g_menubar, (u32)t);
                    }
                } else if (g_menubar.mode == (u8)WP_MENUBAR_OPEN) {
                    wp_menubar_box box;
                    i32 i;

                    wp_menubar_box_of(&g_menubar, g_menubar.title, tx_menu_hint, TX_SCREEN_COLS, &box);
                    i = wp_menubar_item_at(&g_menubar, g_menubar.title, &box, (u32)col, (u32)row);
                    if (i >= 0) {
                        chosen = g_menubar.items[g_menubar.titles[g_menubar.title].first + (u32)i].action;
                        wp_menubar_close(&g_menubar);
                    } else if (col < box.col || col >= box.col + box.width ||
                               row < box.row || row >= box.row + box.height) {
                        wp_menubar_close(&g_menubar);   /* outside: leave */
                    }
                } else {
                    wp_menubar_close(&g_menubar);
                }
                break;
            }
            if (tx_alt_tapped()) {                /* Alt again: leave */
                wp_menubar_close(&g_menubar);
                break;
            }
            tcell_idle();
        }
    }
    tcell_mouse_show(WP_FALSE);
    tx_screen_back();
    tcell_mouse_show(WP_TRUE);
    if (chosen != 0xFF && tx_menu_action_ok((wp_action_id)chosen)) {
        invoke_action((wp_action_id)chosen);
        return g_ctx.quit_requested;
    }
    return WP_FALSE;
}

/* Opens the help viewer at the named node (falling back to node 0) --
   mirrors platform/atari/app_shell.c's own open_help_node exactly. */
/* The manual is parsed when Help opens and freed when it closes. Held
   for the whole session it was ~40 KB of a 640 KB machine's heap, and on
   one with 527 KB free that was the difference between the document
   showing and a blank page (T20.9). */
#ifdef TEXT_SYS_HELP_FILE
/* The manual's text, read from TEXT_SYS_HELP_FILE; the parsed document
   points into it, so it lives as long as that does. */
static u8 *g_help_src = NULL;

static wp_status help_source(const u8 **src, u32 *len)
{
    plat_file *f;
    u32 size = 0, got = 0;
    wp_status st;

    if (plat_file_open(TEXT_SYS_HELP_FILE, PLAT_FILE_READ, &f) != WP_OK) return WP_ERR;
    if (plat_file_size(f, &size) != WP_OK || size == 0 || (g_help_src = (u8 *)mem_alloc(size)) == NULL) {
        plat_file_close(f);
        return size == 0 ? WP_ERR : WP_NOMEM;
    }
    st = plat_file_read(f, g_help_src, size, &got);
    plat_file_close(f);
    if (st != WP_OK) {
        mem_free(g_help_src);
        g_help_src = NULL;
        return WP_ERR;
    }
    *src = g_help_src;
    *len = got;
    return WP_OK;
}

static void help_source_free(void)
{
    if (g_help_src != NULL) mem_free(g_help_src);
    g_help_src = NULL;
}
#else
static wp_status help_source(const u8 **src, u32 *len)
{
    *src = g_help_source_retrowp;
    *len = (u32)g_help_source_retrowp_len;
    return WP_OK;
}

static void help_source_free(void) {}
#endif

static wp_bool help_doc_ensure(void)
{
    const u8 *src = NULL;
    u32 len = 0;
    wp_status st;

    if (g_help_doc_loaded) return WP_TRUE;
    st = help_source(&src, &len);
    if (st == WP_OK) st = wp_help_doc_parse(src, len, &g_help_doc);
    g_help_doc_loaded = (wp_bool)(st == WP_OK);
    if (!g_help_doc_loaded) {
        help_source_free();
#ifdef TEXT_SYS_HELP_FILE
        if (st == WP_ERR) { tx_show_message(TEXT_SYS_HELP_MISSING); return WP_FALSE; }
#endif
        tx_show_message("Not enough memory to open Help.");
    }
    return g_help_doc_loaded;
}

static void help_doc_release(void)
{
    if (!g_help_doc_loaded) return;
    wp_help_doc_free(&g_help_doc);
    help_source_free();
    g_help_doc_loaded = WP_FALSE;
}

static void open_help_node(const char *node_name, u32 node_name_len)
{
    if (!help_doc_ensure()) return;
    {
        u32 node = wp_help_doc_find_node(&g_help_doc, (const u8 *)node_name, node_name_len);
        wp_help_view_init(&g_help_view, &g_help_doc, (node != WP_HELP_NODE_NONE) ? node : 0);
    }
    g_help_active = WP_TRUE;
}

/* The real input surface: BIOS scan+ASCII+shift -> wp_key_event ->
   wp_keymap_feed_key (vi-mode/WordStar/Emacs/WordPerfect/MS Word, zero
   scheme-side changes) -> invoke_action for WP_KEYMAP_RESULT_ACTION.
   F1 opens Help from any state (no menu path, matching every other
   backend's identical choice); while Help is active every key goes to
   wp_help_view_feed_key instead. Returns WP_TRUE if the app should
   quit. */
/* A left click on a document row: the caret goes to the nearest
   character boundary (wp_viewport_hit_test, in columns here, the way
   the caret column is counted); with Shift held it extends the
   selection there instead. */
/* The column conversions in the viewport's own i32 -> i32 shape (int is
   16 bits under this compiler, so the shell's int-returning helper
   cannot be passed as is). */
static i32 tx_cols_to_twips_conv(i32 cols)
{
    return tcell_col_to_twips(cols);
}

static i32 tx_twips_to_cols_conv(i32 twips)
{
    return (i32)tcell_twips_to_col(twips);
}

/* A press on the ruler: follow the mouse (function 3, the button's
   state now) while the left button is down, rewriting the ruler row
   with the marker where it would go, and apply it on release
   (rulerbar.h). A quick click is already released by the time this
   looks, and is the click it always was. */
static void tx_ruler_drag(const wp_rulerbar *rb, int col, int row)
{
    wp_rulerbar_drag d;
    plat_window *win;
    plat_gc *gc;
    plat_font *font;
    int lc = col, lr = row;

    if (!wp_rulerbar_drag_begin(rb, &g_ctx, (i32)col, (i32)row, &d)) return;
    if (plat_window_create((const u8 *)"", 0, 0, 0, &win) == WP_OK) {
        plat_window_get_gc(win, &gc);
        if (plat_font_open((const u8 *)"", 0, 240, 0, &font) == WP_OK) {
            for (;;) {
                int c, r;
                if (!tcell_mouse_held(&c, &r)) break;
                if (c != lc || r != lr) {
                    lc = c;
                    lr = r;
                    if (wp_rulerbar_drag_move(rb, &d, (i32)c, (i32)r)) {
                        tcell_mouse_show(WP_FALSE);
                        wp_rulerbar_paint_scale(gc, font, 0, rb, &g_ctx, &d);
                        tcell_mouse_show(WP_TRUE);
                    }
                }
                tcell_idle();
            }
            plat_font_close(font);
        }
        plat_window_destroy(win);
    }
    (void)wp_rulerbar_drag_end(&g_ctx, &d);
}

static void tx_click(int col, int row)
{
    wp_pos pos;

    if (!g_ctx.doc_loaded || g_help_active) return;

    /* The ruler bar: a button runs its action as its shortcut would, a
       press on the ruler drags a marker or clicks a tab stop in or out. */
    if (row == TX_BAR_ROW || row == TX_RULER_ROW) {
        wp_rulerbar rb;
        wp_rulerbar_hit hit;

        tx_rulerbar(&rb);
        if (!wp_rulerbar_hit_test(&rb, (i32)col, (i32)row, &hit)) return;
        if (hit.kind == (u8)WP_RULERBAR_BUTTON) invoke_action(hit.action);
        else if (hit.kind == (u8)WP_RULERBAR_RULER) tx_ruler_drag(&rb, col, row);
        return;
    }
    if (row < TX_DOC_TOP_ROW || row > TX_DOC_BOTTOM_ROW) return;
    if (!wp_viewport_hit_test(&g_ctx.view, &g_doc, g_content_width_twips,
                              (i32)col, (i32)(row - TX_DOC_TOP_ROW),
                              tx_cols_to_twips_conv, tx_twips_to_cols_conv, &pos)) return;
    wp_keymap_click(&g_ctx, pos, (wp_bool)((get_shift_status() & 0x03) != 0));
}

#ifdef TEXT_SYS_ESC_IS_ALT
/* A terminal with no Alt key (a VT100, a serial console) still reaches
   WordPerfect's Alt chords: Esc, then the key, is Alt with it -- Esc F
   the File menu, Esc = the menu bar, Esc F4 Block. Only under
   WordPerfect, which gives Esc nothing to do outside its prompts; vi and
   the dialogs keep it. *ascii, *scan and *shift become the chord; WP_FALSE
   when the second key was Esc again (nothing) or the screen's size. */
static wp_bool tx_esc_prefix(u8 *ascii, u8 *scan, u8 *shift)
{
    static const char hint[] = "Esc: the next key is Alt with it (Esc again cancels)";
    u32 i;

    for (i = 0; hint[i] != '\0' && (int)i < TX_SCREEN_COLS; i++) {
        tcell_put(TX_STATUS_ROW, (int)i, (u8)hint[i], 0x70);
    }
    for (; (int)i < TX_SCREEN_COLS; i++) tcell_put(TX_STATUS_ROW, (int)i, ' ', 0x70);
    read_key(ascii, scan);
    redraw_screen();                         /* the hint goes before a menu opens over it */
    if (is_resize(*ascii, *scan)) {
        tx_resize();
        return WP_FALSE;
    }
    if (*scan == 0x01) return WP_FALSE;
    if (*ascii == 0 && *scan >= 0x3B && *scan <= 0x44) *scan = (u8)(*scan + 0x2D);  /* Alt+F1.. */
    if (*ascii >= 0x20) *ascii = 0;          /* Alt+letter brings the scan code alone */
    *shift = (u8)(get_shift_status() | 0x08);
    return WP_TRUE;
}
#endif

static wp_bool tx_dispatch_key(void)
{
    unsigned char ascii, scan;
    u8 shift;
    wp_key_event ev;
    wp_keymap_outcome outcome;

    read_key(&ascii, &scan);
    if (is_resize(ascii, scan)) {         /* repainted by the main loop, to the new size */
        tx_resize();
        return WP_FALSE;
    }
    shift = get_shift_status();
#ifdef TEXT_SYS_ESC_IS_ALT
    if (ascii == 27 && scan == 0x01 && !g_help_active &&
        g_ctx.keymap_id == (u8)WP_KEYMAP_WORDPERFECT &&
        g_ctx.km.wp5.prompt_stage == (u8)WP_WP_PROMPT_NONE) {
        if (!tx_esc_prefix(&ascii, &scan, &shift)) return WP_FALSE;
    }
#endif
    ev = tx_translate_key(ascii, scan, shift);
    g_alt_alone = WP_FALSE;               /* Alt held for a key: not a tap */

    /* The menu bar: Alt+a title's letter opens that menu, F10 lights the
       bar -- unless the scheme has F10 for itself (WordPerfect's Save),
       when Alt alone does. Before the Alt+letter shortcuts below, which
       give way to it. */
    if (!g_help_active && ascii == 0) {
        if (shift & 0x08) {
            u8 l = tx_alt_letter(scan);
            if (l != 0 && wp_menubar_open_letter(&g_menubar, l)) return tx_menu_run();
        } else if (scan == 0x44 && !wp_keymap_claims_f10((wp_keymap_id)g_ctx.keymap_id)) {
            wp_menubar_toggle(&g_menubar);
            return tx_menu_run();
        }
        /* Alt+=, WordPerfect 5.1's own key for its menu bar: the BIOS
           gives it a code of its own, a terminal Esc and '='. */
        if (scan == 0x83 || (scan == 0x0D && (shift & 0x08))) {
            wp_menubar_toggle(&g_menubar);
            return tx_menu_run();
        }
    }

    /* Shift+F7 is Print, as in WordPerfect for DOS -- the print key a DOS
       writer reaches for, and one DOS itself never claims, where Ctrl+P
       is DOS's own printer-echo toggle on every other program. No keymap
       here binds a shifted function key. */
    if (!g_help_active && ascii == 0 && scan == 0x5A) {
        if (g_ctx.doc_loaded) (void)wp_action_file_print(&g_ctx);
        return WP_FALSE;
    }
    /* Alt+R is Borders (rules and boxes): its button does not fit DOS's
       eighty columns. An Alt+letter reaches us as scan code alone, which
       no keymap here reads; R is not one of Emacs's meta keys (b, f, d,
       w, <, >, {, }, %), should Alt ever be wired to meta. */
    if (!g_help_active && ascii == 0 && (shift & 0x08) &&
        (scan == 0x13 || scan == 0x25 || scan == 0x32 || scan == 0x17 ||
         scan == 0x15 || scan == 0x31 || scan == 0x26)) {
        /* Alt+K, Insert Clipart; Alt+M, Mail Merge; Alt+I, Insert Field;
           Alt+Y, Define Style; Alt+N, Insert Footnote; Alt+L, Columns --
           keys from before the menu bar, kept because they are quicker
           than a menu and no title's letter is one of them (none is an
           Emacs meta key either). Table (Alt+T), Envelope (Alt+E),
           Settings (Alt+O) and Style... (Alt+S) gave theirs up to the
           Tools, Edit, Format and Style menus' letters, and are on menus. */
        const wp_action *act = wp_action_find(scan == 0x13 ? WP_ACT_FORMAT_BORDERS :
                                              scan == 0x32 ? WP_ACT_FILE_MERGE :
                                              scan == 0x17 ? WP_ACT_TOOLS_INSERTFIELD :
                                              scan == 0x15 ? WP_ACT_FORMAT_DEFINESTYLE :
                                              scan == 0x31 ? WP_ACT_TOOLS_INSERTFOOTNOTE :
                                              scan == 0x26 ? WP_ACT_FORMAT_COLUMNS : WP_ACT_TOOLS_INSERTCLIPART);
        if (g_ctx.doc_loaded && act != NULL && act->handler != NULL) {
            (void)act->handler(&g_ctx);
            redraw_screen();
        }
        return WP_FALSE;
    }

    if (g_help_active) {
        if (wp_help_view_feed_key(&g_help_view, ev)) {
            g_help_active = WP_FALSE;
            help_doc_release();
        }
        return WP_FALSE;
    }
    /* No 68k Mac or PC keyboard here has a dedicated HELP key, but the
       portable event exists and costs nothing to honour -- an Apple
       Extended Keyboard II or a future backend may well produce one. */
    if (ev.special == (u16)WP_KEY_HELP) {
        open_help_node("Main", 4);
        return WP_FALSE;
    }
    /* F1 only means Help when the active scheme does not bind it -- under
       WordPerfect it is Undelete, and swallowing it here is what made
       that unreachable on every backend. */
    if (ev.special == (u16)WP_KEY_F1 &&
        !wp_keymap_claims_f1((wp_keymap_id)g_ctx.keymap_id)) {
        open_help_node("Main", 4);
        return WP_FALSE;
    }
    /* There Help is F3, as it was in WordPerfect 5.1, which this
       scheme leaves free. */
    if (ev.special == (u16)WP_KEY_F3 && ev.mods == 0 &&
        wp_keymap_help_fkey((wp_keymap_id)g_ctx.keymap_id) == 3) {
        open_help_node("Main", 4);
        return WP_FALSE;
    }

    if (!g_ctx.doc_loaded) {
        /* With no document there is nothing for the keymap to edit, and
           feeding it would work on a document that isn't there -- which
           is why this gate exists. But it used to swallow EVERY key, and
           set_document_from_text() returns early WITHOUT setting
           doc_loaded when format_txt_import fails. A failed startup
           import therefore left the app in a state where only F1 did
           anything at all: no way to open a file, and -- since DOS has
           no menu bar to fall back on -- no way to quit either, short of
           killing the machine. Resolve the two actions that genuinely
           don't need a document straight from the shortcut table,
           bypassing the keymap entirely. */
        const wp_action *esc = wp_action_find_by_shortcut(ascii);

        if (esc != NULL && esc->id == WP_ACT_FILE_QUIT) return WP_TRUE;
        if (esc != NULL && esc->id == WP_ACT_FILE_OPEN) do_file_open();
        return WP_FALSE;
    }

    {
        wp_pos before = *wp_keymap_cursor(&g_ctx);
        outcome = wp_keymap_feed_key(&g_ctx, ev, ascii);
        wp_action_after_key(&g_ctx, before, outcome.inserted_char);
    }

    switch ((wp_keymap_result_kind)outcome.kind) {
    case WP_KEYMAP_RESULT_QUIT:
        /* A scheme's quit (vi :q, ^KQ, C-x C-c ...) asks the same
           unsaved-changes question File > Quit does. */
        wp_action_request_quit(&g_ctx);
        return g_ctx.quit_requested;
    case WP_KEYMAP_RESULT_SAVE_QUIT:
        do_file_save(WP_FALSE);
        wp_action_request_quit_after_save(&g_ctx);
        return g_ctx.quit_requested;
    case WP_KEYMAP_RESULT_ACTION:
        /* T172: an ex command may have named a file (":w foo", ":e foo").
           invoke_action carries no payload -- a menu pick has nothing to
           say beyond "the user chose Open" -- so the name is parked here
           and collected by do_file_open/do_file_save below. Set on every
           ACTION outcome, not just the file ones: the helper ignores an
           empty name, and take_ always clears, so a name can never leak
           into a later unrelated File > Open. */
        wp_keymap_set_pending_path(outcome.path, (u32)outcome.path_len);
        invoke_action((wp_action_id)outcome.action_id);
        /* The flag, not the action id: Quit sets it only if the writer
           did not cancel the unsaved-changes question. Returning WP_TRUE
           for the id alone quit even after "Cancel". */
        return g_ctx.quit_requested;
    case WP_KEYMAP_RESULT_NONE:
    case WP_KEYMAP_RESULT_BEEP:
    default:
        return WP_FALSE;
    }
}

/* ------------------------------------------------------------------
   CI hook (T169) -- identical contract to platform/atari/app_shell.c's
   atari_ci_* pair, see that file's comment for why the marker carries a
   heartbeat COUNT rather than being a one-shot "alive" file: a count
   the host can watch advance proves the app is still scheduling and
   still reading the keyboard, which no amount of emulator-log grepping
   can, and DOSBox reports a wedged guest even less than Hatari does.

   Inert unless the trigger file exists, so a real user's run never
   touches the disk for this. 8.3 names throughout. */

static wp_bool g_tx_ci_active = WP_FALSE;
static u32     g_tx_ci_events = 0;

static wp_bool tx_ci_mode(void)
{
    plat_file *f;

    if (plat_file_open(text_sys_path(TEXT_SYS_CI_TRIGGER), PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    plat_file_close(f);
    return WP_TRUE;
}

/* No sprintf, matching this file's own existing tx_append_decimal /
   statusline.c discipline. */
static u32 tx_ci_decimal(char *out, u32 cap, u32 v)
{
    char rev[12];
    u32 rlen = 0, len = 0, i;

    if (v == 0) { if (cap > 0) out[len++] = '0'; return len; }
    while (v > 0 && rlen < (u32)sizeof(rev)) { rev[rlen++] = (char)('0' + (v % 10)); v /= 10; }
    for (i = 0; i < rlen && len < cap; i++) out[len++] = rev[rlen - 1 - i];
    return len;
}

/* Marker payload is "<events> <painted_fragments>\n" -- two numbers, so
   the host can require BOTH that the app is still processing events and
   that its paint loop actually put document text on screen. */
static void tx_ci_write_alive(void)
{
    char buf[16];
    u32 len;
    plat_file *f;

    if (plat_file_open(text_sys_path(TEXT_SYS_CI_ALIVE), PLAT_FILE_WRITE, &f) != WP_OK) return;
    len = tx_ci_decimal(buf, (u32)sizeof(buf), g_tx_ci_events);
    plat_file_write(f, (const u8 *)buf, len);
    plat_file_write(f, (const u8 *)" ", 1);
    len = tx_ci_decimal(buf, (u32)sizeof(buf), g_tx_painted_frags);
    plat_file_write(f, (const u8 *)buf, len);
    plat_file_write(f, (const u8 *)"\n", 1);
    {   /* what the document holds, for the gates (cisummary.h) */
        char sum[96];
        u32 n = wp_ci_doc_summary(&g_doc, sum, (u32)sizeof(sum));
        plat_file_write(f, (const u8 *)sum, n);
    }
#ifdef TEXT_SYS_HEAP_REPORT
    {   /* "heap free=N largest=N": M31's measure (text_sys.h) */
        u32 fr, lg;
        text_sys_heap(&fr, &lg);
        plat_file_write(f, (const u8 *)"heap free=", 10);
        len = tx_ci_decimal(buf, (u32)sizeof(buf), fr);
        plat_file_write(f, (const u8 *)buf, len);
        plat_file_write(f, (const u8 *)" largest=", 9);
        len = tx_ci_decimal(buf, (u32)sizeof(buf), lg);
        plat_file_write(f, (const u8 *)buf, len);
        plat_file_write(f, (const u8 *)"\n", 1);
    }
#endif
    plat_file_close(f);
}

void app_shell_run(void)
{
    wp_bool quit = WP_FALSE;

    text_sys_open();
    g_tx_cols = tcell_cols();
    g_tx_rows = tcell_rows();

    {
        wp_config cfg;

        wp_config_load(text_sys_path(TEXT_SYS_CONFIG), &cfg);
        /* With no keymap= line, DOS starts in WordStar's keys, the word
           processor of the machine (docs/keymaps-native.md); keymap=vim
           and the rest still choose. */
        if (!cfg.keymap_set) cfg.keymap_id = (u8)TEXT_SYS_KEYMAP;
        wp_app_ctx_init(&g_ctx, (wp_keymap_id)cfg.keymap_id, &g_doc, &g_journal);
        g_ctx.keep_open = WP_TRUE;   /* New and Open keep the document they find (docs.h) */
        {   /* a parked document's recovery copy, and a translation's save, keep their pictures */
            static wp_image_source img_src;
            wp_image_cache_source(&img_src, &g_doc);
            g_ctx.image_source = &img_src;
        }
        g_ctx.ensure_offload = ensure_offload; /* ODT/PDF in the shared file flow */
        /* The bundled clipart, beside the program (a package puts the
           program and its files in one folder: dist/unix). */
        home_file(TEXT_SYS_CLIPART, g_clipart_path, sizeof(g_clipart_path));
        g_ctx.clipart_dir = g_clipart_path;
        g_ctx.pick_path = tx_pick_path;   /* Mail Merge asks for its data file so */
        g_ctx.busy_poll = tx_busy_poll;   /* Translate's progress and Esc (M32) */
        /* DOS's printer device, LPT1 unless MODE says otherwise; a
           printer on a PC takes the PC's own character set. */
        g_ctx.printer_path = TEXT_SYS_PRINTER;
        g_ctx.printer_codepage = TEXT_SYS_PRINTER_CODEPAGE;
        g_ctx.printer_ready = text_sys_printer_ready;
        /* Its language and two-sided printing, chosen in File > Print and
           kept in the config, as a DOS word processor's printer selection. */
        g_ctx.printer_driver = cfg.printer_driver;
        g_ctx.printer_sides = cfg.printer_sides;
        g_ctx.printer_choosable = WP_TRUE;
        g_ctx.config_path = text_sys_path(TEXT_SYS_CONFIG);
        /* Settings (settings.h): the writer's, over this machine's own. */
        g_ctx.recovery_default = text_sys_path(TEXT_SYS_RECOVERY);
        g_ctx.offload_default = TEXT_SYS_OFFLOAD_ENDPOINT;
        g_ctx.machine_default = TEXT_SYS_MACHINE;
        g_ctx.clipart_default = g_clipart_path;
        /* Beside the program, which DOS 3 and later name in argv[0]. */
        home_file("WPCJK.FNT", g_cjk_font_path, sizeof(g_cjk_font_path));
        home_file("WPSKK.DIC", g_kana_dict_path, sizeof(g_kana_dict_path));
        g_ctx.cjk_font_default = g_cjk_font_path;   /* retroplat wideglyph.h */
        g_ctx.kana_dict_default = g_kana_dict_path; /* kanadict.h */
        g_ctx.path_sep = TEXT_SYS_PATH_SEP;
        g_ctx.settings = cfg.settings;
        wp_settings_apply(&g_ctx);
        g_ctx.view.line_px = tx_line_rows;
    }
    tx_menubar_init();

    load_sample_document(tcell_col_to_twips(TX_SCREEN_COLS));
    /* The last run ended with work unsaved -- a crash, a reset, the
       power (recovery.h): offer it before anything else is opened.
       Recovering wins over a file named on the command line. */
    {
        char saved[WP_APP_PATH_MAX];
        wp_recovery_answer ans;
        wp_image_sink sink;   /* pictures kept, as File > Open keeps them */

        wp_image_cache_sink(&sink, tx_format_image_cache_path, &g_tx_image_cache_counter);
        redraw_screen();
        ans = wp_recovery_offer(&g_ctx, &sink, saved, (u32)sizeof(saved));
        if (ans == WP_RECOVERY_RECOVERED) {
            g_start_file = NULL;
        } else if (ans == WP_RECOVERY_USE_SAVED && saved[0] != '\0' &&
                   (g_start_file == NULL || g_start_file[0] == '\0')) {
            (void)wp_action_load_file(&g_ctx, saved, &sink);
        }
        if (g_start_file != NULL && g_start_file[0] != '\0') {
            (void)wp_action_load_file(&g_ctx, g_start_file, &sink);
        }
    }

    redraw_screen();
    if (wp_pageview_short_news()) {
        tx_show_message(WP_PAGEVIEW_SHORT_MSG);
        redraw_screen();
    }

    /* After the sample document is loaded AND the first full screen is
       painted -- so the marker's existence really does mean "the app
       came up", not merely "main() was entered". */
    g_tx_ci_active = tx_ci_mode();
    if (g_tx_ci_active) tx_ci_write_alive();

    tcell_mouse_open();
    tcell_mouse_show(WP_TRUE);

    while (!quit) {
        int col, row;

        /* A key or a click; otherwise yield and look again. */
        if (key_waiting()) {
            quit = tx_dispatch_key();
        } else if (tcell_mouse_pressed(&col, &row)) {
            g_alt_alone = WP_FALSE;
            if (row == TX_TITLE_ROW && !g_help_active) {
                /* A click on a title opens its menu. */
                i32 t = wp_menubar_title_at(&g_menubar, (u32)col);
                if (t >= 0) {
                    wp_menubar_open(&g_menubar, (u32)t);
                    quit = tx_menu_run();
                }
            } else {
                tx_click(col, row);
            }
        } else if (!g_help_active && tx_kbd_chord()) {
            /* switched: the status line's mark, below */
        } else if (tx_alt_tapped() && !g_help_active) {
            wp_menubar_toggle(&g_menubar);
            quit = tx_menu_run();
        } else {
            /* Autosave (autosave.h) looks while nothing is happening;
               a failure it reports is a dialog over the screen. */
            wp_bool told = g_ctx.autosave.told;
            wp_image_source src;

            wp_image_cache_source(&src, &g_doc);
            (void)wp_autosave_poll(&g_ctx, &src);
            if (g_ctx.autosave.told && !told) redraw_screen();
            tcell_idle();
            continue;
        }
        {
            char why[64];
            const char *msg = text_sys_error(why);

            if (msg != NULL) tx_show_message(msg);
        }
        redraw_screen();
        /* After a repaint, never inside one (pageview.h): a relayout
           that ran out of memory is told once, not left a blank page. */
        if (wp_pageview_short_news()) {
            tx_show_message(WP_PAGEVIEW_SHORT_MSG);
            redraw_screen();
        }
        /* After dispatch and repaint, never before: a dispatch or paint
           that crashes or wedges must not get to bump the count first. */
        if (g_tx_ci_active && !quit) {
            g_tx_ci_events++;
            tx_ci_write_alive();
        }
    }

    wp_docs_free(&g_ctx);
    if (g_ctx.doc_loaded) {
        wp_keymap_free(&g_ctx);
        wp_undo_journal_free(&g_journal);
        wp_document_free(&g_doc);
        g_ctx.doc_loaded = WP_FALSE;
    }
    help_doc_release();

    clear_rows(0, TX_SCREEN_ROWS - 1, TX_ATTR_NORMAL);
    move_cursor(0, 0);
    text_sys_close();
}

/* T14.2's own selfcheck, mirroring wp_atari_layout_selfcheck's/
   wp_amiga_layout_selfcheck's/wp_mac_layout_selfcheck's exact shape and
   even their exact fixture text -- but unlike those three (which can
   only check WIDTH BOUNDS, since a real GDOS/diskfont/QuickDraw font's
   exact per-character advances aren't known ahead of time), DOS's fixed
   monospace cell makes every width an EXACTLY computable multiple of
   TCELL_CELL_WIDTH_TWIPS, so this checks precise hand-computed values --
   a stronger proof than the other three backends could manage, made
   possible by the very same "no real proportional font" limitation
   that is otherwise this backend's own honest, documented gap. */
wp_bool wp_dos_layout_selfcheck(void)
{
    wp_document doc;
    wp_section *sec;
    wp_paragraph *para;
    wp_paragraph_layout *layout;
    static const char text[] = "The quick brown fox jumps over the lazy dog\n";
    const i32 content_width_twips = tcell_col_to_twips(20); /* narrow enough to force >1 line */
    wp_bool ok = WP_TRUE;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &doc) != WP_OK) return WP_FALSE;

    sec = wp_document_section_get(&doc, 0);
    para = wp_section_paragraph_get(sec, 0);

    if (wp_paragraph_relayout(&doc, para, content_width_twips) != WP_OK) {
        wp_document_free(&doc);
        return WP_FALSE;
    }

    layout = (wp_paragraph_layout *)para->layout;
    if (layout == NULL) {
        wp_document_free(&doc);
        return WP_FALSE;
    }

    /* Hand-traced against linebreak.c's own greedy algorithm at 20
       columns (2880 twips): "The quick brown fox" (19 chars, 2736
       twips) / "jumps over the lazy" (19 chars, 2736 twips) / "dog"
       (3 chars, 432 twips) -- three lines, exact widths, not bounds. */
    if (layout->line_count != 3) ok = WP_FALSE;
    if (ok && layout->lines[0].width_twips != 19 * TCELL_CELL_WIDTH_TWIPS) ok = WP_FALSE;
    if (ok && layout->lines[1].width_twips != 19 * TCELL_CELL_WIDTH_TWIPS) ok = WP_FALSE;
    if (ok && layout->lines[2].width_twips != 3 * TCELL_CELL_WIDTH_TWIPS) ok = WP_FALSE;

    wp_document_free(&doc);

    /* M15 Phase 6: an image paragraph relayouts to EXACTLY its
       descriptor's display_width_twips/display_height_twips, the same
       proof wp_amiga_image_selfcheck/wp_mac_image_selfcheck's own
       Phase 5 extension already gives their backends -- pure engine-
       side (linebreak.c), no screen needed. Then proves the ONE thing
       actually unique to this backend: DOS never reads blob_path back,
       it only ever paints the bracketed text marker, so the marker
       text itself (not pixels) is what gets asserted here, byte for
       byte against tx_format_image_marker's real output. */
    if (ok) {
        wp_document img_doc;
        u32 img_sec_idx, img_para_idx;

        if (wp_document_init(&img_doc) != WP_OK) {
            ok = WP_FALSE;
        } else {
            wp_section *img_sec;
            wp_paragraph *img_para;
            wp_image_desc desc;
            wp_image handle;
            static const char name[] = "PHOTO.PNG";
            static const char expected_marker[] = "[image: PHOTO.PNG 320x200]";

            memset(&desc, 0, sizeof(desc));
            desc.width_px = 320;
            desc.height_px = 200;
            desc.display_width_twips = tcell_col_to_twips((i32)TX_IMAGE_MARKER_COLS);
            desc.display_height_twips = tcell_row_to_twips(1);
            desc.palette_count = 2;
            desc.palette[0][0] = 0;   desc.palette[0][1] = 0;   desc.palette[0][2] = 0;
            desc.palette[1][0] = 255; desc.palette[1][1] = 255; desc.palette[1][2] = 255;

            if (wp_document_section_add(&img_doc, &img_sec_idx) != WP_OK ||
                wp_strpool_append(&img_doc.strings, (const u8 *)name, (u32)strlen(name),
                                   &desc.source_name) != WP_OK ||
                wp_document_image_add(&img_doc, &desc, &handle) != WP_OK) {
                ok = WP_FALSE;
            } else {
                img_sec = wp_document_section_get(&img_doc, img_sec_idx);
                if (wp_section_paragraph_add(img_sec, &img_para_idx) != WP_OK) {
                    ok = WP_FALSE;
                } else {
                    wp_paragraph_layout *img_layout;

                    img_para = wp_section_paragraph_get(img_sec, img_para_idx);
                    img_para->kind = (u8)WP_PARA_IMAGE;
                    img_para->image = handle;
                    img_para->style = img_doc.default_pstyle;

                    if (wp_paragraph_relayout(&img_doc, img_para, tcell_col_to_twips(80)) != WP_OK) {
                        ok = WP_FALSE;
                    } else {
                        img_layout = (wp_paragraph_layout *)img_para->layout;
                        if (img_layout == NULL || img_layout->line_count != 1) ok = WP_FALSE;
                        else if (img_layout->lines[0].width_twips != desc.display_width_twips) ok = WP_FALSE;
                        else if (img_layout->lines[0].height_twips != desc.display_height_twips) ok = WP_FALSE;
                    }

                    {
                        char marker[64];
                        u32 marker_len;
                        const wp_image_desc *img = wp_document_image_get(&img_doc, handle);

                        marker_len = tx_format_image_marker((u8 *)marker, (u32)sizeof(marker), &img_doc, img);
                        if (marker_len != (u32)(sizeof(expected_marker) - 1)) ok = WP_FALSE;
                        else if (memcmp(marker, expected_marker, marker_len) != 0) ok = WP_FALSE;
                    }
                }
            }
            wp_document_free(&img_doc);
        }
    }

    return ok;
}

/* T14.3's own selfcheck, mirroring wp_atari_file_clipboard_selfcheck's
   exact shape and fixture pattern: a real file round-trip via Open
   Watcom's own libc (file_dos.c), then a real clipboard round-trip via
   the in-process buffer (clipboard_dos.c). Written now, alongside
   T14.2, rather than left for later -- file/clipboard/timer turned out
   to be a hard prerequisite for linking the engine at all (see the
   Makefile's own comment on why), so their real implementations
   already existed once T14.2's build succeeded; this selfcheck is
   what actually proves they work, not just that they compile. */
wp_bool wp_dos_file_clipboard_selfcheck(void)
{
    static const char fixture[] = "dos file+clipboard round-trip fixture";
    static const char scratch_path[] = "C:\\DOSTEST.TXT";
    u32 fixture_len = (u32)strlen(fixture);
    u8 readback[128];
    u32 readback_len;
    plat_file *f;
    wp_bool ok = WP_TRUE;

    if (plat_file_open(scratch_path, PLAT_FILE_WRITE, &f) != WP_OK) return WP_FALSE;
    if (plat_file_write(f, (const u8 *)fixture, fixture_len) != WP_OK) ok = WP_FALSE;
    plat_file_close(f);
    if (!ok) return WP_FALSE;

    if (plat_file_open(scratch_path, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    if (plat_file_read(f, readback, (u32)sizeof(readback), &readback_len) != WP_OK) ok = WP_FALSE;
    plat_file_close(f);
    plat_file_delete(scratch_path);

    if (!ok || readback_len != fixture_len) return WP_FALSE;
    if (memcmp(readback, fixture, fixture_len) != 0) return WP_FALSE;

    if (plat_clipboard_set_text((const u8 *)fixture, fixture_len) != WP_OK) return WP_FALSE;
    if (plat_clipboard_get_text(readback, (u32)sizeof(readback), &readback_len) != WP_OK) return WP_FALSE;
    if (readback_len != fixture_len) return WP_FALSE;
    if (memcmp(readback, fixture, fixture_len) != 0) return WP_FALSE;
    if (!plat_clipboard_has_text()) return WP_FALSE;

    return WP_TRUE;
}

/* T14.4, mirroring wp_amiga_transport_selfcheck's shape, adapted for a
   real, confirmed DOSBox limitation found during Phase 4 bring-up: the
   default `serial1=dummy` device's BIOS AH=03h status poll correctly
   reports "ready to send," but AH=01h (send) unconditionally reports a
   timeout regardless -- reproduced with a minimal, isolated raw INT
   14h program bypassing this backend's own code entirely, and
   confirmed independent of CPU speed and of manually asserting DTR/
   RTS/OUT2 via the Modem Control Register (see transport_dos.c's own
   comment on plat_transport_write, and docs/dos-platform.md for the
   full account). This is a real gap in what THIS CI ENVIRONMENT can
   verify for the write path specifically, not a bug in transport_dos.c
   or a reason to weaken its real INT 14h implementation -- honestly
   documented rather than silently worked around, the same way Mac's
   own BasiliskII serial passthrough gap was. So: open must succeed and
   write must return a well-defined status (not hang) -- both proven --
   while the properties this environment CAN fully verify are asserted
   as hard requirements: read correctly times out (nothing is attached
   to echo a response) within the deadline logic's own generous bounds,
   and -- offload_init's own job below -- with no live gateway
   attached, it fails within its documented budget (CONNECT_TIMEOUT_MS
   + HANDSHAKE_TIMEOUT_MS, engine/src/offload_client.c) and leaves
   offload_available()/offload_shutdown() behaving correctly. */
wp_bool wp_dos_transport_selfcheck(void)
{
    plat_transport *t;
    static const u8 fixture[] = "RetroWP transport selfcheck";
    u8 readbuf[16];
    u32 read_len;
    u32 before, after, elapsed;
    wp_status st;
    wp_bool ok = WP_TRUE;
    int cycle;

    for (cycle = 0; cycle < 2; cycle++) {
        if (plat_transport_open(TEXT_SYS_OFFLOAD_ENDPOINT, 2000, &t) != WP_OK) return WP_FALSE;

        /* Exercised for real (proves it doesn't hang/crash), but not
           asserted WP_OK -- see the comment above. */
        (void)plat_transport_write(t, fixture, (u32)(sizeof(fixture) - 1), 2000);

        before = plat_ticks_ms();
        st = plat_transport_read(t, readbuf, (u32)sizeof(readbuf), 500, &read_len);
        after = plat_ticks_ms();
        elapsed = after - before;

        if (st != WP_TIMEOUT) ok = WP_FALSE;
        if (elapsed < 300 || elapsed > 5000) ok = WP_FALSE;

        plat_transport_close(t);
    }

    before = plat_ticks_ms();
    st = offload_init(TEXT_SYS_OFFLOAD_ENDPOINT);
    after = plat_ticks_ms();
    elapsed = after - before;

    if (st == WP_OK) ok = WP_FALSE; /* no live gateway is attached; a real
                                        success here would mean this
                                        selfcheck's own environment
                                        assumption above no longer holds */
    if (offload_available()) ok = WP_FALSE;
    if (elapsed > 15000) ok = WP_FALSE;
    offload_shutdown();
    if (offload_available()) ok = WP_FALSE;

    return ok;
}

/* T14.5: proves tx_translate_key's scan-code table against real PC
   scan-code-set-1 values (Ralf Brown's Interrupt List / any standard PC
   keyboard reference -- not hand-waved from memory), mirroring
   wp_amiga_key_translate_selfcheck's exact shape. */
wp_bool wp_dos_key_translate_selfcheck(void)
{
    static const struct {
        u8 ascii, scan, shift;
        u16 special;
        u8 mods;
    } cases[] = {
        { 27, 0x01, 0x00, (u16)WP_KEY_ESCAPE, 0 },
        { 27, 0x01, 0x08, (u16)WP_KEY_ESCAPE, (u8)WP_MOD_ALT },  /* Alt+Escape */
        { 0, 0x48, 0x08, (u16)WP_KEY_UP, (u8)WP_MOD_ALT },       /* Alt+Up -- a different special key */
        { 0, 0x3B, 0x08, (u16)WP_KEY_F1, (u8)WP_MOD_ALT },       /* Alt+F1 */
        { 0, 0x55, 0x02, (u16)WP_KEY_F2, (u8)WP_MOD_SHIFT },     /* Shift+F2 */
        { 0, 0x61, 0x04, (u16)WP_KEY_F4, (u8)WP_MOD_CTRL },      /* Ctrl+F4 */
        { 0, 0x6B, 0x08, (u16)WP_KEY_F4, (u8)WP_MOD_ALT },       /* Alt+F4 */
        { 0, 0x71, 0x08, (u16)WP_KEY_F10, (u8)WP_MOD_ALT },      /* Alt+F10 */
        { 0x1B, 0x1A, 0x00, (u16)WP_KEY_NONE, (u8)WP_MOD_CTRL }, /* Ctrl+[ -- scan differs from Escape's 0x01, must NOT be treated as Escape */
        { 'a', 0x1E, 0x00, (u16)WP_KEY_NONE, 0 }                 /* plain 'a', no modifiers */
    };
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        wp_key_event ev = tx_translate_key(cases[i].ascii, cases[i].scan, cases[i].shift);

        if (ev.special != cases[i].special) return WP_FALSE;
        if (ev.mods != cases[i].mods) return WP_FALSE;
    }
    return WP_TRUE;
}

/* T14.5: real file round trip proving wp_config_load resolves all five
   real keymap= values, mirroring wp_atari_config_selfcheck exactly.
   host/tests/test_config.c already proves wp_config_parse's own
   string-matching logic exhaustively against hand-fed byte arrays, so
   this deliberately doesn't re-prove that -- it proves the one thing
   only real target hardware can, that real file_dos.c I/O + wp_config_
   load's own thin platform wrapper genuinely round-trip. */
wp_bool wp_dos_config_selfcheck(void)
{
    static const struct { const char *content; u8 expected; } cases[] = {
        { "keymap=vim\n", (u8)WP_KEYMAP_VI },
        { "keymap=wordstar\n", (u8)WP_KEYMAP_WORDSTAR },
        { "keymap=emacs\n", (u8)WP_KEYMAP_EMACS },
        { "keymap=wordperfect\n", (u8)WP_KEYMAP_WORDPERFECT },
        { "keymap=msword\n", (u8)WP_KEYMAP_MSWORD }
    };
    wp_bool ok = WP_TRUE;
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        plat_file *f;
        wp_config cfg;

        if (plat_file_open(text_sys_path(TEXT_SYS_CONFIG), PLAT_FILE_WRITE, &f) != WP_OK) { ok = WP_FALSE; continue; }
        if (plat_file_write(f, (const u8 *)cases[i].content, (u32)strlen(cases[i].content)) != WP_OK) ok = WP_FALSE;
        plat_file_close(f);

        wp_config_load(text_sys_path(TEXT_SYS_CONFIG), &cfg);
        if (cfg.keymap_id != cases[i].expected) ok = WP_FALSE;
    }

    plat_file_delete(text_sys_path(TEXT_SYS_CONFIG));
    return ok;
}

/* The menu selfcheck for a backend with no menu.
   ------------------------------------------------------------------
   DOS has no menu bar at all, so its whole action surface is the
   shortcut table -- which makes reachability MORE load-bearing here
   than anywhere else, not less. The failure this backend actually
   shipped was of exactly that kind: under keymap=msword there was no
   quit action bound at all, so the app was genuinely unexitable, and
   the title bar advertised "Ctrl+Q: Quit" on the three schemes where
   that chord does nothing.

   So the portable table check runs here too, and then the two DOS
   specifics: every action this backend claims to implement must be
   reachable, and the advertised quit chord must be real for every
   scheme. */
wp_bool wp_dos_menu_selfcheck(void)
{
    /* Every action DOS also wires by shortcut. Everything in a menu on
       the other ports -- Spell, Thesaurus, Grammar, Chat, Settings, Help
       included -- is in the menu bar (T21.5); wp_menubar_selfcheck below
       proves it, with this screen's hints and size. */
    static const wp_action_id reachable[] = {
        WP_ACT_FILE_OPEN, WP_ACT_FILE_SAVE, WP_ACT_FILE_QUIT,
        WP_ACT_EDIT_CUT, WP_ACT_EDIT_COPY, WP_ACT_EDIT_PASTE,
        WP_ACT_FORMAT_BOLD, WP_ACT_FORMAT_ITALIC, WP_ACT_FORMAT_UNDERLINE,
        WP_ACT_FORMAT_SIZE, WP_ACT_FORMAT_ALIGN,
        WP_ACT_TOOLS_INSERTIMAGE
    };
    const u32 reachable_count = (u32)(sizeof(reachable) / sizeof(reachable[0]));
    u8 saved_keymap;
    u32 i;

    if (!wp_menu_model_selfcheck()) return WP_FALSE;
    tx_menubar_init();
    for (i = 0; i < (u32)WP_KEYMAP_COUNT; i++) {
        wp_bool ok;

        saved_keymap = g_ctx.keymap_id;
        g_ctx.keymap_id = (u8)i;          /* the hints differ by scheme */
        ok = wp_menubar_selfcheck(&g_menubar, tx_menu_hint, TX_SCREEN_COLS, TX_SCREEN_ROWS);
        g_ctx.keymap_id = saved_keymap;
        if (!ok) return WP_FALSE;
    }
    /* The titles' letters, which the Alt shortcuts must not take. */
    if (!wp_menubar_open_letter(&g_menubar, 'F') || g_menubar.title != 0) return WP_FALSE;
    if (!wp_menubar_open_letter(&g_menubar, 'O') ||
        g_menubar.titles[g_menubar.title].group != (u8)WP_MENU_FORMAT) return WP_FALSE;
    wp_menubar_close(&g_menubar);

    for (i = 0; i < reachable_count; i++) {
        const wp_action *act = wp_action_find(reachable[i]);

        if (act == (const wp_action *)0) return WP_FALSE;
        /* Reachable means a real shortcut byte that resolves back to
           this exact action -- not merely "listed above". */
        if (act->shortcut_ascii == 0) return WP_FALSE;
        if (wp_action_find_by_shortcut(act->shortcut_ascii) != act) return WP_FALSE;
    }

    /* Quit specifically: unreachable quit is unrecoverable on a backend
       with no menu and no window chrome. Check it under EVERY scheme,
       since the binding lives in the scheme, not in the action table --
       which is exactly how msword ended up with none. */
    saved_keymap = g_ctx.keymap_id;
    for (i = 0; i < (u32)WP_KEYMAP_COUNT; i++) {
        const char *hint;

        g_ctx.keymap_id = (u8)i;
        hint = quit_key_hint();
        if (hint == (const char *)0 || hint[0] == '\0') {
            g_ctx.keymap_id = saved_keymap;
            return WP_FALSE;
        }
        /* The hint must name the scheme's own chord, not the default
           one. Only vi and msword quit on Ctrl+Q; the other three each
           have their own, and advertising Ctrl+Q there was the bug. */
        if ((wp_keymap_id)i == WP_KEYMAP_WORDSTAR    && hint[0] != 'C') { g_ctx.keymap_id = saved_keymap; return WP_FALSE; }
        if ((wp_keymap_id)i == WP_KEYMAP_WORDPERFECT && hint[0] != 'F') { g_ctx.keymap_id = saved_keymap; return WP_FALSE; }
    }
    g_ctx.keymap_id = saved_keymap;

    /* Ctrl+Q must resolve to Quit in the action table itself: that is
       what the doc-not-loaded escape path and the vi/msword schemes both
       lean on. */
    if (wp_action_find_by_shortcut(0x11) != wp_action_find(WP_ACT_FILE_QUIT)) return WP_FALSE;

    return WP_TRUE;
}

wp_bool wp_dos_image_selfcheck(void)
{
    offload_capabilities caps;
    wp_bool ok = WP_TRUE;

    memset(&caps, 0, sizeof(caps));
    caps.ops_supported = (1uL << OFFLOAD_IMAGE) | (1uL << OFFLOAD_DICTATE);

    if (!offload_caps_supports(&caps, OFFLOAD_IMAGE)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_DICTATE)) ok = WP_FALSE;
    if (offload_caps_supports(&caps, OFFLOAD_CHAT)) ok = WP_FALSE;

    return ok;
}

/* T14.5: proves the help system's non-blocking pieces against the REAL
   compiled-in help content and REAL metrics_dos.c wrapping, mirroring
   wp_atari_help_selfcheck exactly (same two assertions). Deliberately
   does NOT call wp_help_view_paint (no real screen/gc assumed here). */
wp_bool wp_dos_help_selfcheck(void)
{
    wp_help_doc doc;
    plat_font *font;
    u32 starts[8];
    u32 lens[8];
    u32 row_count;
    static const char sample[] =
        "RetroWP wraps this sentence across more than one real DOS-measured row.";

    {
        const u8 *src = NULL;
        u32 len = 0;
        if (help_source(&src, &len) != WP_OK) return WP_FALSE;
        if (wp_help_doc_parse(src, len, &doc) != WP_OK) {
            help_source_free();
            return WP_FALSE;
        }
    }
    if (doc.node_count == 0 ||
        wp_help_doc_find_node(&doc, (const u8 *)"Main", 4) == WP_HELP_NODE_NONE) {
        wp_help_doc_free(&doc);
        help_source_free();
        return WP_FALSE;
    }
    wp_help_doc_free(&doc);
    help_source_free();

    if (plat_font_open((const u8 *)"", 0, 240, 0, &font) != WP_OK) return WP_FALSE;
    row_count = wp_help_wrap_line(font, (const u8 *)sample, (u32)strlen(sample),
                                   tcell_col_to_twips(40), starts, lens, 8);
    plat_font_close(font);

    if (row_count < 2 || row_count > 8) return WP_FALSE;
    {
        u32 i;
        for (i = 0; i < row_count; i++) {
            if (lens[i] == 0) return WP_FALSE;
        }
    }
    return WP_TRUE;
}
