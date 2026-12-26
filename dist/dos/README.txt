RetroWP for DOS
===============

RETROWP.EXE is a plain 16-bit real-mode DOS executable (Open Watcom).
No ROM/BIOS image needed -- runs under any DOS emulator or real DOS.

Quickest way to try it, with DOSBox (https://www.dosbox.com/ or
DOSBox Staging):

  1. Put everything from this archive in an empty folder, e.g.
     ~/dos_disk/. RETROWP.HLP (the manual) is looked for at the top of
     C:, so on a real machine copy it to C:\ too.
  2. dosbox
  3. At the DOSBox prompt:
       mount C ~/dos_disk
       C:
       RETROWP.EXE

What it does
------------
Fonts, sizes, bold/italic/underline/outline, superscript and subscript;
styles you name, and style sheets to share them; type macros; footnotes
and margin notes; a table of contents and an index; find and replace,
Go to Page; several documents open at once; multi-level undo.
The screen is a text-mode view, in the machine's own 80x25; Page View and
drawing need the ST, Amiga or Mac version, and what they made is kept.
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
Kanji) and WPJIS.TBL (older Japanese files) at the top of C:.
Nothing else reads them: leave them out if you don't write Japanese.

The spelling checker on the machine reads a dictionary file
(C:\WPSPELL.DIC); the source repo holds only a small sample one, so
for real checking use the offload gateway's large dictionary.

Notes:
- Plain 80x25 text mode -- no graphics mode switch, works on any
  DOSBox machine profile (cga/ega/svga/vga). Hercules mode is a known,
  documented exception (real Hercules text mode uses a different video
  segment this build doesn't target).
- WordStar's keys by default: Ctrl+K Q quits, F1 opens help, Alt and a
  menu's letter opens it. See docs/keymaps.md in the source repo for the
  other schemes (vi, Emacs, WordPerfect, MS Word, Atari Works,
  Final Writer).
- Images are shown as a bracketed text marker ("[image: name WxH]"),
  not real pixels -- DOS text mode has no addressable graphics, this
  is an intentional, documented limitation, not a bug.
- Advanced features (grammar, large-dictionary spelling,
  thesaurus, chat, translation, Word .docx, ODT, PDF)
  need a separate offload gateway process reachable over a real or
  emulated serial link (this build looks for "serial:0:9600") -- not
  required to try basic editing.
