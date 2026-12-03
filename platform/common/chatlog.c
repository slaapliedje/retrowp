/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "platform.h"
#include "chatlog.h"
#include "utf8.h"

static const char chatlog_header[] = "@node Chat \"Chat\"\n";
#define CHATLOG_HEADER_LEN ((u32)sizeof(chatlog_header) - 1)

void wp_chatlog_init(wp_chatlog *log)
{
    memset(log, 0, sizeof(*log));
    wp_help_view_init(&log->view, NULL, 0);
}

/* One line of the writer's or the model's text, with prefix in front,
   never readable as help markup: a leading '{' (a link, `{label|target}`)
   becomes '(', and a line starting '@' (`@endnode`) gets a space before
   it. Writes at most prefix_len + 1 + len + 1 bytes. */
static u32 put_line(u8 *out, const char *prefix, const u8 *text, u32 len)
{
    u32 n = (u32)strlen(prefix), i = 0, k;

    memcpy(out, prefix, n);
    while (i < len && text[i] == ' ') i++;
    if (n == 0 && i < len && text[i] == '@') out[n++] = ' ';
    for (k = 0; k < len; k++) {
        u8 c = text[k];
        if (c == '\r' || c == '\n') c = ' ';
        if (k == i && c == '{') c = '(';
        out[n++] = c;
    }
    out[n++] = '\n';
    return n;
}

/* The longest prefix of [s, s+len) no longer than max that does not end
   inside a UTF-8 character. */
static u32 utf8_cut(const u8 *s, u32 len, u32 max)
{
    if (len <= max) return len;
    while (max > 0 && (s[max] & 0xC0u) == 0x80u) max--;
    return max;
}

/* The exchange as transcript lines, into a buffer of its own. */
static u8 *build_entry(const u8 *q, u32 qlen, const u8 *r, u32 rlen, u32 *out_len)
{
    u32 qshown = utf8_cut(q, qlen, WP_CHATLOG_QUESTION_MAX);
    u32 cap = qshown + 8u + 2u * rlen + 4u, n, start = 0, i;
    u8 *e = (u8 *)mem_alloc(cap);
    u8 qline[WP_CHATLOG_QUESTION_MAX + 3u];

    if (e == NULL) return NULL;
    memcpy(qline, q, qshown);
    if (qshown < qlen) { memcpy(qline + qshown, "...", 3); qshown += 3; }
    n = put_line(e, "> ", qline, qshown);
    for (i = 0; i <= rlen; i++) {
        if (i == rlen || r[i] == '\n') {
            u32 l = i - start;
            if (l > 0 && r[start + l - 1] == '\r') l--;
            n += put_line(e + n, "", r + start, l);
            start = i + 1;
        }
    }
    e[n++] = '\n';                                    /* a blank line after each exchange */
    *out_len = n;
    return e;
}

static void drop_oldest(wp_chatlog *log)
{
    u32 from = log->entry_start[0];
    u32 to = log->entry_count > 1 ? log->entry_start[1] : log->len;
    u32 gone = to - from, i;

    memmove(log->src + from, log->src + to, log->len - to);
    log->len -= gone;
    for (i = 1; i < log->entry_count; i++) log->entry_start[i - 1] = log->entry_start[i] - gone;
    log->entry_count--;
}

wp_status wp_chatlog_add(wp_chatlog *log, const u8 *question, u32 question_len,
                         const u8 *reply, u32 reply_len)
{
    const u32 room = WP_CHATLOG_MAX - CHATLOG_HEADER_LEN;
    u32 elen;
    u8 *e;
    wp_help_doc fresh;

    if (log->src == NULL) {
        log->src = (u8 *)mem_alloc(WP_CHATLOG_MAX);
        if (log->src == NULL) return WP_NOMEM;
        memcpy(log->src, chatlog_header, CHATLOG_HEADER_LEN);
        log->len = CHATLOG_HEADER_LEN;
    }
    e = build_entry(question, question_len, reply, reply_len, &elen);
    if (e == NULL) return WP_NOMEM;
    if (elen > room) {                                 /* bigger than the whole log: its start */
        elen = utf8_cut(e, elen, room - 2u);
        e[elen++] = '\n';
        e[elen++] = '\n';
    }
    while (log->entry_count > 0 &&
           (log->len + elen > WP_CHATLOG_MAX || log->entry_count == WP_CHATLOG_ENTRIES_MAX)) {
        drop_oldest(log);
    }
    log->entry_start[log->entry_count++] = log->len;
    memcpy(log->src + log->len, e, elen);
    log->len += elen;
    mem_free(e);

    if (wp_help_doc_parse(log->src, log->len, &fresh) != WP_OK) {
        log->len = log->entry_start[--log->entry_count];   /* as it was, less what was dropped */
        /* The document points into src (help_doc.h), and dropping the
           oldest exchange moved what follows it: the old one is no good. */
        if (log->parsed) wp_help_doc_free(&log->doc);
        log->parsed = WP_FALSE;
        wp_help_view_init(&log->view, NULL, 0);
        return WP_NOMEM;
    }
    if (log->parsed) wp_help_doc_free(&log->doc);
    log->doc = fresh;
    log->parsed = WP_TRUE;
    wp_help_view_init(&log->view, &log->doc, 0);
    return WP_OK;
}

void wp_chatlog_scroll_to_end(wp_chatlog *log, plat_font *font, i32 content_width_twips, u32 rows_visible)
{
    u32 rows = wp_help_view_row_count(font, content_width_twips, &log->view);
    log->view.scroll_row = rows > rows_visible ? rows - rows_visible : 0;
}

wp_chatlog_key wp_chatlog_input_feed(wp_chatlog *log, wp_key_event ev)
{
    if (ev.special == (u16)WP_KEY_ENTER) {
        return log->input_len > 0 ? WP_CHATLOG_KEY_SEND : WP_CHATLOG_KEY_CHANGED;
    }
    if (ev.special == (u16)WP_KEY_ESCAPE) {
        if (log->input_len == 0) return WP_CHATLOG_KEY_LEAVE;
        log->input_len = 0;
        return WP_CHATLOG_KEY_CHANGED;
    }
    if (ev.special == (u16)WP_KEY_BACKSPACE) {
        if (log->input_len == 0) return WP_CHATLOG_KEY_CHANGED;
        do log->input_len--; while (log->input_len > 0 && (log->input[log->input_len] & 0xC0u) == 0x80u);
        return WP_CHATLOG_KEY_CHANGED;
    }
    if (ev.special == (u16)WP_KEY_NONE && ev.codepoint >= 0x20u && ev.codepoint != 0x7Fu &&
        (ev.mods & (u8)(WP_MOD_CTRL | WP_MOD_ALT)) == 0) {
        u8 enc[4];
        u32 n = utf8_encode(ev.codepoint, enc);
        if (n > 0 && log->input_len + n <= WP_CHATLOG_INPUT_MAX) {
            memcpy(log->input + log->input_len, enc, n);
            log->input_len += n;
        }
        return WP_CHATLOG_KEY_CHANGED;
    }
    return WP_CHATLOG_KEY_IGNORED;
}

wp_status wp_chatlog_set_about(wp_chatlog *log, const u8 *text, u32 len)
{
    u8 *copy = NULL;

    if (text != NULL && len > 0) {
        if (len > WP_CHATLOG_ABOUT_MAX) return WP_RANGE;
        copy = (u8 *)mem_alloc(len);
        if (copy == NULL) return WP_NOMEM;
        memcpy(copy, text, len);
    }
    if (log->about != NULL) mem_free(log->about);
    log->about = copy;
    log->about_len = copy != NULL ? len : 0;
    return WP_OK;
}

static const char prompt_history[] = "Our conversation so far:\n";
static const char prompt_me[] = "Me: ";
static const char prompt_you[] = "You: ";
static const char prompt_about[] = "About this text:\n\"\"\"\n";
static const char prompt_about_end[] = "\n\"\"\"\n\n";
#define PLEN(s) ((u32)sizeof(s) - 1)

/* Exchange i of the transcript as its question line (without "> ") and
   its reply (the lines after it, without the blank line that ends it). */
static void entry_parts(const wp_chatlog *log, u32 i, const u8 **q, u32 *ql, const u8 **r, u32 *rl)
{
    u32 from = log->entry_start[i] + 2u;                       /* past "> " */
    u32 to = i + 1 < log->entry_count ? log->entry_start[i + 1] : log->len;
    u32 nl = from;

    while (nl < to && log->src[nl] != '\n') nl++;
    *q = log->src + from;
    *ql = nl - from;
    *r = log->src + nl + 1;
    *rl = to > nl + 3 ? to - nl - 3 : 0;                      /* less its "\n" and the blank line */
}

static void put(u8 *out, u32 *n, const void *s, u32 len)
{
    memcpy(out + *n, s, len);
    *n += len;
}

wp_status wp_chatlog_prompt(const wp_chatlog *log, const u8 *question, u32 question_len,
                            u8 *out, u32 out_cap, u32 *out_len)
{
    u32 need = question_len, room, first, i, n = 0;
    const u8 *q, *r;
    u32 ql, rl;

    if (log->about != NULL) need += PLEN(prompt_about) + log->about_len + PLEN(prompt_about_end);
    if (out_cap > WP_CHATLOG_PROMPT_MAX) out_cap = WP_CHATLOG_PROMPT_MAX;
    if (need > out_cap) return WP_RANGE;

    /* The newest exchanges that fit, whole; then written oldest first. */
    room = out_cap - need;
    first = log->entry_count;
    if (room > PLEN(prompt_history) + 1u) {
        u32 used = PLEN(prompt_history) + 1u;                 /* and the blank line after */
        while (first > 0) {
            u32 cost;
            entry_parts(log, first - 1, &q, &ql, &r, &rl);
            cost = PLEN(prompt_me) + ql + 1u + PLEN(prompt_you) + rl + 1u;
            if (used + cost > room) break;
            used += cost;
            first--;
        }
    }
    if (first < log->entry_count) {
        put(out, &n, prompt_history, PLEN(prompt_history));
        for (i = first; i < log->entry_count; i++) {
            entry_parts(log, i, &q, &ql, &r, &rl);
            put(out, &n, prompt_me, PLEN(prompt_me));
            put(out, &n, q, ql);
            put(out, &n, "\n", 1);
            put(out, &n, prompt_you, PLEN(prompt_you));
            put(out, &n, r, rl);
            put(out, &n, "\n", 1);
        }
        put(out, &n, "\n", 1);
    }
    if (log->about != NULL) {
        put(out, &n, prompt_about, PLEN(prompt_about));
        put(out, &n, log->about, log->about_len);
        put(out, &n, prompt_about_end, PLEN(prompt_about_end));
    }
    put(out, &n, question, question_len);
    *out_len = n;
    return WP_OK;
}

void wp_chatlog_free(wp_chatlog *log)
{
    if (log->parsed) wp_help_doc_free(&log->doc);
    if (log->src != NULL) mem_free(log->src);
    if (log->about != NULL) mem_free(log->about);
    wp_chatlog_init(log);
}
