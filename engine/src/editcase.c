/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "editing.h"
#include "utf8.h"

/* Case changes over a range (wp_edit_change_case, editing.h).

   Every mapping here keeps a character's UTF-8 length -- ASCII to ASCII,
   Latin-1, Greek and Cyrillic letters two bytes to two bytes -- so a run's text can
   be replaced segment by segment without any byte position moving. That
   is what keeps the runs' styles: each segment is re-inserted just after
   itself (so it takes its own run's style) and the original deleted. */

/* Cyrillic's letters past the 66 of Russian come in pairs, capital
   first, except U+04C1-U+04CE (small first after U+04C0, palochka). */
static wp_bool cyr_paired(u32 c)
{
    return (wp_bool)((c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) ||
                     (c >= 0x4D0 && c <= 0x52F));
}

static u32 to_upper(u32 c)
{
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;       /* a-grave .. thorn */
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return c - 32;    /* alpha .. omega */
    if (c == 0x3C2) return 0x3A3;                                 /* final sigma */
    if (c == 0x3AC) return 0x386;
    if (c >= 0x3AD && c <= 0x3AF) return c - 37;                  /* epsilon, eta, iota tonos */
    if (c == 0x3CC) return 0x38C;
    if (c == 0x3CD || c == 0x3CE) return c - 63;                  /* upsilon, omega tonos */
    if (c >= 0x430 && c <= 0x44F) return c - 32;                  /* а .. я */
    if (c >= 0x450 && c <= 0x45F) return c - 80;                  /* ѐ .. џ */
    if (cyr_paired(c) && (c & 1u)) return c - 1;
    if (c >= 0x4C2 && c <= 0x4CE && !(c & 1u)) return c - 1;
    if (c == 0x4CF) return 0x4C0;
    return c;
}

static u32 to_lower(u32 c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 32;
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (cyr_paired(c) && !(c & 1u)) return c + 1;
    if (c >= 0x4C1 && c <= 0x4CD && (c & 1u)) return c + 1;
    if (c == 0x4C0) return 0x4CF;
    return c;
}

/* A letter, for where Capitalise's words begin: anything with a case,
   and digits and the apostrophe, so "don't" and "4th" stay one word. */
static wp_bool in_word(u32 c)
{
    return (wp_bool)(to_upper(c) != c || to_lower(c) != c ||
                     (c >= '0' && c <= '9') || c == '\'' || c == 0x2019 || c == 0xDF);
}

/* Rewrites bytes[0..len) in place. *in_word_io carries Capitalise's
   "inside a word" across segments, so a word split between two runs
   (half of it bold) is still one word. */
static void map_bytes(u8 *bytes, u32 len, u8 mode, wp_bool *in_word_io)
{
    u32 i = 0;

    while (i < len) {
        u32 c, out_c, n = utf8_decode(bytes + i, len - i, &c);
        u8 enc[4];

        if (n == 0) { i++; continue; }
        switch (mode) {
        case WP_CASE_UPPER: out_c = to_upper(c); break;
        case WP_CASE_LOWER: out_c = to_lower(c); break;
        default:
            out_c = *in_word_io ? to_lower(c) : to_upper(c);
            *in_word_io = in_word(c);
            break;
        }
        if (out_c != c && utf8_encode(out_c, enc) == n) memcpy(bytes + i, enc, n);
        i += n;
    }
}

static wp_selection sel_of_range(wp_pos a, wp_pos b)
{
    wp_selection s;
    s.anchor = a;
    s.caret = b;
    return s;
}

/* Capitalise: whether the character just before p, in p's paragraph,
   is part of a word. Its case may already have changed (this runs back
   to front), but whether it HAS a case has not. */
static wp_bool word_before(const wp_document *doc, wp_pos p)
{
    wp_pos before = wp_pos_prev(doc, p);
    u8 tmp[8];
    u32 n = 0, c = 0;

    if (wp_pos_compare(before, p) == 0 || before.paragraph != p.paragraph) return WP_FALSE;
    if (wp_document_extract_text(doc, sel_of_range(before, p), tmp, sizeof(tmp), &n) != WP_OK) return WP_FALSE;
    return (wp_bool)(utf8_decode(tmp, n, &c) > 0 && in_word(c));
}

/* A position as a byte count into its paragraph, and back: the runs are
   cut differently afterwards, the bytes are not. Back prefers the start
   of a run to the end of the one before it. */
static u32 para_offset(const wp_paragraph *para, wp_pos p)
{
    u32 r, off = 0;

    for (r = 0; r < p.run && r < para->run_count; r++) off += para->runs[r].text.length;
    return off + p.offset;
}

static wp_pos from_para_offset(const wp_paragraph *para, wp_pos p, u32 off)
{
    u32 r;

    p.run = 0;
    p.offset = 0;
    for (r = 0; r < para->run_count; r++) {
        u32 len = para->runs[r].text.length;
        p.run = r;
        if (off < len || r + 1 == para->run_count) { p.offset = off < len ? off : len; return p; }
        off -= len;
    }
    return p;
}

wp_status wp_edit_change_case(wp_document *doc, wp_undo_journal *journal,
                              wp_pos *a, wp_pos *b, u8 mode)
{
    wp_pos lo, hi;
    wp_section *sec;
    u32 lo_off, hi_off, pi;
    wp_bool swapped;
    wp_status st = WP_OK;
    u8 buf[64];

    swapped = (wp_bool)(wp_pos_compare(*a, *b) > 0);
    lo = swapped ? *b : *a;
    hi = swapped ? *a : *b;
    if (wp_pos_compare(lo, hi) == 0) return WP_OK;
    if (lo.section != hi.section) return WP_RANGE;
    sec = wp_document_section_get(doc, lo.section);
    if (sec == NULL || hi.paragraph >= sec->para_count) return WP_RANGE;
    lo_off = para_offset(&sec->paras[lo.paragraph], lo);
    hi_off = para_offset(&sec->paras[hi.paragraph], hi);

    /* Back to front, so a run split or removed never moves one still to do. */
    wp_undo_group_begin(journal);
    for (pi = hi.paragraph + 1; pi-- > lo.paragraph && st == WP_OK; ) {
        wp_paragraph *para = &sec->paras[pi];
        u32 r_first = (pi == lo.paragraph) ? lo.run : 0;
        u32 r_last = (pi == hi.paragraph) ? hi.run : (u32)para->run_count;
        u32 r;

        if (para->run_count == 0) continue;
        if (r_last >= para->run_count) r_last = (u32)para->run_count - 1u;
        for (r = r_last + 1; r-- > r_first && st == WP_OK; ) {
            u32 s = (pi == lo.paragraph && r == lo.run) ? lo.offset : 0;
            u32 e = (pi == hi.paragraph && r == hi.run) ? hi.offset : para->runs[r].text.length;
            u32 done = e;

            /* In pieces of the buffer's size, last piece first. */
            while (done > s && st == WP_OK) {
                u32 from = (done - s > sizeof(buf)) ? done - (u32)sizeof(buf) : s;
                wp_pos at;
                wp_bool w;

                /* Never cut a character in two: a piece starts on one. */
                while (from > s && (wp_strpool_get(&doc->strings, para->runs[r].text)[from] & 0xC0) == 0x80) from++;
                memcpy(buf, wp_strpool_get(&doc->strings, para->runs[r].text) + from, done - from);
                at.section = lo.section;
                at.paragraph = pi;
                at.run = r;
                at.offset = from;
                w = (mode == WP_CASE_CAPITAL) ? word_before(doc, at) : WP_FALSE;
                map_bytes(buf, done - from, mode, &w);
                if (memcmp(buf, wp_strpool_get(&doc->strings, para->runs[r].text) + from, done - from) != 0) {
                    at.offset = done;
                    st = wp_edit_insert_text(doc, journal, at, buf, done - from, NULL);
                    if (st == WP_OK) {
                        st = wp_edit_delete_range(doc, journal, lo.section, pi, (u16)r, from, done);
                    }
                    para = &sec->paras[pi];   /* the run array may have moved */
                }
                done = from;
            }
        }
    }
    wp_undo_group_end(journal);

    lo = from_para_offset(&sec->paras[lo.paragraph], lo, lo_off);
    hi = from_para_offset(&sec->paras[hi.paragraph], hi, hi_off);
    if (swapped) { *a = hi; *b = lo; } else { *a = lo; *b = hi; }
    return st;
}
