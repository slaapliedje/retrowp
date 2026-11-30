/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "chatlog.h"
#include "mem_host.h"

/* The host font is fake monospace: 120 twips a codepoint at 240 twips
   (see test_help_view.c's open_test_font). */
static plat_font *chat_font(void)
{
    plat_font *f = NULL;
    (void)plat_font_open((const u8 *)"", 0, 240, 0, &f);
    return f;
}

/* A chat reply's paragraph is one source line of any length. 100 words
   of "ab" at 850 twips are two words a row ("ab ab" = 600; a third makes
   960), so 50 rows -- where the pager used to stop at its 64-token
   buffer (32 words, 16 rows) and its 16-row cap. */
void test_help_wrap_line_wraps_a_line_past_the_token_buffer(void)
{
    static u8 text[300];
    static u32 starts[80], lens[80];
    plat_font *font = chat_font();
    u32 i, rows;

    ASSERT_TRUE(font != NULL);
    for (i = 0; i < 100; i++) memcpy(text + i * 3, i == 99 ? "ab" : "ab ", i == 99 ? 2 : 3);
    rows = wp_help_wrap_line(font, text, 299, 850, starts, lens, 80);
    ASSERT_EQ_U32(rows, 50);
    for (i = 0; i < rows; i++) {
        ASSERT_EQ_U32(starts[i], i * 6);
        ASSERT_EQ_U32(lens[i], 5);
    }
    plat_font_close(font);
}

static const wp_help_line *chat_line(const wp_chatlog *log, u32 i)
{
    return &log->doc.nodes[0].lines[i];
}

static wp_bool chat_line_is(const wp_chatlog *log, u32 i, const char *want)
{
    const wp_help_line *ln = chat_line(log, i);
    return (wp_bool)(ln->kind == (u8)WP_HELP_LINE_TEXT && ln->text.length == (u32)strlen(want) &&
                     memcmp(wp_strpool_get(&log->doc.text, ln->text), want, strlen(want)) == 0);
}

/* The question, the reply's lines and a blank line; nothing the model
   writes becomes a link or ends the node. */
void test_chatlog_exchange_is_plain_text(void)
{
    static const char reply[] = "{see|Main}\r\n@endnode\nok";
    wp_chatlog log;

    wp_chatlog_init(&log);
    ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)"hi", 2, (const u8 *)reply, (u32)strlen(reply)) == WP_OK);
    ASSERT_EQ_U32(log.doc.node_count, 1);
    ASSERT_EQ_U32(log.doc.nodes[0].line_count, 5);
    ASSERT_TRUE(chat_line_is(&log, 0, "> hi"));
    ASSERT_TRUE(chat_line_is(&log, 1, "(see|Main}"));
    ASSERT_TRUE(chat_line_is(&log, 2, " @endnode"));
    ASSERT_TRUE(chat_line_is(&log, 3, "ok"));
    ASSERT_TRUE(chat_line_is(&log, 4, ""));
    ASSERT_TRUE(log.view.doc == &log.doc);
    wp_chatlog_free(&log);
}

/* A long question is shown cut, ending "...". */
void test_chatlog_long_question_is_cut(void)
{
    static u8 q[500];
    wp_chatlog log;
    const wp_help_line *ln;

    memset(q, 'x', sizeof(q));
    wp_chatlog_init(&log);
    ASSERT_TRUE(wp_chatlog_add(&log, q, (u32)sizeof(q), (const u8 *)"ok", 2) == WP_OK);
    ln = chat_line(&log, 0);
    ASSERT_EQ_U32(ln->text.length, 2 + WP_CHATLOG_QUESTION_MAX + 3);
    ASSERT_TRUE(memcmp(wp_strpool_get(&log.doc.text, ln->text) + ln->text.length - 3, "...", 3) == 0);
    wp_chatlog_free(&log);
}

/* Forty exchanges: the oldest go, the newest stay, within the buffer. */
void test_chatlog_drops_the_oldest(void)
{
    wp_chatlog log;
    char q[8], r[400];
    u32 i;

    memset(r, 'r', sizeof(r));
    wp_chatlog_init(&log);
    for (i = 0; i < 40; i++) {
        q[0] = 'q'; q[1] = (char)('0' + i / 10); q[2] = (char)('0' + i % 10);
        ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)q, 3, (const u8 *)r, (u32)sizeof(r)) == WP_OK);
        ASSERT_TRUE(log.len <= WP_CHATLOG_MAX);
    }
    /* Each exchange is "> qNN\n" + 400 + "\n\n" = 408 bytes: (4096 - 18) / 408 = 9 kept. */
    ASSERT_EQ_U32(log.entry_count, 9);
    ASSERT_TRUE(chat_line_is(&log, 0, "> q31"));
    ASSERT_TRUE(chat_line_is(&log, 3 * 8, "> q39"));
    wp_chatlog_free(&log);
}

/* A reply bigger than the whole log is kept cut, not refused. */
void test_chatlog_huge_reply_is_cut(void)
{
    static u8 r[10000];
    wp_chatlog log;

    memset(r, 'z', sizeof(r));
    wp_chatlog_init(&log);
    ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)"a", 1, (const u8 *)"b", 1) == WP_OK);
    ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)"q", 1, r, (u32)sizeof(r)) == WP_OK);
    ASSERT_EQ_U32(log.entry_count, 1);
    ASSERT_EQ_U32(log.len, WP_CHATLOG_MAX);
    ASSERT_TRUE(chat_line_is(&log, 0, "> q"));
    wp_chatlog_free(&log);
}

/* The newest rows sit at the bottom: 3 rows of 120-twip "> hi" etc. */
void test_chatlog_scroll_to_end(void)
{
    plat_font *font = chat_font();
    wp_chatlog log;
    u32 i;

    ASSERT_TRUE(font != NULL);
    wp_chatlog_init(&log);
    for (i = 0; i < 5; i++) ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)"hi", 2, (const u8 *)"yo", 2) == WP_OK);
    /* 5 x ("> hi", "yo", blank) = 15 rows. */
    ASSERT_EQ_U32(wp_help_view_row_count(font, 5000, &log.view), 15);
    wp_chatlog_scroll_to_end(&log, font, 5000, 4);
    ASSERT_EQ_U32(log.view.scroll_row, 11);
    wp_chatlog_scroll_to_end(&log, font, 5000, 40);
    ASSERT_EQ_U32(log.view.scroll_row, 0);
    wp_chatlog_free(&log);
    plat_font_close(font);
}

void test_chatlog_no_leaks(void)
{
    wp_chatlog log;

    mem_host_reset_counters();
    wp_chatlog_init(&log);
    (void)wp_chatlog_add(&log, (const u8 *)"a", 1, (const u8 *)"b", 1);
    (void)wp_chatlog_add(&log, (const u8 *)"c", 1, (const u8 *)"d", 1);
    wp_chatlog_free(&log);
    ASSERT_EQ_U32(mem_host_live_count(), 0);
}

static wp_key_event chat_key(u32 cp, u16 special, u8 mods)
{
    wp_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.codepoint = cp;
    ev.special = special;
    ev.mods = mods;
    return ev;
}

/* Typing, Backspace (a whole UTF-8 character), Return, Escape twice, and
   a Ctrl chord left for the document. */
void test_chatlog_input_line_edits(void)
{
    wp_chatlog log;

    wp_chatlog_init(&log);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0, WP_KEY_ENTER, 0)) == WP_CHATLOG_KEY_CHANGED);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key('h', 0, 0)) == WP_CHATLOG_KEY_CHANGED);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0xE9, 0, WP_MOD_SHIFT)) == WP_CHATLOG_KEY_CHANGED);
    ASSERT_EQ_U32(log.input_len, 3);                     /* "h" + e-acute's two bytes */
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0, WP_KEY_BACKSPACE, 0)) == WP_CHATLOG_KEY_CHANGED);
    ASSERT_EQ_U32(log.input_len, 1);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key('c', 0, WP_MOD_CTRL)) == WP_CHATLOG_KEY_IGNORED);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0, WP_KEY_UP, 0)) == WP_CHATLOG_KEY_IGNORED);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0, WP_KEY_ENTER, 0)) == WP_CHATLOG_KEY_SEND);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0, WP_KEY_ESCAPE, 0)) == WP_CHATLOG_KEY_CHANGED);
    ASSERT_EQ_U32(log.input_len, 0);
    ASSERT_TRUE(wp_chatlog_input_feed(&log, chat_key(0, WP_KEY_ESCAPE, 0)) == WP_CHATLOG_KEY_LEAVE);
    wp_chatlog_free(&log);
}

/* The input stops at its size, never cutting a character. */
void test_chatlog_input_line_is_bounded(void)
{
    wp_chatlog log;
    u32 i;

    wp_chatlog_init(&log);
    for (i = 0; i < WP_CHATLOG_INPUT_MAX + 10; i++) (void)wp_chatlog_input_feed(&log, chat_key(0xE9, 0, 0));
    ASSERT_EQ_U32(log.input_len, WP_CHATLOG_INPUT_MAX);  /* 200 is even: 100 whole e-acutes */
    wp_chatlog_free(&log);
}

static wp_bool has(const u8 *s, u32 n, const char *want)
{
    u32 w = (u32)strlen(want), i;
    for (i = 0; i + w <= n; i++) if (memcmp(s + i, want, w) == 0) return WP_TRUE;
    return WP_FALSE;
}

/* A first question goes as it is; with text chosen, that text comes
   first; later questions carry the exchanges before them. */
void test_chatlog_prompt_carries_the_conversation(void)
{
    static u8 out[WP_CHATLOG_PROMPT_MAX];
    wp_chatlog log;
    u32 n;

    wp_chatlog_init(&log);
    ASSERT_TRUE(wp_chatlog_prompt(&log, (const u8 *)"Hello?", 6, out, sizeof(out), &n) == WP_OK);
    ASSERT_EQ_U32(n, 6);
    ASSERT_TRUE(memcmp(out, "Hello?", 6) == 0);

    ASSERT_TRUE(wp_chatlog_set_about(&log, (const u8 *)"teh cat", 7) == WP_OK);
    ASSERT_TRUE(wp_chatlog_prompt(&log, (const u8 *)"Fix it", 6, out, sizeof(out), &n) == WP_OK);
    ASSERT_TRUE(has(out, n, "About this text:\n\"\"\"\nteh cat\n\"\"\"\n\nFix it"));
    ASSERT_TRUE(!has(out, n, "conversation"));

    ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)"Fix it", 6, (const u8 *)"the cat", 7) == WP_OK);
    ASSERT_TRUE(wp_chatlog_add(&log, (const u8 *)"Why?", 4, (const u8 *)"Spelling.\nThat is all.", 22) == WP_OK);
    ASSERT_TRUE(wp_chatlog_prompt(&log, (const u8 *)"Thanks", 6, out, sizeof(out), &n) == WP_OK);
    ASSERT_TRUE(has(out, n, "Our conversation so far:\nMe: Fix it\nYou: the cat\nMe: Why?\nYou: Spelling.\nThat is all.\n\n"));
    ASSERT_TRUE(n >= 6 && memcmp(out + n - 6, "Thanks", 6) == 0);

    /* Too little room for both exchanges: the newest is kept, whole. */
    ASSERT_TRUE(wp_chatlog_set_about(&log, NULL, 0) == WP_OK);
    ASSERT_TRUE(wp_chatlog_prompt(&log, (const u8 *)"Thanks", 6, out, 80, &n) == WP_OK);
    ASSERT_TRUE(has(out, n, "Me: Why?"));
    ASSERT_TRUE(!has(out, n, "Me: Fix it"));
    wp_chatlog_free(&log);
}

/* Text too long to ask about is refused, and so is a question that
   cannot fit beside it. */
void test_chatlog_about_is_bounded(void)
{
    static u8 big[WP_CHATLOG_ABOUT_MAX + 1], out[WP_CHATLOG_PROMPT_MAX];
    wp_chatlog log;
    u32 n;

    memset(big, 'a', sizeof(big));
    wp_chatlog_init(&log);
    mem_host_reset_counters();
    ASSERT_TRUE(wp_chatlog_set_about(&log, big, sizeof(big)) == WP_RANGE);
    ASSERT_TRUE(log.about == NULL);
    ASSERT_TRUE(wp_chatlog_set_about(&log, big, WP_CHATLOG_ABOUT_MAX) == WP_OK);
    ASSERT_TRUE(wp_chatlog_prompt(&log, big, 500, out, sizeof(out), &n) == WP_RANGE);
    wp_chatlog_free(&log);
    ASSERT_EQ_U32(mem_host_live_count(), 0);
}
