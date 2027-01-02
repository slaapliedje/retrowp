/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "docs.h"
#include "mergeview.h"
#include "app_ctx.h"
#include "actions.h"
#include "recovery.h"
#include "autosave.h"
#include "docmodel.h"

/* A document that is open and not the current one: the fields of
   wp_app_ctx that belong to it, under their names there. */
typedef struct wp_parked_doc {
    wp_document       doc;
    wp_undo_journal   journal;
    wp_keymap_state   km;
    u32               top_line;
    wp_bool           manual;
    i32               current_size_twips;
    u8                align;
    u16               style_flags;
    wp_font           current_font;
    wp_bool           input_armed;
    wp_pos            input_at;
    char              doc_path[WP_APP_PATH_MAX];
    wp_bool           doc_rtf;
    u16               doc_generation;
    wp_bool           recovery_owned;
    u8                recovery_slot;
    wp_autosave_state autosave;
    u8                print_booklet;
    wp_bool           doc_loaded;
} wp_parked_doc;

#define NAME_CAP 34u

static void swap_bytes(void *a, void *b, u32 n)
{
    u8 *x = (u8 *)a, *y = (u8 *)b, t;

    while (n-- > 0) {
        t = *x;
        *x++ = *y;
        *y++ = t;
    }
}

#define SWAP(a, b) swap_bytes(&(a), &(b), (u32)sizeof(a))

/* The current document and *p change places. The keymap arms hold
   pointers to ctx->doc and ctx->journal, which stay where they are: only
   what is in them moves, so the pointers are right on both sides. */
static void exchange(wp_app_ctx *ctx, wp_parked_doc *p)
{
    wp_keymap_register mine, theirs;
    wp_autosave_state keep;

    wp_merge_view_names(ctx);
    wp_keymap_drop_reading(ctx);
    ctx->prompt.active = WP_FALSE;      /* a question about the other one */
    wp_keymap_take_register((wp_keymap_id)ctx->keymap_id, &ctx->km, &mine);
    wp_keymap_take_register((wp_keymap_id)ctx->keymap_id, &p->km, &theirs);
    SWAP(*ctx->doc, p->doc);
    SWAP(*ctx->journal, p->journal);
    SWAP(ctx->km, p->km);
    /* The register stays with the writer. */
    wp_keymap_give_register((wp_keymap_id)ctx->keymap_id, &ctx->km, &mine);
    wp_keymap_give_register((wp_keymap_id)ctx->keymap_id, &p->km, &theirs);

    SWAP(ctx->view.top_line, p->top_line);
    SWAP(ctx->view.manual, p->manual);
    SWAP(ctx->current_size_twips, p->current_size_twips);
    SWAP(ctx->align, p->align);
    SWAP(ctx->style_flags, p->style_flags);
    SWAP(ctx->current_font, p->current_font);
    SWAP(ctx->input_armed, p->input_armed);
    SWAP(ctx->input_at, p->input_at);
    SWAP(ctx->doc_path, p->doc_path);
    SWAP(ctx->doc_rtf, p->doc_rtf);
    SWAP(ctx->doc_generation, p->doc_generation);
    SWAP(ctx->recovery_owned, p->recovery_owned);
    SWAP(ctx->recovery_slot, p->recovery_slot);
    SWAP(ctx->print_booklet, p->print_booklet);
    SWAP(ctx->doc_loaded, p->doc_loaded);
    /* The writer's interval, and whether a full disk has been reported,
       are the program's, not the document's. */
    keep = ctx->autosave;
    SWAP(ctx->autosave, p->autosave);
    ctx->autosave.minutes = keep.minutes;
    ctx->autosave.told = keep.told;
}

/* Nothing is lost when this one goes: no file and no changes. */
static wp_bool replaceable(const wp_app_ctx *ctx)
{
    return (wp_bool)(!ctx->doc_loaded ||
                     (ctx->doc_path[0] == '\0' && !wp_document_is_modified(ctx->doc)));
}

/* The lowest recovery file no open document has. */
static u8 free_slot(const wp_app_ctx *ctx)
{
    u8 slot;
    u32 i;

    for (slot = 0; slot < (u8)WP_DOCS_MAX; slot++) {
        for (i = 0; i < ctx->parked_count; i++) {
            if (ctx->parked[i]->recovery_slot == slot) break;
        }
        if (i == ctx->parked_count) break;
    }
    return slot;
}

/* parked[i] becomes the current document, and the current one the last
   parked: the array runs from the least to the most recently used. */
static void activate(wp_app_ctx *ctx, u32 i)
{
    wp_parked_doc *p = ctx->parked[i];

    exchange(ctx, p);
    for (; i + 1u < ctx->parked_count; i++) ctx->parked[i] = ctx->parked[i + 1u];
    ctx->parked[i] = p;
}

/* Unsaved changes reach the recovery file before the document is parked:
   autosave looks only at the current one. */
static void cover(wp_app_ctx *ctx)
{
    if (!ctx->doc_loaded || !wp_document_is_modified(ctx->doc)) return;
    if (ctx->recovery_path == NULL || ctx->autosave.minutes == 0) return;
    if (ctx->recovery_owned && ctx->doc->edits == ctx->autosave.written) return;
    (void)wp_recovery_write(ctx, ctx->image_source);
}

u32 wp_docs_open(const wp_app_ctx *ctx)
{
    return (u32)ctx->parked_count + 1u;
}

wp_bool wp_docs_ask(wp_app_ctx *ctx)
{
    if (!ctx->keep_open) return wp_action_confirm_discard(ctx);
    if (replaceable(ctx) || wp_docs_open(ctx) < WP_DOCS_MAX) return WP_TRUE;
    wp_action_tell(ctx, "Eight documents are open. Close one first.");
    return WP_FALSE;
}

static void drop_table(wp_app_ctx *ctx)
{
    if (ctx->parked_count > 0 || ctx->parked == NULL) return;
    mem_free(ctx->parked);
    ctx->parked = NULL;
}

wp_status wp_docs_make_room(wp_app_ctx *ctx)
{
    wp_parked_doc *p;

    if (!ctx->keep_open || replaceable(ctx)) return WP_OK;
    if (!wp_docs_ask(ctx)) return WP_RANGE;
    if (ctx->parked == NULL) {
        ctx->parked = (wp_parked_doc **)mem_alloc((u32)((WP_DOCS_MAX - 1u) * sizeof(*ctx->parked)));
    }
    p = ctx->parked != NULL ? (wp_parked_doc *)mem_alloc((u32)sizeof(*p)) : NULL;
    if (p == NULL) {
        drop_table(ctx);
        wp_action_tell(ctx, "Not enough memory for another document.");
        return WP_NOMEM;
    }
    cover(ctx);
    memset(p, 0, sizeof(*p));
    exchange(ctx, p);
    ctx->parked[ctx->parked_count++] = p;
    /* The current place is empty now (doc_loaded false). Its keymap arm
       is all zeroes; the register already in it is kept. */
    wp_keymap_renew(ctx);
    wp_undo_journal_init(ctx->journal);
    ctx->recovery_slot = free_slot(ctx);
    return WP_OK;
}

wp_bool wp_docs_show_path(wp_app_ctx *ctx, const char *path)
{
    u32 i;

    for (i = 0; i < ctx->parked_count; i++) {
        if (strcmp(ctx->parked[i]->doc_path, path) == 0) {
            cover(ctx);
            activate(ctx, i);
            return WP_TRUE;
        }
    }
    return WP_FALSE;
}

static const char *file_name(const char *path)
{
    const char *name = path;

    for (; *path != '\0'; path++) {
        if (*path == '\\' || *path == '/' || *path == ':') name = path + 1;
    }
    return name;
}

/* The name, cut to fit a dialog, with a star for unsaved changes. */
static void label_of(const char *path, wp_bool changed, char *out)
{
    const char *name = file_name(path);
    u32 n = 0;

    if (name[0] == '\0') name = "Untitled";
    if (changed) out[n++] = '*';
    while (*name != '\0' && n + 1u < NAME_CAP) out[n++] = *name++;
    out[n] = '\0';
}

wp_status wp_docs_dialog(wp_app_ctx *ctx)
{
    static char names[WP_DOCS_MAX][NAME_CAP];   /* static: a 4 KB Amiga stack */
    const u8 *labels[WP_DOCS_MAX];
    u32 lens[WP_DOCS_MAX];
    u8 which[WP_DOCS_MAX];                      /* a parked index, or the count for the current one */
    u32 n = wp_docs_open(ctx), i, k, def = 0, chosen = 0;
    wp_bool cancelled = WP_TRUE;
    wp_status st;

    if (n == 1u) {
        wp_action_tell(ctx, "Only this document is open.");
        return WP_OK;
    }
    /* In the order they were opened, which does not change as the writer
       goes from one to another. */
    for (i = 0; i < n; i++) {
        u16 gen = i < ctx->parked_count ? ctx->parked[i]->doc_generation : ctx->doc_generation;
        for (k = i; k > 0; k--) {
            u16 g = which[k - 1u] < ctx->parked_count ? ctx->parked[which[k - 1u]]->doc_generation
                                                      : ctx->doc_generation;
            if (g < gen) break;
            which[k] = which[k - 1u];
        }
        which[k] = (u8)i;
    }
    for (i = 0; i < n; i++) {
        if (which[i] < ctx->parked_count) {
            const wp_parked_doc *p = ctx->parked[which[i]];
            label_of(p->doc_path, wp_document_is_modified(&p->doc), names[i]);
        } else {
            label_of(ctx->doc_path, wp_document_is_modified(ctx->doc), names[i]);
            def = i;
        }
        labels[i] = (const u8 *)names[i];
        lens[i] = (u32)strlen(names[i]);
    }
    st = plat_dialog_choice(ctx->window, (const u8 *)"Documents", 9, labels, lens, n, def,
                            &cancelled, &chosen);
    if (st != WP_OK) return st;
    if (cancelled || chosen >= n || which[chosen] >= ctx->parked_count) return WP_OK;
    cover(ctx);
    activate(ctx, which[chosen]);
    return WP_OK;
}

static void free_parked(wp_parked_doc *p)
{
    if (p->doc_loaded) {
        wp_undo_journal_free(&p->journal);
        wp_document_free(&p->doc);
    }
    mem_free(p);        /* its keymap arm owns nothing: exchange took the register */
}

wp_bool wp_docs_close(wp_app_ctx *ctx)
{
    wp_parked_doc *p;

    if (ctx->parked_count == 0) return WP_FALSE;
    wp_recovery_settled(ctx);
    p = ctx->parked[--ctx->parked_count];
    exchange(ctx, p);
    free_parked(p);
    drop_table(ctx);
    return WP_TRUE;
}

static wp_bool lose_changes(wp_app_ctx *ctx, const char *path)
{
    static const char k_lead[] = "Lose changes to ";
    const u8 *labels[2];
    u32 lens[2], chosen = 1u, n;
    wp_bool cancelled = WP_FALSE;
    char msg[sizeof(k_lead) + NAME_CAP + 1u];

    strcpy(msg, k_lead);
    label_of(path, WP_FALSE, msg + sizeof(k_lead) - 1u);
    n = (u32)strlen(msg);
    msg[n++] = '?';
    labels[0] = (const u8 *)"Discard changes";
    lens[0] = 15;
    labels[1] = (const u8 *)"Cancel";
    lens[1] = 6;
    if (plat_dialog_choice(ctx->window, (const u8 *)msg, n, labels, lens, 2u, 1u,
                           &cancelled, &chosen) != WP_OK) return WP_FALSE;
    return (wp_bool)(!cancelled && chosen == 0u);
}

/* These two are global, not static: DOS overlays hand on only a global
   function's address (Makefile, DOS_OVERLAID). */
void wp_docs_settle_one(wp_app_ctx *ctx, void *user);
void wp_docs_write_one(wp_app_ctx *ctx, void *user);

void wp_docs_settle_one(wp_app_ctx *ctx, void *user)
{
    (void)user;
    wp_recovery_settled(ctx);
}

wp_bool wp_docs_leave(wp_app_ctx *ctx)
{
    u32 i;

    if (ctx->parked_count == 0) {
        if (!wp_action_confirm_discard(ctx)) return WP_FALSE;
    } else {
        if (ctx->doc_loaded && wp_document_is_modified(ctx->doc) &&
            !lose_changes(ctx, ctx->doc_path)) return WP_FALSE;
        for (i = ctx->parked_count; i-- > 0;) {
            const wp_parked_doc *p = ctx->parked[i];
            if (wp_document_is_modified(&p->doc) && !lose_changes(ctx, p->doc_path)) return WP_FALSE;
        }
    }
    /* Only now: a "no" to the last question must leave every copy. */
    wp_recovery_settled(ctx);
    wp_docs_each(ctx, wp_docs_settle_one, NULL);
    return WP_TRUE;
}

typedef struct { wp_image_source *src; wp_bool ok; } write_job;

void wp_docs_write_one(wp_app_ctx *ctx, void *user)
{
    write_job *job = (write_job *)user;

    if (!wp_document_is_modified(ctx->doc)) return;
    if (ctx->recovery_owned && ctx->doc->edits == ctx->autosave.written) return;
    if (wp_recovery_write(ctx, job->src) != WP_OK) job->ok = WP_FALSE;
}

wp_bool wp_docs_recovery_write(wp_app_ctx *ctx, wp_image_source *img_src)
{
    write_job job;

    job.src = img_src;
    job.ok = WP_TRUE;
    wp_docs_each(ctx, wp_docs_write_one, &job);
    return job.ok;
}

void wp_docs_each(wp_app_ctx *ctx, void (*fn)(wp_app_ctx *ctx, void *user), void *user)
{
    u32 i;

    for (i = 0; i < ctx->parked_count; i++) {
        exchange(ctx, ctx->parked[i]);
        fn(ctx, user);
        exchange(ctx, ctx->parked[i]);
    }
}

void wp_docs_free(wp_app_ctx *ctx)
{
    wp_merge_view_names(ctx);
    while (ctx->parked_count > 0) free_parked(ctx->parked[--ctx->parked_count]);
    drop_table(ctx);
}
