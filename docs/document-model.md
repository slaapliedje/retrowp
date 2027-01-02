# Document Model — Single Source of Truth

> This is the canonical in-memory representation. Every format (plaintext, RTF,
> ODT, PDF) imports INTO this and exports FROM this. Layout reads it; editing
> mutates it; the offload client serializes parts of it. No format's quirks leak
> into these structures — formats adapt to the model, never the reverse.

## Design Principles
1. Tree of content + side tables for styles (avoid duplicating style data per run).
2. Text stored as UTF-8 in a per-document string pool; runs reference spans.
3. Indices/handles, not raw pointers, for anything that must be serialized.
4. Fixed-width types everywhere (see types.h). Big-endian on disk/wire.
5. Everything allocatable via platform mem_* ; every struct has init/free.

## Type Foundations (from types.h)
```c
typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned long  u32;
typedef signed short   i16;
typedef signed long    i32;
typedef u8             wp\_bool;   /* 0 / 1 */
#define WP\_FALSE 0
#define WP\_TRUE  1

typedef enum {
    WP\_OK = 0, WP\_ERR = 1, WP\_NOMEM = 2, WP\_RANGE = 3,
    WP\_UNSUPPORTED = 4, WP\_TIMEOUT = 5, WP\_BADFMT = 6
} wp\_status;

/* Handle types: 0 is always the "none/invalid" sentinel. */
typedef u32 wp\_str;    /* index into string pool               */
typedef u16 wp\_cstyle; /* index into character-style table      */
typedef u16 wp\_pstyle; /* index into paragraph-style table      */

typedef struct {
    u8  *bytes;     /* UTF-8, not NUL-terminated internally     */
    u32  length;    /* bytes used                               */
    u32  capacity;  /* bytes allocated                          */
} wp\_strpool;

/* A referenced span within the pool. */
typedef struct {
    wp\_str offset;  /* byte offset into pool                    */
    u32    length;  /* byte length of the span                  */
} wp\_span;

typedef enum {
    WP\_STYLE\_BOLD      = 1 << 0,
    WP\_STYLE\_ITALIC    = 1 << 1,
    WP\_STYLE\_UNDERLINE = 1 << 2,
    WP\_STYLE\_STRIKE    = 1 << 3,
    WP\_STYLE\_SUPER     = 1 << 4,
    WP\_STYLE\_SUB       = 1 << 5
} wp\_style\_flags;

typedef struct {
    wp\_str  font\_name;   /* pool ref; empty = document default   */
    i32     size\_twips;  /* font size in twips                    */
    u16     flags;       /* wp\_style\_flags bitfield               */
    u8      color\_r;     /* text color; default 0,0,0             */
    u8      color\_g;
    u8      color\_b;
    u8      _pad;
} wp\_char\_style;

typedef enum {
    WP\_ALIGN\_LEFT = 0, WP\_ALIGN\_CENTER = 1,
    WP\_ALIGN\_RIGHT = 2, WP\_ALIGN\_JUSTIFY = 3
} wp\_align;

typedef struct {
    u8   align;            /* wp\_align                            */
    u8   _pad[3];
    i32  indent\_left;      /* twips                               */
    i32  indent\_right;     /* twips                               */
    i32  indent\_first;     /* first-line indent, twips (may be <0)*/
    i32  space\_before;     /* twips                               */
    i32  space\_after;      /* twips                               */
    i32  line\_spacing;     /* twips; 0 = single/auto              */
    wp\_str style\_name;     /* named style ("Heading 1"), optional */
} wp\_para\_style;

typedef struct {
    wp\_span   text;    /* span into string pool                  */
    wp\_cstyle style;   /* character style index                  */
} wp\_run;

typedef u16 wp\_image;  /* index into wp\_document.images; 0 = none/invalid */

typedef enum {
    WP\_PARA\_TEXT  = 0,  /* default -- every zero-initialized paragraph is
                            text, so every pre-M15 consumer stays
                            unaffected without a code change */
    WP\_PARA\_IMAGE = 1
} wp\_para\_kind;

typedef struct {
    wp\_run   *runs;
    u16       run\_count;
    u16       run\_capacity;
    wp\_pstyle style;      /* paragraph style index               */
    u8        kind;       /* wp\_para\_kind; runs[]/run\_count stay 0
                              for an image paragraph              */
    wp\_image  image;      /* meaningful only when kind == WP\_PARA\_IMAGE */
    /* Layout cache (not serialized): */
    void     *layout;     /* opaque, owned by layout engine      */
    wp\_bool   layout\_dirty;
} wp\_paragraph;

typedef struct {
    i32  page\_width;      /* twips                                */
    i32  page\_height;     /* twips                                */
    i32  margin\_left;
    i32  margin\_right;
    i32  margin\_top;
    i32  margin\_bottom;
    wp\_paragraph *paras;
    u32           para\_count;
    u32           para\_capacity;
} wp\_section;

typedef struct {
    wp\_strpool     strings;

    wp\_char\_style *cstyles;      /* character style table         */
    u16            cstyle\_count;
    u16            cstyle\_capacity;

    wp\_para\_style *pstyles;      /* paragraph style table         */
    u16            pstyle\_count;
    u16            pstyle\_capacity;

    wp\_image\_desc *images;       /* placed-image descriptor table  */
    u16            image\_count;
    u16            image\_capacity;

    wp\_section    *sections;
    u32            section\_count;
    u32            section\_capacity;

    /* Document defaults */
    wp\_cstyle      default\_cstyle;
    wp\_pstyle      default\_pstyle;

    /* Metadata (pool refs; 0 = unset) */
    wp\_str         title;
    wp\_str         author;
} wp\_document;

/* A fully-qualified location in the document tree. */
typedef struct {
    u32 section;    /* index into document.sections            */
    u32 paragraph;  /* index into section.paras                */
    u32 run;        /* index into paragraph.runs               */
    u32 offset;     /* BYTE offset within the run's text span  */
                    /* (UTF-8; must land on a codepoint boundary)*/
} wp\_pos;

typedef struct {
    wp\_pos anchor;  /* where selection started                 */
    wp\_pos caret;   /* where cursor is now                     */
} wp\_selection;     /* empty selection: anchor == caret        */

typedef enum {
    WP\_OP\_INSERT\_TEXT, WP\_OP\_DELETE\_TEXT,
    WP\_OP\_SET\_CSTYLE,  WP\_OP\_SET\_PSTYLE,
    WP\_OP\_SPLIT\_PARA,  WP\_OP\_MERGE\_PARA,
    WP\_OP\_INSERT\_IMAGE, /* see Images section below */
    WP\_OP\_GROUP\_BEGIN, WP\_OP\_GROUP\_END
} wp\_op\_kind;

typedef struct wp\_op {
    u8       kind;         /* wp\_op\_kind                         */
    wp\_pos   at;           /* where it applied                   */
    wp\_span  text;         /* affected text (for insert/delete)  */
    u16      style\_before; /* for style ops                      */
    u16      style\_after;
    struct wp\_op *next;    /* journal linkage                    */
} wp\_op;

## Paragraph borders and shading (M16, T16.1)

`wp_para_style` carries a border: `border_sides` (`WP_BORDER_TOP`,
`_BOTTOM`, `_LEFT`, `_RIGHT`; `WP_BORDER_BOX` is all four), one
`border_kind` (`WP_BORDER_SINGLE`, `_DOUBLE`, `_THICK`), one
`border_width` (a rule, in twips; 0 is `WP_BORDER_DEFAULT_WIDTH`, 15)
and one `border_space` (twips between the text and the rules) for every
side, and `shading` (percent grey behind the paragraph, 0 for none).
Two styles that differ only in their border are different styles
(`wp_document_pstyle_find_or_add` compares every field).

**Each paragraph rules its own sides.** A box around three paragraphs is
the first ruled top, left and right, the middle left and right, the last
bottom, left and right. So layout never looks at a paragraph's
neighbours. RTF writes a boxed section the other way round, the same
`\box` on every paragraph, and Word draws a run of paragraphs with the
same borders and indents as one box; the importer turns such a run into
the model's form (`rtf_join_border_groups`), and the exporter writes each
paragraph's own sides, which Word draws as the same box.

Borders sit where Word puts them: the text keeps its indents, the rules
stand outside it by `border_space`, and space before and after lies
outside the box. Format > Borders also moves a boxed paragraph's text in
by the rule and its spacing, so the box stays inside the column.

## Tables (M16, T16.2) -- design

Written before the code (T16.2a); the code follows it, and where it
departs this section is corrected, not left behind.

### The model: RTF's flat shape

A table is not a nested object. As in RTF, it is ordinary paragraphs
that say where they belong, so the one paragraph list -- which editing,
undo, search, every importer and exporter and every paint loop walk --
stays one list.

- `wp_paragraph.trow` -- 0 for a paragraph outside any table; else a
  handle into `doc->trows`, the row definition the paragraph's row uses.
- `wp_paragraph.tflags` -- `WP_TCELL_END` on a cell's last paragraph,
  `WP_TROW_END` (with `WP_TCELL_END`) on a row's last. A row is the
  run of table paragraphs up to and including a `WP_TROW_END`; its cells
  are the runs up to each `WP_TCELL_END`. A cell's number is its count
  of `WP_TCELL_END`s from the row's start, so no paragraph stores one
  and inserting a paragraph into a cell renumbers nothing.
- `wp_table_row` (in `doc->trows`, append-only like the other side
  tables, found-or-added so a thousand alike rows share one): `left`
  (`\trleftN`, the row's left edge from the column's), `gap`
  (`\trgaphN`, half the space between cells: text sits `gap` in from
  each cell edge), `cell_count` and `cell_right[]` (`\cellxN`, each
  cell's right edge from the column's left edge, up to
  `WP_MAX_CELLS` = 16), and per cell its borders (`WP_BORDER_*` sides,
  one kind and width as a paragraph's) and shading.

A row definition with more cells than a row has paragraphs-cells is
legal (the rest are empty); a row with more cells than its definition
puts the extra cells after the last edge, one default width each.

### Layout

- **Width.** A table paragraph wraps at its cell's text width:
  `cell_right[k] - cell_left[k] - 2 * gap`, where `cell_left[0]` is
  `left` and `cell_left[k]` is `cell_right[k-1]`. The two relayout
  walks (`wp_pageview_relayout`, `wp_document_paginate`) already go
  through paragraphs in order, so they know the row and cell as they go
  (`wp_paragraph_wrap_twips` answers it for anyone else, by walking
  back to the row's start -- a row is a few paragraphs).
- **Placement.** Every `wp_line` gains three fields, set by a table pass
  that `wp_document_mark_pages` runs first (it walks every line anyway):
  - `cell_x0`, `cell_x1` -- the cell's edges, from the column's left
    edge; 0 and 0 outside a table. A painter draws a line at
    `column + cell_x0 + x_twips` and clears only `[cell_x0, cell_x1)`
    behind it, not the whole width, or it would wipe the cell beside.
  - `advance_twips` -- how far down the next line starts, which is what
    every walker (painters, viewport, hit test, page breaks) now adds,
    instead of `height_twips`. Outside a table it equals the height. In
    a row, each cell's lines advance normally except the cell's last,
    which returns to the row's top -- or, for the row's last cell, goes
    to the row's bottom, the tallest cell's height below its top. So a
    row's advances sum to its height, and a walker that knows nothing
    of tables still lands on the right line after it.
  - `WP_LINE_ROW_FIRST` in a new `flags` byte on a row's first line, so
    a painter draws the row's cell borders and shading there (the row's
    cells and height from `wp_table_row_geometry`), and the page breaker
    keeps a row on one page: a row that does not fit starts a new page
    (a row taller than a page is cut, a first cut).
- `height_twips` keeps meaning the line's own box -- what the caret,
  selection and paragraph borders use.

### Hit testing and the caret

A click's y can fall on lines of several cells; the line chosen is the
one whose cell's `[cell_x0, cell_x1)` holds the click's x. The caret
and selection are per line, as now, at `cell_x0 + x`.

### Editing

Tab moves to the next cell's start (Shift+Tab the previous); at the
last cell, Tab adds a row. Enter splits a paragraph inside its cell: the
new paragraph takes the row, and the cell and row ends move to whichever
of the two is last. Backspace at a cell's start does not join it to the
cell before. Insert Table makes rows x columns of empty cells, evenly
across the column; insert and delete row and column edit the run and the
row definitions. Undo journals the paragraph fields with the text, as
it does the style.

### RTF

`\trowd \trleftN \trgaphN \cellxN \clbrdrt \clbrdrb \clbrdrl \clbrdrr`
(with the border words as for paragraphs) `\clshdngN \intbl \cell \row`
in, and the same out. Nested tables (`\itap`) come in flattened.

### Stages

1. The model, RTF in and out, layout and drawing on every screen and
   the page printer: a Word table opens, shows and prints through GDOS.
2. Editing: Tab, Enter, Backspace, Insert Table, rows and columns.
3. Character printers (`format_prn`): rows laid out side by side in the
   grid, cell rules in box-drawing characters. Until then a table prints
   there as its cells one after another.

## Frames (M16, T16.3)

A frame is a text box at a fixed place on the page -- a form's labelled
field, a sidebar. As with tables, it is ordinary paragraphs that say
where they belong, keeping the one paragraph list:

- `wp_paragraph.frame` -- 0 outside a frame, else a handle into
  `doc->frames`; consecutive paragraphs with the same handle are one
  frame's text, stacked top to bottom.
- `wp_frame` (found-or-added, append-only): `x`, `y`, `w`, `h` in twips
  (`\posxN \posyN \abswN \abshN`; h 0 is as tall as the text, a
  positive h at least that, negative exactly -h -- kept and saved, but
  layout does not use h yet: a frame is as tall as its text), what x is measured
  from (`\phpg` the paper's edge, `\phmrg` the margin, the default)
  and what y is measured from (`\pvpg` the paper's top, `\pvmrg` the
  top margin, `\pvpara` the paragraph the frame follows, the default).

Layout: a frame's paragraphs wrap at its width. The table pass
(`wp_document_mark_pages`) also places frame lines: each line gains
`page_y_twips` (its top below the page's top margin -- for every line,
not only frames), and a frame line `WP_LINE_FRAME`, its frame's text
edges in `cell_x0`/`cell_x1`, its offset in the frame in `row_dy_twips`,
the frame's top below the page's top margin in `frame_top_twips`, and an
advance of 0 -- a frame takes no room in the text, which does not flow
round it (a first cut). A frame belongs to the page of the paragraph it
follows. The line walker finds each page's top from the last ordinary
line (its top less `page_y_twips`) and puts a frame line at that top
plus `frame_top_twips` and its offset. A frame's border is its
paragraphs' own (T16.1); RTF import joins boxed paragraphs into one box
only within one frame, so two frames side by side are two boxes. The
viewport gives frame lines no height. Painters draw each frame line like
any other; where a document has frames, the ST clears the view once
rather than a strip behind each line, which would wipe a frame drawn
earlier (the Amiga and the Mac clear once anyway).

Scrolling: a painter skips the lines above the view, and a frame's lines
follow their paragraph, so a frame whose paragraph has scrolled off
would vanish while it still sits lower on the page. The walk is started
with `wp_line_walk_start_view`, which takes the page's top from the view's
first ordinary line (its own `page_y_twips`), and a painter still draws
a skipped frame line on that page. A frame line that would start above
the view or below it is not drawn at all -- it would land on the ruler
bar or the status line.

First cut, still to come: the text does not flow round a frame; a click
lands on the main text, not in a frame (the caret reaches frame text
from the keyboard); there is no command to make a frame -- frames come
from RTF; character printers print a frame's paragraphs where they fall
in the text, at the full width.

### Stacking (M30 T30.9)

Frames can overlap one another and the text, so each says where it sits:
`wp_frame_desc.behind` (1 under the text, 0 over it) and `z` (higher in
front, within its layer). Frames of one layer and z keep the order they
were placed in -- the first behind -- which is Atari Works' rule for
stacked pictures, and the order every file without stacking gets.

Painters draw in passes (pageview.h, `wp_paint_passes_init` and
`wp_paint_in_pass`): frames behind the text by z, then the text, then the
frames in front by z. Each pass walks every line, so y comes out as it
always did, and draws only its own. A document without frames has one
pass, so nothing changes for it. At most 16 passes; beyond that, frames
share the nearest lower pass. The page printer (`pageprint.c`, and so
Page View and PostScript) and the ST, Amiga, Mac and Motif normal views
all draw this way; the text shell draws no pictures.

Edit > Arrange (actions.c) makes and changes frames: Position puts the
caret's paragraph, or the selected ones, at a place measured from the
page's corner (`\phpg\pvpg`), a picture keeping its own width. Bring to
Front takes a z above every other frame in the layer; Send to Back one
below, lifting the others a step when the lowest is already 0. Each
paragraph's change is a `WP_OP_SET_FRAME` (`wp_edit_set_frame`), the
lot one undo group. A changed frame is a new descriptor
(`wp_document_frame_find_or_add`), so another frame that happened to
share the old one is left alone. RTF has no stacking for frames; RetroWP
writes `{\*\rwpstack N}`, 256 for behind plus z, which Word skips.

### Pictures by hand (M40 T40.2)

The selected picture is the one the caret is on, so there is no selection
of its own to keep or to go stale. In page view `platform/common/picdrag.c`
draws its outline and handles, and turns a press, the mouse's moves and
the release into one change; each shell only passes positions on and lends
its inverting rectangle for the outline. `wp_pagecanvas_picture_at` finds
the front-most picture under a press, going through the painters' own
passes, and one behind the text only where no words cover it.

A move is a frame at a place on the page (`wp_action_picture_place`), taking
the rest of the picture's frame along. A size (`wp_action_picture_size`,
also Edit > Arrange > Size...) is `wp_edit_set_image_size`: a second
descriptor of the same pixels, journaled as one `WP_OP_SET_IMAGE`; a size
the picture has had before is found again rather than added. Pictures in a
table or a note can be sized but not moved.

Onto another page (`wp_action_picture_to_page`), the picture's paragraph
goes to where that page's text is, since a frame is on the page of the text
it follows; one that was in the text is framed and the pages counted again
first. A hidden picture (`wp_image_desc.hidden`, `wp_edit_set_image_hidden`)
is a grey box with its name on a screen (`wp_paint_hidden`) and itself
everywhere else.

A picture paragraph goes in and out whole (`wp_edit_add_image`,
`wp_edit_remove_image`; `WP_OP_ADD_IMAGE`, `WP_OP_REMOVE_IMAGE`), so
Delete or Backspace on one touches nothing beside it. Joining a placed
picture's paragraph to its neighbour, from either side, takes the picture
out the same way: merged as text is, it would hand the neighbour its frame.

Still to come: a picture stays on its own page when dragged past the edge;
the plain view selects pictures but shows no handles; there is no Hide
Picture.

### Shapes drawn on the page (M40 T40.3)

A line, a box, a rounded box or an oval is a drawing of one primitive with
its pen and brush ("Drawings", below), its units twips, in a picture
paragraph of its own at a place on its page, behind the text. So whatever
moves, sizes, stacks, prints or saves a picture does the same for it, and
there is no shape kind in the model. `platform/common/drawshape.c` knows
one by its contents (`wp_shape_read`), including one read back from RTF,
where it is a Windows metafile any word processor shows.

What it adds: a size change draws the shape again at its size, so the line
stays as thick as it was (`wp_shape_desc`); Draw Pattern does so with
another line or fill; and one with no fill is hit only on its line
(`wp_shape_hit`), so a box round a page does not swallow the clicks inside.

Edit > Draw... arms a tool, and the next press in page view is
`picdrag.c`'s. A frame is on the page of the text it follows, so a shape
goes in before the first ordinary paragraph that follows some of that
page's text, never inside a table or before a note. A page that one
paragraph fills has no such place, and says so. DOS and the QL have no page
view and carry none of this; they show a shape as "[drawing]".

## Bitmaps read on the machine (M16, T16.5)

Insert Image reads the common bitmap formats itself, with no gateway:
engine/src/bitmapfile.c takes GEM .IMG (mono, and XIMG colour), IFF
ILBM (ByteRun1, up to 8 planes, Extra-Half-Brite) and Deluxe Paint's PBM,
MacPaint (raw or in MacBinary; known by its name or a PNTG MacBinary
type, having no signature), PCX (1/2/4/8 bits, EGA planes, 24-bit) and
BMP (1/4/8/24/32 bits, uncompressed). PICT, HAM, RLE BMP: not yet.

No image is held whole -- the 1 MB ST rules that out. Each format reads
a row at a time, twice: the first pass counts its colours (a direct-
colour file's are put on a 6x6x6 cube), the second maps them to the most
used, as many as the machine shows (the darkest and lightest kept
whatever their counts -- line art's ink and paper), and shrinks the rows
to the machine's largest picture, each output pixel the darkest of the
block it stands for so that thin lines survive. The packed rows go out
through an image sink into the picture cache, as RTF import's do.

The cache is shared now: platform/common/imgcache.c gives every backend
a sink (and, for saving, a source) over files it names itself, from the
counter its Insert Image already used. The Amiga and the Mac open RTF
with it and save through it, so their pictures survive a round trip,
which they did not before; DOS saves through it but opens without one
(docs/dos-platform.md). The shared hook, `wp_action_insert_picture_file`,
takes a `wp_picture_target` -- the sink, the colours, the largest size,
the backend's pixels-to-twips pair -- the same limits each backend's
Insert Image asks the gateway for (the Mac asks for 16 colours here,
since its picture painter dithers them).

### The bundled clipart (T16.5)

clipart/ holds RetroWP's own pieces -- rules, corners, frames,
headings, flourishes, game symbols -- as small placeable metafiles,
with CLIPART.TXT listing them ("Category|Title|FILE.WMF"). They are
drawn by geometry in clipart/tools/make_clipart.py and converted by the
gateway's SVG reader; the results are committed (`make clipart` makes
them again, byte for byte the same). Tools > Insert Clipart
(`WP_ACT_TOOLS_INSERTCLIPART`) reads the list from the backend's
`clipart_dir` (app_ctx.h), asks for a category and then a piece --
two choosers, since the Atari's takes nine choices -- and inserts the
file through Insert Image's own path. The Atari reaches it by a ruler
bar button (its menu tree is hand-built), DOS by Alt+K, the Amiga and
the Mac from their Tools menus.

## Drawings (M16, T16.4)

A drawing is scalable art -- a heading's flourish, a form's rules, a
logo -- kept as a list of primitives rather than pixels, so it is drawn
as sharp as the device it lands on: a screen, a 300 dpi laser.

It is a picture paragraph (`WP_PARA_IMAGE`) like any other -- a fixed
box, its own undo, one layout line, a placeholder where a machine can't
draw it -- whose descriptor carries a `drawing` span instead of a pixel
cache. For a drawing, `width_px`/`height_px` are its own coordinate
extent; `display_width_twips`/`display_height_twips` are the box as
always; `blob_path` and the palette are unused. `WP_IMAGE_IS_DRAWING`
tells the two apart. The primitive list is small and stays resident in
the string pool, as a run's text does; drawing.h gives its encoding --
pen, brush, polyline, polygon, rectangle, rounded rectangle, ellipse,
arc, big-endian, in the drawing's own coordinates -- and a Windows
metafile's defaults (a one-pixel black pen, a white brush), so one
round-trips unchanged.

`wp_drawing_render` flattens the list for a device: scaled to the box,
curves into enough straight segments to look round at that size (from 8
to 64 to an ellipse, by a sine table in 256ths of a turn -- no floating
point on the targets), handed to a sink as one-pixel polylines and
filled polygons. A wider pen is stroked into polygons here, in the
engine, where both of the box's scales are known: the pen is an ellipse
as many pixels across and down as they make it, so a stroke is as thick
one way as the other on a screen whose pixels are not square (Amiga
hires, ST Medium) -- each segment a quadrilateral, an octagon at every
joint and end.

Drawing it (stage 2): retroplat's `plat_fill_polygon` and
`plat_draw_polyline` (platform.h, "Vector drawing"), and
platform/common/drawpaint.c's `wp_paint_drawing`, which every screen
painter and the page printer call for a drawing's picture paragraph --
the page printer at the printer's own resolution. A mid grey fills in
the device's pattern, as shading does, so a mono screen and a printer
keep it. Backends: the ST fills with `v_fillarea` (by spans under
SpeedoGDOS, whose FX80 driver crashes on it -- docs/atari-platform.md),
the Mac with QuickDraw polygons, the Amiga by spans through `RectFill`
(an area fill wants a screen-sized TmpRas in chip memory), Qt and win32
natively; DOS shows "[drawing]", as it shows a picture's marker.

Getting drawings in (stage 3): Insert Image looks at the file first
(`wp_action_insert_picture_file`, platform/common/actions.c). A GEM
metafile or a Windows metafile is read on the machine by
engine/src/drawfile.c and inserted as a drawing at its own size (the
file's page size, or a placeable header's units per inch; three inches
across where it says none), made to fit the column -- one undo step. An
SVG goes to the gateway (OFFLOAD_DRAWING), which answers with a Windows
metafile read the same way. Anything else is a picture, as before.

The GEM reader (the Atari Compendium, Appendix C) plays back polylines,
filled areas, the GDPs (bar, arc, pie, circle, ellipse, elliptical arc
and pie, rounded boxes) and Beziers (v_bez, v_bez_fill: flattened, eight
segments to a cubic, each subpath on its own), with line and fill
colours from the VDI palette, vs_color (256 entries) and NVDI's RGB call
(opcode 138: sub-ID 1 the fill, 2 the line); a fill pattern is a lighter
shade of its colour, a hatch one of ours (below), a perimeter a hairline. The coordinate system comes
from the header (y measured down from its upper-right corner's y, either
way round), the extents give the drawing's box. Files are little-endian
(even an ST's); the header-length word says which. Markers and line
styles are skipped. Tested against Kandinsky's samples (the tiger, a
747, Columbia), Papyrus's and BLOWUP's.

Text in a drawing (M17, T17.4): a TEXT record (drawing.h) -- a point, a
height as a font size, an angle, an alignment, bold/italic/underline, a
family hint, a colour and the UTF-8 text. The GEM reader makes one of
v_gtext, v_ftext (GDOS outline text) and v_justified, in vst_point's
size (a point converted through the header's page), vst_rotation,
vst_effects, vst_color and vst_alignment, the characters read in the
Atari set; Atari Works' letterheads and headlines are such text. The
Windows metafile reader makes one of TextOut and ExtTextOut in the font
selected (CreateFontIndirect's height, escapement, weight, italic,
underline and family), SetTextColor and SetTextAlign; the writer makes
the same, so an RTF save keeps it. Drawn: the sink's `text`
(drawpaint.c) gives the height as a font size by the picture's own
scale and draws it through the platform's default face of that family
-- level, or for a line turned a quarter each letter upright along it,
since no target turns a glyph -- and the PostScript page writer turns
it properly in Times, Helvetica or Courier. The character-grid printer
(format_prn) leaves it out. On the one-bit Mac a light colour draws
white (QuickDraw's srcBic), for white lettering on a dark bar.

Hatches (M40 T40.11): BRUSH's styles 2 to 7 are a Windows brush's six
hatches, so a metafile keeps them both ways, and a reader that knows only
"none" and "solid" fills solid. The renderer makes them lines: each set is
clipped to the flattened outline, even-odd, and handed to the sink as
ordinary lines over a white fill, so no backend or printer needs a hatch
of its own. They are a twelfth of an inch apart on paper at any size (the
caller says how many pixels that is, `hatch_x` and `hatch_y`), counted
from the drawing's corner, so scrolling does not make them crawl. The
VDI's twelve hatches map to the nearest of the six.

PostScript printing draws a drawing as paths (docs/formats/prn.md, "PostScript that matches the screen").
On a device of fewer than 16 colours -- mono, ST Medium, a printer,
Workbench's four pens, the one-bit Mac -- every mid colour fills as a
pattern by its brightness (retroplat's `plat_luma_percent`), else orange
would print black; richer screens pattern only greys.

RTF carries a drawing as a Windows metafile (docs/formats/rtf.md,
"Drawings"). engine/src/format_wmf.c reads SetWindowOrg/Ext (the origin
moved to 0, a negative extent flipping the axis), CreatePenIndirect,
CreateBrushIndirect (hatched brushes too),
SelectObject, DeleteObject (and the other object-making records, so the
numbering stays right), MoveTo/LineTo (a run of LineTos as one line),
Polyline, Polygon, PolyPolygon (each polygon filled on its own -- holes
are filled over), Rectangle, RoundRect, Ellipse and Arc; Pie and Chord
are drawn as their arc. Text, bitmaps, clipping and the rest are
skipped. It writes the same records back.

## Styles (M19)

A named paragraph style is a stylesheet entry (`doc->named`,
`wp_named_style`: a name, a paragraph format, a character format); a
paragraph is in style N when its paragraph format's `style_id` is N
(engine/include/styles.h). So a styled paragraph's own format still
says everything layout needs -- nothing looks a style up to draw --
and formatting it directly (centring a heading) keeps it in its style.
`wp_style_apply` sets a paragraph's format and every run's character
format from the style; `wp_style_define` adds a style or gives an
existing one new formats, every paragraph in it restyled.

RetroWP's own styles (Normal, Title, Heading 1-3, Quotation, and
Footnote Text for notes (M19), as offsets
from the document's default) live in code and come into a document
the first time one is used, so a document that uses none has no
stylesheet and saves exactly as before. Enter at the end of a Title or
Heading starts a Normal paragraph (`wp_style_next_pstyle`, in the
split); text typed into an empty paragraph takes its style's character
format (`wp_style_text_cstyle`).

RTF: `{\stylesheet{\s0 Normal;}{\sN formats name;}...}` and `\sN` on each
styled paragraph; read back by name, each style's formats taken from
its first paragraph (every writer repeats a style's formatting on its
paragraphs); character, section and table styles (\cs \ds \ts) are not
paragraph styles and are passed over. Format > Style (eight to a page,
"More..."), Format > Define Style (the status line, the current
style's name offered); on DOS, Alt+S and Alt+Y.

## Contents (M30 T30.6)

A table of contents is ordinary paragraphs in the styles Contents 1-3,
one per Heading 1-3 paragraph in the text's own flow (footnotes, frames
and table cells are passed over): the heading's text, a tab, its page.
Nothing else marks them; the document's first unbroken run of them is
its contents (engine/include/toc.h). So they save, print and convert
like any text, and a reader that knows nothing of contents still shows
them right.

The styles are made the first time, unless the document has its own:
each level indented 360 twips more, one right tab at the column's end
with a dot leader, Contents 1 bold with space above. `wp_toc_refresh`
writes the new entries in ahead of the old ones and then empties and
removes the old, all journaled; Tools > Contents brackets it in one
undo group. Page numbers are the headings' first lines' marked pages,
laid out as paper (`wp_pageview_relayout(doc, 0)`); since the contents
move the pages after them, the action lays out and refreshes again
until nothing changes (at most four passes).

## Index (M30 T30.7)

An index mark is a character format: `wp_char_style.xe` names an entry
in `doc->xes` (`wp_index_entry`: a main and an optional sub-entry, in the
pool; append-only, entry 0 "unmarked"), so a mark is a stretch of text
with no glyph of its own and undo, copy and split treat it as any other
format. Text typed or pasted beside a mark does not take it
(`unreference` in edit.c, as with a footnote's reference): marking is
deliberate. Several marks can name one entry, and the entry's words need
not be the marked text's.

Tools > Build Index (engine/src/docindex.c) gathers every marked run
outside the index -- notes, frames and tables included -- with the page
the run starts on, sorts them (ASCII case ignored, so "Apple" and
"apple" are one line), and writes ordinary paragraphs: Index Heading (the
letter), Index 1 ("main, 1, 3-5") and Index 2 (a sub-entry under its
main, the main alone above it when it has no pages of its own). Pages
that follow on are merged into ranges. As with the contents, the first
unbroken run of those styles is the index, a refresh writes the new
lines before removing the old, and the action lays out and refreshes
until the numbers hold. `wp_index_columns` then gives the index a section
of its own set in two columns -- and so pages of its own, since every
section starts a page.

RTF: a mark goes out as Word's hidden `{\xe\v main\:sub}` after the
marked text, with `{\*\rwpxelen N}` saying how many bytes it marks
(Word ignores it). Coming in, our own files mark exactly that; Word's,
which mark a point, mark the sub-entry's or main's words where the text
before ends with them, else the word before. Word's `XE "main:sub"`
fields are read the same way. The Pi's converters drop the entries for
now (ODT, DOCX and PDF keep the text and the built index, not the marks).

## Translation (M32)

`engine/src/translate.c` (`translate.h`) puts a document into another
language in place: the shell translates a copy, so the original is never
touched. It works a paragraph at a time, so that what is not words stays
exactly as it was -- the paragraph structure, tables (each cell its own
paragraph), frames, pictures, footnotes, styles and paragraph formats.

A paragraph goes out as its text with its character formats marked. The
commonest format among its words is left unmarked; each other one is
`<sN>`...`</sN>`. A footnote's number and a mail-merge field `«Name»`
become `<xN/>` and are put back byte for byte. The reply's marks put the
formats back on the words they now belong to; adjacent text in one
format becomes one run.

If the marks come back broken -- one missing, unknown, doubled, left
open, or a format the reply dropped entirely -- the paragraph keeps its
translated words in its commonest format and is counted in
`report.plain`. Every `<xN/>` comes back regardless, at the end if the
model lost it, since a lost footnote number would orphan its note.

A paragraph longer than `WP_TRANSLATE_PIECE_MAX` (1500 bytes) goes in
pieces, cut after a sentence (`. ! ? : ;` then a space, or 。), else after
a space. A format open at a cut is closed at the end of its piece and
reopened at the start of the next, and joined again when the replies are
put together. Pieces are joined with a space, except in Japanese.

Headers and footers are translated a part at a time (split at `|`), with
each `#` (the page number) and `#D` (the date) sent as `<xN/>`. Margin notes are the
writer's own and are left alone; so are index entries' names, paragraphs
with no letters (numbers, empty), and pictures.

The translator is a function (`wp_translate_fn`), so the engine never
needs the Pi: the shells pass `wp_translate_offload` (`OFFLOAD_TRANSLATE`,
docs/formats/offload-protocol.md), the host tests their own. Three
refusals in a row stop the document (the link is taken to be gone);
whatever was done stays done.

### Long documents: the job (T32.3)

`wp_translate_job` works a book a chunk at a time. A chunk ends before a
Heading 1 (`wp_toc_heading_level` 1), or once it has sent
`WP_TRANSLATE_CHUNK_TEXT` (20,000) bytes, so a book without headings
still stops about every eight pages. `wp_translate_document` is the same
job with no chunk ends.

What is done is marked on the document itself, not counted: each
paragraph's `translated` byte (`WP_TR_DONE`, or `WP_TR_SKIP` for one the
model refused on its own) and a pair of bits per section for its header
and footer. So a job stopped by Esc, a dropped link or the writer goes on
from exactly where it was, even after the writer has edited the text in
between: a paragraph typed or split since inherits its neighbour's mark
(`wp_document_split_paragraph_raw` copies it), and a new one is simply
not done yet. The mark is transient -- never saved, never in RTF.

Three refusals in a row are the link, not the text, even across a chunk
end (`job.run` carries them over): those pieces are unmarked, so going on
sends them again. One refusal on its own is the text, and is left.

`wp_translate_job_redo` takes the last chunk back to its original words
for a fresh try. The job keeps a snapshot of each piece's runs and header
spans before it is translated; this works because the old words are still
in the string pool (a translation only appends). A snapshot is dropped at
the next chunk.

### Compacting the string pool

Translating appends every new word to the pool and leaves the old ones
dead, so a book needs room for itself twice over. With `job.compact` set
(the shell sets it), the job calls `wp_document_compact_strings` at the
start of a chunk once 64 KB (`WP_TRANSLATE_COMPACT_AT`) is dead. It
gathers every span the document holds -- runs, headers and footers, font
names, index entries, margin notes, style names, picture paths -- sorts
them, merges those that overlap or touch (spans may share text), moves
the live text down in place and renumbers every span. It needs an empty
undo journal, since the journal holds spans too; the shell resets it
after each chunk, which is why text edited between chunks cannot be
undone afterwards.

Even so, the pool's first growth past the size it was loaded at asks for
one block of about twice the book's text. A 300-page novel (600 KB of
RTF) asks 1.2 MB in one piece; a 4 MB ST does not have it once the book
is laid out, and stops with "out of memory" in chapter 1. A TT with
10 MB of ST-RAM translates it end to end. A pool in segments would lift
that; it is not done.

## Margin notes (M30 T30.8)

Atari Works' marginalia, Word's comments. A note is a character format
too: `wp_char_style.cmt` names an entry in `doc->cmts`, the note's text
in the pool (append-only, entry 0 "no note"). Unlike an index entry a
note is never shared: each note made, and each change to one, is a new
entry, so two notes saying the same thing stay two notes. A note's
extent is the unbroken stretch of runs carrying its id (engine/src/
annot.c), which may run across paragraphs; paragraphs with no runs are
passed over. Text typed beside or inside a note is not under it
(`unreference` in edit.c). Making, changing and removing a note are one
`wp_edit_style_range` each, so one Undo.

Tools > Margin Note... (actions.c) edits the note in a form of four
40-character lines (`PLAT_FORM_TEXT_MAX`), wrapped at spaces by
`wp_annot_wrap` and joined with a space when it comes back; a note
longer than that (one Word wrote) can only be read on the status line
and deleted. Edit > Next Note selects the next note's words, round to
the first. Page view (pagecanvas.c) draws a small sheet with a turned
corner in the left margin beside each line a note starts on, after the
page itself, so the printer never draws it.

RTF: Word's comment, `{\*\atrfstart N}` before the first run and
`{\*\atrfend N}{\*\atnid RW}{\*\atnauthor RetroWP}\chatn
{\*\annotation{\*\atnref N}\pard\plain text}` after the last (the
writer opens and closes notes as runs change, so a note open across a
`\par` closes in the next paragraph; around a footnote it is kept open).
Coming in, `\atrfstart`/`\atrfend` are matched to `\atnref` by id,
in the shapes Word and LibreOffice write; a comment with no range
takes the word before it. The comment's paragraphs become one line,
a space between. The Pi carries notes to and from ODT
(`office:annotation` ... `office:annotation-end`) and DOCX
(`w:commentRangeStart`/`End`, word/comments.xml); a PDF leaves them
out, as a printer does.

## Page view (M19)

The screen's usual view is the text as one scroll, page breaks ruled
across it: a screen page is only as tall as its text, so nothing that
sits at a place on the page -- a footnote at its foot, a frame, a
column beside another -- can be shown where it goes. Page view shows
the pages themselves (platform/common/pagecanvas.h), stacked down a
canvas with a gap between, each whole at its size and the zoom.

NeXT's WYSIWYG came from drawing the screen with the printer's
imaging model (Display PostScript). RetroWP takes the principle, not
the interpreter: the page view is drawn by the page printer itself
(`wp_pageprint_page`, pageprint.c), so what is on screen is what
prints because one piece of code draws both. Printing is unchanged by
it -- the PostScript of the character sheet is byte for byte what it
was before the page printer learnt to draw one page at a zoom.

At a zoom, each word is drawn in a face opened at the zoomed size,
placed where the layout put it, so the layout's line breaks never move
with the zoom. Where the screen
has no face that small -- the ST's own bitmap fonts stop well above
what a page fitted to its window asks for -- a word that would overrun
its line is "greeked", a grey bar its laid-out width, as DTP programs
show text too small to read. Paper is never greeked. Text keeps its
colour on screen, black on paper. Only lines wholly inside the view
are drawn (MUI gives a Draw method no clip).

At a zoom a word's place is measured in the face the layout measured
it in (the style's own size), and only drawn in the zoomed face: a
screen without one as small as the zoom asks opens a bigger face, and
words advanced by its widths ran into the next column.

Clicks (`wp_pagecanvas_hit`), the caret (`wp_pagecanvas_caret`) and
the selection (`wp_pagecanvas_selection`) walk each page's lines as
the printer does -- a printing walk, footnotes at the foot -- and use
the same `wp_line_pos_at_x_twips` and `wp_line_cursor_x_twips` as the
plain view, so click, caret and highlight agree. The ST scrolls the
canvas with both its sliders (the window gained a horizontal one), the
Mac with its window's scroll bar controls, the Amiga with two MUI
Scrollbars beside and below the editor; a bar moved by hand holds the
view (`wp_viewport.manual`) until the next keystroke, and otherwise the
view follows the caret and the bars follow the view. In the plain view
the vertical bar counts display lines and the horizontal one is dimmed
(full on the Amiga): lines wrap to the window.

The grid is a view setting: dots from the margins' corner at a chosen
spacing; with snapping on, the ruler's markers move in grid steps
instead of eighths of an inch (`wp_rulerbar_drag.snap`). View, zoom
and grid are saved in the config file (view=, zoom=, grid=, gridsize=).
The View menu sits after Edit on every GUI port; on the ST its title
went in between Edit and Tools in the hand-built tree, every object
from Tools on renumbered, because the AES finds a title's box by index.

## Columns (M19)

A section can be set in newspaper columns: `wp_section.columns` (0 or
1: one) and `col_gap` (0: half an inch). `wp_section_column_twips` is
then one column's width -- the text less the gaps, shared out -- so
every paragraph wraps to it with no other change to layout. Page
marking (paginate.c) fills a column, then the next from its top, then
a new page; a page break always starts a new page. Each line records
its column and that column's left edge (`wp_line.column`,
`col_x_twips`); the page printer and page view draw a line that much
to the right, and a printing walk (`wp_line_walk.paper`) starts each
column at the top of the page. The plain view ignores both and shows
the columns one after another, at a column's width -- which is also
all DOS's text screen can do. A footnote goes at the foot of the
column it is met in, its height kept clear in that column alone.
Frames are placed on the page, not in a column. A column break is a
paragraph's `page_break_before` set to `WP_BREAK_COLUMN` (a page break
is `WP_BREAK_PAGE`): the paragraph starts the next column, or past the
last a new page; RTF writes it as Word's `\column` before the paragraph
and reads `\column` anywhere, ending the paragraph there. Columns are
not balanced at a section's end -- every section starts a page, and
Word balances only above a continuous break, which this model has not.

Found while checking columns on target (2026-11-12): the ST and the
Amiga laid text out with their screen fonts, which GEM and Topaz size to
the system font rather than to points, so 10-point text got about 6-7
points of line height, a page held too much, and the ST's PostScript
printed small. Fixed by paper metrics (T19.5, below).

## Paper sizes (M19)

A section's paper is its page width and height; engine/include/paper.h
only names sizes and says what kind each is (sheet, envelope, card,
disc), matched either way round, so a page from any file finds its
name. Page view draws a disc label's edge and hole (WP_DISC_TWIPS, the
41 mm clear centre) as guides -- never on paper. Tools > Envelope adds
the envelope as section 0 by journaled edits and a section split; the
split now remembers the section's page setup and its undo gives it
back, so the letter is not left envelope-sized. The envelope's page and
its address block's paragraph styles are journaled too, in the same
undo step (`wp_edit_set_section`, WP_OP_SET_SECTION, which keeps the
setup before and after; `wp_edit_set_pstyle`, WP_OP_SET_PSTYLE), so
Redo brings the envelope back whole. Page Setup (paper, margins),
Format > Columns and the header and footer go through
`wp_edit_set_section` as well: each is one undo step.

## Paper metrics (M19)

Layout measures text as it will print, on every graphics screen
(retroplat's papermetrics.h; `metrics=paper`, the default, or
`metrics=screen` in the config file). With the mode on, a backend
answers plat_measure_text and plat_font_metrics_get as the nearest of
the twelve standard PostScript text faces -- Times, Helvetica, Courier,
each roman, italic, bold and bold italic, chosen by the face's name,
else its family -- from their published widths (Adobe's Core 14
metrics, generated from the URW metric clones by retroplat's
tools/gen_papermetrics.py: numbers only, about 5 KB), with a line of 1.2
em. Its own fonts then only draw, each word at its printed place: the
plain view, page view and paper all have the same line breaks and page
breaks, and a page holds what it will print. DOS's text screen measures
in cells and ignores the mode.

The cost is the era's WYSIWYG trade: where a screen's glyphs are wider
or narrower than the type they stand for (the ST's system font), words
sit a little apart or close together in the plain view; in page view a
face too big for its line greeks -- judged by the drawing face's own
size, asked with paper metrics off. GDOS printing measures the same way
as the screen, so its printout matches what was laid out. The
outline-font display tier planned for the bigger machines would replace
the drawing with real glyphs and keep these measures.

RTF: `\colsN` and `\colsxN`, document-wide for the first section and
after `\sectd` for the others; `\sectd` resets to one column. Known
gaps: columns are not balanced at a section's end, there is no column
break, and the ruler shows one column.

## Footnotes (M19)

A footnote is two things in the model, both existing kinds with one
field each (engine/include/notes.h). The REFERENCE is a run whose
character format names the note (`wp_char_style.note`, in the
padding it replaced): raised, its text the note's number. The NOTE is
one or more paragraphs with `wp_paragraph.note` set, kept after the
paragraph that refers to it, the first starting with a run of its own
that names the note too -- its number in the note. A split copies
`note`, so Enter in a note continues it.

A note's lines are WP_LINE_NOTE (paginate.c), and where one goes
depends on what is being drawn. On SCREEN it is an ordinary line in the
flow, right under the paragraph citing it, in its smaller type: a
screen page is only as tall as its text, so its foot is no place on it,
and placing notes there (as frames are) drew them over later pages
wherever a page ended short. On PAPER (`wp_line_walk.paper`, set by the
page printer) it is at its page's foot and takes no room: marking pages
collects the notes met on each page, keeps their height free of text,
and when the page closes stacks them up from the foot in the order met,
each line's `page_y_twips` its place. Page marking and page numbers are
the paper's on screen too. A note is never split across pages and never
moves its reference on: one met when its page is nearly full -- its
paragraph's lines already placed -- stays on that page and may cover
the last of them. Known gap. A note takes the face of the paragraph
citing it, not its style's (the document's default, which a document's
own text may not use).

Numbers are text, set by `wp_notes_renumber` before every layout
(`wp_pageview_relayout`): references in reading order, 1 up; each
note's own mark the same; a note no reference names shows "*". The
digits are rewritten in place where the width is the same, so a run
keeps the span Undo finds it by. Text typed beside a reference never
takes its format (edit.c, `unreference`): it would name the note and
be renumbered away; a caret inside a reference types after it.

Insert Footnote (`wp_notes_insert`) is made of journaled edits -- the
reference, a split after the paragraph and its notes, the mark and a
space -- so Undo takes it back. Raised and lowered text is opened at
two thirds of its size (`wp_cstyle_font_open`) and drawn off the
line's baseline (`wp_run_baseline_twips`, layout.h): raised by half its
own ascent, lowered by a third. Every run on a line shares one
baseline, the tallest run's ascent below the text's top.

RTF: Word's form, `{\super\chftn}{\footnote\pard\plain {\super\chftn}
...\par}` at the reference, the note's paragraphs written there and not
in the main flow. Read back, `\chftn` makes a reference and the
`\footnote` group's text -- plain, its paragraph breaks spaces -- a note
paragraph after the paragraph that refers to it. Known gaps: a pasted
reference names the same note as the one copied; a note's own
formatting is not read from RTF.

## Mail merge (M18)

A merge field is text, «Name» in guillemets: no new run kind, no new
paragraph kind, so it edits, copies, undoes and wraps as text does, and
every target can show and type it (« and » are in the Atari set, Mac
Roman and Latin-1). engine/include/merge.h: `wp_merge_next_field` finds
them (a name is 1..64 bytes on one line); RTF writes each as Word's
`{\field{\*\fldinst MERGEFIELD Name}{\fldrslt «Name»}}` (a name with a
space quoted) and reads Word's back as its shown result, the same text;
Atari Works' fields import as «Company» (the database file they named is
not kept).

The data (`wp_merge_data_read`) is a text file: field names on the
first line, a record a line, split by tabs, semicolons or commas --
whichever the first line has most -- a cell in double quotes where it
holds one of those or a line break ("" a quote inside); CR, LF or CRLF;
a byte-order mark skipped, blank lines skipped, a short row's missing
cells empty. UTF-8 as it is, anything else the machine's own set
(plat_native_to_utf8). Names match ignoring ASCII case and the spaces
round them.

`wp_merge_document` merges in place: the template's sections repeated
once a record (a section starts a page), records 2.. appended first and
record 1 filled into the template last, so every picture, style, frame
and table row is shared, never copied. A field with no column stays.
File > Mail Merge (actions.c) asks for the data through the machine's
own file picker (`wp_app_ctx.pick_path`) and hands the result over as a
new, unsaved document with no file -- Save asks, and the template on
disk is never written over. Tools > Insert Field types «Name».

Show the data (`platform/common/mergeview.c`, M40 T40.10) fills one
record into the document on the screen with `wp_merge_apply` and takes it
out with `wp_merge_restore`; `wp_merge_map` keeps the caret and the
selection with their text. While a record is in, nothing may change, save
or keep the document: every way in puts the names back first, and
`mergeview.h` lists them. The recovery copy is written from the names and
the record shown again. Nothing is marked changed by looking.

Labels (`wp_merge_labels`): the first section's paragraphs are one
label; the section becomes a table, `across` labels a row, every label
the column's width over `across` and every row exactly the text
height over `down` (`wp_table_row.height`, RTF's `\trrh`: positive at
least, negative exactly), a record a label, the last row filled out
with empty labels; the page's margins are the sheet's. A row's height
is applied where rows are laid out (paginate.c), walked
(`wp_line_walk_next`) and measured (`wp_table_row_extent`), so screens,
the page printer and PostScript keep the pitch. File > Mail Merge asks
Letters or Labels, and for labels a named sheet or "across x down" in
the status line.

Label sheets (`labels.h`, M19 T19.8): the common Avery sheets, Letter
and A4, as the maker's template gives them -- the first label's corner,
the label's size, the pitch across and down, the count each way.
`wp_label_sheet_apply` sets a section's paper and margins so the text
column is exactly `across` pitches wide and `down` tall, starting half
the space between two labels left of the first; the cell gap it answers
(passed to `wp_merge_labels`) is that half plus `WP_LABEL_INSET`, so
each label's text sits a twelfth of an inch in from its own edges. A
merge data set with no fields and N records makes N copies of the label
as it is, which is how a document with no fields fills a sheet.

Printed a record at a time ("Letters, printed one at a time"):
`wp_merge_apply` fills one record into the document itself, keeping
each run's own text, and `wp_merge_restore` puts it back and winds the
string pool back (`wp_strpool_truncate`) -- a long list never has the
whole merged document in memory, nor grows the pool. actions.c sets a
merge-print state and runs File > Print as ever (its choices once);
each print path then makes a copy a record: a character printer one
after another down the open port, PostScript as one job (psdev.h's
`wp_ps_begin` / `wp_ps_document` / `wp_ps_end`, pages numbered through
the job), GDOS and the gateway a job a copy.

## Images (M15)

An image is a **paragraph-level, fixed-size, non-flowing block** -- not
a run-level inline object. `wp_paragraph.kind` (`wp_para_kind`) is `0`
(`WP_PARA_TEXT`) for every paragraph that existed before this
milestone and every paragraph any pre-M15 code path still creates --
that zero-init default is what keeps every unmodified format
importer/exporter, and every backend that hasn't been taught about
`WP_PARA_IMAGE`, correctly inert. When `kind == WP_PARA_IMAGE`, the
paragraph's `runs`/`run_count` stay at their zero-init values and
`image` names an entry in `wp_document.images` instead.

`wp_document.images` is a fourth append-only side table, mirroring
`cstyles`/`pstyles` exactly: 1.5x growth, index 0 reserved as the
sentinel, never compacted (an entry stays registered even after the
last paragraph referencing it is undone -- undo only ever needs to
remove/re-add the *paragraph*, never the descriptor). Unlike style
tables there is no `_find_or_add` -- two images with byte-identical
descriptor fields are still distinct content (the same photo inserted
twice deliberately), so de-duplication isn't worth the complexity.

`wp_image_desc` is deliberately small and always resident (unlike a
`wp_run`'s text, which lives in the string pool): `width_px`/
`height_px` (the real decoded bitmap size), `display_width_twips`/
`display_height_twips` (the layout box size -- computed by the
*inserting backend* from `width_px` via its own twips<->px ratio, the
same division of labor `plat_font_metrics_get`'s callers already have;
the engine itself never computes this), a `palette[16][3]` of up to 16
RGB entries plus `palette_count`, and two `wp_span` pool refs:
`blob_path` (the native path to a disk-cached file holding the actual
packed 4-bit pixel bytes) and `source_name` (the original filename/
caption, optional). **Pixel bytes themselves are never held in memory
by the document model** -- only `blob_path` names where to stream them
from at render time, the same "descriptor + read-on-demand, never load
the whole thing" precedent `services/spell/spell.c` already set for a
large dictionary. `blob_path` offset 0/length 0 means no pixel cache
exists at all -- DOS is the one backend that legitimately leaves this
unset (T15.6: it has no addressable graphics to paint pixels into at
all, so it never reads a cache file back, only the two integer
dimensions and `source_name` for its bracketed text marker).

Undo reuses `WP_OP_SPLIT_PARA`/`WP_OP_MERGE_PARA`'s own trick of
stashing a handle in the 16-bit `style_before` field rather than
growing `wp_op`: `WP_OP_INSERT_IMAGE` carries the just-registered
`wp_image` handle there. There is no separate "delete image" op kind --
undoing an insert is a self-contained inverse (remove the image
paragraph, re-merge the split), the same shape `WP_OP_SPLIT_PARA`'s own
undo already has. Because the images table is never compacted, redoing
the insert afterward can safely reuse the original handle rather than
re-registering a new descriptor.

**Consumers that must be paragraph-kind-aware**: `wp_paragraph_relayout`
(`engine/src/linebreak.c`) branches on `kind` before doing anything
else -- an image paragraph gets exactly one line, sized straight from
the descriptor's own display box, with `tokenize()` never invoked and
`content_width_twips` unused (no text-wrap-around-image in this
milestone). `wp_line_next_fragment`/`wp_justify_space_extra_twips`
(`engine/src/justify.c`) both guard on `kind == WP_PARA_IMAGE` and
return immediately (nothing to fragment, nothing to justify) --
guarded once in the shared primitive rather than trusting every
per-backend paint loop to remember it independently. See
`docs/layout.md`'s own paragraph-kind section for the full layout-side
picture. `engine/src/paginate.c` needed **zero changes** -- it only
ever reads a line's already-computed `height_twips` when deciding page
breaks, and an image paragraph's single line has one like any other.

