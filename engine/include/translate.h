/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_TRANSLATE_H
#define WP_TRANSLATE_H

#include "types.h"
#include "docmodel.h"

/* Translating a document (M32), paragraph by paragraph so that what is
   not words -- styles, tables, footnotes, frames, pictures -- stays as it
   was. A paragraph goes out as its text with its formatting marked:

     <sN>...</sN>   text in the paragraph's Nth other character format;
                    unmarked text is in its commonest one
     <xN/>          something that must come back as it is: a footnote's
                    number, a mail-merge field «Name», a header's '#'

   and comes back translated with the same marks, which put the formats
   back on the words they now belong to. If the marks come back broken,
   the paragraph keeps its words translated in its commonest format and
   every <xN/> still comes back (one lost would orphan its footnote).

   The translator is a function, so the engine never needs the Pi: the
   shell passes wp_translate_offload (OFFLOAD_TRANSLATE), a test its own.
   See docs/document-model.md, "Translation". */

typedef struct {
    const char *code;   /* the gateway's: "el", "ru", ... */
    const char *name;   /* shown in the list: "Greek" */
} wp_language;

/* The languages RetroWP can draw: Western European Latin, Greek,
   Russian, Ukrainian, Japanese. */
extern const wp_language wp_translate_languages[];
extern const u32         wp_translate_language_count;

/* Text (UTF-8, len bytes) in `lang`: *out mem_alloc'd, the caller frees
   it with mem_free. Anything but WP_OK leaves *out unset. */
typedef wp_status (*wp_translate_fn)(void *user, const char *lang, const u8 *text, u32 len,
                                     u8 **out, u32 *out_len);

/* Before each piece and after the last: `done` of `total`. WP_FALSE
   stops the translation where it is (wp_translate_document returns WP_ERR
   with report->cancelled set; what was done stays done). NULL for none. */
typedef wp_bool (*wp_translate_progress_fn)(void *user, u32 done, u32 total);

typedef struct {
    u32     pieces;        /* paragraphs, headers and footers there were to do */
    u32     translated;    /* of those, done */
    u32     failed;        /* left as they were: the translator said no */
    u32     plain;         /* done, but their formatting marks came back broken */
    wp_bool cancelled;
} wp_translate_report;

/* Every text paragraph of `doc` (body, tables, frames, footnotes) and
   every section's header and footer, put into `lang` in place. Margin
   notes are the writer's own and stay as they are; so do pictures.
   Pieces the translator refuses are left and counted; the document is
   marked modified if anything changed. WP_OK unless memory ran out or
   progress said stop (then report->cancelled). */
wp_status wp_translate_document(wp_document *doc, const char *lang, wp_translate_fn fn,
                                wp_translate_progress_fn progress, void *user,
                                wp_translate_report *report);

/* One paragraph, the same way. *plain set when the marks came back
   broken. WP_ERR (paragraph untouched) when the translator failed or
   answered nothing; WP_OK with nothing done for a paragraph with no
   words (empty, a picture, only numbers and spaces). */
wp_status wp_translate_paragraph(wp_document *doc, wp_paragraph *para, const char *lang,
                                 wp_translate_fn fn, void *user, wp_bool *plain);

/* The translator the shells use: OFFLOAD_TRANSLATE to the gateway.
   `user` unused. WP_ERR with no gateway, or one without the op. */
wp_status wp_translate_offload(void *user, const char *lang, const u8 *text, u32 len,
                               u8 **out, u32 *out_len);

/* The longest text one request carries; a longer paragraph goes in
   pieces split after a sentence, outside any <sN>. */
#define WP_TRANSLATE_PIECE_MAX 1500u

#endif /* WP_TRANSLATE_H */
