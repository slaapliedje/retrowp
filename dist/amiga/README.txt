RetroWP for Amiga
=================

RETROWP is a plain AmigaOS executable. You supply the Kickstart ROM
(real hardware doesn't need one) -- this build was tested against
Kickstart 3.1.

Real requirement, not optional: MUI (Magic User Interface) 3.8 or
later must already be installed on whatever Workbench you boot --
it's a third-party library, not bundled with AmigaOS. Get it from
Aminet (aminet.net/util/libs/mui38usr.lha) or use a Workbench image
that already has it. Note: the stock mui38usr.lha installer script has
a real packaging bug (a missing muipack.lzx) -- if Install-MUI fails
partway through, that's why; you may need to unpack the MUI archives
by hand into LIBS:/CLASSES:.

Quickest way to try it, with amiberry (https://github.com/BlitterStudio/amiberry):

  1. Put RETROWP in your Workbench disk/directory (wherever MUI is
     installed).
  2. amiberry --model A500 -r /path/to/kick31.rom -c 4 -F 8 \
              -s use_gui=no

  3. Once booted to Workbench (or a Shell), run RETROWP.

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
plain text. Printing in PostScript, Epson, PCL or plain text.

Japanese needs the files WPCJK.FNT (its characters), WPSKK.DIC (kana to
Kanji) and WPJIS.TBL (older Japanese files) beside RETROWP.
Nothing else reads them: leave them out if you don't write Japanese.

The spelling checker on the machine reads a dictionary file
(PROGDIR:WPSPELL.DIC, beside the program); the source repo holds only a small sample one, so
for real checking use the offload gateway's large dictionary.

Notes:
- Final Writer's keys by default: Right Amiga+Q quits, Help opens the
  manual. See docs/keymaps.md in the source repo for the other schemes
  (vi, Emacs, WordStar, WordPerfect, MS Word, Atari Works).
- Advanced features (grammar, large-dictionary spelling,
  thesaurus, chat, translation, Word .docx, ODT, PDF)
  need a separate offload gateway process reachable over a real or
  emulated serial link (this build looks for "serial:aux:9600") --
  not required to try basic editing.
