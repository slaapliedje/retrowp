/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "exportsink.h"
#include "format_txt.h"
#include "codepage.h"
#include "jis.h"
#include "utf8.h"
#include "platform.h"

static wp_status import_add_line(wp_document *doc, wp_section *sec,
                                  const u8 *line, u32 line_len)
{
    wp_status st;
    u32 para_idx;
    wp_paragraph *para;
    wp_span span;
    u16 run_idx;

    st = wp_section_paragraph_add(sec, &para_idx);
    if (st != WP_OK) return st;
    para = wp_section_paragraph_get(sec, para_idx);

    /* A blank line is a paragraph with no runs, the same shape editing
       produces for one, not a paragraph holding a run of no text. */
    if (line_len > 0) {
        st = wp_strpool_append(&doc->strings, line, line_len, &span);
        if (st != WP_OK) return st;

        st = wp_paragraph_run_add(para, span, doc->default_cstyle, &run_idx);
        if (st != WP_OK) return st;
    }

    wp_paragraph_pstyle_set(para, doc->default_pstyle);
    return WP_OK;
}

wp_status format_txt_import(const u8 *bytes, u32 len, wp_document *doc)
{
    wp_status st;
    u32 sec_idx;
    wp_section *sec;
    u32 i, line_start;

    st = wp_document_init(doc);
    if (st != WP_OK) return st;

    st = wp_document_section_add(doc, &sec_idx);
    if (st != WP_OK) { wp_document_free(doc); return st; }
    sec = wp_document_section_get(doc, sec_idx);

    line_start = 0;
    for (i = 0; i < len; i++) {
        if (bytes[i] == '\n' || (bytes[i] == '\r' && i + 1 < len && bytes[i + 1] != '\n') ||
            (bytes[i] == '\r' && i + 1 == len)) {   /* LF, CR LF, or an old Mac's CR */
            u32 line_end = i;
            if (line_end > line_start && bytes[line_end - 1] == '\r') line_end--;

            st = import_add_line(doc, sec, bytes + line_start, line_end - line_start);
            if (st != WP_OK) { wp_document_free(doc); return st; }

            line_start = i + 1;
        }
    }
    if (line_start < len) {
        st = import_add_line(doc, sec, bytes + line_start, len - line_start);
        if (st != WP_OK) { wp_document_free(doc); return st; }
    }

    return WP_OK;
}

static u8 g_line_end = WP_TXT_LF;

void format_txt_set_line_end(u8 line_end)
{
    g_line_end = line_end <= WP_TXT_CR ? line_end : (u8)WP_TXT_LF;
}

/* A line's end, and its length. */
static const u8 *line_end_bytes(u32 *n)
{
    static const u8 crlf[2] = { 0x0D, 0x0A };
    *n = g_line_end == WP_TXT_CRLF ? 2u : 1u;
    return g_line_end == WP_TXT_LF ? crlf + 1 : crlf;
}

static u32 export_size(const wp_document *doc)
{
    u32 total = 0;
    u32 si, pi, el;

    (void)line_end_bytes(&el);

    for (si = 0; si < doc->section_count; si++) {
        const wp_section *sec = &doc->sections[si];
        for (pi = 0; pi < sec->para_count; pi++) {
            const wp_paragraph *para = &sec->paras[pi];
            u16 ri;

            for (ri = 0; ri < para->run_count; ri++) {
                total += para->runs[ri].text.length;
            }
            total += el;
        }
    }
    return total;
}

wp_status format_txt_export(const wp_document *doc, u8 *out, u32 out_cap,
                             u32 *out_len)
{
    u32 needed = export_size(doc);
    u32 written = 0;
    u32 si, pi, el;
    const u8 *end = line_end_bytes(&el);

    if (out_len) *out_len = needed;
    if (needed > out_cap) return WP_RANGE;

    for (si = 0; si < doc->section_count; si++) {
        const wp_section *sec = &doc->sections[si];
        for (pi = 0; pi < sec->para_count; pi++) {
            const wp_paragraph *para = &sec->paras[pi];
            u16 ri;

            for (ri = 0; ri < para->run_count; ri++) {
                wp_span span = para->runs[ri].text;
                if (span.length > 0) {
                    memcpy(out + written, wp_strpool_get(&doc->strings, span), span.length);
                    written += span.length;
                }
            }
            memcpy(out + written, end, el);
            written += el;
        }
    }

    return WP_OK;
}

wp_status format_txt_export_stream(const wp_document *doc, wp_export_write_fn fn, void *user,
                                    u32 *out_len)
{
    u32 si, pi, el;
    const u8 *end = line_end_bytes(&el);

    wp_sink_begin(fn, user);
    for (si = 0; si < doc->section_count; si++) {
        const wp_section *sec = &doc->sections[si];
        for (pi = 0; pi < sec->para_count; pi++) {
            const wp_paragraph *para = &sec->paras[pi];
            u16 ri;

            for (ri = 0; ri < para->run_count; ri++) {
                wp_span span = para->runs[ri].text;
                if (span.length > 0) wp_sink_put(wp_strpool_get(&doc->strings, span), span.length);
            }
            wp_sink_put(end, el);
        }
    }
    if (out_len) *out_len = export_size(doc);
    return wp_sink_end();
}

u16 format_txt_guess_codepage(const u8 *bytes, u32 len)
{
    static const u16 pages[3] = { 866, 1251, 20866 };
    u32 small[3], high = 0, latin = 0, i, k, pos = 0;
    wp_bool utf8_ok = WP_TRUE;
    u32 best = 0;

    while (pos < len) {
        u32 cp, n = utf8_decode(bytes + pos, len - pos, &cp);
        if (n == 0) { utf8_ok = WP_FALSE; break; }
        pos += n;
    }
    {
        /* Before the UTF-8 answer: ISO-2022-JP is ASCII, with escapes. */
        u16 ja = wp_jis_guess(bytes, len);
        if (ja != 0 && (!utf8_ok || ja == WP_CP_2022JP)) return ja;
    }
    if (utf8_ok) return 0;

    for (k = 0; k < 3; k++) small[k] = 0;
    for (i = 0; i < len; i++) {
        if (bytes[i] < 0x80u) {
            u8 c = (u8)(bytes[i] | 0x20u);
            if (c >= 'a' && c <= 'z') latin++;
            continue;
        }
        high++;
        for (k = 0; k < 3; k++) {
            u32 cp = wp_codepage_decode(pages[k], bytes[i]);
            if ((cp >= 0x0430u && cp <= 0x045Fu) || cp == 0x0491u) small[k]++;
        }
    }
    for (k = 1; k < 3; k++) if (small[k] > small[best]) best = k;
    /* Cyrillic text is nearly all high bytes; a western file's accents
       (é, à, ü, which 1251 would read as small Cyrillic letters) are a
       few to a word. */
    if (high == 0 || high < latin || small[best] * 2u < high) return 0;
    return pages[best];
}

wp_status format_txt_import_codepage(const u8 *bytes, u32 len, u16 codepage, wp_document *doc)
{
    u8 *utf8;
    u32 i, n = 0;
    wp_status st;

    if (len > 0x3FFFFFFFuL) return WP_RANGE;
    utf8 = (u8 *)mem_alloc(len * 3u + 1u);       /* a byte is at most three in UTF-8 */
    if (utf8 == NULL) return WP_NOMEM;
    if (codepage == WP_CP_SJIS || codepage == WP_CP_EUCJP || codepage == WP_CP_2022JP) {
        if (!wp_jis_open()) { mem_free(utf8); return WP_UNSUPPORTED; }
        n = wp_jis_to_utf8(codepage, bytes, len, utf8);
        wp_jis_close();
        st = format_txt_import(utf8, n, doc);
        mem_free(utf8);
        return st;
    }
    for (i = 0; i < len; i++) {
        u32 cp = wp_codepage_decode(codepage, bytes[i]);
        u32 k = utf8_encode(cp, utf8 + n);
        if (k == 0) utf8[n++] = '?';
        else n += k;
    }
    st = format_txt_import(utf8, n, doc);
    mem_free(utf8);
    return st;
}
