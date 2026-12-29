/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "translate.h"
#include "merge.h"
#include "offload.h"
#include "strpool.h"
#include "toc.h"
#include "platform.h"
#include "marginline.h"

/* M32: see translate.h. Everything a paragraph needs is on the heap: the
   Amiga gives a program 4 KB of stack. */

const wp_language wp_translate_languages[] = {
    { "en", "English" },    { "fr", "French" },     { "de", "German" },
    { "es", "Spanish" },    { "it", "Italian" },    { "pt", "Portuguese" },
    { "nl", "Dutch" },      { "sv", "Swedish" },    { "da", "Danish" },
    { "no", "Norwegian" },  { "fi", "Finnish" },    { "el", "Greek" },
    { "ru", "Russian" },    { "uk", "Ukrainian" },  { "ja", "Japanese" }
};
const u32 wp_translate_language_count =
    (u32)(sizeof(wp_translate_languages) / sizeof(wp_translate_languages[0]));

/* Formats and kept pieces one paragraph may mark. A paragraph with more
   formats sends the rest as its commonest (a rare loss); one with more
   kept pieces is not translated, since a lost footnote number orphans
   its note. */
#define TR_STYLES 48u
#define TR_KEEPS  64u

/* Three refusals in a row and the link is taken to be gone. */
#define TR_GIVE_UP 3u   /* wp_translate_job's run_si/run_item hold this many */

typedef struct {
    wp_cstyle base;
    wp_cstyle style[TR_STYLES + 1];      /* 1..n_style */
    u32       n_style;
    u8       *src;                       /* the paragraph's text, all runs */
    u32       keep_at[TR_KEEPS + 1];     /* 1..n_keep, into src */
    u32       keep_len[TR_KEEPS + 1];
    wp_cstyle keep_style[TR_KEEPS + 1];
    u8        keep_used[TR_KEEPS + 1];
    u32       n_keep;
    u8       *enc;                       /* src with its marks */
    u32       enc_len;
} tr_para;

typedef struct {
    wp_cstyle style;
    u32       at;
    u32       len;
} tr_seg;

static wp_bool is_word_byte(u8 c)
{
    return (wp_bool)(c >= 0x80 || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'));
}

/* A run's footnote number, 0 for none (and for a handle with no style). */
static u16 note_of(wp_document *doc, wp_cstyle cs)
{
    const wp_char_style *c = wp_document_cstyle_get(doc, cs);
    return c != NULL ? c->note : 0;
}

static u32 put_num(u8 *o, u32 n)
{
    u8 d[10];
    u32 k = 0, w = 0;

    do { d[k++] = (u8)('0' + n % 10u); n /= 10u; } while (n != 0 && k < 10);
    while (k > 0) o[w++] = d[--k];
    return w;
}

static u32 put_tag(u8 *o, char kind, u32 n)
{
    u32 w = 0;

    o[w++] = '<';
    if (kind == 'e') { o[w++] = '/'; o[w++] = 's'; }
    else o[w++] = (u8)kind;
    w += put_num(o + w, n);
    if (kind == 'x') o[w++] = '/';
    o[w++] = '>';
    return w;
}

/* A mark at t[i]: its length (0 for none); *kind 's' opens, 'e' closes,
   'x' is a kept piece, 'n' a mark to drop (</xN>). Forgiving about case
   and a space before "/>", as a model writes them. */
static u32 tag_at(const u8 *t, u32 len, u32 i, u8 *kind, u32 *num)
{
    u32 j = i + 1, n = 0, digits = 0;
    wp_bool close = WP_FALSE;
    u8 k;

    if (t[i] != '<') return 0;
    if (j < len && t[j] == '/') { close = WP_TRUE; j++; }
    if (j >= len) return 0;
    k = t[j];
    if (k == 'S') k = 's';
    if (k == 'X') k = 'x';
    if (k != 's' && k != 'x') return 0;
    j++;
    while (j < len && t[j] >= '0' && t[j] <= '9' && digits < 4) { n = n * 10u + (u32)(t[j] - '0'); j++; digits++; }
    if (digits == 0) return 0;
    while (j < len && t[j] == ' ') j++;
    if (!close && j < len && t[j] == '/') j++;
    if (j >= len || t[j] != '>') return 0;
    *num = n;
    if (close) *kind = (u8)(k == 's' ? 'e' : 'n');
    else *kind = k;
    return j + 1 - i;
}

static void tr_free(tr_para *p)
{
    if (p->src != NULL) mem_free(p->src);
    if (p->enc != NULL) mem_free(p->enc);
    mem_free(p);
}

static u32 style_id(tr_para *p, wp_cstyle cs)
{
    u32 k;

    if (cs == p->base) return 0;
    for (k = 1; k <= p->n_style; k++) if (p->style[k] == cs) return k;
    if (p->n_style >= TR_STYLES) return 0;
    p->style[++p->n_style] = cs;
    return p->n_style;
}

/* The paragraph's text with its marks, into a new tr_para. *out NULL and
   WP_OK for one with no words or too many kept pieces (*too_many set). */
static wp_status tr_encode(wp_document *doc, wp_paragraph *para, tr_para **out, wp_bool *too_many)
{
    tr_para *p;
    u32 total = 0, i, at, cap, best_len = 0;
    u16 r;
    wp_bool words = WP_FALSE;
    u32 open = 0;

    *out = NULL;
    *too_many = WP_FALSE;
    if (para->kind != WP_PARA_TEXT || para->run_count == 0) return WP_OK;
    for (r = 0; r < para->run_count; r++) total += wp_paragraph_run_get(para, r)->text.length;
    if (total == 0) return WP_OK;

    p = (tr_para *)mem_alloc((u32)sizeof(tr_para));
    if (p == NULL) return WP_NOMEM;
    memset(p, 0, sizeof(*p));
    cap = total * 2u + 20u * (u32)para->run_count + 32u;
    p->src = (u8 *)mem_alloc(total);
    p->enc = (u8 *)mem_alloc(cap);
    if (p->src == NULL || p->enc == NULL) {
        tr_free(p);
        return WP_NOMEM;
    }

    /* The text, and the commonest format among the words (not counting
       footnote numbers). */
    at = 0;
    for (r = 0; r < para->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(para, r);
        const u8 *t = wp_strpool_get(&doc->strings, run->text);
        u32 sum = 0;
        u16 q;

        if (t != NULL && run->text.length > 0) memcpy(p->src + at, t, run->text.length);
        at += run->text.length;
        if (note_of(doc, run->style) != 0) continue;
        for (q = 0; q < para->run_count; q++)
            if (wp_paragraph_run_get(para, q)->style == run->style &&
                note_of(doc, run->style) == 0)
                sum += wp_paragraph_run_get(para, q)->text.length;
        if (sum > best_len) { best_len = sum; p->base = run->style; }
    }
    if (best_len == 0) p->base = wp_paragraph_run_get(para, 0)->style;

    /* The marked text. */
    at = 0;
    for (r = 0; r < para->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(para, r);
        u32 n = run->text.length, pos = 0, id;
        wp_bool keep_run = (wp_bool)(note_of(doc, run->style) != 0);

        if (n == 0) continue;
        if (keep_run) {
            if (p->n_keep >= TR_KEEPS) { *too_many = WP_TRUE; tr_free(p); return WP_OK; }
            p->n_keep++;
            p->keep_at[p->n_keep] = at;
            p->keep_len[p->n_keep] = n;
            p->keep_style[p->n_keep] = run->style;
            p->enc_len += put_tag(p->enc + p->enc_len, 'x', p->n_keep);
            at += n;
            continue;
        }
        id = style_id(p, run->style);
        if (id != open) {
            if (open != 0) p->enc_len += put_tag(p->enc + p->enc_len, 'e', open);
            if (id != 0) p->enc_len += put_tag(p->enc + p->enc_len, 's', id);
            open = id;
        }
        while (pos < n) {
            u32 fs, fe, na, nl, stop;

            if (wp_merge_next_field(p->src + at, n, pos, &fs, &fe, &na, &nl)) stop = fs;
            else { stop = n; fs = fe = n; }
            for (i = pos; i < stop; i++) {
                if (is_word_byte(p->src[at + i])) words = WP_TRUE;
                p->enc[p->enc_len++] = p->src[at + i];
            }
            if (fs < n) {
                if (p->n_keep >= TR_KEEPS) { *too_many = WP_TRUE; tr_free(p); return WP_OK; }
                p->n_keep++;
                p->keep_at[p->n_keep] = at + fs;
                p->keep_len[p->n_keep] = fe - fs;
                p->keep_style[p->n_keep] = run->style;
                p->enc_len += put_tag(p->enc + p->enc_len, 'x', p->n_keep);
            }
            pos = fe;
        }
        at += n;
    }
    if (open != 0) p->enc_len += put_tag(p->enc + p->enc_len, 'e', open);
    if (!words) { tr_free(p); return WP_OK; }
    *out = p;
    return WP_OK;
}

/* The translated, marked text back into segments over `o` (a buffer at
   least reply_len + every kept piece long). `strict`: WP_FALSE when the
   marks did not hold together; with strict off every word takes the
   base format and only kept pieces keep theirs. */
static wp_bool tr_decode(tr_para *p, const u8 *t, u32 len, wp_bool strict, u8 *o, u32 *o_len,
                         tr_seg *seg, u32 *n_seg)
{
    u32 i = 0, w = 0, ns = 0, k, open = 0;
    wp_bool ok = WP_TRUE;
    wp_cstyle cur = p->base;
    u8 seen[TR_STYLES + 1];

    memset(seen, 0, sizeof(seen));

    for (k = 1; k <= p->n_keep; k++) p->keep_used[k] = 0;
    seg[0].style = cur;
    seg[0].at = 0;
    seg[0].len = 0;

#define TR_NEW_SEG(st) do { \
        if (seg[ns].len > 0) { ns++; seg[ns].at = w; seg[ns].len = 0; } \
        seg[ns].style = (st); seg[ns].at = w; } while (0)

    while (i < len) {
        u8 kind;
        u32 num, tl = tag_at(t, len, i, &kind, &num);

        if (tl == 0) {
            o[w++] = t[i++];
            seg[ns].len++;
            continue;
        }
        i += tl;
        if (kind == 's') {
            if (num == 0 || num > p->n_style || open != 0) ok = WP_FALSE;
            if (num >= 1 && num <= p->n_style) {
                open = num;
                seen[num] = 1;
                if (strict) TR_NEW_SEG(p->style[num]);
            }
        } else if (kind == 'e') {
            if (num != open) ok = WP_FALSE;
            open = 0;
            if (strict) TR_NEW_SEG(p->base);
        } else if (kind == 'x') {
            if (num == 0 || num > p->n_keep || p->keep_used[num]) { ok = WP_FALSE; continue; }
            p->keep_used[num] = 1;
            TR_NEW_SEG(p->keep_style[num]);
            memcpy(o + w, p->src + p->keep_at[num], p->keep_len[num]);
            w += p->keep_len[num];
            seg[ns].len = p->keep_len[num];
            TR_NEW_SEG(strict && open != 0 ? p->style[open] : p->base);
        }
    }
    if (open != 0) ok = WP_FALSE;
    for (k = 1; k <= p->n_style; k++) if (!seen[k]) ok = WP_FALSE;   /* a format the reply dropped */
    for (k = 1; k <= p->n_keep; k++) {
        if (p->keep_used[k]) continue;
        ok = WP_FALSE;
        TR_NEW_SEG(p->keep_style[k]);
        memcpy(o + w, p->src + p->keep_at[k], p->keep_len[k]);
        w += p->keep_len[k];
        seg[ns].len = p->keep_len[k];
        TR_NEW_SEG(p->base);
    }
#undef TR_NEW_SEG
    if (seg[ns].len > 0) ns++;
    *o_len = w;
    *n_seg = ns;
    return ok;
}

static wp_bool is_space(u8 c)
{
    return (wp_bool)(c == ' ' || c == '\t' || c == '\r' || c == '\n');
}

/* Text pieces of at most WP_TRANSLATE_PIECE_MAX, each cut after a
   sentence where it can be and otherwise after a space, then sent; the
   replies joined into one buffer (*out, mem_alloc'd). A format open at a
   cut is closed at the end of its piece and opened again at the start
   of the next, so every piece is whole. */
static wp_status tr_send(const u8 *enc, u32 len, const char *lang, wp_translate_fn fn, void *user,
                         u8 **out, u32 *out_len)
{
    u8 *acc = NULL, *piece;
    u32 acc_len = 0, start = 0;
    u32 open_at_start = 0;
    wp_bool joined_space = (wp_bool)(strcmp(lang, "ja") != 0);

    piece = (u8 *)mem_alloc(WP_TRANSLATE_PIECE_MAX + 32u);
    if (piece == NULL) return WP_NOMEM;
    while (start < len) {
        u32 end = len, i, cut_sentence = 0, cut_space = 0, open = open_at_start, open_cut_s = 0,
            open_cut_w = 0, pl = 0, rl = 0, room, cut_forced = 0, open_cut_f = 0;
        u8 *reply = NULL;
        wp_status st;

        room = WP_TRANSLATE_PIECE_MAX - 8u;
        if (len - start > room) {
            for (i = start; i < len && i - start < room; i++) {
                u8 kind;
                u32 num, tl = tag_at(enc, len, i, &kind, &num);
                if (tl > 0) {
                    if (kind == 's') open = num;
                    else if (kind == 'e') open = 0;
                    i += tl - 1;
                    continue;
                }
                if ((enc[i] & 0xC0) != 0x80) { cut_forced = i; open_cut_f = open; }
                if (is_space(enc[i]) && i > start) {
                    u8 c = enc[i - 1];
                    cut_space = i + 1;
                    open_cut_w = open;
                    if (c == '.' || c == '!' || c == '?' || c == ':' || c == ';') {
                        cut_sentence = i + 1;
                        open_cut_s = open;
                    }
                } else if (i >= start + 2 && enc[i - 2] == 0xE3 && enc[i - 1] == 0x80 && enc[i] == 0x82) {
                    cut_sentence = i + 1;   /* after 。 */
                    open_cut_s = open;
                }
            }
            if (cut_sentence > start) { end = cut_sentence; open = open_cut_s; }
            else if (cut_space > start) { end = cut_space; open = open_cut_w; }
            else if (cut_forced > start) { end = cut_forced; open = open_cut_f; }
            else { end = start + room; open = 0; }
        } else {
            open = 0;
        }
        if (open_at_start != 0) pl += put_tag(piece + pl, 's', open_at_start);
        memcpy(piece + pl, enc + start, end - start);
        pl += end - start;
        if (open != 0) pl += put_tag(piece + pl, 'e', open);

        st = fn(user, lang, piece, pl, &reply, &rl);
        if (st != WP_OK) {
            mem_free(piece);
            if (acc != NULL) mem_free(acc);
            return st;
        }
        {
            u32 need = acc_len + rl + 1u;
            u8 *grown = (u8 *)mem_alloc(need);
            if (grown == NULL) {
                mem_free(reply);
                mem_free(piece);
                if (acc != NULL) mem_free(acc);
                return WP_NOMEM;
            }
            if (acc_len > 0) memcpy(grown, acc, acc_len);
            if (acc != NULL) mem_free(acc);
            acc = grown;
            {
                u32 skip = 0;
                /* The format this piece reopens, closed at the end of the
                   last: one span again. */
                if (open_at_start != 0) {
                    u8 tag[12];
                    u32 tl = put_tag(tag, 'e', open_at_start), ol;
                    u32 a = acc_len;
                    while (a > 0 && is_space(acc[a - 1])) a--;
                    if (a >= tl && memcmp(acc + a - tl, tag, tl) == 0) {
                        u32 r0 = 0;
                        while (r0 < rl && is_space(reply[r0])) r0++;
                        ol = put_tag(tag, 's', open_at_start);
                        if (rl - r0 >= ol && memcmp(reply + r0, tag, ol) == 0) {
                            acc_len = a - tl;
                            skip = r0 + ol;
                        }
                    }
                }
                if (acc_len > 0 && joined_space && rl > skip && !is_space(acc[acc_len - 1]) &&
                    !is_space(reply[skip]))
                    acc[acc_len++] = ' ';
                if (rl > skip) memcpy(acc + acc_len, reply + skip, rl - skip);
                acc_len += rl - skip;
            }
            mem_free(reply);
        }
        open_at_start = open;
        start = end;
    }
    mem_free(piece);
    *out = acc;
    *out_len = acc_len;
    return WP_OK;
}

static void trim(const u8 **t, u32 *len)
{
    while (*len > 0 && is_space((*t)[0])) { (*t)++; (*len)--; }
    while (*len > 0 && is_space((*t)[*len - 1])) (*len)--;
}

wp_status wp_translate_paragraph(wp_document *doc, wp_paragraph *para, const char *lang,
                                 wp_translate_fn fn, void *user, wp_bool *plain)
{
    tr_para *p = NULL;
    wp_bool too_many, ok;
    wp_status st;
    u8 *reply = NULL, *o = NULL;
    const u8 *t;
    u32 rl = 0, tl, o_len = 0, n_seg = 0, k, cap;
    tr_seg *seg = NULL;
    wp_span span;
    u16 idx;

    *plain = WP_FALSE;
    st = tr_encode(doc, para, &p, &too_many);
    if (st != WP_OK) return st;
    if (p == NULL) return too_many ? WP_ERR : WP_OK;
    st = tr_send(p->enc, p->enc_len, lang, fn, user, &reply, &rl);
    if (st != WP_OK) { tr_free(p); return st == WP_NOMEM ? WP_NOMEM : WP_ERR; }
    t = reply;
    tl = rl;
    trim(&t, &tl);
    if (tl == 0) { mem_free(reply); tr_free(p); return WP_ERR; }

    cap = tl + 1u;
    for (k = 1; k <= p->n_keep; k++) cap += p->keep_len[k];
    o = (u8 *)mem_alloc(cap);
    seg = (tr_seg *)mem_alloc((tl / 4u + 2u * p->n_keep + 4u) * (u32)sizeof(tr_seg));
    if (o == NULL || seg == NULL) {
        if (o != NULL) mem_free(o);
        if (seg != NULL) mem_free(seg);
        mem_free(reply);
        tr_free(p);
        return WP_NOMEM;
    }
    ok = tr_decode(p, t, tl, WP_TRUE, o, &o_len, seg, &n_seg);
    if (!ok) {
        *plain = WP_TRUE;
        tr_decode(p, t, tl, WP_FALSE, o, &o_len, seg, &n_seg);
    }
    mem_free(reply);

    /* Same-format neighbours as one run. */
    if (n_seg > 1) {
        u32 w = 0;
        for (k = 1; k < n_seg; k++) {
            if (seg[k].style == seg[w].style && seg[w].at + seg[w].len == seg[k].at) seg[w].len += seg[k].len;
            else seg[++w] = seg[k];
        }
        n_seg = w + 1;
    }

    st = WP_NOMEM;
    if (n_seg > 0 && n_seg < 0xFFFFu &&
        wp_strpool_append(&doc->strings, o, o_len, &span) == WP_OK &&
        wp_paragraph_run_reserve(para, n_seg) == WP_OK) {
        para->run_count = 0;
        for (k = 0; k < n_seg; k++) {
            wp_span s;
            s.offset = span.offset + seg[k].at;
            s.length = seg[k].len;
            wp_paragraph_run_add(para, s, seg[k].style, &idx);
        }
        para->layout_dirty = WP_TRUE;
        st = WP_OK;
    }
    mem_free(o);
    mem_free(seg);
    tr_free(p);
    return st;
}

/* ---- headers and footers ---------------------------------------------- */

static wp_bool span_has_words(const u8 *t, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++) if (is_word_byte(t[i])) return WP_TRUE;
    return WP_FALSE;
}

/* The same of a header's or footer's text, where a date's '#D' is none. */
static wp_bool margin_has_words(const u8 *t, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++) {
        if (wp_margin_date_at(t, len, i)) i++;
        else if (is_word_byte(t[i])) return WP_TRUE;
    }
    return WP_FALSE;
}

#define TR_MARKS 32u   /* the marks of a part kept apart; past them '#' alone */

/* A mark back in its place: the page number, or the date, kept apart
   from a letter after it, which would make it a word (marginline.h). */
static void tr_put_mark(u8 *o, u32 *w, wp_bool date, u8 next)
{
    o[(*w)++] = '#';
    if (!date) return;
    o[(*w)++] = 'D';
    if (is_word_byte(next)) o[(*w)++] = ' ';
}

/* A header's part (no '|') with its '#'s and '#D's as <xN/>, translated,
   the marks put back (any lost go at the end). Appended to `o` at *w. */
static wp_status tr_header_part(const u8 *t, u32 len, const char *lang, wp_translate_fn fn, void *user,
                                u8 *o, u32 *w, u32 o_cap, wp_bool *plain)
{
    u8 *enc, *reply = NULL;
    u32 el = 0, i, hashes = 0, rl = 0;
    u32 dates = 0, seen = 0;   /* bit n-1: mark n is a date; is back in */
    const u8 *r;
    u32 rn;
    wp_status st;

    if (!margin_has_words(t, len)) {
        if (*w + len > o_cap) return WP_NOMEM;
        memcpy(o + *w, t, len);
        *w += len;
        return WP_OK;
    }
    enc = (u8 *)mem_alloc(len * 7u + 1u);
    if (enc == NULL) return WP_NOMEM;
    for (i = 0; i < len; i++) {
        if (t[i] == '#' && hashes < TR_MARKS) {
            el += put_tag(enc + el, 'x', ++hashes);
            if (wp_margin_date_at(t, len, i)) { dates |= (u32)1 << (hashes - 1u); i++; }
        }
        else enc[el++] = t[i];
    }
    st = fn(user, lang, enc, el, &reply, &rl);
    mem_free(enc);
    if (st != WP_OK) return st;
    r = reply;
    rn = rl;
    trim(&r, &rn);
    if (rn == 0) { mem_free(reply); return WP_ERR; }
    for (i = 0; i < rn; ) {
        u8 kind;
        u32 num, tl = tag_at(r, rn, i, &kind, &num);
        if (tl > 0) {
            if (kind == 'x' && num >= 1 && num <= hashes && !(seen & ((u32)1 << (num - 1u)))) {
                if (*w + 3 > o_cap) break;
                tr_put_mark(o, w, (wp_bool)((dates >> (num - 1u)) & 1u), i + tl < rn ? r[i + tl] : (u8)' ');
                seen |= (u32)1 << (num - 1u);
            } else {
                *plain = WP_TRUE;
            }
            i += tl;
            continue;
        }
        if (r[i] == '|') { i++; continue; }   /* a stray bar would split the part */
        if (*w + 1 > o_cap) break;
        o[(*w)++] = r[i++];
    }
    for (i = 0; i < hashes && *w + 4 <= o_cap; i++) {
        if (seen & ((u32)1 << i)) continue;
        o[(*w)++] = ' ';
        tr_put_mark(o, w, (wp_bool)((dates >> i) & 1u), ' ');
        *plain = WP_TRUE;
    }
    mem_free(reply);
    return WP_OK;
}

static wp_status tr_header(wp_document *doc, wp_span *h, const char *lang, wp_translate_fn fn, void *user,
                           wp_bool *plain)
{
    u8 *src, *o;
    u32 len = h->length, start = 0, i, w = 0, cap;
    wp_status st = WP_OK;
    wp_span span;
    const u8 *t = wp_strpool_get(&doc->strings, *h);

    *plain = WP_FALSE;
    if (t == NULL || len == 0) return WP_OK;
    src = (u8 *)mem_alloc(len);
    cap = len * 6u + 128u;
    o = (u8 *)mem_alloc(cap);
    if (src == NULL || o == NULL) {
        if (src != NULL) mem_free(src);
        if (o != NULL) mem_free(o);
        return WP_NOMEM;
    }
    memcpy(src, t, len);
    for (i = 0; i <= len && st == WP_OK; i++) {
        if (i < len && src[i] != '|') continue;
        st = tr_header_part(src + start, i - start, lang, fn, user, o, &w, cap, plain);
        if (st == WP_OK && i < len) {
            if (w + 1 > cap) st = WP_NOMEM;
            else o[w++] = '|';
        }
        start = i + 1;
    }
    if (st == WP_OK) {
        st = wp_strpool_append(&doc->strings, o, w, &span);
        if (st == WP_OK) *h = span;
    }
    mem_free(src);
    mem_free(o);
    return st;
}

/* ---- the whole document ------------------------------------------------ */

static wp_bool para_has_words(wp_document *doc, wp_paragraph *para)
{
    u16 r;

    if (para->kind != WP_PARA_TEXT) return WP_FALSE;
    for (r = 0; r < para->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(para, r);
        const u8 *t = wp_strpool_get(&doc->strings, run->text);
        if (t != NULL && note_of(doc, run->style) == 0 &&
            span_has_words(t, run->text.length))
            return WP_TRUE;
    }
    return WP_FALSE;
}

static wp_bool header_has_words(wp_document *doc, wp_span h)
{
    const u8 *t = wp_strpool_get(&doc->strings, h);
    return (wp_bool)(t != NULL && h.length > 0 && margin_has_words(t, h.length));
}

/* ---- the job: chunk by chunk (T32.3) -------------------------------------- */

typedef struct {
    u32     si, item;       /* item 0 header, 1 footer, 2 + paragraph index */
    wp_run *runs;           /* a paragraph's runs before */
    u16     run_count;
    wp_span span;           /* a header's or footer's text before */
    u8      mark;           /* its mark before */
} tr_snap;

static void snap_clear(wp_translate_job *job)
{
    tr_snap *sn = (tr_snap *)job->snap;
    u32 i;

    for (i = 0; i < job->snap_count; i++)
        if (sn[i].runs != NULL) mem_free(sn[i].runs);
    job->snap_count = 0;
}

static wp_status snap_add(wp_translate_job *job, wp_document *doc, u32 si, u32 item, u8 mark)
{
    tr_snap *sn;
    wp_section *sec = wp_document_section_get(doc, si);

    if (job->snap_count == job->snap_cap) {
        u32 cap = job->snap_cap == 0 ? 32u : job->snap_cap * 2u;
        void *grown = job->snap == NULL ? mem_alloc(cap * (u32)sizeof(tr_snap))
                    : mem_realloc(job->snap, job->snap_cap * (u32)sizeof(tr_snap), cap * (u32)sizeof(tr_snap));
        if (grown == NULL) return WP_NOMEM;
        job->snap = grown;
        job->snap_cap = cap;
    }
    sn = (tr_snap *)job->snap + job->snap_count;
    memset(sn, 0, sizeof(*sn));
    sn->si = si;
    sn->item = item;
    sn->mark = mark;
    if (item < 2u) {
        sn->span = item == 0 ? sec->header : sec->footer;
    } else {
        wp_paragraph *para = wp_section_paragraph_get(sec, item - 2u);
        if (para->run_count > 0) {
            sn->runs = (wp_run *)mem_alloc((u32)para->run_count * (u32)sizeof(wp_run));
            if (sn->runs == NULL) return WP_NOMEM;
            memcpy(sn->runs, para->runs, (u32)para->run_count * (u32)sizeof(wp_run));
        }
        sn->run_count = para->run_count;
    }
    job->snap_count++;
    return WP_OK;
}

/* A header's or footer's mark: bits 0/1 done, 2/3 refused. Sections
   added since the job started count as done: they were never counted. */
static u8 head_mark(const wp_translate_job *job, u32 si, u32 item)
{
    u8 b;
    if (si >= job->header_count) return (u8)WP_TR_DONE;
    b = job->headers[si];
    if (b & (item == 0 ? 1u : 2u)) return (u8)WP_TR_DONE;
    if (b & (item == 0 ? 4u : 8u)) return (u8)WP_TR_SKIP;
    return 0;
}

static void set_head_mark(wp_translate_job *job, u32 si, u32 item, u8 mark)
{
    u8 keep;
    if (si >= job->header_count) return;
    keep = (u8)(job->headers[si] & (item == 0 ? 0x0Au : 0x05u));
    if (mark == WP_TR_DONE) keep |= (u8)(item == 0 ? 1u : 2u);
    if (mark == WP_TR_SKIP) keep |= (u8)(item == 0 ? 4u : 8u);
    job->headers[si] = keep;
}

static u8 piece_mark(const wp_translate_job *job, wp_section *sec, u32 si, u32 item)
{
    if (item < 2u) return head_mark(job, si, item);
    return wp_section_paragraph_get(sec, item - 2u)->translated;
}

static void set_piece_mark(wp_translate_job *job, wp_section *sec, u32 si, u32 item, u8 mark)
{
    if (item < 2u) set_head_mark(job, si, item, mark);
    else wp_section_paragraph_get(sec, item - 2u)->translated = mark;
}

static wp_bool piece_has_words(wp_document *doc, wp_section *sec, u32 item)
{
    if (item == 0) return header_has_words(doc, sec->header);
    if (item == 1) return header_has_words(doc, sec->footer);
    return para_has_words(doc, wp_section_paragraph_get(sec, item - 2u));
}

static u32 piece_bytes(wp_section *sec, u32 item)
{
    wp_paragraph *para;
    u32 n = 0;
    u16 r;

    if (item < 2u) return item == 0 ? sec->header.length : sec->footer.length;
    para = wp_section_paragraph_get(sec, item - 2u);
    for (r = 0; r < para->run_count; r++) n += para->runs[r].text.length;
    return n;
}

u32 wp_translate_job_left(const wp_translate_job *job, wp_document *doc)
{
    u32 si, item, n = 0;

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);
        for (item = 0; item < sec->para_count + 2u; item++)
            if (piece_mark(job, sec, si, item) == 0 && piece_has_words(doc, sec, item)) n++;
    }
    return n;
}

void wp_translate_job_free(wp_translate_job *job)
{
    snap_clear(job);
    if (job->snap != NULL) mem_free(job->snap);
    if (job->headers != NULL) mem_free(job->headers);
    memset(job, 0, sizeof(*job));
}

wp_status wp_translate_job_start(wp_translate_job *job, wp_document *doc, const char *lang)
{
    u32 si, pi;

    memset(job, 0, sizeof(*job));
    strncpy(job->lang, lang, sizeof(job->lang) - 1u);
    if (doc->section_count > 0) {
        job->headers = (u8 *)mem_alloc(doc->section_count);
        if (job->headers == NULL) return WP_NOMEM;
        memset(job->headers, 0, doc->section_count);
        job->header_count = doc->section_count;
    }
    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);
        for (pi = 0; pi < sec->para_count; pi++) wp_section_paragraph_get(sec, pi)->translated = 0;
    }
    job->total = wp_translate_job_left(job, doc);
    job->report.pieces = job->total;
    job->finished = (wp_bool)(job->total == 0);
    return WP_OK;
}

wp_status wp_translate_job_next(wp_translate_job *job, wp_document *doc, wp_translate_fn fn,
                                wp_translate_progress_fn progress, void *user)
{
    u32 si, item, n = 0, bytes = 0, run, carried, piece_bytes_before;
    u32 *lost_si = job->run_si, *lost_item = job->run_item;
    wp_bool changed = WP_FALSE;

    snap_clear(job);
    memset(&job->last, 0, sizeof(job->last));
    job->link_lost = WP_FALSE;
    job->report.cancelled = WP_FALSE;
    if (job->finished) return WP_OK;
    /* A link that goes on a chapter's last paragraph is still the link:
       the refusals in a row carry on from the chunk before. */
    run = carried = job->run;
    if (job->compact && job->dead >= WP_TRANSLATE_COMPACT_AT) {
        u32 freed = 0;
        if (wp_document_compact_strings(doc, &freed) == WP_OK) {
            job->freed += freed;
            job->dead = 0;
        }
    }

    for (si = 0; si < doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(doc, si);

        for (item = 0; item < sec->para_count + 2u; item++) {
            wp_bool plain = WP_FALSE;
            wp_status one;

            if (piece_mark(job, sec, si, item) != 0 || !piece_has_words(doc, sec, item)) continue;
            if (n > 0 && !job->whole &&
                ((item >= 2u && wp_toc_heading_level(doc, wp_section_paragraph_get(sec, item - 2u)) == 1u) ||
                 bytes >= WP_TRANSLATE_CHUNK_TEXT))
                goto chunk_done;
            if (progress != NULL && !progress(user, job->done, job->total)) {
                job->report.cancelled = WP_TRUE;
                if (changed) wp_document_mark_modified(doc);
                return WP_ERR;
            }
            if (n == 0) { job->chunk_si = si; job->chunk_pi = item < 2u ? 0 : item - 2u; }
            if (!job->whole && snap_add(job, doc, si, item, 0) != WP_OK) {
                if (changed) wp_document_mark_modified(doc);
                return WP_NOMEM;
            }
            piece_bytes_before = piece_bytes(sec, item);
            bytes += piece_bytes_before;
            if (item < 2u) one = tr_header(doc, item == 0 ? &sec->header : &sec->footer, job->lang, fn, user, &plain);
            else one = wp_translate_paragraph(doc, wp_section_paragraph_get(sec, item - 2u), job->lang, fn, user, &plain);
            /* Translating a header may have moved the section table. */
            sec = wp_document_section_get(doc, si);
            n++;
            job->done++;
            if (one == WP_NOMEM) {
                if (changed) wp_document_mark_modified(doc);
                return WP_NOMEM;
            }
            if (one != WP_OK) {
                set_piece_mark(job, sec, si, item, (u8)WP_TR_SKIP);
                job->report.failed++;
                job->last.failed++;
                lost_si[run] = si;
                lost_item[run] = item;
                job->run = ++run;
                if (run >= TR_GIVE_UP) {
                    /* The link, not the text: these stay to do. */
                    u32 k;
                    for (k = 0; k < run; k++)
                        set_piece_mark(job, wp_document_section_get(doc, lost_si[k]), lost_si[k], lost_item[k], 0);
                    job->done -= run;
                    job->report.failed -= run;
                    job->last.failed -= run - carried;
                    job->run = 0;
                    job->link_lost = WP_TRUE;
                    if (changed) wp_document_mark_modified(doc);
                    return WP_ERR;
                }
                continue;
            }
            run = carried = job->run = 0;
            job->dead += piece_bytes_before;
            set_piece_mark(job, sec, si, item, (u8)WP_TR_DONE);
            job->report.translated++;
            job->last.translated++;
            if (plain) { job->report.plain++; job->last.plain++; }
            changed = WP_TRUE;
        }
    }
    job->finished = WP_TRUE;
chunk_done:
    job->chunks++;
    job->last.pieces = n;
    if (changed) wp_document_mark_modified(doc);
    if (job->finished && progress != NULL) progress(user, job->done, job->total);
    return WP_OK;
}

wp_status wp_translate_job_redo(wp_translate_job *job, wp_document *doc)
{
    tr_snap *sn = (tr_snap *)job->snap;
    u32 i;

    if (job->snap_count == 0) return WP_RANGE;
    for (i = job->snap_count; i-- > 0;) {
        wp_section *sec = wp_document_section_get(doc, sn[i].si);
        if (sec == NULL) return WP_RANGE;
        if (sn[i].item < 2u) {
            if (sn[i].item == 0) sec->header = sn[i].span;
            else sec->footer = sn[i].span;
        } else {
            wp_paragraph *para;
            if (sn[i].item - 2u >= sec->para_count) return WP_RANGE;
            para = wp_section_paragraph_get(sec, sn[i].item - 2u);
            if (wp_paragraph_run_reserve(para, sn[i].run_count) != WP_OK) return WP_NOMEM;
            if (sn[i].run_count > 0) memcpy(para->runs, sn[i].runs, (u32)sn[i].run_count * (u32)sizeof(wp_run));
            para->run_count = sn[i].run_count;
            para->layout_dirty = WP_TRUE;
        }
        set_piece_mark(job, sec, sn[i].si, sn[i].item, sn[i].mark);
    }
    job->done -= job->snap_count;
    job->run = 0;
    /* The chapter's old words are live again; its translation is now the
       dead text, about as much. */
    job->report.translated -= job->last.translated;
    job->report.failed -= job->last.failed;
    job->report.plain -= job->last.plain;
    memset(&job->last, 0, sizeof(job->last));
    if (job->chunks > 0) job->chunks--;
    job->finished = WP_FALSE;
    snap_clear(job);
    return WP_OK;
}

wp_status wp_translate_document(wp_document *doc, const char *lang, wp_translate_fn fn,
                                wp_translate_progress_fn progress, void *user,
                                wp_translate_report *report)
{
    wp_translate_job job;
    wp_status st = wp_translate_job_start(&job, doc, lang);

    memset(report, 0, sizeof(*report));
    if (st == WP_OK) {
        job.whole = WP_TRUE;
        st = wp_translate_job_next(&job, doc, fn, progress, user);
        *report = job.report;
        if (job.link_lost) report->failed += wp_translate_job_left(&job, doc) < TR_GIVE_UP
                                             ? wp_translate_job_left(&job, doc) : TR_GIVE_UP;
    }
    wp_translate_job_free(&job);
    return st;
}

/* ---- the gateway ---------------------------------------------------------- */

/* Long enough for a slow model on the Pi's CPU to do a 1500-byte piece. */
#define TR_TIMEOUT_MS 300000uL

wp_status wp_translate_offload(void *user, const char *lang, const u8 *text, u32 len,
                               u8 **out, u32 *out_len)
{
    offload_capabilities caps;
    offload_request req;
    offload_response resp;
    u32 ll = (u32)strlen(lang);
    u8 *payload;
    wp_status st;

    (void)user;
    if (!offload_available() || offload_query(&caps) != WP_OK ||
        (caps.ops_supported & (1uL << OFFLOAD_TRANSLATE)) == 0)
        return WP_ERR;
    payload = (u8 *)mem_alloc(ll + 1u + len);
    if (payload == NULL) return WP_NOMEM;
    memcpy(payload, lang, ll);
    payload[ll] = 0;
    memcpy(payload + ll + 1u, text, len);
    req.op = OFFLOAD_TRANSLATE;
    req.payload = payload;
    req.payload_len = ll + 1u + len;
    req.timeout_ms = TR_TIMEOUT_MS;
    memset(&resp, 0, sizeof(resp));
    st = offload_submit(&req, &resp);
    mem_free(payload);
    if (st != WP_OK || resp.status != OFFLOAD_OK || resp.result == NULL || resp.result_len == 0) {
        offload_response_free(&resp);
        return WP_ERR;
    }
    *out = resp.result;
    *out_len = resp.result_len;
    resp.result = NULL;
    resp.result_len = 0;
    offload_response_free(&resp);
    return WP_OK;
}
