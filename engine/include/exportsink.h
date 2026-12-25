/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_EXPORTSINK_H
#define WP_EXPORTSINK_H

#include "types.h"

/* Where a streaming exporter's bytes go: a file, a wire, anything.
   Answers WP_OK, or the status that stops the export. */
typedef wp_status (*wp_export_write_fn)(void *user, const u8 *bytes, u32 len);

/* The staging buffer the streaming exporters (format_rtf_export_stream,
   format_txt_export_stream, format_md_export_stream) gather small writes
   in, so a file is written 512 bytes at a time rather than byte by byte
   -- one GEMDOS Fwrite per character would make a save crawl. Then a
   1MB machine saves a document without holding the whole file in
   memory a second time.

   One buffer for the whole program, so one export at a time: begin,
   put, end. After the first failing write the rest is dropped, and end
   answers that failure. */
void wp_sink_begin(wp_export_write_fn fn, void *user);
void wp_sink_put(const u8 *bytes, u32 n);
wp_status wp_sink_end(void);

#endif /* WP_EXPORTSINK_H */
