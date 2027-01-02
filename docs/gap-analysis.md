# Gap analysis, December 2026

Taken 2026-12-22, after M36's QL port, to see where RetroWP stands as a
whole rather than milestone by milestone. Three parts, each from the code,
the gates and the docs rather than from memory:

1. **Each machine against each feature** (Appendix A): what is tested on
   that machine, present without a gate, partial or missing.
2. **Atari Works parity** (Appendix B): every item on Atari Works 1.207's
   word-processor menus and dialogs, read from its resource file
   (`WORKCUSA.RSC`), checked against RetroWP's code.
3. **Loose ends** (Appendix C): caveats inside ticked tasks, "not yet" in
   the docs, gates not run since they were last recorded green, decisions
   waiting.

The appendices were written by three read-only survey passes; the summary
and the proposals are checked against the code (below, "Checked").

## Summary

- **The engine and the file formats are the same everywhere.** Open and
  save go through one path (`platform/common/actions.c`) on every machine,
  so a format works on all of them or none. What differs is the screen, the
  printer and the link to the Pi.
- **Most features are tested on the host only.** The character-sheet gate
  is what tests each machine, and it covers RTF, tables, frames and
  drawings, not pictures, footnotes, styles, the index or mail merge.
- **One case loses data:** the text-mode versions (DOS, Unix terminal, QL)
  drop a file's pictures when they open it, so saving it again loses them,
  without a word.
- **Against Atari Works:** of about 65 word-processor features, RetroWP has
  about 24, has 20 in part and lacks 21. The everyday gaps are spelling
  (the ST shows one alert, with no Replace, Ignore or Add), Print's copies
  and page range, Go to page, and the ST's menus, which leave Page Setup,
  Header/Footer and Find to keys or the ruler. RetroWP goes well beyond it
  elsewhere: tables, columns, footnotes, contents and index, frames, Page
  View, the formats, the Pi, other scripts, other machines.
- **The gates were last all recorded green on 2026-10-28.** Since then the
  Unix, DOS-print and QL gates were added and pass; the Atari TOS matrix,
  the Mac ROM matrix, the AFROS gates and gem4xe have no later record.
- **The host suite passes in full,** 954/954 (Pillow is installed, so the
  three image-conversion cases CLAUDE.md expects to fail pass too).

## Checked

Each of these was read in the code before being put here:

- The text shells drop pictures on open: `platform/text/app_shell.c`,
  `do_file_open` passes no picture sink, with the comment "A file's
  pictures are dropped, as always here".
- The Atari Works keys search with whole-word and match-case always off:
  `engine/src/msword.c`, `ms_find` passes `WP_FALSE, WP_FALSE`.
- The Mac starts in vi's keys (`platform/mac/app_shell.c`, at
  `wp_config_load`), where docs/keymaps-native.md plans ClarisWorks'.
- The Amiga shell's fallback message still says Spell Check needs a
  dictionary file, though Spell Check is handled above it.
- **Correction to Appendix C:** the Mac's comments saying it has no
  message box are partly stale. `dialog_mac.c` now builds choice and form
  dialogs at run time, but there is still no `plat_dialog_message` there,
  so Insert Image's failures and the unhandled Tools items only beep. The
  gap is real; a message box built the same way closes it.
- The ^G/^D clash with Atari Works' own keys rests on Appendix B's reading
  of the resource file, not re-checked.

## Proposed milestones, in the order I would take them

1. **Fixes and stale docs (small).** Keep pictures through open and save
   in the text shells (hold the bytes in the image cache unseen); a Mac
   message box; the Amiga's fallback message; Find's whole-word and
   match-case under the Atari Works keys; the stale docs (CLAUDE.md's test
   count, gate date and platform list; the README's "What's planned" and
   backend table; the Atari Works Help node and keymaps.md on Outline and
   the font macros; "not yet on the Pi" notes for things since deployed).
2. **The gates, run and widened.** Run every gate once and record it; add
   ReAction and GadTools to the character-sheet gate; add a picture to a
   gate fixture, since no machine's gate opens one; a print gate beyond
   DOS and the ST's PostScript.
3. **Atari Works parity, everyday (medium).** A real spelling dialog on the
   ST (Replace, Ignore, Next, Add, a user dictionary); Print's copies and
   page range; Go to page and Set Page #; the ST's menus to carry Page
   Setup, Header/Footer and a Search menu; any font size; superscript and
   subscript on the Style menu. Needs your call on the keys below.
4. **Atari Works parity, the rest (larger).** Formatted headers and
   footers; custom line spacing; Copy/Paste Format and Delete Style; date
   and time (a clock in retroplat's seam); more than one open document;
   selecting and moving pictures; drawing tools; Label Setup's grid;
   Preferences; merging from an Atari Works database.
5. **Native keys:** ClarisWorks' on the Mac, Quill's on the QL.
6. **Mac printing without the Pi** (the Printing Manager, drawn by the page
   code as GDOS is on the ST).
7. **The Pi over the network on more machines:** MacTCP, a DOS packet
   driver, MiNTnet in the ST's default build.
8. **Smaller machine gaps:** a text-mode page preview (DOS, Unix, QL);
   Greek and Cyrillic on the QL; a gem4xe gate that opens the sheet.

Already planned and unchanged by this: M33 (old formats both ways, which
Appendix A also finds: WordStar and .STW open but cannot be saved), M34,
M37, M22, M23.

## Decisions for you

- **Atari Works' keys that RetroWP has given other jobs:** decided
  2026-12-23, follow Atari Works: ^G is Go to page, ^D is left unbound,
  Insert Image and Dictate are Shift^G and Shift^V. ^K and ^Y are Copy
  and Paste Format since 2026-12-24, ^Z Select Picture since 2026-12-25.
  Shift^H is Format > Headers... since 2026-12-27. Still unbound:
  Shift^E Export.
- **T36.7:** tick it on sQLux, since MAME cannot hold the sheet?
- **T31.2, T26.1, T24.6:** done but for one run each (Appendix C).
- **A release:** v0.40.0 (2026-12-25) carries the ST, Amiga (MUI), Mac and
  DOS versions, v0.40.1 the Unix package too.
- Still open from before: gemma2:9b as the Pi's translation model; the 4 MB
  ST's string pool; footnotes and frames in the Pi's ODT, Word and PDF.

---

## Appendix A: each machine against each feature


Read-only survey of retrowp and ../retroplat. Paths below are relative to
retrowp unless they start `rp:` (= ../retroplat).

### Gate key (what each one actually checks)

| key | gate | what it exercises |
|---|---|---|
| G-ST | host/tools/ci_atari.sh + ci_atari_matrix.sh (8 TOS images) | SMOKE.PRG selfchecks, host/tools/atari_smoke.c:145-221: menu tree, layout, font, file+clipboard, RTF round trip + spell lookups, WordStar import, thesaurus/grammar/chat request building (no gateway), dialogs/forms, IKBD keys, Help, config (keymaps), recovery, memory budget |
| G-SER | ci_atari_serial.sh | HELLO/CAPS handshake + one thesaurus round trip over emulated RS-232 to mock_gateway |
| G-CNV | ci_atari_convert_serial.sh | ODT and PDF import/export over RS-232 to odt_gateway.py, EmuTOS and TOS 1.04 (atari_convert_smoke.c:103-214) |
| G-AF | ci_afros.sh, ci_afros_redraw.sh | smoke + window redraw under XaAES/MiNT |
| G-CS | ci_charsheet.sh | CHARSHT.RTF opened on ST, Amiga (MUI only: AMIGA_UI ?= mui, Makefile:574), Mac (via Apple Event), DOS; summary line (cisummary.c: paras, pictures, drawings, table rows, frames; fixture has pictures=0 drawings=2 rows=16 frames=1, milestones.md T29.3) + non-flat screenshot; ST also prints PostScript to PRN: (ci_charsheet.sh:87-130) |
| G-AM | ci_amiga.sh + ci_amiga_matrix.sh (3 Kickstarts) | amiga_smoke.c:55-83: file+clipboard, layout, serial.device open/close + no-gateway path, Help, keys, config, menu, image = offload-caps bit math only |
| G-MAC | ci_mac.sh + ci_mac_matrix.sh (2 ROMs) | mac/smoke.c:71-107: same set as G-AM (Device Manager serial, no gateway) |
| G-DOS | ci_dos.sh + ci_dos_matrix.sh (cga/ega/svga_s3) | dos_smoke.c:61-89: layout, file+clipboard, INT 14h open/close + no gateway, keys, config, Help, menu reachability, image caps |
| G-PRN | ci_dos_print.sh (DOSBox-X) | prints the sheet in plain / Epson / PCL / PostScript to captured LPT1, plus "printer not ready" |
| G-UX | ci_unix_matrix.sh (ASV in Hatari, AMIX in Amiberry) | `tests`: bin/unix/wptests = the whole host suite on target (81 gateway cases skipped, milestones.md:3890-3894); `app`: opens sheet on VT100, 3 keys, paint, quit, CI marker; `pkg`: pkgadd/pkgrm |
| G-X | ci_unix_matrix.sh `xapp` step (ASV; AMIX per milestones.md:4007) | xretrowp opens the sheet, CI marker, takes a click and End, quits |
| G-QL | ci_ql.sh (`make ql-ci`) | sQLux 2 MB: opens sheet (summary line), types a word, saves with ^KS, checks saved file; MAME 640K: starts and takes a key only |
| G-XE | `make gem4xe-check` (tools/ci_gem4xe.py) | boots under gem4xe/Altirra, checks menu bar and work area were drawn (startup only) |
| host | `make test` (host/tests/test_*.c) | engine + platform/common on the stub backend |

Shared-code facts used in many cells:
- **F1** Open/save for every shell is one path, platform/common/actions.c `wp_action_load_file`/`save_file`
  (4434-4640); every app_shell.c calls it (4 call sites each). Format is chosen by content/name:
  STW (4522), WordStar (4525), RTF, .MD, text with codepage sniff; ODT/DOCX via gateway on open,
  ODT/PDF/DOCX via gateway on save (4594-4605). So format support is identical on every target
  that has the code; what differs is the gateway link.
- **F2** STW and WordStar are import-only: STW sets save_as_rtf (actions.c:4523); no WordStar or STW
  writer exists (engine/src has format_ws_import.c only; M33 T33.1/T33.7 open).
- **F3** Most features are portable action handlers in g_wp_actions (actions.c:3474-3574). Atari's
  menu is a static OBJECT tree that names every one (79 WP_ACT_ refs in platform/atari/app_shell.c);
  Amiga/Mac fold the table (menucheck.h:10-13); text shell and Motif use menubar.c. So
  merge/labels/styles/outline/TOC/index/footnotes are reachable on every shell.
- **F4** Gateway features need plat_transport. gem4xe has none: rp:backends/atari/transport_gem4xe.c:2-17
  ("no offload device", open() returns WP_UNSUPPORTED).
- **F5** Page View only where the shell sets page_view_able (Atari 7084, Amiga 2335, Mac 2357,
  Motif 1473); app_ctx.c:76 defaults false; act_view_page says "Page view needs a graphics screen"
  (actions.c:2664-2668). DOS also compiles pagecanvas.c out (Makefile:867, 890).
- **F6** Text shell (DOS/Unix/QL): pictures and drawings are a one-line "[image: ...]" marker
  (platform/text/app_shell.c:358-379); open passes no picture sink, so "a file's pictures are
  dropped" (text/app_shell.c:1187-1190). Tables (tx_draw_row) and frames (WP_LINE_FRAME, :578-598) drawn.
- **F7** Translate progress + Esc need busy_poll, given only by the ST and the text shell
  (milestones.md:4459-4461; Atari 7072, text 2182; none in amiga/mac/motif app_shell.c).

### The table

Legend: **T** tested (gate named) / **P** present, no gate / **Pt** partial (what is missing) /
**M** missing / **?** unknown / n/a. "host" = covered by `make test`; on Unix the host suite also runs
on target (G-UX tests), marked T(UX).

| Feature | host | Atari ST GEM | Amiga MUI | Amiga ReAction/GadTools | Mac Classic | DOS text | Unix terminal | Motif/X11 | Sinclair QL | gem4xe |
|---|---|---|---|---|---|---|---|---|---|---|
| Plain text open/save | test_format_txt | P (F1) | P | P | P | P | T(UX) | P | P | P |
| RTF open | test_format_rtf* | T G-ST, G-CS | T G-CS | P (seen by hand, T29.3/T29.4) | T G-CS | T G-CS | T G-UX app | T G-X | T G-QL | P |
| RTF save | test_format_rtf_export | T G-ST (round trip) | P | P | P | P | T(UX) | P | T G-QL (^KS save) | P |
| Markdown | test_actions | P | P | P | P | P | T(UX) | P | P | P |
| WordStar | test_format_ws | Pt: T import G-ST; no export (F2) | Pt import only | Pt | Pt | Pt | Pt | Pt | Pt | Pt |
| Atari Works .STW | test_format_stw | Pt: import only, saves RTF (F2) | Pt | Pt | Pt | Pt | Pt | Pt | Pt | Pt |
| ODT/PDF via Pi | test_convert, test_actions | T G-CNV (ODT+PDF over serial) | P | P | P | P | P (gateway cases skipped on target) | P | P (serial only) | M (F4) |
| DOCX via Pi | test_convert | P | P | P | P | P | P | P | P | M (F4) |
| Printing (languages) | test_format_prn, test_pageprint, test_booklet | T PostScript G-CS; P plain/Epson/PCL + GDOS page printer (app_shell.c:7101-7119) + gateway | Pt: printer.device codes only, WP_PRN_AMIGA (app_shell.c:2354-2360), not choosable; no Greek/Kana ("?", milestones.md:3404, multilingual.md:265); no gate | Pt same shell | Pt: gateway only, no local printer_path (none set in mac/app_shell.c); Apple Event print refused (:2080); seen by hand on MiSTer (mac-platform.md:1069) | T plain/Epson/PCL/PS G-PRN | P plain/Epson/PCL/PS via lp (unix/text_machine.h:22); seen by hand (unix-platform.md:93) | P lp, choosable (motif/app_shell.c:1462-1467) | P ser1h, choosable (ql/text_machine.h:20) | M: local printer is #ifndef GEM4XE (atari/app_shell.c:7101), gateway absent (F4) |
| Page View | test_pagecanvas | P (no gate; ci_charsheet only with CHARSHEET_CFG) | P | P | P | M (F5, -dWP_NO_PAGE_CANVAS) | M (F5) | P | M (F5) | P (set before the #ifndef at 7101) |
| Pictures (bitmaps) | test_image*, test_bitmapfile | P: plat_draw_image (rp:atari/draw_atari.c); no gate (sheet has 0 pictures) | P (draw_amiga.c) | P | P (draw_mac.c) | Pt marker only; RTF pictures dropped on open (F6) | Pt (F6) | P (draw_x11.c) | Pt (F6) | P (shared shell; local clipart via bitmapfile.c, no gateway convert) |
| Drawings | test_drawing | T loaded+shown G-CS | T G-CS | P | T G-CS | Pt "[drawing]" marker; T loaded G-CS | Pt marker; T loaded G-UX | T loaded G-X | Pt marker; T loaded G-QL | P |
| Tables | test_table | T G-CS | T G-CS | P | T G-CS | T G-CS | T G-UX | T G-X | T G-QL | P |
| Frames | test_notes, test_charsheet | T G-CS | T G-CS | P | T G-CS | T G-CS | T G-UX | T G-X | T G-QL | P |
| Footnotes | test_columns, test_notes | P (F3) | P | P | P | P (Alt+N, text/app_shell.c:879) | T(UX) | P | P | P |
| Styles / style sheets | test_styles, test_stylefile | P (F3) | P | P | P | P | T(UX) | P | P | P |
| Outline | test_outline | P | P | P | P | P | T(UX) | P | P | P |
| Table of contents | test_toc | P | P | P | P | P | T(UX) | P | P | P |
| Index | test_docindex | P | P | P | P | P | T(UX) | P | P | P |
| Mail merge | test_merge | P (pick_path 7071) | P (2323) | P | P (2344) | P (text 2181) | T(UX) | P (1461) | P | P |
| Labels / envelopes | test_merge, test_pagecanvas | P | P | P | P | P | T(UX) | P | P | P |
| Spell (local) | test_spell | T G-ST (dictionary lookups) | P | P | P | P | T(UX) | P | P | ? (dictionary file on the ATR not checked) |
| Thesaurus (gateway only, tools.c:115-130) | test_tools, test_offload | T G-SER | P | P | P | P | P | P | P | M (F4) |
| Grammar (gateway, else local grammar-lite) | test_grammar | T G-ST (extraction) | P | P | P | P | T(UX) local | P | P | P local only |
| Pi link, serial | test_offload, test_wire | T G-SER, G-CNV | Pt T open/close + no-gateway (G-AM), no gateway gate | P | Pt same (G-MAC) | Pt same (G-DOS) | P termios (milestones.md:3890) | P | P (ser2, text_machine.h:17; retroplat ql-serial-ci tests the seam with its demo, not RetroWP) | M (F4) |
| Pi link, TCP | test_gateway_tcp | P STinG in every build; MiNTnet only with -DRP_ATARI_TCP, not set in Makefile (rp:transport_atari.c:28-44) | P bsdsocket (rp:transport_amiga.c) | P | M (rp:transport_mac.c:388) | M (rp:transport_dos.c:291) | P; seen by hand on Linux (milestones.md:4466-4470) | P (transport_unix.c, Makefile MOTIF_SRC) | M (rp:transport_ql.c:18) | M |
| Translate (M32) | test_translate | P seen by hand under Hatari (milestones.md:4473-4483); no gate | Pt no progress/Esc (F7) | Pt (F7) | Pt (F7) | P | P seen by hand on Linux | Pt (F7) | P (serial) | M (F4) |
| Greek / Cyrillic | test_kbdlayout, test_glyphrun, test_format_prn | P seen by hand; chord Alt+Shift (multilingual.md:88) | P chord (:90) | ? not recorded | P Cmd-Space (:91); printing unchecked (milestones.md:3405) | P cp737/866 (multilingual.md:26) | Pt UTF-8 terminals only, else nearest letter/"?"; no chord (:93, unix-platform.md:60-63) | P seen under mwm (milestones.md:4011-4013) | M on screen: ASCII + cp437 only, else "?" (rp:ql/draw_ql.c:11-16, 68-78) | Pt no chord, Tools > Keyboard only (:89); screen unseen |
| Japanese kana/Kanji | test_layout, test_motion, test_kbdlayout | P seen by hand (multilingual.md:196-198) | P seen KS 3.1 | ? | P seen Performa | Pt EGA/VGA 128 wide chars, rest "[]", CGA "?" (multilingual.md:191-193) | Pt UTF-8 terminals, "[]" otherwise | P seen under mwm | M "[]"/"?" (draw_ql.c:100-103) | ? (WPCJK.FNT on disk unknown) |
| Default keymap | test_keymap | atariworks (app_shell.c:7057) | finalwriter (amiga/app_shell.c:2319) | finalwriter (same shell) | Pt vi (config.c:207 default; ClarisWorks wanted, keymaps-native.md:16) | wordstar (dos/text_machine.h:9) | wordperfect (unix/text_machine.h:12) | wordperfect (motif/app_shell.c:1456) | Pt wordstar, Quill wanted (ql/text_machine.h:7-9, milestones.md:4736) | atariworks (shared) |
| Help | test_help_* | T G-ST | T G-AM | P | T G-MAC | T G-DOS (RETROWP.HLP) | P (seen by hand) | P | P (compiled in) | P (help_doc.c at -O1, Makefile:1207) |
| Autosave / recovery | test_autosave, test_recovery | T recovery G-ST; autosave seen by hand on TOS 1.04 | Pt recovery present, autosave "not yet driven" (milestones.md:3063-3064) | P | Pt same | Pt same | T(UX) engine; P app | P | P (text shell) | P |
| Undo | test_undo | P | P | P | P | P | T(UX) | P | P | P |
| Clipboard | test_actions | T G-ST | T G-AM (clipboard.device IFF FTXT) | P | T G-MAC | T G-DOS (in-process) | Pt in-process only (clipboard_host.c, Makefile UNIXAPP_SRC) | P X/Motif clipboard (rp:backends/motif) | Pt in-process (rp:ql/system_ql.c:110) | P scrap file (clipboard_gem4xe.c) |
| Mouse | -- | P (no click gate; G-AF covers redraw only) | P (Amiberry takes no injected clicks, T29.3) | P not seen (T29.3/T29.4) | P | P INT 33h (rp:dos/tcell_dos.c) | M (rp:unix/tcell_unix.c:613) | T G-X (one click) | M (rp:ql/tcell_ql.c:408) | ? |
| CI gates | make test | G-ST, G-SER, G-CNV, G-AF, G-CS | G-AM, G-CS | none (retroplat check-reaction/check-gadtools compile only) | G-MAC, G-CS | G-DOS, G-CS, G-PRN | G-UX | G-X | G-QL | G-XE (startup only) |

Notes on "unknown" and soft spots:
- Amiga ReAction/GadTools share platform/amiga/app_shell.c with MUI (only ui_*.c differ, Makefile:624-642),
  so features are "present" by construction, but no gate runs either build; script rendering there is not recorded.
- gem4xe shares platform/atari/app_shell.c; only the regions in `#ifndef GEM4XE_APP_GEM_H` (printer
  2230, 7101-7121; Medium-res offer 6960; chord 5885) differ. Its only gate proves that it starts.
- The QL sheet does not fit MAME's 640K (needs ~800K, milestones.md:4719-4722); only sQLux opens it.
- Gateway ODT/DOCX/PDF writers drop footnotes and frames (milestones.md:4358, 4470-4472). That affects every target with a link.

### Gaps worth a milestone

1. **No local printing on the Mac.** No `printer_path` or `print_pages` in platform/mac/app_shell.c,
   Apple Event print refused (:2080). Printing needs a Pi gateway. A Printing Manager path (QuickDraw
   pages through pagecanvas, as GDOS does on the ST) would be the ClarisWorks-class baseline.
2. **Page View missing on every text-cell target (DOS, Unix terminal, QL).** See F5. DOS left it out
   for memory (Makefile:889-890) and is overlay-limited. A text-mode "page preview" (page breaks,
   margins, header/footer rows) is the realistic form.
3. **Pictures in text shells are dropped on open.** text/app_shell.c:1187-1190: an RTF with pictures
   opened on DOS/Unix/QL and saved again loses them. That is silent data loss, not just
   "can't display". A pass-through (keep the bytes in the image cache unseen) would fix it.
4. **TCP link missing on Mac, DOS, QL; Atari's MiNTnet not in the default build.** rp:transport_mac.c:388,
   transport_dos.c:291, transport_ql.c:18; transport_atari.c:28-33. MacTCP/Open Transport and a DOS
   packet driver are the obvious pair.
5. **gem4xe has no offload link and no printer at all** (F4; atari/app_shell.c:7101). Every gateway
   feature (ODT/DOCX/PDF, thesaurus, translate, printing) is missing there, and its gate only proves
   that it starts. A functional gate (open the sheet, CI marker), as every other target has, is the cheaper first step.
6. **Native keymaps not done: Mac (ClarisWorks, still vi) and QL (Quill, still WordStar).**
   keymaps-native.md:9-16 (the user's direction: each port defaults to its own platform's word processor); ql/text_machine.h:7-9.
7. **Old formats are one-way.** WordStar and .STW import only (F2; M33 T33.1, T33.7 unticked). Every
   target can read an Atari Works file but must save it as RTF.
8. **Amiga ReAction and GadTools builds have no gate.** They were seen by hand only (milestones.md T29.3/T29.4).
   Mouse, scroller drag and scripts are unseen there. Running ci_charsheet's Amiga step with AMIGA_UI=reaction|gadtools would close most of that.
9. **Non-Latin scripts on the QL and on non-UTF-8 Unix terminals.** QL draws ASCII + cp437 only
   (rp:ql/draw_ql.c:68-78); AMIX/ASV VT100s get fallbacks (unix-platform.md:60-63). Greek and Cyrillic
   are pilot scripts "on every machine" (multilingual.md:40), and these two machines do not meet that.
10. **Translate lacks progress/Esc on Amiga, Mac, Motif** (F7), and Amiga printer.device prints Greek/Kana as "?"
    (milestones.md:3404; multilingual.md:265).

Feature coverage that has no target gate anywhere (host tests only): Page View, footnotes, styles,
outline, TOC, index, mail merge, labels/envelopes, undo, Markdown, DOCX, TCP link, autosave timing.

---

## Appendix B: Atari Works parity


Source of the Atari Works list: `WORKCUSA.RSC` (62,284 bytes) from Disk 1 of the
v1.207 (1993-07-22) floppies, parsed object by object (all 66 trees plus the
159 free strings), not just run through `strings`. Tree 33 is the word
processor's menu bar: Works, File, Edit, Window, Search, Format, Style. Trees
3-10, 15, 17-21, 24-29, 31-45 are the WP's dialogs and pop-ups. Trees 46 and 54
are the database and spreadsheet menus and are out of scope. (`WORKSUSA.RSC`
does not parse as a standard RSC. `README.TXT` covers installation and add-on
dictionaries only.) The keys come from the menu strings: `\x01` is the Atari
up arrow, meaning Shift.

Key: **has** / **partial** / **missing**. "ST" is the `platform/atari` shell.
Its menu bar is Desk File Edit View Tools Format Help
(`platform/atari/app_shell.c` ~312-375). Much of Format is reachable only from
the ruler bar (`platform/common/rulerbar.c` g_buttons).

### By Atari Works menu

### File
| Atari Works item / option | RetroWP | Where / what differs |
|---|---|---|
| New ^N, Open ^O, Close ^W | has | FILE_NEW, FILE_OPEN, FILE_CLOSE: up to eight documents, New and Open keep the one they find (docs.h) |
| Save ^S, Save As Shift^S | has | FILE_SAVE, FILE_SAVE_AS; msword.c ml_atariworks |
| Import File Shift^O (ASCII, RTF) | has | Open reads TXT/RTF/MD/STW/WordStar, and ODT/DOCX via the Pi |
| Export File Shift^E (ASCII, RTF) | partial | Save As by extension (RTF/TXT/MD). No Export item, and Shift^E is unbound. Writes LF/CRLF but has no CR/LF choice |
| Load / Save Format/Style (.FMT) | has | Format > Style Sheet... (stylefile.c, M30 T30.2) |
| Header/Footer Shift^H: text, font, size, style, distance from top/bottom | has | Format > Headers... on every machine, Shift^H under the Atari Works keys (M40 T40.4): each line's text, `\|` for parts, `#` for the page number, `#D` for the date; its font, size, bold, italic, underline and distance, the format for the whole line or (M40 T40.8, more than Atari Works has) for one part |
| Page Setup Shift^P: Letter/A4/Legal/other W×H, 4 margins, portrait/landscape | has | act_page_setup (actions.c:1124) plus more paper kinds. No "Set size to current printer". ST: ruler bar and Shift^P, not in the menu |
| Label Setup: labels per row/column, enable, print grids, show label #s | has | Mail Merge > Labels: labels.c's Avery sheets or any across x down, then Label Setup's grid and numbers (M40 T40.5) |
| Print ^P: copies, page range From/To, paper feed auto/manual | partial | Copies and From/To on this machine's printer since step 3 (2026-12-23), the Print summary's last line, every printer language and GDOS; still no manual feed, no range on the gateway's printer (its own copies), none where the printer is not chosen (Amiga). Booklet is extra |
| Print progress: copy/page/label counters, ^C cancels | partial | status-line messages only; no ^C cancel found |
| Print Labels / Print Merge | has / partial | FILE_MERGE (letters, labels, one at a time) from a CSV/tab text file. Reads an Atari Works database (.STD) too (M40 T40.7) |
| Quit ^Q | has | FILE_QUIT |

### Edit
| Item | RetroWP | Where / what differs |
|---|---|---|
| Undo [Undo key] | has | EDIT_UNDO; ST Undo key (app_shell.c ~5383) |
| Cut ^X, Copy ^C, Paste ^V | has | EDIT_CUT/COPY/PASTE |
| Delete [Del] | has | Del key. No menu item |
| Select All ^A | partial | WP_MLOP_SELECT_ALL on ^A. Not in the ST Edit menu |
| Select Picture ^Z | has | a click on it in page view, or the caret on it (M40 T40.2); ^Z goes to the next one |
| Draw Pattern ^D (fill pattern, line width) | has | Edit > Draw Pattern... (M40 T40.3): line thickness, five greys and six hatches (T40.11). Atari Works' is the shape and one of four line widths: it has no fills, whatever this table said before |
| Hide/Show Picture | has | Edit > Arrange > Hide Picture... / Show Picture (M40 T40.9), with a name, as AW; the box is grey on the screen, the picture prints |
| Import Picture (GEM .GEM, IMG) | has | TOOLS_INSERTIMAGE ^G: GEM/WMF metafiles plus IMG/IFF/PCX/BMP/MacPaint (bitmapfile.h). ST: key only, no menu row |
| Correct Aspect Ratio | has (implicit) | ST Medium is drawn half height so shapes stay square (help: "keeps them square") |
| Begin Merge (pick DB, pick field) | partial | Tools > Insert Field... picks a field from a text data file, not an AW database |
| Show Field Names / Show Data | done | Mail Merge > Show the data: one record in place of the names, Tab for the next (M40 T40.10) |

### Window
| Item | RetroWP | Where / what differs |
|---|---|---|
| Full/Small Window | has | GEM fuller (WM_FULLED) |
| Preferences: default font and size | has | Settings > Preferences (M40 T40.6) |
| Preferences: Imperial/Metric | has | the ruler, and lengths shown and typed (M40 T40.6) |
| Preferences: currency, number punctuation, short-date format | partial | five date styles (M40 T40.6). Currency and number punctuation are for the spreadsheet |
| Preferences: ASCII line ends CR/LF, LF, CR; "line ends only after paragraphs" | has | reads and writes all three; a line end only after a paragraph, always (M40 T40.6) |
| Spelling prefs: language, user dictionary, ignore 1-letter words, ignore words with digits, hyphen parts separately | partial | A user dictionary since step 3 (WPUSER.DIC, Add to my words). Words are letters only, so digits and hyphens already split them; no language choice or one-letter option |
| Activate Document (several open documents) | has | File > Documents... on every machine; one window shows one at a time, where Atari Works gives each a window |
| Show/Hide Ruler | missing | the ruler bar is always on |
| Show/Hide Tools (drawing palette) | partial | Edit > Draw... picks the tool (line, box, rounded box, oval) from a dialog; there is no palette on the screen |

### Search
| Item | RetroWP | Where / what differs |
|---|---|---|
| Find ^F: Match Whole Words, Check Case, Hide GEM Pictures | partial | ^F status-line prompt (msword.c ms_find). The engine supports case and whole-word (search.c) but this keymap passes FALSE for both. No menu item on the ST |
| Replace ^R: Replace, Replace & Find, Next, Replace All | has | msword.c confirm loop (r / n / a). Same options gap as Find |
| Go to page ^G | has | Edit > Go to Page... on every machine (step 3, 2026-12-23); ^G under these keys, Insert Image and Dictate moved to Shift^G and Shift^V |
| Thesaurus Shift^J: meanings, synonyms, antonyms, related | partial | TOOLS_THESAURUS through the Pi only, word before the caret. AW's was local (USA91RCF.THS, 545 KB on Disk 3) |
| Check Spelling ^J: Replace, Ignore, Ignore All, Add/Delete Word, Suggest, % progress | partial | Every machine since step 3 (2026-12-23): word by word from the caret, Change to (3 suggestions), Type a change, Skip, Skip every time, Add to my words (WPUSER.DIC), Cancel, one Undo a change (tools.c spell_pass). No Delete Word or % progress |

### Format
| Item | RetroWP | Where / what differs |
|---|---|---|
| Line Spacing: Single, 1½, Double, user-defined 0-255 pt extra | has | Format > Line Spacing... on every machine (step 4 parity, 2026-12-24): Single, 1.5, Double, any multiple 0.5-5 lines, or at least 1-144 pt. Atari Works' "extra points" is offered as the height it gives, since the model (like RTF) has no "extra" |
| Left, Right, Centered, Justified | has | PARA_* and FORMAT_ALIGN. ST menu has Left/Center/Right; Justify is ruler bar only |
| Copy Format ^K / Paste Format ^Y (named paragraph formats) | has | Define Style... / Style... do the same job, under other names; ^K and ^Y run them under the Atari Works keys, and Format > Delete Style... is Delete Format (step 4 parity, 2026-12-24) |
| Delete Format | missing | styles.h has no delete |
| Title Page | has | FORMAT_TITLEPAGE (T30.4) |
| Set Page # (starting page number) | missing | wp_section has no start number |
| Ruler: first-line, left and right indent markers; left/right/center/decimal tabs | has | rulerbar drag (rulerbar.h) and Format > Tab Marks (T30.5, plus leaders) |
| Marginalia (left-bar icon): Text Enter/Show/Delete | has | Tools > Margin Note..., Edit > Next Note (annot.c, T30.8). Mark shows in Page View only |
| Marginalia: Sound Paste/Load/Play/Delete (STe/Falcon) | missing | deferred in T30.8 |

### Style
| Item | RetroWP | Where / what differs |
|---|---|---|
| Normal ^L | has | Style > Plain Text (WP_ACT_STYLE_PLAIN, step 4); ml_atariworks `l` |
| Bold ^B, Italic ^I, Underline ^U, Outline ^E | has | FORMAT_BOLD/ITALIC/UNDERLINE/OUTLINE, in the Style menu since step 4 |
| Superscript, Subscript | has | Style > Superscript and Subscript (WP_ACT_STYLE_SUPER/SUB, step 4); each turns the other off. No keys, as in Atari Works |
| Fonts... ^H (face, size 1-144 typed) | partial | FORMAT_FONT (^H). FORMAT_SIZE is a fixed list of 8/10/12/14/18/24/36 pt (actions.c ~443). ST: Font and Size dialog on the ruler bar, Size +/- in the menu |
| Macro... (20 font/size/style macros, F1-F10, Shift+F1-F10) | has | FORMAT_TYPEMACROS, typemacro.c (T30.1) |

### Keyboard-only (manual 3-4, 3-26) and mouse
| Key | RetroWP | Where |
|---|---|---|
| ^T swap, ^M merge paragraphs | has | WP_MLOP_TRANSPOSE, MERGE_PARAS |
| Shift^C / Shift^U / Shift^L case | has | WP_MLOP_CASE_* |
| Shift^D date, Shift^T time | has | Edit > Insert Date / Insert Time on every machine, Shift^D/Shift^T under the Atari Works keys, through retroplat's new plat_clock_now (step 4 parity, 2026-12-24). Preferences has five date styles; the ZX has no clock |
| Double-click word, Shift+double-click line, Ctrl+double-click paragraph | has | selunit.c (keymaps.md) |

### Missing or partial, ranked (most-used first)

1. **Spell check on the ST**: one alert, no Replace/Ignore/Next/Add. The everyday AW feature with the biggest gap. *Done in step 3, on every machine.*
2. **Find options**: whole word and case are in search.c but the Atari Works keymap never passes them. Small fix. *Done in step 1.*
3. **Print copies and page range** (and manual feed). Every AW print dialog has them. *Copies and range done in step 3; manual feed not.*
4. **Go to page ^G**, and ^G is taken by Insert Image. Fixing it also means freeing the key. *Done in step 3.*
5. **Font size 1-144 typed**, not a 7-entry list. *Done in step 3 (Size > Other size...).*
6. **Superscript/Subscript** as Style items. The model already has them. *Done in step 4: a Style menu on every machine.*
7. **Header/Footer font, size, style and distance**. *Done: Format > Headers... (M40 T40.4).*
8. **Set Page #**: starting page number per document or section.
9. **User-defined line spacing** (extra points). *Done: Format > Line Spacing..., as lines or at least N points.*
10. **Copy/Paste Format keys ^K/^Y** on Define Style/Style, and **Delete Format**. *Done: ^K/^Y under the Atari Works keys, Format > Delete Style....*
11. **Date/time insert, Shift^D/Shift^T**: needs a clock in retroplat's seam. *Done: plat_clock_now in retroplat, Edit > Insert Date/Time.*
12. **Multiple open documents (Activate Document)**, with ^W as Close, not Quit. *Done: File > Documents... and Close, up to eight, each with its own recovery file.*
13. **Select Picture ^Z, then move/resize/hide pictures**: frames can't be clicked. *Done: dragged and resized in page view, to another page too, Edit > Arrange > Size... from the keyboard; hidden and shown from Arrange.*
14. **Drawing tools (Show Tools, Draw Pattern ^D)**: lines, boxes, fills drawn on the page. ^D is Dictate today.
15. **Spelling preferences and user dictionary** (ignore digits / one-letter words / hyphen parts).
16. **Merge from an Atari Works database** (.STD) and **Show Field Names/Data**. *Done (M40 T40.7 and T40.10).*
17. **Label Setup's free rows×cols, grid and label numbers**. *Done (M40 T40.5).*
18. **Preferences**: default font and size, metric display, export line-end choice. *Done: File > Settings > Preferences (M40 T40.6).*
19. **Show/Hide Ruler**.
20. **Thesaurus without the Pi**: AW shipped a local one.
21. **Audio marginalia** (STe/Falcon).

ST reachability: Font, Size, Header, Footer, Page Setup, Justify, spacing,
Borders, Table, Section Break and Clipart are on the ruler bar only. Select
All, Find, Replace, Insert Image and Dictate are keys only. None of these is
in an ST drop-down. AW users expect Header/Footer and Page Setup in File, and
Find/Replace/Go to in a Search menu.

Stale docs found on the way: `docs/help/retrowp.help` node AtariWorks says
"Not here yet: ^E outline", but ^E is bound. `docs/keymaps.md` ~537 says
"Not built: ^E Outline ... and the F1-F10 font macros", but both are built.
Both docs call ^G/^D "free keys", but AW's own menu binds ^G Go to page and
^D Draw Pattern, and also ^Z Select Picture, ^Y Paste Format, ^K Copy
Format, Shift^H Header/Footer and Shift^E Export.

### Where RetroWP goes beyond

- Formats: reads .STW itself; RTF with Word's features; Markdown, WordStar, ODT/DOCX/PDF via the Pi.
- Tables, borders and shading, newspaper columns, sections with their own paper, frames with stacking.
- Footnotes, a table of contents, an index, tab leaders, named styles, booklet printing, envelopes, CD labels.
- Page View, Zoom and Grid. Printing through GDOS, PostScript, PCL and Epson, and the gateway's printer.
- Grammar check, chat, translate and dictation through the Pi. Autosave and crash recovery. Copies kept on the Pi.
- Multilingual text (Greek, Cyrillic, Japanese kana/Kanji) and many keymaps (WordStar, WordPerfect, vi, Emacs, and others).
- More picture formats (IMG, IFF, PCX, BMP, MacPaint, WMF) and a clipart library.
- Ports to Amiga, Mac, DOS, Unix and others from the same engine.

---

## Appendix C: loose ends


Sizes: S = hours, M = a day or two, L = a milestone-sized job.
`ms` = docs/milestones.md. Read-only pass; the only thing run was `make test`.

### Headline numbers
- `make test`: **954/954 passed**, no failures, no compiler warnings in the log. Pillow is present, so the three
  `test_image_convert.c` cases passed too. CLAUDE.md's "435/438" baseline is stale (see Docs out of date).
- Code markers: **zero** TODO/FIXME/XXX/HACK in retrowp engine/ platform/ services/ offload/ host/tools, and zero in
  retroplat backends/ src/ tools/ (the only hits are `\uXXXX` in comments and a variable named `todo` in
  offload/gateway/ttf_embed.py:180). Loose ends live in prose: ms notes and a few stale code comments.
- Unticked: 2 tasks `[~]` (T20.2, T20.10), 37 `[ ]` (T13.6-7, T21.8-9, T22.1-2, T23.1-3, T24.3, T24.6, T25.3-4,
  T26.1, T31.2, T33.1-10, T34.1, T36.6-7, T37.1-7), plus M35 Helios and M38 RetroWP-lite as unplanned "future".

### 1. Bugs / known defects
- Amiga: `invoke_backend_action`'s `default:` says "Spell Check needs a local dictionary file, which this build does not ship yet" for *any* unhandled action; Spell Check itself is now handled at line 817. Stale comment, wrong message. platform/amiga/app_shell.c:835-846 (S)
- Mac Insert Image fails silently on every error path (no offload, no IMAGE cap, open failure); the comment's premise "this backend has NO alert/message mechanism" is no longer true (retroplat dialog_mac.c now has plat_dialog_choice/form). platform/mac/app_shell.c:630-700 (S)
- Mac: Apple Event "print" refused ("not yet"). platform/mac/app_shell.c:2080 (S-M)
- Gateway ODT, Word and PDF writers drop footnotes (RTF keeps them); Help says so. ms:4470-4472 (M)
- Gateway ODT/DOCX/PDF have no frames at all; a click lands in text, not on a frame. ms:4358-4359 (M)
- ODT/DOCX index marks lost through the Pi (text and built index survive). ms:4324 (S-M)
- Long-document translate fails on a 4 MB ST: first pool growth wants ~1.2 MB in one block; "a segmented pool would fix it; not done". ms:4503-4506 (M)
- Footnote renumbering may leave an earlier insert unfindable to undo (guarded, not fixed). ms:2721-2723 (M)
- Cyrillic on Mac: italic runs words together (Greek too); capital dialytika (Ё) not shown. ms:3577-3579 (S-M)
- Japanese: ST Medium and Amiga draw dense Kanji cramped; Ambiguous-width symbols (※ ★ →) stay narrow; caret move ~0.5 s under Hatari, speed never properly measured. ms:3731-3736 (M)
- Japanese on paper: grid headers/footers print "??"; 9-pin Epson has no ESC * 39. ms:3851-3853 (S)
- Kana-to-Kanji: a reading >24 kana starts again; no candidate list beyond [k/n]. ms:3814-3815 (S-M)
- Cyrillic glyphs print heavier than the text face (two-pixel strokes); Epson/PCL sets never seen on a real printer. ms:3655-3657 (S)
- Character printers print no paragraph shading; multi-paragraph boxes lack side rules on spacing lines; DOS top/bottom rules need a spacing row. ms:2115-2117 (S-M)
- SpeedoGDOS FX80: `v_fillarea` crashes (polygons drawn by spans as workaround); driver vs SpeedoGDOS vs Hatari unresolved, never tried on real hardware. docs/atari-platform.md:2788-2795 (S to investigate)
- Unix: a picture's cache file may have a path of at most 127 bytes; from a longer home directory a file opens without its pictures, and says nothing (format_rtf_import.c, imgcache.c). (S)
- NVDI with its GDOS off in favour of SpeedoGDOS could print pictures blank; FSMC cannot tell. ms:2063-2066 (S)
- Amiga Kickstart 2.04/2.05: asl.library does not open, so File Open/Save report the requester unavailable. docs/amiga-platform.md:1269-1272 (M)
- Amiga hyphen missing at scaled bitmap sizes (diskfont scaling) -- T34.1 open. ms:4556 (S-M)
- Atari Mega STE 1MB smoke within "a few hundred bytes" of its 8 KB headroom line (2026-11-28/12-01); much code added since (Cyrillic +2.4 KB, Japanese, M30-M32), and T26.1 records "the TOS 1.04 1MB run" not done. ms:3412-3413, 3683, 3577 (S to measure; M if it is now under)
- Unix licence caveat (sysv_rt.c): settled 2026-12-25, RetroWP has its own GPL-2.0-or-later copy.

### 2. Deferred features (written down as "not done"/"not yet" inside ticked tasks)
- Frames: wrap-around, clicks in a frame, Format command to make one, set height (\absh) in layout, frames on character printers. ms:2176-2179 (L)
- Columns: balancing at a section end, column break, ruler showing every column. ms:2501-2502, 2586 (M)
- Contents: per section, levels past 3, hyperlinks to headings. ms:4303-4304 (M)
- Index: "see also", page ranges from one mark, list/remove marks. ms:4324-4327 (M)
- Margin notes: no mark in normal view; long Word notes read/delete only; comment authors/dates not kept. ms:4343-4346 (M)
- Title page: ODT title master on import; .STW title flag (byte unknown). ms:4245-4246 (S)
- Tab leaders: ODT tab stops on import; .STW leader bits. ms:4277-4278 (S)
- Booklets: not on character printers or the gateway. ms:4371 (M)
- Atari Works guide chapters still unread (keyboard controls, text effects, graphic formats, newsletter/brochure/card chapters, .STW templates). ms:4373-4375 (M)
- Cyrillic: Bulgarian and Serbian layouts; keyboard choice not kept in settings (Greek's never was either). ms:3621-3622 (S-M)
- Cyrillic chords not driven on a target (xdotool modifiers). ms:3619-3620 (S)
- Greek printing: Amiga printer.device has no Greek set (`?`); Mac printing unchecked. ms:3404-3405 (M)
- JIS X 0212, IBM extensions; a .docx from Word itself untried (Japanese and Russian). ms:3865-3866, 3670-3672 (M)
- Image formats: PICT, HAM, RLE BMP not read. docs/document-model.md:388 (M)
- WMF pies drawn as arcs "for now". engine/src/format_wmf.c:328 (S)
- Unix: serial device name on AMIX and ASV; no mouse on the terminal version. ms:3926-3927 (S-M)
- ReAction dialogs (T29.2) "compiled only" until T29.3's shell -- T29.3 since ticked, so likely seen; worth confirming. ms:4065 (S check)
- ST-Guide help: a real `{label|target}`→hcp translator and hcp as a build dependency "not done in this pass". ms:994-997 (M)
- ZX/Next (retroplat): 128's socket compiled not run; Wi-Fi, Pi link, NextZXOS files, >48K deferred to T36.6/M38; `backends/win32/` has no gate. retroplat README.md:276, 152; ms:4649 (M-L)
- Unticked feature tasks with no work yet: T21.8 rclone sync (ms:3274, M), T21.9 shortcuts in Help (ms:3290, M), T22.1 PDF device (ms:3304, L), T22.2 manual (ms:3309, L), T23.1-3 RetroSS/RetroDB/launcher (ms:3324-3329, L each), T33.1-10 old formats (ms:4519-4545, L), T37.1-7 more Unixes (ms:4764-4783, L), T13.6 IIGS backend (ms:1491, L; engine compiles under ORCA/C), T13.7 C900 (ms:1556, L), M35 Helios (ms:4562, unscoped), M38 RetroWP-lite (ms:4787, L).

### 3. Unticked tasks that are nearly done -- what blocks each
- T20.2 `[~]` every way out asks: all shown on target except Amiga Commodities Remove (Exchange needs injected clicks; amiberry takes none). ms:2724-2751 (S, emulator-limited)
- T20.10 `[~]` fastest link: needs a real cable + real Falcon on TOS 5 (115200), DOS/Amiga/Mac ceilings on hardware; MiNT TIOCOBAUD path offers nothing. ms:3000-3002 (M, hardware)
- T24.3 Greek in PDF/on paper: Pi PDF and ST GDOS/Epson/PCL/PS done; blocked on Amiga printer.device Greek and unchecked Mac printing. ms:3379-3413 (M)
- T24.6 .docx export: written, MiSTer TT030 live test passed; "Open: the user's look in Word 2021". ms:3454-3468 (S, user)
- T25.3 grammar/chat end to end from the real TT030 over serial: no note of an attempt. ms:3529-3533 (M, hardware)
- T25.4 Whisper on Hailo-10H: Whisper-Base.hef located (2026-11-29), not tried. ms:3534-3543 (M)
- T26.1 Cyrillic on bitmap screens: shown on ST/Amiga/Mac; missing the TOS 1.04 1MB run (and the Mac italic/Ё defects). ms:3558-3579 (S)
- T31.2 DOS overlays: "Met (2026-12-15)" but the note says "No separate print gate runs DOS" -- `make dos-print-ci` landed the same day (99989c6, after 256c491); AC's "every DOS gate ... print" can now be run. ms:4397-4413 (S)
- T36.6 Next/expanded QL: measured and "Decided" (QL yes, Next no -> M38); nothing left but the tick. ms:4690-4709 (S, user)
- T36.7 QL: done in sQLux; the character sheet does not fit MAME's Trump Card 512K (needs RAMTOP 832; MAME's 768K card has no good ROM, its Gold Card no drives). AC cannot be met in MAME as written. ms:4710-4736 (S decision)
- T34.1 Amiga hyphen at scaled sizes: no work recorded. ms:4556 (S-M)

### 4. Test / gate gaps
**Gate run, 2026-12-23 (step 2).** Every gate in the list below was run once. All pass:
Atari smoke + TOS matrix 8/8, ST serial, ST ODT conversion, AFROS, AFROS redraw, Amiga
Kickstarts 3/3, Mac ROMs 2/2, DOS machines 3/3, DOS printing, charsheet 4/4, the new
`make picture-ci` 4/4, the Unix matrix (ASV and AMIX, terminal, package and Motif),
`make ql-ci`, gem4xe. Four needed fixing first:
- **ST menu self-check:** T32.2 added Tools > Translate without raising the dispatched-leaf
  count (51 -> 52), so the smoke and TOS matrix had failed since 2026-12-15.
- **gem4xe:** M28-M36 outgrew eleven code banks (12 now) and the stack no longer fitted
  beside the near data (BSS 8192 -> 8704).
- **ASV Motif:** Xvfb 26.1 (installed 2026-12-22) refuses big-endian clients by default;
  the gate now passes `+byteswappedclients` where Xvfb knows it.
- **Unix suite poll:** one `ps` that counted 0 ended a run early; it now needs two.
And one the run exposed rather than fixed:
- **ST pictures in Medium and mono** drew only an outline: with fewer spare pens than the
  picture's colours the blit cut the palette short and drew the rest as entry 0 (Medium),
  or refused (mono). retroplat now dithers such a picture to black and white.
- **gem4xe draws an empty page** where docs/gem4xe-port.md says the sample text was laid
  out. Its gate's "document ink" band (rows 24-200) now takes in the toolbar and ruler, so
  the check passes on an empty page. Not yet bisected: it needs an older build against an
  older gem4xe kit. (M, open)

Gates (not run). retrowp host/tools: ci_atari, ci_atari_matrix, ci_atari_serial, ci_atari_convert_serial, ci_afros, ci_afros_redraw, ci_amiga, ci_amiga_matrix, ci_mac, ci_mac_matrix, ci_dos, ci_dos_matrix, ci_dos_print, ci_charsheet, ci_unix_matrix, ci_ql; Makefile: *-smoke, *-engine-check, gem4xe-check (tools/ci_gem4xe.py), dos-print-ci, ql-ci, ollama-smoke, seam-check-all. retroplat: tools/ql/ci_ql{,_mame,_serial}.sh, tools/zx/ci_zx{,_esxdos,_next,_serial}.sh; Makefile check-* (atari amiga dos mac gem4xe iigs ql zx zx-esp unix x11 motif qt reaction gadtools), ql-ci, ql-mame-ci, ql-serial-ci, zx-ci, zx-esxdos-ci, zx-next-ci, zx-serial-ci.
- CLAUDE.md's "all five emulator gates green as of 2026-10-28" is the last *global* record. Added since, with their last recorded state:
  - ci_charsheet (2026-11-11): 4/4 on 2026-12-15 (ms:4408). CLAUDE.md does describe it.
  - ci_unix_matrix (2026-12-05): ASV PASS 2026-12-09, AMIX PASS 2026-12-11 with suite skipped on the last run (791/791 the run before) (ms:3982-4010). Not mentioned in CLAUDE.md. (S doc)
  - ci_dos_print / dos-print-ci (2026-12-15): described in CLAUDE.md; no pass recorded in ms. (S)
  - ci_ql / ql-ci (2026-12-22): sQLux passes; MAME starts but the sheet does not fit (ms:4714-4722). Not in CLAUDE.md. (S doc)
  - retroplat ZX/QL gates (2026-12-16..19): recorded passing in ms T36.1-T36.5 notes (e.g. ms:4633). (-)
- Since 2026-10-28 ms records: Kickstart matrix 3/3 (2026-12-12, ms:4057), DOS smoke 9/9 + matrix 3/3 (2026-12-15, ms:4407). No later record found for ci_atari_matrix (TOS images), ci_mac_matrix (ROMs), the AFROS gates, or the gem4xe gate (only charsheet's single Atari/Mac machine). (M to re-run all)
- Serial gates: T20.10 rates proven only over socat ptys and Hatari; Fuse ZX moves bytes not timed bits -- "rates want a real cable". retroplat README.md:270-273 (M, hardware)
- Several "not driven on target": autosave on Amiga/DOS/Mac (ms:3064); Cyrillic chords (ms:3619); Japanese DOS VGA mode "not on a real adapter" (ms:3831); T16.4 vector drawing on the Mac "builds but is not yet seen" (ms:2204-2205) (S each)
- Real-model translate: T32.1 says the Pi's real model "not yet tried" (ms:4449); T32.2/32.3 runs used the fake/test model. Memory notes `--llm-translate-model gemma2:9b` not yet set on the Pi. (S)
- `qcc` exits 0 when a header is missing -- a build must check each object exists (ms:4708-4709); worth confirming `make ql` does. (S)

### 5. Docs out of date
- CLAUDE.md "Testing Baseline": says 435/438 (or full sweep); today it is 954/954. (S)
- CLAUDE.md gate paragraph: "All five emulator gates run green as of 2026-10-28" -- nearly two months old; omits unix matrix and QL gates. (S)
- CLAUDE.md architecture: lists `platform/text` for DOS and Unix only; `platform/ql` (sys_ql.c, text_machine.h) now uses it too, and `platform/motif` (xretrowp) is not mentioned. "Only the app shells ... are still here" is also no longer literal (sys_*.c, text_machine.h). (S)
- README "What's planned" (README.md:178-197) still lists M28 Motif as planned (done 2026-12-11); nothing from M30-M38. (S)
- README backend table (README.md:166-175) has no Sinclair QL row (QL build section exists at README.md:305-314), no ReAction/GadTools mention; "Released ... Cyrillic, Japanese and the Unix build are on master" -- the QL and M29-M32 too. (S)
- offload/gateway/ollama_gateway.c:27-29: "IMAGE (which NO gateway anywhere in this repo implements)" -- offload/gateway/image_gateway.py implements it. (S)
- ms:3813-3814 (T27.4) "the gateway's dictionary is not yet on the Pi" -- contradicted by ms:3866 ("went onto the Pi with the M27 push, 2026-12-03"). (S)
- ms:3670-3671 (T26.5) "language tags reach the Pi only when docx_writer.py is deployed" -- deployed 2026-12-03 per the M26 push notes. (S)
- ms:3502 (T25.1) "Not yet on the Pi (T25.2)" -- superseded by T25.2 ticked. (S)
- ms:4413 (T31.2) "No separate print gate runs DOS" -- dos-print-ci exists since 2026-12-15. (S)
- ms:160 (T4.1) "only the first menu title renders -- not yet safely fixed" -- resolved later (ms:786); historical, harmless.

### 6. Decisions pending the user
- Tick T36.6 (measured and decided). ms:4690-4709
- T36.7: accept sQLux-only for the sheet, or keep it open until a MAME card with >768K and a floppy exists (or test on the MiSTer QL core, which hangs on C68 programs: upstream QL_MiSTer issues #10/#11 posted 2026-12-19, per memory). ms:4714-4722
- T24.6: the user's own look at the .docx in Word 2021. ms:3467
- T20.2 / ms:2816-2817: "Decide one rule -- the caller offers Cancel, or the backend does -- for every port" (Atari radio list + Cancel unchecked). No later resolution found.
- T31.2: tick once dos-print-ci is run against the overlaid build.
- A release: v0.40.0 (2026-12-25) carries the ST, Amiga (MUI), Mac and DOS; Unix, ReAction/GadTools, EFL and the QL are still source only.
- Unix licence: settled 2026-12-25 (platform/unix/sysv_rt.c, GPL-2.0-or-later).
- Pi: set `--llm-translate-model gemma2:9b` (memory; a deploy needs the user's yes). 
- M35 Helios and M38 RetroWP-lite: unscoped "future" milestones awaiting a go.
- T25.4: Hailo Whisper is "if it can be had" -- try, or close as CPU-stays.
