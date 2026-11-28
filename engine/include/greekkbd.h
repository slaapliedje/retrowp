/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_GREEKKBD_H
#define WP_GREEKKBD_H

#include "types.h"
#include "keyevent.h"

/* Typing Greek (M24 T24.5): the Greek keyboard layout, as a filter on
   key events. Switched on, a typed Latin letter becomes the Greek one
   the standard Greek layout puts on that key (a -> alpha, u -> theta,
   w -> final sigma, q -> ';'), and the ';' and ':' keys become the two
   dead keys, tonos and dialytika, which accent the vowel typed next.
   The layout is the one Greek keyboards have carried since the IBM 319
   and that X11's "gr" and Windows' Greek share; docs/keymaps.md
   ("Typing Greek") gives the table.

   It works on characters, not key positions, so the letters follow the
   machine's own Latin keyboard: on an AZERTY machine alpha is on the key
   marked A. Every backend already reports the character, and the Greek
   layout is mostly phonetic, so that is also the friendlier rule.

   Platform-free: what switches it on (each machine's own chord) and when
   a key is text rather than a command are the caller's business
   (platform/common/keymap.c). */

#define WP_GREEKKBD_TONOS     1u
#define WP_GREEKKBD_DIALYTIKA 2u

typedef struct {
    u8 on;    /* wp_bool: Greek typing is switched on */
    u8 dead;  /* WP_GREEKKBD_* bits: the accents waiting for a vowel */
} wp_greekkbd;

void wp_greekkbd_init(wp_greekkbd *kb);

/* Switches Greek typing on or off; a pending accent is dropped. */
void wp_greekkbd_set(wp_greekkbd *kb, wp_bool on);

/* Feeds one key and writes what to type in its place to out[]: none
   (an accent key, waiting for its vowel), one key, or two (an accent
   that does not go on the letter after it is typed on its own, then the
   letter). A key that is not typing -- a special key, or one with Ctrl
   or Alt held -- passes through unchanged and drops a pending accent.
   Switched off, every key passes through. Answers how many it wrote. */
u32 wp_greekkbd_feed(wp_greekkbd *kb, wp_key_event in, wp_key_event out[2]);

/* The Greek character for a Latin letter on this layout, or `cp` itself
   when the key has no Greek letter (digits, punctuation, ';' and ':'). */
u32 wp_greekkbd_letter(u32 cp);

#endif /* WP_GREEKKBD_H */
