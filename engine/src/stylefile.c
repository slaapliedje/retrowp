/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Style sheet files (M30 T30.2): stylefile.h. */
#include <string.h>
#include "stylefile.h"
#include "styles.h"
#include "strpool.h"

static const struct { char letter; u16 flag; } g_letters[] = {
    { 'b', WP_STYLE_BOLD }, { 'i', WP_STYLE_ITALIC }, { 'u', WP_STYLE_UNDERLINE },
    { 's', WP_STYLE_STRIKE }, { 'o', WP_STYLE_OUTLINE },
    { '+', WP_STYLE_SUPER }, { '-', WP_STYLE_SUB }
};
#define LETTERS ((u32)(sizeof(g_letters) / sizeof(g_letters[0])))

static const char *const g_aligns[4] = { "left", "center", "right", "justify" };
static const char g_tab_kinds[4] = { 'L', 'C', 'R', 'D' };

/* -- Writing ----------------------------------------------------------- */

typedef struct {
    u8 *out;
    u32 cap;
    u32 len;
    wp_bool full;
} sink;

static void put(sink *s, const u8 *p, u32 n)
{
    if (s->full || s->cap - s->len < n) { s->full = WP_TRUE; return; }
    memcpy(s->out + s->len, p, n);
    s->len += n;
}

static void puts_(sink *s, const char *p) { put(s, (const u8 *)p, (u32)strlen(p)); }

static void put_int(sink *s, i32 v)
{
    char buf[12];
    u32 n = 0, u;
    char tmp[12];
    u32 t = 0;

    if (v < 0) { buf[n++] = '-'; u = (u32)(-(v + 1)) + 1u; } else u = (u32)v;
    do { tmp[t++] = (char)('0' + u % 10u); u /= 10u; } while (u > 0 && t < sizeof(tmp));
    while (t > 0) buf[n++] = tmp[--t];
    put(s, (const u8 *)buf, n);
}

static void put_field(sink *s, const char *key, i32 v)
{
    if (v == 0) return;
    puts_(s, "|");
    puts_(s, key);
    puts_(s, "=");
    put_int(s, v);
}

static void put_hex2(sink *s, u8 v)
{
    static const char digits[] = "0123456789abcdef";
    u8 b[2];
    b[0] = (u8)digits[v >> 4];
    b[1] = (u8)digits[v & 15];
    put(s, b, 2);
}

static void put_style(sink *s, const wp_document *doc, u16 id)
{
    const wp_named_style *ns = &doc->named[id];
    const wp_para_style *ps = wp_document_pstyle_get(doc, ns->para);
    const wp_char_style *cs = wp_document_cstyle_get(doc, ns->chars);
    const wp_font_desc *fd;
    const u8 *name;
    u32 n, i;

    if (ps == NULL || cs == NULL) return;
    name = wp_style_name(doc, id, &n);
    if (name == NULL || n == 0) return;
    puts_(s, "style=");
    for (i = 0; i < n; i++) put(s, name[i] == '|' ? (const u8 *)"/" : &name[i], 1);

    fd = wp_document_font_get(doc, cs->font);
    if (fd != NULL && fd->name.length > 0) {
        const u8 *face = wp_strpool_get(&doc->strings, fd->name);
        puts_(s, "|font=");
        for (i = 0; face != NULL && i < fd->name.length; i++) {
            put(s, face[i] == '|' ? (const u8 *)"/" : &face[i], 1);
        }
    }
    if (cs->size_twips > 0) {
        puts_(s, "|size=");
        put_int(s, cs->size_twips / 20);
        if (cs->size_twips % 20 != 0) {
            char d[2];
            d[0] = '.';
            d[1] = (char)('0' + (cs->size_twips % 20) / 2);
            put(s, (const u8 *)d, 2);
        }
    }
    if (cs->flags != 0) {
        puts_(s, "|styles=");
        for (i = 0; i < LETTERS; i++) {
            if (cs->flags & g_letters[i].flag) put(s, (const u8 *)&g_letters[i].letter, 1);
        }
    }
    if (cs->color_r != 0 || cs->color_g != 0 || cs->color_b != 0) {
        puts_(s, "|color=");
        put_hex2(s, cs->color_r);
        put_hex2(s, cs->color_g);
        put_hex2(s, cs->color_b);
    }
    if (ps->align != WP_ALIGN_LEFT && ps->align < 4) {
        puts_(s, "|align=");
        puts_(s, g_aligns[ps->align]);
    }
    put_field(s, "left", ps->indent_left);
    put_field(s, "right", ps->indent_right);
    put_field(s, "first", ps->indent_first);
    put_field(s, "before", ps->space_before);
    put_field(s, "after", ps->space_after);
    put_field(s, "line", ps->line_spacing);
    put_field(s, "break", (i32)ps->page_break_before);
    if (ps->tab_count > 0) {
        puts_(s, "|tabs=");
        for (i = 0; i < ps->tab_count && i < WP_MAX_TABS; i++) {
            if (i > 0) puts_(s, ",");
            put(s, (const u8 *)&g_tab_kinds[ps->tab_kind[i] & 3], 1);
            if (ps->tab_leader[i] != (u8)WP_LEADER_NONE && ps->tab_leader[i] <= (u8)WP_LEADER_LINE)
                put(s, (const u8 *)&".-_"[ps->tab_leader[i] - 1], 1);   /* its leader */
            put_int(s, ps->tab_pos[i]);
        }
    }
    put_field(s, "border", (i32)ps->border_sides);
    put_field(s, "borderkind", (i32)ps->border_kind);
    put_field(s, "borderwidth", ps->border_width);
    put_field(s, "borderspace", ps->border_space);
    put_field(s, "shade", (i32)ps->shading);
    puts_(s, "\r\n");
}

wp_status wp_stylefile_format(const wp_document *doc, u8 *out, u32 cap, u32 *len)
{
    sink s;
    u16 id;

    s.out = out;
    s.cap = cap;
    s.len = 0;
    s.full = WP_FALSE;
    for (id = 1; id < doc->named_count; id++) put_style(&s, doc, id);
    if (len != NULL) *len = s.full ? 0 : s.len;
    return s.full ? WP_RANGE : WP_OK;
}

/* -- Reading ----------------------------------------------------------- */

static u8 lower(u8 c) { return (u8)((c >= 'A' && c <= 'Z') ? c + 32 : c); }

static wp_bool is_key(const u8 *s, u32 len, const char *key)
{
    u32 i, n = (u32)strlen(key);
    if (len != n) return WP_FALSE;
    for (i = 0; i < n; i++) if (lower(s[i]) != (u8)key[i]) return WP_FALSE;
    return WP_TRUE;
}

static void trim(const u8 **s, u32 *len)
{
    while (*len > 0 && ((*s)[0] == ' ' || (*s)[0] == '\t')) { (*s)++; (*len)--; }
    while (*len > 0 && ((*s)[*len - 1] == ' ' || (*s)[*len - 1] == '\t')) (*len)--;
}

/* A signed whole number from the start of [s, s+len); *used the bytes it took. */
static i32 read_int(const u8 *s, u32 len, u32 *used)
{
    u32 i = 0;
    i32 v = 0;
    wp_bool neg = WP_FALSE;

    if (i < len && (s[i] == '-' || s[i] == '+')) { neg = (wp_bool)(s[i] == '-'); i++; }
    while (i < len && s[i] >= '0' && s[i] <= '9' && v < 100000000L) { v = v * 10 + (i32)(s[i] - '0'); i++; }
    if (used != NULL) *used = i;
    return neg ? -v : v;
}

static i32 read_points(const u8 *s, u32 len)
{
    u32 used = 0;
    i32 whole = read_int(s, len, &used), half = 0;
    if (whole < 0) return 0;
    if (used < len && s[used] == '.' && used + 1 < len && s[used + 1] >= '0' && s[used + 1] <= '9') {
        half = (i32)(s[used + 1] - '0') * 2;
    }
    if (whole > 1638) return 0;
    return whole * 20 + half;
}

static u8 hexval(u8 c)
{
    c = lower(c);
    if (c >= '0' && c <= '9') return (u8)(c - '0');
    if (c >= 'a' && c <= 'f') return (u8)(c - 'a' + 10);
    return 0;
}

static void read_tabs(wp_para_style *ps, const u8 *s, u32 len)
{
    u32 i = 0;
    ps->tab_count = 0;
    while (i < len && ps->tab_count < WP_MAX_TABS) {
        u8 kind = WP_TAB_LEFT, leader = WP_LEADER_NONE, c = (u8)(lower(s[i]));
        u32 used = 0;
        i32 pos;
        if (c == 'l' || c == 'c' || c == 'r' || c == 'd') {
            kind = (u8)(c == 'c' ? WP_TAB_CENTER : c == 'r' ? WP_TAB_RIGHT : c == 'd' ? WP_TAB_DECIMAL : WP_TAB_LEFT);
            i++;
            /* Its leader, only after the letter: "L-720" is dashes, "-720" a
               negative position, as it always was. */
            if (i < len && (s[i] == '.' || s[i] == '-' || s[i] == '_')) {
                leader = (u8)(s[i] == '.' ? WP_LEADER_DOTS : s[i] == '-' ? WP_LEADER_DASHES : WP_LEADER_LINE);
                i++;
            }
        }
        pos = read_int(s + i, len - i, &used);
        i += used;
        if (used > 0 && pos >= 0 && (ps->tab_count == 0 || pos > ps->tab_pos[ps->tab_count - 1])) {
            ps->tab_kind[ps->tab_count] = kind;
            ps->tab_leader[ps->tab_count] = leader;
            ps->tab_pos[ps->tab_count] = pos;
            ps->tab_count++;
        }
        while (i < len && s[i] != ',') i++;
        if (i < len) i++;
    }
}

static wp_status read_line(wp_document *doc, const u8 *s, u32 len, u32 *defined)
{
    wp_para_style ps;
    wp_char_style cs;
    const u8 *name;
    u32 name_len = 0, i;
    wp_status st;
    u16 id;

    memset(&ps, 0, sizeof(ps));
    memset(&cs, 0, sizeof(cs));
    name = s;
    while (name_len < len && s[name_len] != '|') name_len++;
    i = name_len;
    trim(&name, &name_len);
    if (name_len == 0) return WP_OK;
    while (i < len) {
        const u8 *key, *val;
        u32 key_len = 0, val_len = 0;
        i++;   /* the '|' */
        key = s + i;
        while (i < len && s[i] != '|' && s[i] != '=') { i++; key_len++; }
        if (i >= len || s[i] != '=') continue;
        i++;
        val = s + i;
        while (i < len && s[i] != '|') { i++; val_len++; }
        trim(&key, &key_len);
        trim(&val, &val_len);
        if (is_key(key, key_len, "font")) {
            if (val_len > 0 && wp_document_font_find_or_add(doc, val, val_len, wp_font_family_guess(val, val_len),
                                                            &cs.font) != WP_OK) return WP_NOMEM;
        } else if (is_key(key, key_len, "size")) {
            cs.size_twips = read_points(val, val_len);
        } else if (is_key(key, key_len, "styles")) {
            u32 k, j;
            for (k = 0; k < val_len; k++) {
                for (j = 0; j < LETTERS; j++) if (lower(val[k]) == (u8)g_letters[j].letter) cs.flags |= g_letters[j].flag;
            }
            if ((cs.flags & WP_STYLE_SUPER) && (cs.flags & WP_STYLE_SUB)) cs.flags &= (u16)~WP_STYLE_SUB;
        } else if (is_key(key, key_len, "color")) {
            if (val_len == 6) {
                cs.color_r = (u8)(hexval(val[0]) * 16 + hexval(val[1]));
                cs.color_g = (u8)(hexval(val[2]) * 16 + hexval(val[3]));
                cs.color_b = (u8)(hexval(val[4]) * 16 + hexval(val[5]));
            }
        } else if (is_key(key, key_len, "align")) {
            u8 a;
            for (a = 0; a < 4; a++) if (is_key(val, val_len, g_aligns[a])) ps.align = a;
        } else if (is_key(key, key_len, "tabs")) {
            read_tabs(&ps, val, val_len);
        } else {
            i32 v = read_int(val, val_len, NULL);
            if (is_key(key, key_len, "left")) ps.indent_left = v;
            else if (is_key(key, key_len, "right")) ps.indent_right = v;
            else if (is_key(key, key_len, "first")) ps.indent_first = v;
            else if (is_key(key, key_len, "before")) ps.space_before = v < 0 ? 0 : v;
            else if (is_key(key, key_len, "after")) ps.space_after = v < 0 ? 0 : v;
            else if (is_key(key, key_len, "line")) ps.line_spacing = v;
            else if (is_key(key, key_len, "break")) ps.page_break_before = (u8)(v == WP_BREAK_COLUMN ? WP_BREAK_COLUMN : v ? WP_BREAK_PAGE : 0);
            else if (is_key(key, key_len, "border")) ps.border_sides = (u8)(v & WP_BORDER_BOX);
            else if (is_key(key, key_len, "borderkind")) ps.border_kind = (u8)(v >= 0 && v <= WP_BORDER_THICK ? v : 0);
            else if (is_key(key, key_len, "borderwidth")) ps.border_width = v < 0 ? 0 : v;
            else if (is_key(key, key_len, "borderspace")) ps.border_space = v < 0 ? 0 : v;
            else if (is_key(key, key_len, "shade")) ps.shading = (u8)(v < 0 ? 0 : v > 100 ? 100 : v);
        }
    }
    st = wp_style_define(doc, name, name_len, &ps, &cs, &id);
    if (st == WP_OK && defined != NULL) (*defined)++;
    return st == WP_NOMEM ? WP_NOMEM : WP_OK;
}

wp_status wp_stylefile_read(wp_document *doc, const u8 *bytes, u32 len, u32 *defined)
{
    u32 i = 0;

    if (defined != NULL) *defined = 0;
    while (i < len) {
        u32 start = i, n;
        const u8 *line;
        while (i < len && bytes[i] != '\n' && bytes[i] != '\r') i++;
        line = bytes + start;
        n = i - start;
        while (i < len && (bytes[i] == '\n' || bytes[i] == '\r')) i++;
        trim(&line, &n);
        if (n > 6 && is_key(line, 6, "style=")) {
            if (read_line(doc, line + 6, n - 6, defined) == WP_NOMEM) return WP_NOMEM;
        }
    }
    return WP_OK;
}
