# Multilingual support

RetroWP's document model is Unicode: every run is UTF-8, so a document can
hold any script. What a script needs beyond that is a way in and a way out
on each machine: a keyboard to type it, letters to draw it on the screen,
a way to print it, and file formats that keep it. Greek (M24) was the first
script with all of them and Cyrillic (M26) the second; this page is where
each new one is recorded.

The user's direction (2026-11-30): Greek is the pilot, and the machinery
should not be Greek-shaped. Someone may want to write in Cuneiform.

## What a script needs

Each item names where Greek's lives, so the next script knows what to
copy and what to generalise.

| | Greek's | Note for the next script |
|---|---|---|
| Keyboard | `engine/src/kbdlayout.c`: a filter in front of every scheme, chosen in Tools > Keyboard and switched from Latin by a chord per machine | Cyrillic's layouts are a table each (M26 T26.3); a layout with dead keys, as Greek's, needs code |
| Case | `engine/src/editcase.c` (Atari Works' case keys) | maps must keep the UTF-8 length; a script without case needs nothing; Cyrillic's added (M26) |
| Sentences | `wp_pos_sentence_forward` (`engine/src/motion.c`) ends on `.` `!` `?` `...` and U+037E | the Greek keyboard types `;` U+003B for the question mark, which does not end a sentence |
| Words | `wp_wordclass_of`: every codepoint from 128 up is a letter | right for alphabets; a script without spaces between words needs more |
| Screen, ST/Amiga/Mac | glyphs drawn by RetroWP (retroplat `tools/greek_glyphs.txt` into `src/script_glyphs.c`, drawn through `glyphrun.h`) | done for Cyrillic (M26 T26.1): a second drawing file and map in `tools/make_script_glyphs.py`, no code; [atari-platform.md](atari-platform.md), "Greek" |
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

The DOS chords are MS-DOS 6.22's own for its Greek keyboard (KEYB GK,
319: Latin the primary mode on Alt+Left Shift, Greek the secondary on
Alt+Right Shift). The ST and the Amiga have no Greek keyboard convention
of their own, so they borrow it. Command-Space is the Mac Script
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

