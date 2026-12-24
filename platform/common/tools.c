/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "tools.h"
#include "app_ctx.h"
#include "keymap.h"
#include "offload.h"
#include "endian.h"
#include "platform.h"
#include "spell.h"
#include "grammar.h"
#include "editing.h"

#define WP_TOOLS_WORD_MAX        64
#define WP_TOOLS_PARAGRAPH_MAX   2000uL /* matches the gateway's CHAT_PROMPT_MAX_LEN */
#define WP_TOOLS_TIMEOUT_MS      90000uL /* generous: a cold model load on the Pi */
#define WP_TOOLS_REPLY_SHOWN     180
#define WP_TOOLS_SUGGESTIONS     3
#define WP_TOOLS_GRAMMAR_ISSUES  16u
#define WP_TOOLS_MSG_CAP         260
#define WP_TOOLS_PATH_CAP        160

/* ---- text helpers ---------------------------------------------------- */

static wp_bool is_alpha(u8 c)
{
    return (wp_bool)((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
}

static void append_str(char *buf, u32 cap, u32 *pos, const char *s)
{
    while (*s != '\0' && *pos + 1 < cap) buf[(*pos)++] = *s++;
    buf[*pos] = '\0';
}

static void append_bytes(char *buf, u32 cap, u32 *pos, const u8 *s, u32 len)
{
    u32 i;

    for (i = 0; i < len && *pos + 1 < cap; i++) buf[(*pos)++] = (char)s[i];
    buf[*pos] = '\0';
}

static void append_u32(char *buf, u32 cap, u32 *pos, u32 value)
{
    char digits[12];
    u32 n = 0;

    if (value == 0) digits[n++] = '0';
    while (value > 0 && n < (u32)sizeof(digits)) {
        digits[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && *pos + 1 < cap) buf[(*pos)++] = digits[--n];
    buf[*pos] = '\0';
}

/* The ASCII word ending at (or just before) the caret, within its run. */
static wp_bool word_before_cursor(wp_app_ctx *ctx, u8 *out, u32 cap, u32 *out_len)
{
    const wp_pos *cur = wp_keymap_cursor(ctx);
    wp_section *sec;
    wp_paragraph *para;
    wp_run *run;
    const u8 *bytes;
    u32 offset, end, start;

    if (!ctx->doc_loaded) return WP_FALSE;
    sec = wp_document_section_get(ctx->doc, cur->section);
    para = wp_section_paragraph_get(sec, cur->paragraph);
    if (cur->run >= para->run_count) return WP_FALSE;
    run = wp_paragraph_run_get(para, (u16)cur->run);
    bytes = wp_strpool_get(&ctx->doc->strings, run->text);
    if (bytes == NULL) return WP_FALSE;

    offset = cur->offset;
    if (offset > run->text.length) offset = run->text.length;
    end = offset;
    while (end > 0 && !is_alpha(bytes[end - 1])) end--;
    start = end;
    while (start > 0 && is_alpha(bytes[start - 1])) start--;
    if (start == end || end - start >= cap) return WP_FALSE;

    memcpy(out, bytes + start, end - start);
    *out_len = end - start;
    return WP_TRUE;
}

/* The caret's paragraph as one run of bytes. */
static wp_bool paragraph_text(wp_app_ctx *ctx, u8 *out, u32 cap, u32 *out_len)
{
    const wp_pos *cur = wp_keymap_cursor(ctx);
    wp_section *sec;
    wp_paragraph *para;
    u32 written = 0;
    u16 i;

    if (!ctx->doc_loaded) return WP_FALSE;
    sec = wp_document_section_get(ctx->doc, cur->section);
    para = wp_section_paragraph_get(sec, cur->paragraph);
    for (i = 0; i < para->run_count; i++) {
        wp_run *run = wp_paragraph_run_get(para, i);

        if (run->text.length > 0) {
            const u8 *bytes = wp_strpool_get(&ctx->doc->strings, run->text);

            if (bytes == NULL || written + run->text.length > cap) return WP_FALSE;
            memcpy(out + written, bytes, run->text.length);
            written += run->text.length;
        }
    }
    *out_len = written;
    return (wp_bool)(written > 0);
}

/* ---- Thesaurus ------------------------------------------------------- */

wp_status wp_tools_thesaurus(wp_app_ctx *ctx, wp_tools_show_fn show)
{
    u8 word[WP_TOOLS_WORD_MAX];
    u32 word_len = 0;
    offload_request req;
    offload_response resp;
    char msg[WP_TOOLS_MSG_CAP];
    u32 pos = 0;

    if (!word_before_cursor(ctx, word, (u32)sizeof(word), &word_len)) {
        show(ctx, "Thesaurus", "Place the cursor right after a word, then choose Thesaurus again.");
        return WP_OK;
    }
    if (!offload_available()) {
        show(ctx, "Thesaurus", "No offload device connected.");
        return WP_ERR;
    }

    req.op = OFFLOAD_THESAURUS;
    req.payload = word;
    req.payload_len = word_len;
    req.timeout_ms = (u32)WP_TOOLS_TIMEOUT_MS;
    if (offload_submit(&req, &resp) != WP_OK) {
        show(ctx, "Thesaurus", "Thesaurus request failed or timed out.");
        return WP_ERR;
    }
    if (resp.status != OFFLOAD_OK) {
        offload_response_free(&resp);
        show(ctx, "Thesaurus", "The connected gateway doesn't support Thesaurus.");
        return WP_UNSUPPORTED;
    }

    append_str(msg, (u32)sizeof(msg), &pos, "Synonyms for ");
    append_bytes(msg, (u32)sizeof(msg), &pos, word, word_len);
    append_str(msg, (u32)sizeof(msg), &pos, ": ");
    {
        /* u16 count, then count x (u16 length, bytes). */
        u16 count = (resp.result_len >= 2) ? be_read16(resp.result) : 0;
        u32 rpos = 2;
        u32 i;

        if (count == 0) append_str(msg, (u32)sizeof(msg), &pos, "(none found)");
        for (i = 0; i < count && rpos + 2 <= resp.result_len; i++) {
            u16 wlen = be_read16(resp.result + rpos);

            rpos += 2;
            if (rpos + wlen > resp.result_len) break;
            if (i > 0) append_str(msg, (u32)sizeof(msg), &pos, ", ");
            append_bytes(msg, (u32)sizeof(msg), &pos, resp.result + rpos, wlen);
            rpos += wlen;
        }
    }
    offload_response_free(&resp);
    show(ctx, "Thesaurus", msg);
    return WP_OK;
}

/* ---- Chat ------------------------------------------------------------ */

wp_status wp_tools_chat(wp_app_ctx *ctx, wp_tools_show_fn show)
{
    u8 *paragraph;
    u32 paragraph_len = 0;
    offload_capabilities caps;
    offload_request req;
    offload_response resp;
    char msg[WP_TOOLS_MSG_CAP];
    u32 pos = 0;
    u32 shown;

    if (!ctx->doc_loaded) return WP_OK;
    paragraph = (u8 *)mem_alloc(WP_TOOLS_PARAGRAPH_MAX);
    if (paragraph == NULL) return WP_NOMEM;

    if (!paragraph_text(ctx, paragraph, (u32)WP_TOOLS_PARAGRAPH_MAX, &paragraph_len)) {
        mem_free(paragraph);
        show(ctx, "Chat", "Place the cursor in a paragraph with some text, then choose Chat again.");
        return WP_OK;
    }
    if (!offload_available()) {
        mem_free(paragraph);
        show(ctx, "Chat", "No offload device connected.");
        return WP_ERR;
    }
    /* The capability check before the request, so a gateway without a
       model answers at once instead of after a timeout. */
    if (offload_query(&caps) != WP_OK ||
        (caps.ops_supported & (1uL << (u32)OFFLOAD_CHAT)) == 0) {
        mem_free(paragraph);
        show(ctx, "Chat", "This gateway doesn't offer Chat.");
        return WP_UNSUPPORTED;
    }

    req.op = OFFLOAD_CHAT;
    req.payload = paragraph;
    req.payload_len = paragraph_len;
    req.timeout_ms = (u32)WP_TOOLS_TIMEOUT_MS;
    if (offload_submit(&req, &resp) != WP_OK) {
        mem_free(paragraph);
        show(ctx, "Chat", "Chat request failed or timed out.");
        return WP_ERR;
    }
    mem_free(paragraph);
    if (resp.status != OFFLOAD_OK) {
        offload_response_free(&resp);
        show(ctx, "Chat", "The connected gateway couldn't answer that.");
        return WP_ERR;
    }

    shown = (resp.result_len < (u32)WP_TOOLS_REPLY_SHOWN) ? resp.result_len : (u32)WP_TOOLS_REPLY_SHOWN;
    append_bytes(msg, (u32)sizeof(msg), &pos, resp.result, shown);
    if (shown < resp.result_len) append_str(msg, (u32)sizeof(msg), &pos, "...");
    offload_response_free(&resp);
    show(ctx, "Chat", msg);
    return WP_OK;
}

/* ---- Grammar Check --------------------------------------------------- */

/* The gateway's issue list: u16 count, then per issue u16 start, u16
   span, u16 message length, message, u16 suggestion length, suggestion.
   Copies the first into *out. */
static wp_bool first_gateway_issue(const u8 *buf, u32 len, grammar_issue *out)
{
    u16 mlen, slen;
    u32 pos = 2;

    if (len < 8 || be_read16(buf) == 0) return WP_FALSE;
    out->start_offset = be_read16(buf + pos); pos += 2;
    out->span_len = be_read16(buf + pos); pos += 2;
    mlen = be_read16(buf + pos); pos += 2;
    if (pos + mlen + 2 > len) return WP_FALSE;
    {
        u32 n = (mlen < (u32)sizeof(out->message) - 1) ? mlen : (u32)sizeof(out->message) - 1;
        memcpy(out->message, buf + pos, n);
        out->message[n] = '\0';
    }
    pos += mlen;
    slen = be_read16(buf + pos); pos += 2;
    if (pos + slen > len) return WP_FALSE;
    {
        u32 n = (slen < (u32)sizeof(out->suggestion) - 1) ? slen : (u32)sizeof(out->suggestion) - 1;
        memcpy(out->suggestion, buf + pos, n);
        out->suggestion[n] = '\0';
    }
    return WP_TRUE;
}

wp_status wp_tools_grammar_check(wp_app_ctx *ctx, wp_tools_show_fn show)
{
    u8 *paragraph;
    u32 paragraph_len = 0;
    u32 issue_count = 0;
    grammar_issue first;
    wp_bool have_first = WP_FALSE;
    wp_bool used_gateway;
    char msg[WP_TOOLS_MSG_CAP];
    u32 pos = 0;

    if (!ctx->doc_loaded) return WP_OK;
    paragraph = (u8 *)mem_alloc(WP_TOOLS_PARAGRAPH_MAX);
    if (paragraph == NULL) return WP_NOMEM;

    if (!paragraph_text(ctx, paragraph, (u32)WP_TOOLS_PARAGRAPH_MAX, &paragraph_len)) {
        mem_free(paragraph);
        show(ctx, "Grammar Check", "Place the cursor in a paragraph with some text, then choose Grammar Check again.");
        return WP_OK;
    }

    used_gateway = offload_available();
    if (used_gateway) {
        offload_request req;
        offload_response resp;

        req.op = OFFLOAD_GRAMMAR_CHECK;
        req.payload = paragraph;
        req.payload_len = paragraph_len;
        req.timeout_ms = (u32)WP_TOOLS_TIMEOUT_MS;
        if (offload_submit(&req, &resp) != WP_OK) {
            mem_free(paragraph);
            show(ctx, "Grammar Check", "Grammar Check request failed or timed out.");
            return WP_ERR;
        }
        if (resp.status != OFFLOAD_OK) {
            offload_response_free(&resp);
            mem_free(paragraph);
            show(ctx, "Grammar Check", "The connected gateway doesn't support Grammar Check.");
            return WP_UNSUPPORTED;
        }
        issue_count = (resp.result_len >= 2) ? be_read16(resp.result) : 0;
        if (issue_count > 0) have_first = first_gateway_issue(resp.result, resp.result_len, &first);
        offload_response_free(&resp);
    } else {
        grammar_issue local[WP_TOOLS_GRAMMAR_ISSUES];

        issue_count = grammar_lite_check(paragraph, paragraph_len, local, (u32)WP_TOOLS_GRAMMAR_ISSUES);
        if (issue_count > 0) {
            first = local[0];
            have_first = WP_TRUE;
        }
    }
    mem_free(paragraph);

    if (issue_count == 0) {
        show(ctx, "Grammar Check", "No grammar issues found.");
        return WP_OK;
    }
    append_str(msg, (u32)sizeof(msg), &pos,
               used_gateway ? "Gateway found " : "No offload device attached -- local check found ");
    append_u32(msg, (u32)sizeof(msg), &pos, issue_count);
    append_str(msg, (u32)sizeof(msg), &pos, (issue_count == 1) ? " issue." : " issues.");
    if (have_first) {
        append_str(msg, (u32)sizeof(msg), &pos, " First: ");
        append_str(msg, (u32)sizeof(msg), &pos, first.message);
        if (first.suggestion[0] != '\0') {
            append_str(msg, (u32)sizeof(msg), &pos, " Suggestion: ");
            append_str(msg, (u32)sizeof(msg), &pos, first.suggestion);
        }
    }
    show(ctx, "Grammar Check", msg);
    return WP_OK;
}

/* ---- Spell Check ----------------------------------------------------- */

static spell_dict *g_dict = NULL;
static wp_bool g_dict_tried = WP_FALSE;

static spell_dict *dictionary(const char *dict_path)
{
    if (!g_dict_tried) {
        g_dict_tried = WP_TRUE;
        if (spell_dict_open(dict_path, &g_dict) != WP_OK) g_dict = NULL;
    }
    return g_dict;
}

void wp_tools_shutdown(void)
{
    if (g_dict != NULL) spell_dict_close(g_dict);
    g_dict = NULL;
    g_dict_tried = WP_FALSE;
}

/* ---- Spell check: a pass through the document ------------------------- */

/* The writer's own words ("Add to my words"): WPUSER.DIC beside the
   dictionary, a word a line, read at the start of each pass into memory
   that is given back at its end; and the words skipped every time this
   run ("Skip every time"), in memory taken the first time one is. So a
   session that never checks spelling holds none of it -- the QL at 640K
   would not start with the 5K held from the outset (2026-12-23). Both
   are looked up without regard to case. */
#define WP_TOOLS_USER_CAP   4096u
#define WP_TOOLS_SKIP_CAP   1024u
static char *g_user_words;
static u32  g_user_len;
static char g_user_path[WP_TOOLS_PATH_CAP];
static char *g_skip_words;
static u32  g_skip_len;

static u8 lower_ascii(u8 c) { return (u8)(c >= 'A' && c <= 'Z' ? c + 32 : c); }

static wp_bool word_listed(const char *list, u32 len, const u8 *w, u32 wlen)
{
    u32 i = 0;

    while (i < len) {
        u32 j = i, k;
        while (j < len && list[j] != '\n' && list[j] != '\r') j++;
        if (j - i == wlen) {
            for (k = 0; k < wlen && lower_ascii((u8)list[i + k]) == lower_ascii(w[k]); k++) { }
            if (k == wlen) return WP_TRUE;
        }
        while (j < len && (list[j] == '\n' || list[j] == '\r')) j++;
        i = j;
    }
    return WP_FALSE;
}

static wp_bool list_add(char *list, u32 cap, u32 *len, const u8 *w, u32 wlen)
{
    if (*len + wlen + 1 > cap) return WP_FALSE;
    memcpy(list + *len, w, wlen);
    *len += wlen;
    list[(*len)++] = '\n';
    return WP_TRUE;
}

/* WPUSER.DIC in the dictionary's folder, read into g_user_words. */
static void user_words_for(const char *dict_path)
{
    char path[WP_TOOLS_PATH_CAP];
    u32 n = (u32)strlen(dict_path), cut = 0, i;
    plat_file *f;

    for (i = 0; i < n; i++) {
        if (dict_path[i] == '/' || dict_path[i] == '\\' || dict_path[i] == ':') cut = i + 1;
    }
    if (cut + 11 > (u32)sizeof(path)) { g_user_path[0] = '\0'; g_user_len = 0; return; }
    memcpy(path, dict_path, cut);
    memcpy(path + cut, "WPUSER.DIC", 11);
    strcpy(g_user_path, path);
    g_user_len = 0;
    if (g_user_words != NULL && plat_file_open(path, PLAT_FILE_READ, &f) == WP_OK) {
        u32 got = 0;
        if (plat_file_read(f, (u8 *)g_user_words, WP_TOOLS_USER_CAP - 1u, &got) == WP_OK) g_user_len = got;
        plat_file_close(f);
    }
}

static wp_bool user_words_save(void)
{
    plat_file *f;
    wp_status st;

    if (g_user_path[0] == '\0' || plat_file_open(g_user_path, PLAT_FILE_WRITE, &f) != WP_OK) return WP_FALSE;
    st = plat_file_write(f, (const u8 *)g_user_words, g_user_len);
    plat_file_close(f);
    return (wp_bool)(st == WP_OK);
}

/* The next word from *at the dictionary, the writer's words and the
   skipped ones do not know: its place and bytes. With `bounded`, only
   before paragraph (stop_si, stop_pi). ASCII words within one run, as
   the dictionary is ASCII. */
static wp_bool next_unknown(wp_app_ctx *ctx, spell_dict *dict, const wp_pos *at, wp_bool bounded,
                            u32 stop_si, u32 stop_pi, wp_pos *w, u8 *out, u32 *out_len)
{
    u32 si, pi, r0 = at->run, k0 = at->offset;

    for (si = at->section; si < ctx->doc->section_count; si++) {
        wp_section *sec = wp_document_section_get(ctx->doc, si);

        for (pi = (si == at->section ? at->paragraph : 0u); pi < sec->para_count; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            u32 r;

            if (bounded && (si > stop_si || (si == stop_si && pi >= stop_pi))) return WP_FALSE;
            for (r = r0; r < para->run_count; r++) {
                wp_run *run = wp_paragraph_run_get(para, (u16)r);
                const u8 *bytes = wp_strpool_get(&ctx->doc->strings, run->text);
                u32 k = k0;

                k0 = 0;
                if (bytes == NULL) continue;
                while (k < run->text.length) {
                    u32 start, wlen;
                    wp_bool known = WP_TRUE;

                    while (k < run->text.length && !is_alpha(bytes[k])) k++;
                    start = k;
                    while (k < run->text.length && is_alpha(bytes[k])) k++;
                    wlen = k - start;
                    if (wlen == 0 || wlen >= (u32)SPELL_MAX_WORD_LEN) continue;
                    if (spell_check_word(dict, bytes + start, wlen, &known) != WP_OK || known) continue;
                    if (word_listed(g_user_words, g_user_len, bytes + start, wlen) ||
                        word_listed(g_skip_words, g_skip_len, bytes + start, wlen)) continue;
                    memcpy(out, bytes + start, wlen);
                    *out_len = wlen;
                    w->section = si; w->paragraph = pi; w->run = r; w->offset = start;
                    return WP_TRUE;
                }
            }
            r0 = 0;
            k0 = 0;
        }
    }
    return WP_FALSE;
}

/* Replaces the wlen bytes at w with repl, one Undo step; *after is
   where the change ends. */
static wp_status change_word(wp_app_ctx *ctx, wp_pos w, u32 wlen, const u8 *repl, u32 rlen, wp_pos *after)
{
    wp_selection sel = wp_document_match_selection(ctx->doc, w, wlen);
    wp_pos at;
    wp_status st;

    wp_undo_group_begin(ctx->journal);
    st = wp_edit_delete_selection(ctx->doc, ctx->journal, sel, &at);
    if (st == WP_OK) st = wp_edit_paste_text(ctx->doc, ctx->journal, at, repl, rlen, after);
    wp_undo_group_end(ctx->journal);
    return st;
}

/* The word's replacement, typed: the word offered, spaces round it
   dropped; WP_FALSE for Cancel or nothing typed. */
static wp_bool typed_change(wp_app_ctx *ctx, const u8 *word, u32 wlen, u8 *out, u32 *out_len)
{
    static char text[PLAT_FORM_TEXT_MAX + 1];
    plat_form_field f[1];
    wp_bool cancelled = WP_FALSE;
    u32 a = 0, b;

    memcpy(text, word, wlen);
    text[wlen] = '\0';
    memset(f, 0, sizeof(f));
    f[0].kind = PLAT_FORM_TEXT; f[0].label = "Change to"; f[0].text = text; f[0].text_cap = (u32)sizeof(text);
    if (plat_dialog_form(ctx->window, (const u8 *)"Spelling", 8, f, 1, &cancelled) != WP_OK || cancelled) return WP_FALSE;
    b = (u32)strlen(text);
    while (a < b && text[a] == ' ') a++;
    while (b > a && text[b - 1] == ' ') b--;
    if (b == a) return WP_FALSE;
    for (*out_len = 0; a < b; a++) {
        if ((u8)text[a] >= 0x20) out[(*out_len)++] = (u8)text[a];   /* a change never breaks the paragraph */
    }
    return (wp_bool)(*out_len > 0);
}

/* Atari Works' Check Spelling: from the caret's paragraph to the end,
   then, asked, from the top to there; each unknown word selected, with
   its suggestions to change it to, a change typed, Skip, Skip every
   time, Add to my words, or Cancel. Skip is the default: Return never
   changes the text. Each change is one Undo step. */
static wp_status spell_pass_body(wp_app_ctx *ctx, spell_dict *dict, const char *dict_path, wp_tools_show_fn show)
{
    enum { O_CHANGE, O_TYPE, O_SKIP, O_SKIP_ALL, O_ADD, O_CANCEL };
    const wp_pos *cur = wp_keymap_cursor(ctx);
    u32 start_si = cur->section, start_pi = cur->paragraph;
    wp_pos at, w;
    wp_bool bounded = WP_FALSE, from_top = (wp_bool)(start_si == 0 && start_pi == 0);
    u32 found = 0, changed = 0, added = 0;
    u8 word[SPELL_MAX_WORD_LEN];
    u32 word_len = 0;
    char msg[WP_TOOLS_MSG_CAP];
    u32 pos = 0;

    user_words_for(dict_path);
    at.section = start_si; at.paragraph = start_pi; at.run = 0; at.offset = 0;
    for (;;) {
        char suggestions[WP_TOOLS_SUGGESTIONS][SPELL_MAX_WORD_LEN];
        char labels[WP_TOOLS_SUGGESTIONS][32];
        char title[48];
        const u8 *ptrs[WP_TOOLS_SUGGESTIONS + 5];
        u32 lens[WP_TOOLS_SUGGESTIONS + 5];
        u8 what[WP_TOOLS_SUGGESTIONS + 5];
        u32 sugg_count = 0, count = 0, picked = 0, i, skip_at;
        wp_bool cancelled = WP_TRUE;
        wp_status st;
        wp_selection sel;

        if (!next_unknown(ctx, dict, &at, bounded, start_si, start_pi, &w, word, &word_len)) {
            static const char *const wrap[2] = { "Go on from the top", "Cancel" };
            const u8 *wp_[2];
            u32 wl[2];
            if (bounded || from_top) break;
            wp_[0] = (const u8 *)wrap[0]; wl[0] = (u32)strlen(wrap[0]);
            wp_[1] = (const u8 *)wrap[1]; wl[1] = (u32)strlen(wrap[1]);
            if (plat_dialog_choice(ctx->window, (const u8 *)"Spelling reached the end", 24, wp_, wl, 2, 0,
                                   &cancelled, &picked) != WP_OK || cancelled || picked != 0) {
                break;
            }
            bounded = WP_TRUE;
            at.section = 0; at.paragraph = 0; at.run = 0; at.offset = 0;
            continue;
        }
        found++;
        sel = wp_document_match_selection(ctx->doc, w, word_len);
        wp_keymap_set_selection(ctx, sel.anchor, sel.caret);
        if (ctx->repaint != NULL) ctx->repaint(ctx);

        spell_suggest(dict, word, word_len, suggestions, (u32)WP_TOOLS_SUGGESTIONS, &sugg_count);
        for (i = 0; i < sugg_count; i++) {
            u32 n = 0;
            append_str(labels[i], (u32)sizeof(labels[i]), &n, "Change to ");
            append_str(labels[i], (u32)sizeof(labels[i]), &n, suggestions[i]);
            ptrs[count] = (const u8 *)labels[i]; lens[count] = n; what[count++] = O_CHANGE;
        }
        ptrs[count] = (const u8 *)"Type a change..."; lens[count] = 16; what[count++] = O_TYPE;
        skip_at = count;
        ptrs[count] = (const u8 *)"Skip"; lens[count] = 4; what[count++] = O_SKIP;
        ptrs[count] = (const u8 *)"Skip every time"; lens[count] = 15; what[count++] = O_SKIP_ALL;
        ptrs[count] = (const u8 *)"Add to my words"; lens[count] = 15; what[count++] = O_ADD;
        ptrs[count] = (const u8 *)"Cancel"; lens[count] = 6; what[count++] = O_CANCEL;
        {
            u32 n = 0;
            append_str(title, (u32)sizeof(title), &n, "Not known: ");
            append_bytes(title, (u32)sizeof(title), &n, word, word_len);
        }
        cancelled = WP_TRUE;
        st = plat_dialog_choice(ctx->window, (const u8 *)title, (u32)strlen(title), ptrs, lens, count,
                                skip_at, &cancelled, &picked);
        if (st == WP_UNSUPPORTED) {
            u32 n = 0;
            append_str(msg, (u32)sizeof(msg), &n, "Unknown word: ");
            append_bytes(msg, (u32)sizeof(msg), &n, word, word_len);
            show(ctx, "Spell Check", msg);
            return WP_OK;
        }
        if (st != WP_OK || cancelled || picked >= count || what[picked] == O_CANCEL) {
            wp_keymap_clear_selection(ctx);
            return WP_OK;
        }
        at = sel.caret;
        switch (what[picked]) {
        case O_CHANGE:
            if (change_word(ctx, w, word_len, (const u8 *)suggestions[picked],
                            (u32)strlen(suggestions[picked]), &at) == WP_OK) changed++;
            break;
        case O_TYPE: {
            u8 repl[PLAT_FORM_TEXT_MAX + 1];
            u32 rlen = 0;
            if (typed_change(ctx, word, word_len, repl, &rlen) &&
                change_word(ctx, w, word_len, repl, rlen, &at) == WP_OK) changed++;
            break;
        }
        case O_SKIP_ALL:
            if (g_skip_words == NULL) g_skip_words = (char *)mem_alloc(WP_TOOLS_SKIP_CAP);
            if (g_skip_words != NULL) (void)list_add(g_skip_words, WP_TOOLS_SKIP_CAP, &g_skip_len, word, word_len);
            break;
        case O_ADD:
            if (g_user_words != NULL &&
                list_add(g_user_words, WP_TOOLS_USER_CAP - 1u, &g_user_len, word, word_len) && user_words_save()) {
                added++;
            } else {
                show(ctx, "Spell Check", "Couldn't save WPUSER.DIC beside the dictionary");
            }
            break;
        default:
            break;
        }
        if (ctx->repaint != NULL) ctx->repaint(ctx);
    }
    wp_keymap_clear_selection(ctx);
    if (found == 0) {
        show(ctx, "Spell Check", "No misspellings found.");
        return WP_OK;
    }
    append_str(msg, (u32)sizeof(msg), &pos, "Spelling checked: ");
    append_u32(msg, (u32)sizeof(msg), &pos, changed);
    append_str(msg, (u32)sizeof(msg), &pos, changed == 1 ? " change" : " changes");
    if (added > 0) {
        append_str(msg, (u32)sizeof(msg), &pos, ", ");
        append_u32(msg, (u32)sizeof(msg), &pos, added);
        append_str(msg, (u32)sizeof(msg), &pos, added == 1 ? " word added" : " words added");
    }
    show(ctx, "Spell Check", msg);
    return WP_OK;
}

/* The pass, with the writer's words in memory only while it runs. Short
   of memory, it still checks, without them (and cannot add one). */
static wp_status spell_pass(wp_app_ctx *ctx, spell_dict *dict, const char *dict_path, wp_tools_show_fn show)
{
    wp_status st;

    g_user_words = (char *)mem_alloc(WP_TOOLS_USER_CAP);
    st = spell_pass_body(ctx, dict, dict_path, show);
    if (g_user_words != NULL) mem_free(g_user_words);
    g_user_words = NULL;
    g_user_len = 0;
    return st;
}

wp_status wp_tools_spell_with(wp_app_ctx *ctx, spell_dict *dict, const char *dict_path, wp_tools_show_fn show)
{
    if (!ctx->doc_loaded || dict == NULL) return WP_OK;
    return spell_pass(ctx, dict, dict_path, show);
}

wp_status wp_tools_spell_check(wp_app_ctx *ctx, const char *dict_path, wp_tools_show_fn show)
{
    spell_dict *dict;
    char msg[WP_TOOLS_MSG_CAP];
    u32 pos = 0;

    if (!ctx->doc_loaded) return WP_OK;
    dict = dictionary(dict_path);
    if (dict == NULL) {
        append_str(msg, (u32)sizeof(msg), &pos, "Spell-check dictionary not found. Expected at ");
        append_str(msg, (u32)sizeof(msg), &pos, dict_path);
        show(ctx, "Spell Check", msg);
        return WP_ERR;
    }
    return spell_pass(ctx, dict, dict_path, show);
}
