# Atari Works (`.STW`)

**Status: mapped (2026-11-11); importer in progress (M17).** The map
below was read off the 263-document corpus, and a research walker that
follows it extracts every document's text word-for-word identical to its
`.TXT` (256 of 262 scored; the rest are differences in the `.TXT`s
themselves -- see "The map, scored"). The first-read notes after it are
kept as the record of where this started.

## Why this format

Atari Works (1992) is the integrated word processor / database /
spreadsheet Atari shipped for the ST, TT and Falcon. It is the closest
thing the Atari line got to an office suite, and it is the usability bar
this project set itself: *as usable as Atari Works, but reading and
writing formats the rest of the world still uses.*

The Amiga never got an equivalent at all, which is part of why the
document model is platform-independent — one importer here serves every
backend.

It is also the natural companion to the WordStar reader
([wordstar.md](wordstar.md)): both are vintage-native formats holding
documents that exist today and cannot currently be opened at all.

## The specimens — this format has a Rosetta Stone

`~/Documents/Atari/atariworks-specimens/` (5.5MB, 848 files), recovered
from the Atari HQ Archive #1 ISO:

- `Documents/Atari/patton/word/{STW,RTF,Text}/` — Atari's own legal
  department's files, **263 documents present in ALL THREE formats.**
- `Documents/Atari/Legal/STWorks/` — a further set of `.STW` files.

**That triple is the whole reason this format is tractable.** For 263 real
documents the correct output is already known, in RTF — which this project
already imports and exports — and in plain text. An importer can be scored
against a corpus rather than against a model of the format.

Compare `wordstar.md`'s honest admission: its fixtures "encode the format
as documented, so they test the parser against the model, not the model
against reality." Here that gap can be closed from day one, and it should
be: build the RTF/TXT comparison harness BEFORE the parser.

## The map

All numbers are big-endian, as on the 68000 that wrote them. Offsets
are into the file.

| Offset | Content |
| --- | --- |
| 0 | `"10"` or `"11"` -- two versions, about half the corpus each |
| 2..33 | words: window geometry (x, y, w, h) and similar; not needed to read |
| 34..81 | six reals: paper width, paper height, left, right, top, bottom margin, inches. Version 11: IEEE doubles. Version 10: an IEEE single in the first four bytes of each eight, **four times** the inches |
| 82 (0x52) | the header's text, 72 bytes, NUL-ended |
| 154 (0x9a) | the header's look: the face's 32-byte name, then its id, size and effects as a paragraph record's, and the line's distance from the top of the paper in inches (a double; a single in version 10) |
| 200 (0xc8) | the footer's text, 72 bytes |
| 272 (0x110) | the footer's look, as the header's, its distance from the bottom |
| 318 (0x13e) | the info block, words: 26, flags, 1, **pages**, **paragraphs** (one record each), **lines**, **objects**, ?, ... |
| 368 (0x170) | the line table: one 16-byte entry per line (offset in its paragraph, width, height, ...): a layout cache, not needed to read |
| then | the paragraph records, `records` of them |
| then | a word (the line count: one past the last record's first line), the last record's carried tabs and fields |
| then | `objects` objects |
| then | the body |
| then | the font table, to the end of the file |

**Header and footer** text marks its fields with `#`: `#C` and `#R`
start its centre and right parts (before them, the left), `#P` or `#p`
is the page number, `#D` the date (RetroWP's own mark too), `#L` something Atari Works' own RTF
export writes as nothing. Present exactly where the `.RTF` has a
`\header` or `\footer`, in all 263. RetroWP's own form is the same idea
-- parts between `|`, `#` the page number, `#D` the date -- so they map
straight across, each part in the line's one look.

**Paragraph records**, one a paragraph, in order. Each starts with a
word -- the paragraph's first line, as an index into the line table --
then that record's tab
stops (one word each), then its merge-field descriptors (54 bytes each),
then 30 bytes: left indent, first-line indent, right edge, *the next
record's tab count*, a format word, font id, size, three words, the
paragraph's text length, *the next record's field count*, three words.
The two counts for a record are carried in the record before it -- the
first record has none -- which is why no record can be read on its own.
Indents, the right edge (measured from the left margin) and tab stops
are in 1/91.4 inch: 640 of them span seven inches, 15.75 twips each.
The format word's high byte: low nibble the alignment (1 left, 2 right,
4 centre, 8 justified), high nibble the line spacing.

**Merge-field descriptors**: 8 bytes, the database file (14 bytes, e.g.
`LABELS.STD`), the field (32 bytes). The body holds a 0x01 where each
field goes, in the order the descriptors appear; Atari Works' own text
export writes `LABELS.STD:Company` there.

**Objects** are 176-byte headers: a word, a kind byte, byte 3
(below), position and size, a 32-byte name (`BOX_LOGO.GEM`) and the
original path (`D:\GEM\FUJ_LOGO\BOX_LOGO.GEM`). Kind 5 is a GEM metafile and kind 6 a GEM IMG; both are followed by a
32-bit length and that many bytes -- the whole metafile, but only the
IMG's 16-byte header, its pixels left in the external file. Kinds 1 to 4
are the shapes Atari Works draws itself, the header alone: 1 a line, 2 an
oval, 3 a box, 4 a rounded box. Byte 3 is then the line's width in pixels,
1, 3, 5 or 7 -- the four there are; there is no fill. A width or height of
n spans n - 1 units, and a line that rises to the right has a negative
height, its y the lower end. (Sampled by drawing each in 1.207,
2027-01-01. Until then kind 3 was read as an ellipse, kinds 2 and 4 as
boxes, and every line a pixel wide.)

The kind's 0x80 is Hide Picture: Atari Works shows a grey box with the
name in it instead (seen by hiding one in 1.207 and comparing the files).
Eleven of the corpus's 40 named pictures are hidden. They are read as
hidden pictures, which print.

**Where an object goes.** Its header's words 2..6 are x (signed, from
the left margin), y (32 bits, signed), width and height, all in the
same 1/91.4 inch. y runs down the whole document in the line table's
own measure: the line table gives every line's height (word 5), and a
line whose flag word (word 1) has bit 0 starts a page -- the count of
those is the info block's page count, and the heights add up to its
word 12, in all 265 files. Pictures copied onto each page of a letter
land within a few units of the same place on each, measured so.
RetroWP places an object after the last paragraph to end above it, in
a frame that far below it (`WP_FRAME_Y_PARA`), so it stays by its text
whatever the machine's fonts do to the lines; where that paragraph
began on an earlier page, from its own page's top margin instead.
An imported file has a name and 0 or 1 in byte 3. Many "pictures" in the corpus are
lettering -- GEM text (`v_ftext`, `v_justified`, rotated by
`vst_rotation`) -- read since T17.4 as drawing text (docs/document-
model.md, "Drawings"): AFFIDAVT's letterhead reads "DEVELOPMENT
LICENSEE AFFIDAVIT", white on its black bar, OFFER's game list its
titles and prices. The GEM font id (`vst_font`: Speedo ids such as
5003) is not mapped to a face; dingbat check boxes show as letters.

**The body** is text in the Atari character set: 0x0a ends a
paragraph, 0x09 is a tab, 0x01 a merge field, and 0x00 begins an 8-byte
style change -- 00, font id, size in points, GEM text effects (1 bold,
8 underline; italic comes from an italic face), 00. It ends with a lone
00 where the font table's first entry starts.

**The font table**: 36-byte entries, 00, id, the face's name (Speedo
names: `Humanist 521 Bold`, `Bitstream Charter`), NUL-padded with
leftovers. Every id the document uses is named here, in all 265 files.

## The map, scored

The research walker (`host/tools/stw/`) scored against the `.TXT`s by
words, since Atari Works' text export wraps lines at the screen:
256 of 262 identical. Of the six: two label sheets differ only where the
`.TXT` wraps inside a long run of fields; JPEG where it breaks a long
underline; JAG_MEM3 by two words around a tab; JAG_FAQ and JOB_DESC's
`.TXT`s are a different revision of the document. Page geometry matches
the `.RTF`'s `\paperw`/`\marg*` in all 263 that have one; alignment
matches the `.RTF`'s `\q*` (allowing for the walker's rough pairing of
paragraphs). All 47 `Legal/STWorks` files walk clean.

## What was first known about the format

From a first read of `ADAR.STW` (52,320 bytes) — verified against its own
`.TXT`, not assumed:

| Offset | Content |
| --- | --- |
| 0 | Magic `"11"` (`0x3131`), presumably a version marker |
| 2..33 | Unidentified. Word-sized fields, several plausibly counts/offsets |
| 34 | `8.0` — text area width, inches |
| 42 | `10.6` — text area height, inches |
| 50 | `1.0` — margin, inches |
| 58 | `1.0` — margin, inches |
| 66 | `0.75` — margin, inches |
| 74 | `0.75` — margin, inches |

Page geometry is stored as **big-endian IEEE-754 doubles**. Two things
follow. It is a 68k format through and through, so it matches this
project's own "big-endian is canonical on disk" rule (CLAUDE.md) rather
than fighting it. And the values map straight onto `wp_section`'s
`page_width` / `page_height` / `margin_*`, once converted from inches to
twips (× 1440).

Body text in that specimen begins at byte 19,529, after a large prelude
that is presumably font, style and formatting tables. The prose there
matches the `.TXT` version exactly, which is what confirms these really
are the same document.

## Known unknowns

Stated rather than glossed, per this project's habit:

- The ~19KB prelude is entirely unmapped. Style runs, fonts and tabs are
  in there somewhere.
- Nothing is known yet about character styling, paragraph alignment,
  tabs, headers/footers or page breaks.
- `"11"` is assumed to be a version. Other Atari Works versions may
  differ, and only one has been examined.
- Atari Works also produced spreadsheets (`.STS`). Out of scope: this
  project is a word processor. Its databases are read for mail merge
  ("Databases", below).
- Whether `.STW` from the Legal/ set differs from the patton/word set has
  not been checked.

## Databases (`.STD`)

Mapped 2026-12-27 from files made for it in Atari Works 1.207 under
Hatari, one of every kind of field in every way it can be shown, and
checked against its own screen (`engine/src/format_std.c`). Only version
`10` could be made; a `11` file's numbers are read as IEEE's, as a `11`
document's are, untested.

| Offset | What |
|---|---|
| 0 | the version, `10` or `11` |
| 319 (0x13f) | how many fields, a byte |
| 322 (0x142) | how many records, 32 bits; the last is always empty |
| 414 (0x19e) | the fields, then the cells, a record after a record |

A **field** is a byte 0x10, its decimal places, 32 bits of flags, eight
bytes of size and place, the lengths of its name and its formula (a byte
each), then the two. Flags:

| Bits | |
|---|---|
| 0x01, 0x02, 0x04, 0x08, 0x10 | text, number, date, time, computed |
| 0x20, 0x80 | set left, right |
| 0x0800 | commas |
| 0x1000, 0x2000, 0x4000, 0x8000, 0x10000 | general, fixed, currency, percent, scientific |
| 0x40000, 0x80000, 0x100000, 0x20000 | short, medium, long date; with its day |

A **cell** is its size in bytes, itself counted, then 4 for an empty one
or 1 for a value: a text's length in 32 bits, the text after it; a date in
days, 1 January 1900 the first; a time in minutes; a number, or a computed
field's result, as eight bytes -- in version 10 a sign, eight bits of
exponent and 55 of mantissa (0.1m x 2^(e-128)), of which the documents'
"singles" are the first half.

## Suggested order of work

1. Extract text-only from `.STW` and diff against the matching `.TXT`
   across all 263 triples. A pass rate over that corpus is the gate.
2. Map the prelude by diffing specimens that differ in one known way.
3. Add styling, scored against the matching `.RTF`.
4. Page geometry into `wp_section` — the one part already understood.

Export is explicitly not a goal until import is solid, and the same
staging WordStar used applies: a manuscript that opens imperfectly is
worth immeasurably more than one that will not open.
