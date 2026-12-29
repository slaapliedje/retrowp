# PDF Export (M7 T7.3)

`offload/gateway/odt_gateway.py` also answers `OFFLOAD_CONVERT_EXPORT`
for `format_id = FORMAT_PDF (2)` -- PDF generation lives in the same
gateway process as ODT conversion (`docs/formats/odt.md`), not a fourth
standalone executable, since it's reached through the exact same
`CONVERT_EXPORT` op, just a different `format_id`. **Export-only**: there
is no `format_id` for "import a PDF" (`docs/formats/offload-protocol.md`
explains why -- PDF has no general, reliable text-reconstruction
guarantee).

In the application, Save to a `.pdf` name is the shared file flow's
(`platform/common/actions.c`): an export, not a save -- the document stays
modified and keeps its own name, since the program cannot read the result
back. Every target has it, through its own `ensure_offload()`.

## Why this is a genuinely different job from ODT

ODT (and RTF) only need to carry already-tagged structured text -- a
`<text:p>`/`{...}` boundary and some attributes, with word-wrap and
pagination left to whatever eventually displays or prints it. PDF has no
such deferral: a PDF *is* a fixed, already-laid-out page description.
Producing one means this gateway has to do its own real text layout --
word-wrap, pagination, and explicit per-line/per-run positioning in a
content stream -- work ODT conversion (T7.2) never needed. That's the
whole reason T7.3 was scoped and built separately from T7.2 rather than
as a quick extension of it (`docs/milestones.md`'s M7 entry says the
same thing).

## Design

- **Page**: the document's own, from the RTF header's `\paperw`/`\paperh`
  and `\margl`/`\margr`/`\margt`/`\margb` (`rtf_page_setup`; the engine's
  exporter writes them from the first section since 2026-11-02). A file
  that names no page gets US Letter with one-inch margins, RTF's own
  default. A4 comes out as a 595.3&times;841.9 pt MediaBox.
- **Line spacing and tab stops** follow the engine's rules (docs/layout.md):
  `\sl`/`\slmult` scale or floor the leading; a `\tab` goes to the next
  `\tx` stop (right, centre and decimal stops placed once the line's
  text is known), or the next half inch; the text after a tab starts a
  text object of its own at the stop.
- **Headers and footers**: the RTF's first `\header` and `\footer`
  (`rtf_sections`) are drawn in the top and bottom margin of every page,
  in the format of their first letter (12 pt when it has none), where
  `\headery`/`\footery` say or in the margin's middle, parts
  left/centre/right as the engine keeps them, `#` replaced by the page
  number.
- **Compressed**: page content streams and embedded font files are
  `/FlateDecode`, which is what keeps a real document inside one 64 KB
  link frame.
- **Fonts, two tiers (T13.3)**: 4 logical style slots (regular/bold/
  italic/bolditalic), selected per run from its bold/italic flags, each
  independently backed by whichever tier is actually available on this
  gateway host:
  - **Tier 0** (always available, zero dependencies): the 4 standard
    Type1 Helvetica variants -- no embedding, every PDF viewer has these
    built in ("the standard 14 fonts").
  - **Tier 1** (`_pdf_tier1_slot_info`, `_pdf_show`, `ttf_embed.py`):
    Liberation Sans Regular/Bold/Italic/BoldItalic (and Serif and Mono,
    below) embedded, from a handful of real Arch/Debian/Fedora install
    paths, cut down to the glyphs the document draws. Liberation Sans is
    metrically compatible with Helvetica by design (Red Hat's own stated
    goal for the family) -- `'A'` advance 667 in both -- so a document
    lays out the same on either tier. Gated **per style slot
    independently**: the face's file missing on this host, or the slot
    never used (embedding an unused font is pure byte waste), falls that
    ONE slot back to Tier 0.

    Since M24 T24.3 (2026-11-27) a Tier-1 face goes in as a **Type0 font
    with `/Encoding /Identity-H` over a CIDFontType2**: page text names
    glyphs by their two-byte number in the whole face, so it reaches
    every character the face has -- Greek, and the quotes and dashes Word
    types -- rather than the 224 a one-byte encoding can. The subset
    numbers the kept glyphs afresh and the font's `/CIDToGIDMap` stream
    says where each went; `/W` gives each drawn glyph's width; a
    `/ToUnicode` CMap per font maps each glyph back to its character, for
    copying and searching. A character the face lacks prints as `?` (and
    is measured as one). `Tw` acts on the one-byte code 32 alone, so a
    justified line's extra space is a `TJ` adjustment after each space.

    `ttf_embed.py` reads and subsets the face with the standard library
    (head, hhea, maxp, hmtx, cmap formats 4 and 12, loca, glyf, OS/2,
    post; the hinting programs are kept): the gateway's Pi has the
    Liberation fonts but not `fonttools`, which Tier 1 needed until then,
    so every Pi PDF was Tier 0. Checked against `fonttools` on every
    Liberation face: the same cmap, advances, metrics, and outlines in
    the subset. The PDFs shrank too, the Greek Word fixture from 59 KB to
    26 KB, a page of English from 51 KB to 19 KB (fonttools' subset kept
    all of ASCII and its own extra tables).
  - **Three families** (since 2026-11-04), each with those four style
    slots: Sans, Serif and Mono -- Helvetica, Times and Courier in Tier 0,
    Liberation Sans, Serif and Mono (their metric twins) in Tier 1. A run's
    family comes from its RTF font entry (`\froman` is Serif, `\fmodern`
    Mono) or, for `\fnil`, from its face's name (`font_family_guess`,
    the engine's `wp_font_family_guess` word for word); everything else,
    the default face included, is Sans. That is as many faces as a PDF
    has built in: a document's Garamond sets in Times, its Arial in
    Helvetica. The Sans slots are declared on every PDF as before; a
    Serif or Mono slot only when some text uses it. Times's widths come
    from the same bundled AFMs, all four (its italics are their own
    designs, unlike Helvetica's obliques); Courier's are 600 throughout.
- **Glyph widths are REAL data for both tiers**, not approximated:
  Tier 0 uses Adobe AFM data extracted from `matplotlib`'s bundled
  `pdfcorefonts/Helvetica*.afm` (the actual Adobe Core 14 metrics)
  during development, covering ASCII 32-126 (verified that Helvetica-
  Oblique/-BoldOblique share the exact same widths as their upright
  counterparts, so only 2 width tables are needed for 4 variants).
  Tier 1 reads real advance widths straight out of the loaded font's own
  `hmtx` table (scaled to a 1000-unit em) for the full WinAnsi range,
  32-255 -- a strictly wider real-data range than Tier 0's, since
  there's no AFM-style table to be limited by. A slot still on Tier 0
  keeps Tier 0's ASCII-only real data plus its single average-width
  fallback outside that range, same as before.
- **Word wrap** (`_pdf_build_items`/`_pdf_wrap_paragraph`): tokenizes each
  paragraph into word/space items merged across run boundaries (so a
  word split by a style change never breaks mid-word -- the same
  property `engine/src/linebreak.c` guarantees on the engine side,
  reimplemented here since this gateway does its own independent layout
  pass, not a reuse of the engine's), then greedily packs items into
  lines. An overlong single word wider than the column overflows its
  line rather than breaking mid-word, matching `docs/layout.md`'s
  documented allowance for the engine's own line breaker.
- **Alignment**: left/right/center are direct positioning. **Justify**
  redistributes slack via the PDF `Tw` (word-spacing) operator, computed
  as `(column_width - natural_line_width) / space_count` and applied
  uniformly to every space character shown on that line via `Tj`,
  regardless of which run it came from -- simpler and more robust than
  computing per-word positions by hand, and correct precisely because
  the SAME real AFM widths were used to decide `natural_line_width` in
  the first place. The last line of a justified paragraph is left-
  aligned, not stretched -- standard typographic convention (a single
  short last line stretched to full width reads as a mistake, not a
  feature).
- **Underline/strikethrough**: PDF has no native text-decoration
  attribute for either, so both are drawn manually as a thin stroked
  line under (or through) the run's text, positioned using the SAME
  per-run x-position bookkeeping the layout pass already computes from
  the real AFM widths -- not a separate approximation that could drift
  from where the text itself actually renders.
- **Superscript/subscript**: uses PDF's `Ts` (text rise) operator
  directly -- exactly what it's for. The run's font size is also scaled
  down (0.65&times;) for BOTH width measurement and the `Tf` size, so
  wrapping decisions and rendered appearance never disagree about how
  wide superscript/subscript text is. The rise/scale values are
  reasonable typographic defaults, not a claim of matching any specific
  font's real, published super/subscript metrics (Helvetica has none).
- **Pagination**: tracks vertical position; when the next line wouldn't
  fit above the bottom margin, starts a new `/Page` object with its own
  content stream.
- **No `/Widths` array** declared on a Tier-0 font object -- deliberately:
  every real PDF viewer already knows the standard 14 fonts' built-in
  metrics, which is exactly why this module bothered to use the SAME
  real AFM widths for its own layout (the two are meant to agree without
  this file needing to assert it via an explicit array). A Tier-1
  embedded font DOES declare a real `/Widths` array (required for a
  non-standard font) plus a `/FontDescriptor` with real ascent/descent/
  cap-height/bbox/italic-angle, all read from the same loaded font.

## Verification

Automated (`host/tests/test_convert.c::test_convert_pdf_export_via_gateway`,
part of `make test`): builds a small document, exports to RTF, ships it
through the real `offload_client.c` API with `format_id=FORMAT_PDF`, and
checks the result is a genuine PDF (magic bytes, a real `/Type /Page`
object present); `test_convert_pdf_export_uses_the_document_page` checks
an A4 document's MediaBox and the compression. `engine/src/offload_client.c`
caps a single response at `OFFLOAD_MAX_RESPONSE_PAYLOAD` (65000 bytes since
2026-11-02 -- one wire frame, less what a 16-bit DOS heap can hand out;
it was 32768, raised from an original 4096 once an earlier, larger
fixture actually hit it during development -- `offload_submit` returned `WP_RANGE`, not a
gateway bug) -- a real constraint of the current transport. This is a
general transport limit, not a PDF-specific one -- any op returning bulk
data over this link is bounded the same way today. T13.3's font
embedding made this cap concretely relevant again: an EMBEDDED font (a
real TrueType subset is several KB even for a handful of glyphs) can
push a small document's PDF past 32768 bytes if every style slot in it
were embedded regardless of use, which is exactly why embedding is
scoped to slots the document actually draws with (see "Fonts, two
tiers" above) -- confirmed directly during development: the fixture
below stayed under the cap once unused slots correctly fell back to
Tier 0's zero-cost standard fonts.

Manual, real-tool verification (done during development for the
properties the automated test's size constraint can't exercise):
- **Multi-page pagination**: 40 short paragraphs, generated directly
  (not through the 32768-byte-capped wire protocol) via
  `paragraphs_to_pdf_bytes()`, produced a real 3-page PDF; `pdftotext`
  confirmed all 40 paragraphs present and in order across the page
  breaks.
- **Visual correctness**: a fixture mixing centered bold title text,
  justified body text with an inline bold run and italic colored run
  (word-wrapped across multiple lines, verified by eye that inter-word
  spacing visibly stretches on justified lines but NOT on a paragraph's
  last line), and a right-aligned closing line -- rendered with
  `pdftoppm` and inspected as an image. Underline, strikethrough, and
  superscript/subscript (`E=mc²`, `H₂O`) were verified the same way
  against a fixture built through the real C engine's
  `format_rtf_export()` (via a throwaway C tool linking the already-
  built engine objects, not a hand-written RTF string) -- confirming the
  positioning bookkeeping agrees with real rendering, not just with
  itself.
- **Real-world tool compatibility**: every test PDF was opened with
  `pdfinfo` (structure/page count) and `pdftotext -layout` (text
  extraction, line order) from `poppler-utils` -- a real, independent
  PDF implementation, not this project's own code checking its own
  output.
- **Font embedding (T13.3)**: verified with `pdffonts` (from
  `poppler-utils`) against a real fixture mixing a Tier-1 slot (bold, in
  this case) with unused slots -- confirmed the used slot shows up
  `emb yes uni yes` (real embedded TrueType, real ToUnicode) while the
  three unused slots correctly stay Tier 0 (`emb no`, zero embedding
  cost for a font nothing draws with). `pdftotext` against a real,
  multi-line, word-wrapped, justified paragraph confirmed full and
  correct text extraction through the embedded font and its `/ToUnicode`
  CMap -- not just visual rendering. Also verified the graceful Tier-0
  fallback path (with `fonttools` simulated missing) produces byte-for-
  byte the same small, zero-embedding PDF this module always produced
  before T13.3. (Tier 1 no longer uses fonttools; see Tier 1 above.)
- **Greek (M24 T24.3)**: the T24.1 Word fixture and a mixed page
  (justified Greek, bold, italic, Serif, Mono, underline, curly quotes,
  dashes, the euro) rendered by poppler (`pdftoppm`) and Ghostscript,
  extracted by `pdftotext` with every character right, `qpdf --check`
  clean, `pdffonts` showing each used face `CID TrueType Identity-H emb
  yes uni yes`. The Pi (Python 3.13, no fonttools) makes the same PDF
  byte for byte as the development host. Host tests
  `convert_pdf_sets_greek` (three Greek letters are three glyphs in the
  font's `/W`, not one `?`) and `convert_greek_header_keeps_no_fallbacks`
  both fail on the gateway before this change.

## Known gaps

- **No images or tables** -- text-only layout of the same attribute
  subset `docs/formats/rtf.md` documents, plus the page, sections and
  headers/footers above. The document model has pictures (M15), but the
  RTF this gateway reads drops `\pict`, so a picture is left out of the
  PDF rather than drawn; drawing one means decoding the RTF's DIB here.
  The same PDF is what File > Print prints on the gateway's printer
  (`OFFLOAD_PRINT`, docs/formats/offload-protocol.md), so it shares the
  gap.
- **Tier 0 stops at Windows-1252.** A slot whose Liberation face is
  missing on the host sets Latin-1 and 1252's quotes and dashes in the
  built-in face (their widths approximated past ASCII -- see the
  width-table note above), and anything else, Greek included, as `?`.
  Tier 1 sets whatever the face has, at its real widths. Neither falls
  back to another face for a character its own lacks (CJK is `?`).
- **No font embedding tiering beyond Tier 0/Tier 1** -- e.g. no option to
  force Tier 0 even when Tier 1 is available, no support for embedding
  any font family beyond Liberation Sans (there is no document-level
  font-family concept anywhere in this pipeline to select from, see
  above).
- **UI wiring: done (M7 T7.4).** File Save in `platform/atari/
  app_shell.c` now recognizes `.PDF` via the same extension-sniffing
  dispatch as `.RTF`/`.ODT` -- see `docs/atari-platform.md`'s "ODT + PDF
  wired into the UI" section, including
  `ci_atari_convert_serial.sh`'s real-RS-232 verification that a
  CONVERT_EXPORT(PDF) request/response actually survives the real
  serial link this target would use, not just TCP loopback.
