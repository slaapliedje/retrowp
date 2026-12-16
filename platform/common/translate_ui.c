/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "actions.h"
#include "app_ctx.h"
#include "translate.h"
#include "offload.h"
#include "editing.h"
#include "keymap.h"
#include "viewport.h"
#include "platform.h"

/* Tools > Translate... (M32 T32.2; actions.h, wp_action_translate). The
   engine does the work (engine/src/translate.c); this is the asking,
   the progress and the saving. Every function another module calls back
   is global, so this file can be a DOS overlay. */

/* The progress line's language, and the line itself (ctx->busy). */
static const char *g_lang_name;
static char g_busy[72];

static u32 put_u(char *o, u32 n)
{
    char d[10];
    u32 k = 0, w = 0;
    do { d[k++] = (char)('0' + n % 10u); n /= 10u; } while (n != 0 && k < 10);
    while (k > 0) o[w++] = d[--k];
    o[w] = '\0';
    return w;
}

/* "Translating into Greek: 3 of 120 (Esc stops)" on the status line,
   and the writer's Esc. Global: the engine calls it. */
wp_bool wp_translate_ui_progress(void *user, u32 done, u32 total)
{
    wp_app_ctx *ctx = (wp_app_ctx *)user;
    char *b = g_busy;
    u32 n;

    strcpy(b, "Translating into ");
    n = (u32)strlen(b);
    strncpy(b + n, g_lang_name, 16);
    b[n + 16] = '\0';
    n = (u32)strlen(b);
    b[n++] = ':';
    b[n++] = ' ';
    n += put_u(b + n, done + 1u > total ? total : done + 1u);
    strcpy(b + n, " of ");
    n += 4;
    n += put_u(b + n, total);
    strcpy(b + n, " (Esc stops)");
    ctx->busy = g_busy;
    if (ctx->busy_poll != NULL && ctx->busy_poll(ctx)) return WP_FALSE;
    return WP_TRUE;
}

/* The gateway can translate: the link up (the shell's own way) and the
   op in its CAPS. */
static wp_bool can_translate(wp_app_ctx *ctx)
{
    offload_capabilities caps;

    if (ctx->ensure_offload != NULL) (void)ctx->ensure_offload();
    if (!offload_available() || offload_query(&caps) != WP_OK) return WP_FALSE;
    return (wp_bool)((caps.ops_supported & (1uL << (u32)OFFLOAD_TRANSLATE)) != 0);
}

/* The language, in a form of one field: a choice of fifteen is more than
   a choice dialog shows (nine on a text screen and the ST), and a form's
   choice steps through any number, or pops them up where the machine
   has popups. Starts at the last language chosen. */
static u32 g_last_language = 11;          /* Greek, the pilot (wp_translate_languages) */

static wp_bool g_last_review;

static u32 pick_language(wp_app_ctx *ctx, wp_bool *review, wp_bool *cancelled)
{
    static const char *names[24];
    static const char *const k_no_yes[] = { "No", "Yes" };
    plat_form_field f[2];
    u32 i, n = 0;

    for (i = 0; i < wp_translate_language_count && n < 24; i++) names[n++] = wp_translate_languages[i].name;
    memset(f, 0, sizeof(f));
    f[0].kind = PLAT_FORM_CHOICE;
    f[0].label = "Into";
    f[0].options = names;
    f[0].option_count = n;
    f[0].index = g_last_language < n ? g_last_language : 0;
    f[1].kind = PLAT_FORM_CHOICE;
    f[1].label = "Check chapters";      /* 17 letters is all the ST's form shows */
    f[1].options = k_no_yes;
    f[1].option_count = 2;
    f[1].index = g_last_review ? 1u : 0u;
    *cancelled = WP_TRUE;
    if (plat_dialog_form(ctx->window, (const u8 *)"Translate the document", 22, f, 2, cancelled) != WP_OK) {
        *cancelled = WP_TRUE;
        return 0;
    }
    if (*cancelled || f[0].index >= n) { *cancelled = WP_TRUE; return 0; }
    g_last_language = f[0].index;
    g_last_review = (wp_bool)(f[1].index == 1u);
    *review = g_last_review;
    return f[0].index;
}

/* The document is another one now: no file, no undo, the caret and the
   view at its top -- wp_action_replace_document's reset, for a document
   changed where it is rather than swapped. */
static void now_a_new_document(wp_app_ctx *ctx)
{
    wp_undo_journal_free(ctx->journal);
    wp_undo_journal_init(ctx->journal);
    wp_keymap_free(ctx);
    wp_keymap_init(ctx, (wp_keymap_id)ctx->keymap_id, ctx->doc, ctx->journal);
    wp_viewport_reset(&ctx->view);
    ctx->doc_path[0] = '\0';
    ctx->doc_rtf = WP_FALSE;
    ctx->input_armed = WP_FALSE;
}

/* The original's name with the language after it and `ext` on the end:
   C:\BOOKS\NOVEL.RTF -> C:\BOOKS\NOVEL_EL.ODT. On a machine of 8.3 names
   (a '\\' between folders: the ST, DOS) the name is cut to five letters
   first. "" when the document had no file. */
static void suggest_name(const char *orig, char sep, const char *code, const char *ext,
                         char *out, u32 cap)
{
    u32 n = (u32)strlen(orig), cut = 0, dot, i, w, stem, upper = 0, lower = 0;
    char c;

    out[0] = '\0';
    if (n == 0) return;
    for (i = 0; i < n; i++) if (orig[i] == sep || orig[i] == ':' || orig[i] == '/') cut = i + 1;
    dot = n;
    for (i = n; i > cut; i--) if (orig[i - 1] == '.') { dot = i - 1; break; }
    stem = dot - cut;
    if (sep == '\\' && stem > 5) stem = 5;
    for (i = cut; i < cut + stem; i++) {
        if (orig[i] >= 'A' && orig[i] <= 'Z') upper++;
        if (orig[i] >= 'a' && orig[i] <= 'z') lower++;
    }
    if (cut + stem + 1 + strlen(code) + strlen(ext) + 1 > cap) return;
    memcpy(out, orig, cut + stem);
    w = cut + stem;
    out[w++] = '_';
    for (i = 0; code[i] != '\0'; i++) {
        c = code[i];
        if (upper > lower && c >= 'a' && c <= 'z') c = (char)(c - 32);
        out[w++] = c;
    }
    for (i = 0; ext[i] != '\0'; i++) {
        c = ext[i];
        if (lower >= upper && lower > 0 && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        out[w++] = c;
    }
    out[w] = '\0';
}

/* path with its extension made `ext` (".ODT"), matching the case of what
   the writer typed. */
static void force_extension(char *path, u32 cap, const char *ext, char sep)
{
    u32 n = (u32)strlen(path), cut = 0, i, dot;
    wp_bool lower = WP_FALSE;

    for (i = 0; i < n; i++) if (path[i] == sep || path[i] == ':' || path[i] == '/') cut = i + 1;
    dot = n;
    for (i = n; i > cut; i--) if (path[i - 1] == '.') { dot = i - 1; break; }
    for (i = cut; i < dot; i++) if (path[i] >= 'a' && path[i] <= 'z') lower = WP_TRUE;
    if (dot + strlen(ext) + 1 > cap) return;
    for (i = 0; ext[i] != '\0'; i++) {
        char c = ext[i];
        if (lower && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        path[dot + i] = c;
    }
    path[dot + i] = '\0';
}

/* "Save the translation as": RTF, ODT, Word, PDF or not now; then the
   picker (from the suggested name) and the save, by the name's
   extension, as File > Save As does. */
static void offer_save(wp_app_ctx *ctx, const char *orig, const char *code)
{
    static const char *const k_labels[] = { "RTF", "ODT", "Word", "PDF", "Not now" };
    const u8 *labels[5];
    u32 lens[5], i, chosen = 0;
    wp_bool cancelled = WP_TRUE;
    const char *ext;
    /* Static: two paths are a lot for a 4 KB Amiga stack. */
    static char path[WP_APP_PATH_MAX];

    if (ctx->pick_path == NULL) {
        wp_action_tell(ctx, "Save the translation with File > Save As");
        return;
    }
    for (i = 0; i < 5; i++) {
        labels[i] = (const u8 *)k_labels[i];
        lens[i] = (u32)strlen(k_labels[i]);
    }
    if (plat_dialog_choice(ctx->window, (const u8 *)"Save the translation as", 23, labels, lens, 5, 0,
                           &cancelled, &chosen) != WP_OK || cancelled || chosen >= 4)
        return;
    ext = chosen == 0 ? ".RTF" : chosen == 1 ? ".ODT" : chosen == 3 ? ".PDF"
        : ctx->path_sep == '\\' ? ".DOC" : ".DOCX";

    /* The picker starts from the document's name, so give it one for the
       moment; a cancelled picker leaves the translation with none. */
    suggest_name(orig, ctx->path_sep, code, ext, ctx->doc_path, (u32)sizeof(ctx->doc_path));
    if (!ctx->pick_path(ctx, WP_TRUE, path, (u32)sizeof(path))) {
        ctx->doc_path[0] = '\0';
        return;
    }
    ctx->doc_path[0] = '\0';
    force_extension(path, (u32)sizeof(path), ext, ctx->path_sep);
    (void)wp_action_save_file(ctx, path, (wp_image_source *)ctx->image_source);
}

/* "Translated into Greek: 120 paragraphs." and what did not go well. */
static void tell_result(wp_app_ctx *ctx, const wp_translate_report *rep, wp_status st)
{
    char msg[200];
    u32 n;

    if (st == WP_NOMEM) {
        wp_action_tell(ctx, "Not enough memory to finish translating: the rest is as it was");
        return;
    }
    strcpy(msg, rep->cancelled ? "Stopped: " : "Translated into ");
    n = (u32)strlen(msg);
    if (!rep->cancelled) {
        strcpy(msg + n, g_lang_name);
        n = (u32)strlen(msg);
        msg[n++] = ':';
        msg[n++] = ' ';
    }
    n += put_u(msg + n, rep->translated);
    strcpy(msg + n, " of ");
    n += 4;
    n += put_u(msg + n, rep->pieces);
    strcpy(msg + n, " paragraphs");
    n = (u32)strlen(msg);
    if (rep->plain > 0) {
        strcpy(msg + n, "; ");
        n += 2;
        n += put_u(msg + n, rep->plain);
        strcpy(msg + n, " lost their bold or italics");
        n = (u32)strlen(msg);
    }
    if (rep->failed > 0) {
        strcpy(msg + n, "; ");
        n += 2;
        n += put_u(msg + n, rep->failed);
        strcpy(msg + n, " could not be done");
        n = (u32)strlen(msg);
    }
    if (st != WP_OK && !rep->cancelled) {
        strcpy(msg + n, ". The Pi stopped answering");
        n = (u32)strlen(msg);
    }
    (void)n;
    wp_action_tell(ctx, msg);
}

/* ---- the job: a chapter at a time (T32.3) ------------------------------ */

static wp_translate_job g_job;
static wp_bool g_job_on;              /* a translation stopped half way */
static u16     g_job_gen;             /* ctx->doc_generation it belongs to */
static u32     g_job_li;              /* its language */
static wp_bool g_job_review;          /* stop after each chapter */
static wp_bool g_job_new;             /* the document has become the translation */
static char    g_orig[WP_APP_PATH_MAX];  /* the original's name, for the save */

/* "<head>243 of 2430 done. Tools > Translate... goes on from there" */
static void tell_stopped(wp_app_ctx *ctx, const char *head)
{
    char msg[120];
    u32 w;

    strcpy(msg, head);
    w = (u32)strlen(msg);
    w += put_u(msg + w, g_job.done);
    strcpy(msg + w, " of ");
    w += 4;
    w += put_u(msg + w, g_job.total);
    strcpy(msg + w, " done. Tools > Translate... goes on from there");
    wp_action_tell(ctx, msg);
}

static void job_forget(void)
{
    if (g_job_on) wp_translate_job_free(&g_job);
    g_job_on = WP_FALSE;
}

/* What the job changed went round the journal: nothing in it can be
   undone any more. */
static void journal_reset(wp_app_ctx *ctx)
{
    wp_undo_journal_free(ctx->journal);
    wp_undo_journal_init(ctx->journal);
}

/* The caret at the last chunk's start and the view following it, so
   the writer reads the chapter just done. */
static void show_chunk(wp_app_ctx *ctx)
{
    wp_pos *c = wp_keymap_cursor(ctx);

    if (c != NULL) {
        c->section = g_job.chunk_si;
        c->paragraph = g_job.chunk_pi;
        c->run = 0;
        c->offset = 0;
        (void)wp_viewport_follow_cursor(&ctx->view, ctx->doc, c);
    }
    if (ctx->repaint != NULL) ctx->repaint(ctx);
}

/* "Chapter 3 is done: 243 of 2430." and Go on / Translate again / Stop. */
static u32 ask_chunk(wp_app_ctx *ctx, const char *head, wp_bool again_ok)
{
    static const char *const k_labels[] = { "Go on", "Translate it again", "Stop here" };
    const u8 *labels[3];
    u32 lens[3], i, n = 0, chosen = 0, map[3];
    wp_bool cancelled = WP_TRUE;
    char msg[80];
    u32 w;

    for (i = 0; i < 3; i++) {
        if (i == 1 && !again_ok) continue;
        labels[n] = (const u8 *)k_labels[i];
        lens[n] = (u32)strlen(k_labels[i]);
        map[n++] = i;
    }
    strcpy(msg, head);
    w = (u32)strlen(msg);
    w += put_u(msg + w, g_job.done);
    strcpy(msg + w, " of ");
    w += 4;
    w += put_u(msg + w, g_job.total);
    if (plat_dialog_choice(ctx->window, (const u8 *)msg, w, labels, lens, n, 0,
                           &cancelled, &chosen) != WP_OK || cancelled || chosen >= n)
        return 2;                     /* closed: stop here, resumable */
    return map[chosen];
}

/* The job run on: chunk after chunk until the end, a stop, or the link
   goes. Every exit leaves the document a translation in progress (when
   anything was done) and says how far it got. */
static void job_run(wp_app_ctx *ctx)
{
    wp_status st = WP_OK;
    static const char k_head[] = "Chapter done: ";

    for (;;) {
        st = wp_translate_job_next(&g_job, ctx->doc, wp_translate_offload, wp_translate_ui_progress, ctx);
        ctx->busy = NULL;
        if (g_job.report.translated > 0 && !g_job_new) {
            now_a_new_document(ctx);
            g_job_new = WP_TRUE;
        }
        journal_reset(ctx);
        if (st != WP_OK || g_job.finished) break;
        if (g_job_review) {
            u32 ans;
            show_chunk(ctx);
            ans = ask_chunk(ctx, k_head, WP_TRUE);
            if (ans == 1) {
                if (wp_translate_job_redo(&g_job, ctx->doc) != WP_OK) break;
                continue;
            }
            if (ans == 2) {
                if (ctx->repaint != NULL) ctx->repaint(ctx);
                tell_stopped(ctx, "Stopped: ");
                return;
            }
        }
    }
    if (ctx->repaint != NULL) ctx->repaint(ctx);
    if (st == WP_OK && g_job.finished) {
        u32 li = g_job_li;
        tell_result(ctx, &g_job.report, WP_OK);
        job_forget();
        if (g_job_new) offer_save(ctx, g_orig, wp_translate_languages[li].code);
        return;
    }
    if (st == WP_NOMEM) { tell_result(ctx, &g_job.report, st); job_forget(); return; }
    tell_stopped(ctx, g_job.link_lost ? "The Pi stopped answering: " : "Stopped: ");
}

/* A translation stopped half way, on this document: go on with it,
   translate the last chapter again (straight after it, nothing edited
   since), or stop it for good. WP_TRUE when it was handled here. */
static wp_bool job_resume(wp_app_ctx *ctx)
{
    static const char *const k_labels[] = { "Go on", "Translate the last chapter again", "Stop translating" };
    const u8 *labels[3];
    u32 lens[3], i, n = 0, chosen = 0, map[3];
    wp_bool cancelled = WP_TRUE, again;
    char msg[96];
    u32 w;

    if (!g_job_on) return WP_FALSE;
    if (g_job_gen != ctx->doc_generation) { job_forget(); return WP_FALSE; }
    again = (wp_bool)(g_job.snap_count > 0 && !wp_undo_can_undo(ctx->journal));
    for (i = 0; i < 3; i++) {
        if (i == 1 && !again) continue;
        labels[n] = (const u8 *)k_labels[i];
        lens[n] = (u32)strlen(k_labels[i]);
        map[n++] = i;
    }
    /* "Into Greek: 316 left" -- the ST's choice title is about 36 letters. */
    strcpy(msg, "Into ");
    strcat(msg, wp_translate_languages[g_job_li].name);
    w = (u32)strlen(msg);
    strcpy(msg + w, ": ");
    w += 2;
    w += put_u(msg + w, wp_translate_job_left(&g_job, ctx->doc));
    strcpy(msg + w, " left");
    w = (u32)strlen(msg);
    if (plat_dialog_choice(ctx->window, (const u8 *)msg, w, labels, lens, n, 0,
                           &cancelled, &chosen) != WP_OK || cancelled || chosen >= n)
        return WP_TRUE;
    if (map[chosen] == 2) {
        tell_result(ctx, &g_job.report, WP_ERR);
        job_forget();
        return WP_TRUE;
    }
    if (!can_translate(ctx)) {
        wp_action_tell(ctx, "Translating needs the Pi's gateway, with a language model on it");
        return WP_TRUE;
    }
    g_lang_name = wp_translate_languages[g_job_li].name;
    /* Edits made while it was stopped go round the translation too: the
       old words are squeezed out of the pool, which the journal's
       records point into. */
    journal_reset(ctx);
    if (map[chosen] == 1 && wp_translate_job_redo(&g_job, ctx->doc) != WP_OK) {
        wp_action_tell(ctx, "That chapter can't be put back now");
        return WP_TRUE;
    }
    job_run(ctx);
    return WP_TRUE;
}

wp_status wp_action_translate(wp_app_ctx *ctx)
{
    wp_bool cancelled, review = WP_FALSE;
    u32 li;

    if (ctx == NULL || !ctx->doc_loaded) return WP_OK;
    if (job_resume(ctx)) return WP_OK;
    if (!can_translate(ctx)) {
        wp_action_tell(ctx, "Translating needs the Pi's gateway, with a language model on it");
        return WP_OK;
    }
    li = pick_language(ctx, &review, &cancelled);
    if (cancelled) return WP_OK;
    /* The document on screen becomes the translation; its file stays as
       it is, but unsaved changes would be lost with the original words. */
    if (wp_document_is_modified(ctx->doc) && !wp_action_confirm_discard(ctx)) return WP_OK;

    g_lang_name = wp_translate_languages[li].name;
    strcpy(g_orig, ctx->doc_path);
    if (wp_translate_job_start(&g_job, ctx->doc, wp_translate_languages[li].code) != WP_OK) {
        wp_action_tell(ctx, "Not enough memory to translate");
        return WP_OK;
    }
    g_job.compact = WP_TRUE;            /* the journal is reset before every chunk */
    g_job_on = WP_TRUE;
    g_job_gen = ctx->doc_generation;
    g_job_li = li;
    g_job_review = review;
    g_job_new = WP_FALSE;
    if (ctx->repaint != NULL) ctx->repaint(ctx);
    job_run(ctx);
    return WP_OK;
}
