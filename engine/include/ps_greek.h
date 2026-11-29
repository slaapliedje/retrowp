/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PS_GREEK_H
#define WP_PS_GREEK_H

#include "types.h"

/* Greek in PostScript: every PostScript printer has the Symbol font,
   whose letters A-Z and a-z are the Greek alphabet (Alpha at 'A',
   final sigma at 'V'). It has no accents, so an accented letter is its
   bare letter in Symbol and the accent is the text face's own (Latin-1's
   acute and dieresis), drawn over a small letter and before a capital's
   tonos -- the Greek way. Used by format_prn's PostScript driver and by
   page printing (platform/common/psdev.c). */

#define WP_PSGK_ACUTE    0x01u   /* tonos */
#define WP_PSGK_DIERESIS 0x02u   /* dialytika */
#define WP_PSGK_CAPITAL  0x04u   /* the letter is a capital: its tonos
                                    goes before it, its dialytika higher */

/* WP_TRUE when Symbol draws `cp`: its byte in Symbol's own encoding into
   *sym, and its WP_PSGK_* accents into *accents (0 for a bare letter). */
wp_bool wp_ps_greek(u32 cp, u8 *sym, u8 *accents);

#endif /* WP_PS_GREEK_H */
