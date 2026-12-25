/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_DOCS_H
#define WP_DOCS_H
/* Several documents open at once (Atari Works' Activate Document).
 *
 * One document is the current one, and it is always the one at ctx->doc:
 * every shell, dialog and command goes on working on that alone. The
 * others are parked. Bringing one back EXCHANGES it with the current one,
 * field by field, so switching needs no memory and cannot fail halfway.
 *
 * What goes with a document: its text and undo, the caret, marks and
 * selection, the scroll position, the input style, its file, its recovery
 * copy and what autosave knows of it. What stays with the writer: the
 * clipboard, and a keymap's own register (vi's yank, Emacs' kill,
 * WordPerfect's block), so text goes from one document to another.
 *
 * RECOVERY. Each open document has a recovery file of its own, the
 * shell's name with its last letter a digit from the second on
 * (RETROWP.REC, RETROWP.RE1, ...). A document with unsaved changes is
 * written to its file as it is parked, when autosave is on: a parked one
 * cannot change, so it then needs no more looking after.
 *
 * A shell turns this on with ctx->keep_open. Without it New and Open
 * replace the document, asking first, as they always did. */

#include "types.h"
#include "platform.h"
#include "format_rtf.h"

struct wp_app_ctx;

#define WP_DOCS_MAX 8u      /* open at once, the current one included */

/* How many are open: 1 with nothing parked. */
u32 wp_docs_open(const struct wp_app_ctx *ctx);

/* New and Open, before anything is chosen: may another document come?
   Asks about unsaved changes only where the document would be replaced
   (keep_open off), and says so when WP_DOCS_MAX are open. */
wp_bool wp_docs_ask(struct wp_app_ctx *ctx);

/* New and Open, with the new document ready: parks the current one, so
   wp_action_replace_document frees nothing. A document with no file and
   no changes (the start-up text, a New never typed in) is not worth
   keeping and is left to be replaced. Not WP_OK: the writer has been
   told, and nothing has changed. */
wp_status wp_docs_make_room(struct wp_app_ctx *ctx);

/* Brings the open document that came from `path` to the front, if one
   did. WP_FALSE: none did, or it is the current one. */
wp_bool wp_docs_show_path(struct wp_app_ctx *ctx, const char *path);

/* File > Documents...: the list of them, to choose from. */
wp_status wp_docs_dialog(struct wp_app_ctx *ctx);

/* The current document is settled (the writer has been asked): free it
   and show the one used before it. WP_FALSE: there was no other, and
   nothing has changed. */
wp_bool wp_docs_close(struct wp_app_ctx *ctx);

/* Leaving: asks about each document with unsaved changes, by name when
   more than one is open. WP_TRUE: all are settled, their recovery copies
   gone. WP_FALSE: the writer said no, and every one is as it was. */
wp_bool wp_docs_leave(struct wp_app_ctx *ctx);

/* The system ends the program: every parked document's unsaved changes
   in its recovery file. Never asks anything. */
wp_bool wp_docs_recovery_write(struct wp_app_ctx *ctx, wp_image_source *img_src);

/* Runs fn with each parked document in turn as the current one. */
void wp_docs_each(struct wp_app_ctx *ctx, void (*fn)(struct wp_app_ctx *ctx, void *user), void *user);

/* At exit: frees the parked documents (the shell frees its own). */
void wp_docs_free(struct wp_app_ctx *ctx);

#endif /* WP_DOCS_H */
