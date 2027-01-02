/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "mergeview.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"

static struct {
    wp_bool       on;
    wp_bool       held;     /* suspended: the names are in the document */
    wp_merge_data data;
    wp_merge_mark mark;
    u32           record;
    wp_pos        names_at; /* the caret among the names, while held */
    char          line[48]; /* the status line (ctx->busy) */
} g_view;

static u32 put_number(char *out, u32 n, u32 v)
{
    char d[10];
    u32 k = 0;

    do { d[k++] = (char)('0' + v % 10u); v /= 10u; } while (v != 0);
    while (k > 0) out[n++] = d[--k];
    return n;
}

static void say(wp_app_ctx *ctx)
{
    u32 n;

    strcpy(g_view.line, "Record ");
    n = put_number(g_view.line, 7, g_view.record + 1u);
    strcpy(g_view.line + n, " of ");
    n = put_number(g_view.line, n + 4u, g_view.data.records);
    strcpy(g_view.line + n, " Tab:next Esc:names");
    ctx->busy = g_view.line;
}

static void drop(wp_app_ctx *ctx)
{
    wp_merge_data_free(&g_view.data);
    g_view.on = g_view.held = WP_FALSE;
    if (ctx->busy == g_view.line) ctx->busy = NULL;
}

/* Is any field of the document a column of the data? */
static wp_bool matches(wp_document *doc, const wp_merge_data *d)
{
    u32 si, pi, pos, s, e, na, nl;
    u16 ri;

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);
        for (pi = 0; pi < sec->para_count; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            for (ri = 0; ri < para->run_count; ri++) {
                wp_span text = wp_paragraph_run_get(para, ri)->text;
                const u8 *t = wp_strpool_get(&doc->strings, text);
                for (pos = 0; t != NULL && wp_merge_next_field(t, text.length, pos, &s, &e, &na, &nl); pos = e) {
                    if (wp_merge_data_column(d, t + na, nl) >= 0) return WP_TRUE;
                }
            }
        }
    }
    return WP_FALSE;
}

/* The record into the document, the names being there; the caret with it. */
static wp_status fill_in(wp_app_ctx *ctx)
{
    wp_pos *cursor = wp_keymap_cursor(ctx);
    wp_status st = wp_merge_apply(ctx->doc, &g_view.data, g_view.record, &g_view.mark);

    if (st != WP_OK) {
        wp_merge_restore(ctx->doc, &g_view.mark);   /* what it had filled */
        return st;
    }
    *cursor = wp_merge_map(ctx->doc, &g_view.data, g_view.record, &g_view.mark, *cursor, WP_TRUE);
    return WP_OK;
}

static void take_out(wp_app_ctx *ctx)
{
    wp_pos *cursor = wp_keymap_cursor(ctx);

    *cursor = wp_merge_map(ctx->doc, &g_view.data, g_view.record, &g_view.mark, *cursor, WP_FALSE);
    wp_merge_restore(ctx->doc, &g_view.mark);
}

wp_bool wp_merge_view_on(void) { return g_view.on; }

u32 wp_merge_view_record(u32 *count_out)
{
    if (count_out != NULL) *count_out = g_view.on ? g_view.data.records : 0;
    return g_view.record;
}

wp_status wp_merge_view_show(wp_app_ctx *ctx, wp_merge_data *data, u32 record)
{
    wp_status st;

    wp_merge_view_names(ctx);
    if (!matches(ctx->doc, data)) {
        wp_merge_data_free(data);
        return WP_RANGE;
    }
    g_view.data = *data;
    g_view.record = record < data->records ? record : 0;
    wp_keymap_clear_selection(ctx);
    st = fill_in(ctx);
    if (st != WP_OK) {
        wp_merge_data_free(&g_view.data);
        return st;
    }
    g_view.on = WP_TRUE;
    wp_action_sync_input_style(ctx);
    say(ctx);
    return WP_OK;
}

void wp_merge_view_names(wp_app_ctx *ctx)
{
    wp_selection sel;
    wp_bool selected;

    if (!g_view.on) return;
    if (!g_view.held) {
        selected = wp_keymap_selection(ctx, &sel);
        if (selected) {
            sel.anchor = wp_merge_map(ctx->doc, &g_view.data, g_view.record, &g_view.mark, sel.anchor, WP_FALSE);
            sel.caret = wp_merge_map(ctx->doc, &g_view.data, g_view.record, &g_view.mark, sel.caret, WP_FALSE);
        }
        take_out(ctx);
        if (selected) wp_keymap_set_selection(ctx, sel.anchor, sel.caret);
    }
    drop(ctx);
}

void wp_merge_view_step(wp_app_ctx *ctx, i32 by)
{
    u32 n = g_view.data.records;

    if (!g_view.on || g_view.held || n == 0) return;
    wp_keymap_clear_selection(ctx);
    take_out(ctx);
    g_view.record = by < 0 ? (g_view.record > 0 ? g_view.record : n) - 1u
                           : (g_view.record + 1u < n ? g_view.record + 1u : 0);
    if (fill_in(ctx) != WP_OK) {
        drop(ctx);
        wp_action_tell(ctx, "Not enough memory to show that record");
        return;
    }
    say(ctx);
}

void wp_merge_view_before(wp_app_ctx *ctx, u32 action_id)
{
    const wp_action *act;

    if (!g_view.on) return;
    act = wp_action_find((wp_action_id)action_id);
    if (act != NULL && (act->group == WP_MENU_VIEW || act->group == WP_MENU_HELP ||
                        action_id == (u32)WP_ACT_FILE_PRINT || action_id == (u32)WP_ACT_FILE_MERGE)) return;
    wp_merge_view_names(ctx);
}

wp_bool wp_merge_view_key(wp_app_ctx *ctx, wp_key_event ev)
{
    if (!g_view.on) return WP_FALSE;
    if (!ctx->prompt.active && (ev.mods & (u8)~WP_MOD_SHIFT) == 0) {
        switch ((wp_special_key)ev.special) {
        case WP_KEY_TAB:
            wp_merge_view_step(ctx, (ev.mods & WP_MOD_SHIFT) != 0 ? -1 : 1);
            return WP_TRUE;
        case WP_KEY_ESCAPE:
            wp_merge_view_names(ctx);
            return WP_TRUE;
        case WP_KEY_UP: case WP_KEY_DOWN: case WP_KEY_LEFT: case WP_KEY_RIGHT:
        case WP_KEY_HOME: case WP_KEY_END: case WP_KEY_PAGE_UP: case WP_KEY_PAGE_DOWN:
            return WP_FALSE;
        default:
            break;
        }
    }
    wp_merge_view_names(ctx);
    return WP_FALSE;
}

void wp_merge_view_suspend(wp_app_ctx *ctx)
{
    wp_pos *cursor = wp_keymap_cursor(ctx), at = *cursor;

    if (!g_view.on || g_view.held) return;
    take_out(ctx);
    g_view.names_at = *cursor;
    *cursor = at;            /* as it will be again */
    g_view.held = WP_TRUE;
}

void wp_merge_view_resume(wp_app_ctx *ctx)
{
    if (!g_view.on || !g_view.held) return;
    g_view.held = WP_FALSE;
    if (wp_merge_apply(ctx->doc, &g_view.data, g_view.record, &g_view.mark) == WP_OK) return;
    /* No room for it now: the names stay, and nobody is asked anything
       (the system may be waiting). */
    wp_merge_restore(ctx->doc, &g_view.mark);
    wp_keymap_clear_selection(ctx);
    *wp_keymap_cursor(ctx) = g_view.names_at;
    drop(ctx);
}
