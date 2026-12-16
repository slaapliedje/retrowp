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

/* ---- long documents (T32.3) ----------------------------------------------

   A book goes a chapter at a time: a chunk ends before a Heading 1, or
   after about eight pages of text where there are no headings. Each
   paragraph done is marked (wp_paragraph.translated), so after a dropped
   link the next chunk carries on where the last stopped, the pieces the
   link lost included; and the last chunk's text before it was translated
   is kept (the old words are still in the string pool: only the runs are
   copied), so Translate Again puts it back and does it once more. */

#define WP_TR_DONE 1u
#define WP_TR_SKIP 2u

/* Text in a chunk with no Heading 1 in it, in bytes: about eight pages. */
#define WP_TRANSLATE_CHUNK_TEXT 20000uL

typedef struct {
    char    lang[8];
    u32     total;        /* pieces to do when the job started */
    u32     done;         /* of those, handled (translated or refused) */
    u32     chunks;       /* chunks finished */
    wp_bool finished;     /* nothing left to do */
    wp_bool link_lost;    /* the last chunk stopped: TR_GIVE_UP refusals in a row */
    wp_bool whole;        /* no chunk boundaries (wp_translate_document) */
    u32     run;          /* refusals in a row so far, across chunk ends */
    u32     run_si[3], run_item[3];   /* where they were (TR_GIVE_UP of them) */
    u32     chunk_si, chunk_pi;   /* where the last chunk's first paragraph is */
    wp_translate_report report;   /* running totals; pieces == total */
    wp_translate_report last;     /* the last chunk's alone */
    u8     *headers;      /* per section: 1 header, 2 footer, 4/8 refused */
    u32     header_count;
    void   *snap;         /* the last chunk before it was translated */
    u32     snap_count, snap_cap;
    /* Set by a caller whose undo journal is empty whenever it calls
       wp_translate_job_next: then the old words of the chunks before are
       dropped from the string pool (wp_document_compact_strings) once
       WP_TRANSLATE_COMPACT_AT bytes of them have piled up, so a book
       and its translation need not both fit (a 300-page novel on a
       4 MB ST). */
    wp_bool compact;
    u32     dead;         /* old words not yet dropped */
    u32     freed;        /* dropped so far */
} wp_translate_job;

#define WP_TRANSLATE_COMPACT_AT 65536uL

/* A new job into `lang`: every mark cleared, the pieces counted. */
wp_status wp_translate_job_start(wp_translate_job *job, wp_document *doc, const char *lang);

/* The next chunk. WP_OK when it is done (job->finished once nothing is
   left); WP_ERR when progress said stop (job->report.cancelled) or the
   link was lost (job->link_lost: those pieces stay to do, and the next
   call tries them again); WP_NOMEM. The document is marked modified if
   anything changed. progress is called with the job's running counts. */
wp_status wp_translate_job_next(wp_translate_job *job, wp_document *doc, wp_translate_fn fn,
                                wp_translate_progress_fn progress, void *user);

/* The last chunk put back as it was before it was translated, so the
   next wp_translate_job_next does it again. Only straight after it, with
   no edit between (the chunk is found again by position). WP_RANGE when
   there is no chunk to put back. */
wp_status wp_translate_job_redo(wp_translate_job *job, wp_document *doc);

/* Pieces of the document not yet done in this job: unmarked, with words. */
u32 wp_translate_job_left(const wp_translate_job *job, wp_document *doc);

void wp_translate_job_free(wp_translate_job *job);

/* The translator the shells use: OFFLOAD_TRANSLATE to the gateway.
   `user` unused. WP_ERR with no gateway, or one without the op. */
wp_status wp_translate_offload(void *user, const char *lang, const u8 *text, u32 len,
                               u8 **out, u32 *out_len);

/* The longest text one request carries; a longer paragraph goes in
   pieces split after a sentence, outside any <sN>. */
#define WP_TRANSLATE_PIECE_MAX 1500u

#endif /* WP_TRANSLATE_H */
