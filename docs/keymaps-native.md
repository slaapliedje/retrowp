# Native key layouts: each port starts in its own machine's word processor

Status, 2026-11-30: steps 1 to 4 of "Order of work" are built (DOS starts in
WordStar; the modeless scheme is table-driven; the Atari starts in Atari
Works' keys and the Amiga in Final Writer's, each with its mouse units:
the tables and their gaps are in [keymaps.md](keymaps.md)). The rest is
plan.

The user's direction: a port's default keys are the ones its own platform's
word processor used, so RetroWP feels at home there.

| Port | Default layout | Today |
|---|---|---|
| Atari (GEM) | Atari Works | `atariworks` (since 2026-11-30) |
| Amiga (MUI) | Final Writer | `finalwriter` (since 2026-11-30) |
| Mac (Toolbox) | ClarisWorks, the later classic-Mac versions | `vim` |
| IIGS (planned) | AppleWorks GS | -- |
| DOS (text mode) | WordStar | `wordstar` (since 2026-11-29) |
| Unix terminal (AMIX, ASV, Linux) | WordPerfect | `wordperfect` (since 2026-12-04; F3 Help, Alt+= the menus, Esc then a key for Alt) |

The 8-bit Apple II is not a target. `keymap=` in RETROWP.CFG keeps choosing
any layout (`wp_config.keymap_set`, as the Atari's default uses today).

As M10 did for WordStar, WordPerfect, Emacs and Word, every binding comes
from the program's own manual, cited, and every gap is filled by the
platform's own convention and *labelled as convention*. The manuals themselves
are kept out of git: they are Atari's, SoftWood's and Claris's.

## One modeless scheme, four tables

Atari Works, Final Writer, ClarisWorks and AppleWorks GS are all modeless GUI
word processors: typing inserts, typing over a selection replaces it,
Backspace and Delete delete, the mouse selects. That machinery already exists
in the `msword` scheme (`engine/src/msword.c`): selection by Shift+motion, typing
replaces it, undo and redo. What differs between them is *which key does
what*: the cursor motions and the command shortcuts.

So there is one modeless engine scheme driven by a per-layout binding table
(key + modifiers -> motion, edit or action: `wp_ml_layout` in
`engine/include/msword.h`), rather than four copies of `msword.c`. Each table is data, host-tested against its manual's
table, the same way the existing schemes are tested. Mouse conventions
(double-click word, Shift+double-click line, and so on) are the shell's, from
the same table, since the engine does not see the mouse.

## Atari Works (Atari ST/STE/TT/Falcon)

Source: *AtariWorks User's Manual*, Atari Corp. 1993 (program 1988-91
Soh-Logik), from atarimania. Page references are the manual's own (chapter-page).

From the manual:
- **Modifier:** Control for every shortcut; Alternate has no word-processor
  role.
- **File:** ^N New, ^O Open, Shift^O Import, ^S Save, Shift^S Save As, ^W
  Close, Shift^P Page Setup, ^P Print (2-1 to 2-8). Quit has no key.
- **Edit:** the Undo key, ^X Cut, ^C Copy, ^V Paste, ^A Select All (3-4 to
  3-8). ^C also cancels printing, Find and Replace in progress.
- **Search:** ^F Find, ^R Replace, ^G Go to page, ^J Spelling, Shift^J Thesaurus
  (3-9 to 3-28). RetroWP: Go to page is Edit > Go to Page... on every keymap,
  and Insert Image and Dictate, ^G and ^D elsewhere, are Shift^G and Shift^V
  here. ^D, Draw Pattern, has no counterpart and is left unbound.
- **Style:** ^H Fonts, ^L Normal, ^B Bold, ^I Italic, ^U Underline, ^E
  Outline (3-12, 3-13). Superscript and subscript have no keys. RetroWP has
  Atari Works' Style menu on every machine (gap analysis step 4): Plain Text
  (^L here), Bold, Italic, Underline, Outline (^E, M30 T30.3), Superscript,
  Subscript, then Size, Font and Type Macros.
- **Format:** ^K Copy Format (3-24). Alignment and line spacing have no keys.
  RetroWP: ^K is Define Style... and ^Y (Paste Format) is Style...; Format >
  Delete Style... is Delete Format, and Format > Line Spacing... takes any
  multiple or an at-least height.
- **Keyboard only:** ^T swap the two characters before the cursor, ^M merge the
  selected paragraphs, Shift^C capitalise, Shift^U upper case, Shift^L lower case,
  Shift^D insert date, Shift^T insert time (3-4, 3-27). RetroWP: Edit > Insert
  Date and Insert Time, from retroplat's plat_clock_now.
- **F1-F10 and Shift+F1-F10:** the user's font/size/style macros 1-20 (3-14).
  RetroWP: type macros (platform/common/typemacro.h, M30 T30.1), the Format
  menu's Type Macros... on every keymap; under this one F1 is no longer Help
  (the Help key is) and on DOS and Unix F10 no longer lights the menu bar (Alt does).
- **Mouse:** drag selects (auto-scrolls past the edge); double-click a word,
  Shift+double-click a line, Control+double-click a paragraph, and a drag after
  any of them extends by that unit (3-5, 3-6).
- **Deleting:** Backspace deletes left and joins a paragraph to the one above;
  Delete deletes right; either deletes a selection; typing replaces a selection
  (3-6, 3-7, 3-10).
- **Modes:** no overtype mode (3-4).

**Not in the manual, to fill from ST convention (labelled so):** all cursor keys
beyond "the cursor keys" (Shift and Control arrows, Clr Home, start and end of
line or document), Shift+arrow selection, Shift+click to extend, the Help and
Insert keys. The spreadsheet's Clr Home and Control+arrows (5-6, 5-21) are
the nearest Atari Works evidence.

**Conflict with RetroWP today:** ^A here is Select All, ^H is Fonts, ^L is
Normal, ^K is Copy Format and ^Y Paste Format; check each against
`g_wp_actions`' shortcuts before binding.

## Final Writer (Amiga)

Sources: the *Final Writer* User Manual (SoftWood 1993, release 1) and the
Release 3 addendum (scans, archive.org), plus typed copies of the Release 2
and Release 4 manuals from their docs disks, and (2026-12-05) the user's own
printed Release 4 manual (SoftWood 1995, 418 pages, scanned), whose
Appendix A (cursor keys) and Appendix B (keyboard shortcuts) agree with
everything below. Nothing for Final Writer 5 or 97 (which shipped an older
manual with addenda). **Release 4 is the baseline:** the latest documented.

From the manual:
- **Cursor (the same table in R1 and R4, App. A):**
  - Ctrl+Left/Right: by word. Ctrl+Up/Down: by line start.
  - Alt+Left/Right: by sentence. Alt+Up/Down: by paragraph.
  - Ctrl+Alt+Left/Right: start or end of line. Ctrl+Alt+Up/Down: start or end
    of document.
  - Shift with any of these selects, or deselects text already selected.
- **No Page Up or Page Down key.** Pages change from the page number icon
  (click next, Shift+click previous, Alt+click last, Alt+Shift+click first).
- **Mouse:** double-click word (with its space); triple-click sentence and
  quadruple-click paragraph (R3 on); Shift+click extends (R3 on); a drag
  after a multi-click extends by that unit; drag-and-drop move (a preference in
  R4).
- **Deleting:** Backspace deletes left or the selection; typing replaces a
  selection. Del is never documented as forward delete (the manual's only
  description reads the same as Backspace); no delete-word key.
- **Right-Amiga shortcuts (R4 menus, read from its screenshots):**
  - Project: N New, O Open, S Save, W Save As, P Print, Q Quit.
  - Edit: Z Undo, X Cut, C Copy, V Paste, D Clear, A Select All, 0/1 Copy and
    Paste Ruler.
  - View: G Go To Page. (The printed Appendix B gives T, which is Type's
    key; the View menu's own screenshot on 6-5 shows G: a misprint.)
  - Layout: T Type, `.` Paragraph, L Page Break; the insert and update items
    on digits 3 5 7 8 4 6 9.
  - Graphics: 2 Import, J Bring to Front, K Send to Back.
  - Tools: F Find, R Replace, [ Speller, ] Thesaurus.
- **Not bound, for want of the command in RetroWP:** Copy and Paste Ruler
  (0, 1), Go To Page (G), the insert and update date, time, page number and
  merge field items (digits), Bring to Front and Send to Back (J, K).
- **Styles have no keys in R4** (it has no Text menu; bold, italic and
  underline are strip buttons). In R1, Right-Amiga+B was *Normal* and +I was
  *StrikeThru*. A modern Amiga user expects RA+B/I/U bold, italic and
  underline; R4 leaves them free, so binding them is convention, labelled so.
- **Alt+letter is a dead key for accents** (App. E): never bind Alt+letter.
- **Function keys:** unassigned by default (the user binds them); Esc closes
  palettes. Help key and keypad: not mentioned.
- **Modes:** no overtype mode.

## ClarisWorks (classic Mac)

Sources: the AppleWorks 5 Mac User's Manual (1998) and the ClarisWorks 4.0
User's Guide (electronic edition) for the mouse and typing; **the key tables
only from Claris's Quick Reference cards for ClarisWorks 2.0 (1993) and 3.0
(1994)**. The v4/v5 key lists live in the onscreen Help, inside installers not
yet unpacked. Treat the Command keys as v2/v3 until a v4/v5 Help file or card
confirms them.

From the sources:
- **Cursor:** Option+Left/Right word, Command+Left/Right line start/end,
  Option+Up/Down paragraph, Command+Up/Down document start/end (v2). Page
  Up/Down scroll one screen. Home and End are not documented for text.
- **Selecting:** Shift+Up/Down, Shift+Option+Up/Down (to paragraph end),
  Shift+Command+Up/Down (to document end), Command+A. Mouse: double-click word,
  triple-click line, quadruple-click paragraph, Shift+click extends,
  Command+Option+click moves the selection there.
- **Deleting:** Delete deletes left, forward delete deletes right, Clear clears.
- **Command keys (v2/v3):**
  - File: N New, O Open, W Close, S Save, Shift S Save As, P Print, Q Quit.
  - Edit: Z Undo, X Cut, C Copy, V Paste, F Find/Change, E Find Again, = spell
    check, Shift Z Thesaurus.
  - Style: B Bold, I Italic, U Underline, T Plain.
  - Alignment: [ left, \\ centre, ] right, Shift \\ justify.
  - View: ; invisibles, Shift P Page View.
- **Function keys:** F1-F4 Undo, Cut, Copy, Paste. Help or Command+? opens Help.
- **Typing:** Shift+Return line break, Option+Space non-breaking space, Enter
  page break.

## AppleWorks GS (Apple IIGS, for the planned port)

Sources: the AppleWorks GS User's Guide, Reference and Quick Reference card
(Claris 1988); the 1.1 update adds no word-processor keys. Open-Apple is
written Cmd.

From the sources:
- **Cursor:** Option+Left/Right word, Cmd+Left/Right line start/end,
  Cmd+Up/Down window (the guide and the card disagree: top/bottom of the window,
  or a windowful), Cmd+1..9 a relative position in the document (1 start, 9 end),
  Cmd+| back to the insertion point. No Home, End or Page keys on the IIGS.
- **Selecting:** double-click word, triple-click line, Shift+click extends,
  Cmd+Y paragraph, Cmd+A all; an arrow cancels a selection. No Shift+arrow
  selection.
- **Deleting:** Delete deletes left or the selection; Control+F deletes right;
  Control+Y deletes to line end; Control+X deletes the line (or to its start,
  sources differ); typing replaces a selection.
- **Cmd keys:**
  - File: N New, O Open, **K Close**, S Save, P Print, Q Quit.
  - Edit: Z Undo, X Cut, C Copy, V Paste, A Select All, [ ] Copy and Paste Ruler.
  - Search: **F Find Again** (Find/Replace has no key), " Spelling.
  - Document: **W Normal View**, R ruler, E Pages, - page break.
  - Size: > larger, < smaller.
  - Style: T Plain, B Bold, I Italic, U Underline, H superscript, L subscript.
- **No function keys, Help key or onscreen help.**

Cmd+F, Cmd+W and Cmd+K differ from later Mac convention. That is the point of a
faithful layout; the IIGS port will follow it.

## WordStar (DOS)

Already built (`engine/src/wordstar.c`, M10, from the WordStar 3.0 Quick
Reference Card and Reference Manual). The work is making it the DOS default.
First check the DOS emulator gate (`host/tools/dos_ci_lib.sh`) for keys that
assume vi.

## Order of work

1. DOS: default to WordStar (smallest; the layout exists).
2. The modeless scheme with binding tables, starting from `msword.c`'s
   machinery; `msword` itself becomes one table.
3. Atari Works table, and the Atari shell's mouse units (Shift+double-click
   line, Control+double-click paragraph). Atari default moves from `msword`
   to it.
4. Final Writer table (Amiga default), with Alt+letter left for accents.
5. ClarisWorks table (Mac default); close the v4/v5 gap first if an unpacked
   ClarisWorks or AppleWorks 5 Help file can be found.
6. AppleWorks GS table, with the IIGS port.

Each step: host tests against the manual's table, then the port's emulator
gate, then the help text and `docs/keymaps.md`.
