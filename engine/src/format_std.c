/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "format_std.h"
#include "codepage.h"
#include "utf8.h"
#include "platform.h"

/* The file: a fixed head, the fields, then the cells, a record after a
   record. */
#define STD_FIELD_COUNT  0x13Fu   /* a byte */
#define STD_RECORD_COUNT 0x142u   /* 32 bits */
#define STD_FIELDS       0x19Eu
#define STD_FIELD_FIXED  16u      /* then its name and its formula */

/* A field's flags (32 bits at 2 of its 16 bytes; the byte before them is
   its decimal places). */
#define F_NUMBER   0x00000002uL
#define F_DATE     0x00000004uL
#define F_TIME     0x00000008uL
#define F_COMPUTED 0x00000010uL
#define F_COMMAS   0x00000800uL
#define F_GENERAL  0x00001000uL
#define F_CURRENCY 0x00004000uL
#define F_PERCENT  0x00008000uL
#define F_SCIENCE  0x00010000uL
#define F_SHOWDAY  0x00020000uL
#define F_MEDIUM   0x00080000uL
#define F_LONG     0x00100000uL

/* A cell: its size in bytes with this one, then 1 for a value or 4 for
   none. A number is eight bytes; a date (days, 1 January 1900 the first),
   a time (minutes) or a text's length four, the text after it. */
#define CELL_VALUE 1u

#define VALUE_MAX 96u   /* the longest number or date written, and more */

static u32 rd32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

/* ---- numbers, without floating point ---------------------------------- */

#define FIX_BYTES 12              /* 96 bits either side of the point */
#define DIGITS    64

typedef struct {
    u8  bits[2 * FIX_BYTES];      /* big-endian, the point in the middle */
    wp_bool negative, too_big;
} std_num;

/* Eight bytes as a number: the version-10 files' sign, 8-bit exponent and
   55 bits (0.1m times two to the exponent less 128), or IEEE's. */
static void num_read(const u8 *p, wp_bool ieee, std_num *n)
{
    i32 e, k;
    u32 bits, first;

    memset(n, 0, sizeof(*n));
    n->negative = (wp_bool)((p[0] & 0x80u) != 0);
    if (ieee) {
        e = (i32)(((p[0] & 0x7Fu) << 4) | (p[1] >> 4)) - 1023;
        if (e == -1023) return;
        bits = 52u;
    } else {
        e = (i32)(((p[0] & 0x7Fu) << 1) | (p[1] >> 7)) - 129;
        if (e == -129) return;
        bits = 55u;
    }
    if (e >= 8 * FIX_BYTES) { n->too_big = WP_TRUE; return; }
    first = 64u - bits;           /* the first of them, from the top */
    for (k = 0; k <= (i32)bits; k++) {
        u32 at = first + (u32)k - 1u;   /* k = 0 is the one not stored */
        i32 pos = 8 * FIX_BYTES - 1 - (e - k);
        if (k > 0 && ((p[at >> 3] >> (7u - (at & 7u))) & 1u) == 0) continue;
        if (pos >= 0 && pos < 16 * FIX_BYTES) n->bits[pos >> 3] |= (u8)(0x80u >> (pos & 7));
    }
}

/* Its digits: the whole part's into d (at least one), then `places` of
   the fraction's, rounded; *whole how many are before the point. */
static u32 num_digits(std_num *n, u32 places, char *d, u32 *whole)
{
    char rev[32];
    u32 k = 0, c = 0, i;
    i32 b;

    do {
        u32 rem = 0;
        wp_bool any = WP_FALSE;
        for (b = 0; b < FIX_BYTES; b++) {
            rem = (rem << 8) | n->bits[b];
            n->bits[b] = (u8)(rem / 10u);
            rem %= 10u;
            if (n->bits[b] != 0) any = WP_TRUE;
        }
        rev[k++] = (char)('0' + rem);
        if (!any) break;
    } while (k < sizeof(rev));
    d[c++] = '0';                 /* room for a carry */
    while (k > 0) d[c++] = rev[--k];
    *whole = c;
    for (i = 0; i <= places; i++) {   /* one more, to round by */
        u32 carry = 0;
        for (b = 2 * FIX_BYTES - 1; b >= FIX_BYTES; b--) {
            carry += (u32)n->bits[b] * 10u;
            n->bits[b] = (u8)(carry & 0xFFu);
            carry >>= 8;
        }
        d[c++] = (char)('0' + carry);
    }
    c--;
    if (d[c] >= '5') {
        for (i = c; i > 0; i--) {
            if (d[i - 1] != '9') { d[i - 1]++; break; }
            d[i - 1] = '0';
        }
    }
    if (d[0] == '0') {            /* the carry did not come */
        memmove(d, d + 1, c - 1u);
        c--;
        (*whole)--;
    }
    return c;
}

/* 2.50e+01, the way C's %e writes it. */
static u32 science_text(std_num *n, u32 places, char *out)
{
    char d[DIGITS];
    u32 whole, c = num_digits(n, 24, d, &whole), first = 0, i, k = 0;
    i32 e;

    while (first < c && d[first] == '0') first++;
    if (first == c) { first = 0; whole = 1; }
    e = (i32)whole - 1 - (i32)first;
    if (first + 1u + places < c && d[first + 1u + places] >= '5') {
        for (i = first + 1u + places; i > first; i--) {
            if (d[i - 1] != '9') { d[i - 1]++; break; }
            d[i - 1] = '0';
        }
        if (i == first) { d[first] = '1'; e++; }   /* 9.99 to 1.00: every digit after is 0 now */
    }
    if (n->negative) out[k++] = '-';
    out[k++] = d[first];
    if (places > 0) out[k++] = '.';
    for (i = 1; i <= places; i++) out[k++] = (char)(first + i < c ? d[first + i] : '0');
    out[k++] = 'e';
    out[k++] = (char)(e < 0 ? '-' : '+');
    if (e < 0) e = -e;
    out[k++] = (char)('0' + (e / 10) % 10);
    out[k++] = (char)('0' + e % 10);
    return k;
}

static u32 number_text(const u8 *p, wp_bool ieee, u32 flags, u32 places, char *out)
{
    char d[DIGITS];
    std_num n;
    u32 whole, c, i, k = 0, lead = 0;
    wp_bool zero = WP_TRUE, brackets;

    num_read(p, ieee, &n);
    if (n.too_big) { memcpy(out, "###", 3); return 3; }
    if (places > 15) places = 15;
    if (flags & F_SCIENCE) return science_text(&n, places, out);
    if (flags & F_GENERAL) places = 9;
    if (flags & F_PERCENT) {      /* a hundredfold: the point two along */
        c = num_digits(&n, places + 2u, d, &whole);
        whole += 2u;
        while (lead + 1u < whole && d[lead] == '0') lead++;
    } else {
        c = num_digits(&n, places, d, &whole);
    }
    if (flags & F_GENERAL) while (c > whole && d[c - 1u] == '0') c--;
    for (i = 0; i < c; i++) if (d[i] != '0') zero = WP_FALSE;
    if (zero) n.negative = WP_FALSE;
    brackets = (wp_bool)(n.negative && (flags & F_CURRENCY));
    if (brackets) out[k++] = '(';
    else if (n.negative) out[k++] = '-';
    if (flags & F_CURRENCY) out[k++] = '$';
    for (i = lead; i < c; i++) {
        if (i == whole) out[k++] = '.';
        out[k++] = d[i];
        if ((flags & F_COMMAS) && i + 1u < whole && (whole - i - 1u) % 3u == 0) out[k++] = ',';
    }
    if (flags & F_PERCENT) out[k++] = '%';
    if (brackets) out[k++] = ')';
    return k;
}

/* ---- dates and times --------------------------------------------------- */

static u32 put_num(char *out, u32 v, u32 width)
{
    char rev[10];
    u32 n = 0, k = 0;
    do { rev[n++] = (char)('0' + v % 10u); v /= 10u; } while (v > 0);
    while (n < width) rev[n++] = '0';
    while (n > 0) out[k++] = rev[--n];
    return k;
}

static u32 put_text(char *out, const char *s, u32 most)
{
    u32 n = 0;
    while (s[n] != '\0' && n < most) { out[n] = s[n]; n++; }
    return n;
}

static wp_bool leap(u32 y) { return (wp_bool)((y % 4u == 0 && y % 100u != 0) || y % 400u == 0); }

static u32 date_text(u32 day, u32 flags, char *out)
{
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const u8 lengths[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    u32 y = 1900, m, k = 0, wday = day % 7u;   /* the first day was a Monday */

    if (day == 0 || day > 2958465uL) return 0;   /* past 9999 */
    while (day > (leap(y) ? 366u : 365u)) { day -= leap(y) ? 366u : 365u; y++; }
    for (m = 0; day > (u32)lengths[m] + (m == 1 && leap(y) ? 1u : 0u); m++) day -= (u32)lengths[m] + (m == 1 && leap(y) ? 1u : 0u);
    if (!(flags & (F_MEDIUM | F_LONG))) {
        k += put_num(out, m + 1u, 1);
        out[k++] = '/';
        k += put_num(out + k, day, 1);
        out[k++] = '/';
        return k + put_num(out + k, y, 1);
    }
    if (flags & F_SHOWDAY) {
        k += put_text(out, days[wday], (flags & F_LONG) ? 9u : 3u);
        out[k++] = ',';
        out[k++] = ' ';
    }
    k += put_text(out + k, months[m], (flags & F_LONG) ? 9u : 3u);
    out[k++] = ' ';
    k += put_num(out + k, day, 1);
    out[k++] = ',';
    out[k++] = ' ';
    return k + put_num(out + k, y, 1);
}

static u32 time_text(u32 minutes, char *out)
{
    u32 h, k;
    if (minutes >= 1440u) return 0;
    h = minutes / 60u;
    k = put_num(out, h % 12u == 0 ? 12u : h % 12u, 1);
    out[k++] = ':';
    k += put_num(out + k, minutes % 60u, 2);
    memcpy(out + k, h < 12u ? " AM" : " PM", 3);
    return k + 3u;
}

/* ---- the walk ----------------------------------------------------------- */

/* The byte after a cell at p, or 0 where it does not fit. */
static u32 cell_end(const u8 *b, u32 len, u32 p, u32 flags)
{
    u32 q, n;
    if (len - p < 2u || b[p] < 2u || b[p] > len - p) return 0;
    if (b[p + 1u] != CELL_VALUE && b[p + 1u] != 4u) return 0;
    q = p + b[p];
    if (b[p + 1u] != CELL_VALUE) return q;
    if (flags & (F_NUMBER | F_COMPUTED)) return b[p] >= 10u ? q : 0;
    if (b[p] < 6u) return 0;
    if (flags & (F_DATE | F_TIME)) return q;
    n = rd32(b + p + 2u);
    return n <= len - q ? q + n : 0;
}

/* The Atari's characters into out (counted alone when it is NULL). */
static u32 atari_text(const u8 *s, u32 n, u8 *out)
{
    u8 enc[4];
    u32 i, k, e, at = 0;
    for (i = 0; i < n; i++) {
        u32 cp = wp_codepage_decode(WP_CODEPAGE_ATARI_ST, s[i]);
        if (cp < 0x20u || cp == 0xFFFDuL) cp = ' ';
        e = utf8_encode(cp, enc);
        if (out != NULL) for (k = 0; k < e; k++) out[at + k] = enc[k];
        at += e;
    }
    return at;
}

/* The whole file once: WP_FALSE where it does not add up. With d->bytes
   set the cells go into it; without, only *room, the bytes they need. */
static wp_bool walk(const u8 *b, u32 len, wp_merge_data *d, u32 *room)
{
    u32 fields, records, p, f, r, out = 0, row = 1;
    wp_bool ieee = (wp_bool)(len > 1u && b[1] == '1');

    if (len < STD_FIELDS + STD_FIELD_FIXED || b[0] != '1' || (b[1] != '0' && b[1] != '1')) return WP_FALSE;
    fields = b[STD_FIELD_COUNT];
    records = rd32(b + STD_RECORD_COUNT);
    if (fields == 0 || records == 0 || records > len / (2u * fields)) return WP_FALSE;

    p = STD_FIELDS;
    for (f = 0; f < fields; f++) {
        u32 name, formula;
        if (len - p < STD_FIELD_FIXED) return WP_FALSE;
        name = b[p + 14u];
        formula = b[p + 15u];
        if (name == 0 || name + formula > len - p - STD_FIELD_FIXED ||
            (rd32(b + p + 2u) & 0x1FuL) == 0) return WP_FALSE;
        if (d->bytes != NULL) d->cell_at[f] = out;
        r = atari_text(b + p + STD_FIELD_FIXED, name, d->bytes != NULL ? d->bytes + out : NULL);
        if (d->bytes != NULL) d->cell_len[f] = r;
        out += r;
        p += STD_FIELD_FIXED + name + formula;
    }
    for (r = 0; r < records; r++) {
        u32 fp = STD_FIELDS, start = out;
        wp_bool any = WP_FALSE;
        for (f = 0; f < fields; f++) {
            u32 flags = rd32(b + fp + 2u), places = b[fp + 1u], q, n = 0;
            char text[VALUE_MAX];
            q = cell_end(b, len, p, flags);
            if (q == 0) return WP_FALSE;
            if (b[p + 1u] == CELL_VALUE) {
                any = WP_TRUE;
                if (flags & (F_NUMBER | F_COMPUTED)) n = number_text(b + p + 2u, ieee, flags, places, text);
                else if (flags & F_DATE) n = date_text(rd32(b + p + 2u), flags, text);
                else if (flags & F_TIME) n = time_text(rd32(b + p + 2u), text);
                else n = atari_text(b + p + b[p], q - p - b[p], d->bytes != NULL ? d->bytes + out : NULL);
                if (d->bytes != NULL && (flags & (F_NUMBER | F_COMPUTED | F_DATE | F_TIME))) memcpy(d->bytes + out, text, n);
            }
            if (d->bytes != NULL) {
                d->cell_at[row * fields + f] = out;
                d->cell_len[row * fields + f] = n;
            }
            out += n;
            p = q;
            fp += STD_FIELD_FIXED + b[fp + 14u] + b[fp + 15u];
        }
        if (any) row++;
        else out = start;
    }
    d->fields = fields;
    d->records = row - 1u;
    *room = out;
    return WP_TRUE;
}

wp_bool format_std_looks_like(const u8 *bytes, u32 len)
{
    wp_merge_data d;
    u32 room;

    if (bytes == NULL) return WP_FALSE;
    memset(&d, 0, sizeof(d));
    return walk(bytes, len, &d, &room);
}

wp_status format_std_read(const u8 *bytes, u32 len, wp_merge_data *out)
{
    u32 room = 0, cells;

    memset(out, 0, sizeof(*out));
    if (bytes == NULL || !walk(bytes, len, out, &room)) {
        memset(out, 0, sizeof(*out));
        return WP_BADFMT;
    }
    /* A row more than the records: an empty one's cells are written and
       then the next's over them. */
    cells = (out->records + 2u) * out->fields;
    out->bytes = (u8 *)mem_alloc(room + VALUE_MAX);
    out->cell_at = (u32 *)mem_alloc(cells * (u32)sizeof(u32));
    out->cell_len = (u32 *)mem_alloc(cells * (u32)sizeof(u32));
    if (out->bytes == NULL || out->cell_at == NULL || out->cell_len == NULL) {
        wp_merge_data_free(out);
        return WP_NOMEM;
    }
    (void)walk(bytes, len, out, &room);
    return WP_OK;
}
