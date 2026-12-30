/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_DOCMODEL_H
#define WP_DOCMODEL_H

#include "types.h"
#include "strpool.h"

/* The document model: tree of content (document -> sections -> paragraphs
   -> runs) plus side tables for styles, per docs/document-model.md. This
   is the single source of truth (CLAUDE.md rule 2) -- every format is an
   importer/exporter around this. */

typedef u16 wp_cstyle; /* index into wp_document.cstyles; 0 = none/invalid */
typedef u16 wp_pstyle; /* index into wp_document.pstyles; 0 = none/invalid */
typedef u16 wp_image;  /* index into wp_document.images; 0 = none/invalid */

/* The low four bits, and OUTLINE, are deliberately the SAME VALUES as platform.h's
   PLAT_STYLE_* , which is what plat_font_open() takes; SUPER and SUB have
   no PLAT_ equivalent because they are a document concern that never
   reaches the font-selection seam. Restated here rather than included from
   platform.h so the document model stays free of the platform seam --
   host/tests/test_platform_style.c fails if the two ever diverge. */
typedef enum {
    WP_STYLE_BOLD      = 1 << 0,
    WP_STYLE_ITALIC    = 1 << 1,
    WP_STYLE_UNDERLINE = 1 << 2,
    WP_STYLE_STRIKE    = 1 << 3,
    WP_STYLE_SUPER     = 1 << 4,
    WP_STYLE_SUB       = 1 << 5,
    WP_STYLE_OUTLINE   = 1 << 6   /* hollow letters: Atari Works' Outline, RTF's \outl */
} wp_style_flags;

typedef u16 wp_font;   /* index into wp_document.fonts; 0 = the target's own default */

/* A typeface's generic family, RTF's \fnil/\froman/\fswiss/\fmodern/
   \fscript/\fdecor. It is what a target without the named face falls
   back on -- a serif for Times New Roman, a monospace for Courier --
   and what a PDF picks its built-in face by. */
typedef enum {
    WP_FAMILY_NIL = 0, WP_FAMILY_ROMAN, WP_FAMILY_SWISS, WP_FAMILY_MODERN,
    WP_FAMILY_SCRIPT, WP_FAMILY_DECOR
} wp_font_family;

typedef struct {
    wp_span name;      /* UTF-8, in the document's pool */
    u8      family;    /* wp_font_family */
    u8      _pad[3];
} wp_font_desc;

/* An index entry (M30 T30.7, docindex.h; RTF \\xe): what the index lists
   for text marked with it. The marked text is where it is, for its page;
   the entry is what is printed, so one entry can mark many places. */
typedef struct {
    wp_span main;      /* UTF-8, in the document's pool */
    wp_span sub;       /* the sub-entry under it; length 0 none */
} wp_index_entry;

/* A named paragraph style (M19; styles.h): its name, the paragraph
   format and the character format a paragraph in it takes. */
typedef struct {
    wp_span name;      /* UTF-8, in the document's pool */
    u16     para;      /* a wp_pstyle; its style_id is this entry's index */
    u16     chars;     /* a wp_cstyle */
} wp_named_style;

typedef struct {
    wp_font font;      /* 0 = the target's default face */
    u16    note;       /* a footnote reference's note (notes.h): the run's text is its number; 0 none */
    u16    xe;         /* an index entry this text is marked as (docindex.h): into doc->xes; 0 none */
    u16    cmt;        /* a margin note on this text (annot.h): into doc->cmts; 0 none */
    i32    size_twips;
    u16    flags;      /* wp_style_flags bitfield */
    u8     color_r;
    u8     color_g;
    u8     color_b;
    u8     _pad;
} wp_char_style;

typedef enum {
    WP_ALIGN_LEFT = 0, WP_ALIGN_CENTER = 1, WP_ALIGN_RIGHT = 2, WP_ALIGN_JUSTIFY = 3
} wp_align;

/* Tab stops (RTF \tqc \tqr \tqdec \txN). A stop's position is measured
   from the left edge of the text column, as RTF and the ruler measure
   it -- not from the paragraph's indent. Past the last explicit stop, or
   with none, a tab advances to the next multiple of WP_DEFAULT_TAB_TWIPS
   (Word's and Atari Works' half inch). See docs/layout.md. */
#define WP_MAX_TABS          12
#define WP_DEFAULT_TAB_TWIPS 720
typedef enum {
    WP_TAB_LEFT = 0, WP_TAB_CENTER = 1, WP_TAB_RIGHT = 2, WP_TAB_DECIMAL = 3
} wp_tab_kind;
/* What fills the gap a tab leaves (M30 T30.5): nothing, dots, dashes or
   a line -- RTF's \tldot, \tlhyph, \tlul. Drawn as '.', '-' or '_'
   repeated up to the text after the tab (wp_tab_leader_char). */
typedef enum {
    WP_LEADER_NONE = 0, WP_LEADER_DOTS = 1, WP_LEADER_DASHES = 2, WP_LEADER_LINE = 3
} wp_tab_leader;

/* Paragraph borders (RTF \brdrt \brdrb \brdrl \brdrr \box). Each
   paragraph rules its own sides: a box around three paragraphs is the
   first ruled top, left and right, the middle one left and right, the
   last bottom, left and right -- so layout never looks at a neighbour,
   and Word reads the result as one box. As Word places them, the text
   keeps its indents and the rules stand outside it by border_space;
   space before and after lies outside the box. See docs/layout.md. */
#define WP_BORDER_TOP    0x01
#define WP_BORDER_BOTTOM 0x02
#define WP_BORDER_LEFT   0x04
#define WP_BORDER_RIGHT  0x08
#define WP_BORDER_BOX    0x0F
#define WP_BORDER_DEFAULT_WIDTH 15   /* twips: 3/4 pt, Word's \brdrw15 */
typedef enum {
    WP_BORDER_SINGLE = 0,   /* one rule, border_width thick (\brdrs) */
    WP_BORDER_DOUBLE = 1,   /* two rules and the gap between, each border_width (\brdrdb) */
    WP_BORDER_THICK  = 2    /* one rule, twice border_width (\brdrth) */
} wp_border_kind;

#define WP_BREAK_PAGE   1
#define WP_BREAK_COLUMN 2

typedef struct {
    u8  align;          /* wp_align */
    u8  tab_count;      /* explicit stops in tab_pos/tab_kind, sorted by position */
    u8  page_break_before;  /* WP_BREAK_PAGE: start this paragraph on a new page
                               (RTF \pagebb); WP_BREAK_COLUMN: in the next
                               column (RTF \column), a new page past the last */
    u8  border_sides;   /* WP_BORDER_* bits; 0 = none */
    i32 indent_left;
    i32 indent_right;
    i32 indent_first;   /* first-line indent; may be negative */
    i32 space_before;   /* twips above the paragraph's first line */
    i32 space_after;    /* twips below its last line */
    /* 0 = single. > 0 = a multiple of single in 240ths (360 is 1.5,
       480 double: RTF's \slN\slmult1). < 0 = at least -N twips (RTF's
       \slN\slmult0; RTF's "exactly" is read as "at least" too, since a
       line clipped to less than its own text is not something this
       engine draws). The extra goes below the text. */
    i32 line_spacing;
    u8  border_kind;    /* wp_border_kind */
    u8  shading;        /* grey behind the paragraph, percent (\shadingN / 100); 0 = none */
    u8  _pad2[2];
    i32 border_width;   /* one rule's thickness in twips; 0 = WP_BORDER_DEFAULT_WIDTH */
    i32 border_space;   /* twips between the text and the rule (\brspN) */
    u16 style_id;       /* the named style it is in (styles.h): 1.. into doc->named; 0 none */
    u8  _pad3[2];
    u8  tab_kind[WP_MAX_TABS];  /* wp_tab_kind */
    u8  tab_leader[WP_MAX_TABS];  /* wp_tab_leader */
    i32 tab_pos[WP_MAX_TABS];   /* twips from the column's left edge */
} wp_para_style;

typedef struct {
    wp_span   text;
    wp_cstyle style;
} wp_run;

/* M15: a paragraph-level, fixed-size placed image. Never holds pixel
   bytes directly -- only this small, always-resident descriptor lives
   in wp_document.images; the real pixel data is streamed from
   blob_path on demand at render time (services/spell/spell.c's
   "descriptor + plat_file_seek/read on demand, never load whole"
   precedent), never wp_strpool_append'd wholesale. See
   docs/document-model.md's Image section. */
typedef struct {
    i32    width_px;              /* stored bitmap's real pixel width */
    i32    height_px;             /* stored bitmap's real pixel height */
    i32    display_width_twips;   /* layout box size, computed by the
                                      INSERTING backend from width_px via
                                      its own twips<->px ratio -- the
                                      engine never computes this itself,
                                      the same division of labor
                                      plat_font_metrics_get's callers
                                      already have */
    i32    display_height_twips;
    u8     palette_count;         /* 1..16 */
    u8     hidden;                /* M40 T40.9: 1 = the screen shows a grey
                                      box with source_name in it, as Atari
                                      Works' Hide Picture does: quicker to
                                      type past. It prints and exports as
                                      ever. */
    u8     _pad[2];
    u8     palette[16][3];        /* RGB; palette[N] is the color for a
                                      pixel whose packed nibble value
                                      equals N */
    wp_span blob_path;              /* pool ref (offset+length, NOT a
                                        bare wp_str -- the pool never
                                        NUL-terminates, so a length is
                                        the only way to recover this
                                        string later): native path to
                                        the pixel-cache file holding
                                        this image's packed 4-bit pixel
                                        data; offset 0/length 0 = none
                                        (a DOS-only placeholder
                                        paragraph never populates this) */
    wp_span source_name;            /* pool ref, optional; original
                                        filename/caption; offset 0/
                                        length 0 = unset */
    wp_span drawing;                /* M16 (T16.4): pool ref to a vector
                                        drawing's primitive list
                                        (drawing.h); length 0 = a bitmap.
                                        For a drawing width_px/height_px
                                        are its own coordinate extent and
                                        there is no pixel cache. */
} wp_image_desc;

typedef enum {
    WP_PARA_TEXT  = 0,  /* default -- every zero-initialized paragraph is
                            text, so every pre-M15 consumer (linebreak,
                            justify, paginate, every backend's paint
                            loop, every format importer/exporter) stays
                            unaffected without a code change */
    WP_PARA_IMAGE = 1
} wp_para_kind;

/* A table row's shape (RTF \trowd ... \cellxN): where each cell ends,
   the gap between cells, and each cell's borders and shading. Shared by
   every row of that shape; see docs/document-model.md, "Tables". */
#define WP_MAX_CELLS 16
#define WP_TCELL_END 0x01
#define WP_TROW_END  0x02
typedef u16 wp_trow;
typedef struct {
    i32 left;                        /* the row's left edge from the column's (\trleftN) */
    i32 gap;                         /* half the space between cells; text sits this far in (\trgaphN) */
    i32 cell_right[WP_MAX_CELLS];    /* each cell's right edge from the column's left edge (\cellxN) */
    u8  cell_borders[WP_MAX_CELLS];  /* WP_BORDER_* per cell (\clbrdrt ...) */
    u8  cell_shading[WP_MAX_CELLS];  /* percent grey per cell (\clshdngN / 100) */
    u8  cell_count;                  /* 1..WP_MAX_CELLS */
    u8  border_kind;                 /* wp_border_kind, every cell's */
    u8  _pad[2];
    i32 border_width;                /* one rule, twips; 0 = WP_BORDER_DEFAULT_WIDTH */
    i32 height;                      /* \trrhN: 0 as tall as its text, > 0 at least, < 0 exactly -N
                                        (a sheet of labels' fixed pitch) */
} wp_table_row;

/* A text box at a fixed place on the page (RTF \posx \posy \absw
   \absh); docs/document-model.md, "Frames". */
typedef u16 wp_frame;
typedef enum {
    WP_FRAME_X_MARGIN = 0,   /* x from the left margin (\phmrg, the default) */
    WP_FRAME_X_PAGE   = 1    /* x from the paper's left edge (\phpg) */
} wp_frame_xref;
typedef enum {
    WP_FRAME_Y_PARA   = 0,   /* y below the paragraph the frame follows (\pvpara, the default) */
    WP_FRAME_Y_MARGIN = 1,   /* y from the top margin (\pvmrg) */
    WP_FRAME_Y_PAGE   = 2    /* y from the paper's top (\pvpg) */
} wp_frame_yref;
typedef struct {
    i32 x, y;        /* twips, from xref and yref */
    i32 w;           /* width; 0 = the column's */
    i32 h;           /* 0 = the text's height; > 0 at least; < 0 exactly -h */
    u8  xref;        /* wp_frame_xref */
    u8  yref;        /* wp_frame_yref */
    /* Stacking (M30 T30.9; docs/document-model.md, "Stacking"): behind
       is 1 for a frame drawn under the text, 0 over it; z orders frames
       within that layer, higher in front, and frames of one z keep the
       order they were placed in. */
    u8  behind;
    u8  z;
} wp_frame_desc;

typedef struct {
    wp_run   *runs;
    u16       run_count;
    u16       run_capacity;
    wp_pstyle style;
    u8        kind;         /* wp_para_kind; runs[]/run_count stay 0 for
                                an image paragraph */
    wp_image  image;        /* meaningful only when kind == WP_PARA_IMAGE */
    void     *layout;       /* opaque layout cache, not serialized; unused before M3 */
    wp_bool   layout_dirty;
    /* Tables (M16; docs/document-model.md, "Tables"): the row definition
       this paragraph's table row uses (0: not in a table), and whether it
       ends its cell or its row (WP_TCELL_END, WP_TROW_END). */
    wp_trow   trow;
    u8        tflags;
    /* Frames (M16; docs/document-model.md, "Frames"): the frame this
       paragraph's text sits in (0: in the text's flow). */
    wp_frame  frame;
    /* Footnotes (M19; notes.h): the note this paragraph is the text of
       (0: not a note). A note's paragraphs follow the paragraph that
       refers to it; layout puts them at the foot of its page. */
    u16       note;
    /* A translation in progress (M32 T32.3; translate.h): WP_TR_DONE
       once this pass has put the paragraph into the new language,
       WP_TR_SKIP when the translator refused it. Never saved; each new
       translation clears it first. */
    u8        translated;
} wp_paragraph;

typedef struct {
    i32 page_width;
    i32 page_height;
    i32 margin_left;
    i32 margin_right;
    i32 margin_top;
    i32 margin_bottom;
    /* The running header and footer: one line of plain text each (a
       span in the string pool; length 0 for none). A '|' splits it into
       parts -- one part is centred, two go left and right, three left,
       centre and right -- '#' is the page number and '#D' the date
       (marginline.h). Printed in the top and bottom margins (PDF; RTF's
       \header/\footer). */
    wp_span header;
    wp_span footer;
    /* How each is set (Atari Works' Header/Footer dialog): a character
       style for each part, in the text's order (0: the document's
       default; Atari Works has one for the line), and how far the line's top is from the top of the paper, or
       its foot from the bottom, in twips (0: the middle of the margin).
       RTF's own formatting in \header/\footer, and \headery/\footery. */
    wp_cstyle header_style[3];
    wp_cstyle footer_style[3];
    i32 header_dist;
    i32 footer_dist;
    /* Columns (M19): the text set in this many newspaper columns (0 or 1:
       one), col_gap twips between them (0: half an inch). Each column is
       wp_section_column_twips wide; on paper a column filled goes on in
       the next, the last onto a new page (paginate.c). */
    u8  columns;
    i32 col_gap;
    /* Title page (M30, Atari Works' Title Page; RTF's \titlepg): the
       section's first page is printed and shown without its header and
       footer. Its page number still counts. */
    u8  title_page;
    wp_paragraph *paras;
    u32           para_count;
    u32           para_capacity;
} wp_section;

typedef struct {
    wp_strpool strings;

    wp_char_style *cstyles;
    u16            cstyle_count;
    u16            cstyle_capacity;

    wp_para_style *pstyles;
    u16            pstyle_count;
    u16            pstyle_capacity;

    wp_image_desc *images;   /* M15; append-only, same as cstyles/pstyles --
                                 never compacted, not even when the last
                                 paragraph referencing an entry is undone */
    u16            image_count;
    u16            image_capacity;

    wp_frame_desc *frames;   /* M16 frames; append-only, entry 0 reserved */
    u16            frame_count;
    u16            frame_capacity;

    wp_table_row  *trows;    /* M16 table row shapes; append-only, entry 0
                                 reserved (a paragraph outside a table) */
    u16            trow_count;
    u16            trow_capacity;

    wp_font_desc  *fonts;    /* the typefaces runs name; append-only, entry
                                 0 the reserved "target default" sentinel */
    u16            font_count;
    u16            font_capacity;

    wp_index_entry *xes;     /* index entries (docindex.h); append-only,
                                 entry 0 reserved: a run's xe 0 is "not marked" */
    u16             xe_count;
    u16             xe_capacity;

    wp_span        *cmts;    /* margin notes' texts (M30 T30.8, annot.h);
                                 append-only, entry 0 reserved: a run's cmt
                                 0 is "no note". Never shared: each note its own */
    u16             cmt_count;
    u16             cmt_capacity;

    wp_named_style *named;   /* the stylesheet (M19, styles.h); append-only,
                                 entry 0 reserved: a paragraph format's style_id
                                 0 is "no named style" */
    u16             named_count;
    u16             named_capacity;

    wp_section *sections;
    u32         section_count;
    u32         section_capacity;

    wp_cstyle default_cstyle;
    wp_pstyle default_pstyle;

    wp_str title;   /* pool ref; 0 = unset */
    wp_str author;  /* pool ref; 0 = unset */

    /* Set by every JOURNALED edit (the wp_edit_* family in undo.c),
       cleared by wp_document_mark_saved. Deliberately NOT set by the raw
       structural functions -- those are what importers build a document
       out of, and a freshly imported document is not "modified", it is
       exactly what is on disk.

       Conservative by design: undoing back to the last saved state still
       reports modified, because the journal has no notion of which node
       was the save point and a pointer to one could dangle when redo
       history is discarded. The failure that matters is not warning when
       there ARE unsaved changes; warning once too often costs a
       keystroke, losing someone's work does not. */
    u8 modified;
    /* Counts every change that sets `modified` (it never goes down, and a
       save does not reset it), so a caller that remembers a value can
       tell whether anything changed since -- autosave (autosave.h) asks
       exactly that, which the flag alone cannot answer. Wraps after 2^32
       edits, harmlessly: only equality is ever tested. */
    u32 edits;
} wp_document;

/* -- M2 (editing) shells --------------------------------------------- */
/* Types match document-model.md exactly so a later editing milestone
   doesn't have to change these definitions. Nothing in M1 constructs or
   consumes them yet. */

typedef struct {
    u32 section;
    u32 paragraph;
    u32 run;
    u32 offset;   /* byte offset within the run's text span; must land on
                     a codepoint boundary */
} wp_pos;

typedef struct {
    wp_pos anchor;
    wp_pos caret;
} wp_selection;   /* empty selection: anchor == caret */

typedef enum {
    WP_OP_INSERT_TEXT, WP_OP_DELETE_TEXT, WP_OP_SET_CSTYLE, WP_OP_SET_PSTYLE,
    WP_OP_SPLIT_PARA,  WP_OP_MERGE_PARA,
    /* M15: inserts a paragraph-level image at op->at, built from
       wp_document_split_paragraph_raw + one extra paragraph insert (see
       wp_edit_insert_image). op->at is the pre-insert position, exactly
       like WP_OP_SPLIT_PARA's own convention; op->style_before carries
       the wp_image handle (doc->images is append-only, so undo never
       needs to remove the registered descriptor, only the paragraph
       referencing it -- the same field-reuse trick WP_OP_SPLIT_PARA/
       MERGE_PARA already use to stash a style handle). No separate
       "delete image" op kind exists -- undoing an insert is a
       self-contained inverse (remove the image paragraph, re-merge),
       the same shape WP_OP_SPLIT_PARA's own undo already has. */
    WP_OP_INSERT_IMAGE,
    /* A section break: section at.section was split before paragraph
       at.paragraph, the paragraphs from there on moving into a new
       section at.section + 1 (wp_edit_split_section). Undo merges that
       section back, giving it the page setup it had before the split
       (kept in op->extra); redo splits again at the same place. Every later op
       names positions in the split document, and undo runs them first,
       so their indices stay true. */
    WP_OP_SPLIT_SECTION,
    /* The inverse, journaled: section at.section + 1 was merged into
       at.section, whose own paragraphs numbered at.paragraph before it
       (wp_edit_merge_section). Undo splits there again, redo merges. The
       absorbed section's page setup and header and footer are kept in
       op->extra (a wp_section, no paragraphs) so undo puts them back. */
    WP_OP_MERGE_SECTION,
    /* M16: a paragraph's table fields changed (wp_edit_set_table):
       at.section/at.paragraph name it; style_before/style_after are its
       old and new trow, at.run/at.offset its old and new tflags. */
    WP_OP_SET_TABLE,
    /* M16: an empty paragraph put in at, or taken out of, index
       at.paragraph of section at.section (wp_edit_insert_empty_paragraph,
       wp_edit_remove_empty_paragraph) -- how table rows and columns come
       and go. style_before is its style, style_after its trow, at.run its
       tflags; each kind's undo is the other. */
    WP_OP_INSERT_PARA, WP_OP_REMOVE_PARA,
    /* M8.5: markers, not edits -- bracket a run of ops on the undo stack
       so wp_edit_undo/redo treats them as one user-facing step. Carry no
       payload (at/text/style_before/style_after all unused). See
       docs/editing.md's "Undo Grouping" section. */
    WP_OP_GROUP_BEGIN, WP_OP_GROUP_END,
    /* M19: a section's page setup changed (wp_edit_set_section) --
       paper, margins, header and footer, columns. at.section names it;
       op->extra holds two wp_sections with no paragraphs, the setup
       before and after. (WP_OP_SET_PSTYLE, above, is a paragraph's
       style changed, wp_edit_set_pstyle: style_before, style_after.) */
    WP_OP_SET_SECTION,
    /* M30 T30.9: a paragraph's frame changed (wp_edit_set_frame):
       at.section/at.paragraph name it; style_before/style_after are its
       old and new wp_frame handles. */
    WP_OP_SET_FRAME,
    /* M40 T40.2: a picture's size on the page changed
       (wp_edit_set_image_size): at.section/at.paragraph name it;
       style_before/style_after are its old and new wp_image handles,
       two descriptors of the same pixels. */
    WP_OP_SET_IMAGE,
    /* A picture's paragraph put in at at.paragraph, or taken out, and
       nothing else touched (wp_edit_add_image, wp_edit_remove_image):
       style_before its image, style_after its frame, text.length its
       paragraph style. Each is the other's inverse. */
    WP_OP_ADD_IMAGE,
    WP_OP_REMOVE_IMAGE
} wp_op_kind;

typedef struct wp_op {
    u8       kind;          /* wp_op_kind */
    wp_pos   at;
    wp_span  text;
    u16      style_before;
    u16      style_after;
    void    *extra;         /* an op's own saved state, freed with it; NULL
                               for every kind but the section ones */
    struct wp_op *next;     /* journal linkage */
} wp_op;

/* -- Lifecycle (T1.1) -------------------------------------------------- */

/* Initializes an empty document: an empty string pool, empty style and
   section tables, and one usable default character style and paragraph
   style (registered at table index 1 -- index 0 is always the reserved
   sentinel). default_cstyle/default_pstyle are set to those handles. */
wp_status wp_document_init(wp_document *doc);

/* The unsaved-changes flag above. mark_saved is called after a
   successful save, and after a load or a New -- all three make the
   in-memory document match what a file holds (or holds nothing, for
   New). */
wp_bool   wp_document_is_modified(const wp_document *doc);
void      wp_document_mark_saved(wp_document *doc);
/* For a change made outside the journal -- a paragraph's alignment set
   straight on its style handle -- so quitting afterwards still warns.
   Journaled edits set the flag themselves and never need this. Counts
   the change in `edits` as well. */
void      wp_document_mark_modified(wp_document *doc);
void      wp_document_free(wp_document *doc);

/* The string pool's dead text dropped: bytes no span of the document
   names any more (a paragraph's old words after a translation, M32
   T32.3) are squeezed out, the live text slid down in place -- no second
   pool is needed -- and every span renumbered. Nothing outside the
   document may hold a span of it: the caller's undo journal must be
   empty (its ops name spans), and no mail merge may be under way. Every
   paragraph's layout is marked dirty. *freed_out (may be NULL) the bytes
   dropped. WP_NOMEM, nothing changed, if the work list cannot be had;
   WP_UNSUPPORTED, nothing changed, if the document has a title or
   author string (a bare offset with no length to move it by). */
wp_status wp_document_compact_strings(wp_document *doc, u32 *freed_out);

/* -- Style table management (T1.1) ------------------------------------- */
/* Registers a new style definition and returns its handle. Tables grow
   via the shared 1.5x policy; a table's index 0 is always the reserved
   sentinel (never returned as a real handle). */
wp_status wp_document_cstyle_add(wp_document *doc, const wp_char_style *style,
                                  wp_cstyle *out);
wp_status wp_document_pstyle_add(wp_document *doc, const wp_para_style *style,
                                  wp_pstyle *out);

/* Returns NULL for handle 0 or any handle >= the table's count. */
const wp_char_style *wp_document_cstyle_get(const wp_document *doc, wp_cstyle handle);
const wp_para_style *wp_document_pstyle_get(const wp_document *doc, wp_pstyle handle);

/* Like *_add, but first does a linear scan (index 1..count-1, skipping
   the reserved sentinel) for a field-by-field-identical existing style
   and reuses its handle instead of appending a duplicate. For a UI that
   toggles attributes on and off repeatedly (bold on, bold off, bold on,
   ...), *_add alone would grow the table by one entry per toggle,
   eventually risking the table's own documented 65535-handle ceiling
   over a long editing session; this makes "toggle back to a style
   already in use" a no-op on the table instead. Compares fields
   explicitly rather than via memcmp so it doesn't depend on callers
   having zeroed any struct padding. */
wp_status wp_document_cstyle_find_or_add(wp_document *doc, const wp_char_style *style,
                                          wp_cstyle *out);
wp_status wp_document_pstyle_find_or_add(wp_document *doc, const wp_para_style *style,
                                          wp_pstyle *out);

/* -- Image table management (M15) --------------------------------------- */
/* No find_or_add here -- unlike a style, two images with byte-identical
   descriptor fields are still distinct content (e.g. the same photo
   inserted twice deliberately), so deduplication isn't worth the
   complexity. Otherwise mirrors the cstyle/pstyle shape exactly: the
   table grows via the shared 1.5x policy, index 0 is always the
   reserved sentinel. */
wp_status wp_document_image_add(wp_document *doc, const wp_image_desc *desc,
                                 wp_image *out);

/* Returns NULL for handle 0 or any handle >= the table's count. */
const wp_image_desc *wp_document_image_get(const wp_document *doc, wp_image handle);

/* -- Table rows (M16) ------------------------------------------------------
   A row shape found or added (equal shapes share a handle); NULL for
   handle 0 or past the table. */
wp_status wp_document_trow_find_or_add(wp_document *doc, const wp_table_row *row, wp_trow *out);
wp_status wp_document_frame_find_or_add(wp_document *doc, const wp_frame_desc *frame, wp_frame *out);
const wp_frame_desc *wp_document_frame_get(const wp_document *doc, wp_frame handle);
const wp_table_row *wp_document_trow_get(const wp_document *doc, wp_trow handle);

/* -- Font table --------------------------------------------------------
   Find-or-add by name (ASCII case ignored, as every target's font
   lookup does): two runs in "Times" share one entry. An empty name is
   the default face, id 0, and adds nothing. The family is recorded on
   the first add and filled in by a later one that knows it. */
wp_status wp_document_font_find_or_add(wp_document *doc, const u8 *name, u32 len,
                                        u8 family, wp_font *out);

/* The entry for `id`; NULL for 0 or anything past the table. */
const wp_font_desc *wp_document_font_get(const wp_document *doc, wp_font id);

/* -- Index entries (M30 T30.7) -----------------------------------------
   Find-or-add by main and sub text, exactly (two marks naming the same
   entry share it). An empty main is refused: WP_RANGE. */
wp_status wp_document_xe_find_or_add(wp_document *doc, const u8 *main, u32 main_len,
                                      const u8 *sub, u32 sub_len, u16 *out);

/* The entry for `id`; NULL for 0 or anything past the table. */
const wp_index_entry *wp_document_xe_get(const wp_document *doc, u16 id);

/* -- Margin notes (M30 T30.8) ------------------------------------------
   A new note's text (UTF-8; empty allowed), always a new entry: two
   notes saying the same thing are still two notes. WP_RANGE when the
   table is full. */
wp_status wp_document_cmt_add(wp_document *doc, const u8 *text, u32 len, u16 *out);

/* The note `id`'s text; NULL for 0 or anything past the table. */
const wp_span *wp_document_cmt_get(const wp_document *doc, u16 id);

/* A guess at a family from a bare name -- for a face picked by name on
   a target that does not say ("Times" is roman, "Courier" modern). */
u8 wp_font_family_guess(const u8 *name, u32 len);

/* -- Structural mutation / iteration (T1.2) ---------------------------- */
/* Each *_add function appends one element to an append-only array and
   returns its index via out_index. Because these arrays grow by
   reallocation, a pointer obtained from a *_get accessor below is
   invalidated by the NEXT *_add call on that SAME array -- always
   re-fetch via *_get immediately before use rather than holding a
   pointer across a mutation. */
wp_status wp_document_section_add(wp_document *doc, u32 *out_index);
wp_status wp_section_paragraph_add(wp_section *section, u32 *out_index);
wp_status wp_paragraph_run_add(wp_paragraph *para, wp_span text, wp_cstyle style,
                                u16 *out_index);

/* Room for `count` runs in all, allocated now (WP_NOMEM, nothing
   changed, if it cannot be), so that the run_adds up to that count
   cannot fail. An edit that moves several runs reserves first: running
   out part-way through would leave half of them in two places. */
wp_status wp_paragraph_run_reserve(wp_paragraph *para, u32 count);

wp_section   *wp_document_section_get(wp_document *doc, u32 index);

/* A section's page setup -- everything but its paragraphs -- onto
   another: paper, margins, header and footer with their style and
   distance, columns, title page. The one list of those fields. */
void wp_section_setup_copy(wp_section *dst, const wp_section *src);

/* `cs` as one of header_style or footer_style: 0 where it is the document's
   default look, else its handle, added if new. */
wp_status wp_document_margin_style(wp_document *doc, const wp_char_style *cs, wp_cstyle *out);

/* The top of a header, or of a footer, `h` twips tall, down from the top
   of the page: where the section puts it (header_dist, footer_dist, kept
   out of the text), or centred in the margin. */
i32 wp_section_margin_line_top(const wp_section *sec, wp_bool header, i32 h);
wp_paragraph *wp_section_paragraph_get(wp_section *section, u32 index);
/* Paragraphs first..first+count-1 let go (their runs and layouts), the
   rest moved up. No undo: for building a document, not editing one. */
void wp_section_paragraphs_drop(wp_section *section, u32 first, u32 count);
wp_run       *wp_paragraph_run_get(wp_paragraph *para, u16 index);

void wp_paragraph_pstyle_set(wp_paragraph *para, wp_pstyle style);

/* Takes the paragraph and a run INDEX rather than a wp_run* on purpose.
   A character style carries size_twips and the bold/italic flags, all of
   which change measured text width -- so changing one invalidates the
   paragraph's line breaks and its layout must be rebuilt. A wp_run has
   no way back to its owning paragraph, so the older
   wp_run_cstyle_set(run, style) form physically could not set
   layout_dirty and silently left every caller painting stale lines
   (a font-size change re-measured nothing until some unrelated edit
   happened to dirty the same paragraph). No-op if index is out of
   range. */
void wp_run_cstyle_set(wp_paragraph *para, u16 index, wp_cstyle style);

#endif /* WP_DOCMODEL_H */
