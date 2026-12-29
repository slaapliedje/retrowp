/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Translating a document (M32 T32.1): each paragraph goes out with its
   formats marked and comes back with them on the words they now belong
   to; footnote numbers, merge fields and a header's '#' come back as
   they were; broken marks lose formatting, never a footnote; a long
   paragraph goes in pieces; and the Pi's gateway does it with a model
   (host/tests/fake_ollama.py stands in for one). */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "test.h"
#include "docmodel.h"
#include "strpool.h"
#include "format_rtf.h"
#include "notes.h"
#include "translate.h"
#include "offload.h"
#include "platform.h"
#include "gateway_harness.h"
#include "app_ctx.h"
#include "actions.h"
#include "keymap.h"
#include "window_host.h"
#include "styles.h"
#include "format_txt.h"

static const char k_rtf[] =
    "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Times;}}"
    "\\pard Dear \\'abName\\'bb, this is {\\b very bold} news.\\par "
    "\\pard Claim{\\super\\chftn}{\\footnote\\pard {\\super\\chftn} A source.}\\par "
    "\\trowd\\trgaph100\\cellx2000\\cellx4000\\pard\\intbl one\\cell two\\cell\\row "
    "\\pard 2026\\par}";

/* ---- a translator in the test ---------------------------------------- */

#define TT_UPPER 0   /* letters outside the marks in capitals */
#define TT_STRIP 1   /* the same, and every mark dropped */
#define TT_FAIL  2   /* refuse */
#define TT_SAME  3   /* give the text back as it came */

static int g_mode;
static u32 g_calls, g_longest;
static u32 g_fail_at, g_fail_n;      /* calls g_fail_at+1 .. +g_fail_n refused: a link gone */

static wp_status tr_test_fn(void *user, const char *lang, const u8 *text, u32 len, u8 **out, u32 *out_len)
{
    u8 *o;
    u32 i, w = 0;

    (void)user;
    (void)lang;
    g_calls++;
    if (len > g_longest) g_longest = len;
    if (g_mode == TT_FAIL) return WP_ERR;
    if (g_calls > g_fail_at && g_calls <= g_fail_at + g_fail_n) return WP_ERR;
    o = (u8 *)mem_alloc(len * 2u + 1u);
    if (o == NULL) return WP_NOMEM;
    for (i = 0; i < len; i++) {
        if (text[i] == '<' && g_mode != TT_SAME) {
            u32 j = i;
            while (j < len && text[j] != '>') j++;
            if (g_mode == TT_UPPER) { memcpy(o + w, text + i, j + 1 - i); w += j + 1 - i; }
            i = j;
            continue;
        }
        if (text[i] == '#' && g_mode != TT_SAME) {   /* a model writes a bare '#' as "No." */
            o[w++] = 'N';
            o[w++] = 'o';
            continue;
        }
        o[w++] = (g_mode != TT_SAME && text[i] >= 'a' && text[i] <= 'z') ? (u8)(text[i] - 32) : text[i];
    }
    *out = o;
    *out_len = w;
    return WP_OK;
}

static wp_bool g_stop_after_one;

static wp_bool tr_test_progress(void *user, u32 done, u32 total)
{
    (void)user;
    (void)total;
    return (wp_bool)!(g_stop_after_one && done >= 1);
}

/* ---- helpers ---------------------------------------------------------- */

static void load(wp_document *doc)
{
    wp_span h;
    ASSERT_TRUE(format_rtf_import((const u8 *)k_rtf, (u32)strlen(k_rtf), doc) == WP_OK);
    ASSERT_TRUE(wp_notes_renumber(doc) == WP_OK);
    ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)"Page #, #D|#D", 13, &h) == WP_OK);
    doc->sections[0].header = h;
}

static wp_paragraph *para_at(wp_document *doc, u32 i)
{
    return wp_section_paragraph_get(wp_document_section_get(doc, 0), i);
}

static void ptext(wp_document *doc, u32 pi, char *out, u32 cap)
{
    wp_paragraph *p = para_at(doc, pi);
    u32 n = 0, k;
    u16 r;
    for (r = 0; r < p->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(p, r);
        const u8 *b = wp_strpool_get(&doc->strings, run->text);
        for (k = 0; k < run->text.length && n + 1 < cap; k++) out[n++] = (char)b[k];
    }
    out[n] = '\0';
}

/* The text of the first run in paragraph pi with `flag` set; "" none. */
static void styled_text(wp_document *doc, u32 pi, u16 flag, char *out, u32 cap)
{
    wp_paragraph *p = para_at(doc, pi);
    u16 r;
    out[0] = '\0';
    for (r = 0; r < p->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(p, r);
        if (wp_document_cstyle_get(doc, run->style)->flags & flag) {
            const u8 *b = wp_strpool_get(&doc->strings, run->text);
            u32 n = run->text.length < cap - 1 ? run->text.length : cap - 1;
            memcpy(out, b, n);
            out[n] = '\0';
            return;
        }
    }
}

/* The paragraph whose text a footnote is; and the run in pi that refers
   to a note (its text), "" none. */
static u32 note_para(wp_document *doc)
{
    u32 i;
    for (i = 0; i < doc->sections[0].para_count; i++) if (para_at(doc, i)->note != 0) return i;
    return 0xFFFFFFFFu;
}

static void ref_text(wp_document *doc, u32 pi, char *out)
{
    wp_paragraph *p = para_at(doc, pi);
    u16 r;
    out[0] = '\0';
    for (r = 0; r < p->run_count; r++) {
        wp_run *run = wp_paragraph_run_get(p, r);
        if (wp_document_cstyle_get(doc, run->style)->note != 0) {
            const u8 *b = wp_strpool_get(&doc->strings, run->text);
            memcpy(out, b, run->text.length);
            out[run->text.length] = '\0';
            return;
        }
    }
}

static void header_text(wp_document *doc, char *out, u32 cap)
{
    wp_span h = doc->sections[0].header;
    u32 n = h.length < cap - 1 ? h.length : cap - 1;
    memcpy(out, wp_strpool_get(&doc->strings, h), n);
    out[n] = '\0';
}

/* ---- the tests -------------------------------------------------------- */

void test_translate_same_text_same_document(void)
{
    static u8 a[8192], b[8192];
    wp_document doc;
    wp_translate_report rep;
    u32 na = 0, nb = 0;

    load(&doc);
    ASSERT_TRUE(format_rtf_export(&doc, a, sizeof(a), &na) == WP_OK);
    g_mode = TT_SAME;
    g_calls = 0;
    ASSERT_TRUE(wp_translate_document(&doc, "el", tr_test_fn, NULL, NULL, &rep) == WP_OK);
    ASSERT_EQ_U32(rep.pieces, 6);     /* the header, the letter, Claim, its note, one, two */
    ASSERT_EQ_U32(rep.translated, 6);
    ASSERT_EQ_U32(rep.plain, 0);
    ASSERT_EQ_U32(g_calls, 6);
    ASSERT_TRUE(format_rtf_export(&doc, b, sizeof(b), &nb) == WP_OK);
    ASSERT_EQ_U32(nb, na);
    ASSERT_TRUE(memcmp(a, b, na) == 0);
    wp_document_free(&doc);
}

void test_translate_keeps_formats_notes_and_fields(void)
{
    wp_document doc;
    wp_translate_report rep;
    u32 paras, np;
    char t[160], r[16];

    load(&doc);
    paras = doc.sections[0].para_count;
    g_mode = TT_UPPER;
    ASSERT_TRUE(wp_translate_document(&doc, "el", tr_test_fn, NULL, NULL, &rep) == WP_OK);
    ASSERT_EQ_U32(rep.translated, 6);
    ASSERT_EQ_U32(rep.plain, 0);
    ASSERT_EQ_U32(doc.sections[0].para_count, paras);
    ASSERT_TRUE(wp_document_is_modified(&doc));

    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "DEAR \xc2\xabName\xc2\xbb, THIS IS VERY BOLD NEWS.");   /* the field as it was */
    styled_text(&doc, 0, WP_STYLE_BOLD, t, sizeof(t));
    ASSERT_EQ_STR(t, "VERY BOLD");

    ptext(&doc, 1, t, sizeof(t));
    ASSERT_EQ_STR(t, "CLAIM1");
    ref_text(&doc, 1, r);
    ASSERT_EQ_STR(r, "1");
    np = note_para(&doc);
    ASSERT_TRUE(np != 0xFFFFFFFFu);
    ptext(&doc, np, t, sizeof(t));
    ASSERT_TRUE(strstr(t, "A SOURCE.") != NULL);

    ASSERT_TRUE(para_at(&doc, np + 1)->trow != 0);
    ptext(&doc, np + 1, t, sizeof(t));
    ASSERT_EQ_STR(t, "ONE");
    ptext(&doc, np + 2, t, sizeof(t));
    ASSERT_EQ_STR(t, "TWO");
    ASSERT_TRUE((para_at(&doc, np + 2)->tflags & WP_TROW_END) != 0);
    ptext(&doc, np + 3, t, sizeof(t));
    ASSERT_EQ_STR(t, "2026");                                   /* no words: not sent */

    header_text(&doc, t, sizeof(t));
    ASSERT_EQ_STR(t, "PAGE #, #D|#D");                         /* a date alone is not sent */
    wp_document_free(&doc);
}

void test_translate_broken_marks_keep_the_notes(void)
{
    wp_document doc;
    wp_translate_report rep;
    char t[160], r[16];

    load(&doc);
    g_mode = TT_STRIP;
    ASSERT_TRUE(wp_translate_document(&doc, "el", tr_test_fn, NULL, NULL, &rep) == WP_OK);
    ASSERT_EQ_U32(rep.translated, 6);
    ASSERT_TRUE(rep.plain >= 3);            /* the letter, Claim, the note and the header lost marks */
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_TRUE(strstr(t, "DEAR ") == t);
    ASSERT_TRUE(strstr(t, "\xc2\xabName\xc2\xbb") != NULL);   /* lost, then put back at the end */
    styled_text(&doc, 0, WP_STYLE_BOLD, t, sizeof(t));
    ASSERT_EQ_STR(t, "");                    /* the format went; the words did not */
    ref_text(&doc, 1, r);
    ASSERT_EQ_STR(r, "1");                   /* the footnote's number still refers to it */
    header_text(&doc, t, sizeof(t));
    ASSERT_EQ_STR(t, "PAGE , # #D|#D");
    wp_document_free(&doc);
}

void test_translate_long_paragraph_in_pieces(void)
{
    static char rtf[16000];
    wp_document doc;
    wp_translate_report rep;
    char t[64];
    u32 n = 0, i;
    wp_paragraph *p;
    u16 bold_runs = 0, ri;

    n += (u32)sprintf(rtf + n, "{\\rtf1\\ansi\\pard ");
    for (i = 0; i < 60; i++) n += (u32)sprintf(rtf + n, "Sentence number %u is plain. ", (unsigned)i);
    n += (u32)sprintf(rtf + n, "{\\b ");
    for (i = 0; i < 70; i++) n += (u32)sprintf(rtf + n, "Bold sentence %u runs on. ", (unsigned)i);
    n += (u32)sprintf(rtf + n, "}");
    for (i = 0; i < 40; i++) n += (u32)sprintf(rtf + n, "Tail %u. ", (unsigned)i);
    n += (u32)sprintf(rtf + n, "\\par}");
    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, n, &doc) == WP_OK);

    g_mode = TT_UPPER;
    g_calls = 0;
    g_longest = 0;
    ASSERT_TRUE(wp_translate_document(&doc, "de", tr_test_fn, NULL, NULL, &rep) == WP_OK);
    ASSERT_EQ_U32(rep.plain, 0);
    ASSERT_TRUE(g_calls >= 3);
    ASSERT_TRUE(g_longest <= WP_TRANSLATE_PIECE_MAX);
    p = para_at(&doc, 0);
    for (ri = 0; ri < p->run_count; ri++)
        if (wp_document_cstyle_get(&doc, wp_paragraph_run_get(p, ri)->style)->flags & WP_STYLE_BOLD) bold_runs++;
    ASSERT_EQ_U32(bold_runs, 1);              /* cut and reopened, joined again */
    styled_text(&doc, 0, WP_STYLE_BOLD, t, sizeof(t));
    ASSERT_TRUE(strncmp(t, "BOLD SENTENCE 0 RUNS ON.", 24) == 0);
    wp_document_free(&doc);
}

void test_translate_refusals_and_cancel(void)
{
    static u8 a[8192], b[8192];
    wp_document doc;
    wp_translate_report rep;
    u32 na = 0, nb = 0;

    load(&doc);
    ASSERT_TRUE(format_rtf_export(&doc, a, sizeof(a), &na) == WP_OK);
    g_mode = TT_FAIL;
    g_calls = 0;
    ASSERT_TRUE(wp_translate_document(&doc, "ru", tr_test_fn, NULL, NULL, &rep) == WP_ERR);
    ASSERT_EQ_U32(rep.failed, 3);             /* three in a row: the link is gone */
    ASSERT_EQ_U32(g_calls, 3);
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    ASSERT_TRUE(format_rtf_export(&doc, b, sizeof(b), &nb) == WP_OK);
    ASSERT_TRUE(nb == na && memcmp(a, b, na) == 0);

    g_mode = TT_UPPER;
    g_stop_after_one = WP_TRUE;
    ASSERT_TRUE(wp_translate_document(&doc, "ru", tr_test_fn, tr_test_progress, NULL, &rep) == WP_ERR);
    g_stop_after_one = WP_FALSE;
    ASSERT_TRUE(rep.cancelled);
    ASSERT_EQ_U32(rep.translated, 1);
    wp_document_free(&doc);

    /* No gateway: the shells' translator says no, at once. */
    {
        u8 *out = NULL;
        u32 ol = 0;
        ASSERT_TRUE(!offload_available());
        ASSERT_TRUE(wp_translate_offload(NULL, "el", (const u8 *)"Hi", 2, &out, &ol) == WP_ERR);
        ASSERT_TRUE(out == NULL);
    }
}

/* ---- through the gateway ------------------------------------------------ */

#define FAKE_OLLAMA "host/tests/fake_ollama.py"
#define ODT_GATEWAY "offload/gateway/odt_gateway.py"

static const char k_rtf_gw[] =
    "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Times;}}"
    "\\pard Hello {\\b bold} world.\\par "
    "\\pard Claim{\\super\\chftn}{\\footnote\\pard {\\super\\chftn} A source.}\\par "
    "\\pard TAGFLAKY {\\i soon} fixed.\\par "
    "\\pard TAGLOSS {\\b gone}.\\par "
    "\\pard PREAMBLE here.\\par}";

static u32 count_lines(const char *path, const char *needle)
{
    FILE *f = fopen(path, "r");
    char line[512];
    u32 n = 0;
    if (f == NULL) return 0;
    while (fgets(line, sizeof(line), f) != NULL) if (strstr(line, needle) != NULL) n++;
    fclose(f);
    return n;
}

void test_translate_through_the_gateway(void)
{
    gateway_handle llm, gw;
    const char *fake_args[3];
    const char *gw_args[3];
    char url[64], log[96], t[160], r[16];
    offload_capabilities caps;
    wp_document doc;
    wp_translate_report rep;
    wp_bool started;

    sprintf(log, "build/test_translate_llm_%d.log", (int)getpid());
    remove(log);
    fake_args[0] = "--log";
    fake_args[1] = log;
    fake_args[2] = NULL;
    ASSERT_TRUE(gateway_start_bin(FAKE_OLLAMA, fake_args, &llm) == WP_OK);
    sprintf(url, "http://127.0.0.1:%d", llm.port);
    gw_args[0] = "--llm-url";
    gw_args[1] = url;
    gw_args[2] = NULL;
    started = (wp_bool)(gateway_start_bin(ODT_GATEWAY, gw_args, &gw) == WP_OK);
    if (!started) gateway_stop(&llm);
    ASSERT_TRUE(started);
    started = (wp_bool)(offload_init(gw.endpoint) == WP_OK);
    if (!started) { gateway_stop(&gw); gateway_stop(&llm); }
    ASSERT_TRUE(started);
    ASSERT_TRUE(offload_query(&caps) == WP_OK);
    ASSERT_TRUE((caps.ops_supported & (1uL << (u32)OFFLOAD_TRANSLATE)) != 0);

    ASSERT_TRUE(format_rtf_import((const u8 *)k_rtf_gw, (u32)strlen(k_rtf_gw), &doc) == WP_OK);
    ASSERT_TRUE(wp_notes_renumber(&doc) == WP_OK);
    ASSERT_TRUE(wp_translate_document(&doc, "el", wp_translate_offload, NULL, NULL, &rep) == WP_OK);
    offload_shutdown();
    gateway_stop(&gw);
    gateway_stop(&llm);

    ASSERT_EQ_U32(rep.translated, rep.pieces);
    ASSERT_EQ_U32(rep.plain, 1);                                   /* TAGLOSS only */
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ηελλο βολδ ςορλδ.");
    styled_text(&doc, 0, WP_STYLE_BOLD, t, sizeof(t));
    ASSERT_EQ_STR(t, "βολδ");
    ref_text(&doc, 1, r);
    ASSERT_EQ_STR(r, "1");
    ptext(&doc, 1, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ψλαιμ1");
    ptext(&doc, 3, t, sizeof(t));                                  /* asked twice, marks back */
    ASSERT_TRUE(strstr(t, " σοον φιχεδ.") != NULL);
    styled_text(&doc, 3, WP_STYLE_ITALIC, t, sizeof(t));
    ASSERT_EQ_STR(t, "σοον");
    ASSERT_EQ_U32(count_lines(log, "into Greek"), rep.pieces + 2u); /* +1 TAGFLAKY, +1 TAGLOSS */
    styled_text(&doc, 4, WP_STYLE_BOLD, t, sizeof(t));
    ASSERT_EQ_STR(t, "");                                          /* TAGLOSS: words, no bold */
    ptext(&doc, 5, t, sizeof(t));
    ASSERT_EQ_STR(t, "ΠΡΕΑΜΒΛΕ ηερε.");                           /* label and quotes gone */
    remove(log);
    wp_document_free(&doc);
}

/* ---- Tools > Translate... (T32.2) --------------------------------------- */

static u32 g_polls, g_poll_stop;
static char g_busy_seen[80];
static char g_picked_from[256];

static wp_bool tr_busy_poll(wp_app_ctx *ctx)
{
    g_polls++;
    strcpy(g_busy_seen, ctx->busy);
    return (wp_bool)(g_poll_stop != 0 && g_polls >= g_poll_stop);
}

static wp_bool tr_pick(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    (void)save;
    strcpy(g_picked_from, ctx->doc_path);          /* where the picker starts */
    strncpy(out, ctx->doc_path, cap - 1);
    out[cap - 1] = '\0';
    return (wp_bool)(out[0] != '\0');
}

static wp_bool tr_no_link(void) { return WP_FALSE; }

static void tr_ctx(wp_app_ctx *ctx, wp_document *doc, wp_undo_journal *j, const char *rtf)
{
    ASSERT_TRUE(format_rtf_import((const u8 *)rtf, (u32)strlen(rtf), doc) == WP_OK);
    ASSERT_TRUE(wp_notes_renumber(doc) == WP_OK);
    wp_undo_journal_init(j);
    wp_app_ctx_init(ctx, WP_KEYMAP_VI, doc, j);
    ctx->doc_loaded = WP_TRUE;
    ctx->path_sep = '/';
    ctx->pick_path = tr_pick;
    ctx->busy_poll = tr_busy_poll;
}

static void tr_ctx_free(wp_app_ctx *ctx, wp_document *doc, wp_undo_journal *j)
{
    wp_keymap_free(ctx);
    wp_undo_journal_free(j);
    wp_document_free(doc);
}

void test_translate_action_without_a_gateway(void)
{
    wp_document doc;
    wp_undo_journal j;
    wp_app_ctx ctx;

    tr_ctx(&ctx, &doc, &j, k_rtf_gw);
    ctx.ensure_offload = tr_no_link;
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Translating needs the Pi's gateway, with a language model on it");
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    tr_ctx_free(&ctx, &doc, &j);
}

void test_translate_action_through_the_gateway(void)
{
    static const char odt[] = "build/trnovel_el.odt";
    gateway_handle llm, gw;
    const char *fake_args[1];
    const char *gw_args[3];
    char url[64], t[160];
    wp_document doc;
    wp_undo_journal j;
    wp_app_ctx ctx;
    wp_bool started, exists = WP_FALSE;
    u32 greek = 0, i;

    fake_args[0] = NULL;
    ASSERT_TRUE(gateway_start_bin(FAKE_OLLAMA, fake_args, &llm) == WP_OK);
    sprintf(url, "http://127.0.0.1:%d", llm.port);
    gw_args[0] = "--llm-url";
    gw_args[1] = url;
    gw_args[2] = NULL;
    started = (wp_bool)(gateway_start_bin(ODT_GATEWAY, gw_args, &gw) == WP_OK);
    if (!started) gateway_stop(&llm);
    ASSERT_TRUE(started);
    started = (wp_bool)(offload_init(gw.endpoint) == WP_OK);
    if (!started) { gateway_stop(&gw); gateway_stop(&llm); }
    ASSERT_TRUE(started);

    for (i = 0; i < wp_translate_language_count; i++)
        if (strcmp(wp_translate_languages[i].code, "el") == 0) greek = i;

    /* Greek; the result; save it as ODT. The picker starts at the
       original's name with the language after it. */
    tr_ctx(&ctx, &doc, &j, k_rtf_gw);
    strcpy(ctx.doc_path, "build/trnovel.rtf");
    (void)remove(odt);
    g_polls = 0;
    g_poll_stop = 0;
    window_host_form_edit(0, NULL, (i32)greek);      /* Into: Greek */
    window_host_form_next();
    window_host_next_choice(-1);                     /* the result */
    window_host_next_choice(1);                      /* ODT */
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_form_last(&i)[0].options[window_host_form_last(&i)[0].index], "Greek");
    ASSERT_TRUE(g_polls >= 5);
    ASSERT_TRUE(strncmp(g_busy_seen, "Translating into Greek: ", 24) == 0);
    ASSERT_TRUE(strstr(g_busy_seen, "(Esc stops)") != NULL);
    ASSERT_TRUE(ctx.busy == NULL);
    ASSERT_EQ_STR(g_picked_from, "build/trnovel_el.odt");
    ASSERT_EQ_STR(ctx.doc_path, odt);                /* saved there, and it is its name now */
    ASSERT_TRUE(plat_file_exists(odt, &exists) == WP_OK && exists);
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ηελλο βολδ ςορλδ.");
    tr_ctx_free(&ctx, &doc, &j);

    /* Esc at the second paragraph: what was done stays, the rest is as
       it was, and the writer is told where it stopped; Tools > Translate
       goes on from there (T32.3), to the end and the save. */
    tr_ctx(&ctx, &doc, &j, k_rtf_gw);
    strcpy(ctx.doc_path, "build/trnovel.rtf");
    g_polls = 0;
    g_poll_stop = 2;
    window_host_form_edit(0, NULL, (i32)greek);
    window_host_form_next();
    window_host_next_choice(-1);                     /* Stopped: ... */
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_U32(0, window_host_form_last(&i)[1].index);   /* stop after each chapter: No */
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ηελλο βολδ ςορλδ.");
    ptext(&doc, 1, t, sizeof(t));
    ASSERT_EQ_STR(t, "Claim1");
    ASSERT_TRUE(strncmp(window_host_last_title(), "Stopped: 1 of ", 14) == 0);
    ASSERT_TRUE(strstr(window_host_last_title(), "goes on from there") != NULL);
    ASSERT_EQ_STR(ctx.doc_path, "");                 /* a new document: Save asks for a name */
    ASSERT_TRUE(wp_document_is_modified(&doc));
    g_poll_stop = 0;
    i = window_host_form_count();
    window_host_next_choice(0);                      /* Go on */
    window_host_next_choice(-1);                     /* the result */
    window_host_next_choice(4);                      /* Not now */
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_U32(i, window_host_form_count());      /* no language asked: it went on */
    ASSERT_EQ_STR(window_host_last_title(), "Save the translation as");
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ηελλο βολδ ςορλδ.");             /* not translated twice */
    ptext(&doc, 1, t, sizeof(t));
    ASSERT_TRUE(strcmp(t, "Claim1") != 0);
    tr_ctx_free(&ctx, &doc, &j);

    /* Stop after each chapter (T32.3): chapter 1 shown and done again,
       then a stop; Tools > Translate offers the last chapter again (no
       edit since), and goes on to the end. */
    tr_ctx(&ctx, &doc, &j, k_rtf_gw);
    {
        u16 id = 0;
        ASSERT_TRUE(wp_style_ensure(&doc, (const u8 *)"Heading 1", 9, &id) == WP_OK);
        ASSERT_TRUE(wp_style_apply(&doc, 0, 3, id) == WP_OK);   /* TAGFLAKY starts chapter 2 */
    }
    window_host_form_edit(0, NULL, (i32)greek);
    window_host_form_edit(1, NULL, 1);               /* stop after each chapter: Yes */
    window_host_form_next();
    window_host_next_choice(1);                      /* chapter 1: translate it again */
    window_host_next_choice(2);                      /* chapter 1 again: stop here */
    window_host_next_choice(-1);                     /* Stopped: ... */
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ηελλο βολδ ςορλδ.");
    ptext(&doc, 3, t, sizeof(t));
    ASSERT_TRUE(strncmp(t, "TAGFLAKY", 8) == 0);
    ASSERT_TRUE(strncmp(window_host_last_title(), "Stopped: 3 of 6 done", 20) == 0);
    window_host_next_choice(1);                      /* the last chapter again */
    window_host_next_choice(0);                      /* chapter 1: go on */
    window_host_next_choice(-1);                     /* the result */
    window_host_next_choice(4);                      /* Not now */
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_STR(window_host_last_title(), "Save the translation as");
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Ηελλο βολδ ςορλδ.");
    ptext(&doc, 3, t, sizeof(t));
    ASSERT_TRUE(strncmp(t, "TAGFLAKY", 8) != 0);
    tr_ctx_free(&ctx, &doc, &j);

    /* Stopped, then another document opened: Translate starts afresh,
       asking the language, not going on with a job on a document gone. */
    tr_ctx(&ctx, &doc, &j, k_rtf_gw);
    g_poll_stop = 2;
    window_host_form_edit(0, NULL, (i32)greek);
    window_host_form_next();
    window_host_next_choice(-1);                     /* Stopped: ... */
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    g_poll_stop = 0;
    {
        wp_document fresh;
        ASSERT_TRUE(format_rtf_import((const u8 *)k_rtf_gw, (u32)strlen(k_rtf_gw), &fresh) == WP_OK);
        wp_action_replace_document(&ctx, &fresh);
    }
    i = window_host_form_count();
    window_host_form_cancel();
    window_host_form_next();
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_U32(i + 1u, window_host_form_count());
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Hello bold world.");
    tr_ctx_free(&ctx, &doc, &j);

    /* Cancel at the language: nothing asked of the Pi, nothing changed. */
    tr_ctx(&ctx, &doc, &j, k_rtf_gw);
    g_polls = 0;
    window_host_form_cancel();
    window_host_form_next();
    ASSERT_TRUE(wp_action_translate(&ctx) == WP_OK);
    ASSERT_EQ_U32(0, g_polls);
    ASSERT_TRUE(!wp_document_is_modified(&doc));
    ptext(&doc, 0, t, sizeof(t));
    ASSERT_EQ_STR(t, "Hello bold world.");
    tr_ctx_free(&ctx, &doc, &j);

    offload_shutdown();
    gateway_stop(&gw);
    gateway_stop(&llm);
    (void)remove(odt);
}

/* ---- a book, chapter by chapter (T32.3) ------------------------------- */

#define BK_CHAPTERS 30u
#define BK_PARAS    80u      /* each ~200 bytes: a chapter is ~16 KB, under the chunk's 20 KB */

static void book(wp_document *doc)
{
    static const char k_line[] =
        "the rain came over the hills before dawn, and by the time the village woke "
        "the river had risen to the old stone bridge; nobody could remember a spring "
        "like it, not even the miller, who remembered everything.";
    u32 cap = BK_CHAPTERS * (BK_PARAS + 1u) * (u32)(sizeof(k_line) + 16u), w = 0, c, p;
    char *t = (char *)mem_alloc(cap);
    u16 id = 0;

    ASSERT_TRUE(t != NULL);
    for (c = 0; c < BK_CHAPTERS; c++) {
        w += (u32)sprintf(t + w, "chapter %u\n", (unsigned)(c + 1u));
        for (p = 0; p < BK_PARAS; p++) w += (u32)sprintf(t + w, "%s\n", k_line);
    }
    ASSERT_TRUE(format_txt_import((const u8 *)t, w, doc) == WP_OK);   /* it inits doc */
    mem_free(t);
    ASSERT_TRUE(wp_style_ensure(doc, (const u8 *)"Heading 1", 9, &id) == WP_OK);
    for (c = 0; c < BK_CHAPTERS; c++)
        ASSERT_TRUE(wp_style_apply(doc, 0, c * (BK_PARAS + 1u), id) == WP_OK);
}

/* Lowercase letters left in the document's paragraphs. */
static u32 book_lower(wp_document *doc)
{
    wp_section *sec = wp_document_section_get(doc, 0);
    u32 pi, n = 0, k;
    u16 r;
    for (pi = 0; pi < sec->para_count; pi++) {
        wp_paragraph *para = wp_section_paragraph_get(sec, pi);
        for (r = 0; r < para->run_count; r++) {
            const u8 *b = wp_strpool_get(&doc->strings, para->runs[r].text);
            for (k = 0; k < para->runs[r].text.length; k++) if (b[k] >= 'a' && b[k] <= 'z') n++;
        }
    }
    return n;
}

static wp_bool para_lower(wp_document *doc, u32 pi)
{
    char t[300];
    ptext(doc, pi, t, sizeof(t));
    return (wp_bool)(t[0] >= 'a' && t[0] <= 'z');
}

void test_translate_book_in_chapters(void)
{
    wp_document doc;
    wp_translate_job job;
    u32 c;

    book(&doc);
    g_mode = TT_UPPER;
    g_calls = 0;
    g_fail_n = 0;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    ASSERT_EQ_U32(BK_CHAPTERS * (BK_PARAS + 1u), job.total);

    /* A chapter a chunk: each stops before the next Heading 1. */
    for (c = 0; c < BK_CHAPTERS; c++) {
        ASSERT_TRUE(!job.finished);
        ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
        ASSERT_EQ_U32(BK_PARAS + 1u, job.last.pieces);
        ASSERT_EQ_U32(c * (BK_PARAS + 1u), job.chunk_pi);
        ASSERT_TRUE(!para_lower(&doc, c * (BK_PARAS + 1u) + BK_PARAS));
        if (c + 1u < BK_CHAPTERS) ASSERT_TRUE(para_lower(&doc, (c + 1u) * (BK_PARAS + 1u)));
    }
    ASSERT_TRUE(job.finished);
    ASSERT_EQ_U32(BK_CHAPTERS, job.chunks);
    ASSERT_EQ_U32(job.total, job.report.translated);
    ASSERT_EQ_U32(0, book_lower(&doc));
    ASSERT_EQ_U32(0, wp_translate_job_left(&job, &doc));
    ASSERT_TRUE(wp_document_is_modified(&doc));
    wp_translate_job_free(&job);
    wp_document_free(&doc);
}

void test_translate_book_survives_a_dropped_link(void)
{
    wp_document doc;
    wp_translate_job job;
    u32 before;

    book(&doc);
    g_mode = TT_UPPER;
    g_calls = 0;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);

    /* The link goes twenty pieces into chapter 3. */
    g_fail_at = g_calls + 20u;
    g_fail_n = 1000000u;
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_ERR);
    ASSERT_TRUE(job.link_lost);
    ASSERT_EQ_U32(0, job.report.failed);
    ASSERT_EQ_U32(2u * (BK_PARAS + 1u) + 20u, job.done);
    ASSERT_TRUE(!para_lower(&doc, 2u * (BK_PARAS + 1u) + 19u));
    ASSERT_TRUE(para_lower(&doc, 2u * (BK_PARAS + 1u) + 20u));
    /* Still gone: nothing more done, nothing lost. */
    before = job.done;
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_ERR);
    ASSERT_EQ_U32(before, job.done);

    /* Back: it carries on at that piece, and the rest of the book follows. */
    g_fail_n = 0;
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(BK_PARAS + 1u - 20u, job.last.pieces);
    while (!job.finished) ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(job.total, job.report.translated);
    ASSERT_EQ_U32(0, job.report.failed);
    ASSERT_EQ_U32(0, book_lower(&doc));

    /* The link goes on a chapter's last paragraph: that refusal ends the
       chunk, the next chunk's three are the link lost. Every piece is
       counted once, done or left. */
    wp_translate_job_free(&job);
    wp_document_free(&doc);
    book(&doc);
    g_calls = 0;
    g_fail_at = 20u * (BK_PARAS + 1u) + BK_PARAS - 1u;   /* chapter 21's last two */
    g_fail_n = 1000000u;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    job.compact = WP_TRUE;                /* as the app runs it */
    while (job.chunks < 20u) ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_ERR);
    ASSERT_TRUE(job.link_lost);
    ASSERT_EQ_U32(job.total, job.done + wp_translate_job_left(&job, &doc));
    ASSERT_EQ_U32(0, job.report.failed);  /* the link's, not the text's: all to do again */
    ASSERT_EQ_U32(21u * (BK_PARAS + 1u) - 2u, job.done);
    g_fail_n = 0;
    while (!job.finished) ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(job.total, job.report.translated);
    ASSERT_EQ_U32(0, job.report.failed);

    /* Enter typed while it is stopped: both halves stay done, and going
       on asks nothing twice. */
    wp_translate_job_free(&job);
    wp_document_free(&doc);
    book(&doc);
    g_calls = 0;
    g_fail_at = BK_PARAS + 1u;            /* chapter 2's heading: the link goes there */
    g_fail_n = 1000000u;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_ERR);
    {
        wp_pos at;
        at.section = 0; at.paragraph = 0; at.run = 0; at.offset = 0;
        ASSERT_TRUE(wp_document_split_paragraph_raw(&doc, at, NULL) == WP_OK);
        at.paragraph = 2; at.offset = 4;
        ASSERT_TRUE(wp_document_split_paragraph_raw(&doc, at, NULL) == WP_OK);
    }
    ASSERT_EQ_U32(job.total, job.done + wp_translate_job_left(&job, &doc));
    g_fail_n = 0;
    while (!job.finished) ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(job.total, job.report.translated + job.report.failed);
    ASSERT_EQ_U32(0, book_lower(&doc));

    /* One piece refused on its own is left, counted, and not asked again. */
    wp_translate_job_free(&job);
    wp_document_free(&doc);
    book(&doc);
    g_calls = 0;
    g_fail_at = 5u;
    g_fail_n = 1u;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    while (!job.finished) ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(1, job.report.failed);
    ASSERT_EQ_U32(job.total - 1u, job.report.translated);
    ASSERT_EQ_U32(job.total, g_calls);
    ASSERT_TRUE(para_lower(&doc, 5u));
    g_fail_n = 0;
    wp_translate_job_free(&job);
    wp_document_free(&doc);
}

void test_translate_book_chapter_again(void)
{
    wp_document doc;
    wp_translate_job job;
    u32 first = BK_PARAS + 1u;

    book(&doc);
    g_mode = TT_UPPER;
    g_fail_n = 0;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_TRUE(!para_lower(&doc, first + 1u));

    /* Chapter 2 again: put back as it was, then done once more. */
    ASSERT_TRUE(wp_translate_job_redo(&job, &doc) == WP_OK);
    ASSERT_EQ_U32(BK_PARAS + 1u, job.done);
    ASSERT_EQ_U32(1, job.chunks);
    ASSERT_EQ_U32(BK_PARAS + 1u, job.report.translated);
    ASSERT_TRUE(para_lower(&doc, first));
    ASSERT_TRUE(para_lower(&doc, first + BK_PARAS));
    ASSERT_TRUE(!para_lower(&doc, first - 1u));
    ASSERT_TRUE(wp_translate_job_redo(&job, &doc) == WP_RANGE);   /* only the last chunk */
    g_mode = TT_SAME;
    ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(first, job.chunk_pi);
    ASSERT_TRUE(para_lower(&doc, first + 1u));               /* this time the translator's "same" */
    ASSERT_TRUE(para_lower(&doc, 2u * first));               /* chapter 3 untouched */
    ASSERT_EQ_U32(2u * (BK_PARAS + 1u), job.done);
    g_mode = TT_UPPER;
    wp_translate_job_free(&job);
    wp_document_free(&doc);
}

/* ---- the pool squeezed between chapters (T32.3) ------------------------ */

/* The document as RTF, or NULL if it could not be written. */
static u8 *rtf_of(wp_document *doc, u32 *len)
{
    u8 *b;
    *len = 0;
    (void)format_rtf_export(doc, NULL, 0, len);   /* the size; its status is "too small" */
    if (*len == 0) return NULL;
    b = (u8 *)mem_alloc(*len + 1u);
    if (b == NULL) return NULL;
    if (format_rtf_export(doc, b, *len, len) != WP_OK) { mem_free(b); return NULL; }
    return b;
}

void test_compact_strings_keeps_every_text(void)
{
    static const char k_rich[] =
        "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Times;}{\\f1 Helvetica;}}"
        "{\\stylesheet{\\s0 Normal;}{\\s1\\b Heading 1;}}"
        "\\pard\\s1 Title\\par "
        "\\pard Dear {\\f1 friend}, {\\b bold} and {\\i italic}{\\xe {\\v friend}}.\\par "
        "\\pard Claim{\\super\\chftn}{\\footnote\\pard {\\super\\chftn} A source.}\\par "
        "\\trowd\\trgaph100\\cellx2000\\cellx4000\\pard\\intbl one\\cell two\\cell\\row "
        "\\pard 2026\\par}";
    wp_document doc;
    wp_span h;
    u8 *before, *after;
    u32 bl, al, freed = 1, len0, k;
    wp_translate_job job;

    ASSERT_TRUE(format_rtf_import((const u8 *)k_rich, (u32)strlen(k_rich), &doc) == WP_OK);
    ASSERT_TRUE(wp_notes_renumber(&doc) == WP_OK);
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Page #", 6, &h) == WP_OK);
    doc.sections[0].header = h;
    /* Dead text in the middle: a header replaced, twice. */
    for (k = 0; k < 2; k++) {
        ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Old footer text", 15, &h) == WP_OK);
        doc.sections[0].footer = h;
    }
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"Footer", 6, &h) == WP_OK);
    doc.sections[0].footer = h;
    /* Dead text before the rest: the title's old words, replaced. */
    ASSERT_TRUE(wp_strpool_append(&doc.strings, (const u8 *)"New title", 9, &h) == WP_OK);
    para_at(&doc, 0)->runs[0].text = h;
    /* A span across others: the header is "ear friend," -- inside
       "Dear ", over "friend" and into ", ". */
    h = para_at(&doc, 1)->runs[0].text;
    h.offset += 1u;
    h.length = 11u;
    doc.sections[0].header = h;
    before = rtf_of(&doc, &bl);
    ASSERT_TRUE(before != NULL);
    len0 = doc.strings.length;
    ASSERT_TRUE(wp_document_compact_strings(&doc, &freed) == WP_OK);
    ASSERT_TRUE(freed >= 30u);
    ASSERT_EQ_U32(len0 - freed, doc.strings.length);
    after = rtf_of(&doc, &al);
    ASSERT_TRUE(after != NULL);
    ASSERT_EQ_U32(bl, al);
    ASSERT_TRUE(memcmp(before, after, bl) == 0);
    /* Twice is nothing more to do. */
    ASSERT_TRUE(wp_document_compact_strings(&doc, &freed) == WP_OK);
    ASSERT_EQ_U32(0, freed);
    mem_free(before);
    mem_free(after);
    wp_document_free(&doc);

    /* A book translated with the pool squeezed between chapters: the
       same words as without, in a pool smaller by about the English. */
    book(&doc);
    g_mode = TT_UPPER;
    g_fail_n = 0;
    ASSERT_TRUE(wp_translate_job_start(&job, &doc, "el") == WP_OK);
    job.compact = WP_TRUE;
    len0 = doc.strings.length;
    while (!job.finished) ASSERT_TRUE(wp_translate_job_next(&job, &doc, tr_test_fn, NULL, NULL) == WP_OK);
    ASSERT_EQ_U32(job.total, job.report.translated);
    ASSERT_EQ_U32(0, book_lower(&doc));
    ASSERT_TRUE(job.freed > len0 / 2u);
    ASSERT_TRUE(doc.strings.length < len0 + len0 / 2u);
    {
        char t[300];
        ptext(&doc, 1, t, sizeof(t));
        ASSERT_TRUE(strncmp(t, "THE RAIN CAME OVER THE HILLS", 28) == 0);
        ptext(&doc, BK_CHAPTERS * (BK_PARAS + 1u) - 1u, t, sizeof(t));
        ASSERT_TRUE(strncmp(t, "THE RAIN CAME OVER THE HILLS", 28) == 0);
    }
    wp_translate_job_free(&job);
    wp_document_free(&doc);
}
