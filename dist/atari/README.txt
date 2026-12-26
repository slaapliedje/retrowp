RetroWP for Atari ST
====================

RETROWP.PRG is a plain TOS executable. You supply the TOS ROM image
(real hardware doesn't need one) -- EmuTOS (free, GPL) works fine and
is what this build was tested against: https://emutos.sourceforge.io/

Quickest way to try it, with Hatari (https://hatari.tuxfamily.org/):

  1. Put RETROWP.PRG in an empty folder, e.g. ~/atari_disk/
  2. hatari --tos /path/to/etos512k.img --harddrive ~/atari_disk \
            --auto RETROWP.PRG

That boots straight into the app with the folder mounted as drive C:.
Without --auto, it just boots to the GEM desktop -- double-click
RETROWP.PRG on drive C: instead.

What it does
------------
Fonts, sizes, bold/italic/underline/outline, superscript and subscript;
styles you name, and style sheets to share them; type macros; footnotes
and margin notes; a table of contents and an index; find and replace,
Go to Page; several documents open at once; multi-level undo.
Page View shows the page as it will print, with zoom and a layout grid;
pictures are selected, moved and sized there with the mouse, and lines,
boxes and ovals drawn.
Newspaper columns, tables, borders and shading, frames, pictures stacked
over each other, drawings, and the bundled clipart (Tools > Insert
Clipart reads the CLIPART folder beside the program: keep it there).
Paper sizes, booklets, envelopes, CD/DVD labels and label
sheets; mail merge into letters, labels or straight to the printer.
English and the Western European languages, Greek, Russian, Ukrainian,
Belarusian and Japanese, with keyboards for each.
RTF in and out; opens Atari Works (.STW) and WordStar; Markdown and
plain text. Printing in PostScript, Epson, PCL or plain text,
and through GDOS (SpeedoGDOS, NVDI) in its fonts.

Japanese needs the files WPCJK.FNT (its characters), WPSKK.DIC (kana to
Kanji) and WPJIS.TBL (older Japanese files) beside RETROWP.PRG.
Nothing else reads them: leave them out if you don't write Japanese.

The spelling checker on the machine reads a dictionary file
(C:\WPSPELL.DIC); the source repo holds only a small sample one, so
for real checking use the offload gateway's large dictionary.

Notes:
- Runs in any screen mode of 80 columns or more: ST Medium
  (640x200, 4 colours), ST High (640x400, mono), the TT's and Falcon's
  modes up to true colour. Everything is drawn through the VDI, so a
  graphics card's VDI works too: seen on an ATW800/2 at 1024x768 in
  256 colours under xVDI (in Hatari; not yet on a real card). 1 MB on
  plain TOS is the baseline.
- Ctrl+Q quits cleanly. F1 opens help. Atari Works' keys by default;
  see docs/keymaps.md in the source repo for the other schemes
  (vi, Emacs, WordStar, WordPerfect, MS Word, Final Writer).
- Advanced features (grammar, large-dictionary spelling,
  thesaurus, chat, translation, Word .docx, ODT, PDF)
  need a separate offload gateway process reachable over a real or
  emulated serial link -- not required to try basic editing.
