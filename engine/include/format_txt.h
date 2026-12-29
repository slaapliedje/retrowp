/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_FORMAT_TXT_H
#define WP_FORMAT_TXT_H

#include "types.h"
#include "docmodel.h"
#include "exportsink.h"

/* Plain UTF-8 text import/export. Policy is documented in full in
   docs/formats/txt.md -- summary: each newline-terminated line is exactly
   one paragraph, one section, default styles throughout. Import accepts
   LF or CRLF line endings and a final line that is not newline-
   terminated; export always emits LF-only with exactly one trailing
   newline per paragraph (including the last). Only input already in that
   canonical form round-trips byte-for-byte through
   export -> import -> export. */

/* Imports UTF-8 plaintext bytes into doc. doc must NOT already be
   initialized -- this function calls wp_document_init itself. On any
   failure, doc is left freed (safe to discard, not safe to use). */
wp_status format_txt_import(const u8 *bytes, u32 len, wp_document *doc);

/* A Russian or Ukrainian text file of the time is in one of three
   eight-bit sets, DOS 866, Windows 1251 or KOI8-R, and says nothing of
   which. 0 when bytes are valid UTF-8 (or plain ASCII), or no set reads
   clearly as Cyrillic -- the bytes are then taken as they are, as
   before; else the set they read best in. The test: Russian text is
   mostly small letters, and each set puts its small letters in other
   bytes (1251 and KOI8-R swap their capital and small halves), so the
   set in which most of the high bytes are small Cyrillic letters wins,
   when that is at least half of them and the high bytes outnumber the
   ASCII letters (a western file's accents are a few to a word).
   Japanese's sets first (jis.h): WP_CP_SJIS, WP_CP_EUCJP, WP_CP_2022JP. */
u16 format_txt_guess_codepage(const u8 *bytes, u32 len);

/* format_txt_import of bytes in `codepage` (codepage.h, or one of jis.h's),
   turned to UTF-8 first. WP_UNSUPPORTED for Japanese with no WPJIS.TBL. */
wp_status format_txt_import_codepage(const u8 *bytes, u32 len, u16 codepage, wp_document *doc);

/* How both exports below end a line: LF unless told otherwise. */
#define WP_TXT_LF   0
#define WP_TXT_CRLF 1
#define WP_TXT_CR   2
void format_txt_set_line_end(u8 line_end);

/* Exports doc as UTF-8 plaintext into out (caller-owned, out_cap bytes).
   *out_len is always set to the exact number of bytes the export needs,
   whether or not it fit. Returns WP_RANGE (nothing written) if out_cap is
   too small; call once with out_cap == 0 to just measure. */
wp_status format_txt_export(const wp_document *doc, u8 *out, u32 out_cap,
                             u32 *out_len);

/* The same text handed to `fn` as it is made (format_rtf.h's
   format_rtf_export_stream explains why). */
wp_status format_txt_export_stream(const wp_document *doc, wp_export_write_fn fn, void *user,
                                    u32 *out_len);

#endif /* WP_FORMAT_TXT_H */
