/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_KBDLAYOUT_H
#define WP_KBDLAYOUT_H

#include "types.h"
#include "keyevent.h"
#include "romaji.h"

/* Typing another script (M24 T24.5 Greek, M26 T26.3 Cyrillic): a
   keyboard layout, as a filter on key events. Switched on, a typed
   Latin character becomes what the chosen layout puts on that key.

   Greek is the standard Greek layout that Greek keyboards have carried
   since the IBM 319, and that X11's "gr" and Windows' Greek share
   (a -> alpha, u -> theta, w -> final sigma, q -> ';'), with ';' and ':'
   the two dead keys, tonos and dialytika, which accent the vowel typed
   next. Russian is the ЙЦУКЕН layout as Windows has it (X11's
   "ru(winkeys)": q -> й, '[' -> х, '/' -> '.', Shift+3 -> №), and
   Ukrainian the same with its own letters (X11's "ua(winkeys)": s -> і,
   ']' -> ї, '\'' -> є, '\\' -> ґ, '`' -> the apostrophe).
   docs/multilingual.md ("Typing") gives the tables.

   It works on characters, not key positions, so the letters follow the
   machine's own Latin keyboard: on an AZERTY machine alpha is on the key
   marked A. Every backend already reports the character, and the Greek
   layout is mostly phonetic, so that is the friendlier rule there; the
   Cyrillic layouts are positional, so they are exactly right on a US or
   UK machine, and on a German one Y and Z trade places.

   Platform-free: what switches it (each machine's own chord) and when a
   key is text rather than a command are the caller's business
   (platform/common/keymap.c). */

typedef enum {
    WP_KBD_LATIN = 0,     /* the machine's own: the filter off */
    WP_KBD_GREEK,
    WP_KBD_RUSSIAN,
    WP_KBD_UKRAINIAN,
    WP_KBD_HIRAGANA,      /* Japanese by romaji (romaji.h), M27 T27.3 */
    WP_KBD_KATAKANA,
    WP_KBD_COUNT
} wp_kbd_layout;

#define WP_KBD_TONOS     1u
#define WP_KBD_DIALYTIKA 2u

typedef struct {
    u8 on;      /* wp_bool: typing in `layout` */
    u8 layout;  /* wp_kbd_layout, never WP_KBD_LATIN: the one switched to */
    u8 dead;    /* WP_KBD_TONOS/DIALYTIKA: Greek accents waiting for a vowel */
    wp_romaji ro; /* Japanese: romaji letters waiting to make a kana */
} wp_kbdlayout;

/* What one key may type at most (romaji's held letters and the key). */
#define WP_KBD_OUT WP_ROMAJI_OUT

/* Off, with Greek the layout a switch turns on. */
void wp_kbdlayout_init(wp_kbdlayout *kb);

/* Drops a waiting accent and any held romaji. */
void wp_kbdlayout_drop(wp_kbdlayout *kb);

/* The romaji letters held (ASCII, NUL-ended in buf of cap bytes), for
   the status line; "" when none. */
void wp_kbdlayout_pending(const wp_kbdlayout *kb, char *buf, u32 cap);

/* Switches the chosen layout on or off; a pending accent is dropped. */
void wp_kbdlayout_set(wp_kbdlayout *kb, wp_bool on);

/* Chooses a layout and switches it on; WP_KBD_LATIN switches off and
   keeps the layout a switch turns on. */
void wp_kbdlayout_choose(wp_kbdlayout *kb, wp_kbd_layout layout);

/* What is being typed now: WP_KBD_LATIN when off. */
wp_kbd_layout wp_kbdlayout_current(const wp_kbdlayout *kb);

/* A layout's name for a menu ("Greek"), and its mark for the status
   line, as Greek and Russian keyboards mark it (UTF-8: "ΕΛ", "РУ",
   "УК"; "" for Latin). */
const char *wp_kbdlayout_name(wp_kbd_layout layout);
const char *wp_kbdlayout_mark(wp_kbd_layout layout);

/* Feeds one key and writes what to type in its place to out[]: none
   (an accent key, waiting for its vowel; romaji letters not yet a
   kana), one key, or more (an accent that does not go on the letter
   after it is typed on its own, then the letter; held romaji that made
   nothing, then the key). A key that is not typing -- a special key, or
   one with Ctrl or Alt held -- passes through, dropping a pending
   accent, or after the held romaji typed as they are (a lone n as ん);
   Backspace with romaji held takes the last letter back and is not
   passed on. Switched off, every key passes through. Answers how many
   it wrote. */
u32 wp_kbdlayout_feed(wp_kbdlayout *kb, wp_key_event in, wp_key_event out[WP_KBD_OUT]);

/* The character `layout` types for the Latin character `cp`, or `cp`
   itself when that key types the same (digits, and for Greek its two
   accent keys ';' and ':'). */
u32 wp_kbdlayout_letter(wp_kbd_layout layout, u32 cp);

#endif /* WP_KBDLAYOUT_H */
