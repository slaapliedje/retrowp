# Printer output (`format_prn`)

What File > Print sends to a machine's own printer port when it prints
there rather than on the gateway's printer: the ST's `PRN:` (GEMDOS
handle 3, the Centronics port), the Amiga's `PRT:` (printer.device and
the writer's Printer preferences), DOS's `PRN`. `engine/src/format_prn.c`
makes it, from the document model like every other format, and it is
export-only -- nothing reads a printout back.

The other way to print, the gateway's printer, sends the document's RTF
to the gateway, which prints its PDF (`OFFLOAD_PRINT`,
docs/formats/offload-protocol.md). That one keeps fonts and styles; this
one is what a character printer can do on its own.

## Pitch and pages

A character printer prints a fixed pitch: `cpi` characters to the inch
across and `lpi` lines to the inch down -- 10 and 6, a dot-matrix
printer's power-on defaults, unless a caller says otherwise. Each
section's paper and margins are turned into that grid, rounding to the
nearest column or line:

- the text column is `(page_width - margin_left - margin_right) * cpi /
  1440` columns (at most 255), printed after `margin_left * cpi / 1440`
  spaces;
- a page is `page_height * lpi / 1440` lines: the top margin's lines,
  then the text lines, then the bottom margin's. Margins that leave no
  room keep one text line.

Every page ends with a form feed (0x0C), the last one too, so the printer
ejects it; nothing pads the bottom margin out with blank lines unless a
footer has to be printed there. A section begins a new page, as RTF's
`\sbkpage` does. A paragraph with "page break before" begins one too,
unless it is already at the top of a page.

Lines end CR LF for a printer (`crlf`), LF otherwise. Trailing spaces are
never sent.

## Paragraphs

- **Wrapping** is at spaces, greedily. A word longer than the line is cut
  at the line's end. Spaces at the start of a continuation line are
  dropped.
- **Indents**: left, right and first-line, each rounded to whole columns.
- **Alignment**: centre and right pad the line on the left; justify widens
  the gaps between words to fill the line, the extra spread evenly with
  the earlier gaps taking the remainder, never on a paragraph's last line.
  A line holding a tab is left as it is, since its columns are the tabs'.
- **Tabs**: every stop is treated as a left stop at its column, measured
  from the text column's left edge as the ruler measures it; past the last
  stop, or with none, every half inch. A tab past the line's end breaks
  the line.
- **Spacing**: space before and after, and the line spacing's extra below
  each line, are added up in twips and printed as whole blank lines when
  they reach one. So double spacing prints a blank line after every line,
  and 1.5 alternates single and double -- a line printer cannot move half
  a line. Spacing that falls at the top of a page is dropped, as a word
  processor drops a paragraph's space before there.
- **Pictures** print as `[Picture]`.
- **Character styles** -- bold, italic, underline -- go out in the
  driver's own codes (below); the plain driver prints none. Fonts and sizes
  are not printed: the printout is a fixed-pitch grid by design.

## Drivers

`wp_prn_options.driver` says what the printer understands. Every driver
lays out the same grid -- the same lines, wrapping and pages -- and differs
only in what it sends around the text:

| Driver | Document | Page | Bold / italic / underline | Two-sided |
|---|---|---|---|---|
| Plain | nothing | form feed | none | no |
| Epson ESC/P | `ESC @`, `ESC 2` (1/6"), `ESC P` (10 cpi) | `ESC C n` page length when the paper changes; form feed | `ESC E`/`F`, `ESC 4`/`5`, `ESC - 1`/`0` | no |
| HP PCL 5 | `ESC E`, `ESC &l nS` (0 off, 1 long, 2 short edge), `ESC &l0L`, `ESC &l6D`, `ESC (10U` (PC-8, matching code page 437), `ESC (s0p10h0s0b3T` (Courier, 10 cpi) | paper size `ESC &l nA` (Letter 2, Legal 3, A4 26, A5 25, Executive 1) and orientation when they change, `ESC &l0E`; form feed; `ESC E` at the end | `ESC (s3B`/`0B`, `ESC (s1S`/`0S`, `ESC &d0D`/`@` | yes |
| Amiga printer.device | `ESC #1`, `ESC [0w`, `ESC [1z` | form feed | `ESC [1m`/`22m`, `ESC [3m`/`23m`, `ESC [4m`/`24m` | no |
| PostScript | a prolog defining Courier, -Bold, -Oblique, -BoldOblique re-encoded ISO Latin-1, and `setpagedevice` for two-sided | `%%Page:`, `PageSize` when the paper changes, `showpage` | the Courier face; underline drawn as a rule | yes |

Styles change only where the text's style does, and are back to none by
each line's end, so a blank line or the margin never carries one. PCL's
left margin is a quarter inch less than the document's, since PCL measures
from its logical page, a quarter inch in. PostScript places each line
itself -- the left margin and the line's row in points, Courier at the size
whose advance is the pitch (12 pt at 10 cpi), its baseline three quarters
down the line -- and is always Latin-1 (`codepage` is ignored there),
with Greek in Symbol (below, "Greek").
The Amiga driver's codes are printer.device's own: the Printer preferences
turn them into whichever printer the writer chose there.

Which driver is used is the shell's: the Amiga always sends printer.device
codes; the ST and DOS let the writer choose in File > Print, kept in the
config file as `printer=plain|epson|pcl|postscript` and
`duplex=off|long|short` (`wp_config_save_printer` rewrites just those
lines).

An ST with GDOS loaded has a third way, not this format at all:
`printer=gdos` draws each page on GDOS's printer workstation (device 21)
with real fonts, through `platform/common/pageprint.c` -- the document
laid out again with the printer's own metrics (retroplat's
`atari_metrics_printer`), each line drawn where that layout puts it, the
header and footer by the same `|` and `#` rules as below.

## PostScript that matches the screen

Since 2026-11-11 File > Print's PostScript is not this format's grid
either: `platform/common/psdev.c` hands the same page printer a device of
its own (`devout.h`: the shared drawing -- page printer, borders and
table rules, drawings -- goes to the platform, or for a bound gc to a
table of operations), which writes PostScript where GDOS draws pixels.
So the page is the screen's layout: its line breaks, tables, borders and
shading (a real grey), frames, drawings as paths and pictures as
dithered `imagemask` bands. Coordinates are tenths of a point from the
paper's top left.

Each word is set in the standard face its style names -- Times for a
roman family or a Times/serif name, Courier for a modern one, else
Helvetica; bold and italic -- at the size whose ascent-to-descent (about
1.12 em) is the height of the font the layout used, and stretched or
narrowed to the width this machine measured. Whatever the machine's own
fonts, then, a word sits exactly where the screen put it; on a plain-TOS
ST, whose system font is broad, the print is correspondingly airy.

The prolog is language level 1: the faces re-encoded to Latin-1 (built
from StandardEncoding where a printer lacks `ISOLatin1Encoding`), with
curly quotes, dashes, the ellipsis, bullet, daggers, trademark, œ/Œ,
per mille and the fi/fl ligatures in its empty 0x80-0x8F; the paper size
and two-sided printing are asked of `setpagedevice` only where there is
one. A character outside those takes `utf8_ascii_fallback`'s nearest
plain one -- except Greek, which is set in the printer's Symbol face
(below, "Greek").

`format_prn`'s own PostScript driver (above) is kept: it is the grid
form, for a caller that wants text in a fixed pitch.

## Borders

A paragraph's border prints in the grid, as a word processor printed one
on a dot-matrix printer: its left and right rules a column clear of the
text on every line (`border_space` adds columns between), its top and
bottom rules as lines of their own. Where the printer takes code page
437 -- plain text and Epson on the ST and DOS, and PCL, whose PC-8 set
is the same -- they are box-drawing characters (single, double, and full
blocks for thick); elsewhere, the Amiga's Latin-1 and PostScript's
Courier, `+ - |`, with `=` for double and `#` for thick. Shading is not
printed, and the blank lines of spacing inside a box of several
paragraphs carry no side rules. A rule with no room left of the text
(an unindented paragraph) is left out rather than printed over it.

## Tables

A table row is laid out in the grid: each cell's paragraphs at the
cell's own width in columns (its edges from the row's shape, less a
column for its rule and the gap each side), into that cell's columns of
up to 64 shared lines, then printed a line at a time with a rule at
every cell edge, and a rule line above each row (`┌─┬─┐` over the
first, `├─┼─┤` between rows) and below the table (`└─┴─┘`) -- code page
437's box drawing where the printer takes it, else `+ - |`. A row with
no cell borders prints its cells in their columns without rules. A row
that does not fit the rest of the page starts the next one. First cut:
spacing inside a cell is not printed, a cell longer than 64 lines is
cut, and a cell's shading is not printed. The line buffers are taken
only for a document with a table: 64 lines of 256 columns, twice.

## Drawings

PostScript prints a drawing (docs/document-model.md, "Drawings") as
paths at its size: room for it in whole lines on one page (the next,
where it does not fit), a `gsave` with the box's top-left made the
origin in tenths of a point and y flipped, each polygon filled
(`eofill`) and each line stroked in its colour, `grestore`. Centred and
right-aligned drawings keep their place. The text printers print
"[Picture]".

## Frames

A frame (docs/document-model.md, "Frames") is not placed: its
paragraphs print where they come in the text, at the column's full
width, with their borders as any paragraph's. Placing frames in the
grid is a later task.

## Headers and footers

A section's header prints on the middle line of the top margin and its
footer on the middle line of the bottom margin, in the text column. They
follow the same rule as everywhere else (docmodel.h): `|` splits the line
into parts -- one part is centred, two go left and right, three left,
centre and right, any further `|` belonging to the third -- and `#` is the
page number. Pages are numbered through the whole document. A margin with
no lines in it has no room, and its header or footer is not printed.

## Characters

The document's text is UTF-8; a printer takes bytes in its own character
set, given as `codepage` in codepage.h's numbers:

- **437** on the ST and DOS. An Epson-compatible printer's default set is
  the PC's, and the ST's own character set largely follows it.
- **1252** on the Amiga, whose printer.device takes ISO 8859-1. The bytes
  0x80-0x9F, where 1252 puts the euro and typographic quotes, are never
  sent: 8859-1 reads them as control codes (0x9B is CSI, an escape
  sequence's start).
- **0**, plain 7-bit ASCII.

A character the code page cannot hold is printed as the nearest ASCII:
typographic quotes as `'` and `"`, dashes and minus as `-`, bullets as
`*`, non-breaking and typographic spaces as a space, an ellipsis as `...`;
a soft hyphen is dropped. Anything else, and any malformed UTF-8, prints
as `?`. Each character is one column, after this mapping, which is why the
mapping happens before the line is laid out.

### Greek

Since 2026-11-28 a Greek letter the code page lacks prints through the
printer's own Greek set rather than as `?` (437 has a few Greek letters,
α ß Γ π Σ σ µ τ Φ Θ Ω δ among them, and those are sent as 437 with no
switch). Greek travels as a style bit (`PRN_A_GREEK`) beside the byte,
so the switch in and out is made where the text changes, like bold:

| driver | into Greek | out |
|---|---|---|
| Epson | `ESC ( t 3 0 3 29 7` once a document (table 3 := ISO 8859-7, Latin/Greek), then `ESC t 3` | `ESC t 1` |
| PCL | `ESC (12N` (ISO 8859-7) | `ESC (10U` |
| PostScript (grid) | the Symbol face, `FG`/`FGI` (oblique) | the Courier face |

The bytes are ISO 8859-7's for Epson and PCL, worked out in `encode_cp`
(its Greek is Unicode's block less 0x2D0, but for four places) rather than
held as a table: the 1MB Mega STE's smoke had no 256 bytes to spare. An
Epson printer must have the table -- ESC/P2 models list it, some only in
certain markets; an old 9-pin one ignores the assignment and prints its
437 bytes. PostScript uses `ps_greek.h`: every PostScript printer has
Symbol, whose A-Z/a-z are the Greek alphabet; Symbol has no accents, so
the tonos and dialytika are Courier's own, shown over the letter's cell
(the tonos raised over a dialytika), each Greek letter centred in its
cell, and bold Greek shown twice 0.4 pt apart, Symbol having one weight.
Plain text and the Amiga's printer.device have no Greek set: `?`.

### Cyrillic

Since 2026-12-02 Cyrillic the code page lacks prints through the printer's
Cyrillic set, travelling as its own style bit (`PRN_A_CYR`):

| driver | into Cyrillic | out |
|---|---|---|
| Epson | `ESC ( t 3 0 2 14 0` once a document (table 2 := PC866), then `ESC t 2` | `ESC t 1` |
| PCL | `ESC (10N` (ISO 8859-5) | `ESC (10U` |
| PostScript (grid) | `/WPCyrG`, `FC`/`FCI` (oblique) | the Courier face |

Epson's ESC/P 2 Reference lists PC866 (Russian) as table 14 0 and no ISO
8859-5; tables 0-3 can each be assigned, and 2 is free while no
user-defined characters are used, so Greek keeps 3. PCL's bytes are ISO
8859-5's, Unicode's block less 0x360 but for four places, worked out in
`encode_cp` as Greek's are. Ґ ґ, in neither set, print as Г г. PostScript
has no Cyrillic face, so the grid uses `ps_script.h`'s Type 3 font,
re-encoded 128 higher as `/WPCyrG` so no letter's byte is a space, tab or
bracket to the layout, at 0.78 of Courier's size (its capitals are 0.72 em
to Courier's 0.56) and centred in the cell. A letter the shape of a Latin
one is Courier's; Ё Й Ў and the like are the base letter with `/WPCyr`'s
accent over the cell, which accent kept in the cell's spare style bits
(`PRN_A_OVER`). № is drawn too. Plain text and the Amiga's printer.device
have no Cyrillic set: a Latin-shaped letter as itself, the rest `?`.

The page-printing PostScript (`psdev.c`, above) does the same in
proportional type: a word with Greek in it is an array of strings, each
with its face (Symbol or its oblique, `FGI`, for Greek) and a kind --
shown, shown bold (filled and stroked), or an accent centred over the
letter before or set before a capital (the Greek tonos) -- measured
whole and stretched to the screen's width (the prolog's `SW`, `SH`, `TM`,
`DTM`). Checked by rendering with Ghostscript (`build/test_pageprint_greek.ps`
and `build/test_format_prn_greek.ps`, written by the host tests).

## Memory

The printout is never held whole. It is sent to the caller's write
function a line or less at a time, so it can go straight to the printer
port; the export keeps one paragraph's printer bytes (three a source byte
at most) and a few lines of working space, all on the heap rather than the
stack, which on the Amiga is 4 KB.

### Japanese

M27 T27.6. A wide character is two cells: in PostScript a Type 3 glyph
(`engine/src/ps_wide.c`), as big as two cells and the line allow; on an
Epson `ESC * 39` graphics, 24 pins, exactly two cells of dots (24-pin
ESC/P 2 printers; a 9-pin has no such mode); in PCL raster at 100 dpi (150
from 15 cpi) between a cursor push and pop, then two spaces. The other
drivers, and headers and footers, print "??". The ideographic space is two
spaces. Lines break by `cjkbreak.c`.
