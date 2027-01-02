/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_MERGE_H
#define WP_MERGE_H

#include "types.h"
#include "docmodel.h"

/* Mail merge (M18). A merge field is text in guillemets, «Name» -- the
   way Word shows a MERGEFIELD, and characters every target's set has
   (Atari, Mac Roman, Latin-1), so a field can be seen and typed
   anywhere. RTF writes one as a real MERGEFIELD (format_rtf_export.c)
   and reads Word's back as its shown «Name». The data is a text file:
   a first line of field names, then a record a line, the fields split
   by commas, semicolons or tabs (whichever the first line uses most),
   a field in double quotes where it holds one of those or a line
   break ("" inside is a quote). UTF-8, or else this machine's own
   character set. Or it is an Atari Works database (format_std.h). See
   docs/document-model.md, "Mail merge". */

#define WP_MERGE_OPEN  "\xc2\xab"   /* « */
#define WP_MERGE_CLOSE "\xc2\xbb"   /* » */
#define WP_MERGE_NAME_MAX 64

/* The next field in text[from..len): *start and *end bound the whole
   «Name», *name_at and *name_len the name. WP_FALSE when there is none.
   A name is 1..WP_MERGE_NAME_MAX bytes on one line. */
wp_bool wp_merge_next_field(const u8 *text, u32 len, u32 from, u32 *start, u32 *end,
                            u32 *name_at, u32 *name_len);

/* A data file, read: `fields` names (row 0) and `records` rows of that
   many cells each, every cell UTF-8 in `bytes`. */
typedef struct {
    u8  *bytes;
    u32 *cell_at, *cell_len;   /* (row * fields + column) */
    u32  fields, records;
} wp_merge_data;

/* WP_BADFMT for a file with no field names; a short row's missing
   cells are empty, a long row's extra ones dropped. */
wp_status wp_merge_data_read(const u8 *bytes, u32 len, wp_merge_data *out);
void      wp_merge_data_free(wp_merge_data *d);

/* The column named `name` (ASCII case ignored, spaces round it too);
   -1 for none. */
i32 wp_merge_data_column(const wp_merge_data *d, const u8 *name, u32 len);

/* The merge, in place: the document becomes one copy of itself a
   record, each copy starting a new page (its sections repeated), every
   field replaced by that record's value. A field the data has no
   column for stays as it is, to be seen. *copies_out gets the records
   merged. On a failure part way the document is whole -- some copies
   made -- and the status says so. */
wp_status wp_merge_document(wp_document *doc, const wp_merge_data *d, u32 *copies_out);

/* Labels: the first section's paragraphs are one label; the section
   becomes a table of `across` labels a row, each row exactly the text
   height over `down` tall and each label the column over `across` wide
   (the page's margins are the sheet's), a record a label, the last row
   filled out with empty labels. Each label's text keeps `gap` twips
   from its cell's sides (0: WP_LABEL_INSET, a twelfth of an inch;
   wp_label_sheet_apply answers a real sheet's). WP_UNSUPPORTED when
   the label holds a table or a frame of its own, WP_RANGE for across
   outside 1..16 or down outside 1..60. `marks` adds WP_LABELS_GRID, a
   rule round every label's cell (halfway between two labels: where to
   cut), and WP_LABELS_NUMBERS, each label's number small before its
   text. *copies_out as above. A data
   set with no fields and N records makes N copies of the label as it
   is -- a sheet of return addresses. */
#define WP_LABELS_GRID    1u
#define WP_LABELS_NUMBERS 2u
wp_status wp_merge_labels(wp_document *doc, const wp_merge_data *d, u32 across, u32 down,
                          i32 gap, u32 marks, u32 *copies_out);

/* One record filled into the document itself, to print it and put the
   document back -- a long list printed a record at a time, never the
   whole merged document in memory. `mark` keeps what restore needs. */
typedef struct {
    u32 pool_length;     /* the string pool before the record */
    u32 count;           /* runs */
    wp_span *saved;      /* each run's own text, in document order */
} wp_merge_mark;
wp_status wp_merge_apply(wp_document *doc, const wp_merge_data *d, u32 record, wp_merge_mark *mark);
void      wp_merge_restore(wp_document *doc, wp_merge_mark *mark);

/* A place in the text while a record is filled in (between apply and
   restore): with to_data from where it is among the names to where it is
   among the data, else back. A place inside a field goes to the field's
   start, one just after it to its end. */
wp_pos wp_merge_map(wp_document *doc, const wp_merge_data *d, u32 record,
                    const wp_merge_mark *mark, wp_pos pos, wp_bool to_data);

#endif /* WP_MERGE_H */
