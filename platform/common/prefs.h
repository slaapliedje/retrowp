/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_PREFS_H
#define WP_PREFS_H

/* Preferences (M40 T40.6; Atari Works' own dialog): what a writer likes
 * rather than what the machine has. Kept in wp_settings and the
 * configuration file beside the rest (settings.h):
 *
 *     font=       the typeface a new document starts in ("" = the
 *                 machine's own)
 *     fontsize=   and its size, in half points (0 or absent: 12 pt)
 *     units=      inches (the default) or cm: the rulers, and every
 *                 length asked for or shown. A length typed with its own
 *                 unit is always that.
 *     dates=      dmy ("24 December 2026", the default), mdy ("December
 *                 24, 2026"), dmyn ("24/12/2026"), mdyn ("12/24/2026")
 *                 or iso ("2026-12-24"): Edit > Insert Date
 *     lineends=   lf (the default), crlf or cr: a text file's
 *
 * platform/common rules apply. */

#include "types.h"
#include "docmodel.h"
#include "settings.h"

struct wp_app_ctx;

typedef enum { WP_DATES_DMY = 0, WP_DATES_MDY, WP_DATES_DMYN, WP_DATES_MDYN, WP_DATES_ISO, WP_DATES_COUNT } wp_date_style;

/* The configuration file's words for `dates` and `lineends`. */
extern const char *const wp_prefs_date_words[WP_DATES_COUNT];
extern const char *const wp_prefs_end_words[3];

/* Puts the preferences in s into effect (wp_settings_apply calls it). */
void wp_prefs_apply(const wp_settings *s);

wp_bool wp_prefs_metric(void);

/* A document with nothing in it takes the preferred face and size as its
   default text; one with anything in it is left alone. */
void wp_prefs_new_document(const wp_settings *s, wp_document *doc);

/* The dialog; on OK put into effect, into the document if it is still
   empty, and into ctx->config_path. WP_TRUE when OK was chosen. */
wp_bool wp_prefs_dialog(struct wp_app_ctx *ctx);

#endif /* WP_PREFS_H */
