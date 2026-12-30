/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "format_rtf.h"
#include "styles.h"
#include "platform.h"
#include "utf8.h"
#include "growth_internal.h"
#include "format_rtf_internal.h"
#include "codepage.h"
#include "jis.h"
#include "format_wmf.h"
#include "docindex.h"
#include "annot.h"

/* Classic RTF 1.x import. Full scope, supported control words, and
   documented simplifications are in docs/formats/rtf.md -- read it
   before changing this file. */

#define RTF_MAX_DEPTH 64

typedef enum {
    RTF_DEST_NORMAL = 0,
    RTF_DEST_SKIP,       /* ignorable destination: fonttbl, info, etc. */
    RTF_DEST_COLORTBL,
    RTF_DEST_PICT,       /* \pict -- hex picture data, not document text */
    RTF_DEST_HEADER,     /* \header/\headerr: captured as the section's header */
    RTF_DEST_FOOTER,     /* \footer/\footerr: its footer */
    RTF_DEST_FLDINST,    /* a field's instruction inside one of those: is it PAGE? */
    RTF_DEST_FONTTBL,    /* \fonttbl: each entry's name becomes a document font */
    RTF_DEST_STYLESHEET, /* \stylesheet: each paragraph style's number and name */
    RTF_DEST_FOOTNOTE,   /* \footnote: a note's text, kept for the paragraph after its reference's */
    RTF_DEST_GENERATOR,  /* \*\generator: which program wrote the file */
    RTF_DEST_XE,         /* \xe: an index entry's text (docindex.h) */
    RTF_DEST_PICNAME,    /* \*\rwphide: the next picture is hidden, and this is its name */
    RTF_DEST_XEFLD,      /* a field's instruction in the body: an index entry if it is XE */
    RTF_DEST_ANN,        /* \annotation: a comment's text, a margin note (annot.h) */
    RTF_DEST_ATRF        /* \atrfstart, \atrfend, \atnref: a comment's id */
} rtf_dest;

#define RTF_MAX_ANN_RANGES 16
#define RTF_ANN_ID_MAX     16
#define RTF_ANN_TEXT_MAX   2000u

/* Fonts a \fonttbl can name before the rest are read as the default.
   Word writes a dozen or two; one per script it ever saw. */
#define RTF_MAX_FONTS 64

typedef struct {
    u16 char_flags;    /* wp_style_flags bitfield */
    i32 size_twips;
    u8  color_r, color_g, color_b;
    u8  align;          /* wp_align */
    i32 indent_left, indent_right, indent_first;
    i32 space_before, space_after;
    i32 sl;             /* \slN, 0 = single */
    u8  slmult;         /* \slmultN: 1 = sl is a multiple (240ths), 0 = twips */
    u8  uc;             /* \ucN: fallback characters after each \uN */
    u8  hidden;         /* \v: text not imported */
    u8  pagebb;         /* \pagebb: this paragraph starts a page */
    u8  border_sides;   /* WP_BORDER_* from \brdrt \brdrb \brdrl \brdrr \box */
    u8  border_side;    /* the side the border words now describe (\brdrnone clears it) */
    u8  border_kind;    /* wp_border_kind, the last \brdrs \brdrdb \brdrth */
    u8  shading;        /* \shadingN, in percent */
    i32 border_width;   /* \brdrwN, twips */
    i32 border_space;   /* \brspN, twips */
    u8  intbl;          /* \intbl: this paragraph is in a table row */
    u8  framed;         /* a frame word has been seen in this paragraph's properties */
    wp_frame_desc frame;   /* \posx \posy \absw \absh \phpg ... */
    u8  fidx;           /* \fN: its fmap entry + 1; 0 = the target default */
    u16 cp;             /* that font's \fcharset as a code page; 0 = the document's */
    u16 style_num;      /* \sN: N + 1, the paragraph's named style; 0 none */
    u16 note;           /* a footnote reference's run being made: its note */
    rtf_dest dest;
} rtf_state;

/* Paragraph styles a \stylesheet can name; a document's own are few. */
#define RTF_MAX_STYLES 64

typedef struct {
    u8 *bytes;
    u32 length;
    u32 capacity;
} rtf_buf;

typedef struct {
    const u8 *src;
    u32 len;
    u32 pos;

    rtf_state stack[RTF_MAX_DEPTH];
    u32 depth;

    u8  color_table[RTF_MAX_COLORS][3];
    u32 color_count;
    u8  pending_r, pending_g, pending_b;

    wp_document *doc;
    u32 section_idx;
    u32 para_idx;
    wp_bool para_pending; /* next content must open a fresh paragraph */

    rtf_buf run_buf;   /* accumulated decoded bytes for the run in progress */

    /* The \pict in progress.  The hex is decoded as it arrives rather
       than kept as text, and the whole DIB is held because its rows
       arrive bottom-up and the model wants them top-down -- the reversal
       needs the last row before it can write the first. */
    rtf_buf  pict_buf;
    wp_bool  pict_is_dib;
    wp_bool  pict_is_wmf;          /* \wmetafile: a drawing (drawing.h) */
    wp_bool  after_pict;           /* a picture's paragraph is open: the next \par ends it */
    i32      pict_scale_x, pict_scale_y;   /* \picscalex, \picscaley: percent */
    wp_bool  pict_nibble_pending;
    wp_bool  pict_dropped;         /* too big for memory: this picture is left out */
    u8       pict_nibble;
    i32      pict_w, pict_h;
    i32      pict_goal_w, pict_goal_h;
    const wp_image_sink *sink;

    u16 codepage;      /* \ansicpgN / \mac / \pc / \pca; \'hh decodes through it */
    u8  sjis_lead;     /* a Shift-JIS pair's first byte, waiting; 0 none */
    u32 skip;          /* fallback characters still to skip after a \uN */
    u8  break_next;    /* a \page was seen: the next paragraph starts a page */

    /* Sections. A \sect leaves the next section PENDING: it is opened
       (rtf_open_section) by the first thing that belongs to it -- a
       paragraph, its page setup, its header or footer, \sectd -- so a
       file that ends on \sect has no empty last section. A new section
       inherits the previous one's page and header and footer, as Word's
       "same as previous" does, until it says otherwise; \sectd puts the
       page back to the document's (\paperw...). */
    u8  sect_pending;
    u8  sec_has_header, sec_has_footer;   /* this section's own, read already */

    /* Tables: the row shape \trowd ... \cellxN builds, and the cell
       border words waiting for the \cellx they belong to. */
    wp_table_row trow;
    u8  cell_borders_pending;
    u8  cell_shade_pending;
    u8  border_on_cell;  /* the border words now describe a cell, not the paragraph */
    i32 doc_page[6];   /* \paperw \paperh \margl \margr \margt \margb */
    u8  star_pending;  /* \* just seen: the next control word may be one we read anyway */
    u8  fld_is_page;   /* the last field instruction: 1 PAGE, 2 DATE */
    rtf_buf margin_buf;   /* the header or footer being read */
    u8      margin_part;     /* the part being read, 0 to 2 */
    u8      margin_dated;    /* its last bytes are a date's '#D' */
    u8      margin_styled;   /* bit n: part n's first letter seen, margin_cs[n] that letter's format, the part's */
    wp_char_style margin_cs[3];
    rtf_buf fld_buf;      /* the field instruction being read */
    u8  break_this;    /* ...and this is that paragraph */

    /* \fonttbl: the entry being read, and each entry's number, name (in
       ft_names), family and code page. A face reaches the document's
       font table only when a run first uses it (rtf_flush_run): Word
       lists every font it ever saw, and this program's own \f0 is a
       placeholder the \*\generator after the table reveals. The default
       (\deffN) is what \plain returns to. */
    struct { i32 num; u32 name_off, name_len; u8 family; u16 cp; wp_font id; wp_bool resolved; } fmap[RTF_MAX_FONTS];
    u32 fmap_count;
    rtf_buf ft_names;
    i32 ft_num;
    u8  ft_family;
    u16 ft_cp;
    rtf_buf ft_name;
    /* The stylesheet: each paragraph style's \sN and name, and the
       document style it became (0 until a paragraph is found in it --
       its formats are taken from the first one, since every writer
       repeats a style's formatting on its paragraphs anyway). */
    struct { i32 num; char name[48]; u16 id; } smap[RTF_MAX_STYLES];
    u32 smap_count;
    /* Footnotes (notes.h): each \chftn a reference and a new note; each
       \footnote's text kept until the paragraph that refers to it ends,
       then made a note paragraph after it. */
    u16 note_next, note_last;
    struct { u16 id; u32 off, len; } pend[32];
    u32 pend_count;
    rtf_buf fn_text;
    /* An index entry being read (\xe, or an XE field): its text, '\:'
       kept as 0x01; and how many bytes before it RetroWP marked
       (\*\rwpxelen), -1 when the file does not say. */
    rtf_buf xe_buf;
    /* \*\rwphide: the next picture's (docmodel.h's `hidden`). */
    wp_bool pic_hidden;
    u8      pic_name_len;
    u8      pic_name[64];
    i32 xe_len;
    /* Comments (margin notes, annot.h): where each \atrfstart/\atrfend
       stood, by id; the id being read (atr_kind 1 start, 2 end, 3 the
       \atnref inside an \annotation); and the annotation's text. */
    struct {
        char id[RTF_ANN_ID_MAX];
        u32 si, pi, off;
        u8 has_end;
        u32 esi, epi, eoff;
    } ann_rng[RTF_MAX_ANN_RANGES];
    u32 ann_rng_count;
    char atr_id[RTF_ANN_ID_MAX];
    u32 atr_len;
    u8 atr_kind;
    char ann_ref[RTF_ANN_ID_MAX];
    rtf_buf ann_buf;
    i32 ss_num;          /* the entry being read: its \sN, -1 for a character or other style */
    char ss_name[48];
    u32 ss_len;
    i32 deff;
    wp_bool ours;      /* \*\generator says RetroWP: its \f0 is the target default */
    char gen[16];
    u32  gen_len;

    /* Tab stops of the paragraph being read. Kept here, not in the group
       state: \pard resets them and nothing scopes them to a group, and
       twelve stops in each of 64 nested states would put kilobytes more
       on a stack this parser no longer lives on, but did. */
    u8  tab_count;
    u8  tab_kind_pending;
    u8  tab_leader_pending;
    u8  tab_kind[WP_MAX_TABS];
    u8  tab_leader[WP_MAX_TABS];
    i32 tab_pos[WP_MAX_TABS];

    wp_status error;   /* sticky first error; once set, parsing short-circuits */
} rtf_parser;

/* -- byte classification (plain ASCII only -- RTF control words are
   always ASCII; avoids any libc ctype locale surprises) ---------------- */

static wp_bool is_alpha(u8 c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static wp_bool is_digit(u8 c) { return c >= '0' && c <= '9'; }
static wp_bool is_hex(u8 c)   { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static u32 hex_val(u8 c)
{
    if (c >= '0' && c <= '9') return (u32)(c - '0');
    if (c >= 'a' && c <= 'f') return (u32)(c - 'a' + 10);
    return (u32)(c - 'A' + 10);
}

/* -- growable byte buffer (run text accumulator) ----------------------- */

static wp_status rtf_buf_append_byte(rtf_buf *buf, u8 byte)
{
    if (buf->length >= buf->capacity) {
        u32 new_cap = wp_grow_capacity(buf->capacity, buf->length + 1, 64);
        u8 *new_bytes = (u8 *)mem_realloc(buf->bytes, buf->capacity, new_cap);
        if (new_bytes == NULL) return WP_NOMEM;
        buf->bytes = new_bytes;
        buf->capacity = new_cap;
    }
    buf->bytes[buf->length++] = byte;
    return WP_OK;
}

static void rtf_buf_free(rtf_buf *buf)
{
    mem_free(buf->bytes);
    buf->bytes = NULL;
    buf->length = 0;
    buf->capacity = 0;
}

/* -- paragraph/run construction ---------------------------------------- */

static void rtf_open_section(rtf_parser *p)
{
    wp_section prev, *sec;
    u32 idx;

    if (p->error != WP_OK || !p->sect_pending) return;
    p->sect_pending = 0;
    prev = *wp_document_section_get(p->doc, p->section_idx);
    if (wp_document_section_add(p->doc, &idx) != WP_OK) { p->error = WP_NOMEM; return; }
    sec = wp_document_section_get(p->doc, idx);
    wp_section_setup_copy(sec, &prev);
    p->section_idx = idx;
    p->sec_has_header = p->sec_has_footer = 0;
    p->para_pending = WP_TRUE;
}

static void rtf_ensure_paragraph(rtf_parser *p)
{
    wp_section *sec;
    u32 new_idx;

    if (p->error != WP_OK || !p->para_pending) return;
    rtf_open_section(p);
    if (p->error != WP_OK) return;

    sec = wp_document_section_get(p->doc, p->section_idx);
    if (wp_section_paragraph_add(sec, &new_idx) != WP_OK) { p->error = WP_NOMEM; return; }
    p->para_idx = new_idx;
    p->para_pending = WP_FALSE;
    p->after_pict = WP_FALSE;
    p->break_this = p->break_next;
    p->break_next = 0;
}

/* The character format in force at `st`, its font named in the document. */
static wp_status rtf_state_style(rtf_parser *p, const rtf_state *st, wp_char_style *cs)
{
    memset(cs, 0, sizeof(*cs));
    cs->flags = st->char_flags;
    cs->note = st->note;
    cs->size_twips = st->size_twips;
    cs->color_r = st->color_r;
    cs->color_g = st->color_g;
    cs->color_b = st->color_b;
    if (st->fidx > 0) {
        u32 fi = (u32)st->fidx - 1;
        if (!p->fmap[fi].resolved) {
            if (wp_document_font_find_or_add(p->doc, p->ft_names.bytes + p->fmap[fi].name_off,
                                             p->fmap[fi].name_len, p->fmap[fi].family,
                                             &p->fmap[fi].id) != WP_OK) { return WP_NOMEM; }
            p->fmap[fi].resolved = WP_TRUE;
        }
        cs->font = p->fmap[fi].id;
    }
    return WP_OK;
}

static void rtf_flush_run(rtf_parser *p)
{
    rtf_state *st;
    wp_span span;
    wp_cstyle cstyle;
    wp_char_style cs;
    wp_section *sec;
    wp_paragraph *para;
    u16 run_idx;

    if (p->error != WP_OK || p->run_buf.length == 0) return;

    st = &p->stack[p->depth];

    if (wp_strpool_append(&p->doc->strings, p->run_buf.bytes, p->run_buf.length, &span) != WP_OK) {
        p->error = WP_NOMEM;
        return;
    }
    p->run_buf.length = 0;

    if (rtf_state_style(p, st, &cs) != WP_OK) { p->error = WP_NOMEM; return; }

    if (wp_document_cstyle_add(p->doc, &cs, &cstyle) != WP_OK) { p->error = WP_NOMEM; return; }

    sec = wp_document_section_get(p->doc, p->section_idx);
    para = wp_section_paragraph_get(sec, p->para_idx);
    if (wp_paragraph_run_add(para, span, cstyle, &run_idx) != WP_OK) { p->error = WP_NOMEM; return; }
}

/* The notes the paragraph just ended refers to, each a paragraph after
   it in the Footnote Text style: its number (renumbered at layout), a
   space, its text. */
static void rtf_flush_notes(rtf_parser *p)
{
    u32 k;
    u16 fts = 0;

    wp_font face = 0;
    wp_bool have_face = WP_FALSE;

    if (p->pend_count == 0) return;
    (void)wp_style_ensure(p->doc, (const u8 *)"Footnote Text", 13, &fts);
    {
        /* The notes in the face of the paragraph that cites them. */
        wp_paragraph *anchor = wp_section_paragraph_get(wp_document_section_get(p->doc, p->section_idx), p->para_idx);
        if (anchor != NULL && anchor->run_count > 0) {
            const wp_char_style *acs = wp_document_cstyle_get(p->doc, wp_paragraph_run_get(anchor, 0)->style);
            if (acs != NULL) { face = acs->font; have_face = WP_TRUE; }
        }
    }
    for (k = 0; k < p->pend_count && p->error == WP_OK; k++) {
        wp_section *sec = wp_document_section_get(p->doc, p->section_idx);
        wp_paragraph *np;
        wp_char_style cs;
        wp_cstyle mark, plain;
        wp_span sp;
        u32 idx, a = p->pend[k].off, b = p->pend[k].off + p->pend[k].len;
        u16 dummy;

        if (wp_section_paragraph_add(sec, &idx) != WP_OK) { p->error = WP_NOMEM; return; }
        np = wp_section_paragraph_get(sec, idx);
        np->note = p->pend[k].id;
        wp_paragraph_pstyle_set(np, fts != 0 ? p->doc->named[fts].para : p->doc->default_pstyle);
        plain = fts != 0 ? p->doc->named[fts].chars : p->doc->default_cstyle;
        cs = *wp_document_cstyle_get(p->doc, plain);
        if (have_face && cs.font != face) {
            cs.font = face;
            if (wp_document_cstyle_find_or_add(p->doc, &cs, &plain) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        cs.flags = (u16)(cs.flags | WP_STYLE_SUPER);
        cs.note = p->pend[k].id;
        while (a < b && p->fn_text.bytes[a] == ' ') a++;
        while (b > a && p->fn_text.bytes[b - 1] == ' ') b--;
        if (wp_document_cstyle_find_or_add(p->doc, &cs, &mark) != WP_OK ||
            wp_strpool_append(&p->doc->strings, (const u8 *)"0", 1, &sp) != WP_OK ||
            wp_paragraph_run_add(np, sp, mark, &dummy) != WP_OK) { p->error = WP_NOMEM; return; }
        np = wp_section_paragraph_get(wp_document_section_get(p->doc, p->section_idx), idx);
        if (wp_strpool_append(&p->doc->strings, (const u8 *)" ", 1, &sp) != WP_OK ||
            wp_paragraph_run_add(np, sp, plain, &dummy) != WP_OK) { p->error = WP_NOMEM; return; }
        if (b > a) {
            if (wp_strpool_append(&p->doc->strings, p->fn_text.bytes + a, b - a, &sp) != WP_OK ||
                wp_paragraph_run_add(np, sp, plain, &dummy) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        np->layout_dirty = WP_TRUE;
        p->para_idx = idx;   /* the last paragraph, for whatever follows */
    }
    p->pend_count = 0;
    p->fn_text.length = 0;
}

/* A \stylesheet entry read: kept where it is a paragraph style. */
static void rtf_stylesheet_commit(rtf_parser *p)
{
    u32 a = 0, b = p->ss_len;
    while (a < b && p->ss_name[a] == ' ') a++;
    while (b > a && p->ss_name[b - 1] == ' ') b--;
    if (p->ss_num >= 0 && b > a && p->smap_count < RTF_MAX_STYLES) {
        u32 k = p->smap_count++;
        p->smap[k].num = p->ss_num;
        memcpy(p->smap[k].name, p->ss_name + a, b - a);
        p->smap[k].name[b - a] = '\0';
        p->smap[k].id = 0;
    }
    p->ss_len = 0;
    p->ss_num = 0;   /* an entry with no \sN is \s0, Normal */
}

/* The document style a paragraph's \sN names, made from this
   paragraph's formats where it is the first in it; 0 for none. */
static u16 rtf_named_style(rtf_parser *p, u16 style_num, const wp_para_style *ps)
{
    u32 k;
    for (k = 0; k < p->smap_count; k++) {
        if (p->smap[k].num != (i32)style_num - 1) continue;
        if (p->smap[k].id == 0) {
            u32 len = (u32)strlen(p->smap[k].name);
            u16 id = wp_style_find(p->doc, (const u8 *)p->smap[k].name, len);
            if (id == 0) {
                wp_section *sec = wp_document_section_get(p->doc, p->section_idx);
                wp_paragraph *para = wp_section_paragraph_get(sec, p->para_idx);
                const wp_char_style *cs = wp_document_cstyle_get(p->doc,
                    (para != NULL && para->run_count > 0) ? wp_paragraph_run_get(para, 0)->style
                                                          : p->doc->default_cstyle);
                if (cs == NULL || wp_style_define(p->doc, (const u8 *)p->smap[k].name, len, ps, cs, &id) != WP_OK) {
                    return 0;
                }
            }
            p->smap[k].id = id;
        }
        return p->smap[k].id;
    }
    return 0;
}

static void rtf_apply_pstyle_to_current_paragraph(rtf_parser *p)
{
    rtf_state *st = &p->stack[p->depth];
    wp_pstyle pstyle;
    wp_para_style ps;
    wp_section *sec;
    wp_paragraph *para;

    memset(&ps, 0, sizeof(ps));
    ps.align = st->align;
    ps.indent_left = st->indent_left;
    ps.indent_right = st->indent_right;
    ps.indent_first = st->indent_first;
    ps.space_before = st->space_before;
    ps.space_after = st->space_after;
    /* RTF's line spacing to the model's (docmodel.h): \slN\slmult1 is
       a multiple in 240ths, \slN\slmult0 "at least N" twips, and a
       negative \sl ("exactly") is read as at least. 240ths of exactly
       one line is single. */
    if (st->sl != 0) {
        if (st->slmult && st->sl > 0) ps.line_spacing = (st->sl == 240) ? 0 : st->sl;
        else ps.line_spacing = -(st->sl < 0 ? -st->sl : st->sl);
    }
    ps.page_break_before = (u8)(st->pagebb ? WP_BREAK_PAGE : p->break_this);
    ps.border_sides = st->border_sides;
    if (st->border_sides != 0) {
        ps.border_kind = st->border_kind;
        ps.border_width = st->border_width;
        ps.border_space = st->border_space;
    }
    ps.shading = st->shading;
    {
        /* A paragraph in a table row takes the row's shape. */
        wp_section *tsec = wp_document_section_get(p->doc, p->section_idx);
        wp_paragraph *tpara = wp_section_paragraph_get(tsec, p->para_idx);
        if (tpara != NULL) {
            tpara->frame = 0;
            if (st->framed && !st->intbl &&
                wp_document_frame_find_or_add(p->doc, &st->frame, &tpara->frame) != WP_OK) {
                p->error = WP_NOMEM;
                return;
            }
            tpara->trow = 0;
            if (st->intbl && p->trow.cell_count > 0 &&
                wp_document_trow_find_or_add(p->doc, &p->trow, &tpara->trow) != WP_OK) {
                p->error = WP_NOMEM;
                return;
            }
        }
    }
    p->break_this = 0;
    ps.tab_count = p->tab_count;
    memcpy(ps.tab_kind, p->tab_kind, sizeof(ps.tab_kind));
    memcpy(ps.tab_leader, p->tab_leader, sizeof(ps.tab_leader));
    memcpy(ps.tab_pos, p->tab_pos, sizeof(ps.tab_pos));

    /* In a named style: the paragraph carries it (styles.h). */
    if (st->style_num != 0) ps.style_id = rtf_named_style(p, st->style_num, &ps);

    /* Find-or-add, so a document of a thousand alike paragraphs has one
       style, not a thousand. */
    if (wp_document_pstyle_find_or_add(p->doc, &ps, &pstyle) != WP_OK) { p->error = WP_NOMEM; return; }

    sec = wp_document_section_get(p->doc, p->section_idx);
    para = wp_section_paragraph_get(sec, p->para_idx);
    wp_paragraph_pstyle_set(para, pstyle);
}

/* \par and \line both end the current paragraph -- see docs/formats/rtf.md
   on why \line (a soft break) is approximated this way: the document
   model has no concept of a break within a paragraph. */
static void rtf_end_paragraph(rtf_parser *p)
{
    if (p->error != WP_OK) return;

    rtf_flush_run(p);
    if (p->error != WP_OK) return;

    /* The \par after a picture ends the picture's own paragraph, as
       Word writes it ({\pict ...}\par) -- not a second, empty one, which
       a round trip would then add another of each time. */
    if (p->after_pict) {
        p->after_pict = WP_FALSE;
        return;
    }

    rtf_ensure_paragraph(p); /* handles back-to-back \par (blank line) */
    if (p->error != WP_OK) return;

    rtf_apply_pstyle_to_current_paragraph(p);
    if (p->error != WP_OK) return;
    rtf_flush_notes(p);

    p->para_pending = WP_TRUE;
}

static void rtf_colortbl_commit(rtf_parser *p)
{
    if (p->color_count >= RTF_MAX_COLORS) { p->error = WP_RANGE; return; }
    p->color_table[p->color_count][0] = p->pending_r;
    p->color_table[p->color_count][1] = p->pending_g;
    p->color_table[p->color_count][2] = p->pending_b;
    p->color_count++;
    p->pending_r = p->pending_g = p->pending_b = 0;
}

/* \fcharsetN as one of the code pages codepage.c can decode; 0 for the
   document's own (ANSI, "default", and anything unknown -- whose \'hh
   bytes then decode as they did before fonts were read at all). */
static u16 rtf_charset_cp(i32 charset)
{
    u16 cp = 0;

    switch (charset) {
    case 77:  cp = 10000; break;   /* Mac Roman */
    case 128: return (u16)WP_CP_SJIS;   /* Japanese: pairs (jis.h) */
    case 161: cp = 1253; break;    /* Greek */
    case 204: cp = 1251; break;    /* Cyrillic */
    case 238: cp = 1250; break;    /* Central European */
    case 255: cp = 437; break;     /* OEM */
    default:  break;
    }
    return (cp != 0 && wp_codepage_known(cp)) ? cp : (u16)0;
}

/* One \fonttbl entry is complete (its ';', or its group closing). */
static void rtf_fonttbl_commit(rtf_parser *p)
{
    u32 len = p->ft_name.length, i;
    const u8 *name = p->ft_name.bytes;

    while (len > 0 && name[0] == ' ') { name++; len--; }
    while (len > 0 && name[len - 1] == ' ') len--;
    if (len > 0 && p->ft_num >= 0 && p->fmap_count < RTF_MAX_FONTS) {
        u32 at = p->fmap_count;
        p->fmap[at].num = p->ft_num;
        p->fmap[at].name_off = p->ft_names.length;
        p->fmap[at].name_len = len;
        p->fmap[at].family = p->ft_family;
        p->fmap[at].cp = p->ft_cp;
        p->fmap[at].id = 0;
        p->fmap[at].resolved = WP_FALSE;
        for (i = 0; i < len; i++) {
            if (rtf_buf_append_byte(&p->ft_names, name[i]) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        p->fmap_count++;
    }
    p->ft_name.length = 0;
    p->ft_num = -1;
    p->ft_family = 0;
    p->ft_cp = 0;
}

/* RTF font number `num` into st's font and code page; an unknown number
   is the target default. In a file this program wrote, the default
   font number IS the target default (rtf_emit_header's placeholder). */
static void rtf_select_font(rtf_parser *p, rtf_state *st, i32 num)
{
    u32 i;

    st->fidx = 0;
    st->cp = 0;
    for (i = 0; i < p->fmap_count; i++) {
        if (p->fmap[i].num == num) {
            if (!(p->ours && num == p->deff)) st->fidx = (u8)(i + 1);
            st->cp = p->fmap[i].cp;
            return;
        }
    }
}

/* The header or footer gains something shown: a part's first letter's
   format is the part's -- the model has one for each. */
static void rtf_margin_shown(rtf_parser *p, const rtf_state *st)
{
    if (p->margin_styled & (1u << p->margin_part)) return;
    if (rtf_state_style(p, st, &p->margin_cs[p->margin_part]) != WP_OK) { p->error = WP_NOMEM; return; }
    p->margin_styled |= (u8)(1u << p->margin_part);
}

/* The date's mark; a letter straight after it gets a space between, or
   the two would read as a page number and a word (marginline.h). */
static void rtf_margin_date(rtf_parser *p, const rtf_state *st)
{
    rtf_margin_shown(p, st);
    (void)rtf_buf_append_byte(&p->margin_buf, '#');
    (void)rtf_buf_append_byte(&p->margin_buf, 'D');
    p->margin_dated = 1;
}

static void rtf_margin_after_date(rtf_parser *p, u8 c)
{
    if (p->margin_dated && ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80)) {
        (void)rtf_buf_append_byte(&p->margin_buf, ' ');
    }
    p->margin_dated = 0;
}

static void rtf_emit_bytes(rtf_parser *p, const u8 *bytes, u32 n)
{
    rtf_state *st;
    u32 i;

    if (p->error != WP_OK) return;
    st = &p->stack[p->depth];

    if (st->dest == RTF_DEST_SKIP) return;

    if (st->dest == RTF_DEST_NORMAL && st->hidden) return;   /* \v */

    if (st->dest == RTF_DEST_HEADER || st->dest == RTF_DEST_FOOTER || st->dest == RTF_DEST_FLDINST) {
        rtf_buf *b = (st->dest == RTF_DEST_FLDINST) ? &p->fld_buf : &p->margin_buf;
        if (st->hidden) return;
        for (i = 0; i < n; i++) {
            /* A literal '|' or '#' would read back as a part break or a
               page number: keep it as text that cannot (a broken bar,
               a number sign's fullwidth twin would be worse). */
            u8 c = bytes[i];
            if (b == &p->margin_buf && (c == '|' || c == '#')) c = (c == '|') ? '/' : 'N';
            if (b == &p->margin_buf) rtf_margin_after_date(p, c);
            if (rtf_buf_append_byte(b, c) != WP_OK) { p->error = WP_NOMEM; return; }
            if (b == &p->margin_buf && c != ' ') rtf_margin_shown(p, st);
        }
        return;
    }

    if (st->dest == RTF_DEST_COLORTBL) {
        if (n == 1 && bytes[0] == ';') rtf_colortbl_commit(p);
        return;
    }

    if (st->dest == RTF_DEST_FONTTBL) {
        for (i = 0; i < n; i++) {
            if (bytes[i] == ';') { rtf_fonttbl_commit(p); continue; }
            if (rtf_buf_append_byte(&p->ft_name, bytes[i]) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        return;
    }

    if (st->dest == RTF_DEST_GENERATOR) {
        for (i = 0; i < n && p->gen_len + 1 < sizeof(p->gen); i++) p->gen[p->gen_len++] = (char)bytes[i];
        return;
    }

    if (st->dest == RTF_DEST_FOOTNOTE) {
        for (i = 0; i < n; i++) {
            if (rtf_buf_append_byte(&p->fn_text, bytes[i]) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        return;
    }

    if (st->dest == RTF_DEST_ANN) {
        for (i = 0; i < n && p->ann_buf.length < RTF_ANN_TEXT_MAX; i++) {
            u8 c = (bytes[i] == '\t' || bytes[i] == '\r' || bytes[i] == '\n') ? (u8)' ' : bytes[i];
            if (c == ' ' && (p->ann_buf.length == 0 || p->ann_buf.bytes[p->ann_buf.length - 1] == ' ')) continue;
            if (rtf_buf_append_byte(&p->ann_buf, c) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        return;
    }
    if (st->dest == RTF_DEST_ATRF) {
        for (i = 0; i < n; i++) {
            if (bytes[i] == ' ') continue;
            if (p->atr_len + 1u < RTF_ANN_ID_MAX) p->atr_id[p->atr_len++] = (char)bytes[i];
        }
        return;
    }

    if (st->dest == RTF_DEST_XE || st->dest == RTF_DEST_XEFLD) {
        for (i = 0; i < n && p->xe_buf.length < 512u; i++) {
            if (rtf_buf_append_byte(&p->xe_buf, bytes[i]) != WP_OK) { p->error = WP_NOMEM; return; }
        }
        return;
    }

    if (st->dest == RTF_DEST_PICNAME) {
        for (i = 0; i < n && p->pic_name_len < sizeof(p->pic_name); i++) p->pic_name[p->pic_name_len++] = bytes[i];
        return;
    }

    if (st->dest == RTF_DEST_STYLESHEET) {
        for (i = 0; i < n; i++) {
            if (bytes[i] == ';') { rtf_stylesheet_commit(p); continue; }
            if (p->ss_len + 1 < sizeof(p->ss_name)) p->ss_name[p->ss_len++] = (char)bytes[i];
        }
        return;
    }

    if (st->dest == RTF_DEST_PICT) {
        /* Everything reaching the text path inside \pict is picture
           data: the control words were consumed before it.  Decoded a
           nibble at a time so that whitespace anywhere in the hex --
           which every emitter inserts, this one included -- costs
           nothing to tolerate.  A bitmap is kept only with a sink to
           put it in; a metafile, which becomes a drawing, always. */
        if (p->sink == NULL && !p->pict_is_wmf) return;
        if (p->pict_dropped) return;
        for (i = 0; i < n; i++) {
            u8 c = bytes[i];
            if (!is_hex(c)) continue;
            if (!p->pict_nibble_pending) {
                p->pict_nibble = (u8)hex_val(c);
                p->pict_nibble_pending = WP_TRUE;
            } else {
                u8 byte = (u8)(p->pict_nibble * 16 + hex_val(c));
                p->pict_nibble_pending = WP_FALSE;
                if (rtf_buf_append_byte(&p->pict_buf, byte) != WP_OK) {
                    /* A picture that will not fit is left out, and the
                       document opens without it (format_rtf.h): on DOS no
                       block passes 64 KB, and the text matters more. Its
                       memory goes back at once, for the rest. */
                    rtf_buf_free(&p->pict_buf);
                    p->pict_dropped = WP_TRUE;
                    return;
                }
            }
        }
        return;
    }

    rtf_ensure_paragraph(p);
    if (p->error != WP_OK) return;

    for (i = 0; i < n; i++) {
        if (rtf_buf_append_byte(&p->run_buf, bytes[i]) != WP_OK) { p->error = WP_NOMEM; return; }
    }
}

static void rtf_emit_char(rtf_parser *p, u8 c) { rtf_emit_bytes(p, &c, 1); }

static void rtf_emit_cp(rtf_parser *p, u32 cp)
{
    u8 buf[4];
    u32 n = utf8_encode(cp, buf);
    if (n == 0) return;
    rtf_emit_bytes(p, buf, n);
}

/* A byte of 8-bit text in the document's code page (\'hh, or a raw
   high byte in the source). */
static void rtf_emit_cp_byte(rtf_parser *p, u8 byte_val)
{
    u16 cp = p->stack[p->depth].cp;

    if (cp == 0) cp = p->codepage;
    if (cp == WP_CP_SJIS) {
        u8 lead = p->sjis_lead;
        p->sjis_lead = 0;
        if (lead != 0) {
            u32 c = wp_jis_open() ? wp_jis_sjis(lead, byte_val) : 0;
            rtf_emit_cp(p, c != 0 ? c : (u32)'?');
            return;
        }
        if (wp_jis_sjis_lead(byte_val)) { p->sjis_lead = byte_val; return; }
        if (byte_val >= 0xA1 && byte_val <= 0xDF) { rtf_emit_cp(p, 0xFEC0u + byte_val); return; }
    }
    if (byte_val < 0x80) { rtf_emit_char(p, byte_val); return; }
    rtf_emit_cp(p, wp_codepage_decode(cp, byte_val));
}

/* One character of document text from the source -- a literal byte or
   a \'hh -- unless it is a \uN's fallback, which is skipped. */
static void rtf_source_char(rtf_parser *p, u8 byte_val)
{
    if (p->skip > 0) { p->skip--; return; }
    rtf_emit_cp_byte(p, byte_val);
}

/* -- group nesting -------------------------------------------------------
   ob_next/head/tail-style bugs don't apply here, but the equivalent
   footgun does: a fresh '{' inherits the WHOLE enclosing state
   (including dest), which is what makes "ignorable destination content
   is skipped, including any nested groups inside it" and "character
   formatting nests" both fall out for free -- neither needs special
   casing beyond this one copy. */
static void rtf_push(rtf_parser *p)
{
    if (p->error != WP_OK) return;
    if (p->depth + 1 >= RTF_MAX_DEPTH) { p->error = WP_RANGE; return; }
    p->stack[p->depth + 1] = p->stack[p->depth];
    p->depth++;
    p->skip = 0;   /* a \uN's fallback never spans a group boundary */
}

/* -- \pict -------------------------------------------------------------
 *
 * A Windows DIB, which is what this project's own exporter writes and
 * what a foreign word processor is most likely to have put there for a
 * palette image.  Three things have to be undone, each the inverse of a
 * step format_rtf_export.c documents: the fields are little-endian, a
 * positive biHeight means the rows are stored bottom-up, and each row is
 * padded to four bytes where the model's are packed tight.
 *
 * Anything unsupported -- a compression other than BI_RGB, a depth other
 * than 4, a truncated buffer -- drops the picture and keeps the
 * document.  A file whose picture this parser cannot read is still a
 * file whose text is worth having. */

static u32 dib_rd32(const u8 *p) /* little-endian, unlike this project's own formats */
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u16 dib_rd16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static void rtf_place_image(rtf_parser *p, wp_image handle);

/* A metafile: its records become a drawing's primitives, sized by
   \picwgoal (or \picw, which a metafile gives in hundredths of a
   millimetre) and \picscalex. One this reader can make nothing of is
   dropped, as a bitmap is. */
static void rtf_finish_drawing(rtf_parser *p)
{
    wp_drawing_builder b;
    i32 ext_w = 0, ext_h = 0, dw, dh;
    wp_image handle;

    wp_drawing_builder_init(&b);
    if (wmf_to_drawing(p->pict_buf.bytes, p->pict_buf.length, &b, &ext_w, &ext_h) != WP_OK ||
        b.length == 0) {
        if (b.error == WP_NOMEM) p->error = WP_NOMEM;
        wp_drawing_builder_free(&b);
        return;
    }
    if (ext_w <= 0 || ext_h <= 0) { ext_w = p->pict_w; ext_h = p->pict_h; }
    dw = p->pict_goal_w > 0 ? p->pict_goal_w : (p->pict_w * 1440L) / 2540L;
    dh = p->pict_goal_h > 0 ? p->pict_goal_h : (p->pict_h * 1440L) / 2540L;
    dw = (dw * p->pict_scale_x) / 100;
    dh = (dh * p->pict_scale_y) / 100;
    if (ext_w <= 0 || ext_h <= 0 || dw <= 0 || dh <= 0) { wp_drawing_builder_free(&b); return; }
    if (wp_document_drawing_add(p->doc, b.bytes, b.length, ext_w, ext_h, dw, dh, NULL, &handle) != WP_OK) {
        p->error = WP_NOMEM;
        wp_drawing_builder_free(&b);
        return;
    }
    wp_drawing_builder_free(&b);
    rtf_place_image(p, handle);
}

/* The picture just added, hidden and named when its \rwphide said so. */
static void rtf_hide_image(rtf_parser *p, wp_image handle)
{
    wp_image_desc *d = &p->doc->images[handle];

    if (!p->pic_hidden) return;
    d->hidden = 1;
    if (p->pic_name_len > 0 &&
        wp_strpool_append(&p->doc->strings, p->pic_name, p->pic_name_len, &d->source_name) != WP_OK) p->error = WP_NOMEM;
}

static void rtf_finish_pict(rtf_parser *p)
{
    const u8 *dib = p->pict_buf.bytes;
    u32 len = p->pict_buf.length;
    u32 hdr, clr_used, row_bytes, padded, pixel_off;
    i32 w, h;
    u16 bits;
    wp_image_desc desc;
    wp_image handle;
    char path[128];
    u32 path_len = 0;
    u32 i;

    p->pict_nibble_pending = WP_FALSE;
    if (p->error != WP_OK) return;
    if (p->pict_is_wmf) { rtf_finish_drawing(p); return; }
    if (p->sink == NULL || !p->pict_is_dib) return;
    if (len < 40u) return;

    hdr = dib_rd32(dib + 0);
    if (hdr < 40u || hdr > len) return;
    w = (i32)dib_rd32(dib + 4);
    h = (i32)dib_rd32(dib + 8);
    bits = dib_rd16(dib + 14);
    if (dib_rd32(dib + 16) != 0u) return;            /* compressed: not ours */
    if (bits != 4u || w <= 0 || h == 0) return;
    if (h < 0) h = -h;                               /* negative: already top-down */
    if (w > 4096 || h > 4096) return;                /* refuse the absurd */

    clr_used = dib_rd32(dib + 32);
    if (clr_used == 0u || clr_used > 16u) clr_used = 16u;
    pixel_off = hdr + clr_used * 4u;

    row_bytes = ((u32)w + 1u) / 2u;
    padded = (row_bytes + 3u) & ~3u;
    if (len < pixel_off + padded * (u32)h) return;   /* truncated */

    memset(&desc, 0, sizeof(desc));
    desc.width_px = w;
    desc.height_px = h;
    desc.palette_count = (u8)clr_used;
    for (i = 0; i < clr_used; i++) {
        const u8 *quad = dib + hdr + i * 4u;         /* RGBQUAD: B, G, R, 0 */
        desc.palette[i][0] = quad[2];
        desc.palette[i][1] = quad[1];
        desc.palette[i][2] = quad[0];
    }

    /* \picwgoal is the display size in twips and is what the model
       stores; without one, fall back to the pixel count so the image is
       at least placed rather than collapsed to nothing. */
    desc.display_width_twips  = ((p->pict_goal_w > 0 ? p->pict_goal_w : w * 15) * p->pict_scale_x) / 100;
    desc.display_height_twips = ((p->pict_goal_h > 0 ? p->pict_goal_h : h * 15) * p->pict_scale_y) / 100;

    if (p->sink->begin == NULL || p->sink->write == NULL) return;
    if (p->sink->begin(p->sink->user, w, h, path, (u32)sizeof(path), &path_len) != WP_OK) return;
    if (path_len == 0 || path_len >= sizeof(path)) return;

    {   /* rows: bottom-up and padded on the way in, top-down and packed
           on the way out */
        wp_bool bottom_up = (i32)dib_rd32(dib + 8) > 0;
        wp_status st = WP_OK;
        u32 y;

        for (y = 0; y < (u32)h && st == WP_OK; y++) {
            u32 src_row = bottom_up ? ((u32)h - 1u - y) : y;
            st = p->sink->write(p->sink->user, dib + pixel_off + src_row * padded, row_bytes);
        }
        if (p->sink->end != NULL) p->sink->end(p->sink->user);
        if (st != WP_OK) return;
    }

    if (wp_strpool_append(&p->doc->strings, (const u8 *)path, path_len,
                           &desc.blob_path) != WP_OK) { p->error = WP_NOMEM; return; }
    if (wp_document_image_add(p->doc, &desc, &handle) != WP_OK) { p->error = WP_NOMEM; return; }
    rtf_place_image(p, handle);
}

/* A picture's paragraph: its own, the same shape wp_edit_insert_image
   gives it. */
static void rtf_place_image(rtf_parser *p, wp_image handle)
{
    wp_section *sec;
    u32 new_idx;
    wp_paragraph *para;

    rtf_hide_image(p, handle);
    rtf_flush_run(p);
    if (p->error != WP_OK) return;
    rtf_ensure_paragraph(p);
    if (p->error != WP_OK) return;

    sec = wp_document_section_get(p->doc, p->section_idx);
    para = wp_section_paragraph_get(sec, p->para_idx);
    if (para->run_count > 0) {                 /* text already here: start a new one */
        if (wp_section_paragraph_add(sec, &new_idx) != WP_OK) { p->error = WP_NOMEM; return; }
        p->para_idx = new_idx;
        para = wp_section_paragraph_get(sec, new_idx);
    }
    para->kind = (u8)WP_PARA_IMAGE;
    para->image = handle;
    para->layout_dirty = WP_TRUE;
    /* The paragraph's own properties -- a centred picture is centred --
       which the \pict group has from its paragraph. */
    rtf_apply_pstyle_to_current_paragraph(p);
    p->para_pending = WP_TRUE;                 /* whatever follows gets its own */
    p->after_pict = WP_TRUE;
}

static u8 xe_fold(u8 c) { return (u8)((c >= 'A' && c <= 'Z') ? c + 32 : c); }

/* Does the paragraph's text (t, n bytes, up to `end`) end with w? */
static wp_bool xe_ends_with(const u8 *t, u32 end, const u8 *w, u32 wn)
{
    u32 i;
    if (wn == 0 || wn > end) return WP_FALSE;
    for (i = 0; i < wn; i++) if (xe_fold(t[end - wn + i]) != xe_fold(w[i])) return WP_FALSE;
    return (wp_bool)(end == wn || t[end - wn - 1] == ' ' || t[end - wn - 1] == '\t' ||
                     t[end - wn - 1] == '(' || t[end - wn - 1] == '"');
}

/* The paragraph byte offset `at` as a position: the run it is in. */
static wp_pos xe_pos(rtf_parser *p, wp_paragraph *para, u32 at, wp_bool is_end)
{
    wp_pos pos;
    u32 acc = 0;
    u16 ri;
    pos.section = p->section_idx;
    pos.paragraph = p->para_idx;
    pos.run = 0;
    pos.offset = 0;
    for (ri = 0; ri < para->run_count; ri++) {
        u32 len = para->runs[ri].text.length;
        if (at < acc + len || (is_end && at == acc + len)) {
            pos.run = ri;
            pos.offset = at - acc;
            return pos;
        }
        acc += len;
    }
    if (para->run_count > 0) {
        pos.run = (u32)para->run_count - 1u;
        pos.offset = para->runs[pos.run].text.length;
    }
    return pos;
}

/* An index entry read (\xe, or a field XE "main:sub"): the text just
   before it is marked with it -- as much as RetroWP said it marked, else
   the entry's own words where the text ends with them, else the last
   word. The marking is not an edit: the document stays unmodified. */
static void rtf_xe_commit(rtf_parser *p, wp_bool field)
{
    const u8 *b = p->xe_buf.bytes;
    u32 n = p->xe_buf.length, i = 0, ms, me, ss = 0, se = 0, total = 0, end, len, k;
    u8 sep = field ? (u8)':' : (u8)0x01;
    wp_section *sec;
    wp_paragraph *para;
    u8 *text;
    u16 ri;

    if (p->error != WP_OK || n == 0 || p->para_pending) return;
    if (field) {
        while (i < n && b[i] == ' ') i++;
        if (i + 2 > n || xe_fold(b[i]) != 'x' || xe_fold(b[i + 1]) != 'e' ||
            (i + 2 < n && b[i + 2] != ' ' && b[i + 2] != '"')) return;
        i += 2;
        while (i < n && b[i] == ' ') i++;
        if (i < n && b[i] == '"') {
            u32 q = ++i;
            while (q < n && b[q] != '"') q++;
            n = q;
        } else {
            u32 q = i;
            while (q < n && b[q] != ' ' && b[q] != '\\') q++;
            n = q;
        }
    }
    ms = i;
    me = ms;
    while (me < n && b[me] != sep) me++;
    if (me < n) { ss = me + 1u; se = n; }
    while (ms < me && b[ms] == ' ') ms++;
    while (me > ms && b[me - 1] == ' ') me--;
    while (ss < se && b[ss] == ' ') ss++;
    while (se > ss && b[se - 1] == ' ') se--;
    if (me == ms) return;

    sec = wp_document_section_get(p->doc, p->section_idx);
    if (sec == NULL || p->para_idx >= sec->para_count) return;
    para = wp_section_paragraph_get(sec, p->para_idx);
    for (ri = 0; ri < para->run_count; ri++) total += para->runs[ri].text.length;
    if (total == 0) return;
    text = (u8 *)mem_alloc(total);
    if (text == NULL) { p->error = WP_NOMEM; return; }
    k = 0;
    for (ri = 0; ri < para->run_count; ri++) {
        memcpy(text + k, wp_strpool_get(&p->doc->strings, para->runs[ri].text), para->runs[ri].text.length);
        k += para->runs[ri].text.length;
    }

    end = total;
    if (p->xe_len > 0) {
        len = (u32)p->xe_len > end ? end : (u32)p->xe_len;
    } else {
        while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\t')) end--;
        if (se > ss && xe_ends_with(text, end, b + ss, se - ss)) len = se - ss;
        else if (xe_ends_with(text, end, b + ms, me - ms)) len = me - ms;
        else {
            len = 0;
            while (len < end && text[end - len - 1] != ' ' && text[end - len - 1] != '\t') len++;
        }
    }
    mem_free(text);
    if (len == 0) return;

    {
        wp_undo_journal j;
        u8 was_modified = p->doc->modified;
        u32 was_edits = p->doc->edits;
        wp_status st;
        wp_undo_journal_init(&j);
        st = wp_index_mark(p->doc, &j, xe_pos(p, para, end - len, WP_FALSE), xe_pos(p, para, end, WP_TRUE),
                           b + ms, me - ms, b + ss, se - ss);
        wp_undo_journal_free(&j);
        p->doc->modified = was_modified;
        p->doc->edits = was_edits;
        if (st == WP_NOMEM) p->error = WP_NOMEM;
    }
}

/* Where the text has got to, as (section, paragraph, byte): the end of
   what is written, or for a start with a paragraph still to open, that
   paragraph's beginning. */
static void ann_here(rtf_parser *p, wp_bool for_start, u32 *si, u32 *pi, u32 *off)
{
    wp_section *sec;
    u32 total = 0;
    u16 ri;

    rtf_flush_run(p);
    *si = p->section_idx;
    sec = wp_document_section_get(p->doc, p->section_idx);
    if (sec == NULL) { *pi = 0; *off = 0; return; }
    if (p->para_pending && for_start) { *pi = sec->para_count; *off = 0; return; }
    *pi = p->para_idx;
    if (p->para_idx < sec->para_count) {
        wp_paragraph *para = wp_section_paragraph_get(sec, p->para_idx);
        for (ri = 0; ri < para->run_count; ri++) total += para->runs[ri].text.length;
    }
    *off = total;
}

/* (section, paragraph, byte) as a position: the run the byte is in. */
static wp_bool ann_pos(rtf_parser *p, u32 si, u32 pi, u32 at, wp_bool is_end, wp_pos *out)
{
    wp_section *sec = wp_document_section_get(p->doc, si);
    wp_paragraph *para;
    u32 acc = 0;
    u16 ri;

    if (sec == NULL || pi >= sec->para_count) return WP_FALSE;
    para = wp_section_paragraph_get(sec, pi);
    if (para->run_count == 0) return WP_FALSE;
    out->section = si;
    out->paragraph = pi;
    for (ri = 0; ri < para->run_count; ri++) {
        u32 len = para->runs[ri].text.length;
        if (at < acc + len || (is_end && at == acc + len)) {
            out->run = ri;
            out->offset = at - acc;
            return WP_TRUE;
        }
        acc += len;
    }
    out->run = (u32)para->run_count - 1u;
    out->offset = para->runs[out->run].text.length;
    return WP_TRUE;
}

/* An \atrfstart or \atrfend read: where it stood, under its id. */
static void rtf_atrf_commit(rtf_parser *p)
{
    u32 k, si, pi, off;

    if (p->error != WP_OK) return;
    p->atr_id[p->atr_len] = '\0';
    if (p->atr_kind == 3) { memcpy(p->ann_ref, p->atr_id, p->atr_len + 1u); return; }
    for (k = 0; k < p->ann_rng_count; k++) if (strcmp(p->ann_rng[k].id, p->atr_id) == 0) break;
    if (p->atr_kind == 1) {
        if (k == p->ann_rng_count) {
            if (p->ann_rng_count == RTF_MAX_ANN_RANGES) {   /* the oldest goes */
                memmove(&p->ann_rng[0], &p->ann_rng[1], sizeof(p->ann_rng[0]) * (RTF_MAX_ANN_RANGES - 1u));
                p->ann_rng_count--;
            }
            k = p->ann_rng_count++;
        }
        memset(&p->ann_rng[k], 0, sizeof(p->ann_rng[k]));
        memcpy(p->ann_rng[k].id, p->atr_id, p->atr_len + 1u);
        ann_here(p, WP_TRUE, &si, &pi, &off);
        p->ann_rng[k].si = si; p->ann_rng[k].pi = pi; p->ann_rng[k].off = off;
    } else if (p->atr_kind == 2 && k < p->ann_rng_count) {
        ann_here(p, WP_FALSE, &si, &pi, &off);
        p->ann_rng[k].has_end = 1;
        p->ann_rng[k].esi = si; p->ann_rng[k].epi = pi; p->ann_rng[k].eoff = off;
    }
}

/* An \annotation read: its text is a margin note on the text its id's
   \atrfstart and \atrfend went round -- or, with none, on the word
   before it. Not an edit: the document stays unmodified. */
static void rtf_ann_commit(rtf_parser *p)
{
    u32 n = p->ann_buf.length, k, si, pi, off;
    wp_pos start, end;
    wp_bool ok = WP_FALSE;

    while (n > 0 && p->ann_buf.bytes[n - 1] == ' ') n--;
    if (p->error != WP_OK || n == 0) return;
    ann_here(p, WP_FALSE, &si, &pi, &off);
    for (k = 0; k < p->ann_rng_count; k++) {
        if (strcmp(p->ann_rng[k].id, p->ann_ref) != 0) continue;
        if (p->ann_rng[k].has_end) { si = p->ann_rng[k].esi; pi = p->ann_rng[k].epi; off = p->ann_rng[k].eoff; }
        ok = (wp_bool)(ann_pos(p, p->ann_rng[k].si, p->ann_rng[k].pi, p->ann_rng[k].off, WP_FALSE, &start) &&
                       ann_pos(p, si, pi, off, WP_TRUE, &end));
        break;
    }
    if (!ok) {
        /* The word before: back over spaces, then to the next space. */
        wp_section *sec = wp_document_section_get(p->doc, si);
        wp_paragraph *para;
        u8 *text;
        u32 total = 0, e, b;
        u16 ri;
        if (sec == NULL || pi >= sec->para_count) return;
        para = wp_section_paragraph_get(sec, pi);
        for (ri = 0; ri < para->run_count; ri++) total += para->runs[ri].text.length;
        if (total == 0) return;
        text = (u8 *)mem_alloc(total);
        if (text == NULL) { p->error = WP_NOMEM; return; }
        e = 0;
        for (ri = 0; ri < para->run_count; ri++) {
            memcpy(text + e, wp_strpool_get(&p->doc->strings, para->runs[ri].text), para->runs[ri].text.length);
            e += para->runs[ri].text.length;
        }
        e = total;
        while (e > 0 && (text[e - 1] == ' ' || text[e - 1] == '\t')) e--;
        b = e;
        while (b > 0 && text[b - 1] != ' ' && text[b - 1] != '\t') b--;
        mem_free(text);
        if (b == e) return;
        ok = (wp_bool)(ann_pos(p, si, pi, b, WP_FALSE, &start) && ann_pos(p, si, pi, e, WP_TRUE, &end));
    }
    if (!ok || wp_pos_compare(start, end) >= 0) return;
    {
        wp_undo_journal j;
        u8 was_modified = p->doc->modified;
        u32 was_edits = p->doc->edits;
        wp_status st;
        wp_undo_journal_init(&j);
        st = wp_annot_set(p->doc, &j, start, end, p->ann_buf.bytes, n, NULL);
        wp_undo_journal_free(&j);
        p->doc->modified = was_modified;
        p->doc->edits = was_edits;
        if (st == WP_NOMEM) p->error = WP_NOMEM;
    }
}

static void rtf_pop(rtf_parser *p)
{
    if (p->error != WP_OK) return;
    if (p->depth == 0) { p->error = WP_BADFMT; return; }

    /* Leaving the \pict group is what says the picture is complete --
       there is no terminator inside it. */
    if (p->stack[p->depth].dest == RTF_DEST_PICT &&
        (p->depth == 0 || p->stack[p->depth - 1].dest != RTF_DEST_PICT)) {
        rtf_finish_pict(p);
        p->pic_hidden = WP_FALSE;   /* it said so of this one only */
    }
    /* Leaving a field instruction: was it the page number? */
    if (p->stack[p->depth].dest == RTF_DEST_FLDINST && p->depth > 0 &&
        p->stack[p->depth - 1].dest != RTF_DEST_FLDINST) {
        u32 k;
        p->fld_is_page = 0;
        for (k = 0; k + 4 <= p->fld_buf.length; k++) {
            if (memcmp(p->fld_buf.bytes + k, "PAGE", 4) == 0 &&
                (k + 4 == p->fld_buf.length || p->fld_buf.bytes[k + 4] == ' ' ||
                 p->fld_buf.bytes[k + 4] == '\\')) { p->fld_is_page = 1; break; }
            /* DATE, not SAVEDATE or PRINTDATE, which are other days. */
            if (memcmp(p->fld_buf.bytes + k, "DATE", 4) == 0 && (k == 0 || p->fld_buf.bytes[k - 1] == ' ') &&
                (k + 4 == p->fld_buf.length || p->fld_buf.bytes[k + 4] == ' ' ||
                 p->fld_buf.bytes[k + 4] == '\\')) { p->fld_is_page = 2; break; }
        }
    }
    /* Leaving the header or footer group: it becomes the section's --
       the first of several in one section wins, and it replaces the one
       inherited from the section before, an empty one included (that is
       how a section says it has none). */
    if ((p->stack[p->depth].dest == RTF_DEST_HEADER || p->stack[p->depth].dest == RTF_DEST_FOOTER) &&
        p->depth > 0 && p->stack[p->depth - 1].dest != p->stack[p->depth].dest) {
        wp_section *sec = wp_document_section_get(p->doc, p->section_idx);
        wp_bool is_header = (wp_bool)(p->stack[p->depth].dest == RTF_DEST_HEADER);
        wp_span *slot = is_header ? &sec->header : &sec->footer;
        wp_cstyle *style = is_header ? sec->header_style : sec->footer_style;
        u8 *have = is_header ? &p->sec_has_header : &p->sec_has_footer;
        u32 len = p->margin_buf.length, k;

        while (len > 0 && p->margin_buf.bytes[len - 1] == ' ') len--;
        if (!*have) {
            *have = 1;
            slot->offset = 0;
            slot->length = 0;
            for (k = 0; k < 3; k++) {
                style[k] = 0;
                if (len > 0 && (p->margin_styled & (1u << k)) &&
                    wp_document_margin_style(p->doc, &p->margin_cs[k], &style[k]) != WP_OK) {
                    p->error = WP_NOMEM;
                }
            }
            if (len > 0 && wp_strpool_append(&p->doc->strings, p->margin_buf.bytes, len, slot) != WP_OK) {
                p->error = WP_NOMEM;
            }
        }
        p->margin_buf.length = 0;
    }
    /* A \footnote group ends: its text is the pending note's. */
    if (p->stack[p->depth].dest == RTF_DEST_FOOTNOTE && p->depth > 0 &&
        p->stack[p->depth - 1].dest != RTF_DEST_FOOTNOTE && p->pend_count > 0) {
        p->pend[p->pend_count - 1].len = p->fn_text.length - p->pend[p->pend_count - 1].off;
    }
    /* A comment's id, or the comment itself, ends. */
    if (p->stack[p->depth].dest == RTF_DEST_ATRF && p->depth > 0 &&
        p->stack[p->depth - 1].dest != RTF_DEST_ATRF) rtf_atrf_commit(p);
    if (p->stack[p->depth].dest == RTF_DEST_ANN && p->depth > 0 &&
        p->stack[p->depth - 1].dest != RTF_DEST_ANN) rtf_ann_commit(p);
    /* An index entry's group ends: the text before it is marked. */
    if ((p->stack[p->depth].dest == RTF_DEST_XE || p->stack[p->depth].dest == RTF_DEST_XEFLD) &&
        p->depth > 0 && p->stack[p->depth - 1].dest != p->stack[p->depth].dest) {
        rtf_xe_commit(p, (wp_bool)(p->stack[p->depth].dest == RTF_DEST_XEFLD));
    }
    /* So may a \stylesheet entry. */
    if (p->stack[p->depth].dest == RTF_DEST_STYLESHEET && p->ss_len > 0) rtf_stylesheet_commit(p);
    /* A \fonttbl entry in its own group may omit its ';'. */
    if (p->stack[p->depth].dest == RTF_DEST_FONTTBL && p->ft_name.length > 0) rtf_fonttbl_commit(p);
    /* Leaving the table: the default font is in force from here on. */
    if (p->stack[p->depth].dest == RTF_DEST_FONTTBL && p->depth > 0 &&
        p->stack[p->depth - 1].dest != RTF_DEST_FONTTBL) {
        rtf_select_font(p, &p->stack[p->depth - 1], p->deff);
    }
    if (p->stack[p->depth].dest == RTF_DEST_GENERATOR && p->depth > 0 &&
        p->stack[p->depth - 1].dest != RTF_DEST_GENERATOR) {
        p->ours = (p->gen_len >= 7 && memcmp(p->gen, "RetroWP", 7) == 0) ? WP_TRUE : WP_FALSE;
        /* The table came first: what it said of the default font is
           now known to be the placeholder. */
        if (p->ours) rtf_select_font(p, &p->stack[p->depth - 1], p->deff);
    }
    p->depth--;
    p->skip = 0;   /* nor does it outlive the group the \uN was in */
}

/* -- control word / symbol dispatch ------------------------------------ */

/* The words a header's or footer's letters take their format from. */
static wp_bool rtf_is_char_word(const char *name)
{
    static const char *const words[] = { "plain", "f", "fs", "b", "i", "ul", "ulnone", "strike", "outl", "cf" };
    u32 i;
    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) if (strcmp(name, words[i]) == 0) return WP_TRUE;
    return WP_FALSE;
}

static void rtf_dispatch_control_word(rtf_parser *p, const char *name, wp_bool has_param, i32 param)
{
    rtf_state *st = &p->stack[p->depth];

    if (p->error != WP_OK) return;

    /* Charset declarations are recognized regardless of destination. */
    /* An unknown code page no longer refuses the file: its \'hh bytes
       decode as 1252 (right for every Western writer), and a modern
       writer spells everything outside it as \uN anyway. */
    if (strcmp(name, "ansi") == 0) { p->codepage = 1252; return; }
    if (strcmp(name, "ansicpg") == 0) {
        if (has_param && param > 0 && param < 65536 && (wp_codepage_known((u16)param) || param == (i32)WP_CP_SJIS)) p->codepage = (u16)param;
        return;
    }
    if (strcmp(name, "mac") == 0) { p->codepage = 10000; return; }
    if (strcmp(name, "pc") == 0)  { p->codepage = 437; return; }
    if (strcmp(name, "pca") == 0) { p->codepage = 850; return; }
    if (strcmp(name, "bin") == 0) {
        /* Raw binary follows, N bytes, in any destination: step over it
           or it would be parsed as RTF. */
        if (has_param && param > 0) {
            u32 n = (u32)param;
            p->pos = (n > p->len - p->pos) ? p->len : p->pos + n;
        }
        return;
    }

    if (p->star_pending) {
        u8 in_margin = (u8)(p->star_pending == 1);
        p->star_pending = 0;
        if (in_margin && strcmp(name, "fldinst") == 0) {
            st->dest = RTF_DEST_FLDINST;
            p->fld_buf.length = 0;
            return;
        }
        if (strcmp(name, "generator") == 0) {
            st->dest = RTF_DEST_GENERATOR;
            p->gen_len = 0;
            return;
        }
        /* A field in the body: its instruction is read for XE. */
        if (!in_margin && strcmp(name, "fldinst") == 0 && p->depth > 0 &&
            p->stack[p->depth - 1].dest == RTF_DEST_NORMAL) {
            rtf_flush_run(p);
            st->dest = RTF_DEST_XEFLD;
            p->xe_buf.length = 0;
            p->xe_len = -1;
            return;
        }
        /* A comment (a margin note): its text, and the ids round what it is on. */
        if (strcmp(name, "annotation") == 0 && p->depth > 0 && p->stack[p->depth - 1].dest == RTF_DEST_NORMAL) {
            rtf_flush_run(p);
            st->dest = RTF_DEST_ANN;
            p->ann_buf.length = 0;
            p->ann_ref[0] = '\0';
            return;
        }
        if ((strcmp(name, "atrfstart") == 0 || strcmp(name, "atrfend") == 0) && p->depth > 0 &&
            p->stack[p->depth - 1].dest == RTF_DEST_NORMAL) {
            st->dest = RTF_DEST_ATRF;
            p->atr_kind = (u8)(strcmp(name, "atrfstart") == 0 ? 1 : 2);
            p->atr_len = 0;
            return;
        }
        if (strcmp(name, "atnref") == 0 && p->depth > 0 && p->stack[p->depth - 1].dest == RTF_DEST_ANN) {
            st->dest = RTF_DEST_ATRF;
            p->atr_kind = 3;
            p->atr_len = 0;
            return;
        }
        /* RetroWP's own: a frame's stacking (T30.9), on the paragraph the
           group sits in -- 256 for behind the text, plus its z. */
        if (strcmp(name, "rwpstack") == 0 && p->depth > 0 && p->stack[p->depth - 1].dest == RTF_DEST_NORMAL) {
            if (has_param && param >= 0 && param < 512) {
                p->stack[p->depth - 1].frame.behind = (u8)(param >> 8);
                p->stack[p->depth - 1].frame.z = (u8)(param & 255);
            }
            return;
        }
        if (strcmp(name, "rwphide") == 0) {
            st->dest = RTF_DEST_PICNAME;
            p->pic_hidden = WP_TRUE;
            p->pic_name_len = 0;
            return;
        }
        /* RetroWP's own: how much text its \xe marks. */
        if (strcmp(name, "rwpxelen") == 0 && p->depth > 0 && p->stack[p->depth - 1].dest == RTF_DEST_XE) {
            if (has_param && param > 0) p->xe_len = param;
            return;
        }
    }
    if (strcmp(name, "deff") == 0) { if (has_param) p->deff = param; return; }

    if (st->dest == RTF_DEST_STYLESHEET) {
        /* An entry's number and kind; its formats are not read (they come
           from its first paragraph), its text is its name. */
        if (strcmp(name, "s") == 0) { p->ss_num = has_param ? param : 0; return; }
        if (strcmp(name, "cs") == 0 || strcmp(name, "ds") == 0 || strcmp(name, "ts") == 0) {
            p->ss_num = -1;
            return;
        }
        return;
    }
    if (strcmp(name, "s") == 0) {
        st->style_num = (u16)(has_param && param >= 0 && param < 0xFFFE ? param + 1 : 1);
        return;
    }

    if (st->dest == RTF_DEST_FONTTBL) {
        if (strcmp(name, "f") == 0) {
            if (p->ft_name.length > 0) rtf_fonttbl_commit(p);
            p->ft_num = has_param ? param : -1;
            p->ft_family = 0;
            p->ft_cp = 0;
            return;
        }
        if (strcmp(name, "fnil") == 0)    { p->ft_family = (u8)WP_FAMILY_NIL; return; }
        if (strcmp(name, "froman") == 0)  { p->ft_family = (u8)WP_FAMILY_ROMAN; return; }
        if (strcmp(name, "fswiss") == 0)  { p->ft_family = (u8)WP_FAMILY_SWISS; return; }
        if (strcmp(name, "fmodern") == 0) { p->ft_family = (u8)WP_FAMILY_MODERN; return; }
        if (strcmp(name, "fscript") == 0) { p->ft_family = (u8)WP_FAMILY_SCRIPT; return; }
        if (strcmp(name, "fdecor") == 0 || strcmp(name, "ftech") == 0 ||
            strcmp(name, "fbidi") == 0)   { p->ft_family = (u8)WP_FAMILY_DECOR; return; }
        if (strcmp(name, "fcharset") == 0) { p->ft_cp = rtf_charset_cp(has_param ? param : 0); return; }
        if (strcmp(name, "u") == 0 && has_param) {
            u8 enc[4];
            u32 k, en = utf8_encode((u32)((param < 0) ? param + 65536 : param), enc);
            for (k = 0; k < en; k++) (void)rtf_buf_append_byte(&p->ft_name, enc[k]);
            p->skip = st->uc;
            return;
        }
        return;   /* \fprq, \fttruetype, ...: nothing a name needs */
    }
    if (st->dest == RTF_DEST_GENERATOR) return;

    if (st->dest == RTF_DEST_SKIP) return;

    if (st->dest == RTF_DEST_ATRF) return;
    if (st->dest == RTF_DEST_ANN) {
        if (strcmp(name, "u") == 0 && has_param) {
            u8 enc[4];
            u32 k, en = utf8_encode((u32)((param < 0) ? param + 65536 : param), enc);
            for (k = 0; k < en && p->ann_buf.length < RTF_ANN_TEXT_MAX; k++) (void)rtf_buf_append_byte(&p->ann_buf, enc[k]);
            p->skip = st->uc;
            return;
        }
        if (strcmp(name, "uc") == 0) { st->uc = (u8)((has_param && param >= 0 && param < 256) ? param : 1); return; }
        if ((strcmp(name, "par") == 0 || strcmp(name, "line") == 0 || strcmp(name, "tab") == 0) &&
            p->ann_buf.length > 0 && p->ann_buf.bytes[p->ann_buf.length - 1] != ' ')
            (void)rtf_buf_append_byte(&p->ann_buf, ' ');
        return;   /* its formatting, \chatn, fields: nothing a note's words need */
    }

    if (st->dest == RTF_DEST_XE || st->dest == RTF_DEST_XEFLD) {
        if (strcmp(name, "u") == 0 && has_param) {
            u8 enc[4];
            u32 k, en = utf8_encode((u32)((param < 0) ? param + 65536 : param), enc);
            for (k = 0; k < en; k++) (void)rtf_buf_append_byte(&p->xe_buf, enc[k]);
            p->skip = st->uc;
            return;
        }
        if (strcmp(name, "uc") == 0) { st->uc = (u8)((has_param && param >= 0 && param < 256) ? param : 1); return; }
        return;   /* \v, \b, \pard ...: nothing an entry's words need */
    }
    if (strcmp(name, "xe") == 0 && st->dest == RTF_DEST_NORMAL) {
        rtf_flush_run(p);
        st->dest = RTF_DEST_XE;
        st->hidden = 0;
        p->xe_buf.length = 0;
        p->xe_len = -1;
        return;
    }

    /* Inside a captured header or footer only a few words mean anything:
       a tab is a part break ('|'), \chpgn or a PAGE field the page
       number ('#'), \chdate or a DATE field the date ('#D'), \par a space; paragraph and character formatting
       there must not reach the body's state, so paragraph words are
       ignored and character words last as long as the group. */
    if (st->dest == RTF_DEST_HEADER || st->dest == RTF_DEST_FOOTER) {
        if (strcmp(name, "tab") == 0) {
            (void)rtf_buf_append_byte(&p->margin_buf, '|');
            p->margin_dated = 0;
            if (p->margin_part < 2) p->margin_part++;
            return;
        }
        if (strcmp(name, "chdate") == 0 || strcmp(name, "chdpl") == 0 || strcmp(name, "chdpa") == 0) {
            rtf_margin_date(p, st);
            return;
        }
        if (strcmp(name, "chpgn") == 0) {
            rtf_margin_shown(p, st);
            (void)rtf_buf_append_byte(&p->margin_buf, '#');
            return;
        }
        if (strcmp(name, "par") == 0 || strcmp(name, "line") == 0) {
            if (p->margin_buf.length > 0) (void)rtf_buf_append_byte(&p->margin_buf, ' ');
            p->margin_dated = 0;
            return;
        }
        if (strcmp(name, "fldrslt") == 0) {
            /* The field's last shown result: the page number itself when
               the instruction was PAGE, which '#' stands for, or the
               date when it was DATE. */
            if (p->fld_is_page) {
                if (p->fld_is_page == 2) rtf_margin_date(p, st);
                else {
                    rtf_margin_shown(p, st);
                    (void)rtf_buf_append_byte(&p->margin_buf, '#');
                    p->margin_dated = 0;
                }
                st->dest = RTF_DEST_SKIP;
                p->fld_is_page = 0;
            }
            return;
        }
        if (strcmp(name, "u") == 0 && has_param) {
            u8 enc[4];
            u32 k, en = utf8_encode((u32)((param < 0) ? param + 65536 : param), enc);
            rtf_margin_shown(p, st);
            rtf_margin_after_date(p, enc[0]);
            for (k = 0; k < en; k++) (void)rtf_buf_append_byte(&p->margin_buf, enc[k]);
            p->skip = st->uc;
            return;
        }
        if (strcmp(name, "uc") == 0) { st->uc = (u8)((has_param && param >= 0 && param < 256) ? param : 1); return; }
        if (strcmp(name, "v") == 0) { st->hidden = (u8)(!has_param || param != 0); return; }
        /* Its character format is read like a run's; the group's end
           puts the body's back. */
        if (!rtf_is_char_word(name)) return;
    }
    if (st->dest == RTF_DEST_FLDINST) return;

    /* The header and footer (odd, or all, pages) are captured; the
       left-page and first-page variants stay skipped below. */
    if (strcmp(name, "header") == 0 || strcmp(name, "headerr") == 0 ||
        strcmp(name, "footer") == 0 || strcmp(name, "footerr") == 0) {
        rtf_flush_run(p);
        rtf_open_section(p);
        st->dest = (name[0] == 'h') ? RTF_DEST_HEADER : RTF_DEST_FOOTER;
        st->hidden = 0;
        st->char_flags = 0;
        st->size_twips = 240;
        st->color_r = st->color_g = st->color_b = 0;
        rtf_select_font(p, st, p->deff);
        p->margin_buf.length = 0;
        p->margin_part = 0;
        p->margin_dated = 0;
        p->margin_styled = 0;
        return;
    }

    /* Destinations: recognized so their content is skipped rather than
       mis-imported as document text (docs/formats/rtf.md). */
    /* Word's left/right/first-page headers and footers, list-number
       text (\pntext, \listtext -- the number is generated, not text),
       \pn and the file and revision tables join them: all of these
       leaked into the body before. */
    if (strcmp(name, "fonttbl") == 0) {
        st->dest = RTF_DEST_FONTTBL;
        p->ft_num = -1;
        p->ft_name.length = 0;
        return;
    }
    if (strcmp(name, "footnote") == 0) {
        st->dest = RTF_DEST_FOOTNOTE;
        if (p->pend_count < 32) {
            if (p->note_last == 0) p->note_last = ++p->note_next;   /* a note with no mark of its own */
            p->pend[p->pend_count].id = p->note_last;
            p->pend[p->pend_count].off = p->fn_text.length;
            p->pend[p->pend_count].len = 0;
            p->pend_count++;
        }
        p->note_last = 0;
        return;
    }
    if (st->dest == RTF_DEST_FOOTNOTE) {
        /* A note's text is read plain: a paragraph or line break a space,
           everything else -- its mark, its formatting -- passed over. */
        if ((strcmp(name, "par") == 0 || strcmp(name, "line") == 0 || strcmp(name, "tab") == 0) &&
            p->fn_text.length > p->pend[p->pend_count > 0 ? p->pend_count - 1 : 0].off) {
            (void)rtf_buf_append_byte(&p->fn_text, ' ');
        }
        return;
    }
    if (strcmp(name, "chftn") == 0) {
        /* A footnote's mark in the text: a run of its own, raised, naming
           the note that the \footnote after it holds. */
        u16 saved = st->char_flags;
        rtf_flush_run(p);
        st->char_flags = (u16)(st->char_flags | WP_STYLE_SUPER);
        st->note = ++p->note_next;
        p->note_last = st->note;
        rtf_emit_char(p, '0');
        rtf_flush_run(p);
        st->char_flags = saved;
        st->note = 0;
        return;
    }
    if (strcmp(name, "stylesheet") == 0) {
        st->dest = RTF_DEST_STYLESHEET;
        p->ss_len = 0;
        p->ss_num = 0;
        return;
    }
    if (strcmp(name, "info") == 0 ||
        strcmp(name, "object") == 0 ||
        strcmp(name, "headerl") == 0 ||
        strcmp(name, "headerf") == 0 || strcmp(name, "footerl") == 0 ||
        strcmp(name, "footerf") == 0 ||
        strcmp(name, "pntext") == 0 || strcmp(name, "listtext") == 0 ||
        strcmp(name, "pn") == 0 || strcmp(name, "filetbl") == 0 ||
        strcmp(name, "revtbl") == 0 || strcmp(name, "fldinst") == 0) {
        st->dest = RTF_DEST_SKIP;
        return;
    }
    if (strcmp(name, "pict") == 0) {
        /* Always read: a metafile becomes a drawing, which needs nothing
           from the caller. A bitmap's pixels are kept only when the
           caller gave a sink to put them in (the text path checks). */
        st->dest = RTF_DEST_PICT;
        p->pict_buf.length = 0;
        p->pict_is_dib = WP_FALSE;
        p->pict_is_wmf = WP_FALSE;
        p->pict_scale_x = p->pict_scale_y = 100;
        p->pict_nibble_pending = WP_FALSE;
        p->pict_dropped = WP_FALSE;
        p->pict_w = p->pict_h = 0;
        p->pict_goal_w = p->pict_goal_h = 0;
        return;
    }
    if (st->dest == RTF_DEST_PICT) {
        if (strcmp(name, "dibitmap") == 0)  { p->pict_is_dib = WP_TRUE; return; }
        if (strcmp(name, "wmetafile") == 0) { p->pict_is_wmf = WP_TRUE; return; }
        if (strcmp(name, "picscalex") == 0) { if (has_param && param > 0) p->pict_scale_x = param; return; }
        if (strcmp(name, "picscaley") == 0) { if (has_param && param > 0) p->pict_scale_y = param; return; }
        if (strcmp(name, "picw") == 0)      { p->pict_w = param; return; }
        if (strcmp(name, "pich") == 0)      { p->pict_h = param; return; }
        if (strcmp(name, "picwgoal") == 0)  { p->pict_goal_w = param; return; }
        if (strcmp(name, "pichgoal") == 0)  { p->pict_goal_h = param; return; }
        return;   /* every other picture control word: not ours to act on */
    }
    if (strcmp(name, "colortbl") == 0) {
        st->dest = RTF_DEST_COLORTBL;
        p->color_count = 0;
        p->pending_r = p->pending_g = p->pending_b = 0;
        return;
    }

    /* Paragraph formatting. */
    if (strcmp(name, "pard") == 0) {
        rtf_flush_run(p);
        st->style_num = 0;
        st->align = WP_ALIGN_LEFT;
        st->indent_left = 0; st->indent_right = 0; st->indent_first = 0;
        st->space_before = 0; st->space_after = 0;
        st->sl = 0; st->slmult = 0;
        st->pagebb = 0;
        st->border_sides = st->border_side = 0;
        st->border_kind = (u8)WP_BORDER_SINGLE;
        st->border_width = 0; st->border_space = 0;
        st->shading = 0;
        st->intbl = 0;
        st->framed = 0;
        memset(&st->frame, 0, sizeof(st->frame));
        p->border_on_cell = 0;
        p->tab_count = 0;
        p->tab_kind_pending = (u8)WP_TAB_LEFT;
        p->tab_leader_pending = (u8)WP_LEADER_NONE;
        return;
    }
    if (strcmp(name, "par") == 0)  { rtf_end_paragraph(p); return; }
    if (strcmp(name, "line") == 0) { rtf_end_paragraph(p); return; }
    if (strcmp(name, "ql") == 0) { st->align = WP_ALIGN_LEFT; return; }
    if (strcmp(name, "qr") == 0) { st->align = WP_ALIGN_RIGHT; return; }
    if (strcmp(name, "qc") == 0) { st->align = WP_ALIGN_CENTER; return; }
    if (strcmp(name, "qj") == 0) { st->align = WP_ALIGN_JUSTIFY; return; }
    if (strcmp(name, "li") == 0) { st->indent_left = has_param ? param : 0; return; }
    if (strcmp(name, "ri") == 0) { st->indent_right = has_param ? param : 0; return; }
    if (strcmp(name, "fi") == 0) { st->indent_first = has_param ? param : 0; return; }
    if (strcmp(name, "sb") == 0) { st->space_before = has_param ? param : 0; return; }
    if (strcmp(name, "sa") == 0) { st->space_after = has_param ? param : 0; return; }
    if (strcmp(name, "sl") == 0) { st->sl = has_param ? param : 0; return; }
    if (strcmp(name, "pagebb") == 0) { st->pagebb = (u8)(!has_param || param != 0); return; }
    if (strcmp(name, "slmult") == 0) { st->slmult = (u8)(has_param && param != 0); return; }
    /* Borders: a side word, then the words describing it. The model has
       one kind, width and spacing for every side; the last given wins. */
    if (strcmp(name, "brdrt") == 0) { p->border_on_cell = 0; st->border_side = WP_BORDER_TOP; st->border_sides |= WP_BORDER_TOP; return; }
    if (strcmp(name, "brdrb") == 0) { p->border_on_cell = 0; st->border_side = WP_BORDER_BOTTOM; st->border_sides |= WP_BORDER_BOTTOM; return; }
    if (strcmp(name, "brdrl") == 0) { p->border_on_cell = 0; st->border_side = WP_BORDER_LEFT; st->border_sides |= WP_BORDER_LEFT; return; }
    if (strcmp(name, "brdrr") == 0) { p->border_on_cell = 0; st->border_side = WP_BORDER_RIGHT; st->border_sides |= WP_BORDER_RIGHT; return; }
    if (strcmp(name, "box") == 0) { p->border_on_cell = 0; st->border_side = WP_BORDER_BOX; st->border_sides = WP_BORDER_BOX; return; }
    if (strcmp(name, "brdrnone") == 0) { st->border_sides = (u8)(st->border_sides & ~st->border_side); return; }
    if (strcmp(name, "brdrs") == 0) { if (p->border_on_cell) p->trow.border_kind = (u8)WP_BORDER_SINGLE; else st->border_kind = (u8)WP_BORDER_SINGLE; return; }
    if (strcmp(name, "brdrdb") == 0) { if (p->border_on_cell) p->trow.border_kind = (u8)WP_BORDER_DOUBLE; else st->border_kind = (u8)WP_BORDER_DOUBLE; return; }
    if (strcmp(name, "brdrth") == 0) { if (p->border_on_cell) p->trow.border_kind = (u8)WP_BORDER_THICK; else st->border_kind = (u8)WP_BORDER_THICK; return; }
    if (strcmp(name, "brdrw") == 0) {
        i32 w = (has_param && param > 0) ? param : 0;
        if (p->border_on_cell) p->trow.border_width = w; else st->border_width = w;
        return;
    }
    if (strcmp(name, "brsp") == 0) { st->border_space = (has_param && param > 0) ? param : 0; return; }
    /* Tables (docs/document-model.md, "Tables"). */
    if (strcmp(name, "trowd") == 0) {
        memset(&p->trow, 0, sizeof(p->trow));
        p->cell_borders_pending = 0;
        p->cell_shade_pending = 0;
        return;
    }
    if (strcmp(name, "trleft") == 0) { p->trow.left = has_param ? param : 0; return; }
    if (strcmp(name, "trgaph") == 0) { p->trow.gap = (has_param && param > 0) ? param : 0; return; }
    if (strcmp(name, "trrh") == 0) { p->trow.height = has_param ? param : 0; return; }
    if (strcmp(name, "clbrdrt") == 0) { p->border_on_cell = 1; p->cell_borders_pending |= WP_BORDER_TOP; return; }
    if (strcmp(name, "clbrdrb") == 0) { p->border_on_cell = 1; p->cell_borders_pending |= WP_BORDER_BOTTOM; return; }
    if (strcmp(name, "clbrdrl") == 0) { p->border_on_cell = 1; p->cell_borders_pending |= WP_BORDER_LEFT; return; }
    if (strcmp(name, "clbrdrr") == 0) { p->border_on_cell = 1; p->cell_borders_pending |= WP_BORDER_RIGHT; return; }
    if (strcmp(name, "clshdng") == 0) {
        i32 pct = has_param ? (param + 50) / 100 : 0;
        p->cell_shade_pending = (u8)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
        return;
    }
    if (strcmp(name, "cellx") == 0) {
        if (p->trow.cell_count < WP_MAX_CELLS) {
            u8 k = p->trow.cell_count++;
            p->trow.cell_right[k] = has_param ? param : 0;
            p->trow.cell_borders[k] = p->cell_borders_pending;
            p->trow.cell_shading[k] = p->cell_shade_pending;
        }
        p->cell_borders_pending = 0;
        p->cell_shade_pending = 0;
        p->border_on_cell = 0;
        return;
    }
    if (strcmp(name, "intbl") == 0) { st->intbl = 1; return; }
    /* Frames (docs/document-model.md, "Frames"). */
    if (strcmp(name, "posx") == 0) { st->framed = 1; st->frame.x = has_param ? param : 0; return; }
    if (strcmp(name, "posy") == 0) { st->framed = 1; st->frame.y = has_param ? param : 0; return; }
    if (strcmp(name, "absw") == 0) { st->framed = 1; st->frame.w = (has_param && param > 0) ? param : 0; return; }
    if (strcmp(name, "absh") == 0) { st->framed = 1; st->frame.h = has_param ? param : 0; return; }
    if (strcmp(name, "phpg") == 0) { st->framed = 1; st->frame.xref = (u8)WP_FRAME_X_PAGE; return; }
    if (strcmp(name, "phmrg") == 0 || strcmp(name, "phcol") == 0) { st->framed = 1; st->frame.xref = (u8)WP_FRAME_X_MARGIN; return; }
    if (strcmp(name, "pvpg") == 0) { st->framed = 1; st->frame.yref = (u8)WP_FRAME_Y_PAGE; return; }
    if (strcmp(name, "pvmrg") == 0) { st->framed = 1; st->frame.yref = (u8)WP_FRAME_Y_MARGIN; return; }
    if (strcmp(name, "pvpara") == 0) { st->framed = 1; st->frame.yref = (u8)WP_FRAME_Y_PARA; return; }
    if (strcmp(name, "cell") == 0 || strcmp(name, "row") == 0) {
        wp_section *tsec;
        wp_paragraph *tpara;
        wp_bool is_row = (wp_bool)(name[0] == 'r');

        /* \cell ends its paragraph; \row marks the one \cell just ended. */
        if (!is_row) rtf_end_paragraph(p);
        if (p->error != WP_OK) return;
        tsec = wp_document_section_get(p->doc, p->section_idx);
        tpara = wp_section_paragraph_get(tsec, p->para_idx);
        if (tpara != NULL && tpara->trow != 0) {
            tpara->tflags = (u8)(tpara->tflags | WP_TCELL_END | (is_row ? WP_TROW_END : 0));
        }
        return;
    }
    if (strcmp(name, "shading") == 0) {
        i32 pct = has_param ? (param + 50) / 100 : 0;   /* hundredths of a percent */
        st->shading = (u8)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
        return;
    }
    if (strcmp(name, "tqr") == 0) { p->tab_kind_pending = (u8)WP_TAB_RIGHT; return; }
    if (strcmp(name, "tqc") == 0) { p->tab_kind_pending = (u8)WP_TAB_CENTER; return; }
    if (strcmp(name, "tqdec") == 0) { p->tab_kind_pending = (u8)WP_TAB_DECIMAL; return; }
    if (strcmp(name, "tb") == 0) { p->tab_kind_pending = (u8)WP_TAB_LEFT; return; }   /* bar tab: not drawn */
    /* Leaders: dots (\tldot, and Word's middle dots \tlmdot), dashes,
       and a line (\tlul, and a thick one \tlth); \tleq's double line
       is read as a line. */
    if (strcmp(name, "tldot") == 0 || strcmp(name, "tlmdot") == 0) { p->tab_leader_pending = (u8)WP_LEADER_DOTS; return; }
    if (strcmp(name, "tlhyph") == 0) { p->tab_leader_pending = (u8)WP_LEADER_DASHES; return; }
    if (strcmp(name, "tlul") == 0 || strcmp(name, "tlth") == 0 || strcmp(name, "tleq") == 0) {
        p->tab_leader_pending = (u8)WP_LEADER_LINE;
        return;
    }
    if (strcmp(name, "tx") == 0) {
        /* A stop, kept sorted; past twelve the rest are dropped. */
        if (has_param && param > 0 && p->tab_count < WP_MAX_TABS) {
            u8 at = p->tab_count;
            while (at > 0 && p->tab_pos[at - 1] > param) {
                p->tab_pos[at] = p->tab_pos[at - 1];
                p->tab_kind[at] = p->tab_kind[at - 1];
                p->tab_leader[at] = p->tab_leader[at - 1];
                at--;
            }
            p->tab_pos[at] = param;
            p->tab_kind[at] = p->tab_kind_pending;
            p->tab_leader[at] = p->tab_leader_pending;
            p->tab_count++;
        }
        p->tab_kind_pending = (u8)WP_TAB_LEFT;
        p->tab_leader_pending = (u8)WP_LEADER_NONE;
        return;
    }
    /* \sectd: this section's properties back to the document's. */
    if (strcmp(name, "sectd") == 0) {
        wp_section *sec;
        rtf_open_section(p);
        sec = wp_document_section_get(p->doc, p->section_idx);
        sec->page_width = p->doc_page[0];
        sec->page_height = p->doc_page[1];
        sec->margin_left = p->doc_page[2];
        sec->margin_right = p->doc_page[3];
        sec->margin_top = p->doc_page[4];
        sec->margin_bottom = p->doc_page[5];
        sec->columns = 0;   /* one column, as RTF's default */
        sec->col_gap = 0;
        sec->title_page = 0;
        sec->header_dist = 0;
        sec->footer_dist = 0;
        return;
    }
    /* \titlepg: the section's first page has its own header and footer
       (\headerf, \footerf) -- none, as RetroWP keeps it. */
    if (strcmp(name, "titlepg") == 0) {
        wp_section *sec;
        rtf_open_section(p);
        sec = wp_document_section_get(p->doc, p->section_idx);
        sec->title_page = (u8)(!has_param || param != 0);
        return;
    }
    /* \headery, \footery: how far the header is from the top of the paper
       and the footer from the bottom. */
    if (has_param && (strcmp(name, "headery") == 0 || strcmp(name, "footery") == 0)) {
        wp_section *sec;
        rtf_open_section(p);
        sec = wp_document_section_get(p->doc, p->section_idx);
        if (param < 0 || param > 31680) return;
        if (name[0] == 'h') sec->header_dist = param; else sec->footer_dist = param;
        return;
    }
    /* Columns (M19): \colsN and the gap between them, \colsxN. */
    if (has_param && (strcmp(name, "cols") == 0 || strcmp(name, "colsx") == 0)) {
        wp_section *sec;
        rtf_open_section(p);
        sec = wp_document_section_get(p->doc, p->section_idx);
        if (name[4] == '\0') sec->columns = (u8)(param < 1 ? 1 : param > 6 ? 6 : param);
        else if (param >= 0) sec->col_gap = param;
        return;
    }
    /* Page setup, document-wide (\paperw...: the document's, and the
       section being read) or for the section alone (\pgwsxn...). */
    if (has_param && param > 0 &&
        (strcmp(name, "paperw") == 0 || strcmp(name, "pgwsxn") == 0 ||
         strcmp(name, "paperh") == 0 || strcmp(name, "pghsxn") == 0)) {
        wp_section *sec;
        wp_bool w = (wp_bool)(name[1] == 'a' ? name[5] == 'w' : name[2] == 'w');
        if (name[1] == 'a') p->doc_page[w ? 0 : 1] = param;
        else rtf_open_section(p);
        sec = wp_document_section_get(p->doc, p->section_idx);
        if (w) sec->page_width = param;
        else sec->page_height = param;
        return;
    }
    if (has_param && param >= 0 &&
        (strncmp(name, "marg", 4) == 0) &&
        (strcmp(name + 4, "l") == 0 || strcmp(name + 4, "r") == 0 ||
         strcmp(name + 4, "t") == 0 || strcmp(name + 4, "b") == 0 ||
         strcmp(name + 4, "lsxn") == 0 || strcmp(name + 4, "rsxn") == 0 ||
         strcmp(name + 4, "tsxn") == 0 || strcmp(name + 4, "bsxn") == 0)) {
        wp_section *sec;
        if (name[5] == '\0') {          /* \margl...: the document's too */
            p->doc_page[name[4] == 'l' ? 2 : name[4] == 'r' ? 3 : name[4] == 't' ? 4 : 5] = param;
        } else {
            rtf_open_section(p);
        }
        sec = wp_document_section_get(p->doc, p->section_idx);
        switch (name[4]) {
        case 'l': sec->margin_left = param; break;
        case 'r': sec->margin_right = param; break;
        case 't': sec->margin_top = param; break;
        default:  sec->margin_bottom = param; break;
        }
        return;
    }
    /* A nested table (\itap 2 and deeper) comes in flattened into its
       outer cell: its cells tab-separated, its rows paragraphs. (\cell and
       \row themselves are tables, above.) */
    if (strcmp(name, "nestcell") == 0) { rtf_emit_char(p, '\t'); return; }
    if (strcmp(name, "nestrow") == 0) {
        if (p->run_buf.length > 0 && p->run_buf.bytes[p->run_buf.length - 1] == '\t') p->run_buf.length--;
        rtf_end_paragraph(p);
        return;
    }
    /* A page or section break ends the paragraph. After \page the next
       one starts a page (page_break_before); after \sect it starts the
       next section, which starts a page of its own (\sbkpage, the
       default and the only kind this model has). */
    if (strcmp(name, "page") == 0 || strcmp(name, "sect") == 0 || strcmp(name, "column") == 0) {
        /* Straight after a \par (Word's usual "\par\page") there is no
           paragraph to end -- ending one would add an empty paragraph at
           every break. */
        if (!p->para_pending || p->run_buf.length > 0) rtf_end_paragraph(p);
        if (name[0] == 'p') {
            p->break_next = WP_BREAK_PAGE;
        } else if (name[0] == 'c') {
            p->break_next = WP_BREAK_COLUMN;   /* \column: the next starts a column */
        } else {
            p->sect_pending = 1;      /* two in a row are one: no section without a paragraph */
        }
        return;
    }

    /* Character formatting. */
    if (strcmp(name, "plain") == 0) {
        /* Back to the default character format -- Word writes \pard\plain
           before nearly every paragraph, and without this a bold or a
           size carried on into text meant to be plain. */
        rtf_flush_run(p);
        st->char_flags = 0;
        st->size_twips = 240;
        st->color_r = st->color_g = st->color_b = 0;
        st->hidden = 0;
        rtf_select_font(p, st, p->deff);
        return;
    }
    if (strcmp(name, "f") == 0) {
        rtf_flush_run(p);
        rtf_select_font(p, st, has_param ? param : p->deff);
        return;
    }
    if (strcmp(name, "v") == 0) {
        rtf_flush_run(p);
        st->hidden = (u8)(!has_param || param != 0);
        return;
    }
    if (strcmp(name, "uc") == 0) { st->uc = (u8)((has_param && param >= 0 && param < 256) ? param : 1); return; }
    if (strcmp(name, "u") == 0) {
        /* A Unicode character (signed 16-bit in the source), then \ucN
           fallback characters for readers that do not know \u. */
        if (has_param) {
            u32 cp = (u32)((param < 0) ? param + 65536 : param);
            rtf_emit_cp(p, cp);   /* dropped there in a skipped destination */
            p->skip = st->uc;
        }
        return;
    }
    if (strcmp(name, "b") == 0) {
        rtf_flush_run(p);
        if (!has_param || param) st->char_flags = (u16)(st->char_flags | WP_STYLE_BOLD);
        else st->char_flags = (u16)(st->char_flags & ~WP_STYLE_BOLD);
        return;
    }
    if (strcmp(name, "i") == 0) {
        rtf_flush_run(p);
        if (!has_param || param) st->char_flags = (u16)(st->char_flags | WP_STYLE_ITALIC);
        else st->char_flags = (u16)(st->char_flags & ~WP_STYLE_ITALIC);
        return;
    }
    if (strcmp(name, "ul") == 0) {
        rtf_flush_run(p);
        if (!has_param || param) st->char_flags = (u16)(st->char_flags | WP_STYLE_UNDERLINE);
        else st->char_flags = (u16)(st->char_flags & ~WP_STYLE_UNDERLINE);
        return;
    }
    if (strcmp(name, "ulnone") == 0) { rtf_flush_run(p); st->char_flags = (u16)(st->char_flags & ~WP_STYLE_UNDERLINE); return; }
    if (strcmp(name, "strike") == 0) {
        rtf_flush_run(p);
        if (!has_param || param) st->char_flags = (u16)(st->char_flags | WP_STYLE_STRIKE);
        else st->char_flags = (u16)(st->char_flags & ~WP_STYLE_STRIKE);
        return;
    }
    if (strcmp(name, "outl") == 0) {
        rtf_flush_run(p);
        if (!has_param || param) st->char_flags = (u16)(st->char_flags | WP_STYLE_OUTLINE);
        else st->char_flags = (u16)(st->char_flags & ~WP_STYLE_OUTLINE);
        return;
    }
    if (strcmp(name, "super") == 0) {
        rtf_flush_run(p);
        st->char_flags = (u16)((st->char_flags & ~WP_STYLE_SUB) | WP_STYLE_SUPER);
        return;
    }
    if (strcmp(name, "sub") == 0) {
        rtf_flush_run(p);
        st->char_flags = (u16)((st->char_flags & ~WP_STYLE_SUPER) | WP_STYLE_SUB);
        return;
    }
    if (strcmp(name, "nosupersub") == 0) {
        rtf_flush_run(p);
        st->char_flags = (u16)(st->char_flags & ~(WP_STYLE_SUPER | WP_STYLE_SUB));
        return;
    }
    if (strcmp(name, "fs") == 0) {
        rtf_flush_run(p);
        if (has_param) st->size_twips = param * 10; /* half-points -> twips */
        return;
    }
    if (strcmp(name, "cf") == 0) {
        rtf_flush_run(p);
        if (has_param && param >= 0 && (u32)param < p->color_count) {
            st->color_r = p->color_table[param][0];
            st->color_g = p->color_table[param][1];
            st->color_b = p->color_table[param][2];
        }
        return;
    }

    /* Color table entries -- only meaningful while inside \colortbl. */
    if (st->dest == RTF_DEST_COLORTBL) {
        if (strcmp(name, "red") == 0)   { p->pending_r = has_param ? (u8)param : 0; return; }
        if (strcmp(name, "green") == 0) { p->pending_g = has_param ? (u8)param : 0; return; }
        if (strcmp(name, "blue") == 0)  { p->pending_b = has_param ? (u8)param : 0; return; }
    }

    if (strcmp(name, "tab") == 0)       { rtf_emit_char(p, '\t'); return; }
    if (strcmp(name, "emdash") == 0)    { rtf_emit_cp(p, 0x2014); return; }
    if (strcmp(name, "endash") == 0)    { rtf_emit_cp(p, 0x2013); return; }
    if (strcmp(name, "lquote") == 0)    { rtf_emit_cp(p, 0x2018); return; }
    if (strcmp(name, "rquote") == 0)    { rtf_emit_cp(p, 0x2019); return; }
    if (strcmp(name, "ldblquote") == 0) { rtf_emit_cp(p, 0x201C); return; }
    if (strcmp(name, "rdblquote") == 0) { rtf_emit_cp(p, 0x201D); return; }
    if (strcmp(name, "bullet") == 0)    { rtf_emit_cp(p, 0x2022); return; }

    /* Anything else: unrecognized control word -- ignored (its text, if
       any follows, is still imported), per RTF's own forward-
       compatibility rule. See docs/formats/rtf.md. */
}

static void rtf_dispatch_control_symbol(rtf_parser *p, u8 sym)
{
    if (p->error != WP_OK) return;

    switch (sym) {
    /* Source characters: the second byte of a Shift-JIS pair can be any
       of the three, and a \uN's fallback too. */
    case '{': rtf_source_char(p, '{'); return;
    case '}': rtf_source_char(p, '}'); return;
    case '\\': rtf_source_char(p, '\\'); return;
    case '~': rtf_emit_char(p, ' '); return;  /* non-breaking space -> space (documented approximation) */
    case '-': return;                          /* optional hyphen -- dropped */
    case '_': rtf_emit_char(p, '-'); return;   /* non-breaking hyphen -> hyphen */
    case ':':                                  /* an index entry's sub-entry follows */
        if (p->stack[p->depth].dest == RTF_DEST_XE) (void)rtf_buf_append_byte(&p->xe_buf, 0x01);
        return;
    case '*':
        /* Inside a header or footer, \*\fldinst is read (to tell a page
           number field); everywhere else a starred group is skipped. */
        /* \*\generator is read anywhere (1: in a margin, 2: not). */
        p->star_pending = (u8)((p->stack[p->depth].dest == RTF_DEST_HEADER ||
                                p->stack[p->depth].dest == RTF_DEST_FOOTER) ? 1 : 2);
        p->stack[p->depth].dest = RTF_DEST_SKIP;
        return;
    case '\'': {
        u8 hi, lo;
        if (p->pos + 1 >= p->len) { p->error = WP_BADFMT; return; }
        hi = p->src[p->pos];
        lo = p->src[p->pos + 1];
        if (!is_hex(hi) || !is_hex(lo)) { p->error = WP_BADFMT; return; }
        p->pos += 2;
        rtf_source_char(p, (u8)(hex_val(hi) * 16 + hex_val(lo)));
        return;
    }
    default:
        return; /* unrecognized symbol -- ignored, same policy as unknown control words */
    }
}

static void rtf_handle_backslash(rtf_parser *p)
{
    u8 c;

    if (p->pos >= p->len) { p->error = WP_BADFMT; return; }
    c = p->src[p->pos];

    if (is_alpha(c)) {
        char name[32];
        u32 name_len = 0;
        i32 param = 0;
        wp_bool has_param = WP_FALSE;
        wp_bool neg = WP_FALSE;

        while (p->pos < p->len && is_alpha(p->src[p->pos]) && name_len < sizeof(name) - 1) {
            name[name_len++] = (char)p->src[p->pos];
            p->pos++;
        }
        name[name_len] = '\0';

        if (p->pos < p->len && p->src[p->pos] == '-') { neg = WP_TRUE; p->pos++; }
        /* The spec makes a parameter a signed 16-bit number; real files
           stay inside 32 bits. A longer digit run is read to its end but
           held at 99,999,999, so it cannot overflow an i32 (undefined
           behaviour, and after only ten digits on a 32-bit-long target)
           -- found by host/tools/fuzz_formats.c. */
        while (p->pos < p->len && is_digit(p->src[p->pos])) {
            has_param = WP_TRUE;
            if (param < 10000000L) param = param * 10 + (i32)(p->src[p->pos] - '0');
            else param = 99999999L;
            p->pos++;
        }
        if (neg) param = -param;

        /* A single trailing space delimits the control word and is
           consumed, not emitted as a literal space. */
        if (p->pos < p->len && p->src[p->pos] == ' ') p->pos++;

        rtf_dispatch_control_word(p, name, has_param, param);
    } else {
        p->pos++;
        rtf_dispatch_control_symbol(p, c);
    }
}

static void rtf_finish(rtf_parser *p)
{
    rtf_flush_run(p);
    if (p->error != WP_OK) return;
    if (p->para_pending) return; /* last thing was a closing \par -- no phantom trailing paragraph */
    rtf_apply_pstyle_to_current_paragraph(p);
    rtf_flush_notes(p);   /* a last paragraph with no \par still has its notes */
}

/* Word draws consecutive paragraphs with the same borders and indents as
   one box -- that is how RTF writes a boxed section: \box on every
   paragraph. The model rules each paragraph's own sides (docmodel.h), so
   inside such a run every paragraph but the first loses its top rule
   and every one but the last its bottom. */
static wp_bool same_box(const wp_para_style *a, const wp_para_style *b)
{
    return (wp_bool)(a != NULL && b != NULL && a->border_sides != 0 &&
                     a->border_sides == b->border_sides && a->border_kind == b->border_kind &&
                     a->border_width == b->border_width && a->border_space == b->border_space &&
                     a->indent_left == b->indent_left && a->indent_right == b->indent_right);
}

static wp_status set_sides(wp_document *doc, wp_paragraph *para, u8 sides)
{
    const wp_para_style *cur = wp_document_pstyle_get(doc, para->style);
    wp_para_style ps;
    wp_pstyle h;

    if (cur == NULL || cur->border_sides == sides) return WP_OK;
    ps = *cur;
    ps.border_sides = sides;
    if (wp_document_pstyle_find_or_add(doc, &ps, &h) != WP_OK) return WP_NOMEM;
    wp_paragraph_pstyle_set(para, h);
    return WP_OK;
}

static wp_status rtf_join_border_groups(wp_document *doc)
{
    u32 si, pi;

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);

        for (pi = 0; pi < sec->para_count; ) {
            const wp_para_style *first = wp_document_pstyle_get(doc, sec->paras[pi].style);
            u32 end = pi + 1, k;
            u8 sides;

            /* A box is one frame's, or the main text's: it never runs
               from one frame into the next or out into the page. */
            while (end < sec->para_count && sec->paras[end].frame == sec->paras[pi].frame &&
                   same_box(first, wp_document_pstyle_get(doc, sec->paras[end].style))) end++;
            if (end - pi < 2) { pi = end; continue; }
            sides = first->border_sides;
            for (k = pi; k < end; k++) {
                u8 s = sides;
                if (k > pi) s = (u8)(s & ~WP_BORDER_TOP);
                if (k + 1 < end) s = (u8)(s & ~WP_BORDER_BOTTOM);
                if (set_sides(doc, &sec->paras[k], s) != WP_OK) return WP_NOMEM;
                first = wp_document_pstyle_get(doc, sec->paras[pi].style);   /* the table may have moved */
            }
            pi = end;
        }
    }
    return WP_OK;
}

wp_status format_rtf_import_images(const u8 *bytes, u32 len, wp_document *doc,
                                    const wp_image_sink *sink)
{
    rtf_parser *p;
    wp_status st;
    wp_section *sec;
    u32 para_idx;

    /* \rtf1, or \rtf0 -- what Atari Works and other early writers put,
       the same language before Microsoft numbered it. */
    if (len < 6 || bytes[0] != '{' || memcmp(bytes + 1, "\\rtf", 4) != 0 ||
        (bytes[5] != '1' && bytes[5] != '0')) return WP_BADFMT;

    st = wp_document_init(doc);
    if (st != WP_OK) return st;

    /* On the heap: 64 nested group states are kilobytes, and an Amiga
       program launched from RUN has a 4 KB stack in all. */
    p = (rtf_parser *)mem_alloc((u32)sizeof(rtf_parser));
    if (p == NULL) { wp_document_free(doc); return WP_NOMEM; }
    memset(p, 0, sizeof(*p));
    p->src = bytes;
    p->len = len;
    p->pos = 6;
    p->doc = doc;
    p->stack[0].char_flags = 0;
    p->stack[0].size_twips = 240; /* matches wp_document_init's default cstyle size */
    p->stack[0].color_r = 0; p->stack[0].color_g = 0; p->stack[0].color_b = 0;
    p->stack[0].align = WP_ALIGN_LEFT;
    p->stack[0].dest = RTF_DEST_NORMAL;
    p->stack[0].uc = 1;
    p->codepage = 1252;
    p->ft_num = -1;
    p->doc_page[0] = 12240; p->doc_page[1] = 15840;   /* RTF's defaults: Letter, an inch */
    p->doc_page[2] = p->doc_page[3] = p->doc_page[4] = p->doc_page[5] = 1440;
    p->depth = 0;
    p->error = WP_OK;
    p->sink = sink;

    if (wp_document_section_add(doc, &p->section_idx) != WP_OK) { mem_free(p); wp_document_free(doc); return WP_NOMEM; }
    sec = wp_document_section_get(doc, p->section_idx);
    if (wp_section_paragraph_add(sec, &para_idx) != WP_OK) { mem_free(p); wp_document_free(doc); return WP_NOMEM; }
    p->para_idx = para_idx;
    p->para_pending = WP_FALSE;

    while (p->pos < p->len && p->error == WP_OK) {
        u8 c = p->src[p->pos];

        if (c == '{') {
            rtf_push(p);
            p->pos++;
        } else if (c == '}') {
            rtf_flush_run(p);
            if (p->depth == 0) { p->pos++; break; } /* the document's closing brace */
            rtf_pop(p);
            p->pos++;
        } else if (c == '\\') {
            p->pos++;
            rtf_handle_backslash(p);
        } else if (c == '\r' || c == '\n') {
            p->pos++; /* raw source formatting, not document content */
        } else {
            rtf_source_char(p, c);
            p->pos++;
        }
    }

    if (p->error == WP_OK) rtf_finish(p);

    rtf_buf_free(&p->run_buf);
    rtf_buf_free(&p->xe_buf);
    rtf_buf_free(&p->ann_buf);
    rtf_buf_free(&p->margin_buf);
    rtf_buf_free(&p->fld_buf);
    rtf_buf_free(&p->ft_name);
    rtf_buf_free(&p->fn_text);
    rtf_buf_free(&p->ft_names);
    rtf_buf_free(&p->pict_buf);

    st = p->error;
    mem_free(p);
    wp_jis_close();
    if (st == WP_OK) st = rtf_join_border_groups(doc);
    if (st != WP_OK) {
        wp_document_free(doc);
        return st;
    }
    return WP_OK;
}

wp_status format_rtf_import(const u8 *bytes, u32 len, wp_document *doc)
{
    return format_rtf_import_images(bytes, len, doc, NULL);
}
