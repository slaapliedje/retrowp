/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PS_SCRIPT_H
#define WP_PS_SCRIPT_H

#include "types.h"

/* Cyrillic in PostScript (M26 T26.4). No standard PostScript face has
   it -- Greek has Symbol (ps_greek.h); Cyrillic has nothing -- so its
   letters go as a Type 3 font, /WPCyr, drawn from the bitmaps the
   screens draw (retroplat's glyphrun.h tables, 8x16), and /WPCyrO, its
   oblique for italic. A letter the shape of a Latin one (А, е, у ...)
   is that Latin letter in the text face, so most of a line keeps the
   printer's own outlines. The numero sign (№) is drawn too. Used by page
   printing (platform/common/psdev.c) and the PostScript character grid
   (engine/src/format_prn.c, which shows it as /WPCyrG, its codes 128
   higher). A later script whose drawings join glyphrun's tables comes
   through here too: widen wp_ps_script's range. */

/* WP_TRUE when cp is such a character. Then *code is its letter's byte
   in /WPCyr, or 0 when the letter is *latin (Unicode) in the text face;
   *over is an accent's byte in /WPCyr, drawn centred over the letter
   (Й, ё), or 0. */
wp_bool wp_ps_script(u32 cp, u8 *code, u8 *over, u32 *latin);

/* WP_TRUE when utf8 has a character wp_ps_script takes. */
wp_bool wp_ps_script_in(const u8 *utf8, u32 len);

/* Writes the definitions of /WPCyr and /WPCyrO (which needs the
   prolog's RO, defined before it): every letter and accent the
   Cyrillic block uses, and №, each an 8x16 imagemask, a pixel 0.06 em -- the
   drawings' 12-row capitals are 0.72 em, Helvetica's and Times' own --
   spaced by its ink and a pixel, as glyphrun spaces them beside a
   proportional face. About 4 KB. */
typedef void (*wp_ps_put_fn)(void *user, const char *s, u32 n);
void wp_ps_script_font(wp_ps_put_fn put, void *user);

#endif /* WP_PS_SCRIPT_H */
