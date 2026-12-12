# Multilingual support

RetroWP's document model is Unicode: every run is UTF-8, so a document can
hold any script. What a script needs beyond that is a way in and a way out
on each machine: a keyboard to type it, letters to draw it on the screen,
a way to print it, and file formats that keep it. Greek (M24) was the first
script with all of them and Cyrillic (M26) the second; Japanese (M27) the
third. This page is where each new one is recorded.

The user's direction (2026-11-30): Greek is the pilot, and the machinery
should not be Greek-shaped. Someone may want to write in Cuneiform.

## What a script needs

Each item names where Greek's lives, so the next script knows what to
copy and what to generalise.

| | Greek's | Note for the next script |
|---|---|---|
| Keyboard | `engine/src/kbdlayout.c`: a filter in front of every scheme, chosen in Tools > Keyboard and switched from Latin by a chord per machine | Cyrillic's layouts are a table each (M26 T26.3); a layout with dead keys, as Greek's, needs code |
| Case | `engine/src/editcase.c` (Atari Works' case keys) | maps must keep the UTF-8 length; a script without case needs nothing; Cyrillic's added (M26) |
| Sentences | `wp_pos_sentence_forward` (`engine/src/motion.c`) ends on `.` `!` `?` `...` and U+037E | the Greek keyboard types `;` U+003B for the question mark, which does not end a sentence; Japanese's 。！？ end one with no space after (M27) |
| Words | `wp_wordclass_of`: every codepoint from 128 up is a letter | right for alphabets; Japanese's are runs of one script, its own classes (M27 T27.2) |
| Lines | `linebreak.c` breaks at blanks | text without spaces breaks between wide characters by `engine/src/cjkbreak.c`'s kinsoku rules (M27) |
| Screen, ST/Amiga/Mac | glyphs drawn by RetroWP (retroplat `tools/greek_glyphs.txt` into `src/script_glyphs.c`, drawn through `glyphrun.h`) | done for Cyrillic (M26 T26.1): a second drawing file and map in `tools/make_script_glyphs.py`, no code; a script of thousands of characters is a file read through a cache, `WPCJK.FNT` (retroplat `wideglyph.h`, M27); [atari-platform.md](atari-platform.md), "Greek", "Japanese" |
| Screen, DOS | code page 737, loaded while Greek is shown | Cyrillic is 866 (M26 T26.2), a second drawing file and `PAGES` entry in retroplat's `tools/make_dos_codepages.py`; [dos-platform.md](dos-platform.md), "Greek on the screen" |
| Printing | PostScript names (`engine/src/ps_greek.c`), the printers' Greek sets | Cyrillic has no PostScript face: `engine/src/ps_script.c` makes a Type 3 font, /WPCyr, from the screen drawings (M26 T26.4); Epson PC866 and PCL ISO 8859-5 as Greek's sets are switched; [formats/prn.md](formats/prn.md), "Greek"; [formats/pdf.md](formats/pdf.md) |
| Files | RTF `\u`, ODT and Word (.docx, through the gateway) carry it; plain text in Cyrillic's three old sets is recognised (M26 T26.5) | [formats/docx.md](formats/docx.md), "Unicode, Greek and the Symbol font" |

**Past U+FFFF.** UTF-8 in the model, the decoder and key events
(`wp_key_event.codepoint` is a u32) all take the whole of Unicode, so
Cuneiform (U+12000 up) can be held and typed. RTF cannot keep it yet: its
`\u` is a signed 16-bit number and `format_rtf_export.c` writes `?` for
anything above U+FFFF. Those need a UTF-16 surrogate pair, `\u` twice.
No machine has letters for it to draw, either.

## Greek

Goal of M24 (docs/milestones.md): a Greek document from Word opens, reads,
prints and saves on every machine.

### Typing (M24 T24.5)

Tools > Keyboard chooses the layout (Greek, since M26 also Russian and
Ukrainian), and the machine's chord switches between it and Latin. It is a
filter in front of every scheme, not a scheme of its own:
`engine/src/kbdlayout.c` (greekkbd.c until M26) turns a key into what the
layout's keyboard would type, and `wp_keymap_feed_key` (keymap.c) runs it
before the scheme sees the key. The state is `ctx->kbd`; it starts Latin,
as every machine's Greek keyboard does, with Greek the layout the chord
turns on until another is chosen, and is not kept in the settings.

**The layout** is the IBM 319 / X11 `gr` / Windows Greek one:

| key | a | b | c | d | e | f | g | h | i | j | k | l | m |
|-----|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Greek | α | β | ψ | δ | ε | φ | γ | η | ι | ξ | κ | λ | μ |

| key | n | o | p | q | r | s | t | u | v | w | x | y | z |
|-----|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Greek | ν | ο | π | ; | ρ | σ | τ | θ | ω | ς | χ | υ | ζ |

Capitals are the capital letters; Q is `:` and W, final sigma's key, is Σ.
`;` and `:` are dead keys, tonos and dialytika: either one, then a vowel,
gives the accented vowel (ά έ ή ί ό ύ ώ and the capitals; ϊ ϋ Ϊ Ϋ); both,
in either order, give ΐ and ΰ. An accent before a space, the same accent
twice, or an accent before a letter that cannot take it types the accent
itself (΄ ¨ ΅), then the letter. A special key or a Ctrl/Alt chord drops
a waiting accent and passes through untouched.

It works on the character the backend reports, not the key's position, so
the Greek letters follow the machine's own Latin keyboard (α on the key
marked A of an AZERTY machine). Every backend already reports characters,
and the layout is mostly phonetic, so this is also the friendlier rule.

**Where it types.** Everywhere a key is text: the status-line prompt
(headers, footers), every modeless scheme, and in vi only Insert mode and
the `/` `?` search line. vi's Normal and Visual keys are commands and its
`:` line is mostly file names, so those stay Latin -- better than a Greek
keyboard on its own would treat vi.

**The chords.** Modifier keys alone bring no key event, so each shell
watches its shift state and hands it to `wp_keymap_kbd_chord`:

| machine | the layout | Latin | how the shell sees it |
|---------|-------|-------|-----------------------|
| DOS | Alt+Right Shift | Alt+Left Shift | INT 16h AH=02h, from the idle loop; the chord is never an Alt tap that lights the menu bar |
| Atari ST | Alt+Right Shift | Alt+Left Shift | the BIOS's shift state (Kbshift), read at least every 100 ms so it is seen while idle; not evnt_multi's kstate, which TOS 1.04 leaves stale on a timer return |
| Atari 8-bit (gem4xe) | -- | -- | none: no Alt key, and Shift is readable only with no other key down; Tools > Keyboard |
| Amiga | Alt+Right Shift | Alt+Left Shift | the shift and Alt raw keys (0x60, 0x61, 0x64, 0x65) and their qualifiers |
| Mac | Command-Space | Command-Space | the key itself, ahead of MenuKey |
| Unix, in a window (xretrowp) | Alt+Right Shift | Alt+Left Shift | the modifier keys' own presses and releases; an X key event's state is the state before it, so the held set is kept from them |
| Unix, in a terminal | -- | -- | none: a terminal sends nothing for a modifier key alone; Tools > Keyboard |

The DOS chords are MS-DOS 6.22's own for its Greek keyboard (KEYB GK,
319: Latin the primary mode on Alt+Left Shift, Greek the secondary on
Alt+Right Shift). The ST, the Amiga and X have no Greek keyboard
convention of their own, so they borrow it. Command-Space is the Mac Script
Manager's key for the next keyboard; where a Greek script system is
installed it takes the key first, and that keyboard types Greek itself.

The status line shows ΕΛ after the mode while Greek is on (РУ, УК for
Russian and Ukrainian).

## Cyrillic

Goal of M26 (docs/milestones.md): a Russian or Ukrainian document is shown,
typed, printed and saved on every machine. Coverage is U+0400-045F and
Ґ ґ.

### Typing (M26 T26.3)

Russian is the ЙЦУКЕН layout as Windows has it, X11's `ru(winkeys)`, and
Ukrainian X11's `ua(winkeys)`. Each is a table in `kbdlayout.c`: for every
printable ASCII character, what the key that types it on a US keyboard
types on the layout. No dead keys.

| key | q | w | e | r | t | y | u | i | o | p | [ | ] |
|-----|---|---|---|---|---|---|---|---|---|---|---|---|
| Russian | й | ц | у | к | е | н | г | ш | щ | з | х | ъ |
| Ukrainian | й | ц | у | к | е | н | г | ш | щ | з | х | ї |

| key | a | s | d | f | g | h | j | k | l | ; | ' |
|-----|---|---|---|---|---|---|---|---|---|---|---|
| Russian | ф | ы | в | а | п | р | о | л | д | ж | э |
| Ukrainian | ф | і | в | а | п | р | о | л | д | ж | є |

| key | z | x | c | v | b | n | m | , | . | / | ` | \ |
|-----|---|---|---|---|---|---|---|---|---|---|---|---|
| Russian | я | ч | с | м | и | т | ь | б | ю | . | ё | \ |
| Ukrainian | я | ч | с | м | и | т | ь | б | ю | . | ' | ґ |

Shifted, the letters are their capitals; `?` types `,`, and the digits
2 3 4 6 7 type `"` `№` `;` `:` `?` (Russian's Shift+\ is `/`). As Greek's,
it works on characters: right on a US or UK keyboard; on a German one Y
and Z trade places, and the punctuation keys type what their characters
map to.

### The DOS screen (M26 T26.2)

Code page 866, loaded as 737 is ([dos-platform.md](dos-platform.md)).
One page is loaded at a time, so a frame counts the characters each page
would show and loads the one with the most. 866 has neither І і nor Ґ ґ:
І і show as the ROM's I i, and ґ as г, as 866's own users wrote it.

## Japanese

Goal of M27 (docs/milestones.md): a Japanese document -- kana, Kanji and
the punctuation between them -- shown, typed, printed and saved on every
machine. What makes it unlike the alphabets is its size: JIS X 0208's
6,355 Kanji and the rest are far more than a 1 MB machine can keep, and
its characters are two cells wide, with no spaces between words.

### On the screen (M27 T27.1)

**The drawings** are Shinonome 16 (public domain; retroplat
`tools/fonts/SHINONOME.txt`), converted by retroplat's
`tools/make_wide_font.py` into `WPCJK.FNT`: 6,652 glyphs (177 kana,
6,356 Kanji and the CJK punctuation and fullwidth forms), 216 KB,
big-endian, keyed by Unicode through a page directory. JIS's Greek,
Cyrillic and Latin-1 are left out: they are narrow and drawn as they
always were.

**What is wide** is Unicode's East Asian Width (Wide or Fullwidth) over
the CJK blocks, compiled into retroplat's `utf8_east_asian_wide`; the
layout, the paper metrics (an em) and the backends all ask it. It does
not depend on the file, so a document lays out the same with or without
it, and a wide character the file lacks -- Hangul, a Chinese-only
ideograph, everything when there is no file -- is an empty box of the
same width. The symbols Unicode calls Ambiguous (※ ★ → ○) stay narrow.

**The cache.** A glyph is read from the file when drawn and kept: 512
glyphs, 8-way (about 19 KB, or 256 or 128 when memory is short), with
the 3 KB page directory, all allocated the first time a wide character
is drawn and never before. A run of wide characters is drawn as one
bitmap, one `plat_draw_mono`.

**Sizes.** On square pixels a wide character fills the line's cell: the
16 rows on the ST's High resolution and the Mac. Where pixels are twice
as tall as wide -- the ST's Medium, an Amiga hires screen without
interlace -- its rows are taken in pairs, 16 columns by 8, which looks
square there: kana read well, dense Kanji are cramped. The ST's High
resolution is the mode for Japanese.

**Where the file is**: as the spelling dictionary is -- Settings'
dictionary folder (`datadir=`), else beside the program (`PROGDIR:` on the
Amiga, the application's folder on the Mac). The release archives for the
ST, the Amiga, the Mac and DOS carry it. Beside a 505 KB RETROWP.PRG it
no longer fits a 720 KB floppy: on a floppy machine it goes on a second.

**DOS** (T27.5) shows it on an EGA or VGA from the adapter's second 256
characters, the 128 wide ones a screen has most of; the rest are "[]".
Nothing is bright while they are on (bold is cyan). CGA shows "?".

Seen on screen (2026-12-02), JAPAN.TXT with kana, Kanji, 。「」, fullwidth
Latin and digits beside Latin, Greek and Cyrillic: the ST under TOS 1.04
in High and Medium, the Amiga on Kickstart 3.1, the Mac on the Performa
ROM.

### Lines, words and sentences (M27 T27.2)

`linebreak.c` keeps a run of wide text as one word, so a paragraph of any
length stays within the 512 words a paragraph may have; when it does not
fit, it is split at the last place a line may break that fits, and the
rest taken for the next line. Between two characters of which either is
wide a line may break, except where `cjkbreak.c`'s kinsoku rules forbid
it: no line starts with a closing bracket, a stop or comma, a small kana,
ー or an iteration mark, and none ends with an opening bracket. Latin
inside Japanese stays whole, and a space breaks as it always did.

**Words** are runs of one script: `wp_wordclass_of` has KANJI (with 々),
HIRAGANA and KATAKANA (with ー) classes, and the motions break where the
class changes, so 日本語のテストです is 日本語 / の / テスト / です, for
the word keys and double-click alike. The ideographic space is a blank and
the punctuation (。、「」) punctuation. **Sentences** end at 。！？ with no
space after them, past any closing brackets, and never start at a stop or
a bracket.

### Typing (M27 T27.3)

Tools > Keyboard offers **Japanese (hiragana)** and **Japanese
(katakana)**, typed by romaji as SKK and most Japanese input methods take
it (`engine/src/romaji.c`; its table is `tools/make_romaji_table.py`'s).
Hepburn and kunrei both: shi or si, chi or ti, tsu or tu, ja or zya, fu
or hu. The letters are held, not typed, until they make a kana, and shown
on the status line after the mark (あ, ア); Backspace takes one back, and
a cursor key, Enter or a Ctrl chord types what is held first.

| typed | gives |
|---|---|
| nn, n', or n before a consonant | ん (so こんにちは is konnnichiha, 新聞 shinbun) |
| a doubled consonant, tch | っ (kitte きって, matcha まっちゃ) |
| x or l before a kana | its small form (xa ぁ, ltu っ, xya ゃ) |
| fa fi fe fo, va ..., thi, dhi, tsa ... | ふぁ ..., ゔぁ ..., てぃ, でぃ, つぁ ... |
| - , . [ ] / ~ ! ? | ー 、 。 「 」 ・ 〜 ！ ？ |
| space | the ideographic space |

A letter that can start nothing (q, x on their own, then a key that
makes nothing) is typed as it is. Katakana is the same table, each kana
its katakana. Digits stay ASCII. A command's second key -- WordStar's
^K S, Emacs's C-x C-s -- is never the layout's, under any script.

### Kana into Kanji (M27 T27.4)

Under Japanese (hiragana) the kana typed since the last conversion are a
**reading**. Space puts its first Kanji in their place, Space again the
next (the status line shows which, `[2/5]`), Enter keeps it, and Escape or
Backspace puts the kana back. Any other key keeps what is there and is
typed as usual. A reading with no Kanji stays kana.

The candidates come from `WPSKK.DIC`, SKK-JISYO.M converted by
`tools/make_kana_dict.py` (8,346 readings, 198 KB), searched on disk:
only a 1.2 KB index stays in memory and a lookup reads one 2 KB block.
A reading is looked up whole, else as a stem and an ending of up to three
kana (食べる from たb, 美しい from うつくs, 思います from おもu). The
bigger SKK-JISYO.ML or .L go through the same tool for a hard disk, and
with a link up the gateway's dictionary (`--kana-dict`, OFFLOAD_KANA) is
asked first.

### Paper (M27 T27.6)

PostScript draws the characters a job uses as Type 3 fonts
(`engine/src/ps_wide.c`); Epson prints them as 24-pin graphics and PCL as
raster, two cells each; GDOS as it does Greek. PDF uses a Japanese face on
the gateway. The plain and Amiga printers get "??", and so do the
character printers' headers and footers.

### Files (M27 T27.7)

Plain text in Shift-JIS, EUC-JP and ISO-2022-JP opens as what it is
(`engine/src/jis.c`, with `WPJIS.TBL` kept as the dictionary is); RTF's
`\fcharset128` pairs are read and `\u` written; .docx runs carry an
eastAsia face and ja-JP. Export to text stays UTF-8.
