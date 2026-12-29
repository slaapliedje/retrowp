/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include <stddef.h>
#include "config.h"
#include "prefs.h"
#include "autosave.h"
#include "format_prn.h"
#include "platform.h"

#define WP_CONFIG_FILE_MAX 4096 /* room for a documented, commented file --
                                   see config.h's own comment on truncated reads being safe */

static u8 ascii_lower(u8 c)
{
    if (c >= 'A' && c <= 'Z') return (u8)(c - 'A' + 'a');
    return c;
}

static wp_bool ascii_ieq(const u8 *a, u32 a_len, const char *b)
{
    u32 i;
    for (i = 0; i < a_len; i++) {
        if (b[i] == '\0') return WP_FALSE;
        if (ascii_lower(a[i]) != ascii_lower((u8)b[i])) return WP_FALSE;
    }
    return b[a_len] == '\0';
}

static wp_bool is_line_space(u8 c)
{
    return (wp_bool)(c == ' ' || c == '\t');
}

static void trim(const u8 *bytes, u32 len, u32 *out_start, u32 *out_len)
{
    u32 start = 0, end = len;
    while (start < end && is_line_space(bytes[start])) start++;
    while (end > start && is_line_space(bytes[end - 1])) end--;
    *out_start = start;
    *out_len = end - start;
}

static u32 parse_num(const u8 *v, u32 len);

/* A setting's text, if it fits whole: a path cut short would name some
   other folder, so a longer one is ignored and the default stands. */
static void set_text(char *dst, const u8 *v, u32 len)
{
    if (len >= (u32)WP_SETTINGS_TEXT) return;
    memcpy(dst, v, len);
    dst[len] = '\0';
}

static void view_defaults(wp_config *out)
{
    out->page_view = 0;
    out->zoom_fit = (u8)WP_ZOOM_FIT_WIDTH;
    out->zoom = 100;
    out->grid = 0;
    out->grid_twips = 360;
    out->paper_metrics = 1;
    out->return_addr[0] = '\0';
    out->ui_scale = 0;
    wp_settings_defaults(&out->settings);
}

static void parse_line(const u8 *bytes, u32 len, wp_config *out)
{
    u32 start, trimmed_len, eq, key_start, key_len, val_start, val_len;

    trim(bytes, len, &start, &trimmed_len);
    if (trimmed_len == 0) return;
    if (bytes[start] == '#' || bytes[start] == ';') return;

    for (eq = 0; eq < trimmed_len; eq++) {
        if (bytes[start + eq] == '=') break;
    }
    if (eq >= trimmed_len) return; /* no '=' -- not a recognizable line, skip */

    trim(bytes + start, eq, &key_start, &key_len);
    trim(bytes + start + eq + 1, trimmed_len - eq - 1, &val_start, &val_len);
    key_start += start;
    val_start += start + eq + 1;

    if (ascii_ieq(bytes + key_start, key_len, "printer")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "plain") || ascii_ieq(v, val_len, "text")) out->printer_driver = (u8)WP_PRN_PLAIN;
        else if (ascii_ieq(v, val_len, "epson")) out->printer_driver = (u8)WP_PRN_EPSON;
        else if (ascii_ieq(v, val_len, "pcl")) out->printer_driver = (u8)WP_PRN_PCL;
        else if (ascii_ieq(v, val_len, "postscript") || ascii_ieq(v, val_len, "ps")) out->printer_driver = (u8)WP_PRN_POSTSCRIPT;
        else if (ascii_ieq(v, val_len, "gdos")) out->printer_driver = (u8)WP_PRINTER_PAGES;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "duplex")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "off")) out->printer_sides = (u8)WP_PRN_SIMPLEX;
        else if (ascii_ieq(v, val_len, "long")) out->printer_sides = (u8)WP_PRN_DUPLEX_LONG;
        else if (ascii_ieq(v, val_len, "short")) out->printer_sides = (u8)WP_PRN_DUPLEX_SHORT;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "view")) {
        out->page_view = (u8)(ascii_ieq(bytes + val_start, val_len, "page") ? 1 : 0);
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "zoom")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "width")) out->zoom_fit = (u8)WP_ZOOM_FIT_WIDTH;
        else if (ascii_ieq(v, val_len, "page")) out->zoom_fit = (u8)WP_ZOOM_FIT_PAGE;
        else if (val_len > 0 && v[0] >= '0' && v[0] <= '9') { out->zoom_fit = (u8)WP_ZOOM_FIXED; out->zoom = (u16)parse_num(v, val_len); }
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "grid")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "off")) out->grid = 0;
        else if (ascii_ieq(v, val_len, "show")) out->grid = 1;
        else if (ascii_ieq(v, val_len, "snap")) out->grid = 2;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "uiscale")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "auto")) out->ui_scale = 0;
        else if (val_len == 1 && v[0] >= '1' && v[0] <= '3') out->ui_scale = (u8)(v[0] - '0');
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "autosave")) {
        const u8 *v = bytes + val_start;
        u32 n;
        if (ascii_ieq(v, val_len, "off") || ascii_ieq(v, val_len, "0")) {
            out->settings.autosave_minutes = 0;
        } else if (val_len > 0 && val_len <= 5 && v[0] >= '1' && v[0] <= '9') {
            n = parse_num(v, val_len);
            out->settings.autosave_minutes = (u16)(n > WP_AUTOSAVE_MAX_MINUTES ? WP_AUTOSAVE_MAX_MINUTES : n);
        } else if (val_len > 5 && v[0] >= '1' && v[0] <= '9') {
            out->settings.autosave_minutes = WP_AUTOSAVE_MAX_MINUTES;
        }
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "backup")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "on")) out->settings.backup = 1;
        else if (ascii_ieq(v, val_len, "off")) out->settings.backup = 0;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "docdir"))   { set_text(out->settings.docdir, bytes + val_start, val_len); return; }
    if (ascii_ieq(bytes + key_start, key_len, "datadir"))  { set_text(out->settings.datadir, bytes + val_start, val_len); return; }
    if (ascii_ieq(bytes + key_start, key_len, "recovery")) { set_text(out->settings.recovery, bytes + val_start, val_len); return; }
    if (ascii_ieq(bytes + key_start, key_len, "offload"))  { set_text(out->settings.offload, bytes + val_start, val_len); return; }
    if (ascii_ieq(bytes + key_start, key_len, "machine"))  { set_text(out->settings.machine, bytes + val_start, val_len); return; }
    if (ascii_ieq(bytes + key_start, key_len, "linkmax")) {
        const u8 *v = bytes + val_start;
        out->settings.link_max = (val_len > 0 && val_len <= 7 && v[0] >= '0' && v[0] <= '9')
                                     ? parse_num(v, val_len) : 0;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "picopy")) {
        const u8 *v = bytes + val_start;
        if (ascii_ieq(v, val_len, "on")) out->settings.pi_copy = 1;
        else if (ascii_ieq(v, val_len, "off")) out->settings.pi_copy = 0;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "font")) {
        u32 n = val_len < sizeof(out->settings.font) - 1 ? val_len : (u32)sizeof(out->settings.font) - 1;
        memcpy(out->settings.font, bytes + val_start, n);
        out->settings.font[n] = '\0';
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "fontsize")) {
        const u8 *v = bytes + val_start;
        u32 n = (val_len > 0 && val_len <= 3 && v[0] >= '0' && v[0] <= '9') ? parse_num(v, val_len) : 0;
        out->settings.font_half_points = (u16)(n >= 2 && n <= 288 ? n : 0);
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "units")) {
        if (ascii_ieq(bytes + val_start, val_len, "cm")) out->settings.metric = 1;
        else if (ascii_ieq(bytes + val_start, val_len, "inches")) out->settings.metric = 0;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "dates")) {
        u8 i;
        for (i = 0; i < WP_DATES_COUNT; i++) {
            if (ascii_ieq(bytes + val_start, val_len, wp_prefs_date_words[i])) out->settings.date_style = i;
        }
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "lineends")) {
        u8 i;
        for (i = 0; i < 3; i++) {
            if (ascii_ieq(bytes + val_start, val_len, wp_prefs_end_words[i])) out->settings.line_end = i;
        }
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "return")) {
        u32 n = val_len < sizeof(out->return_addr) - 1 ? val_len : (u32)sizeof(out->return_addr) - 1;
        memcpy(out->return_addr, bytes + val_start, n);
        out->return_addr[n] = '\0';
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "metrics")) {
        if (ascii_ieq(bytes + val_start, val_len, "paper")) out->paper_metrics = 1;
        else if (ascii_ieq(bytes + val_start, val_len, "screen")) out->paper_metrics = 0;
        return;
    }
    if (ascii_ieq(bytes + key_start, key_len, "gridsize")) {
        out->grid_twips = (u16)parse_num(bytes + val_start, val_len);
        return;
    }
    if (!ascii_ieq(bytes + key_start, key_len, "keymap")) return;

    if (ascii_ieq(bytes + val_start, val_len, "vim")) {
        out->keymap_id = (u8)WP_KEYMAP_VI;
    } else if (ascii_ieq(bytes + val_start, val_len, "wordstar")) {
        out->keymap_id = (u8)WP_KEYMAP_WORDSTAR;
    } else if (ascii_ieq(bytes + val_start, val_len, "emacs")) {
        out->keymap_id = (u8)WP_KEYMAP_EMACS;
    } else if (ascii_ieq(bytes + val_start, val_len, "wordperfect")) {
        out->keymap_id = (u8)WP_KEYMAP_WORDPERFECT;
    } else if (ascii_ieq(bytes + val_start, val_len, "msword") ||
               ascii_ieq(bytes + val_start, val_len, "word")) {
        out->keymap_id = (u8)WP_KEYMAP_MSWORD;
    } else if (ascii_ieq(bytes + val_start, val_len, "atariworks") ||
               ascii_ieq(bytes + val_start, val_len, "works")) {
        out->keymap_id = (u8)WP_KEYMAP_ATARIWORKS;
    } else if (ascii_ieq(bytes + val_start, val_len, "finalwriter") ||
               ascii_ieq(bytes + val_start, val_len, "fw")) {
        out->keymap_id = (u8)WP_KEYMAP_FINALWRITER;
    } else {
        return;
    }
    out->keymap_set = 1;
    /* Any other value (unrecognized, or a scheme not implemented yet)
       is silently left at whatever out->keymap_id already was -- see
       wp_config_parse's own leniency contract. */
}

wp_status wp_config_parse(const u8 *bytes, u32 len, wp_config *out)
{
    u32 i, line_start;

    out->keymap_id = (u8)WP_KEYMAP_VI;
    out->keymap_set = 0;
    out->printer_driver = (u8)WP_PRN_PLAIN;
    out->printer_sides = (u8)WP_PRN_SIMPLEX;
    view_defaults(out);
    if (bytes == NULL) return WP_OK;

    line_start = 0;
    for (i = 0; i < len; i++) {
        if (bytes[i] == '\n') {
            u32 line_len = i - line_start;
            /* Tolerate a trailing '\r' from CRLF-authored content. */
            if (line_len > 0 && bytes[line_start + line_len - 1] == '\r') line_len--;
            parse_line(bytes + line_start, line_len, out);
            line_start = i + 1;
        }
    }
    if (line_start < len) parse_line(bytes + line_start, len - line_start, out);

    return WP_OK;
}

wp_status wp_config_load(const char *native_path, wp_config *out)
{
    plat_file *f;
    u32 size, read_len;
    u8 *buf;
    wp_bool exists;
    wp_status st;

    out->keymap_id = (u8)WP_KEYMAP_VI;
    out->keymap_set = 0;
    out->printer_driver = (u8)WP_PRN_PLAIN;
    out->printer_sides = (u8)WP_PRN_SIMPLEX;
    view_defaults(out);

    if (plat_file_exists(native_path, &exists) != WP_OK || !exists) return WP_OK;
    if (plat_file_open(native_path, PLAT_FILE_READ, &f) != WP_OK) return WP_OK;

    if (plat_file_size(f, &size) != WP_OK) {
        plat_file_close(f);
        return WP_OK;
    }
    if (size > (u32)WP_CONFIG_FILE_MAX) size = (u32)WP_CONFIG_FILE_MAX;

    /* Heap, not stack. This was a 512-byte stack buffer, which was two
       problems at once: a config file with enough comments to be worth
       hand-editing silently truncated at 512 bytes -- taking any key
       past that point with it, with no error -- and growing the buffer
       in place would have put kilobytes on the stack of a RUN-launched
       Amiga program, which gets 4096 bytes TOTAL (docs/amiga-platform.md).
       Same reason format_ws_import's scratch buffer is heap. */
    buf = (u8 *)mem_alloc(size > 0 ? size : 1u);
    if (buf == NULL) {
        plat_file_close(f);
        return WP_OK;                   /* documented default stands */
    }

    if (plat_file_read(f, buf, size, &read_len) != WP_OK) {
        mem_free(buf);
        plat_file_close(f);
        return WP_OK;
    }
    plat_file_close(f);

    st = wp_config_parse(buf, read_len, out);
    mem_free(buf);
    return st;
}

/* Whether line[0..len) sets `key` (case ignored, blanks around it). */
static wp_bool line_sets(const u8 *line, u32 len, const char *key)
{
    u32 start, tl, eq, ks, kl;

    trim(line, len, &start, &tl);
    for (eq = 0; eq < tl && line[start + eq] != '='; eq++) { }
    if (eq >= tl) return WP_FALSE;
    trim(line + start, eq, &ks, &kl);
    return ascii_ieq(line + start + ks, kl, key);
}

/* The config file at native_path with each of keys[] set to values[]:
   their old lines dropped, every other line kept as it was, the new ones
   at the end. The file is made if there is none. */
static wp_status save_keys(const char *native_path, const char *const *keys, const char *const *values, u32 nk)
{
    plat_file *f;
    u32 size = 0, read_len = 0, i, k, line_start, n = 0, extra = 0;
    u8 *old = NULL, *out;
    wp_bool exists = WP_FALSE;

    for (k = 0; k < nk; k++) extra += (u32)strlen(keys[k]) + (u32)strlen(values[k]) + 2u;
    if (plat_file_exists(native_path, &exists) == WP_OK && exists &&
        plat_file_open(native_path, PLAT_FILE_READ, &f) == WP_OK) {
        if (plat_file_size(f, &size) != WP_OK) size = 0;
        if (size > (u32)WP_CONFIG_FILE_MAX) size = (u32)WP_CONFIG_FILE_MAX;
        old = (u8 *)mem_alloc(size > 0 ? size : 1u);
        if (old == NULL || plat_file_read(f, old, size, &read_len) != WP_OK) read_len = 0;
        plat_file_close(f);
    }
    out = (u8 *)mem_alloc(read_len + extra + 2u);
    if (out == NULL) {
        if (old != NULL) mem_free(old);
        return WP_NOMEM;
    }
    /* Every other line, as it was, each ended with a newline (a last
       line without one gets one). */
    line_start = 0;
    for (i = 0; i <= read_len; i++) {
        if (i == read_len || old[i] == '\n') {
            u32 len = i - line_start;
            wp_bool keep = (wp_bool)!(i == read_len && len == 0);   /* not the nothing after a final newline */
            for (k = 0; k < nk && keep; k++) if (line_sets(old + line_start, len, keys[k])) keep = WP_FALSE;
            if (keep) {
                memcpy(out + n, old + line_start, len);
                n += len;
                out[n++] = '\n';
            }
            line_start = i + 1;
        }
    }
    for (k = 0; k < nk; k++) {
        u32 kl = (u32)strlen(keys[k]), vl = (u32)strlen(values[k]);
        memcpy(out + n, keys[k], kl); n += kl;
        out[n++] = '=';
        memcpy(out + n, values[k], vl); n += vl;
        out[n++] = '\n';
    }
    if (old != NULL) mem_free(old);

    if (plat_file_open(native_path, PLAT_FILE_WRITE, &f) != WP_OK) {
        mem_free(out);
        return WP_ERR;
    }
    i = (u32)(plat_file_write(f, out, n) == WP_OK);
    plat_file_close(f);
    mem_free(out);
    return i ? WP_OK : WP_ERR;
}

wp_status wp_config_save_printer(const char *native_path, u8 driver, u8 sides)
{
    static const char *const drivers[] = { "plain", "epson", "pcl", "plain", "postscript", "gdos" };
    static const char *const sides_names[] = { "off", "long", "short" };
    static const char *const keys[] = { "printer", "duplex" };
    const char *values[2];

    values[0] = driver <= WP_PRINTER_PAGES ? drivers[driver] : "plain";
    values[1] = sides < 3 ? sides_names[sides] : "off";
    return save_keys(native_path, keys, values, 2);
}

static void put_num(char *out, u32 v)
{
    char d[12];
    u32 k = 0, i = 0;
    do { d[k++] = (char)('0' + v % 10u); v /= 10u; } while (v > 0 && k < 11);
    while (k > 0) out[i++] = d[--k];
    out[i] = '\0';
}

wp_status wp_config_save_view(const char *native_path, const wp_config *cfg)
{
    static const char *const keys[] = { "view", "zoom", "grid", "gridsize" };
    static const char *const grids[] = { "off", "show", "snap" };
    const char *values[4];
    char zoom[12], size[12];

    values[0] = cfg->page_view ? "page" : "text";
    if (cfg->zoom_fit == WP_ZOOM_FIT_WIDTH) values[1] = "width";
    else if (cfg->zoom_fit == WP_ZOOM_FIT_PAGE) values[1] = "page";
    else { put_num(zoom, cfg->zoom); values[1] = zoom; }
    values[2] = grids[cfg->grid < 3 ? cfg->grid : 0];
    put_num(size, cfg->grid_twips);
    values[3] = size;
    return save_keys(native_path, keys, values, 4);
}

static u32 parse_num(const u8 *v, u32 len)
{
    u32 n = 0, i;
    for (i = 0; i < len && v[i] >= '0' && v[i] <= '9'; i++) n = n * 10u + (u32)(v[i] - '0');
    return n;
}

void wp_config_view_get(wp_config *cfg, const wp_app_ctx *ctx)
{
    cfg->page_view = (u8)(ctx->page_view ? 1 : 0);
    cfg->zoom_fit = ctx->canvas.fit;
    cfg->zoom = (u16)ctx->canvas.set_zoom;
    cfg->grid = (u8)(!ctx->canvas.grid_on ? 0 : ctx->canvas.snap_on ? 2 : 1);
    cfg->grid_twips = (u16)ctx->canvas.grid_twips;
}

void wp_config_view_apply(const wp_config *cfg, wp_app_ctx *ctx)
{
    ctx->page_view = (wp_bool)(cfg->page_view && ctx->page_view_able);
    ctx->canvas.fit = cfg->zoom_fit <= WP_ZOOM_FIT_PAGE ? cfg->zoom_fit : (u8)WP_ZOOM_FIT_WIDTH;
    ctx->canvas.set_zoom = (cfg->zoom >= 10 && cfg->zoom <= 400) ? cfg->zoom : 100;
    ctx->canvas.grid_on = (wp_bool)(cfg->grid != 0);
    ctx->canvas.snap_on = (wp_bool)(cfg->grid == 2);
    ctx->canvas.grid_twips = (cfg->grid_twips >= 60 && cfg->grid_twips <= 2880) ? cfg->grid_twips : 360;
}

wp_status wp_config_save_return(const char *native_path, const char *text)
{
    static const char *const keys[] = { "return" };
    const char *values[1];
    values[0] = text;
    return save_keys(native_path, keys, values, 1);
}

wp_status wp_config_save_settings(const char *native_path, const wp_settings *s)
{
    static const char *const keys[] = { "docdir", "datadir", "recovery", "autosave", "backup", "offload",
                                        "picopy", "machine", "linkmax",
                                        "font", "fontsize", "units", "dates", "lineends" };
    const char *values[14];
    char minutes[12], linkmax[12], fontsize[12];

    values[0] = s->docdir;
    values[1] = s->datadir;
    values[2] = s->recovery;
    if (s->autosave_minutes == 0) values[3] = "off";
    else { put_num(minutes, s->autosave_minutes); values[3] = minutes; }
    values[4] = s->backup ? "on" : "off";
    values[5] = s->offload;
    values[6] = s->pi_copy ? "on" : "off";
    values[7] = s->machine;
    if (s->link_max == 0) values[8] = "";
    else { put_num(linkmax, s->link_max); values[8] = linkmax; }
    values[9] = s->font;
    if (s->font_half_points == 0) values[10] = "";
    else { put_num(fontsize, s->font_half_points); values[10] = fontsize; }
    values[11] = s->metric ? "cm" : "inches";
    values[12] = wp_prefs_date_words[s->date_style < WP_DATES_COUNT ? s->date_style : 0];
    values[13] = wp_prefs_end_words[s->line_end < 3 ? s->line_end : 0];
    return save_keys(native_path, keys, values, 14);
}
