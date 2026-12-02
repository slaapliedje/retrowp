/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "romaji.h"

/* The letters in a fixed array, not a pointer each: one object, which
   DOS's large model puts in a far segment, where 215 little strings
   would have crowded its 64 KB of near data. */
typedef struct { char r[5]; u16 k1, k2; } romaji_entry;
#include "romaji_table.h"
#define K_ROMAJI_N ((u32)(sizeof(k_romaji) / sizeof(k_romaji[0])))

#define HIRA_N    0x3093u      /* ん */
#define HIRA_XTU  0x3063u      /* っ */

void wp_romaji_init(wp_romaji *r)
{
    r->n = 0;
}

/* The first entry not before buf (n letters), by the table's order. */
static u32 lower_bound(const char *buf, u32 n)
{
    u32 lo = 0, hi = K_ROMAJI_N;

    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (strncmp(k_romaji[mid].r, buf, n) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* Whether some entry starts with buf; *exact its index when one is buf. */
static wp_bool lookup(const char *buf, u32 n, i32 *exact)
{
    u32 i = lower_bound(buf, n);

    *exact = -1;
    if (i >= K_ROMAJI_N || strncmp(k_romaji[i].r, buf, n) != 0) return WP_FALSE;
    if (k_romaji[i].r[n] == '\0') *exact = (i32)i;
    return WP_TRUE;
}

static u32 kana(u32 cp, wp_bool katakana)
{
    if (katakana && cp >= 0x3041u && cp <= 0x3096u) return cp + 0x60u;
    return cp;
}

static wp_bool consonant(u32 c)
{
    return (wp_bool)(c >= 'a' && c <= 'z' && c != 'a' && c != 'i' && c != 'u' && c != 'e' && c != 'o');
}

u32 wp_romaji_flush(wp_romaji *r, wp_bool katakana, u32 out[WP_ROMAJI_OUT])
{
    u32 n = 0, i;

    if (r->n == 1 && r->pend[0] == 'n') out[n++] = kana(HIRA_N, katakana);
    else for (i = 0; i < r->n; i++) out[n++] = r->pend[i];
    r->n = 0;
    return n;
}

wp_bool wp_romaji_backspace(wp_romaji *r)
{
    if (r->n == 0) return WP_FALSE;
    r->n--;
    return WP_TRUE;
}

/* Japanese's punctuation on the ASCII keys; 0 for a key of its own. */
static u32 punct(u32 cp)
{
    switch (cp) {
    case '-': return 0x30FCu;      /* ー */
    case ',': return 0x3001u;      /* 、 */
    case '.': return 0x3002u;      /* 。 */
    case '[': return 0x300Cu;      /* 「 */
    case ']': return 0x300Du;      /* 」 */
    case '/': return 0x30FBu;      /* ・ */
    case '~': return 0x301Cu;      /* 〜 */
    case '!': return 0xFF01u;      /* ！ */
    case '?': return 0xFF1Fu;      /* ？ */
    case ' ': return 0x3000u;      /* the ideographic space */
    default:  return 0;
    }
}

u32 wp_romaji_feed(wp_romaji *r, u32 cp, wp_bool katakana, u32 out[WP_ROMAJI_OUT])
{
    u32 n = 0, c = cp;
    char buf[WP_ROMAJI_PENDING + 1];
    i32 exact;

    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (c == '\'' && r->n == 1 && r->pend[0] == 'n') {
        r->n = 0;
        out[0] = kana(HIRA_N, katakana);
        return 1;
    }
    if (!(c >= 'a' && c <= 'z')) {
        u32 p = punct(c);
        n = wp_romaji_flush(r, katakana, out);
        out[n++] = p != 0 ? p : cp;
        return n;
    }
    for (;;) {
        memcpy(buf, r->pend, r->n);
        buf[r->n] = (char)c;
        if (lookup(buf, r->n + 1u, &exact)) {
            if (exact >= 0) {
                /* A kana, unless a longer romaji begins with it (none
                   in the table does but n, which is no entry alone). */
                out[n++] = kana(k_romaji[exact].k1, katakana);
                if (k_romaji[exact].k2 != 0) out[n++] = kana(k_romaji[exact].k2, katakana);
                r->n = 0;
                return n;
            }
            if (r->n + 1u <= WP_ROMAJI_PENDING) {
                r->pend[r->n++] = (u8)c;
                return n;
            }
        }
        if (r->n == 0) {
            out[n++] = cp;                     /* starts nothing: as it is */
            return n;
        }
        if (r->n == 1 && r->pend[0] == 'n') {
            out[n++] = kana(HIRA_N, katakana);  /* n before a consonant */
            r->n = 0;
            continue;
        }
        if (r->n == 1 && consonant(c) && (r->pend[0] == c || (r->pend[0] == 't' && c == 'c'))) {
            out[n++] = kana(HIRA_XTU, katakana);   /* kk, tch: the small tsu */
            r->pend[0] = (u8)c;
            return n;
        }
        n += wp_romaji_flush(r, katakana, out + n); /* what can make nothing */
    }
}
