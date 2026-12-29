/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include <string.h>
#include "layout.h"
#include "platform.h"
#include "utf8.h"
#include "cjkbreak.h"
#include "growth_internal.h"

#define FONT_CACHE_SIZE 8

typedef struct {
    wp_cstyle  handle;
    plat_font *font;
    u16        flags;   /* the style's, for a raised or lowered run's shift */
} font_cache_entry;

typedef struct {
    font_cache_entry entries[FONT_CACHE_SIZE];
    u32 count;
} font_cache;

static void font_cache_close_all(font_cache *cache)
{
    u32 i;

    for (i = 0; i < cache->count; i++) plat_font_close(cache->entries[i].font);
    cache->count = 0;
}

wp_status wp_cstyle_font_open(const wp_document *doc, const wp_char_style *cs, plat_font **out)
{
    const wp_font_desc *fd = wp_document_font_get(doc, cs->font);
    u16 flags = (u16)(cs->flags & (PLAT_STYLE_BOLD | PLAT_STYLE_ITALIC | PLAT_STYLE_UNDERLINE | PLAT_STYLE_STRIKE |
                         PLAT_STYLE_OUTLINE));
    /* Raised or lowered text (a footnote's mark) is set two thirds the
       size, and moved off the line's baseline by wp_run_baseline_twips. */
    i32 size = (cs->flags & (WP_STYLE_SUPER | WP_STYLE_SUB)) ? (cs->size_twips * 2) / 3 : cs->size_twips;

    if (fd == NULL) return plat_font_open((const u8 *)"", 0, size, flags, out);
    flags = (u16)(flags | ((u16)(fd->family & 7u) << PLAT_FAMILY_SHIFT));
    return plat_font_open(wp_strpool_get(&doc->strings, fd->name), fd->name.length, size, flags, out);
}

/* Measures bytes[0..len) under cstyle `handle`'s font, returning its
   width and how far it reaches above the line's baseline and below it
   (descent+leading), a raised or lowered run's shift included. Opens/reuses a
   small per-relayout-call font cache; overflow past FONT_CACHE_SIZE
   distinct styles in one paragraph still works, just without caching
   (a temporary font is opened and closed for that one call). The face
   is the style's own (wp_cstyle_font_open); see docs/layout.md. A run
   with a wide character reaches as far as the font says one does
   (plat_font_metrics' wide_ascent, wide_descent), where that is further:
   a 16-row Kanji in a 13-pixel X font ran into the line above. */
static u8 has_wide(const u8 *bytes, u32 len);

static wp_status measure_and_height(font_cache *cache, wp_document *doc, wp_cstyle handle,
                                     const u8 *bytes, u32 len, i32 *width_out, i32 *ascent_out,
                                     i32 *below_out)
{
    plat_font *f = NULL;
    u16 flags = 0;
    wp_status st;
    plat_font_metrics metrics;
    wp_bool temp_font = WP_FALSE;
    u32 i;

    for (i = 0; i < cache->count; i++) {
        if (cache->entries[i].handle == handle) {
            f = cache->entries[i].font;
            flags = cache->entries[i].flags;
            break;
        }
    }

    if (f == NULL) {
        const wp_char_style *style = wp_document_cstyle_get(doc, handle);
        if (style == NULL) return WP_RANGE;

        st = wp_cstyle_font_open(doc, style, &f);
        if (st != WP_OK) return st;
        flags = style->flags;

        if (cache->count < FONT_CACHE_SIZE) {
            cache->entries[cache->count].handle = handle;
            cache->entries[cache->count].font = f;
            cache->entries[cache->count].flags = style->flags;
            cache->count++;
        } else {
            temp_font = WP_TRUE;
        }
    }

    st = plat_measure_text(f, bytes, len, width_out);
    if (st != WP_OK) {
        if (temp_font) plat_font_close(f);
        return st;
    }

    memset(&metrics, 0, sizeof(metrics));    /* wide_*: 0 unless the backend says */
    st = plat_font_metrics_get(f, &metrics);
    if (st != WP_OK) {
        if (temp_font) plat_font_close(f);
        return st;
    }
    {
        i32 shift = wp_run_baseline_shift_twips(flags, metrics.ascent);
        i32 asc = metrics.ascent, desc = metrics.descent;
        if ((metrics.wide_ascent > asc || metrics.wide_descent > desc) && has_wide(bytes, len)) {
            if (metrics.wide_ascent > asc) asc = metrics.wide_ascent;
            if (metrics.wide_descent > desc) desc = metrics.wide_descent;
        }
        *ascent_out = asc + (shift > 0 ? shift : 0);
        *below_out = desc + metrics.leading + (shift < 0 ? -shift : 0);
    }

    if (temp_font) plat_font_close(f);
    return WP_OK;
}

/* A raised run is lifted half its own (two-thirds size) ascent, about a
   third of the full face's; a lowered one dropped a third of it. */
i32 wp_run_baseline_shift_twips(u16 style_flags, i32 own_ascent_twips)
{
    if (style_flags & WP_STYLE_SUPER) return own_ascent_twips / 2;
    if (style_flags & WP_STYLE_SUB) return -(own_ascent_twips / 3);
    return 0;
}

i32 wp_run_baseline_twips(const wp_line *line, u16 style_flags, i32 own_ascent_twips)
{
    i32 shift = wp_run_baseline_shift_twips(style_flags, own_ascent_twips);
    i32 base = (line != NULL) ? line->text_ascent_twips : 0;

    if (base <= 0) base = own_ascent_twips + (shift > 0 ? shift : 0);
    return base - shift;
}

/* Three token classes: a word (anything but blank or tab), a run of
   blanks (one gap however many spaces), and a tab -- one tab per token,
   never merged, since each advances to its own stop. */
#define TOK_WORD  0
#define TOK_SPACE 1
#define TOK_TAB   2

typedef struct {
    u8  kind;
    u32 start_run, start_offset;
    u32 end_run, end_offset;
    i32 width;
    i32 ascent;   /* above the baseline */
    i32 below;    /* below it: descent and leading */
    u8  breakable; /* a word with a wide character: a line may break inside
                      it (cjkbreak.h), so it is split where it does not fit */
} token_t;

#define MAX_TOKENS 512

static u8 byte_class(u8 c)
{
    if (c == ' ') return TOK_SPACE;
    if (c == '\t') return TOK_TAB;
    return TOK_WORD;
}

/* Whether bytes hold a wide character (utf8.h): kana, Kanji ... */
static u8 has_wide(const u8 *bytes, u32 len)
{
    u32 pos = 0;

    while (pos < len) {
        u32 cp, n = utf8_decode(bytes + pos, len - pos, &cp);
        if (n == 0) { pos++; continue; }
        if (utf8_east_asian_wide(cp)) return 1;
        pos += n;
    }
    return 0;
}

/* Tokenizes para's concatenated text, from byte `offset` of run `r_idx`
   on, into word/space/tab tokens (see docs/layout.md for the
   merge-across-run-boundaries rule). Fills at most `cap` of them:
   *more_out is WP_TRUE when text was left, which relayout_para comes back
   for a line at a time, so a paragraph may be any length and the buffer
   stay as small as a 1 MB machine wants it. (It was cut off there until
   2026-12-25: past some 256 words a paragraph was neither shown nor
   printed.) A tab's width here is only its height carrier: where it ends
   depends on where it starts, which only the line breaker knows. */
static wp_status tokenize(wp_document *doc, const wp_paragraph *para, u32 r_idx, u32 offset,
                           font_cache *cache, token_t *tokens, u32 cap, u32 *out_count, wp_bool *more_out)
{
    u32 count = 0;

    *more_out = WP_FALSE;
    for (; r_idx < para->run_count; r_idx++, offset = 0) {
        const wp_run *run = &para->runs[r_idx];
        const u8 *bytes;

        if (offset >= run->text.length) continue;
        if (count >= cap) { *more_out = WP_TRUE; break; }
        bytes = wp_strpool_get(&doc->strings, run->text);

        while (offset < run->text.length) {
            u32 seg_start = offset;
            u8 seg_kind = byte_class(bytes[offset]);
            i32 width, asc, below;
            wp_status st;

            if (count >= cap) {
                *more_out = WP_TRUE;
                *out_count = count;
                return WP_OK;
            }
            offset = utf8_next(bytes, run->text.length, offset);
            if (seg_kind != TOK_TAB) {
                while (offset < run->text.length && byte_class(bytes[offset]) == seg_kind) {
                    offset = utf8_next(bytes, run->text.length, offset);
                }
            }

            if (seg_kind == TOK_TAB) {
                /* Height only: measure a blank so the tab's line is as
                   tall as its font, without asking the font for a
                   control character's glyph. */
                st = measure_and_height(cache, doc, run->style, (const u8 *)" ", 1, &width, &asc, &below);
                width = 0;
            } else {
                st = measure_and_height(cache, doc, run->style, bytes + seg_start,
                                         offset - seg_start, &width, &asc, &below);
            }
            if (st != WP_OK) return st;

            /* Consecutive fragments from the SAME run always alternate
               class (by construction of the while loop above), so
               matching the previous token's class here only happens
               when this fragment is the first one of a new run
               continuing the same class the previous run ended with --
               exactly the cross-run merge case. Tabs never merge. */
            if (count > 0 && seg_kind != TOK_TAB && tokens[count - 1].kind == seg_kind) {
                if (seg_kind == TOK_WORD) tokens[count - 1].breakable |= has_wide(bytes + seg_start, offset - seg_start);
                tokens[count - 1].end_run = r_idx;
                tokens[count - 1].end_offset = offset;
                tokens[count - 1].width += width;
                if (asc > tokens[count - 1].ascent) tokens[count - 1].ascent = asc;
                if (below > tokens[count - 1].below) tokens[count - 1].below = below;
            } else {
                tokens[count].kind = seg_kind;
                tokens[count].start_run = r_idx;
                tokens[count].start_offset = seg_start;
                tokens[count].end_run = r_idx;
                tokens[count].end_offset = offset;
                tokens[count].width = width;
                tokens[count].ascent = asc;
                tokens[count].below = below;
                tokens[count].breakable = (u8)(seg_kind == TOK_WORD ? has_wide(bytes + seg_start, offset - seg_start) : 0);
                count++;
            }
        }
    }

    *out_count = count;
    return WP_OK;
}

u8 wp_tab_leader_char(u8 leader)
{
    return leader == (u8)WP_LEADER_DOTS ? (u8)'.' : leader == (u8)WP_LEADER_DASHES ? (u8)'-'
         : leader == (u8)WP_LEADER_LINE ? (u8)'_' : (u8)0;
}

const u8 *wp_tab_leader_fill(u8 leader, i32 gap, i32 char_w, u32 *n_out, i32 *start_out)
{
    static u8 buf[WP_LEADER_MAX];
    u8 c = wp_tab_leader_char(leader);
    u32 n;

    *n_out = 0;
    *start_out = 0;
    if (c == 0 || char_w <= 0 || gap < 2 * char_w) return NULL;
    n = (u32)((gap - char_w) / char_w);
    if (n > WP_LEADER_MAX) n = WP_LEADER_MAX;
    memset(buf, c, n);
    *n_out = n;
    *start_out = gap - char_w / 2 - (i32)n * char_w;
    return buf;
}

i32 wp_tab_next_stop(const wp_para_style *pstyle, i32 x_twips, u8 *kind_out)
{
    return wp_tab_next_stop_leader(pstyle, x_twips, kind_out, NULL);
}

i32 wp_tab_next_stop_leader(const wp_para_style *pstyle, i32 x_twips, u8 *kind_out, u8 *leader_out)
{
    i32 last = 0;
    u8 i;

    if (kind_out != NULL) *kind_out = (u8)WP_TAB_LEFT;
    if (leader_out != NULL) *leader_out = (u8)WP_LEADER_NONE;
    if (pstyle != NULL) {
        for (i = 0; i < pstyle->tab_count && i < WP_MAX_TABS; i++) {
            if (pstyle->tab_pos[i] > x_twips) {
                if (kind_out != NULL) *kind_out = pstyle->tab_kind[i];
                if (leader_out != NULL) *leader_out = pstyle->tab_leader[i];
                return pstyle->tab_pos[i];
            }
            last = pstyle->tab_pos[i];
        }
    }
    /* Default stops continue past the last explicit one. */
    if (x_twips < last) x_twips = last;
    if (x_twips < 0) return 0;
    return (x_twips / WP_DEFAULT_TAB_TWIPS + 1) * WP_DEFAULT_TAB_TWIPS;
}

static wp_status line_array_ensure(wp_paragraph_layout *layout, u32 needed_count)
{
    u32 new_cap;
    void *new_mem;

    if (needed_count <= layout->line_capacity) return WP_OK;

    new_cap = wp_grow_capacity(layout->line_capacity, needed_count, 4);
    new_mem = mem_realloc(layout->lines,
                           layout->line_capacity * (u32)sizeof(wp_line),
                           new_cap * (u32)sizeof(wp_line));
    if (new_mem == NULL) return WP_NOMEM;

    layout->lines = (wp_line *)new_mem;
    layout->line_capacity = new_cap;
    return WP_OK;
}

/* The room for lines the paragraph turned out not to need, given back: a
   line's record is some hundred bytes and most paragraphs have fewer
   than the four room is first made for, which over a long document is
   more than its text. Laid out again to as many lines, nothing is
   allocated. A failure keeps the room. */
static void line_array_trim(wp_paragraph_layout *layout)
{
    void *less;

    if (layout->line_count == 0 || layout->line_count >= layout->line_capacity) return;
    less = mem_realloc(layout->lines, layout->line_capacity * (u32)sizeof(wp_line),
                       layout->line_count * (u32)sizeof(wp_line));
    if (less == NULL) return;
    layout->lines = (wp_line *)less;
    layout->line_capacity = layout->line_count;
}

static wp_status tab_array_ensure(wp_paragraph_layout *layout, u32 needed_count)
{
    u32 new_cap;
    void *new_mem;

    if (needed_count <= layout->tab_capacity) return WP_OK;

    new_cap = wp_grow_capacity(layout->tab_capacity, needed_count, 4);
    if (layout->tab_leaders != NULL) {
        /* Grown first, so a failure leaves both at the old capacity. */
        new_mem = mem_realloc(layout->tab_leaders, layout->tab_capacity, new_cap);
        if (new_mem == NULL) return WP_NOMEM;
        layout->tab_leaders = (u8 *)new_mem;
    }
    new_mem = mem_realloc(layout->tab_widths,
                           layout->tab_capacity * (u32)sizeof(i32),
                           new_cap * (u32)sizeof(i32));
    if (new_mem == NULL) return WP_NOMEM;   /* tab_leaders may be bigger: harmless */

    layout->tab_widths = (i32 *)new_mem;
    layout->tab_capacity = new_cap;
    return WP_OK;
}

/* Tab `at`'s leader into the layout: the array made only when the first
   leader comes, so a paragraph without one costs nothing. */
static wp_status tab_leader_set(wp_paragraph_layout *layout, u32 at, u8 leader)
{
    if (layout->tab_leaders == NULL) {
        if (leader == (u8)WP_LEADER_NONE) return WP_OK;
        layout->tab_leaders = (u8 *)mem_alloc(layout->tab_capacity);
        if (layout->tab_leaders == NULL) return WP_NOMEM;
        memset(layout->tab_leaders, 0, layout->tab_capacity);
    }
    layout->tab_leaders[at] = leader;
    return WP_OK;
}

/* The paragraph's spacing and indent, read once per relayout. */
typedef struct {
    u8  align;
    i32 indent_left, indent_right, indent_first;
    i32 space_before, space_after, line_spacing;
    i32 border_top, border_bottom;   /* a top or bottom rule and its spacing */
    const wp_para_style *pstyle;
    i32 content_width;
} para_geom;

/* The x (from the column's left edge) a line's content starts at before
   alignment, and the width it may fill. */
static i32 line_x0(const para_geom *g, wp_bool first) {
    return g->indent_left + (first ? g->indent_first : 0);
}
static i32 line_avail(const para_geom *g, wp_bool first) {
    return g->content_width - g->indent_left - g->indent_right - (first ? g->indent_first : 0);
}

/* A line box from the text's own height: line spacing first, then the
   paragraph's space above its first line and below its last. */
static void line_box(const para_geom *g, wp_line *line, i32 text_h, wp_bool first, wp_bool last)
{
    i32 box = text_h;

    if (g->line_spacing > 0) {
        box = (i32)(((long)text_h * (long)g->line_spacing) / 240L);
        if (box < text_h) box = text_h;
    } else if (g->line_spacing < 0 && -g->line_spacing > text_h) {
        box = -g->line_spacing;
    }
    line->text_height_twips = text_h;
    line->text_top_twips = first ? g->space_before + g->border_top : 0;
    line->height_twips = box + line->text_top_twips +
                         (last ? g->border_bottom + g->space_after : 0);
}

static void line_place(const para_geom *g, wp_line *line, wp_bool first)
{
    i32 avail = line_avail(g, first);
    i32 off = 0;

    if (g->align == WP_ALIGN_CENTER) off = (avail - line->width_twips) / 2;
    else if (g->align == WP_ALIGN_RIGHT) off = avail - line->width_twips;
    if (off < 0) off = 0;
    line->avail_twips = avail;
    line->x_twips = line_x0(g, first) + off;
}

static wp_status emit_line(wp_paragraph_layout *layout, u32 start_run, u32 start_offset,
                            u32 end_run, u32 end_offset, i32 width, i32 ascent, i32 below)
{
    i32 height = ascent + below;
    wp_status st;
    wp_line *line;

    st = line_array_ensure(layout, layout->line_count + 1);
    if (st != WP_OK) return st;

    line = &layout->lines[layout->line_count];
    line->start_run = start_run;
    line->start_offset = start_offset;
    line->end_run = end_run;
    line->end_offset = end_offset;
    line->width_twips = width;
    line->height_twips = height;
    line->text_height_twips = height;
    line->text_ascent_twips = ascent;
    line->text_top_twips = 0;
    line->x_twips = 0;
    line->avail_twips = width;
    line->first_tab = layout->tab_count;
    line->tab_count = 0;
    line->page = 0;
    line->page_start = WP_FALSE;
    line->flags = 0;
    line->advance_twips = height;
    line->cell_x0 = line->cell_x1 = 0;
    line->row_dy_twips = line->row_h_twips = 0;
    line->page_y_twips = line->frame_top_twips = 0;
    line->column = 0;
    line->col_x_twips = 0;
    layout->line_count++;
    return WP_OK;
}

/* A stop past the line's right end (the right indent) acts as a right
   tab there, as in other word processors: on paper that is a stop set
   past the margin, and in a view wrapped to a narrow window it keeps a
   contents line's number at the window's edge, its leader filling up to
   it, instead of breaking the line at the tab. */
static i32 clamp_stop(const para_geom *g, i32 stop, u8 *kind)
{
    i32 end = g->content_width - g->indent_right;

    if (stop > end) {
        stop = end;
        if (kind != NULL) *kind = (u8)WP_TAB_RIGHT;
    }
    return stop;
}

/* Second pass over one line's tokens [ts, te]: every tab's real advance
   now that the text after it is known (a right tab ends its segment at
   the stop, a centre tab centres it there; decimal is treated as right),
   the line's true width, and its tabs appended to the layout in order. */
static wp_status resolve_line_tabs(wp_paragraph_layout *layout, wp_line *line, const para_geom *g,
                                   token_t *tokens, u32 ts, u32 te, wp_bool first)
{
    i32 x0 = line_x0(g, first);
    i32 x = x0;
    u32 i;

    for (i = ts; i <= te; i++) {
        if (tokens[i].kind == TOK_TAB) {
            u8 kind, leader;
            i32 stop = clamp_stop(g, wp_tab_next_stop_leader(g->pstyle, x, &kind, &leader), &kind);
            i32 seg = 0, w;
            u32 j;
            wp_status st;

            for (j = i + 1; j <= te && tokens[j].kind != TOK_TAB; j++) seg += tokens[j].width;
            if (kind == (u8)WP_TAB_RIGHT || kind == (u8)WP_TAB_DECIMAL) w = stop - x - seg;
            else if (kind == (u8)WP_TAB_CENTER) w = stop - x - seg / 2;
            else w = stop - x;
            if (w < 0) w = 0;
            tokens[i].width = w;

            st = tab_array_ensure(layout, layout->tab_count + 1);
            if (st != WP_OK) return st;
            st = tab_leader_set(layout, layout->tab_count, leader);
            if (st != WP_OK) return st;
            layout->tab_widths[layout->tab_count++] = w;
            line->tab_count++;
        }
        x += tokens[i].width;
    }
    line->width_twips = x - x0;
    return WP_OK;
}

void wp_paragraph_layout_free(wp_paragraph *para)
{
    wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;

    if (layout == NULL) return;
    mem_free(layout->lines);
    if (layout->tab_widths != NULL) mem_free(layout->tab_widths);
    if (layout->tab_leaders != NULL) mem_free(layout->tab_leaders);
    mem_free(layout);
    para->layout = NULL;
}

/* Where a breakable word t (a run of Japanese, say) splits: the last
   place inside it a line may break (cjkbreak.h) with the part before it
   no wider than room, at *run_out and *off_out, that part's width in *w_out.
   With force, when nothing fits, the first place it may break at all,
   so an empty line takes at least that much rather than nothing. WP_FALSE
   when there is no such place: it is one unbreakable piece. Widths are
   the characters' own, summed. */
static wp_bool split_word(wp_document *doc, const wp_paragraph *para, font_cache *cache,
                          const token_t *t, i32 room, wp_bool force,
                          u32 *run_out, u32 *off_out, i32 *w_out)
{
    u32 r, prev = 0;
    i32 sum = 0;
    wp_bool have_prev = WP_FALSE, found = WP_FALSE;

    for (r = t->start_run; r <= t->end_run && r < para->run_count; r++) {
        const wp_run *run = &para->runs[r];
        const u8 *bytes = run->text.length > 0 ? wp_strpool_get(&doc->strings, run->text) : NULL;
        u32 o = r == t->start_run ? t->start_offset : 0;
        u32 end = r == t->end_run ? t->end_offset : run->text.length;

        while (bytes != NULL && o < end) {
            u32 cp, n = utf8_decode(bytes + o, end - o, &cp);
            i32 cw = 0, a, b;
            if (n == 0) { n = 1; cp = bytes[o]; }
            if (have_prev && wp_cjk_break_between(prev, cp)) {
                if (sum <= room || (force && !found)) {
                    *run_out = r;
                    *off_out = o;
                    *w_out = sum;
                    found = WP_TRUE;
                }
                if (sum > room) return found;
            }
            if (measure_and_height(cache, doc, run->style, bytes + o, n, &cw, &a, &b) != WP_OK) return found;
            sum += cw;
            prev = cp;
            have_prev = WP_TRUE;
            o += n;
        }
    }
    return found;
}

static wp_status relayout_para(wp_document *doc, wp_paragraph *para, i32 content_width_twips)
{
    wp_paragraph_layout *layout;
    font_cache cache;
    token_t *tokens;
    u32 token_count, token_cap;
    wp_status st;
    para_geom g;
    wp_bool have_line_content;
    wp_bool is_first_line;
    wp_bool more;
    u32 line_first_tok = 0, line_last_tok = 0;
    i32 line_width = 0, line_ascent = 0, line_below = 0;
    i32 pending_space_width = 0;
    u32 i;

    memset(&g, 0, sizeof(g));
    g.content_width = content_width_twips;
    g.pstyle = wp_document_pstyle_get(doc, para->style);
    if (g.pstyle != NULL) {
        g.align = g.pstyle->align;
        g.indent_left = g.pstyle->indent_left;
        g.indent_right = g.pstyle->indent_right;
        g.indent_first = g.pstyle->indent_first;
        g.space_before = g.pstyle->space_before;
        g.space_after = g.pstyle->space_after;
        g.line_spacing = g.pstyle->line_spacing;
        if (g.pstyle->border_sides & WP_BORDER_TOP)
            g.border_top = wp_border_thickness(g.pstyle) + g.pstyle->border_space;
        if (g.pstyle->border_sides & WP_BORDER_BOTTOM)
            g.border_bottom = wp_border_thickness(g.pstyle) + g.pstyle->border_space;
    }

    layout = (wp_paragraph_layout *)para->layout;
    if (layout == NULL) {
        layout = (wp_paragraph_layout *)mem_alloc((u32)sizeof(wp_paragraph_layout));
        if (layout == NULL) return WP_NOMEM;
        memset(layout, 0, sizeof(*layout));
        para->layout = layout;
    } else {
        layout->line_count = 0; /* reuse the allocated arrays; rebuild in place */
        layout->tab_count = 0;
    }
    layout->wrap_twips = content_width_twips;

    if (para->kind == (u8)WP_PARA_IMAGE) {
        /* M15: a fixed-size, non-flowing block -- exactly one line sized
           from the registered descriptor's own display box, no font
           measurement, tokenize() never invoked. No text wraps around an
           image (docs/document-model.md's Image section); it is placed
           by the paragraph's indent and alignment and spaced like any
           other paragraph. A missing/invalid handle degrades to a
           zero-size line rather than failing relayout outright. */
        const wp_image_desc *desc = wp_document_image_get(doc, para->image);
        i32 w = (desc != NULL) ? desc->display_width_twips : 0;
        i32 h = (desc != NULL) ? desc->display_height_twips : 0;
        para_geom ig = g;

        ig.line_spacing = 0;   /* a picture is as tall as it is */
        st = emit_line(layout, 0, 0, 0, 0, w, h, 0);
        if (st != WP_OK) return st;
        line_box(&ig, &layout->lines[0], h, WP_TRUE, WP_TRUE);
        line_place(&ig, &layout->lines[0], WP_TRUE);

        line_array_trim(layout);
        para->layout_dirty = WP_FALSE;
        return WP_OK;
    }

    /* HEAP, not stack. This was `token_t tokens[MAX_TOKENS]` -- a single
       ~14KB automatic array (512 entries x 28 bytes), which is more
       stack than some of this project's own targets give a process in
       total. AmigaOS hands a RUN-launched program 4096 bytes; measured
       on target, 1292 of those were already in use by the time MUI's
       draw callback reached this function, leaving ~2.8KB for a 14KB
       frame. The result was a ~5x overflow that scribbled over whatever
       lived below the stack -- surviving harmlessly when that memory
       happened to be dead, and producing wild jumps into garbage when it
       was not, which is why RetroWP crashed on roughly 17 of 18 Amiga
       boots with an illegal instruction at a different address each time
       and sometimes took an unrelated task (IPrefs) down with it.
       Allocated after the image-paragraph branch above, so an image
       paragraph -- which never tokenizes -- pays nothing.

       Sized to the paragraph, not to MAX_TOKENS: a token is at least one
       byte of text, so a paragraph has no more tokens than bytes. A
       table cell's few words then ask for a few hundred bytes, not 15 KB
       each -- on DOS, whose 640 KB holds a 590 KB program, the 15 KB
       block was refused when the free memory was there but in smaller
       pieces, and the character sheet would not open (2026-12-01, and
       again 2026-12-12 for 528 bytes of new code). */
    {
        u32 r, bytes = 0;
        for (r = 0; r < para->run_count; r++) bytes += para->runs[r].text.length;
        token_cap = bytes < MAX_TOKENS ? bytes : MAX_TOKENS;
        if (token_cap == 0) token_cap = 1;
    }
    tokens = (token_t *)mem_alloc((u32)(sizeof(token_t) * token_cap));
    if (tokens == NULL) return WP_NOMEM;

    cache.count = 0;
    st = tokenize(doc, para, 0, 0, &cache, tokens, token_cap, &token_count, &more);
    if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }

    if (token_count == 0) {
        /* Empty paragraph: exactly one zero-width line, sized by the
           first run's style if any exists, else the document default. */
        wp_cstyle style = (para->run_count > 0) ? para->runs[0].style : doc->default_cstyle;
        i32 dummy_width, asc, below;

        st = measure_and_height(&cache, doc, style, (const u8 *)"", 0, &dummy_width, &asc, &below);
        if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }

        st = emit_line(layout, 0, 0, 0, 0, 0, asc, below);
        font_cache_close_all(&cache);
        mem_free(tokens);
        if (st != WP_OK) return st;
        line_box(&g, &layout->lines[0], asc + below, WP_TRUE, WP_TRUE);
        line_place(&g, &layout->lines[0], WP_TRUE);

        line_array_trim(layout);
        para->layout_dirty = WP_FALSE;
        return WP_OK;
    }

    have_line_content = WP_FALSE;
    is_first_line = WP_TRUE;

    /* Pass one: greedy wrap. A tab is content (it can begin a line, which
       is how a tabbed first line gets its indent) and is sized as a left
       tab from wherever it starts; pass two corrects right and centre
       tabs once the text after them is known. Blanks at a line's start
       and end belong to no line, as before. */
  wrap:
    for (i = 0; i < token_count; i++) {
        token_t *t = &tokens[i];
        i32 available;

        if (t->kind == TOK_SPACE) {
            pending_space_width = t->width;
            continue;
        }

        available = line_avail(&g, is_first_line);

        if (t->kind == TOK_TAB) {
            i32 at = line_x0(&g, is_first_line) +
                     (have_line_content ? line_width + pending_space_width : 0);
            i32 stop = wp_tab_next_stop(g.pstyle, at, NULL);

            if (stop > g.content_width - g.indent_right) {
                /* A right tab at the line's end (clamp_stop): room for
                   the text after it, up to the next tab, so the line
                   breaks only if that text does not fit either. */
                i32 seg = 0;
                u32 j;
                for (j = i + 1; j < token_count && tokens[j].kind != TOK_TAB; j++) seg += tokens[j].width;
                t->width = clamp_stop(&g, stop, NULL) - at - seg;
                if (t->width < 0) t->width = 0;
            } else {
                t->width = stop - at;
            }
        }

        /* Japanese has no spaces to break at: a word holding wide text
           that does not fit is split where a line may break inside it,
           the part that fits ending this line and the rest taken again
           for the next. With nowhere it fits, the line ends before it
           and it is tried on an empty line. */
        if (t->breakable && (have_line_content ? line_width + pending_space_width : 0) + t->width > available) {
            i32 used = have_line_content ? line_width + pending_space_width : 0;
            u32 sr = 0, so = 0;
            i32 sw = 0;
            if (split_word(doc, para, &cache, t, available - used, (wp_bool)!have_line_content, &sr, &so, &sw)) {
                i32 rest = t->width - sw;
                if (!have_line_content) {
                    line_first_tok = i;
                    line_ascent = t->ascent;
                    line_below = t->below;
                } else {
                    if (t->ascent > line_ascent) line_ascent = t->ascent;
                    if (t->below > line_below) line_below = t->below;
                }
                t->width = sw;
                st = emit_line(layout, tokens[line_first_tok].start_run, tokens[line_first_tok].start_offset,
                                sr, so, used + sw, line_ascent, line_below);
                if (st == WP_OK) {
                    st = resolve_line_tabs(layout, &layout->lines[layout->line_count - 1], &g,
                                           tokens, line_first_tok, i, is_first_line);
                }
                if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }
                is_first_line = WP_FALSE;
                have_line_content = WP_FALSE;
                pending_space_width = 0;
                t->start_run = sr;
                t->start_offset = so;
                t->width = rest > 0 ? rest : 0;
                i--;                      /* the rest, on the next line */
                continue;
            }
            if (have_line_content) {
                st = emit_line(layout, tokens[line_first_tok].start_run, tokens[line_first_tok].start_offset,
                                tokens[line_last_tok].end_run, tokens[line_last_tok].end_offset,
                                line_width, line_ascent, line_below);
                if (st == WP_OK) {
                    st = resolve_line_tabs(layout, &layout->lines[layout->line_count - 1], &g,
                                           tokens, line_first_tok, line_last_tok, is_first_line);
                }
                if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }
                is_first_line = WP_FALSE;
                have_line_content = WP_FALSE;
                pending_space_width = 0;
                i--;                      /* this word, on an empty line */
                continue;
            }
            /* An empty line and nowhere to break: it overflows, as a long
               word does. */
        }

        if (!have_line_content) {
            line_first_tok = i;
            line_width = t->width;
            line_ascent = t->ascent;
            line_below = t->below;
            have_line_content = WP_TRUE;
        } else {
            i32 candidate = line_width + pending_space_width + t->width;
            if (candidate <= available) {
                line_width = candidate;
                if (t->ascent > line_ascent) line_ascent = t->ascent;
                if (t->below > line_below) line_below = t->below;
            } else {
                st = emit_line(layout, tokens[line_first_tok].start_run, tokens[line_first_tok].start_offset,
                                tokens[line_last_tok].end_run, tokens[line_last_tok].end_offset,
                                line_width, line_ascent, line_below);
                if (st == WP_OK) {
                    st = resolve_line_tabs(layout, &layout->lines[layout->line_count - 1], &g,
                                           tokens, line_first_tok, line_last_tok, is_first_line);
                }
                if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }

                is_first_line = WP_FALSE;
                if (t->kind == TOK_TAB) {
                    i32 at = line_x0(&g, WP_FALSE);
                    t->width = clamp_stop(&g, wp_tab_next_stop(g.pstyle, at, NULL), NULL) - at;
                    if (t->width < 0) t->width = 0;
                }
                line_first_tok = i;
                line_width = t->width;
                line_ascent = t->ascent;
                line_below = t->below;
            }
        }
        pending_space_width = 0;
        line_last_tok = i;
    }

    /* The buffer is used up and there is text left: again from the start
       of the line in hand, whose end may be in it -- or, when that line is
       the whole buffer, or there is none, from the last token's end. */
    if (more && (!have_line_content || line_first_tok > 0)) {
        u32 from_run = tokens[token_count - 1].end_run, from_offset = tokens[token_count - 1].end_offset;
        if (have_line_content) {
            from_run = tokens[line_first_tok].start_run;
            from_offset = tokens[line_first_tok].start_offset;
        }
        st = tokenize(doc, para, from_run, from_offset, &cache, tokens, token_cap, &token_count, &more);
        if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }
        have_line_content = WP_FALSE;
        pending_space_width = 0;
        goto wrap;
    }

    if (have_line_content) {
        st = emit_line(layout, tokens[line_first_tok].start_run, tokens[line_first_tok].start_offset,
                        tokens[line_last_tok].end_run, tokens[line_last_tok].end_offset,
                        line_width, line_ascent, line_below);
        if (st == WP_OK) {
            st = resolve_line_tabs(layout, &layout->lines[layout->line_count - 1], &g,
                                   tokens, line_first_tok, line_last_tok, is_first_line);
        }
        if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }
        if (more) {
            is_first_line = WP_FALSE;
            line_first_tok = 0;
            have_line_content = WP_FALSE;
            i = token_count - 1;
            st = tokenize(doc, para, tokens[i].end_run, tokens[i].end_offset, &cache, tokens, token_cap,
                          &token_count, &more);
            if (st != WP_OK) { font_cache_close_all(&cache); mem_free(tokens); return st; }
            pending_space_width = 0;
            goto wrap;
        }
    }

    /* Boxes and placement, now that first and last are known. */
    for (i = 0; i < layout->line_count; i++) {
        wp_line *line = &layout->lines[i];
        line_box(&g, line, line->text_height_twips, (wp_bool)(i == 0),
                 (wp_bool)(i + 1 == layout->line_count));
        line_place(&g, line, (wp_bool)(i == 0));
    }

    font_cache_close_all(&cache);
    mem_free(tokens);
    line_array_trim(layout);
    para->layout_dirty = WP_FALSE;
    return WP_OK;
}

i32 wp_border_thickness(const wp_para_style *ps)
{
    i32 w;

    if (ps == NULL) return 0;
    w = ps->border_width > 0 ? ps->border_width : WP_BORDER_DEFAULT_WIDTH;
    if (ps->border_kind == WP_BORDER_DOUBLE) return 3 * w;
    if (ps->border_kind == WP_BORDER_THICK) return 2 * w;
    return w;
}

wp_bool wp_line_border_slice(const wp_document *doc, const wp_paragraph *para,
                             const wp_line *line, wp_bool first, wp_bool last,
                             i32 column_twips, wp_border_slice *out)
{
    const wp_para_style *ps = wp_document_pstyle_get(doc, para->style);
    i32 t, sp;

    if (ps == NULL || (ps->border_sides == 0 && ps->shading == 0)) return WP_FALSE;
    t = wp_border_thickness(ps);
    sp = ps->border_space;
    out->rule = ps->border_width > 0 ? ps->border_width : WP_BORDER_DEFAULT_WIDTH;
    out->kind = ps->border_kind;
    out->shading = ps->shading;
    out->thickness = t;
    out->sides = (u8)(ps->border_sides & (WP_BORDER_LEFT | WP_BORDER_RIGHT));
    if (first) out->sides = (u8)(out->sides | (ps->border_sides & WP_BORDER_TOP));
    if (last) out->sides = (u8)(out->sides | (ps->border_sides & WP_BORDER_BOTTOM));
    out->x0 = ps->indent_left - sp - ((ps->border_sides & WP_BORDER_LEFT) ? t : 0);
    out->x1 = column_twips - ps->indent_right + sp + ((ps->border_sides & WP_BORDER_RIGHT) ? t : 0);
    out->top = first ? ps->space_before : 0;
    out->bottom = line->height_twips - (last ? ps->space_after : 0);
    return WP_TRUE;
}

/* A paragraph whose layout failed (out of memory, nearly always) is left
   dirty, so the next relayout tries it again. Its layout record already
   carries the new width and no lines, and the "skip what is clean and
   the right width" test every caller makes would otherwise pass it over
   for good: blank, even once memory was freed. */
wp_status wp_paragraph_relayout(wp_document *doc, wp_paragraph *para, i32 content_width_twips)
{
    wp_status st = relayout_para(doc, para, content_width_twips);

    if (st != WP_OK) para->layout_dirty = WP_TRUE;
    return st;
}
