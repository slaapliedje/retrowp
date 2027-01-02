/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_MERGEVIEW_H
#define WP_MERGEVIEW_H
/* A mail merge's data shown in place of its field names (Atari Works'
 * Show Data and Show Field Names; M40 T40.10).
 *
 * While a record is shown the document's text IS the record's
 * (merge.h's apply), so nothing may change, save or keep the document
 * until the names are back. Every way in goes through one of these:
 *
 *   a key          wp_keymap_feed_key asks wp_merge_view_key first
 *   a command      each shell's invoke_action calls wp_merge_view_before
 *   the mouse      moving pictures, tabs and indents (actions.c) calls
 *                  wp_merge_view_names; a click only moves the caret
 *   a save         wp_action_save_file calls wp_merge_view_names
 *   another document  docs.c and wp_action_replace_document, the same
 *   autosave, and the system ending the program: wp_recovery_write puts
 *                  the names back for the copy, then shows the data again
 *
 * Printing prints the record shown. One document shows its data at a
 * time: the current one. */

#include "types.h"
#include "merge.h"
#include "keyevent.h"

struct wp_app_ctx;

/* Shows `record` of *data, which is taken over (and freed on failure).
   WP_RANGE when no field of the document is in the data. */
wp_status wp_merge_view_show(struct wp_app_ctx *ctx, wp_merge_data *data, u32 record);

wp_bool wp_merge_view_on(void);

/* The record shown, from 0, and how many there are. */
u32 wp_merge_view_record(u32 *count_out);

/* `by` records on (or back), round from the last to the first. */
void wp_merge_view_step(struct wp_app_ctx *ctx, i32 by);

/* Back to the field names; the caret and the selection stay with their
   text. Nothing when they are shown already. */
void wp_merge_view_names(struct wp_app_ctx *ctx);

/* Before a command (a wp_action_id): back to the names, unless it only
   looks -- the View and Help menus, Print, and Mail Merge itself. */
void wp_merge_view_before(struct wp_app_ctx *ctx, u32 action_id);

/* A key: Tab and Shift+Tab step, Esc shows the names, the arrows and
   their like move the caret. WP_TRUE: it was for this, and is done with.
   Any other key finds the names back, and does what it always does. */
wp_bool wp_merge_view_key(struct wp_app_ctx *ctx, wp_key_event ev);

/* The names back for a moment, with the record kept (wp_recovery_write). */
void wp_merge_view_suspend(struct wp_app_ctx *ctx);
void wp_merge_view_resume(struct wp_app_ctx *ctx);

#endif /* WP_MERGEVIEW_H */
