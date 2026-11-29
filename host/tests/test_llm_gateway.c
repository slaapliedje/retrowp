/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "offload.h"
#include "platform.h"
#include "endian.h"
#include "gateway_harness.h"

/* M25 T25.1: grammar, chat and thesaurus in the Pi's own gateway
   (offload/gateway/llm_gateway.py, through odt_gateway.py --llm-url),
   against host/tests/fake_ollama.py -- a stand-in for Ollama's HTTP API
   whose fixed replies include what a real model gets wrong (a
   paraphrased quote, a preamble, a sentence in a word list). */

#define FAKE_OLLAMA "host/tests/fake_ollama.py"
#define ODT_GATEWAY "offload/gateway/odt_gateway.py"

/* The July smoke's paragraph (T8.1): three real errors. */
static const char k_para[] =
    "The team are excited to announce there new product, which dont require any special setup.";

typedef struct {
    gateway_handle llm;
    gateway_handle gw;
    char url[64];
} llm_rig;

static void rig_stop(llm_rig *r);

/* A failed ASSERT returns before its test's rig_stop; the next rig
   stops what it left, or that test talks to a dead session and hangs. */
static llm_rig *g_live = NULL;

/* The fake LLM with `models` (NULL: its defaults), then odt_gateway.py
   pointed at it with `extra` flags after --llm-url; the client opened. */
static wp_bool rig_start(llm_rig *r, const char *models, const char *const *extra)
{
    const char *fake_args[3];
    const char *gw_args[12];
    int n = 0;

    if (g_live != NULL) rig_stop(g_live);
    r->llm.pid = -1;
    r->gw.pid = -1;

    fake_args[0] = NULL;
    if (models != NULL) {
        fake_args[0] = "--models";
        fake_args[1] = models;
        fake_args[2] = NULL;
    }
    if (gateway_start_bin(FAKE_OLLAMA, fake_args, &r->llm) != WP_OK) return WP_FALSE;
    sprintf(r->url, "http://127.0.0.1:%d", r->llm.port);
    gw_args[n++] = "--llm-url";
    gw_args[n++] = r->url;
    while (extra != NULL && *extra != NULL && n < 11) gw_args[n++] = *extra++;
    gw_args[n] = NULL;
    if (gateway_start_bin(ODT_GATEWAY, gw_args, &r->gw) != WP_OK) {
        gateway_stop(&r->llm);
        return WP_FALSE;
    }
    g_live = r;
    if (offload_init(r->gw.endpoint) != WP_OK) {
        rig_stop(r);
        return WP_FALSE;
    }
    return WP_TRUE;
}

static void rig_stop(llm_rig *r)
{
    offload_shutdown();
    if (r->gw.pid > 0) gateway_stop(&r->gw);
    if (r->llm.pid > 0) gateway_stop(&r->llm);
    r->gw.pid = r->llm.pid = -1;
    if (g_live == r) g_live = NULL;
}

static u32 rig_ops(void)
{
    offload_capabilities caps;

    if (offload_query(&caps) != WP_OK) return 0;
    return caps.ops_supported;
}

static wp_status submit(offload_op op, const char *text, u32 timeout_ms, offload_response *resp)
{
    offload_request req;

    req.op = op;
    req.payload = (const u8 *)text;
    req.payload_len = (u32)strlen(text);
    req.timeout_ms = timeout_ms;
    return offload_submit(&req, resp);
}

/* Issue i of a GRAMMAR_CHECK response: its offset, span and suggestion. */
static wp_bool issue_at(const offload_response *resp, u32 i, u16 *start, u16 *len,
                        const u8 **sugg, u16 *sugg_len)
{
    const u8 *p = resp->result;
    u32 pos = 2, k;

    if (resp->result_len < 2 || i >= be_read16(p)) return WP_FALSE;
    for (k = 0; k <= i; k++) {
        u16 mlen, slen;
        if (pos + 6 > resp->result_len) return WP_FALSE;
        *start = be_read16(p + pos);
        *len = be_read16(p + pos + 2);
        mlen = be_read16(p + pos + 4);
        pos += 6 + mlen;
        if (pos + 2 > resp->result_len) return WP_FALSE;
        slen = be_read16(p + pos);
        pos += 2;
        *sugg = p + pos;
        *sugg_len = slen;
        pos += slen;
        if (pos > resp->result_len) return WP_FALSE;
    }
    return WP_TRUE;
}

static wp_bool word_list_has(const offload_response *resp, const char *w, u32 *count)
{
    const u8 *p = resp->result;
    u32 pos = 2, k, n;
    wp_bool found = WP_FALSE;

    if (resp->result_len < 2) return WP_FALSE;
    n = be_read16(p);
    if (count) *count = n;
    for (k = 0; k < n; k++) {
        u16 l = be_read16(p + pos);
        if (l == strlen(w) && memcmp(p + pos + 2, w, l) == 0) found = WP_TRUE;
        pos += 2u + l;
    }
    return found;
}

/* With the server listing both default models, all three ops are
   advertised, beside the conversion the gateway always does. */
void test_llm_gateway_caps_follow_the_server(void)
{
    static llm_rig r;
    u32 ops;

    ASSERT_TRUE(rig_start(&r, NULL, NULL));
    ops = rig_ops();
    ASSERT_TRUE((ops & (1uL << OFFLOAD_GRAMMAR_CHECK)) != 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_CHAT)) != 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_THESAURUS)) != 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_CONVERT_IMPORT)) != 0);
    rig_stop(&r);
}

/* The three planted errors come back where they are in the paragraph;
   the model's preamble, its paraphrased quote and its quote from
   elsewhere are dropped. */
void test_llm_gateway_grammar_offsets_are_found_not_trusted(void)
{
    static const char *quotes[3] = { "team are", "there new product", "dont require" };
    static llm_rig r;
    offload_response resp;
    u16 start, len, slen;
    const u8 *sugg;
    u32 i;

    ASSERT_TRUE(rig_start(&r, NULL, NULL));
    ASSERT_TRUE(submit(OFFLOAD_GRAMMAR_CHECK, k_para, 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(be_read16(resp.result), 3);
    for (i = 0; i < 3; i++) {
        ASSERT_TRUE(issue_at(&resp, i, &start, &len, &sugg, &slen));
        ASSERT_EQ_U32(len, (u32)strlen(quotes[i]));
        ASSERT_MEM_EQ(k_para + start, quotes[i], len);
    }
    ASSERT_TRUE(issue_at(&resp, 0, &start, &len, &sugg, &slen));
    ASSERT_EQ_U32(slen, 7);
    ASSERT_MEM_EQ(sugg, "team is", 7);
    offload_response_free(&resp);
    rig_stop(&r);
}

/* Offsets are bytes of the paragraph as sent: in Greek, two a letter. */
void test_llm_gateway_grammar_greek_offsets_are_bytes(void)
{
    static const char para[] = "Τα παιδιά παίζει στον κήπο.";
    static const char quote[] = "παιδιά παίζει";
    static llm_rig r;
    offload_response resp;
    u16 start, len, slen;
    const u8 *sugg;

    ASSERT_TRUE(rig_start(&r, NULL, NULL));
    ASSERT_TRUE(submit(OFFLOAD_GRAMMAR_CHECK, para, 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(be_read16(resp.result), 1);
    ASSERT_TRUE(issue_at(&resp, 0, &start, &len, &sugg, &slen));
    ASSERT_EQ_U32(start, 5);
    ASSERT_EQ_U32(len, (u32)strlen(quote));
    ASSERT_MEM_EQ(para + start, quote, len);
    offload_response_free(&resp);

    ASSERT_TRUE(submit(OFFLOAD_GRAMMAR_CHECK, "Nothing wrong here.", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(resp.result_len, 2);   /* "NONE": no issues */
    offload_response_free(&resp);
    rig_stop(&r);
}

/* The words, trimmed; the sentence the model slipped in is not a word.
   Greek synonyms are kept (the C gateway kept ASCII only). */
void test_llm_gateway_thesaurus_keeps_only_words(void)
{
    static llm_rig r;
    offload_response resp;
    u32 n = 0;

    ASSERT_TRUE(rig_start(&r, NULL, NULL));
    ASSERT_TRUE(submit(OFFLOAD_THESAURUS, "happy", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_TRUE(word_list_has(&resp, "glad", &n));
    ASSERT_TRUE(word_list_has(&resp, "joyful", NULL));
    ASSERT_TRUE(word_list_has(&resp, "content", NULL));
    ASSERT_EQ_U32(n, 4);
    offload_response_free(&resp);

    ASSERT_TRUE(submit(OFFLOAD_THESAURUS, "χαρούμενος", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_TRUE(word_list_has(&resp, "ευτυχισμένος", &n));
    ASSERT_EQ_U32(n, 2);
    offload_response_free(&resp);
    rig_stop(&r);
}

void test_llm_gateway_chat_replies(void)
{
    static const char want[] = "You said: Hello -- Γεια σου!";
    static llm_rig r;
    offload_response resp;

    ASSERT_TRUE(rig_start(&r, NULL, NULL));
    ASSERT_TRUE(submit(OFFLOAD_CHAT, "Hello", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(resp.result_len, (u32)strlen(want));
    ASSERT_MEM_EQ(resp.result, want, resp.result_len);
    offload_response_free(&resp);
    rig_stop(&r);
}

/* A server without the grammar/chat model: only the thesaurus is
   advertised, and chat is refused rather than failed. --llm-model then
   puts all three on the one model it has. */
void test_llm_gateway_missing_model_is_not_advertised(void)
{
    static const char *one_model[] = { "--llm-model", "deepseek-coder-v2:16b", NULL };
    static llm_rig r;
    offload_response resp;
    u32 ops;

    ASSERT_TRUE(rig_start(&r, "deepseek-coder-v2:16b", NULL));
    ops = rig_ops();
    ASSERT_TRUE((ops & (1uL << OFFLOAD_THESAURUS)) != 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_GRAMMAR_CHECK)) == 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_CHAT)) == 0);
    if (submit(OFFLOAD_CHAT, "Hello", 10000, &resp) == WP_OK) {
        ASSERT_TRUE(resp.status != OFFLOAD_OK);
        offload_response_free(&resp);
    }
    rig_stop(&r);

    ASSERT_TRUE(rig_start(&r, "deepseek-coder-v2:16b", one_model));
    ops = rig_ops();
    ASSERT_TRUE((ops & (1uL << OFFLOAD_GRAMMAR_CHECK)) != 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_CHAT)) != 0);
    rig_stop(&r);
}

/* No LLM at the address: none of the three, and conversion still. */
void test_llm_gateway_no_server_advertises_none(void)
{
    static llm_rig r;
    static const char *args[] = { "--llm-url", "http://127.0.0.1:1", NULL };
    u32 ops;

    if (g_live != NULL) rig_stop(g_live);
    r.llm.pid = -1;
    ASSERT_TRUE(gateway_start_bin(ODT_GATEWAY, args, &r.gw) == WP_OK);
    g_live = &r;
    ASSERT_TRUE(offload_init(r.gw.endpoint) == WP_OK);
    ops = rig_ops();
    ASSERT_TRUE((ops & ((1uL << OFFLOAD_GRAMMAR_CHECK) | (1uL << OFFLOAD_CHAT) |
                        (1uL << OFFLOAD_THESAURUS))) == 0);
    ASSERT_TRUE((ops & (1uL << OFFLOAD_CONVERT_IMPORT)) != 0);
    rig_stop(&r);
}

/* A model slower than --llm-timeout-s is an error the machine is told,
   not a request that hangs. */
void test_llm_gateway_slow_model_is_an_error(void)
{
    static const char *quick[] = { "--llm-timeout-s", "1", NULL };
    static llm_rig r;
    offload_response resp;
    u32 t0;

    ASSERT_TRUE(rig_start(&r, NULL, quick));
    t0 = plat_ticks_ms();
    ASSERT_TRUE(submit(OFFLOAD_CHAT, "SLOW please", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_ERR);
    ASSERT_TRUE(plat_ticks_ms() - t0 < 4000);
    offload_response_free(&resp);
    rig_stop(&r);
}

/* --llm-grammar-style rewrite (for the Hailo-10H's small models): the
   model only corrects the paragraph; the changed words are found here.
   The echoed "Text:" label and quotes are taken off; a reply that is
   not a correction of the paragraph is no issues, not wrong ones. */
void test_llm_gateway_grammar_rewrite_style(void)
{
    static const char *style[] = { "--llm-grammar-style", "rewrite", NULL };
    static const char *orig[3] = { "are", "there", "dont" };
    static const char *fix[3] = { "is", "their", "doesn't" };
    static llm_rig r;
    offload_response resp;
    u16 start, len, slen;
    const u8 *sugg;
    u32 i;

    ASSERT_TRUE(rig_start(&r, NULL, style));
    ASSERT_TRUE(submit(OFFLOAD_GRAMMAR_CHECK, k_para, 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(be_read16(resp.result), 3);
    for (i = 0; i < 3; i++) {
        ASSERT_TRUE(issue_at(&resp, i, &start, &len, &sugg, &slen));
        ASSERT_EQ_U32(len, (u32)strlen(orig[i]));
        ASSERT_MEM_EQ(k_para + start, orig[i], len);
        ASSERT_EQ_U32(slen, (u32)strlen(fix[i]));
        ASSERT_MEM_EQ(sugg, fix[i], slen);
    }
    offload_response_free(&resp);

    ASSERT_TRUE(submit(OFFLOAD_GRAMMAR_CHECK, "This is OFFTOPIC but fine.", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(resp.result_len, 2);
    offload_response_free(&resp);

    ASSERT_TRUE(submit(OFFLOAD_GRAMMAR_CHECK, "Nothing wrong here.", 10000, &resp) == WP_OK);
    ASSERT_TRUE(resp.status == OFFLOAD_OK);
    ASSERT_EQ_U32(resp.result_len, 2);
    offload_response_free(&resp);
    rig_stop(&r);
}
