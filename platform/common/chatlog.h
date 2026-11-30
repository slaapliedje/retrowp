/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_CHATLOG_H
#define WP_CHATLOG_H

#include "types.h"
#include "help_doc.h"
#include "help_view.h"
#include "keyevent.h"

/* The Chat window's transcript: each question and the gateway's reply,
   newest last, kept in one buffer of WP_CHATLOG_MAX bytes that drops its
   oldest exchanges to make room. It is held as the source of a one-node
   help document (help_doc.h) and drawn by the help pager
   (wp_help_view_paint), so a port's Chat window is a window that paints
   `view` -- the wrapping, painting and scrolling are the pager's.

   Text from the writer or the model never becomes help markup: a line
   the parser would read as a link (`{label|target}`) or the end of the
   node (`@endnode`) is altered by one character before it is kept.

   The window is also where the writer asks: a one-line input
   (wp_chatlog_input_feed) whose question goes to the gateway as a prompt
   (wp_chatlog_prompt) that carries the conversation so far -- the
   gateway answers each request on its own, so the earlier exchanges that
   fit travel with every question -- and, when the writer chose some of
   the document to ask about, that text (wp_chatlog_set_about).

   Nothing is allocated until the first exchange; wp_chatlog_free gives
   it all back. Same build discipline as help_view.h: platform.h only,
   never a native header. */

#define WP_CHATLOG_MAX          4096u /* the transcript's bytes, markup included */
#define WP_CHATLOG_QUESTION_MAX  200u /* a question past this is shown cut, with "..." */
#define WP_CHATLOG_ENTRIES_MAX    32u
#define WP_CHATLOG_INPUT_MAX     WP_CHATLOG_QUESTION_MAX /* the input line's bytes */
#define WP_CHATLOG_PROMPT_MAX   2000u /* the gateway's chat prompt (llm_gateway.py) */
#define WP_CHATLOG_ABOUT_MAX    1600u /* the text asked about, leaving room for the question */

typedef struct {
    u8 *src;                      /* "@node Chat\n" then the exchanges; NULL before the first */
    u32 len;
    u32 entry_start[WP_CHATLOG_ENTRIES_MAX]; /* where each kept exchange begins in src */
    u32 entry_count;
    wp_help_doc doc;
    wp_bool parsed;
    wp_help_view_state view;      /* what a port paints; its doc is &doc once parsed */
    u8 input[WP_CHATLOG_INPUT_MAX]; /* the question being typed, UTF-8 */
    u32 input_len;
    u8 *about;                    /* the document text asked about, or NULL */
    u32 about_len;
} wp_chatlog;

typedef enum {
    WP_CHATLOG_KEY_IGNORED = 0, /* not the input's: the port may give it to the document */
    WP_CHATLOG_KEY_CHANGED,     /* the input changed: repaint it */
    WP_CHATLOG_KEY_SEND,        /* Return with a question typed: ask it */
    WP_CHATLOG_KEY_LEAVE        /* Escape on an empty input: back to the document */
} wp_chatlog_key;

void wp_chatlog_init(wp_chatlog *log);

/* Adds one exchange -- the question as "> " and its text, then the reply,
   then a blank line -- dropping the oldest until it fits; a reply too big
   for the whole buffer is cut. Parses the transcript again and leaves
   the view at its top; the caller scrolls to the end once it knows its
   width (wp_chatlog_scroll_to_end). On WP_NOMEM the new exchange is not
   kept (any older ones dropped to make room for it are gone too). */
wp_status wp_chatlog_add(wp_chatlog *log, const u8 *question, u32 question_len,
                         const u8 *reply, u32 reply_len);

/* Puts the newest rows at the bottom of a view rows_visible tall. */
void wp_chatlog_scroll_to_end(wp_chatlog *log, plat_font *font, i32 content_width_twips, u32 rows_visible);

/* One key for the input line: a printable character is added (while it
   fits), Backspace takes the last character away, Escape empties the
   line or, already empty, asks to leave, Return asks to send. Anything
   else is not the input's. */
wp_chatlog_key wp_chatlog_input_feed(wp_chatlog *log, wp_key_event ev);

/* The text the questions are about, copied; NULL or 0 forgets it.
   WP_RANGE (and nothing kept) past WP_CHATLOG_ABOUT_MAX, WP_NOMEM. */
wp_status wp_chatlog_set_about(wp_chatlog *log, const u8 *text, u32 len);

/* The gateway's prompt for question: the conversation so far (as many of
   the newest exchanges, whole, as fit), the text asked about, then the
   question. Same two-call sizing as wp_document_extract_text is NOT
   offered: out is WP_CHATLOG_PROMPT_MAX bytes or more. WP_RANGE if the
   question and the text asked about alone do not fit. */
wp_status wp_chatlog_prompt(const wp_chatlog *log, const u8 *question, u32 question_len,
                            u8 *out, u32 out_cap, u32 *out_len);

void wp_chatlog_free(wp_chatlog *log);

#endif /* WP_CHATLOG_H */
