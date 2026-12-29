/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include <string.h>
#include "prefs.h"
#include "platform.h"
#include "app_ctx.h"
#include "actions.h"
#include "config.h"
#include "strpool.h"
#include "format_txt.h"

const char *const wp_prefs_date_words[WP_DATES_COUNT] = { "dmy", "mdy", "dmyn", "mdyn", "iso" };
const char *const wp_prefs_end_words[3] = { "lf", "crlf", "cr" };

static wp_bool g_metric;

wp_bool wp_prefs_metric(void) { return g_metric; }

void wp_prefs_apply(const wp_settings *s)
{
    g_metric = (wp_bool)(s->metric != 0);
    format_txt_set_line_end(s->line_end);
    wp_margin_date_style(s->date_style);
}

void wp_prefs_new_document(const wp_settings *s, wp_document *doc)
{
    wp_char_style *cs;
    wp_font font = 0;
    u32 n = (u32)strlen(s->font);

    if (doc->section_count > 1 || (doc->section_count == 1 && doc->sections[0].para_count > 1)) return;
    if (doc->section_count == 1 && doc->sections[0].para_count == 1 &&
        (doc->sections[0].paras[0].run_count > 0 || doc->sections[0].paras[0].kind != (u8)WP_PARA_TEXT)) return;
    if (n > 0 && wp_document_font_find_or_add(doc, (const u8 *)s->font, n,
                                              wp_font_family_guess((const u8 *)s->font, n), &font) != WP_OK) return;
    /* The one format every other starts from, changed in place while no
       text has it. */
    cs = &doc->cstyles[doc->default_cstyle];
    cs->font = font;
    cs->size_twips = s->font_half_points > 0 ? (i32)s->font_half_points * 10 : 240;
}

wp_bool wp_prefs_dialog(wp_app_ctx *ctx)
{
    static const char *const units[] = { "Inches", "Centimetres" };
    static const char *const dates[] = { "24 December 2026", "December 24, 2026", "24/12/2026", "12/24/2026",
                                         "2026-12-24" };
    static const char *const ends[] = { "LF (Unix, Amiga)", "CR LF (Atari, DOS)", "CR (Mac)" };
    static char size[8];
    const char *faces[2];
    plat_form_field f[5];
    wp_settings *s = &ctx->settings;
    wp_bool cancelled = WP_FALSE;
    i32 twips;
    u32 i, n = 4;

    wp_action_size_text(s->font_half_points > 0 ? (i32)s->font_half_points * 10 : 240, size);
    faces[0] = s->font[0] != '\0' ? s->font : "Default";
    faces[1] = "Choose...";
    memset(f, 0, sizeof(f));
    f[0].kind = PLAT_FORM_TEXT; f[0].label = "New text's size"; f[0].text = size; f[0].text_cap = (u32)sizeof(size);
    for (i = 1; i < 5; i++) f[i].kind = PLAT_FORM_CHOICE;
    f[1].label = "Units";          f[1].options = units; f[1].option_count = 2; f[1].index = s->metric ? 1u : 0u;
    f[2].label = "Dates";          f[2].options = dates; f[2].option_count = 5; f[2].index = s->date_style;
    f[3].label = "Text file lines"; f[3].options = ends; f[3].option_count = 3; f[3].index = s->line_end;
    f[4].label = "New text's font"; f[4].options = faces; f[4].option_count = 2;
    if (plat_font_face_count() > 0) n = 5;
    if (plat_dialog_form(ctx->window, (const u8 *)"Preferences", 11, f, n, &cancelled) != WP_OK || cancelled) {
        return WP_FALSE;
    }
    twips = wp_action_typed_size(size);
    if (twips == 0) {
        wp_action_tell(ctx, "Give a size from 1 to 144 points, as 11 or 10.5");
        return WP_FALSE;
    }
    if (n == 5 && f[4].index == 1 && ctx->doc != NULL) {
        wp_font id = 0;
        const wp_font_desc *fd;
        if (wp_action_choose_font(ctx, NULL, &id, &cancelled) != WP_OK || cancelled) return WP_FALSE;
        fd = id != 0 ? wp_document_font_get(ctx->doc, id) : NULL;
        i = fd == NULL ? 0 : fd->name.length < sizeof(s->font) - 1u ? fd->name.length : (u32)sizeof(s->font) - 1u;
        if (i > 0) memcpy(s->font, wp_strpool_get(&ctx->doc->strings, fd->name), i);
        s->font[i] = '\0';
    }
    s->font_half_points = (u16)(twips == 240 ? 0 : twips / 10);
    s->metric = (u8)f[1].index;
    s->date_style = (u8)f[2].index;
    s->line_end = (u8)f[3].index;
    wp_prefs_apply(s);
    if (ctx->doc_loaded && ctx->doc != NULL) {
        wp_prefs_new_document(s, ctx->doc);
        wp_action_sync_input_style(ctx);
    }
    if (ctx->settings_changed != NULL) ctx->settings_changed(ctx);
    if (ctx->config_path != NULL && wp_config_save_settings(ctx->config_path, s) != WP_OK) {
        wp_action_tell(ctx, "Settings used, but couldn't write the config file");
    }
    return WP_TRUE;
}
