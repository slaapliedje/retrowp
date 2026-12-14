/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Type macros (M30 T30.1): typemacro.h. */
#include <string.h>
#include "typemacro.h"
#include "platform.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "editing.h"
#include "docmodel.h"
#include "stylefile.h"

#define ALL_STYLES ((u16)(WP_STYLE_BOLD | WP_STYLE_ITALIC | WP_STYLE_UNDERLINE | \
                          WP_STYLE_STRIKE | WP_STYLE_OUTLINE | WP_STYLE_SUPER | WP_STYLE_SUB))
#define FILE_MAX 16384u   /* a sheet: twenty macros and a few dozen styles */

static const struct { char letter; u16 flag; } g_letters[] = {
    { 'b', WP_STYLE_BOLD }, { 'i', WP_STYLE_ITALIC }, { 'u', WP_STYLE_UNDERLINE },
    { 's', WP_STYLE_STRIKE }, { 'o', WP_STYLE_OUTLINE },
    { '+', WP_STYLE_SUPER }, { '-', WP_STYLE_SUB }
};
#define LETTERS ((u32)(sizeof(g_letters) / sizeof(g_letters[0])))

static wp_type_macro g_macros[WP_TYPE_MACROS];
static wp_bool g_loaded = WP_FALSE;

void wp_type_macros_clear(wp_type_macro *set)
{
    memset(set, 0, sizeof(wp_type_macro) * WP_TYPE_MACROS);
}

static u8 lower(u8 c) { return (u8)((c >= 'A' && c <= 'Z') ? c + 32 : c); }

static wp_bool is_space(u8 c) { return (wp_bool)(c == ' ' || c == '\t'); }

/* [s, s+len) without the spaces around it, into out (cap bytes with the
   NUL); a longer value is cut. */
static void copy_trimmed(char *out, u32 cap, const u8 *s, u32 len)
{
    while (len > 0 && is_space(s[0])) { s++; len--; }
    while (len > 0 && is_space(s[len - 1])) len--;
    if (len > cap - 1) len = cap - 1;
    memcpy(out, s, len);
    out[len] = '\0';
}

/* "12", "10.5": points into twips; 0 for empty or nonsense. */
static i32 points_to_twips(const u8 *s, u32 len)
{
    u32 i = 0, whole = 0, tenths = 0;
    wp_bool any = WP_FALSE;

    while (i < len && is_space(s[i])) i++;
    while (i < len && s[i] >= '0' && s[i] <= '9' && whole < 1000) {
        whole = whole * 10u + (u32)(s[i] - '0');
        any = WP_TRUE;
        i++;
    }
    if (i < len && s[i] == '.') {
        i++;
        if (i < len && s[i] >= '0' && s[i] <= '9') { tenths = (u32)(s[i] - '0'); any = WP_TRUE; i++; }
        while (i < len && s[i] >= '0' && s[i] <= '9') i++;
    }
    while (i < len && is_space(s[i])) i++;
    if (!any || i != len) return 0;
    if (whole > 144u || (whole == 0 && tenths == 0)) return 0;   /* Atari Works' 1 to 144 */
    return (i32)(whole * 20u + tenths * 2u);
}

/* One `macroN=...` line, if it is one. */
static void parse_line(const u8 *s, u32 len, wp_type_macro *set)
{
    u32 i = 0, slot = 0, field = 0, start;
    wp_type_macro m;
    static const char key[] = "macro";

    while (i < len && is_space(s[i])) i++;
    if (len - i < 6) return;
    for (start = 0; start < 5; start++) if (lower(s[i + start]) != (u8)key[start]) return;
    i += 5;
    if (!(s[i] >= '0' && s[i] <= '9')) return;
    while (i < len && s[i] >= '0' && s[i] <= '9' && slot < 100) slot = slot * 10u + (u32)(s[i++] - '0');
    while (i < len && is_space(s[i])) i++;
    if (i >= len || s[i] != '=' || slot < 1 || slot > WP_TYPE_MACROS) return;
    i++;

    memset(&m, 0, sizeof(m));
    for (start = i; ; i++) {
        if (i == len || s[i] == '|') {
            const u8 *f = s + start;
            u32 fl = i - start, k, j;
            switch (field) {
            case 0: copy_trimmed(m.name, (u32)sizeof(m.name), f, fl); break;
            case 1: copy_trimmed(m.face, (u32)sizeof(m.face), f, fl); break;
            case 2: m.size_twips = points_to_twips(f, fl); break;
            case 3:
                for (k = 0; k < fl; k++)
                    for (j = 0; j < LETTERS; j++)
                        if (lower(f[k]) == (u8)g_letters[j].letter) m.flags |= g_letters[j].flag;
                break;
            default: break;
            }
            field++;
            start = i + 1;
            if (i == len) break;
        }
    }
    if (m.name[0] == '\0') return;
    if ((m.flags & WP_STYLE_SUPER) && (m.flags & WP_STYLE_SUB)) m.flags &= (u16)~WP_STYLE_SUB;
    set[slot - 1] = m;
}

void wp_type_macros_parse(const u8 *bytes, u32 len, wp_type_macro *set)
{
    u32 i, line = 0;

    wp_type_macros_clear(set);
    if (bytes == NULL) return;
    for (i = 0; i <= len; i++) {
        if (i == len || bytes[i] == '\n') {
            u32 l = i - line;
            if (l > 0 && bytes[line + l - 1] == '\r') l--;
            parse_line(bytes + line, l, set);
            line = i + 1;
        }
    }
}

static wp_bool put(u8 *out, u32 cap, u32 *n, const char *s, u32 len)
{
    if (*n + len > cap) return WP_FALSE;
    memcpy(out + *n, s, len);
    *n += len;
    return WP_TRUE;
}

static wp_bool put_str(u8 *out, u32 cap, u32 *n, const char *s)
{
    return put(out, cap, n, s, (u32)strlen(s));
}

u32 wp_type_macros_format(const wp_type_macro *set, u8 *out, u32 cap)
{
    static const char head[] = "# RetroWP style sheet: macroN=Name|Face|Points|Styles (b i u s + -), style=Name|key=value...\n";
    u32 n = 0, s, j;
    char num[16];

    if (!put_str(out, cap, &n, head)) return 0;
    for (s = 0; s < WP_TYPE_MACROS; s++) {
        const wp_type_macro *m = &set[s];
        u32 pts, k = 0;
        char tmp[8];

        if (m->name[0] == '\0') continue;
        /* "macro12=" */
        num[k++] = 'm'; num[k++] = 'a'; num[k++] = 'c'; num[k++] = 'r'; num[k++] = 'o';
        if (s + 1 >= 10) num[k++] = (char)('0' + (s + 1) / 10);
        num[k++] = (char)('0' + (s + 1) % 10);
        num[k++] = '=';
        if (!put(out, cap, &n, num, k) || !put_str(out, cap, &n, m->name) ||
            !put_str(out, cap, &n, "|") || !put_str(out, cap, &n, m->face) || !put_str(out, cap, &n, "|"))
            return 0;
        if (m->size_twips > 0) {
            pts = (u32)m->size_twips / 20u;
            k = 0;
            if (pts >= 100) tmp[k++] = (char)('0' + pts / 100);
            if (pts >= 10) tmp[k++] = (char)('0' + (pts / 10) % 10);
            tmp[k++] = (char)('0' + pts % 10);
            if ((u32)m->size_twips % 20u != 0) {
                tmp[k++] = '.';
                tmp[k++] = (char)('0' + ((u32)m->size_twips % 20u) / 2u);
            }
            if (!put(out, cap, &n, tmp, k)) return 0;
        }
        if (!put_str(out, cap, &n, "|")) return 0;
        for (j = 0; j < LETTERS; j++)
            if ((m->flags & g_letters[j].flag) && !put(out, cap, &n, &g_letters[j].letter, 1)) return 0;
        if (!put_str(out, cap, &n, "\n")) return 0;
    }
    return n;
}

wp_status wp_type_macros_path(const char *config_path, char *out, u32 cap)
{
    u32 len;

    if (config_path == NULL) return WP_RANGE;
    len = (u32)strlen(config_path);
    if (len < 3 || len + 1 > cap) return WP_RANGE;
    if (lower((u8)config_path[len - 3]) != 'c' || lower((u8)config_path[len - 2]) != 'f' ||
        lower((u8)config_path[len - 1]) != 'g') return WP_RANGE;
    memcpy(out, config_path, len + 1);
    out[len - 3] = (config_path[len - 3] == 'C') ? 'S' : 's';
    out[len - 2] = (config_path[len - 2] == 'F') ? 'T' : 't';
    out[len - 1] = (config_path[len - 1] == 'G') ? 'Y' : 'y';
    return WP_OK;
}

/* The whole of the file at `path`, up to FILE_MAX, in a mem_alloc'd
   buffer (*len its bytes); NULL if there is none or it cannot be read. */
static u8 *read_file(const char *path, u32 *len)
{
    plat_file *f;
    wp_bool exists = WP_FALSE;
    u32 size = 0, got = 0;
    u8 *buf;

    *len = 0;
    if (plat_file_exists(path, &exists) != WP_OK || !exists) return NULL;
    if (plat_file_open(path, PLAT_FILE_READ, &f) != WP_OK) return NULL;
    if (plat_file_size(f, &size) != WP_OK) size = 0;
    if (size > FILE_MAX) size = FILE_MAX;
    buf = (u8 *)mem_alloc(size > 0 ? size : 1u);
    if (buf != NULL && plat_file_read(f, buf, size, &got) != WP_OK) { mem_free(buf); buf = NULL; }
    plat_file_close(f);
    *len = got;
    return buf;
}

static wp_bool is_style_line(const u8 *s, u32 len)
{
    static const char key[] = "style=";
    u32 i;
    while (len > 0 && is_space(s[0])) { s++; len--; }
    if (len <= 6) return WP_FALSE;
    for (i = 0; i < 6; i++) if (lower(s[i]) != (u8)key[i]) return WP_FALSE;
    return WP_TRUE;
}

/* The style= lines of [in, in+len) appended to out (cap) at *n, each
   ended "\n"; WP_FALSE if they do not fit. */
static wp_bool keep_style_lines(const u8 *in, u32 len, u8 *out, u32 cap, u32 *n)
{
    u32 i, line = 0;
    for (i = 0; i <= len; i++) {
        if (i == len || in[i] == '\n') {
            u32 l = i - line;
            if (l > 0 && in[line + l - 1] == '\r') l--;
            if (is_style_line(in + line, l)) {
                if (*n + l + 1 > cap) return WP_FALSE;
                memcpy(out + *n, in + line, l);
                *n += l;
                out[(*n)++] = '\n';
            }
            line = i + 1;
        }
    }
    return WP_TRUE;
}

static wp_status write_file(const char *path, const u8 *buf, u32 n)
{
    plat_file *f;
    wp_status st;
    if (plat_file_open(path, PLAT_FILE_WRITE, &f) != WP_OK) return WP_ERR;
    st = plat_file_write(f, buf, n);
    plat_file_close(f);
    return st;
}

/* A sheet: `set`'s macros, then the style lines of [styles, +len). */
static wp_status write_sheet(const char *path, const wp_type_macro *set, const u8 *styles, u32 styles_len)
{
    u8 *buf = (u8 *)mem_alloc(FILE_MAX);
    u32 n;
    wp_status st = WP_RANGE;

    if (buf == NULL) return WP_NOMEM;
    n = wp_type_macros_format(set, buf, FILE_MAX);
    if (n > 0 && keep_style_lines(styles, styles_len, buf, FILE_MAX, &n)) st = write_file(path, buf, n);
    mem_free(buf);
    return st;
}

static void load(wp_app_ctx *ctx)
{
    char path[WP_APP_PATH_MAX];
    u32 got = 0;
    u8 *buf;

    g_loaded = WP_TRUE;
    wp_type_macros_clear(g_macros);
    if (wp_type_macros_path(ctx->config_path, path, (u32)sizeof(path)) != WP_OK) return;
    buf = read_file(path, &got);
    if (buf == NULL) return;
    wp_type_macros_parse(buf, got, g_macros);
    mem_free(buf);
}

wp_type_macro *wp_type_macros(wp_app_ctx *ctx)
{
    if (!g_loaded) load(ctx);
    return g_macros;
}

wp_status wp_type_macros_save(wp_app_ctx *ctx)
{
    char path[WP_APP_PATH_MAX];
    u32 got = 0;
    u8 *old;
    wp_status st;

    if (wp_type_macros_path(ctx->config_path, path, (u32)sizeof(path)) != WP_OK) return WP_ERR;
    old = read_file(path, &got);   /* the default sheet's styles stay */
    st = write_sheet(path, wp_type_macros(ctx), old != NULL ? old : (const u8 *)"", old != NULL ? got : 0);
    if (old != NULL) mem_free(old);
    return st;
}

void wp_style_sheet_new_document(wp_app_ctx *ctx)
{
    char path[WP_APP_PATH_MAX];
    u32 got = 0, defined = 0;
    u8 *buf;
    u8 was = ctx->doc->modified;

    if (wp_type_macros_path(ctx->config_path, path, (u32)sizeof(path)) != WP_OK) return;
    buf = read_file(path, &got);
    if (buf == NULL) return;
    (void)wp_stylefile_read(ctx->doc, buf, got, &defined);
    ctx->doc->modified = was;   /* a new document is still unchanged */
    mem_free(buf);
}

/* Style Sheet > Load: the file's type macros become the writer's (when
   it has any), its styles the document's, and it the default sheet. */
static wp_status load_sheet(wp_app_ctx *ctx)
{
    char path[WP_APP_PATH_MAX], def[WP_APP_PATH_MAX];
    static wp_type_macro incoming[WP_TYPE_MACROS];
    u32 got = 0, i, macros = 0, styles = 0, line = 0, defined = 0;
    u8 *buf;
    wp_status st = WP_OK;

    if (ctx->pick_path == NULL || !ctx->pick_path(ctx, WP_FALSE, path, (u32)sizeof(path))) return WP_OK;
    buf = read_file(path, &got);
    if (buf == NULL) {
        wp_action_tell(ctx, "Couldn't read that file");
        return WP_OK;
    }
    wp_type_macros_parse(buf, got, incoming);
    for (i = 0; i < WP_TYPE_MACROS; i++) if (incoming[i].name[0] != '\0') macros++;
    for (i = 0; i <= got; i++) {
        if (i == got || buf[i] == '\n') {
            if (is_style_line(buf + line, i - line)) styles++;
            line = i + 1;
        }
    }
    if (macros == 0 && styles == 0) {
        mem_free(buf);
        wp_action_tell(ctx, "That file has no styles or type macros");
        return WP_OK;
    }
    if (macros > 0) {
        (void)wp_type_macros(ctx);
        memcpy(g_macros, incoming, sizeof(g_macros));
    }
    if (ctx->doc_loaded && styles > 0) {
        st = wp_stylefile_read(ctx->doc, buf, got, &defined);
        if (defined > 0) wp_document_mark_modified(ctx->doc);
    }
    if (wp_type_macros_path(ctx->config_path, def, (u32)sizeof(def)) == WP_OK &&
        write_sheet(def, wp_type_macros(ctx), buf, got) != WP_OK) {
        wp_action_tell(ctx, "Loaded, but it could not be made the default");
    }
    mem_free(buf);
    if (st == WP_NOMEM) wp_action_tell(ctx, "Not enough memory for every style");
    return WP_OK;
}

/* Style Sheet > Save: the writer's type macros and the document's
   styles, to a file of the writer's choosing. */
static wp_status save_sheet(wp_app_ctx *ctx)
{
    char path[WP_APP_PATH_MAX];
    u8 *styles;
    u32 n = 0;
    wp_status st;

    if (ctx->pick_path == NULL || !ctx->pick_path(ctx, WP_TRUE, path, (u32)sizeof(path))) return WP_OK;
    styles = (u8 *)mem_alloc(FILE_MAX);
    if (styles == NULL) {
        wp_action_tell(ctx, "Not enough memory to save the style sheet");
        return WP_OK;
    }
    st = ctx->doc_loaded ? wp_stylefile_format(ctx->doc, styles, FILE_MAX, &n) : WP_OK;
    if (st == WP_OK) st = write_sheet(path, wp_type_macros(ctx), styles, n);
    mem_free(styles);
    if (st != WP_OK) wp_action_tell(ctx, "The style sheet could not be saved");
    return WP_OK;
}

wp_status wp_style_sheet_dialog(wp_app_ctx *ctx)
{
    static const char *const opts[] = { "Load Style Sheet...", "Save Style Sheet..." };
    const u8 *labels[2];
    u32 lens[2], chosen = 0;
    wp_bool cancelled = WP_TRUE;

    labels[0] = (const u8 *)opts[0]; lens[0] = (u32)strlen(opts[0]);
    labels[1] = (const u8 *)opts[1]; lens[1] = (u32)strlen(opts[1]);
    if (plat_dialog_choice(ctx->window, (const u8 *)"Style Sheet", 11, labels, lens, 2, 0,
                           &cancelled, &chosen) != WP_OK || cancelled) return WP_OK;
    return chosen == 0 ? load_sheet(ctx) : save_sheet(ctx);
}

const char *wp_type_macro_key(u32 slot)
{
    static const char *const keys[WP_TYPE_MACROS] = {
        "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10",
        "Shift+F1", "Shift+F2", "Shift+F3", "Shift+F4", "Shift+F5",
        "Shift+F6", "Shift+F7", "Shift+F8", "Shift+F9", "Shift+F10"
    };
    return slot < WP_TYPE_MACROS ? keys[slot] : "";
}

wp_status wp_type_macro_apply(wp_app_ctx *ctx, u32 slot)
{
    const wp_type_macro *m;
    wp_selection sel;
    wp_style_delta delta;
    wp_font font = 0;
    wp_status st;

    if (slot >= WP_TYPE_MACROS || ctx->doc == NULL) return WP_RANGE;
    m = &wp_type_macros(ctx)[slot];
    if (m->name[0] == '\0') {
        char msg[48];
        strcpy(msg, "No type macro on ");
        strcat(msg, wp_type_macro_key(slot));
        wp_action_tell(ctx, msg);
        return WP_OK;
    }
    if (m->face[0] != '\0') {
        u32 fl = (u32)strlen(m->face);
        st = wp_document_font_find_or_add(ctx->doc, (const u8 *)m->face, fl,
                                          wp_font_family_guess((const u8 *)m->face, fl), &font);
        if (st != WP_OK) return st;
    }

    if (ctx->journal != NULL && wp_keymap_selection(ctx, &sel)) {
        memset(&delta, 0, sizeof(delta));
        delta.flags_set = m->flags;
        delta.flags_clear = (u16)(ALL_STYLES & ~m->flags);
        delta.size_twips = m->size_twips;
        delta.set_font = (u8)(m->face[0] != '\0');
        delta.font = font;
        return wp_edit_style_range(ctx->doc, ctx->journal, sel.anchor, sel.caret, &delta);
    }
    ctx->style_flags = (u16)((ctx->style_flags & ~ALL_STYLES) | m->flags);
    if (m->size_twips > 0) ctx->current_size_twips = m->size_twips;
    if (m->face[0] != '\0') ctx->current_font = font;
    wp_action_arm_input_style(ctx);
    return WP_OK;
}

/* -- The dialogs ----------------------------------------------------- */

/* A page of the choice dialog: eight entries and More..., the ceiling
   the ST's and DOS's choice dialogs have (actions.c's Font...). */
#define PAGE 8
#define LABEL_MAX (WP_TYPE_NAME_MAX + 12)

static void slot_label(const wp_type_macro *m, u32 slot, char *out)
{
    strcpy(out, wp_type_macro_key(slot));
    strcat(out, "  ");
    strcat(out, m->name[0] != '\0' ? m->name : "(empty)");
}

/* Which slot: all twenty, paged. *slot_out, or WP_FALSE on Cancel. */
static wp_bool pick_slot(wp_app_ctx *ctx, const char *title, u32 *slot_out)
{
    static char text[PAGE][LABEL_MAX];
    const u8 *labels[PAGE + 1];
    u32 lens[PAGE + 1];
    u32 first = 0;
    wp_type_macro *set = wp_type_macros(ctx);

    for (;;) {
        u32 n = 0, i, chosen = 0;
        wp_bool cancelled = WP_TRUE;

        for (i = first; i < WP_TYPE_MACROS && n < PAGE; i++, n++) {
            slot_label(&set[i], i, text[n]);
            labels[n] = (const u8 *)text[n];
            lens[n] = (u32)strlen(text[n]);
        }
        labels[n] = (const u8 *)"More...";
        lens[n] = 7;
        if (plat_dialog_choice(ctx->window, (const u8 *)title, (u32)strlen(title), labels, lens,
                               n + 1u, 0, &cancelled, &chosen) != WP_OK || cancelled) return WP_FALSE;
        if (chosen == n) {
            first += PAGE;
            if (first >= WP_TYPE_MACROS) first = 0;
            continue;
        }
        *slot_out = first + chosen;
        return WP_TRUE;
    }
}

/* Define: the slot's name, face, size and styles in one form. */
static wp_status define(wp_app_ctx *ctx)
{
    static const char *const onoff[] = { "Off", "On" };
    static const char *const script[] = { "Normal", "Superscript", "Subscript" };
    char name[WP_TYPE_NAME_MAX + 1], face[WP_TYPE_FACE_MAX + 1], size[8];
    plat_form_field f[9];
    wp_type_macro *m, old;
    wp_bool cancelled = WP_TRUE;
    u32 slot, i, k;
    wp_status st;
    char title[32];

    if (!pick_slot(ctx, "Define Type Macro", &slot)) return WP_OK;
    m = &wp_type_macros(ctx)[slot];
    old = *m;

    strcpy(name, m->name);
    strcpy(face, m->face);
    size[0] = '\0';
    if (m->size_twips > 0) {
        u32 pts = (u32)m->size_twips / 20u;
        k = 0;
        if (pts >= 100) size[k++] = (char)('0' + pts / 100);
        if (pts >= 10) size[k++] = (char)('0' + (pts / 10) % 10);
        size[k++] = (char)('0' + pts % 10);
        if ((u32)m->size_twips % 20u != 0) {
            size[k++] = '.';
            size[k++] = (char)('0' + ((u32)m->size_twips % 20u) / 2u);
        }
        size[k] = '\0';
    }

    memset(f, 0, sizeof(f));
    f[0].kind = PLAT_FORM_TEXT;   f[0].label = "Name";      f[0].text = name; f[0].text_cap = (u32)sizeof(name);
    f[1].kind = PLAT_FORM_TEXT;   f[1].label = "Font";      f[1].text = face; f[1].text_cap = (u32)sizeof(face);
    f[2].kind = PLAT_FORM_TEXT;   f[2].label = "Size (pt)"; f[2].text = size; f[2].text_cap = (u32)sizeof(size);
    for (i = 0; i < 5; i++) {
        static const char *const labels[] = { "Bold", "Italic", "Underline", "Strikeout", "Outline" };
        static const u16 flags[] = { WP_STYLE_BOLD, WP_STYLE_ITALIC, WP_STYLE_UNDERLINE, WP_STYLE_STRIKE,
                                     WP_STYLE_OUTLINE };
        f[3 + i].kind = PLAT_FORM_CHOICE;
        f[3 + i].label = labels[i];
        f[3 + i].options = onoff;
        f[3 + i].option_count = 2;
        f[3 + i].index = (m->flags & flags[i]) ? 1u : 0u;
    }
    f[8].kind = PLAT_FORM_CHOICE;
    f[8].label = "Position";
    f[8].options = script;
    f[8].option_count = 3;
    f[8].index = (m->flags & WP_STYLE_SUPER) ? 1u : (m->flags & WP_STYLE_SUB) ? 2u : 0u;

    strcpy(title, "Type Macro ");
    strcat(title, wp_type_macro_key(slot));
    st = plat_dialog_form(ctx->window, (const u8 *)title, (u32)strlen(title), f, 9, &cancelled);
    if (st != WP_OK || cancelled) return st == WP_UNSUPPORTED ? WP_OK : st;

    copy_trimmed(m->name, (u32)sizeof(m->name), (const u8 *)name, (u32)strlen(name));
    copy_trimmed(m->face, (u32)sizeof(m->face), (const u8 *)face, (u32)strlen(face));
    m->size_twips = points_to_twips((const u8 *)size, (u32)strlen(size));
    m->flags = 0;
    if (f[3].index) m->flags |= WP_STYLE_BOLD;
    if (f[4].index) m->flags |= WP_STYLE_ITALIC;
    if (f[5].index) m->flags |= WP_STYLE_UNDERLINE;
    if (f[6].index) m->flags |= WP_STYLE_STRIKE;
    if (f[7].index) m->flags |= WP_STYLE_OUTLINE;
    if (f[8].index == 1) m->flags |= WP_STYLE_SUPER;
    if (f[8].index == 2) m->flags |= WP_STYLE_SUB;
    if (m->name[0] == '\0') memset(m, 0, sizeof(*m));   /* no name: the slot emptied */

    if (wp_type_macros_save(ctx) != WP_OK) {
        *m = old;
        wp_action_tell(ctx, "The type macros could not be saved");
        return WP_OK;
    }
    return WP_OK;
}

wp_status wp_type_macros_dialog(wp_app_ctx *ctx)
{
    static char text[WP_TYPE_MACROS][LABEL_MAX];
    static u8 which[WP_TYPE_MACROS];
    const u8 *labels[PAGE + 1];
    u32 lens[PAGE + 1];
    wp_type_macro *set;
    u32 defined = 0, first = 0, i;

    if (ctx->doc == NULL) return WP_OK;
    set = wp_type_macros(ctx);
    for (i = 0; i < WP_TYPE_MACROS; i++) {
        if (set[i].name[0] == '\0') continue;
        slot_label(&set[i], i, text[defined]);
        which[defined++] = (u8)i;
    }

    /* The defined ones, then Define...: eight of them when that is all,
       else seven to a page with More..., inside the nine a choice holds. */
    for (;;) {
        u32 n = 0, chosen = 0, define_at, more_at = 0xFFFFu;
        u32 per = (defined <= PAGE) ? PAGE : PAGE - 1u;
        wp_bool cancelled = WP_TRUE;

        for (i = first; i < defined && n < per; i++, n++) {
            labels[n] = (const u8 *)text[i];
            lens[n] = (u32)strlen(text[i]);
        }
        define_at = n;
        labels[n] = (const u8 *)"Define...";
        lens[n++] = 9;
        if (defined > PAGE) {
            more_at = n;
            labels[n] = (const u8 *)"More...";
            lens[n++] = 7;
        }
        if (plat_dialog_choice(ctx->window, (const u8 *)"Type Macros", 11, labels, lens, n, 0,
                               &cancelled, &chosen) != WP_OK || cancelled) return WP_OK;
        if (chosen == define_at) return define(ctx);
        if (chosen == more_at) {
            first += per;
            if (first >= defined) first = 0;
            continue;
        }
        return wp_type_macro_apply(ctx, which[first + chosen]);
    }
}
