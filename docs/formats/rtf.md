# RTF Import/Export (M5)

`format_rtf` targets classic RTF 1.x (the dialect Word 5.x/6.x, WordPad,
and most retro-era word processors read and write), not modern RTF/OOXML
extensions. Scope is deliberately bounded to what maps cleanly onto the
locked document model (`wp_char_style`/`wp_para_style`) and what a 1MB
target can parse with a fixed-depth state stack and no unbounded
allocation growth per token.

## Supported control words

**Structure**
- `{` / `}` push/pop a formatting-state scope. Bounded stack depth
  (`RTF_MAX_DEPTH` = 64) -- deeper nesting is `WP_RANGE`, not a crash.
- `\*` marks an ignorable destination (e.g. `{\*\generator ...}`): the
  whole group is skipped, its text never reaches the document.
- Any OTHER unrecognized control word is ignored (not an error) per the
  RTF spec's own forward-compatibility rule -- real-world RTF always
  carries control words from newer versions or vendor extensions that
  older readers must tolerate. Only unrecognized *destinations* (always
  `\*`-prefixed in files this importer is expected to handle) are
  skipped wholesale; an unrecognized plain control word's surrounding
  text is still imported.

**Header** -- the file must start `{\rtf1`. `\'hh` bytes decode through
the declared code page (`engine/include/codepage.h`): `\ansi`/`\ansicpg1252`,
`\ansicpg1250` (Central European), `\ansicpg1251` (Cyrillic), `\pc` (437),
`\pca` (850) and `\mac` (Mac Roman). Any other `\ansicpgN` decodes as 1252
rather than refusing the file -- right for every Western writer, and a
modern writer spells anything outside its code page as `\uN` anyway.
(Until 2026-11-02 anything but 1252 was `WP_UNSUPPORTED`.)

**Unicode** -- `\uN` (signed 16-bit, so `\u-3913` is U+F0B7) is the
character; the `\ucN` fallback characters after it (one by default,
scoped to the group, `\uc0` for none -- TextEdit's curly quotes) are
skipped, whether they arrive as literal text or as `\'hh`.

**Destinations recognized and their content NOT imported as document
text**: `\info` (and everything inside it, including
`\title`/`\author` -- see "no title/author capture" gap below),
`\stylesheet`, `\pict`, `\object`, `\footnote`, `\header`, `\footer`,
Word's `\headerl`/`\headerr`/`\headerf` and `\footerl`/`\footerr`/`\footerf`,
list-number text (`\pntext`, `\listtext`, `\pn` -- the number is generated,
not document text), `\filetbl`, `\revtbl`, `\fldinst`, and any `\*`-marked
group -- except a comment (`\*\annotation`, with its `\*\atrfstart`,
`\*\atrfend` and `\*\atnref` ids), which becomes a margin note on
the words it went round (M30 T30.8; docs/document-model.md, "Margin
notes"). Hidden text (`\v`) is not imported either, and `\binN`'s N raw
bytes are stepped over in any destination.

**Character format reset** -- `\plain` returns to the default character
format (not bold, 12 pt, black, visible). Word writes `\pard\plain` before
nearly every paragraph; without it, a size or bold carried on.

**Paragraph additions (2026-11-02)** -- line spacing `\slN` with
`\slmultN` (`\slmult1`: a multiple in 240ths; `\slmult0` or a negative
`\sl`: at least N twips -- `wp_para_style.line_spacing`), and tab stops
`\txN`, each preceded by its kind if not left (`\tqr`, `\tqc`, `\tqdec`;
`\tb` bar tabs are read as left), up to `WP_MAX_TABS` (12), sorted.
`\pard` resets both. Alike paragraphs share one style (find-or-add).

**Page setup** -- `\paperw`/`\paperh` and `\margl`/`\margr`/`\margt`/`\margb`
are the document's page and the section being read's; the section forms
`\pgwsxn`/`\pghsxn`/`\marglsxn`... are that section's alone.

**Tables** -- the model has no table, so a row comes in as one
paragraph of tab-separated cells (`\cell` is a tab, `\row` ends the
paragraph), which the ruler's tab stops can then line up.

**Headers and footers** -- the first `\header` (or `\headerr`) and
`\footer` (or `\footerr`) group in a section become its running lines
(`wp_section.header`/`footer`): a tab is a part break `|`, `\chpgn` or a
`PAGE` field (`{\field{\*\fldinst PAGE}{\fldrslt 1}}`) the page number
`#`, `\chdate` or a `DATE` field the date `#D`, a paragraph end a space. A literal `|` or `#` in a header reads as
`/` or `N`, so it cannot become a part break or a number. Left-page and
first-page variants (`\headerl`, `\headerf`...) are skipped. Export
writes `{\header\pard\plain ...\par}` with the parts on a centre and a
right tab stop, `\chpgn` for `#` and for `#D` a field,
`DATE \\@ "d MMMM yyyy"` in the writer's own style, with today's date as
its result. `#D` is the date only where no letter or digit follows, and a
reader that finds a date with one straight after puts a space between.
Each part's first letter's character format is the part's
(`header_style[3]`/`footer_style[3]`), written after a `\plain` where it
is not the part before's; `\headery` and
`\footery` are its distance from the paper's edge, written only where it
is not the middle of the margin.

**Page breaks** -- `wp_para_style.page_break_before`. `\pagebb` sets it
(until `\pard`); `\page` and `\sect` end the paragraph (unless one just
ended -- Word's `\par\page` adds no empty paragraph) and the next
paragraph gets it, surviving the `\pard` Word puts after them. Export
writes `\pagebb`; `\page` writes nothing more than that.

**Sections** (since 2026-11-04) -- `\sect` ends the paragraph and starts
a section (`wp_document.sections`), which starts a page of its own (the
model's only kind, RTF's default `\sbkpage`). The new section is opened
by the first thing that belongs to it -- a paragraph, its page setup,
its header or footer, `\sectd` -- so two `\sect` in a row are one and a
file that ends on `\sect` has no empty section. It inherits the page and
header and footer of the section before (Word's "same as previous")
until it sets its own; `\sectd` puts its page back to the document's;
an empty `{\header }` says it has none. Export writes, for each section
after the first, `\sect\sectd` and its `\pgwsxn`... and its header and
footer -- an empty one where the section before had one. Layout already
lays each section out at its own column width and starts it on a new
page; the gateway gives each its own PDF page size and header, and its
own ODT master page (docs/formats/odt.md). Header... and Footer... edit
the caret's section and those after it that shared its text.

**Destinations recognized and captured**:
- `\colortbl` -- up to 32 `\redN\greenN\blueN;` entries, referenced later
  by `\cfN`. More than 32 colors is `WP_RANGE`.

**Paragraph formatting** (`wp_para_style`): `\pard` (reset to default),
`\par` (end current paragraph, start a new one), `\ql`/`\qr`/`\qc`/`\qj`
(-> `WP_ALIGN_LEFT`/`RIGHT`/`CENTER`/`JUSTIFY`), `\li`/`\ri`/`\fi`
(indent left/right/first, twips -- `\fi` may be negative), `\sb`/`\sa`
(space before/after, twips).

**Character formatting** (`wp_char_style`): `\b`/`\b0`, `\i`/`\i0`,
`\ul`/`\ulnone`, `\strike`/`\strike0`, `\super`/`\sub`/`\nosupersub` (->
the matching `wp_style_flags` bits), `\fsN` (half-points -> `size_twips =
N*10`), `\cfN` (-> `color_r/g/b` from the color table).

**Text**: literal bytes under the `\ansi`/cp1252 charset (0x00-0x7F pass
through; 0x80-0xFF map via a fixed cp1252-to-UTF-8 table), `\'hh` (hex-
escaped byte, decoded through the same table), `\{` `\\` `\}` (literal
characters), `\tab` (U+0009), `\emdash`/`\endash`/`\lquote`/`\rquote`/
`\ldblquote`/`\rdblquote`/`\bullet` (their Unicode codepoints -- common
enough in real-world RTF to be worth the small fixed lookup).

## Deliberate simplifications (documented, not silent)

- **No title/author capture**, for the identical reason:
  `wp_document.title`/`.author` are also bare `wp_str` offsets with no
  paired length field anywhere in the locked struct, so there is no safe
  way to record how many bytes a stored title/author string occupies.
  Inventing a NUL-termination convention just for these two fields would
  contradict the string pool's own explicit design (`wp_strpool.bytes`
  is documented as "UTF-8, not NUL-terminated internally" -- every other
  piece of text uses an explicit offset+length `wp_span`). `\info` is
  therefore a skipped destination: its `\title`/`\author`
  subgroups are parsed enough to be correctly skipped, not stored.
- **`\line` (soft line break) is treated as a paragraph break**, same as
  `\par`. The document model has no concept of a break *within* a
  paragraph (paragraphs are the atomic block unit -- see
  `docs/document-model.md`), so there is no lossless way to represent
  one. An approximation, not a crash or a dropped character.
- **`\~` (non-breaking space) becomes a regular space**, `\-` (optional
  hyphen) is dropped entirely. Neither concept exists in the document
  model.
- **Fonts** (since 2026-11-04). `\fonttbl` is read: each entry's number,
  name, family (`\froman` `\fswiss` `\fmodern` `\fscript` `\fdecor`, with
  `\ftech` and `\fbidi` as decor) and `\fcharsetN`, grouped or not, with
  `\*\panose` and `\*\falt` inside an entry skipped. `\fN` selects one,
  `\deffN` is the body font and the one `\plain` returns to. A face
  reaches the document's font table (`wp_document.fonts`) only when a
  run first uses it -- Word lists every font it has ever seen. A font's
  `\fcharset` decodes its own `\'hh` bytes (77 Mac Roman, 204 cp1251,
  238 cp1250, 255 cp437; anything else the document's code page), which
  is how a Central European Word file's text in a CE font comes out right.
  `\*\generator RetroWP` says the file is this program's, whose `\f0` is
  the target-default placeholder (Export, below), so it reads back as the
  default face rather than as Helvetica; anyone else's `\f0` Helvetica
  is Helvetica.
- **Highlighting (`\highlight`, `\cb`) is ignored**: no background colour
  in the model yet.

## Export

`format_rtf_export` is the inverse: walks the document emitting
`\pard` per paragraph, one brace-scoped run group per style change
(`{\b\i\fs24 ...text...}`), `\par` between paragraphs, and a minimal
`\fonttbl` of `{\f0\fswiss Helvetica;}` -- a stand-in for the target's default
face, which has no name of its own, and never written in a run -- then
one entry per face some run actually names, numbered by its font id
(`{\f2\fmodern Courier;}`, the run `{\f2\fs24 ...}`), and a
`{\*\generator RetroWP;}` so this program's reader knows the `\f0` for
what it is. `\qc`/`\qr`/`\qj`/`\li`/`\ri`/`\fi`/`\sb`/`\sa`/`\cfN` are
emitted only when they differ from the paragraph/character default, to
keep output reasonably compact. The `\colortbl` is emitted with exactly
the colors actually used, plus the implicit auto-color entry 0.

Round-trip contract: model -> RTF -> model preserves every *supported*
attribute exactly (alignment, indents, spacing, bold/italic/underline/
strike/super/sub, size, color) for documents built entirely from that
supported subset -- the same "byte/attribute-identical for canonical
input" contract `format_txt` already has, not a claim about
arbitrary real-world RTF files (which may use unsupported features on
either side of the round trip).

Verified two ways: (1) `host/tests/test_format_rtf_export.c`'s own
model->RTF->model round-trip, and (2) independently -- exported RTF fed
to `soffice --headless --convert-to txt` (LibreOffice) produced exactly
the expected plain text, including a cp1252 hex-escaped accented
character and an `\emdash`, confirming the output is genuinely
well-formed RTF readable by real-world software, not just self-
consistent with this project's own importer.

Implementation note: `format_rtf_export`'s emission logic (escaping,
color-table lookups, conditional control words) runs through ONE shared
function for both the size-measuring pass and the real write pass
(`rtf_writer` in `format_rtf_export.c`), rather than two independently-
maintained implementations the way `format_txt.c`'s simpler `export_size`
helper does it -- RTF emission has enough real logic that two hand-synced
copies would be a real drift risk. Nothing is written to the caller's
buffer unless the whole document fits, matching `format_rtf.h`'s "nothing
written if too small" contract exactly (tested explicitly with a sentinel-
filled buffer).


## Images (`\pict\dibitmap0`)

An image paragraph exports as a real RTF picture carrying a **Windows
DIB**, not a private destination: the point is that the saved document
stops being RetroWP-only, so any reader that understands `\dibitmap`
shows the picture.

Before this existed, an image paragraph had no runs, the exporter walked
its empty run list, and a document saved and reopened had lost its
pictures with nothing said. M15 built the model, layout, painting and
gateway conversion; no milestone task ever covered persistence.

**Why the caller supplies the bytes.** `wp_image_desc` holds the PATH of
a pixel-cache file, never the pixels (`docs/document-model.md`), and the
engine performs no file I/O (CLAUDE.md rule 1). So
`format_rtf_export_images` takes a `wp_image_source` whose `read` the
caller implements over its own `plat_file_*` seam, and the exporter asks
it for one row at a time. `format_rtf_export` is that call with a NULL
source, and an image then becomes a bracketed `[image: name WxH]`
placeholder -- the same honest marker `platform/dos` draws on a machine
with no pixel graphics. Lossy, but never silent.

A path reference was considered and rejected outright: the cache file is
`C:\WPIMG000.TMP`, counter-suffixed **per session** and reset at
startup, so a saved reference would collide across sessions and show a
*different* document's picture. That is worse than losing it.

**The three DIB details that are easy to get wrong**, each of which
produces a picture no reader will show:

- every field is **little-endian**, unlike everything else this project
  writes to disk -- CLAUDE.md's big-endian rule governs OUR formats, and
  a DIB is a foreign one with its own order;
- a **positive `biHeight` means bottom-up**, so rows are emitted last
  first;
- each row is **padded to a 4-byte boundary**, which the model's packed
  4-bit rows are not.

The palette is written as `RGBQUAD`s -- blue, green, red, zero -- from
the model's RGB triples, with `biClrUsed` set to the real palette count.

**Validated against a real decoder, not just against itself.** The C
tests assert the bytes this project writes, which proves only that they
are what was intended. `host/tools/rtf_dib_check.py` puts the 14-byte
`BITMAPFILEHEADER` back (a `\dibitmap0` payload is exactly a `.bmp`
without one) and opens the result with Pillow. On the 4x2 fixture it
reports `4x2 4bpp mode=P`, index 0 decodes to the palette's first RGB
triple -- proving the BGRA order -- and the row stored last comes back as
the top row, proving the flip.

A picture hidden on the screen (M40 T40.9) has `{\*\rwphide NAME}` before
its `\pict`: RetroWP's own, which any other reader skips and so shows the
picture.

**Import reads `\pict` back**, through `wp_image_sink` — the mirror of
the source, and needed for the same reason: the engine decodes the
picture but may not create the file its `blob_path` has to name. The
caller's `begin` makes a cache file and returns the path it chose (the
Atari shell uses the same counter-suffixed naming as Insert Image, so
reopening a document twice in one session cannot overwrite the first
copy), `write` takes the rows, `end` closes it.

Everything the export does is undone on the way in: the little-endian
fields are read back, a positive `biHeight` means the stored rows are
reversed, and the 4-byte row padding is dropped so the cache file holds
the model's own packed rows. `format_rtf_import` is this with a NULL
sink, and then a picture is skipped exactly as it was before import
understood the destination at all — including, deliberately, not letting
its hex leak into the document as text.

A picture that cannot be read is dropped and the document still imports:
a wrong depth, a compression other than `BI_RGB`, a truncated buffer, a
sink that refuses. A file whose picture this parser cannot handle is
still a file whose text is worth having.

**The round trip is the test that matters**, and it is a byte
comparison: the fixture's pixels go out as a bottom-up padded DIB and
come back as top-down packed rows identical to what went in. That is
also the only test that catches an upside-down image, which is why the
flip was deliberately broken to confirm it fails — and, the first time,
the break made a variable unused, `-Werror` stopped the build, `make
test` never ran the suite, and "no failures" was printed by a suite that
had not executed. A sabotage that does not compile proves nothing.

## A picture's paragraph

A picture is its own paragraph and takes that paragraph's properties
(`\qc` centres it) -- it used to be given the default style. The `\par`
that follows a picture, as Word writes it (`{\pict ...}\par`), ends the
picture's paragraph; it used to end a second, empty one, which every
save and reopen then added another of.

## Drawings (`\pict\wmetafile8`)

A drawing (docs/document-model.md, "Drawings") exports as a Windows
metafile picture, the form Word and the other word processors read:
`{\pict\wmetafile8\picwN\pichN\picwgoalN\pichgoalN hex}`, where
`\picw`/`\pich` are the metafile's size in hundredths of a millimetre
(the RTF rule for a metafile; a bitmap's are pixels) and the goals the
display box in twips. The metafile is written by `drawing_to_wmf`
(engine/src/format_wmf.c) with no placeable header -- RTF gives the
size -- in two counting passes, so the exporter's measure pass and
write pass produce the same bytes without allocating.

Import reads `\wmetafile` pictures with or without a sink: a drawing
lives in the document and needs no file. The size comes from
`\picwgoal`/`\pichgoal`, else `\picw`/`\pich` converted from
hundredths of a millimetre, scaled by `\picscalex`/`\picscaley` (which
now scale a bitmap's size too). A metafile this reader can make no
primitive of is dropped, as an unreadable bitmap is. Which records are
read is in document-model.md.
