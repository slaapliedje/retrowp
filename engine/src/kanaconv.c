/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "kanaconv.h"
#include "kanadict.h"
#include "offload.h"
#include "utf8.h"

void wp_ime_reset(wp_ime *ime)
{
    ime->rlen = 0;
    ime->converting = 0;
    ime->okuri = 0;
    ime->shown = 0;
    ime->index = 0;
    ime->count = 0;
    ime->cands[0] = '\0';
}

wp_bool wp_ime_add(wp_ime *ime, u32 cp)
{
    if (!((cp >= 0x3041 && cp <= 0x3096) || cp == 0x30FC)) return WP_FALSE;
    if (ime->rlen >= WP_IME_READING) ime->rlen = 0;
    ime->reading[ime->rlen++] = cp;
    return WP_TRUE;
}

const char *wp_ime_okuri_letters(u32 cp)
{
    /* Each hiragana row, small forms with their row. */
    static const struct { u16 lo, hi; const char *l; } rows[] = {
        { 0x3041, 0x3042, "a" }, { 0x3043, 0x3044, "i" }, { 0x3045, 0x3046, "u" },
        { 0x3047, 0x3048, "e" }, { 0x3049, 0x304A, "o" },
        { 0x304B, 0x304B, "k" }, { 0x304C, 0x304C, "g" }, { 0x304D, 0x304D, "k" }, { 0x304E, 0x304E, "g" },
        { 0x304F, 0x304F, "k" }, { 0x3050, 0x3050, "g" }, { 0x3051, 0x3051, "k" }, { 0x3052, 0x3052, "g" },
        { 0x3053, 0x3053, "k" }, { 0x3054, 0x3054, "g" },
        { 0x3055, 0x3055, "s" }, { 0x3056, 0x3056, "z" }, { 0x3057, 0x3057, "s" }, { 0x3058, 0x3058, "zj" },
        { 0x3059, 0x3059, "s" }, { 0x305A, 0x305A, "z" }, { 0x305B, 0x305B, "s" }, { 0x305C, 0x305C, "z" },
        { 0x305D, 0x305D, "s" }, { 0x305E, 0x305E, "z" },
        { 0x305F, 0x305F, "t" }, { 0x3060, 0x3060, "d" }, { 0x3061, 0x3061, "tc" }, { 0x3062, 0x3062, "d" },
        { 0x3063, 0x3064, "t" }, { 0x3065, 0x3065, "d" }, { 0x3066, 0x3066, "t" }, { 0x3067, 0x3067, "d" },
        { 0x3068, 0x3068, "t" }, { 0x3069, 0x3069, "d" },
        { 0x306A, 0x306E, "n" },
        { 0x306F, 0x306F, "h" }, { 0x3070, 0x3070, "b" }, { 0x3071, 0x3071, "p" },
        { 0x3072, 0x3072, "h" }, { 0x3073, 0x3073, "b" }, { 0x3074, 0x3074, "p" },
        { 0x3075, 0x3075, "h" }, { 0x3076, 0x3076, "b" }, { 0x3077, 0x3077, "p" },
        { 0x3078, 0x3078, "h" }, { 0x3079, 0x3079, "b" }, { 0x307A, 0x307A, "p" },
        { 0x307B, 0x307B, "h" }, { 0x307C, 0x307C, "b" }, { 0x307D, 0x307D, "p" },
        { 0x307E, 0x3082, "m" }, { 0x3083, 0x3088, "y" }, { 0x3089, 0x308D, "r" },
        { 0x308E, 0x308F, "w" }, { 0x3092, 0x3092, "w" }, { 0x3093, 0x3093, "n" }
    };
    u32 i;

    for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        if (cp >= rows[i].lo && cp <= rows[i].hi) return rows[i].l;
    }
    return "";
}

/* The first n kana of the reading, as UTF-8, plus one ASCII letter
   (or none); answers the bytes. */
static u32 key_of(const wp_ime *ime, u32 n, char letter, u8 *out)
{
    u32 i, len = 0;

    for (i = 0; i < n; i++) len += utf8_encode(ime->reading[i], out + len);
    if (letter != 0) out[len++] = (u8)letter;
    return len;
}

static u16 count_cands(const char *s)
{
    u16 n = 0;

    for (; *s != '\0'; s++) if (*s == '/') n++;
    return (u16)(n > 0 ? n - 1 : 0);
}

/* The gateway's bigger dictionary, when a link is up and it has one:
   one request for the whole reading, the stems worked out there. Never
   connects: a keypress is no time to dial. */
static wp_bool lookup_on_gateway(wp_ime *ime, const u8 *key, u32 len)
{
    offload_capabilities caps;
    offload_request req;
    offload_response resp;
    wp_bool hit = WP_FALSE;

    if (!offload_available() || offload_query(&caps) != WP_OK ||
        (caps.ops_supported & (1uL << (u32)OFFLOAD_KANA)) == 0) return WP_FALSE;
    memset(&req, 0, sizeof(req));
    req.op = OFFLOAD_KANA;
    req.payload = key;
    req.payload_len = len;
    req.timeout_ms = 5000;
    if (offload_submit(&req, &resp) != WP_OK) return WP_FALSE;
    if (resp.status == OFFLOAD_OK && resp.result_len >= 3 && resp.result[0] <= 3 && resp.result[1] == '/') {
        u32 i, n = 0, last = 0;
        for (i = 1; i < resp.result_len && n + 1 < WP_IME_CANDS; i++) {
            ime->cands[n++] = (char)resp.result[i];
            if (resp.result[i] == '/') last = n;
        }
        ime->cands[last] = '\0';
        ime->okuri = resp.result[0];
        ime->count = count_cands(ime->cands);
        hit = (wp_bool)(ime->count > 0 && ime->okuri < ime->rlen);
    }
    offload_response_free(&resp);
    return hit;
}

wp_bool wp_ime_lookup(wp_ime *ime)
{
    u8 key[WP_IME_READING * 3 + 2];
    u32 len, i;

    ime->count = 0;
    ime->index = 0;
    ime->okuri = 0;
    if (ime->rlen == 0) return WP_FALSE;
    len = key_of(ime, ime->rlen, 0, key);
    if (lookup_on_gateway(ime, key, len)) return WP_TRUE;
    ime->okuri = 0;
    if (wp_kanadict_lookup(key, len, ime->cands, WP_IME_CANDS)) {
        ime->count = count_cands(ime->cands);
        return (wp_bool)(ime->count > 0);
    }
    /* An ending of three kana at most (思います: おもu, います): a longer
       one is no inflection, and any run of kana ending in a stem's
       letters would convert to nonsense. */
    for (i = ime->rlen - 1u; i >= 1 && ime->rlen - i <= 3u; i--) {
        const char *l = wp_ime_okuri_letters(ime->reading[i]);
        for (; *l != '\0'; l++) {
            len = key_of(ime, i, *l, key);
            if (wp_kanadict_lookup(key, len, ime->cands, WP_IME_CANDS)) {
                ime->count = count_cands(ime->cands);
                ime->okuri = (u8)(ime->rlen - i);
                if (ime->count > 0) return WP_TRUE;
            }
        }
    }
    ime->cands[0] = '\0';
    return WP_FALSE;
}

u32 wp_ime_candidate(const wp_ime *ime, u16 k, u32 *out, u32 cap)
{
    const char *s = ime->cands;
    u16 seen = 0;
    u32 n = 0, i;

    if (*s == '/') s++;
    while (*s != '\0' && seen < k) { if (*s == '/') seen++; s++; }
    while (*s != '\0' && *s != '/' && n < cap) {
        u32 cp, len = utf8_decode((const u8 *)s, (u32)strlen(s), &cp);
        if (len == 0) break;
        out[n++] = cp;
        s += len;
    }
    for (i = ime->rlen - ime->okuri; i < ime->rlen && n < cap; i++) out[n++] = ime->reading[i];
    return n;
}
