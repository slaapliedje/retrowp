/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_TYPEMACRO_H
#define WP_TYPEMACRO_H

#include "types.h"

struct wp_app_ctx;

/* Type macros (M30 T30.1): Atari Works' Font/Style/Size macros. Twenty
   named settings -- a typeface, a size and the styles -- each on a
   function key: F1-F10 are 1-10, Shift+F1-F10 are 11-20 (AtariWorks
   User's Manual 3-14; Papa's Grafik Guide p. 32). Applying one to the
   selection sets its face and size, turns its styles on and every
   other style off, as one undoable step; with nothing selected it is
   what typing gets next.

   They belong to the writer, not to a document, as Atari Works' did:
   kept in a small text file beside the configuration (RETROWP.STY
   beside RETROWP.CFG), read the first time one is wanted, written when
   one is defined. Lines are `macroN=Name|Face|Size|Styles`:

       macro1=Titles|Dutch 801 Bold|24|b
       macro3=Body Text||12|

   Face empty: the text keeps its own. Size in points (8, 10.5), empty
   or 0 to keep each run's own. Styles: b bold, i italic, u underline,
   s strikeout, + superscript, - subscript. A slot with no name is
   empty. Unknown keys and malformed lines are skipped, as the
   configuration's are.

   platform/common rule: platform.h only, no native header. */

#define WP_TYPE_MACROS     20
#define WP_TYPE_NAME_MAX   20     /* bytes, ASCII */
#define WP_TYPE_FACE_MAX   31

typedef struct {
    char name[WP_TYPE_NAME_MAX + 1];
    char face[WP_TYPE_FACE_MAX + 1];   /* "" keeps the text's own */
    i32  size_twips;                   /* 0 keeps the text's own */
    u16  flags;                        /* wp_style_flags turned on; the rest off */
} wp_type_macro;

/* Every slot empty. */
void wp_type_macros_clear(wp_type_macro *set);

/* `bytes` (the file's text) into `set`, which is cleared first. Pure. */
void wp_type_macros_parse(const u8 *bytes, u32 len, wp_type_macro *set);

/* `set` as the file's text into out; the length, or 0 if cap is too
   small. Only the slots with a name are written. Pure. */
u32 wp_type_macros_format(const wp_type_macro *set, u8 *out, u32 cap);

/* The file's path from the configuration's: its last three letters
   ("cfg", in whatever case) made "sty". WP_RANGE when config_path does
   not end in them or out is too small. */
wp_status wp_type_macros_path(const char *config_path, char *out, u32 cap);

/* The writer's macros, read from beside ctx->config_path the first
   time (none without one). The returned table is the program's own. */
wp_type_macro *wp_type_macros(struct wp_app_ctx *ctx);

/* Written back beside ctx->config_path. WP_ERR if it cannot be. */
wp_status wp_type_macros_save(struct wp_app_ctx *ctx);

/* Macro `slot` (0-19) applied: to the selection, or to what is typed
   next. An empty slot says so on the status line. */
wp_status wp_type_macro_apply(struct wp_app_ctx *ctx, u32 slot);

/* The key a slot is on, "F1" to "Shift+F10". */
const char *wp_type_macro_key(u32 slot);

/* Format > Type Macros...: the defined macros, to apply one, and
   Define... to set one up -- which key, then its name, face, size and
   styles in a form. */
wp_status wp_type_macros_dialog(struct wp_app_ctx *ctx);

/* Style sheets (M30 T30.2), Atari Works' Save/Load Format/Style. The
   macro file is a sheet: the same file can hold the named styles too
   (stylefile.h's style= lines), and RETROWP.STY is the default one.
   Format > Style Sheet... offers Load and Save. Save writes the
   writer's macros and the document's styles to a file. Load takes a
   file's macros (if it has any) as the writer's and defines its styles
   in the document, restyling the paragraphs in them; it then becomes
   the default sheet, as the last .FMT loaded did in Atari Works. */
wp_status wp_style_sheet_dialog(struct wp_app_ctx *ctx);

/* File > New: the default sheet's styles put in the new document, which
   stays unmodified. Nothing without a sheet. */
void wp_style_sheet_new_document(struct wp_app_ctx *ctx);

#endif /* WP_TYPEMACRO_H */
