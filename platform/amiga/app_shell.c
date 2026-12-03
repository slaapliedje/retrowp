/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include <stddef.h>

#include <exec/types.h>
#include <intuition/classusr.h>
#include <intuition/classes.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>
#include <libraries/mui.h>
#include <libraries/asl.h>
#include <devices/inputevent.h>
#include <devices/printer.h>
#include <devices/parallel.h>
#include <devices/timer.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>
#include <proto/muimaster.h>
#include <proto/keymap.h>
#include <proto/asl.h>

#include "platform.h"
#include "app_shell.h"
#include "app_shell_internal.h"
#include "docmodel.h"
#include "layout.h"
#include "devout.h"
#include "format_txt.h"
#include "format_prn.h"
#include "format_ws.h"
#include "editing.h"
#include "vimode.h"
#include "keyevent.h"
#include "keymap.h"
#include "config.h"
#include "app_ctx.h"
#include "actions.h"
#include "appname.h"
#include "recovery.h"
#include "autosave.h"
#include "settings.h"
#include "cisummary.h"
#include "imgcache.h"
#include "pageview.h"
#include "drawpaint.h"
#include "drawing.h"
#include "paraborder.h"
#include "rulerbar.h"
#include "selspan.h"
#include "screenline.h"
#include "selunit.h"
#include "tools.h"
#include "menucheck.h"
#include "metrics_amiga_internal.h"
#include "offload.h"
#include "grammar.h"
#include "endian.h"
#include "help_doc.h"
#include "help_view.h"
#include "statusline.h"
#include "help_retrowp.h"

/* M9 T9.1a: non-UI platform.h seams only (memory/file/clipboard/timer) --
   no Intuition/MUI here yet. Grows into the real MUI Application/Window
   shell in T9.1b, the same way platform/atari/app_shell.c grew from a
   bare AES bring-up into the full menu/dialog/help shell across M4-M8.5. */

wp_bool wp_amiga_file_clipboard_selfcheck(void)
{
    static const char fixture[] = "amiga file+clipboard round-trip fixture";
    static const char scratch_path[] = "SYS:WPTEST.TXT";
    u32 fixture_len = (u32)strlen(fixture);
    u8 readback[128];
    u32 readback_len;
    plat_file *f;
    wp_bool ok = WP_TRUE;

    if (plat_file_open(scratch_path, PLAT_FILE_WRITE, &f) != WP_OK) return WP_FALSE;
    if (plat_file_write(f, (const u8 *)fixture, fixture_len) != WP_OK) ok = WP_FALSE;
    plat_file_close(f);
    if (!ok) return WP_FALSE;

    if (plat_file_open(scratch_path, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    if (plat_file_read(f, readback, (u32)sizeof(readback), &readback_len) != WP_OK) ok = WP_FALSE;
    plat_file_close(f);
    plat_file_delete(scratch_path);

    if (!ok || readback_len != fixture_len) return WP_FALSE;
    if (memcmp(readback, fixture, fixture_len) != 0) return WP_FALSE;

    if (plat_clipboard_set_text((const u8 *)fixture, fixture_len) != WP_OK) return WP_FALSE;
    if (plat_clipboard_get_text(readback, (u32)sizeof(readback), &readback_len) != WP_OK) return WP_FALSE;
    if (readback_len != fixture_len) return WP_FALSE;
    if (memcmp(readback, fixture, fixture_len) != 0) return WP_FALSE;
    if (!plat_clipboard_has_text()) return WP_FALSE;

    return WP_TRUE;
}


/* ===================================================================
 * M9 T9.1b: the real MUI shell -- Application/Window/Menustrip, a
 * custom Area subclass for the document body (IDCMP_RAWKEY -> vi-mode),
 * File Open/Save via asl.library, Cut/Copy/Paste, clean quit.
 * =================================================================== */

/* IPTR isn't provided by this NDK's headers directly (it's an SDI_
   compiler.h-ism this project doesn't vendor) -- ULONG is exactly what
   it expands to on a 32-bit target, used the same way the verified real
   Class1.c example passes plain tag values. */
#define IPTR ULONG

#ifndef MAKE_ID
#define MAKE_ID(a,b,c,d) ((ULONG)(a)<<24 | (ULONG)(b)<<16 | (ULONG)(c)<<8 | (ULONG)(d))
#endif

/* Library bases: unlike dos.library/exec.library (pre-opened by Kickstart
   for every process, confirmed by the Phase 0 muitest probe needing no
   explicit OpenLibrary), muimaster.library/intuition.library/graphics.
   library/utility.library/asl.library/keymap.library all need an
   explicit OpenLibrary before any of their pragma/inline stubs can be
   called -- verified against the real MUI SDK example sources on this
   machine (~/src/amiga-gcc/build/mui/SDK/MUI/C/Examples/demo.h's own
   init()/fail() functions do exactly this), not assumed. Each library's
   own proto/*.h header already `extern`-declares its base global (e.g.
   proto/intuition.h declares `struct IntuitionBase *IntuitionBase`) --
   this file only assigns them, never redeclares. */

/* T164: DEFINING AslBase here is load-bearing, not tidiness.
   libstubs.a(asl.o) defines _AslBase and carries an auto-open
   descriptor that libnix's __initlibraries walks BEFORE main() runs; if
   that open fails it prints "asl.library failed to load" and exits. So
   on a Kickstart where asl.library will not open, this app died before
   a single line of its own code ran -- no window, no crash, nothing to
   see (which is exactly how it presented under Kickstart 2.04/2.05: a
   booted Workbench with no RetroWP window and no fault at all).
   Defining the symbol ourselves means the linker satisfies it from this
   object and never pulls asl.o in, so no auto-open entry exists and
   startup is ours to control. The ASL call stubs themselves come from
   proto/asl.h inlines and do not need that object. */
struct Library *AslBase = NULL;

static wp_bool open_libraries(void)
{
    /* MUIMASTER_VMIN (mui.h's own suggested minimum, 20) is newer than
       the actually-installed MUI 3.8's library version (19, per the
       aminet mui38usr.lha Install-MUI script's own "current_libver 19")
       -- OpenLibrary with that minimum fails on this real fixture.
       Version 0 (accept whatever is installed) is what the Phase 0
       muitest probe already proved works. */
    MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, 0);
    if (MUIMasterBase == NULL) return WP_FALSE;
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 37);
    GfxBase       = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 37);
    UtilityBase   = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    AslBase       = OpenLibrary((CONST_STRPTR)"asl.library", 37);
    KeymapBase    = OpenLibrary((CONST_STRPTR)"keymap.library", 37);
    /* AslBase is deliberately NOT in this list. asl.library provides the
       file requester -- one feature -- and requiring it to start made a
       whole editor unusable on any system that lacks it, which is the
       opposite of this project's own degrade-or-tier rule (CLAUDE.md
       rule 5). It is opened above on a best-effort basis; when it is
       NULL, Open/Save say so and everything else works. */
    return (IntuitionBase && GfxBase && UtilityBase && KeymapBase)
           ? WP_TRUE : WP_FALSE;
}

static void close_libraries(void)
{
    if (KeymapBase)    CloseLibrary(KeymapBase);
    if (AslBase)       CloseLibrary(AslBase);
    if (UtilityBase)   CloseLibrary(UtilityBase);
    if (GfxBase)        CloseLibrary(GfxBase);
    if (IntuitionBase) CloseLibrary(IntuitionBase);
    if (MUIMasterBase) CloseLibrary(MUIMasterBase);
}

/* Dispatcher calling convention for a custom BOOPSI class under plain
   GCC/m68k (not MorphOS/AROS, which need a trampoline): verified against
   the real, compilable MUI SDK example sources on this machine
   (Examples/Class1.c + Examples/SDI_hook.h's non-MorphOS/non-AROS
   branch), not assembled from memory -- struct IClass, Object and Msg
   are passed in registers a0, a2 and a1 respectively; __saveds preserves
   the caller's A4 (data segment register). */
#define WP_DISPATCHER(name) \
    __saveds ULONG name(struct IClass *cl __asm("a0"), \
                         Object *obj __asm("a2"), Msg msg __asm("a1"))

/* -- Application state (mirrors platform/atari/app_shell.c's g_doc/g_ctx) */

static wp_document      g_amiga_doc;
static wp_undo_journal  g_amiga_journal;
static wp_app_ctx        g_ctx;
static Object           *g_app;
static Object           *g_win;
static Object           *g_editor;

/* Raw ASCII byte for the current keystroke, in the SAME byte space
   actions.h's shortcut_ascii documents (printable ASCII, or a Ctrl-
   letter control code 0x01-0x1A) -- set by translate_rawkey, consulted
   by amiga_dispatch_key via wp_action_find_by_shortcut, exactly
   mirroring how platform/atari/app_shell.c's wp_dispatch_key looks up
   shortcuts from the ORIGINAL raw key value rather than the decoded
   wp_key_event (see that function's own comment). */
static u8 g_last_raw_ascii = 0;

/* M9 Phase 6: the help system, reusing platform/common/help_doc.h/
   help_view.h unchanged -- mirrors platform/atari/app_shell.c's own
   g_help_doc/g_help_doc_loaded/g_help_view/g_help_active exactly.
   g_help_active is a whole separate UI mode: while set,
   amiga_dispatch_key routes every key to wp_help_view_feed_key instead
   of vi-mode, and editor_draw paints the pager instead of the document
   -- see paint_help_amiga() and the g_help_active checks in both.
   Reachable via F1 (amiga_dispatch_key) or the real Help menu action
   (do_help_contents, below) -- unlike Atari, which only ever wired F1
   (no menu path existed for it at the time), Amiga gets both from the
   start since the Help menu was already real since Phase 2. */
static wp_help_doc       g_help_doc;
static wp_bool           g_help_doc_loaded = WP_FALSE;
static wp_help_view_state g_help_view;
static wp_bool           g_help_active = WP_FALSE;

/* T9.2: the width (in twips) every paragraph's real wp_paragraph_layout
   was last built against -- lets relayout_document tell a real resize
   (every line must re-break) apart from an ordinary redraw. Unlike
   platform/atari/app_shell.c, which knows its window's real pixel
   geometry the moment wind_open_grect returns, a MUI Area subclass has
   no real size until MUI's own layout pass has run (which happens only
   once the Application/Window is actually opened) -- so relaying out
   eagerly right after loading a document, the way Atari's
   replace_document does, isn't possible here. The first relayout
   happens lazily, on the first editor_draw that sees a real width.

   There used to be a companion g_needs_relayout flag meaning "the
   document itself is new". It was removed with the stale-layout fix in
   editor_draw: it only ever tracked whole-document REPLACEMENT, so it
   was blind to keystroke edits -- which is precisely how that bug got
   in. para->layout_dirty, which the engine already maintains per
   paragraph, subsumes it and covers edits too (a freshly imported
   document's paragraphs all start with layout == NULL, so the "new
   document" case still forces a rebuild without a separate flag). */
static i32 g_content_width_twips = 0;

static const char g_sample_text[] =
    WP_APP_NAME " on Amiga (M9 T9.1b)\n"
    "\n"
    "This is a real MUI Application/Window with a working menu,\n"
    "built by folding platform/common/actions.c's g_wp_actions[]\n"
    "table over a Menustrip/Menu/Menuitem hierarchy.\n"
    "\n"
    "Press j/k to move the cursor down/up, i to enter Insert mode,\n"
    "Esc to return to Normal mode, :q Enter to quit.\n"
    "\n"
    "Press F1 at any time for the built-in manual -- it covers the\n"
    "editing keys, formatting, and everything else. The Help menu\n"
    "opens the same manual at Editing Keys or Format Keys directly.\n"
    "File > New (Ctrl+N) starts a fresh, empty document.\n";

/* Relayouts every paragraph at content_width_twips, mirroring platform/
   atari/app_shell.c's relayout_document exactly -- see docs/layout.md.
   Records the width used so editor_draw can tell a real resize (width
   changed) apart from "nothing to do" without re-relayouting every
   single redraw. */
static void relayout_document(i32 content_width_twips)
{
    /* The page's text column, or the window when that is narrower
       (pageview.h), relaid only where something changed; then the page
       breaks are marked. */
    g_content_width_twips = content_width_twips;
    /* Page view lays out at the page's column whatever the window; the
       window's is still kept, since 0 means "no width known yet" here. */
    (void)wp_pageview_relayout(&g_amiga_doc, g_ctx.page_view ? 0 : content_width_twips);
}

/* Rebuilds the layout of whatever the engine just marked dirty, to be
   called after ANY edit and before the repaint that follows it.

   This is deliberately NOT done inside editor_draw. Doing it there is
   what platform/dos/app_shell.c does (its paint is a plain text-cell
   write with no toolkit underneath), but on Amiga it crashed the app
   outright: RETROWP died with "Program failed (error #80000004)" --
   an illegal-instruction trap -- on the first keystroke, reproducibly.
   wp_paragraph_relayout allocates and opens/measures/closes fonts
   through the metrics seam, and running all of that from inside a MUI
   Area subclass's own MUIM_Draw is not safe. Relayouting here instead
   -- in the event handler, before MUI_Redraw -- keeps Draw a pure
   painter, which is what MUI expects of it.

   Safe to call before the first real draw: g_content_width_twips is 0
   until editor_draw has seen a real object width, and this no-ops in
   that case (editor_draw does that first layout itself). */
static void amiga_relayout_after_edit(void)
{
    if (!g_ctx.doc_loaded) return;
    if (g_content_width_twips <= 0) return; /* no real width known yet */
    relayout_document(g_content_width_twips);
}

static wp_bool set_document_from_text(const u8 *utf8, u32 len)
{
    wp_document new_doc;

    if (format_txt_import(utf8, len, &new_doc) != WP_OK) return WP_FALSE;
    /* The portable swap: frees the old document AND its undo journal and
       resets the scheme. This shell used to do the swap by hand and
       skipped the journal, so an Undo after Open replayed the previous
       document's edits against freed memory. The new document's
       paragraphs have layout == NULL, which relayout_document already
       treats as needing a rebuild. */
    wp_action_replace_document(&g_ctx, &new_doc);
    return WP_TRUE;
}

static const char *g_start_file = NULL;

void app_shell_set_start_file(const char *path)
{
    g_start_file = path;
}

static void load_sample_document(void)
{
    set_document_from_text((const u8 *)g_sample_text, (u32)strlen(g_sample_text));
}

/* -- File Open/Save via asl.library (the real native picker, mirroring
   platform/atari/app_shell.c's run_file_selector/fsel_input role) ---- */

static wp_bool run_asl_file_requester(wp_bool save_mode, char *out_path, u32 out_cap)
{
    struct FileRequester *fr;
    wp_bool ok = WP_FALSE;

    /* asl.library is optional (see open_libraries). Every ASL entry
       point below is an inline that jumps through AslBase, so calling
       one with a NULL base is a wild jump, not a failed call -- this
       guard is the whole reason the library can safely be optional. */
    if (AslBase == NULL) {
        MUI_Request(g_app, g_win, 0, (CONST_STRPTR)WP_APP_NAME,
                     (CONST_STRPTR)"OK",
                     (CONST_STRPTR)"asl.library is not available on this system,\n"
                                    "so the file requester cannot be opened.\n"
                                    "Everything else still works.");
        return WP_FALSE;
    }

    fr = (struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        /* Settings' documents folder, when one is set. */
        ASLFR_InitialDrawer, (IPTR)(g_ctx.settings.docdir[0] != '\0' ? g_ctx.settings.docdir : "SYS:"),
        ASLFR_DoSaveMode, (IPTR)(save_mode ? (LONG)1 : (LONG)0),
        ASLFR_TitleText, save_mode ? (IPTR)"Save Document" : (IPTR)"Open Document",
        TAG_DONE);
    if (fr == NULL) return WP_FALSE;

    if (AslRequest(fr, NULL)) {
        if (fr->rf_File[0] != '\0') {
            char full[256];

            strcpy(full, (char *)fr->rf_Dir);
            AddPart((STRPTR)full, fr->rf_File, (ULONG)sizeof(full));
            if (strlen(full) < out_cap) {
                strcpy(out_path, full);
                ok = WP_TRUE;
            }
        }
    }
    FreeAslRequest(fr);
    return ok;
}

/* The ASL requester, in the shape the shared file flow wants. */
static wp_bool amiga_pick_path(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    WP_UNUSED(ctx);
    return run_asl_file_requester(save, out, cap);
}

/* The window title carries the document's name, so the writer knows
   where Save will go, and a '*' while there are unsaved changes (T21.1).
   MUI keeps the pointer, not a copy, so the shown buffer is static and
   only rewritten when the title changes, which also spares a redraw.
   Two static buffers rather than stack ones: a RUN-launched program has
   a 4 KB stack. */
static void amiga_show_document_name(void)
{
    static char title[16 + WP_APP_PATH_MAX];
    static char want[16 + WP_APP_PATH_MAX];
    static char name[WP_APP_PATH_MAX];

    wp_action_title_name(&g_ctx, name, sizeof(name));
    strcpy(want, WP_APP_NAME);
    if (name[0] != '\0') {
        strcat(want, " - ");
        strcat(want, name);
    }
    if (strcmp(title, want) == 0) return;
    strcpy(title, want);
    if (g_win != NULL) set(g_win, MUIA_Window_Title, (IPTR)title);
}

/* The picture cache's naming and counter, defined with Insert Image
   below; open and save use them through imgcache.h. */
static void amiga_format_image_cache_path(char *out, u32 counter);
static u32 g_amiga_image_cache_counter;

static void do_file_open(void)
{
    /* The whole flow -- the unsaved-changes question, a name from an ex
       command or the requester, the format by content and name
       (WordStar, RTF, Markdown, plain text; ODT and PDF through the gateway), the swap, the remembered name -- is
       shared (actions.c). No image sink here yet: RTF pictures are
       dropped on this backend. */
    {   /* pictures in the file go to the picture cache (imgcache.h) */
        wp_image_sink sink;
        wp_image_cache_sink(&sink, amiga_format_image_cache_path, &g_amiga_image_cache_counter);
        (void)wp_action_file_open(&g_ctx, amiga_pick_path, &sink);
    }
}

static void do_file_save(wp_bool save_as)
{
    {   /* pictures read back from the cache, so the file keeps them */
        wp_image_source src;
        wp_image_cache_source(&src, &g_amiga_doc);
        (void)wp_action_file_save(&g_ctx, save_as, amiga_pick_path, &src);
    }
}

/* M9 Phase 6: opens the real help pager at the named node (falling back
   to node 0 if the name doesn't resolve), mirroring platform/atari/
   app_shell.c's own open_help_node exactly. Replaces the earlier
   static-MUI_Request placeholder (Phase 2/4) now that the real pager's
   platform.h dependencies (plat_draw_text/plat_fill_rect/plat_gc_flush)
   exist (Phase 3). The caller (invoke_backend_action's menu dispatch,
   or amiga_dispatch_key's F1 handling) already triggers a MUI_Redraw
   afterward -- see both call sites -- so this doesn't force one itself. */
/* The manual is parsed when Help opens and freed when it closes: held
   for the whole run it was ~40 KB of heap, the margin a small Amiga with
   a document open does not have (DOS was found drawing a blank page for
   the same reason, T20.9). */
static wp_bool help_doc_ensure(void)
{
    if (g_help_doc_loaded) return WP_TRUE;
    g_help_doc_loaded = (wp_bool)(wp_help_doc_parse(g_help_source_retrowp,
                                                     (u32)g_help_source_retrowp_len,
                                                     &g_help_doc) == WP_OK);
    if (!g_help_doc_loaded) wp_action_tell(&g_ctx, "Not enough memory to open Help.");
    return g_help_doc_loaded;
}

static void help_doc_release(void)
{
    if (!g_help_doc_loaded) return;
    wp_help_doc_free(&g_help_doc);
    g_help_doc_loaded = WP_FALSE;
}

static void open_help_node(const char *node_name, u32 node_name_len)
{
    if (!help_doc_ensure()) return;
    {
        u32 node = wp_help_doc_find_node(&g_help_doc, (const u8 *)node_name, node_name_len);
        wp_help_view_init(&g_help_view, &g_help_doc, (node != WP_HELP_NODE_NONE) ? node : 0);
    }
    g_help_active = WP_TRUE;
}

static void do_help_contents(void)
{
    open_help_node("Main", 4);
}

/* -- Tools: Thesaurus/Chat/Grammar Check via the offload link (T9.3) --
   Mirrors platform/atari/app_shell.c's own do_thesaurus/do_chat/
   do_grammar_check in spirit: same offload_client.c API, same lazy-once
   ensure_offload() pattern, same plain-text extraction helpers -- only
   the display mechanism differs (MUI_Request here, GEM's form_alert()
   there). Grammar Check is intentionally NOT a full port: Atari's
   version is an interactive per-issue Accept/Skip/Cancel loop with
   byte-offset-shifting bookkeeping across edits (~200 lines) -- this
   backend reports what was found (a count plus the first issue's
   message/suggestion) via one MUI_Request instead of ever applying
   anything automatically. A real, honestly-scoped-down gap versus
   Atari's feature, not a silent one -- see docs/amiga-platform.md.

   MUI_Request's `format` parameter is NOT a plain display string -- it
   is a real printf-style format that MUI itself expands (`%s`/`%d`
   substitutions against the varargs that follow). Every message below
   that contains real document/gateway text (never fully caller-
   controlled, unlike do_help_contents' fixed literal above) is passed
   through a literal "%s" format with the actual text as the vararg,
   never interpolated into the format string directly -- otherwise a
   stray '%' in a word, a gateway's reply, or a grammar message would be
   misinterpreted as a format specifier by MUI_Request itself. */
static void show_message(const char *title, const char *msg)
{
    MUI_Request(g_app, g_win, 0, (CONST_STRPTR)title, (CONST_STRPTR)"Ok",
                (CONST_STRPTR)"%s", (CONST_STRPTR)msg);
}





#define WP_AMIGA_OFFLOAD_ENDPOINT       "serial:aux:9600"
#define WP_AMIGA_SPELL_DICT_PATH        "PROGDIR:WPSPELL.DIC"

static wp_bool g_offload_init_attempted = WP_FALSE;

/* printer.device's own status (PRD_QUERY): a parallel printer is ready
   when it is not busy and has paper. With nothing on the port the lines
   float to busy and paper-out, and printing to PRT: there brings up the
   system's "Printer Trouble" requester over the program -- seen on a
   MiSTer Minimig. A serial printer (io_Actual 2) is not asked, and a
   printer.device that will not open leaves the decision to PRT:. */
static wp_bool amiga_printer_ready(void)
{
    struct MsgPort *port;
    struct IOStdReq *io;
    UBYTE status[2];
    wp_bool ready = WP_TRUE;

    port = CreateMsgPort();
    if (port == NULL) return WP_TRUE;
    io = (struct IOStdReq *)CreateIORequest(port, (ULONG)sizeof(struct IOStdReq));
    if (io != NULL) {
        if (OpenDevice((CONST_STRPTR)"printer.device", 0, (struct IORequest *)io, 0) == 0) {
            status[0] = status[1] = 0;
            io->io_Command = PRD_QUERY;
            io->io_Data = (APTR)status;
            if (DoIO((struct IORequest *)io) == 0 && io->io_Actual == 1 &&
                (status[0] & (IOPTF_PARBUSY | IOPTF_PAPEROUT)) != 0) {
                ready = WP_FALSE;
            }
            CloseDevice((struct IORequest *)io);
        }
        DeleteIORequest((struct IORequest *)io);
    }
    DeleteMsgPort(port);
    return ready;
}

static wp_bool ensure_offload(void)
{
    /* offload_retry: Settings changed the link, so connect again. */
    if (!g_offload_init_attempted || g_ctx.offload_retry) {
        g_offload_init_attempted = WP_TRUE;
        g_ctx.offload_retry = WP_FALSE;
        offload_init(wp_settings_offload(&g_ctx)); /* result read back via offload_available() */
    }
    return offload_available();
}

static wp_bool offload_caps_supports(const offload_capabilities *caps, offload_op op)
{
    return (wp_bool)((caps->ops_supported & (1uL << (u32)op)) != 0);
}



/* The presenter for tools.h: this shell's own requester. */
static void amiga_tools_show(wp_app_ctx *ctx, const char *title, const char *msg)
{
    WP_UNUSED(ctx);
    show_message(title, msg);
}

/* Thesaurus, Chat and Grammar Check are the portable ones now (tools.h,
   the same report-only Grammar Check this shell had); the link is
   brought up here, since the endpoint is this backend's own. */
static void do_thesaurus(void)
{
    (void)ensure_offload();
    (void)wp_tools_thesaurus(&g_ctx, amiga_tools_show);
}

static void do_chat(void)
{
    (void)ensure_offload();
    (void)wp_tools_chat(&g_ctx, amiga_tools_show);
}

/* Insert Image (M15 T15.4): pick a source file via the same ASL
   requester do_file_open reuses, downconvert it through the real
   OFFLOAD_IMAGE op (do_chat's own CAPS-pre-check pattern -- offload_
   query() + offload_caps_supports() BEFORE building a request), cache
   the returned packed pixel bytes to disk, and insert a WP_PARA_IMAGE
   paragraph at the cursor. Real pixel rendering (reading blob_path
   back and blitting it) is a later phase (T15.6) -- this phase only
   needs the paragraph to exist at the right size. */
#define WP_AMIGA_IMAGE_MAX_FILE_SIZE 65000uL /* wire frame's own WIRE_MAX_PAYLOAD (64K) minus the 6-byte request header */
#define WP_AMIGA_IMAGE_TIMEOUT_MS    90000uL /* matches this backend's other offload budgets */
#define WP_AMIGA_IMAGE_TARGET_MAX_W  320u    /* WP_IMAGE_MAX_WIDTH_PX -- the ST low-res ceiling every target clamps against */
#define WP_AMIGA_IMAGE_TARGET_MAX_H  200u

static u32 g_amiga_image_cache_counter = 0;

/* "PROGDIR:WPIMG###.TMP" -- counter-suffixed so a second Insert Image
   in one session can't silently overwrite the first image's still-
   referenced pixel cache file underneath it (a single fixed name
   would). Mirrors wp_amiga_config_selfcheck's own PROGDIR: scratch-
   file convention. out must be >= 24 bytes. Wraps at 1000, a real,
   accepted session-scope limit. */
static void amiga_format_image_cache_path(char *out, u32 counter)
{
    u32 c = counter % 1000u;
    strcpy(out, "PROGDIR:WPIMG");
    out[13] = (char)('0' + (c / 100u) % 10u);
    out[14] = (char)('0' + (c / 10u) % 10u);
    out[15] = (char)('0' + c % 10u);
    strcpy(out + 16, ".TMP");
}

/* Real, runtime-queried screen depth this app's MUI window actually
   opened on (M9's own finding: MUI opens on whatever the user's real
   Workbench screen depth is, never fixed at compile time) -- clamped
   to 16, the most colors any packed-4-bit response can ever carry
   regardless of what a deeper screen could otherwise show. Falls back
   to a conservative 4 if the screen/bitmap isn't queryable for any
   reason, rather than failing the request outright.

   Queries via GetAttr(MUIA_Window_Screen, ...), NOT the _screen(obj)
   convenience macro -- that macro reads muiRenderInfo(obj)->mri_Screen,
   valid only "between MUIM_Setup/Cleanup" for the SPECIFIC object whose
   own Setup populated it (confirmed via libraries/mui.h's own comment);
   g_win itself never reliably has that render info populated, a real
   bug found here via a live diagnostic (an on-target dump showed depth
   0, i.e. a silently NULL screen pointer) after _screen(g_win) compiled
   clean but returned NULL at runtime. GetAttr is a real MUI Window
   attribute query that works on the window object directly, regardless
   of custom-class Setup/Cleanup state. */
static u32 amiga_screen_color_count(void)
{
    struct Screen *scr = NULL;
    GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&scr);
    if (scr == NULL || scr->BitMap.Depth < 1) return 4u;
    if (scr->BitMap.Depth >= 4) return 16u;
    return (u32)(1uL << (u32)scr->BitMap.Depth);
}

/* The UI scale (rulerbar.h): from config's uiscale, or the window's
   screen's width -- worked out once the window is open (until then 1). */
static u8  g_ui_scale_setting = 0;
static i32 g_ui_scale = 0;

static i32 amiga_ui_scale(void)
{
    struct Screen *scr = NULL;
    if (g_ui_scale > 0) return g_ui_scale;
    if (g_win != NULL) GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&scr);
    if (scr == NULL) return 1;
    g_ui_scale = wp_rulerbar_ui_scale((i32)scr->Width, g_ui_scale_setting);
    return g_ui_scale;
}

static void do_insert_image(void)
{
    char fullpath[256];
    plat_file *f;
    u32 size, read_len;
    u8 *req_buf;
    offload_capabilities caps;
    offload_request req;
    offload_response resp;

    if (!g_ctx.doc_loaded) return;
    if (!run_asl_file_requester(WP_FALSE, fullpath, (u32)sizeof(fullpath))) return;

    {   /* A drawing (GEM or Windows metafile), an SVG, or a bitmap this
           machine reads itself (actions.h) needs no picture gateway. */
        wp_image_sink psink;
        wp_picture_target pt;
        wp_image_cache_sink(&psink, amiga_format_image_cache_path, &g_amiga_image_cache_counter);
        pt.sink = &psink;
        pt.colors = (u32)(amiga_screen_color_count());
        pt.max_w = (i32)WP_AMIGA_IMAGE_TARGET_MAX_W;
        pt.max_h = (i32)WP_AMIGA_IMAGE_TARGET_MAX_H;
        pt.px_to_twips_x = amiga_px_to_twips_x;
        pt.px_to_twips_y = amiga_px_to_twips_y;
        if (wp_action_insert_picture_file(&g_ctx, fullpath, &pt)) {
            relayout_document(g_content_width_twips);
            return;
        }
    }
    if (!ensure_offload()) {
        show_message("Insert Image", "No offload device available. Check the offload link in Settings.");
        return;
    }
    if (offload_query(&caps) != WP_OK || !offload_caps_supports(&caps, OFFLOAD_IMAGE)) {
        show_message("Insert Image", "This gateway doesn't offer Insert Image.");
        return;
    }

    if (plat_file_open(fullpath, PLAT_FILE_READ, &f) != WP_OK) {
        show_message("Insert Image", "Couldn't open that file.");
        return;
    }
    if (plat_file_size(f, &size) != WP_OK || size == 0 || size > WP_AMIGA_IMAGE_MAX_FILE_SIZE) {
        plat_file_close(f);
        show_message("Insert Image", "That image file is too large for this app to send.");
        return;
    }

    req_buf = (u8 *)mem_alloc(size + 6);
    if (req_buf == NULL) { plat_file_close(f); return; }

    req_buf[0] = (u8)amiga_screen_color_count();
    req_buf[1] = 0; /* target_flags: color, not grayscale -- Amiga's real screen depth already gives a real palette */
    be_write16(req_buf + 2, (u16)WP_AMIGA_IMAGE_TARGET_MAX_W);
    be_write16(req_buf + 4, (u16)WP_AMIGA_IMAGE_TARGET_MAX_H);

    if (plat_file_read(f, req_buf + 6, size, &read_len) != WP_OK) {
        mem_free(req_buf);
        plat_file_close(f);
        return;
    }
    plat_file_close(f);

    req.op = OFFLOAD_IMAGE;
    req.payload = req_buf;
    req.payload_len = read_len + 6;
    req.timeout_ms = (u32)WP_AMIGA_IMAGE_TIMEOUT_MS;

    if (offload_submit(&req, &resp) != WP_OK) {
        mem_free(req_buf);
        show_message("Insert Image", "Insert Image failed or timed out.");
        return;
    }
    mem_free(req_buf);

    if (resp.status != OFFLOAD_OK || resp.result_len < 5) {
        offload_response_free(&resp);
        show_message("Insert Image", "The connected gateway couldn't convert that image.");
        return;
    }

    {
        u16 width_px = be_read16(resp.result);
        u16 height_px = be_read16(resp.result + 2);
        u8 palette_count = resp.result[4];
        const u8 *palette = resp.result + 5;
        const u8 *packed_pixels = palette + (u32)palette_count * 3u;
        u32 row_bytes = ((u32)width_px + 1u) / 2u;
        u32 packed_len = row_bytes * (u32)height_px;
        char cache_path[24];
        wp_image_desc desc;
        wp_status st;
        u32 fname_start, k;

        if (palette_count < 1 || palette_count > 16 ||
            resp.result_len != 5u + (u32)palette_count * 3u + packed_len) {
            offload_response_free(&resp);
            show_message("Insert Image", "The gateway's reply was malformed.");
            return;
        }

        amiga_format_image_cache_path(cache_path, g_amiga_image_cache_counter);

        if (plat_file_open(cache_path, PLAT_FILE_WRITE, &f) != WP_OK) {
            offload_response_free(&resp);
            show_message("Insert Image", "Couldn't write the image cache file to disk.");
            return;
        }
        st = plat_file_write(f, packed_pixels, packed_len);
        plat_file_close(f);
        if (st != WP_OK) {
            offload_response_free(&resp);
            show_message("Insert Image", "Couldn't write the image cache file to disk.");
            return;
        }
        g_amiga_image_cache_counter++;

        memset(&desc, 0, sizeof(desc));
        memset(&desc, 0, sizeof(desc));   /* no field left unset, now or later */
        desc.width_px = (i32)width_px;
        desc.height_px = (i32)height_px;
        desc.display_width_twips = amiga_px_to_twips_x((i32)width_px);
        desc.display_height_twips = amiga_px_to_twips_y((i32)height_px);
        desc.palette_count = palette_count;
        memcpy(desc.palette, palette, (u32)palette_count * 3u);
        if (wp_strpool_append(&g_amiga_doc.strings, (const u8 *)cache_path,
                               (u32)strlen(cache_path), &desc.blob_path) != WP_OK) {
            offload_response_free(&resp);
            return;
        }

        /* fullpath's own final path separator (':' or '/') marks where
           the bare filename starts -- AddPart's own convention, same
           directory-vs-file split run_asl_file_requester's own callers
           never needed until now. */
        fname_start = 0;
        for (k = 0; fullpath[k] != '\0'; k++) {
            if (fullpath[k] == ':' || fullpath[k] == '/') fname_start = k + 1;
        }
        if (fullpath[fname_start] != '\0') {
            wp_strpool_append(&g_amiga_doc.strings, (const u8 *)(fullpath + fname_start),
                               (u32)strlen(fullpath + fname_start), &desc.source_name);
        }
        offload_response_free(&resp);

        if (wp_edit_insert_image(&g_amiga_doc, &g_amiga_journal, (*wp_keymap_cursor(&g_ctx)), &desc) != WP_OK) {
            show_message("Insert Image", "Couldn't insert that image into the document.");
            return;
        }
        relayout_document(g_content_width_twips);
    }
}




/* Reduced-scope Grammar Check (see this section's own top comment):
   runs the real offload check (or, per CLAUDE.md's Offload Rules, the
   local grammar_lite_check() fallback when no device is attached) and
   reports a count plus the first issue's message/suggestion via one
   MUI_Request -- never applies anything to the document automatically,
   unlike Atari's full interactive Accept/Skip/Cancel loop. */
static void do_grammar_check(void)
{
    (void)ensure_offload();
    (void)wp_tools_grammar_check(&g_ctx, amiga_tools_show);
}

static void invoke_backend_action(wp_action_id id)
{
    /* Every Help entry opens the same document at a different node, so
       they share one arm keyed off the shared registry's own mapping
       rather than growing a case per node -- see actions.h for why that
       mapping lives in platform/common rather than being repeated here,
       on Mac, on DOS and on Atari. */
    {
        u32 node_len = 0;
        const char *node = wp_action_help_node(id, &node_len);

        if (node != NULL) {
            open_help_node(node, node_len);
            return;
        }
    }

    switch (id) {
    case WP_ACT_FILE_OPEN:      do_file_open(); break;
    case WP_ACT_FILE_SAVE:      do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_SAVE_AS:   do_file_save(WP_TRUE); break;
    case WP_ACT_FILE_SAVE_TO_PI:   g_ctx.to_pi = WP_TRUE; do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_OPEN_FROM_PI: g_ctx.from_pi = WP_TRUE; do_file_open(); break;
    case WP_ACT_TOOLS_SPELLCHECK: {
        char dict[WP_APP_PATH_MAX];   /* Settings' dictionary folder, or beside the program */
        if (!wp_settings_data_file(&g_ctx, "WPSPELL.DIC", dict, (u32)sizeof(dict))) strcpy(dict, WP_AMIGA_SPELL_DICT_PATH);
        (void)wp_tools_spell_check(&g_ctx, dict, amiga_tools_show);
        break;
    }
    case WP_ACT_TOOLS_THESAURUS:    do_thesaurus(); break;
    case WP_ACT_TOOLS_GRAMMARCHECK: do_grammar_check(); break;
    case WP_ACT_TOOLS_CHAT:         do_chat(); break;
    case WP_ACT_TOOLS_INSERTIMAGE:  do_insert_image(); break;
    case WP_ACT_TOOLS_DICTATE:
        if (!ensure_offload()) {
            show_message("Dictate", "No offload device available. Check the offload link in Settings.");
        } else {
            (void)wp_action_dictate(&g_ctx);
        }
        break;
    default:
        /* Spellcheck is still not implemented here: it's a LOCAL,
           file-based dictionary feature (services/spell -- no offload
           dependency at all, per the M9 plan's own Phase 4 intro), not
           part of T9.3's offload scope, and this app has no dictionary
           file on its fixture yet. That remains an honest gap -- but it
           used to be a SILENT one: the menu item was live, and picking
           it did nothing at all, with no message and no beep, which is
           indistinguishable to a user from the menu being broken. Say
           so instead. */
        show_message("Not available",
                     "Spell Check needs a local dictionary file,\n"
                     "which this build does not ship yet.");
        break;
    }
}

/* Dispatches a wp_action_id exactly the way the pre-M10 vi-mode
   shortcut-fallback path always has (handler-or-backend, no menu-
   checkmark sync here -- this backend never had one, unlike Atari's own
   sync_format_check) -- now the one place that logic lives, shared
   between that fallback (inside wp_keymap_feed_key's own VI arm) and
   any other scheme's WP_KEYMAP_RESULT_ACTION outcome. */
static void invoke_action(wp_action_id id)
{
    const wp_action *act = wp_action_find(id);

    /* wp_action_find returns NULL for an out-of-range id, and the id
       arrives here as a u8 out of wp_keymap_feed_key's outcome struct --
       so a stale or garbage id from a future keymap scheme would crash
       here rather than no-op. Cheap to rule out. */
    if (act == NULL) return;

    /* A menu pick acts at the caret, so the view goes back to it. */
    g_ctx.view.manual = WP_FALSE;

    if (act->handler != NULL) {
        act->handler(&g_ctx);
    } else {
        invoke_backend_action(id);
    }
    amiga_show_document_name(); /* New, Open, Save and Save As all change it */
}

/* -- IDCMP_RAWKEY -> wp_key_event, mirroring platform/atari/app_shell.c's
   atari_translate_key exactly in spirit: scan/raw code is consulted
   FIRST for keys needing a dedicated wp_special_key (early return),
   everything else falls through to MapRawKey()'s ASCII/Latin-1 result.
   Raw key codes below (Backspace 0x41, Tab 0x42, Enter 0x44, Esc 0x45,
   Del 0x46, arrows 0x4C-0x4F, F1-F10 0x50-0x59) are the standard, stable
   Amiga hardware scan codes unchanged since the A1000 -- no offline RKM
   was available on this machine to cross-check against (see docs/
   amiga-platform.md's own honest note in the M9 plan), so these are
   verified empirically under amiberry, not just recalled.

   M10 Phase 2: imsg->Qualifier (real INTUI IEQUALIFIER bits, verified
   against the real NDK header ~/opt/amiga/m68k-amigaos/ndk-include/
   devices/inputevent.h -- IEQUALIFIER_CONTROL=0x0008, LALT=0x0010,
   RALT=0x0020 -- NOT the 0x0200/0x0400 pair some online references
   cite) was previously captured only to feed MapRawKey()'s own ASCII
   translation. Alt is now also read directly from it and ORed into
   out->mods at the single exit point below -- MapRawKey folds Ctrl
   into a C0 control code (the existing buf[0]<0x20 check), but does
   NOT fold Alt into the ASCII result the same way, so Alt needs this
   separate, explicit read. Applied uniformly regardless of which
   branch produced *out (a special key, a Ctrl-chord, or a plain
   codepoint can each also be Alt-held), same reasoning
   atari_translate_key's own header comment gives. */
static void translate_rawkey(struct IntuiMessage *imsg, wp_key_event *out)
{
    UWORD code = imsg->Code;
    struct InputEvent ie;
    UBYTE buf[8];
    WORD n;
    u8 alt = (imsg->Qualifier & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) ? (u8)WP_MOD_ALT : 0;
    /* No Amiga keyboard has Page Up/Down; Shift+Up/Down is the Amiga's
       own convention for them (the Workbench and every editor use it). */
    wp_bool shift = (wp_bool)((imsg->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0);
    /* Final Writer's Shift+Up/Down select (it has no Page keys). */
    wp_bool shift_selects = wp_keymap_shift_arrows_select((wp_keymap_id)g_ctx.keymap_id);
    u8 arrow = (u8)((shift ? WP_MOD_SHIFT : 0) |
                    ((imsg->Qualifier & IEQUALIFIER_CONTROL) ? WP_MOD_CTRL : 0));
    /* Right-Amiga: a menu key the menus did not take (Intuition hands
       those over as raw keys). */
    u8 cmd = (imsg->Qualifier & IEQUALIFIER_RCOMMAND) ? (u8)WP_MOD_CMD : 0;

    out->codepoint = 0;
    out->special = (u16)WP_KEY_NONE;
    out->mods = 0;
    out->_pad = 0;
    g_last_raw_ascii = 0;

    if (code & IECODE_UP_PREFIX) goto done; /* key release -- ignore */

    switch (code) {
    case 0x41: out->special = (u16)WP_KEY_BACKSPACE; goto done;
    case 0x42:   /* Shift+Tab: the previous table cell (keymap.c) */
        out->special = (u16)WP_KEY_TAB;
        if (shift) out->mods = (u8)WP_MOD_SHIFT;
        goto done;
    case 0x44: out->special = (u16)WP_KEY_ENTER; goto done;
    case 0x45: out->special = (u16)WP_KEY_ESCAPE; goto done;
    case 0x46: out->special = (u16)WP_KEY_DELETE; goto done;
    case 0x4C: case 0x4D:
        if (shift && !shift_selects) {
            out->special = (u16)(code == 0x4C ? WP_KEY_PAGE_UP : WP_KEY_PAGE_DOWN);
            goto done;
        }
        out->special = (u16)(code == 0x4C ? WP_KEY_UP : WP_KEY_DOWN);
        out->mods = arrow;
        goto done;
    case 0x4E: out->special = (u16)WP_KEY_RIGHT; out->mods = arrow; goto done;
    case 0x4F: out->special = (u16)WP_KEY_LEFT; out->mods = arrow; goto done;
    default: break;
    }
    if (code >= 0x50 && code <= 0x59) {
        out->special = (u16)(WP_KEY_F1 + (code - 0x50));
        goto done;
    }
    /* The Amiga's own HELP key, rawkey 0x5F -- immediately past the F1-F10
       block above. Unhandled until now, on a keyboard that has it. */
    if (code == 0x5F) {
        out->special = (u16)WP_KEY_HELP;
        goto done;
    }

    memset(&ie, 0, sizeof(ie));
    ie.ie_Class = IECLASS_RAWKEY;
    ie.ie_Code = (UBYTE)code;
    ie.ie_Qualifier = imsg->Qualifier;
    /* The keys before this one, so a dead key (Alt+F, Alt+K ... on the
       usual keymaps) accents the next letter: Intuition passes them in
       IAddress for a raw key (RKM Libraries, "Intuition Input"). */
    if (imsg->IAddress != NULL) ie.ie_EventAddress = (APTR)*((ULONG *)imsg->IAddress);
    n = MapRawKey(&ie, (STRPTR)buf, (LONG)sizeof(buf), NULL);
    if (n <= 0) goto done;

    g_last_raw_ascii = buf[0];
    if (buf[0] < 0x20) {
        out->codepoint = (u32)(buf[0] + ('a' - 1));
        out->mods = (u8)WP_MOD_CTRL;
    } else {
        out->codepoint = (u32)buf[0];
    }

done:
    out->mods |= (u8)(alt | cmd);
}

/* Mirrors platform/atari/app_shell.c's wp_dispatch_key: feed the active
   keymap scheme first (which, for WP_KEYMAP_VI, itself falls back to
   the action-shortcut table using the RAW ascii byte -- not the
   translated wp_key_event -- see g_last_raw_ascii's own comment for
   why). Returns WP_TRUE if the app should quit. */
static wp_bool amiga_dispatch_key(wp_key_event ev)
{
    wp_keymap_outcome outcome;

    /* Help is a whole separate UI mode (M9 Phase 6): while active,
       every key goes to wp_help_view_feed_key instead of the active
       keymap scheme, full stop, until the viewer itself reports a close
       request (Escape or 'q' -- see help_view.h) -- mirrors platform/
       atari/app_shell.c's own wp_dispatch_key exactly. F1 opens it from
       any scheme/mode/state; pressing F1 again while already showing
       help is a harmless no-op rather than resetting the user's
       position. */
    if (g_help_active) {
        if (wp_help_view_feed_key(&g_help_view, ev)) {
            g_help_active = WP_FALSE;
            help_doc_release();
        }
        return WP_FALSE;
    }
    /* A dedicated HELP key beats everything: no scheme competes for it. */
    if (ev.special == (u16)WP_KEY_HELP) {
        do_help_contents();
        return WP_FALSE;
    }
    /* F1 only means Help when the active scheme does not bind it -- under
       WordPerfect it is Undelete. */
    if (ev.special == (u16)WP_KEY_F1 &&
        !wp_keymap_claims_f1((wp_keymap_id)g_ctx.keymap_id)) {
        do_help_contents();
        return WP_FALSE;
    }
    if (ev.special == (u16)WP_KEY_UNDO) {
        invoke_action(WP_ACT_EDIT_UNDO);
        return WP_FALSE;
    }

    if (!g_ctx.doc_loaded) return WP_FALSE;

    /* A Right-Amiga key no menu took: only a layout with menu keys of its
       own reads it (msword.h); to the others it is not typing. */
    if ((ev.mods & (u8)WP_MOD_CMD) != 0) {
        u8 letter;
        if (!wp_keymap_menu_letter((wp_keymap_id)g_ctx.keymap_id, 0, &letter)) return WP_FALSE;
    }

    {
        wp_pos before = *wp_keymap_cursor(&g_ctx);
        outcome = wp_keymap_feed_key(&g_ctx, ev, g_last_raw_ascii);
        wp_action_after_key(&g_ctx, before, outcome.inserted_char);
    }

    switch ((wp_keymap_result_kind)outcome.kind) {
    case WP_KEYMAP_RESULT_QUIT:
        /* A scheme's quit (vi :q, ^KQ, C-x C-c ...) asks the same
           unsaved-changes question File > Quit does; quit_requested,
           returned below, is the answer. */
        wp_action_request_quit(&g_ctx);
        break;
    case WP_KEYMAP_RESULT_SAVE_QUIT:
        do_file_save(WP_FALSE);
        wp_action_request_quit_after_save(&g_ctx);
        break;
    case WP_KEYMAP_RESULT_ACTION:
        /* T172: an ex command may have named a file (":w foo", ":e foo").
           invoke_action carries no payload -- a menu pick has nothing to
           say beyond "the user chose Open" -- so the name is parked here
           and collected by do_file_open/do_file_save below. Set on every
           ACTION outcome, not just the file ones: the helper ignores an
           empty name, and take_ always clears, so a name can never leak
           into a later unrelated File > Open. */
        wp_keymap_set_pending_path(outcome.path, (u32)outcome.path_len);
        invoke_action((wp_action_id)outcome.action_id);
        break;
    default:
        break;
    }

    return g_ctx.quit_requested;
}

/* -- Custom Area subclass: the document body. AskMinMax/Draw give it a
   size and a (deliberately minimal -- see docs/amiga-platform.md) plain-
   text render of the document via direct RastPort calls, bypassing
   plat_draw_text/plat_measure_text entirely: those don't exist yet
   (T9.2's job, per the M9 plan's own phasing), and T9.1b's real AC is
   "menu, a document window, vi-mode Normal-mode movement, clean quit" --
   not wrapped layout. Setup/Cleanup register/deregister an event handler
   for IDCMP_RAWKEY (MUIM_HandleEvent), the verified real path for raw
   keyboard input in a custom MUI class (guide/MUIdev.guide node
   CSC_HANDLEEVENT). */

struct wp_editor_data {
    struct MUI_EventHandlerNode ehn;
};

static WP_DISPATCHER(wp_editor_dispatch);

static struct MUI_CustomClass *g_editor_class;

static ULONG editor_new(struct IClass *cl, Object *obj, struct opSet *msg)
{
    struct wp_editor_data *data;

    obj = (Object *)DoSuperMethodA(cl, obj, (Msg)msg);
    if (obj == NULL) return 0;
    data = (struct wp_editor_data *)INST_DATA(cl, obj);
    memset(data, 0, sizeof(*data));
    return (ULONG)obj;
}

static ULONG editor_setup(struct IClass *cl, Object *obj, Msg msg)
{
    struct wp_editor_data *data = (struct wp_editor_data *)INST_DATA(cl, obj);

    if (!DoSuperMethodA(cl, obj, msg)) return 0;

    data->ehn.ehn_Object = obj;
    data->ehn.ehn_Class = cl;
    data->ehn.ehn_Priority = 0;
    data->ehn.ehn_Flags = MUI_EHF_GUIMODE;
    /* Keys; clicks to place the caret; moves, for a drag on the ruler
       (ignored while none is on). */
    data->ehn.ehn_Events = IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE;
    DoMethod(_win(obj), MUIM_Window_AddEventHandler, &data->ehn);
    return 1;
}

static ULONG editor_cleanup(struct IClass *cl, Object *obj, Msg msg)
{
    struct wp_editor_data *data = (struct wp_editor_data *)INST_DATA(cl, obj);

    DoMethod(_win(obj), MUIM_Window_RemEventHandler, &data->ehn);
    return DoSuperMethodA(cl, obj, msg);
}

static ULONG editor_askminmax(struct IClass *cl, Object *obj, struct MUIP_AskMinMax *msg)
{
    DoSuperMethodA(cl, obj, (Msg)msg);
    msg->MinMaxInfo->MinWidth  += 300;
    msg->MinMaxInfo->DefWidth  += 600;
    msg->MinMaxInfo->MaxWidth  += MUI_MAXMAX;
    msg->MinMaxInfo->MinHeight += 100;
    msg->MinMaxInfo->DefHeight += 350;
    msg->MinMaxInfo->MaxHeight += MUI_MAXMAX;
    return 0;
}

/* Left margin reserved for the cursor-line marker plus a small gap
   before text starts; matches the fixed 4px text inset the pre-T9.2
   version of this function used, now also leaving room for the marker
   drawn at the object's own left edge. */
#define WP_EDITOR_LEFT_MARGIN_PX 6
#define WP_EDITOR_RIGHT_MARGIN_PX 4
#define WP_EDITOR_TOP_MARGIN_PX 8
#define WP_EDITOR_MIN_CONTENT_PX 20

/* WP_TRUE if (run, offset) falls within [line->start_run,start_offset)
   .. [line->end_run,end_offset] -- used to find which of a paragraph's
   real wrapped lines the vi-mode cursor is currently sitting on, now
   that a paragraph can genuinely be more than one line (T9.2; before
   this, the whole paragraph was always exactly one drawn line, so which
   line the cursor was on was never in question). */
static wp_bool line_contains_pos(const wp_line *line, u32 run, u32 offset)
{
    if (run < line->start_run || run > line->end_run) return WP_FALSE;
    if (run == line->start_run && offset < line->start_offset) return WP_FALSE;
    if (run == line->end_run && offset > line->end_offset) return WP_FALSE;
    return WP_TRUE;
}

/* M9 Phase 6: help pager sizing, mirroring platform/atari/app_shell.c's
   own WP_ATARI_HELP_BODY_SIZE_TWIPS/WP_ATARI_STATUSLINE_SIZE_TWIPS and
   font_line_height_px exactly -- "how tall is one line of some font, in
   pixels" always comes from real plat_font_metrics_get, never a
   hardcoded guess. */
#define WP_AMIGA_HELP_BODY_SIZE_TWIPS 200
#define WP_AMIGA_HINT_BAR_SIZE_TWIPS  160

static i32 amiga_font_line_height_px(i32 size_twips)
{
    plat_font *font;
    plat_font_metrics fm;
    i32 h_px;

    if (plat_font_open((const u8 *)"", 0, size_twips, 0, &font) != WP_OK) return 0;
    plat_font_metrics_get(font, &fm);
    h_px = amiga_twips_to_px_y(fm.ascent + fm.descent + fm.leading);
    plat_font_close(font);
    return h_px;
}


/* The vi-mode status/mode line for the EDITOR window (T159).

   platform/common/statusline.c was already linked and working on this
   backend -- but only for the help pager's hint bar below. The editor
   itself never painted one, so an Amiga user typing ":" or "/" got no
   echo of the command and no indication of which vi mode they were in,
   while all three other backends showed both. That is also what would
   have made find/replace impossible to verify visually here.

   On the #156 hazard (the shared component's 0xC0 background becoming
   an illegible 50%% dither on Mac's 1-bit screen): checked rather than
   assumed. draw_amiga.c's rgb_to_pen thresholds at the same 384 but
   resolves to the window's own DrawInfo pens -- 0xC0 (luminance 576)
   gives BACKGROUNDPEN and the black text gives TEXTPEN. Real theme
   pens, no dither, legible by construction at any screen depth. */
/* The status line in the Workbench screen's own font size (8 points at
   this screen's low vertical resolution came out four pixels high), and
   bigger with a UI scale. */
static i32 amiga_status_twips(void)
{
    struct Screen *scr = NULL;
    i32 t = 160;
    if (g_win != NULL) GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&scr);
    if (scr != NULL && scr->Font != NULL) {
        i32 s = amiga_px_to_twips_y((i32)scr->Font->ta_YSize);
        if (s > t) t = s;
    }
    return t * amiga_ui_scale();
}
#define WP_AMIGA_STATUSLINE_SIZE_TWIPS (amiga_status_twips())

/* The ruler bar along the top of the editor object (rulerbar.h). A
   PAL/NTSC hires screen's pixels are about twice as tall as wide, so the
   icons fold to eight rows there and keep their shape; an object too
   short to hold the bar and a few lines of text gets none. */
/* Page view's x conversions, for the ruler over the page (pagecanvas.h). */
static i32 pv_twips_to_x(i32 t) { return wp_pagecanvas_zx(&g_ctx.canvas, t); }
static i32 pv_x_to_twips(i32 x) { return wp_pagecanvas_tx(&g_ctx.canvas, x); }

static wp_bool amiga_rulerbar(Object *obj, wp_rulerbar *rb)
{
    i32 tall = (amiga_twips_to_px_y(1440) * 4 < amiga_twips_to_px_x(1440) * 3);
    i32 obj_h = (i32)(_mbottom(obj) - _mtop(obj) + 1);

    rb->x = _mleft(obj) + 2;
    rb->y = _mtop(obj) + 2;
    rb->w = (i32)(_mright(obj) - _mleft(obj) + 1) - 4;
    rb->icon_rows = tall ? 8 : 16;
    /* A 16-colour screen or deeper gets the panel look (rulerbar.h). */
    rb->colors = (i32)amiga_screen_color_count();
    rb->bevel = WP_TRUE;   /* raised buttons in the Workbench's own pens */
    rb->scale = amiga_ui_scale();
    rb->button_w = ((rb->colors >= 16) ? 22 : 20) * rb->scale;
    rb->button_h = (rb->icon_rows + ((rb->colors >= 16) ? 4 : 2)) * rb->scale;
    rb->scale_h = amiga_font_line_height_px(WP_AMIGA_STATUSLINE_SIZE_TWIPS) + 4 * rb->scale;
    rb->origin_x = _mleft(obj) + WP_EDITOR_LEFT_MARGIN_PX;
    rb->twips_to_x = amiga_twips_to_px_x;
    rb->x_to_twips = amiga_px_to_twips_x;
    if (g_ctx.page_view && g_ctx.canvas.page_count > 0) {
        /* Page view: the ruler over the page's text column, at its zoom. */
        const wp_pos *cur = wp_keymap_cursor(&g_ctx);
        const wp_section *sec = &g_amiga_doc.sections[cur->section < g_amiga_doc.section_count ? cur->section : 0];
        i32 pw = wp_pagecanvas_zx(&g_ctx.canvas, sec->page_width);
        rb->origin_x = _mleft(obj) + (g_ctx.canvas.canvas_w - pw) / 2 - g_ctx.canvas.scroll_x +
                       wp_pagecanvas_zx(&g_ctx.canvas, sec->margin_left);
        rb->twips_to_x = pv_twips_to_x;
        rb->x_to_twips = pv_x_to_twips;
    }
    return (wp_bool)(wp_rulerbar_height(rb) * 3 < obj_h);
}

/* Where the document's first line goes: below the bar, if there is one. */
static i32 amiga_doc_top(Object *obj)
{
    wp_rulerbar rb;
    i32 top = _mtop(obj) + WP_EDITOR_TOP_MARGIN_PX;

    if (amiga_rulerbar(obj, &rb)) top += wp_rulerbar_height(&rb) + 2;
    return top;
}

static void paint_status_line_amiga(amiga_gc *gc, Object *obj, i32 bar_h_px)
{
    plat_font *font;
    wp_vi_status_view view;
    char mode_buf[96];   /* the mode or prompt, then "Page N of M" after its terminator */

    if (!g_ctx.doc_loaded || bar_h_px <= 0) return;

    if (plat_font_open((const u8 *)"", 0, WP_AMIGA_STATUSLINE_SIZE_TWIPS, 0, &font) != WP_OK) {
        return;
    }
    /* wp_keymap_get_status_view folds the Command-line buffer into its
       one composed mode string and leaves pending_count/pending_cmd at
       0/NULL -- the same documented, shared gap every other backend
       has, not something introduced here. */
    wp_keymap_get_status_view(&g_ctx, mode_buf, (u32)sizeof(mode_buf), &view);

    wp_statusline_paint((plat_gc *)gc, font,
                         (i32)_mleft(obj),
                         (i32)(_mbottom(obj) - bar_h_px + 1),
                         (i32)(_mright(obj) - _mleft(obj) + 1),
                         bar_h_px, &view);
    plat_font_close(font);
}

/* Paints the help pager full-object (replacing the document body
   entirely while g_help_active is set -- see editor_draw's own check)
   plus a small fixed hint bar along the bottom, reusing
   wp_statusline_paint for that hint exactly the way platform/atari/
   app_shell.c's paint_help does (platform/common/statusline.c is
   deliberately generic, not vi-mode-specific, per its own header
   comment -- a static hint string is exactly the kind of use it names). */
static void paint_help_amiga(amiga_gc *gc, Object *obj)
{
    plat_font *body_font;
    i32 hint_bar_h_px, body_line_h_px, body_h_px, total_h_px;
    i32 x_px, y_px, w_px;

    x_px = (i32)_mleft(obj);
    y_px = (i32)_mtop(obj);
    w_px = (i32)(_mright(obj) - _mleft(obj) + 1);
    total_h_px = (i32)(_mbottom(obj) - _mtop(obj) + 1);

    hint_bar_h_px = amiga_font_line_height_px(WP_AMIGA_HINT_BAR_SIZE_TWIPS);
    if (hint_bar_h_px > total_h_px) hint_bar_h_px = 0;
    body_line_h_px = amiga_font_line_height_px(WP_AMIGA_HELP_BODY_SIZE_TWIPS);
    body_h_px = total_h_px - hint_bar_h_px;
    if (body_h_px < 0) body_h_px = 0;

    if (plat_font_open((const u8 *)"", 0, WP_AMIGA_HELP_BODY_SIZE_TWIPS, 0, &body_font) == WP_OK) {
        /* wp_help_view_paint positions text by BASELINE (plat_draw_text's
           own convention) -- ascent_px tells it where row 0's baseline
           sits below the viewport's own top edge. A bare y_px with no
           ascent offset drew row 0's ascending strokes above the
           viewport entirely, into the window's own title-bar area --
           a real bug found via THIS interactive test (see
           help_view.h's own comment for the full story) and fixed at
           the shared platform/common/help_view.c level, not just papered
           over here. */
        plat_font_metrics body_fm;
        i32 body_ascent_px = 0;
        if (plat_font_metrics_get(body_font, &body_fm) == WP_OK) {
            body_ascent_px = amiga_twips_to_px_y(body_fm.ascent);
        }
        wp_help_view_paint((plat_gc *)gc, body_font, x_px, y_px, w_px, body_h_px,
                            amiga_px_to_twips_x(w_px), body_line_h_px, body_ascent_px, &g_help_view);
        plat_font_close(body_font);
    }

    if (hint_bar_h_px > 0) {
        plat_font *hint_font;
        wp_vi_status_view view;
        static const u8 hint[] = "HELP -- j/k select, Enter follow, Backspace back, Esc/q close";

        if (plat_font_open((const u8 *)"", 0, WP_AMIGA_HINT_BAR_SIZE_TWIPS, 0, &hint_font) == WP_OK) {
            view.mode_label_utf8 = hint;
            view.mode_label_len = (u32)(sizeof(hint) - 1);
            view.pending_count = 0;
            view.pending_cmd_utf8 = NULL;
            view.pending_cmd_len = 0;
            view.where_utf8 = NULL;
            view.where_len = 0;
            wp_statusline_paint((plat_gc *)gc, hint_font, x_px, y_px + total_h_px - hint_bar_h_px,
                                 w_px, hint_bar_h_px, &view);
            plat_font_close(hint_font);
        }
    }
}

/* A drag on the ruler (rulerbar.h), from the press to the release.
   MUI owns the event loop, so this is state, not a loop: the press
   starts it (amiga_click), each mouse move updates it and asks for an
   MADF_DRAWUPDATE redraw that repaints the ruler strip alone, and the
   release applies it. */
static wp_rulerbar_drag g_amiga_drag;
static wp_bool g_amiga_dragging = WP_FALSE;
static wp_bool g_amiga_drag_paint = WP_FALSE;

static void paint_ruler_scale_amiga(Object *obj)
{
    amiga_gc gc;
    wp_rulerbar rb;
    plat_font *font;
    plat_font_metrics fm;

    if (!amiga_rulerbar(obj, &rb)) return;
    gc.rp = _rp(obj);
    gc.dri = _dri(obj);
    GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&gc.screen);
    if (plat_font_open((const u8 *)"", 0, WP_AMIGA_STATUSLINE_SIZE_TWIPS, 0, &font) != WP_OK) return;
    plat_font_metrics_get(font, &fm);
    wp_rulerbar_paint_scale((plat_gc *)&gc, font, amiga_twips_to_px_y(fm.ascent), &rb, &g_ctx,
                            g_amiga_dragging ? &g_amiga_drag : NULL);
    plat_font_close(font);
}

/* Page view (pagecanvas.h): the pages as they print, drawn by the page
   printer, then the caret and the selection over them; the ruler over
   the page. The view follows the caret until a scroll bar moves it
   (amiga_bar_moved). A pure painter, as Draw must be here: the layouts are current
   (amiga_relayout_after_edit), and nothing is measured anew. */
typedef struct { struct RastPort *rp; i32 x, y; } pv_invert_ctx;

static void pv_invert(void *user, i32 cx, i32 cy, i32 w, i32 h)
{
    pv_invert_ctx *k = (pv_invert_ctx *)user;
    if (w <= 0 || h <= 0) return;
    SetDrMd(k->rp, COMPLEMENT);
    RectFill(k->rp, k->x + cx, k->y + cy, k->x + cx + w - 1, k->y + cy + h - 1);
    SetDrMd(k->rp, JAM1);
}

static void draw_page_view(Object *obj, amiga_gc *gc, i32 doc_bottom)
{
    wp_pagecanvas *c = &g_ctx.canvas;
    i32 left = (i32)_mleft(obj), top, w = (i32)(_mright(obj) - _mleft(obj) + 1), cx, cy, ch;
    wp_selection sel;
    pv_invert_ctx k;

    top = amiga_doc_top(obj);
    (void)wp_pagecanvas_update(c, &g_amiga_doc, w, doc_bottom - top + 1);
    if (!g_ctx.view.manual) (void)wp_pagecanvas_follow(c, &g_amiga_doc, wp_keymap_cursor(&g_ctx));
    {
        wp_rulerbar rb;
        plat_font *bar_font;
        plat_font_metrics bfm;

        if (amiga_rulerbar(obj, &rb) &&
            plat_font_open((const u8 *)"", 0, WP_AMIGA_STATUSLINE_SIZE_TWIPS, 0, &bar_font) == WP_OK) {
            plat_font_metrics_get(bar_font, &bfm);
            wp_rulerbar_paint((plat_gc *)gc, bar_font, amiga_twips_to_px_y(bfm.ascent), &rb, &g_ctx);
            plat_font_close(bar_font);
        }
    }
    wp_pagecanvas_paint(c, &g_amiga_doc, (plat_gc *)gc, left, top, left, top, w, doc_bottom - top + 1);
    k.rp = gc->rp;
    k.x = left - c->scroll_x;
    k.y = top - c->scroll_y;
    if (wp_pagecanvas_caret(c, &g_amiga_doc, wp_keymap_cursor(&g_ctx), &cx, &cy, &ch)) {
        (void)plat_fill_rect((plat_gc *)gc, k.x + cx, k.y + cy, 2, ch, 0, 0, 0);
    }
    if (wp_keymap_selection(&g_ctx, &sel)) wp_pagecanvas_selection(c, &g_amiga_doc, sel, pv_invert, &k);
}

/* The line being drawn, placed for this screen (screenline.h); static,
   as it is 2 KB. */
static wp_screenline g_amiga_sl;
static wp_screen_fonts g_amiga_sfonts;

static ULONG editor_draw(struct IClass *cl, Object *obj, struct MUIP_Draw *msg)
{
    u16 sl_k = 0;   /* the next screenline word to look for */
    amiga_gc gc;
    u32 si, pi, li;
    u32 flat = 0;   /* display-line index, the viewport's unit (viewport.h) */
    i32 y;
    wp_line_walk walk;
    u32 top_page;
    i32 view_top;
    i32 content_width_px;
    i32 content_width_twips;
    i32 bar_h_px;
    i32 doc_bottom;
    plat_font *font = NULL;
    wp_cstyle cached_style = 0;
    wp_bool have_font = WP_FALSE;
    i32 own_ascent_tw = 0;   /* the run's face's ascent; its baseline is the line's */
    u16 run_flags = 0;
    u8 text_r = 0, text_g = 0, text_b = 0;
    wp_selection sel;
    wp_pos sel_from, sel_to;
    wp_bool have_sel;

    DoSuperMethodA(cl, obj, (Msg)msg);
    if ((msg->flags & MADF_DRAWUPDATE) && g_amiga_drag_paint) {
        g_amiga_drag_paint = WP_FALSE;
        paint_ruler_scale_amiga(obj);
        return 0;
    }
    if (!(msg->flags & MADF_DRAWOBJECT)) return 0;


    /* MUI_Redraw()-triggered repaints (as opposed to the window's own
       initial open) do NOT reliably clear stale pixels first -- verified
       under amiberry: repeated key-driven redraws left ghosted/garbled
       text where a line's old and new glyphs overlapped (see
       docs/amiga-platform.md). Area class's own MADF_DRAWOBJECT handling
       apparently isn't a full-region clear in this path, so this class
       clears its own area explicitly every time rather than trusting it. */
    SetAPen(_rp(obj), _dri(obj)->dri_Pens[BACKGROUNDPEN]);
    RectFill(_rp(obj), _mleft(obj), _mtop(obj), _mright(obj), _mbottom(obj));

    if (g_help_active) {
        amiga_gc help_gc;
        help_gc.rp = _rp(obj);
        help_gc.dri = _dri(obj);
        help_gc.screen = NULL; /* the help pager never draws an image */
        paint_help_amiga(&help_gc, obj);
        return 0;
    }

    if (!g_ctx.doc_loaded) return 0;
    have_sel = wp_keymap_selection(&g_ctx, &sel);

    /* Real per-object pixel width, converted through the SAME twips<->px
       ratio metrics_amiga.c uses for measurement (T9.2's actual point:
       "on-screen wrap matches engine layout" only holds if layout and
       paint agree on this number). MUI has no equivalent of Atari's
       wind_open-time-known geometry, so the first relayout can't happen
       any earlier than the first real Draw. */
    content_width_px = (i32)(_mright(obj) - _mleft(obj) + 1)
                        - WP_EDITOR_LEFT_MARGIN_PX - WP_EDITOR_RIGHT_MARGIN_PX;
    if (content_width_px < WP_EDITOR_MIN_CONTENT_PX) content_width_px = WP_EDITOR_MIN_CONTENT_PX;
    content_width_twips = amiga_px_to_twips_x(content_width_px);

    /* Layout happens here ONLY for the two cases that can't be handled
       anywhere else: the very first draw (before which this object has
       no real width at all) and a genuine resize. Edit-driven relayout
       deliberately does NOT happen inside Draw -- see
       amiga_relayout_after_edit's own comment for the crash that
       caused. */
    if (g_content_width_twips == 0 || content_width_twips != g_content_width_twips) {
        relayout_document(content_width_twips);
    }

    gc.rp = _rp(obj);
    gc.dri = _dri(obj);
    GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&gc.screen);

    /* Reserve the status bar before laying out the body, so document
       lines stop above it rather than being painted under it -- the
       same shape platform/atari/app_shell.c's redraw_window uses
       (doc_area.g_h = work.g_h - bar_h_px). A degenerately short object
       drops the bar entirely rather than handing the body a negative
       height. */
    bar_h_px = amiga_font_line_height_px(WP_AMIGA_STATUSLINE_SIZE_TWIPS);
    if (bar_h_px > (i32)(_mbottom(obj) - _mtop(obj) + 1)) bar_h_px = 0;
    doc_bottom = (i32)_mbottom(obj) - bar_h_px;

    if (g_ctx.page_view) {
        draw_page_view(obj, &gc, doc_bottom);
        paint_status_line_amiga(&gc, obj, bar_h_px);
        return 0;
    }

    {
        wp_rulerbar rb;
        plat_font *bar_font;
        plat_font_metrics bfm;

        if (amiga_rulerbar(obj, &rb) &&
            plat_font_open((const u8 *)"", 0, WP_AMIGA_STATUSLINE_SIZE_TWIPS, 0, &bar_font) == WP_OK) {
            plat_font_metrics_get(bar_font, &bfm);
            wp_rulerbar_paint((plat_gc *)&gc, bar_font, amiga_twips_to_px_y(bfm.ascent), &rb, &g_ctx);
            plat_font_close(bar_font);
        }
    }
    y = amiga_doc_top(obj);
    {
        /* The page white below the ruler, as Amiga word processors show
           it, the toolbar and ruler keeping the Workbench's grey. */
        wp_rulerbar rb;
        i32 wt = amiga_rulerbar(obj, &rb) ? rb.y + wp_rulerbar_height(&rb) + 1 : (i32)_mtop(obj);
        if (doc_bottom > wt) (void)plat_fill_rect((plat_gc *)&gc, _mleft(obj), wt, _mright(obj) - _mleft(obj) + 1,
                                                  doc_bottom - wt + 1, 0xFF, 0xFF, 0xFF);
    }

    /* The view follows the caret before anything is painted: a
       keystroke that moved it below the object's bottom scrolls the
       document up here (viewport.h). The layouts are current -- every
       key goes through amiga_relayout_after_edit before this redraw. */
    g_ctx.view.view_h_px = doc_bottom - y + 1;
    wp_viewport_follow_cursor(&g_ctx.view, &g_amiga_doc, wp_keymap_cursor(&g_ctx));

    view_top = (i32)y;
    wp_line_walk_start_view(&walk, view_top, &g_amiga_doc, g_ctx.view.top_line, amiga_twips_to_px_y, &top_page);
    for (si = 0; si < g_amiga_doc.section_count && walk.y <= doc_bottom; si++) {
        wp_section *sec = wp_document_section_get(&g_amiga_doc, si);

        for (pi = 0; pi < sec->para_count && walk.y <= doc_bottom; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;
            const wp_para_style *pstyle = wp_document_pstyle_get(&g_amiga_doc, para->style);
            u8 align = (pstyle != NULL) ? pstyle->align : WP_ALIGN_LEFT;
            wp_bool is_cursor_para =
                ((*wp_keymap_cursor(&g_ctx)).section == si && (*wp_keymap_cursor(&g_ctx)).paragraph == pi)
                ? WP_TRUE : WP_FALSE;
            u32 cursor_line_index = 0;

            if (layout == NULL) continue;

            if (is_cursor_para && layout->line_count > 0) {
                cursor_line_index = layout->line_count - 1; /* fallback: last line */
                for (li = 0; li < layout->line_count; li++) {
                    if (line_contains_pos(&layout->lines[li], (*wp_keymap_cursor(&g_ctx)).run,
                                           (*wp_keymap_cursor(&g_ctx)).offset)) {
                        cursor_line_index = li;
                        break;
                    }
                }
            }

            for (li = 0; li < layout->line_count && walk.y <= doc_bottom; li++) {
                wp_line *line = &layout->lines[li];
                i32 x_px = _mleft(obj) + WP_EDITOR_LEFT_MARGIN_PX;
                i32 line_origin_px;
                i32 text_y, text_h_px;
                i32 extra_twips;
                wp_line_fragment_iter iter;
                wp_line_fragment frag;

                /* Scrolled off the top: walked, not drawn, y stays put --
                   but a frame on the top line's page is still drawn. */
                if (flat++ < g_ctx.view.top_line &&
                    !((line->flags & WP_LINE_FRAME) && line->page == top_page)) continue;
                /* The running y, or in a table its row's top plus its
                   place in the row (pageview.h); a row's cells and their
                   borders are drawn at its first line. */
                y = wp_line_walk_next(&walk, line, amiga_twips_to_px_y);
                /* A frame line outside the view is not drawn: it may sit
                   above the text, under the bar, or below it. */
                if ((line->flags & WP_LINE_FRAME) && ((i32)y < view_top || (i32)y > (i32)doc_bottom)) continue;
                /* Nothing past the status line: MUI gives Draw no clip, so a
                   line -- or a table row, whose cells hang below its first
                   line -- that will not fit above the bar is left for the
                   next scroll rather than drawn over the bar and the
                   window's edge. */
                if ((i32)y + ((line->flags & WP_LINE_ROW_FIRST) ? wp_table_row_extent(sec, pi, amiga_twips_to_px_y)
                                                                : amiga_twips_to_px_y(line->height_twips)) > doc_bottom + 1) {
                    if (!(line->flags & WP_LINE_FRAME)) continue;
                }
                if (line->flags & WP_LINE_ROW_FIRST) {
                    wp_border_draw_row((plat_gc *)&gc, wp_document_trow_get(&g_amiga_doc, para->trow),
                                       line->row_h_twips,
                                       (wp_bool)(pi > 0 && sec->paras[pi - 1].trow != 0 && flat > g_ctx.view.top_line + 1),
                                       _mleft(obj) + WP_EDITOR_LEFT_MARGIN_PX, y,
                                       amiga_twips_to_px_x, amiga_twips_to_px_y,
                                       _mleft(obj), _mright(obj) + 1);
                }

                /* Indent and alignment are the layout's (wp_line.x_twips);
                   the text sits text_top_twips into the line's box, which
                   also holds the paragraph's spacing. */
                x_px += amiga_twips_to_px_x(line->cell_x0 + line->x_twips);
                line_origin_px = x_px;   /* the fragment walk below advances x_px past it */
                text_y = y + amiga_twips_to_px_y(line->text_top_twips);
                text_h_px = amiga_twips_to_px_y(line->text_height_twips);
                if (line->page_start && line->page > 0) {
                    wp_pageview_draw_break((plat_gc *)&gc, _mleft(obj), y,
                                           _mright(obj) - _mleft(obj) + 1);
                }
                {   /* the paragraph's border and shading, under its text */
                    wp_border_slice bs;
                    if (wp_line_border_slice(&g_amiga_doc, para, line, (wp_bool)(li == 0),
                                             (wp_bool)(li == layout->line_count - 1),
                                             layout->wrap_twips, &bs)) {
                        wp_border_draw_slice((plat_gc *)&gc, &bs,
                                             _mleft(obj) + WP_EDITOR_LEFT_MARGIN_PX +
                                                 amiga_twips_to_px_x(line->cell_x0), y,
                                             amiga_twips_to_px_x, amiga_twips_to_px_y,
                                             _mleft(obj), _mright(obj) + 1);
                    }
                }

                /* M15 T15.6: an image paragraph's single line has no run
                   bytes to fragment -- paint its real indexed-bitmap
                   content (read back from blob_path on demand, per
                   services/spell.c's own "stream from disk, don't load
                   the model whole" precedent) and move straight to the
                   next line, skipping the fragment-walk/font-cache/
                   cursor-marker logic below entirely. Falls back to a
                   solid palette[0] rect (the original T15.6a proof) if
                   the cache file can't be read for any reason, rather
                   than drawing nothing at all. */
                if (para->kind == (u8)WP_PARA_IMAGE) {
                    const wp_image_desc *img = wp_document_image_get(&g_amiga_doc, para->image);

                    if (img != NULL && WP_IMAGE_IS_DRAWING(img)) {
                        /* A drawing, at this screen's own resolution. */
                        (void)wp_paint_drawing((plat_gc *)&gc, &g_amiga_doc, img, x_px, text_y,
                                               amiga_twips_to_px_x(line->width_twips), text_h_px);
                    } else if (img != NULL && img->palette_count > 0) {
                        i32 w_px = amiga_twips_to_px_x(line->width_twips);
                        i32 h_px = text_h_px;   /* the picture, not its spacing */
                        wp_bool drew_real = WP_FALSE;

                        if (img->blob_path.length > 0 && img->blob_path.length < 256) {
                            char path[256];
                            const u8 *span_bytes = wp_strpool_get(&g_amiga_doc.strings, img->blob_path);
                            plat_file *f;

                            memcpy(path, span_bytes, img->blob_path.length);
                            path[img->blob_path.length] = '\0';

                            if (plat_file_open(path, PLAT_FILE_READ, &f) == WP_OK) {
                                u32 row_bytes = ((u32)img->width_px + 1u) / 2u;
                                u32 packed_len = row_bytes * (u32)img->height_px;
                                u8 *pixels = (u8 *)mem_alloc(packed_len);

                                if (pixels != NULL) {
                                    u32 read_len;
                                    if (plat_file_read(f, pixels, packed_len, &read_len) == WP_OK &&
                                        read_len == packed_len) {
                                        if (plat_draw_image((plat_gc *)&gc, x_px, text_y, w_px, h_px,
                                                             pixels, img->width_px, img->height_px,
                                                             img->palette, img->palette_count) == WP_OK) {
                                            drew_real = WP_TRUE;
                                        }
                                    }
                                    mem_free(pixels);
                                }
                                plat_file_close(f);
                            }
                        }

                        if (!drew_real) {
                            plat_fill_rect((plat_gc *)&gc, x_px, text_y, w_px, h_px,
                                           img->palette[0][0], img->palette[0][1], img->palette[0][2]);
                        }
                    }
                    continue;
                }

                extra_twips = wp_justify_space_extra_twips(
                    &g_amiga_doc, para, line, align, (wp_bool)(li == layout->line_count - 1),
                    line->avail_twips);
                /* Where the words go on this screen (screenline.h). */
                wp_screenline_build(&g_amiga_sl, &g_amiga_doc, para, line, align, extra_twips,
                                    wp_screenline_measure_screen, &g_amiga_sfonts);
                sl_k = 0;

                wp_line_fragment_iter_init(&iter, line);
                while (wp_line_next_fragment(&g_amiga_doc, para, line, &iter, &frag)) {
                    wp_run *run = wp_paragraph_run_get(para, (u16)frag.run_index);
                    const u8 *bytes;
                    u32 frag_len = frag.byte_end - frag.byte_start;
                    i32 frag_width_twips = 0;

                    /* The layout is rebuilt from the current runs before
                       any paint, so an out-of-range run index should be
                       impossible here -- but this used to dereference the
                       result unchecked, which turned any future
                       stale-layout regression into a wild read rather than
                       a visibly wrong glyph. Cheap insurance on the one
                       path that walks engine-supplied indices. */
                    /* A tab is never drawn: it moves x to its stop. */
                    if (frag.is_tab) {
                        x_px += amiga_twips_to_px_x(frag.tab_twips);
                        continue;
                    }
                    if (run == NULL) continue;
                    bytes = wp_strpool_get(&g_amiga_doc.strings, run->text);
                    if (bytes == NULL) continue;

                    if (!have_font || run->style != cached_style) {
                        const wp_char_style *cs = wp_document_cstyle_get(&g_amiga_doc, run->style);

                        if (cs != NULL) {
                            plat_font_metrics fm;

                            /* Clear `font` between the close and the open.
                               plat_font_open does NOT write *out when it
                               fails (WP_NOMEM), so the old code left `font`
                               pointing at the font it had just closed:
                               plat_font_metrics_get then read freed memory,
                               and the plat_font_close after the paint loop
                               freed the same block a second time. A double
                               free corrupts the allocator's own structures,
                               which on AmigaOS takes down whatever task
                               allocates next -- not necessarily this one.
                               (Observed: "«IPrefs» Program failed (error
                               #80000004)" while typing in RetroWP.) */
                            if (font != NULL) {
                                plat_font_close(font);
                                font = NULL;
                            }
                            have_font = WP_FALSE;
                            if (wp_cstyle_font_open(&g_amiga_doc, cs, &font) == WP_OK &&
                                plat_font_metrics_get(font, &fm) == WP_OK) {
                                own_ascent_tw = fm.ascent;
                                run_flags = cs->flags;
                                cached_style = run->style;
                                have_font = WP_TRUE;
                                /* The run's colour travels with its font:
                                   saved and written by RTF, never drawn
                                   until now. */
                                text_r = cs->color_r;
                                text_g = cs->color_g;
                                text_b = cs->color_b;
                            } else {
                                font = NULL; /* nothing valid to draw or free with */
                            }
                        }
                    }

                    if (frag_len == 0 || font == NULL) continue;

                    plat_measure_text(font, bytes + frag.byte_start, frag_len, &frag_width_twips);

                    if (!frag.is_space) {
                        /* The word held to its laid-out width (devout.h),
                           where screenline placed it. */
                        const wp_screen_word *sw = wp_screenline_word(&g_amiga_sl, &sl_k,
                                                                      frag.run_index, frag.byte_start);
                        i32 ink_tw = sw != NULL ? sw->ink_full : wp_dev_ink_twips(font, bytes + frag.byte_start, frag_len);
                        wp_dev_text_fit((plat_gc *)&gc, font, NULL, NULL,
                                        sw != NULL ? line_origin_px + amiga_twips_to_px_x(sw->screen_x) : x_px,
                                        text_y + amiga_twips_to_px_y(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                        amiga_twips_to_px_x(frag_width_twips), 0, ink_tw >= 0 ? amiga_twips_to_px_x(ink_tw) : 0,
                                        bytes + frag.byte_start, frag_len, text_r, text_g, text_b);
                    }

                    x_px += amiga_twips_to_px_x(frag_width_twips);
                    if (frag.is_space) x_px += amiga_twips_to_px_x(extra_twips);
                }

                /* T161: two independent defects in this one rect, both
                   shared verbatim with the Mac backend before T157 fixed
                   them there.

                   The COLUMN was never computed -- _mleft(obj) is the
                   object's hardcoded left edge, so while the guard picked
                   the right LINE, the caret sat at column 0 no matter
                   where the cursor actually was. It now comes from the
                   shared, host-tested wp_line_cursor_x_twips
                   (engine/src/justify.c), fed the same extra_twips the
                   fragment walk above used so a JUSTIFY line's stretched
                   gaps count identically in the caret and in the glyphs.

                   The VERTICAL ANCHOR was off by an ascent: y is the
                   line's TOP (the draw loop derives its baseline as
                   y + the ascent), but (y - ascent)..(y + 1) is the
                   span you want measured from a BASELINE, so the caret
                   was painted a full ascent above the line it marked.
                   Height now comes from the LINE's own height_twips
                   rather than a run's ascent, which was carried across
                   loop iterations from whichever run last opened a font,
                   so on an empty paragraph nothing in the fragment walk
                   ever set it and the caret would collapse to a stub.
                   Same choice platform/atari/app_shell.c makes (T162);
                   the Mac spans the line's ascent + 2. */
                if (is_cursor_para && li == cursor_line_index) {
                    i32 caret_x_px = line_origin_px + amiga_twips_to_px_x(
                        wp_screenline_x(&g_amiga_sl, wp_line_cursor_x_twips(&g_amiga_doc, para, line,
                                                (*wp_keymap_cursor(&g_ctx)).run,
                                                (*wp_keymap_cursor(&g_ctx)).offset,
                                                extra_twips)));
                    i32 caret_h_px = text_h_px;

                    if (caret_h_px < 1) caret_h_px = 1;
                    SetAPen(gc.rp, (UBYTE)gc.dri->dri_Pens[FILLPEN]);
                    RectFill(gc.rp, caret_x_px, (LONG)text_y,
                             caret_x_px + 1, (LONG)(text_y + caret_h_px - 1));
                }

                /* The selection, inverted over this line's selected
                   part (selspan.h), measured as the caret is so the
                   two agree to the pixel; after the caret, so a caret
                   inside it shows inverted rather than vanishing. */
                if (have_sel && wp_selspan_for_line(sel, si, pi, line, &sel_from, &sel_to)) {
                    i32 hx0 = line_origin_px + amiga_twips_to_px_x(
                        wp_screenline_x(&g_amiga_sl, wp_line_cursor_x_twips(&g_amiga_doc, para, line, sel_from.run, sel_from.offset, extra_twips)));
                    i32 hx1 = line_origin_px + amiga_twips_to_px_x(
                        wp_screenline_x(&g_amiga_sl, wp_line_cursor_x_twips(&g_amiga_doc, para, line, sel_to.run, sel_to.offset, extra_twips)));
                    i32 h_px = text_h_px;

                    if (hx1 > hx0 && h_px > 0) {
                        SetDrMd(gc.rp, COMPLEMENT);
                        RectFill(gc.rp, hx0, (LONG)text_y, hx1 - 1, (LONG)(text_y + h_px - 1));
                        SetDrMd(gc.rp, JAM1);
                    }
                }

            }
        }
    }

    if (font != NULL) plat_font_close(font);
    wp_screen_fonts_close(&g_amiga_sfonts);

    paint_status_line_amiga(&gc, obj, bar_h_px);
    return 0;
}

/* Where (x, y) in the editor object falls in the document: on the page
   canvas in page view, else in the plain view's lines. */
static wp_bool amiga_hit_pos(Object *obj, i32 x, i32 y, wp_pos *pos)
{
    if (g_ctx.page_view) {
        return wp_pagecanvas_hit(&g_ctx.canvas, &g_amiga_doc, x - _mleft(obj) + g_ctx.canvas.scroll_x,
                                 y - amiga_doc_top(obj) + g_ctx.canvas.scroll_y, pos);
    }
    return wp_viewport_hit_test(&g_ctx.view, &g_amiga_doc, g_content_width_twips,
                                x - (_mleft(obj) + WP_EDITOR_LEFT_MARGIN_PX),
                                y - amiga_doc_top(obj),
                                amiga_px_to_twips_x, amiga_twips_to_px_x, pos);
}

/* The mouse's selection state: the clicks counted toward a multi-click,
   and a drag's first unit. */
static ULONG g_click_secs = 0, g_click_micros = 0;
static i32 g_click_x = 0, g_click_y = 0;
static u8 g_click_count = 0;
static wp_bool g_sel_dragging = WP_FALSE;
static wp_selunit g_sel_unit = WP_SELUNIT_CHAR;
static wp_selection g_sel_first, g_sel_last;

/* A left click inside the editor object: the caret goes to the nearest
   character boundary (wp_viewport_hit_test, measured the way the caret
   is painted, so click and caret agree to the pixel); with Shift held
   it extends the selection there instead. */
static wp_bool amiga_click(Object *obj, struct IntuiMessage *imsg)
{
    wp_pos pos;
    i32 x = (i32)imsg->MouseX;
    i32 y = (i32)imsg->MouseY;

    if (!g_ctx.doc_loaded || g_help_active || g_content_width_twips <= 0) return WP_FALSE;
    if (x < _mleft(obj) || x > _mright(obj) || y < _mtop(obj) || y > _mbottom(obj)) return WP_FALSE;

    /* The ruler bar: a button runs its action as the menu would, and the
       document is relaid before the redraw the caller does; a press on
       the ruler starts a drag, which the release applies. */
    {
        wp_rulerbar rb;
        if (amiga_rulerbar(obj, &rb) && y < rb.y + wp_rulerbar_height(&rb)) {
            wp_rulerbar_hit hit;
            if (!wp_rulerbar_hit_test(&rb, x, y, &hit)) return WP_FALSE;
            if (hit.kind == (u8)WP_RULERBAR_BUTTON) invoke_action(hit.action);
            else if (hit.kind == (u8)WP_RULERBAR_RULER) {
                g_amiga_dragging = wp_rulerbar_drag_begin(&rb, &g_ctx, x, y, &g_amiga_drag);
                return WP_FALSE;   /* nothing changed yet: the release applies it */
            }
            amiga_relayout_after_edit();
            return WP_TRUE;
        }
    }

    if (!amiga_hit_pos(obj, x, y, &pos)) return WP_FALSE;
    if (imsg->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) {
        wp_keymap_click(&g_ctx, pos, WP_TRUE);   /* Shift+click extends (R4 5-5) */
        g_sel_dragging = WP_FALSE;
        return WP_TRUE;
    }

    /* Final Writer's clicks (R4 5-6): two a word with its space, three a
       sentence, four a paragraph; Intuition's DoubleClick() keeps the
       user's Input preferences, and the pointer must not have wandered. */
    if (g_click_count > 0 && g_click_count < 4 &&
        DoubleClick(g_click_secs, g_click_micros, imsg->Seconds, imsg->Micros) &&
        x - g_click_x <= 4 && g_click_x - x <= 4 && y - g_click_y <= 4 && g_click_y - y <= 4) {
        g_click_count++;
    } else {
        g_click_count = 1;
    }
    g_click_secs = imsg->Seconds;
    g_click_micros = imsg->Micros;
    g_click_x = x;
    g_click_y = y;

    switch (g_click_count) {
    case 2:  g_sel_unit = WP_SELUNIT_WORD_SPACE; break;
    case 3:  g_sel_unit = WP_SELUNIT_SENTENCE; break;
    case 4:  g_sel_unit = WP_SELUNIT_PARA; break;
    default: g_sel_unit = WP_SELUNIT_CHAR; break;
    }
    if (g_sel_unit == WP_SELUNIT_CHAR) {
        wp_keymap_click(&g_ctx, pos, WP_FALSE);
        g_sel_first.anchor = pos;
        g_sel_first.caret = pos;
    } else {
        g_sel_first = wp_selunit_at(&g_amiga_doc, pos, g_sel_unit);
        wp_keymap_set_selection(&g_ctx, g_sel_first.anchor, g_sel_first.caret);
    }
    g_sel_last = g_sel_first;
    g_sel_dragging = WP_TRUE;   /* a drag from here grows by the unit (R4 5-6) */
    return WP_TRUE;
}

/* The button held and the pointer moved: the selection from where the
   press began to here, by the unit the press chose. WP_TRUE when it
   changed. */
static wp_bool amiga_drag_select(Object *obj, i32 x, i32 y)
{
    wp_pos pos;
    wp_selection s;

    if (!g_ctx.doc_loaded || g_help_active) return WP_FALSE;
    if (!amiga_hit_pos(obj, x, y, &pos)) return WP_FALSE;
    if (g_sel_unit == WP_SELUNIT_CHAR) {
        s.anchor = g_sel_first.anchor;
        s.caret = pos;
    } else {
        s = wp_selunit_extend(g_sel_first, wp_selunit_at(&g_amiga_doc, pos, g_sel_unit));
    }
    if (wp_pos_compare(s.anchor, g_sel_last.anchor) == 0 && wp_pos_compare(s.caret, g_sel_last.caret) == 0) {
        return WP_FALSE;
    }
    g_sel_last = s;
    wp_keymap_set_selection(&g_ctx, s.anchor, s.caret);
    return WP_TRUE;
}

static void amiga_update_bars(void);

/* The script keyboard's chords (keymap.h): Alt+Right Shift for the
   chosen script, Alt+Left Shift for Latin, MS-DOS's KEYB GK and RU
   chords -- the Amiga has no Greek or Russian keymap of its own to
   borrow them from. The shift and Alt keys
   arrive as raw keys of their own (0x60 Left Shift, 0x61 Right Shift,
   0x64/0x65 Alt; IECODE_UP_PREFIX on release), so the state is the
   qualifier with the key itself applied. WP_TRUE when it switched. */
static wp_bool amiga_kbd_chord(const struct IntuiMessage *imsg)
{
    static u8 last = 0;
    UWORD q = imsg->Qualifier;
    UWORD code = (UWORD)(imsg->Code & ~IECODE_UP_PREFIX);
    wp_bool up = (wp_bool)((imsg->Code & IECODE_UP_PREFIX) != 0);
    u8 now = (u8)(((q & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) ? WP_CHORD_ALT : 0) |
                  ((q & IEQUALIFIER_LSHIFT) ? WP_CHORD_LSHIFT : 0) |
                  ((q & IEQUALIFIER_RSHIFT) ? WP_CHORD_RSHIFT : 0));
    u8 bit = 0;
    int to;

    if (code == 0x60) bit = (u8)WP_CHORD_LSHIFT;
    else if (code == 0x61) bit = (u8)WP_CHORD_RSHIFT;
    else if (code == 0x64 || code == 0x65) bit = (u8)WP_CHORD_ALT;
    if (bit == 0) {
        last = now;     /* any other key: just the state it came with */
        return WP_FALSE;
    }
    now = up ? (u8)(now & ~bit) : (u8)(now | bit);
    to = wp_keymap_kbd_chord(&last, now);
    if ((to == WP_CHORD_TO_SCRIPT && !g_ctx.kbd.on) ||
        (to == WP_CHORD_TO_LATIN && g_ctx.kbd.on)) {
        invoke_action(WP_ACT_TOOLS_KBD_SWITCH);
        return WP_TRUE;
    }
    return WP_FALSE;
}

static ULONG editor_handleevent(struct IClass *cl, Object *obj, struct MUIP_HandleEvent *msg)
{
    wp_key_event ev;
    wp_bool quit;

    WP_UNUSED(cl);
    if (msg->imsg == NULL) return 0;
    if (msg->imsg->Class == IDCMP_MOUSEMOVE && g_sel_dragging && !g_amiga_dragging) {
        /* let go outside the window: no SELECTUP came, so stop here */
        if (!(msg->imsg->Qualifier & IEQUALIFIER_LEFTBUTTON)) {
            g_sel_dragging = WP_FALSE;
            return 0;
        }
        if (amiga_drag_select(obj, (i32)msg->imsg->MouseX, (i32)msg->imsg->MouseY)) {
            MUI_Redraw(obj, MADF_DRAWOBJECT);
        }
        return MUI_EventHandlerRC_Eat;
    }
    if (msg->imsg->Class == IDCMP_MOUSEBUTTONS && g_sel_dragging &&
        (msg->imsg->Code == SELECTUP || msg->imsg->Code == MENUDOWN)) {
        g_sel_dragging = WP_FALSE;
        return 0;
    }
    if (msg->imsg->Class == IDCMP_MOUSEMOVE) {
        wp_rulerbar rb;
        if (!g_amiga_dragging || !amiga_rulerbar(obj, &rb)) return 0;
        if (wp_rulerbar_drag_move(&rb, &g_amiga_drag, (i32)msg->imsg->MouseX, (i32)msg->imsg->MouseY)) {
            g_amiga_drag_paint = WP_TRUE;
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        }
        return MUI_EventHandlerRC_Eat;
    }
    if (msg->imsg->Class == IDCMP_MOUSEBUTTONS && g_amiga_dragging &&
        (msg->imsg->Code == SELECTUP || msg->imsg->Code == MENUDOWN)) {
        g_amiga_dragging = WP_FALSE;
        if (msg->imsg->Code == SELECTUP) (void)wp_rulerbar_drag_end(&g_ctx, &g_amiga_drag);
        amiga_relayout_after_edit();
        MUI_Redraw(obj, MADF_DRAWOBJECT);
        return MUI_EventHandlerRC_Eat;
    }
    if (msg->imsg->Class == IDCMP_MOUSEBUTTONS) {
        if (msg->imsg->Code == SELECTDOWN && amiga_click(obj, msg->imsg)) {
            MUI_Redraw(obj, MADF_DRAWOBJECT);
            return MUI_EventHandlerRC_Eat;
        }
        return 0;
    }
    if (msg->imsg->Class != IDCMP_RAWKEY) return 0;

    if (amiga_kbd_chord(msg->imsg)) {
        MUI_Redraw(obj, MADF_DRAWOBJECT);
        return MUI_EventHandlerRC_Eat;
    }
    translate_rawkey(msg->imsg, &ev);
    quit = amiga_dispatch_key(ev);
    amiga_relayout_after_edit();
    MUI_Redraw(obj, MADF_DRAWOBJECT);
    amiga_update_bars();   /* where the key's paint left the view */
    if (quit) {
        DoMethod(_app(obj), MUIM_Application_ReturnID, (LONG)MUIV_Application_ReturnID_Quit);
    }

    /* Real, empirically-found bug (M9 Phase 6): returning a plain 0 here
       means "this event was not consumed" (MUI's own documented
       MUIM_HandleEvent contract, libraries/mui.h's own comment on
       MUI_EventHandlerRC_Eat -- "stop MUI from calling other
       handlers"), which was letting Escape keep propagating past this
       class to whatever handles it next -- and something further along
       that chain was treating an unconsumed Escape as equivalent to a
       close-gadget click, closing the whole window (confirmed by
       instrumenting this function directly: the raw key WAS reaching
       here, amiga_dispatch_key correctly returned WP_FALSE for it via
       vi-mode's own Escape-is-harmless-in-Normal-mode behavior, yet the
       window still closed). This wasn't Phase 6-specific -- any bare
       Escape press would have hit it since Phase 2 -- it just had never
       been pressed during this project's own interactive verification
       until the help pager's own close key made that unavoidable. Every
       raw key this app receives is meant to be fully handled by it, so
       this always eats the event now, never falling through to
       whatever default handling caused the spurious close. */
    return MUI_EventHandlerRC_Eat;
}

static WP_DISPATCHER(wp_editor_dispatch)
{
    switch (msg->MethodID) {
    case OM_NEW:           return editor_new(cl, obj, (struct opSet *)msg);
    case MUIM_Setup:       return editor_setup(cl, obj, msg);
    case MUIM_Cleanup:     return editor_cleanup(cl, obj, msg);
    case MUIM_AskMinMax:   return editor_askminmax(cl, obj, (struct MUIP_AskMinMax *)msg);
    case MUIM_Draw:        return editor_draw(cl, obj, (struct MUIP_Draw *)msg);
    case MUIM_HandleEvent: return editor_handleevent(cl, obj, (struct MUIP_HandleEvent *)msg);
    default: break;
    }
    return DoSuperMethodA(cl, obj, msg);
}

/* -- Menu construction: folds g_wp_actions[] grouped by .group over a
   Menustrip/Menu/Menuitem hierarchy, per the M9 plan's architecture
   table and actions.h's own anticipated design. Children are attached
   dynamically via OM_ADDMEMBER (doc/MUI_Group.doc's documented "add/
   remove children at will" mechanism), since the action count per group
   isn't known at compile time as a literal nested tag list. Each item's
   MUIA_Menuitem_Trigger is wired to MUIM_Application_ReturnID with a
   per-action numeric ID (WP_RETURNID_ACTION_BASE + id) -- the SAME
   verified real pattern doc/MUI_Application.doc's own
   MUIA_Application_Iconified example uses for custom notification IDs,
   checked against in the main loop below. */

#define WP_RETURNID_ACTION_BASE 1000

/* The scroll bars beside and below the editor, MUI Scrollbars: moving
   one (its arrows, its knob, the space either side) notifies the
   application with one of these IDs and the main loop scrolls the view
   to the bar's MUIA_Prop_First. The vertical bar counts display lines
   in the normal view and canvas pixels in page view; the horizontal one
   canvas pixels in page view, and is full in the normal view, whose
   lines wrap to the window. After every pass the loop sets the bars to
   where the view is (amiga_update_bars) WITHOUT notification, or
   following the caret would read as a scroll by hand. The key handler
   sets them too, after its paint: set only from the loop, a key's bar
   lagged one keystroke behind. Each follows the caret first, as the
   paint does (the layouts are current: amiga_relayout_after_edit), so
   whichever runs first, the other finds nothing to move. Draw itself
   sets nothing outside its own object. */
#define WP_RETURNID_VBAR 900
#define WP_RETURNID_HBAR 901

static Object *g_vbar, *g_hbar;
static LONG    g_vbar_set[4] = { -1, -1, -1, -1 };   /* entries, visible, first, delta */
static LONG    g_hbar_set[4] = { -1, -1, -1, -1 };

static void amiga_set_bar(Object *bar, LONG *was, LONG entries, LONG visible, LONG first, LONG delta)
{
    if (bar == NULL) return;
    if (visible < 1) visible = 1;
    if (entries < visible) entries = visible;
    if (first > entries - visible) first = entries - visible;
    if (first < 0) first = 0;
    if (delta < 1) delta = 1;
    if (was[0] == entries && was[1] == visible && was[2] == first && was[3] == delta) return;
    SetAttrs(bar, MUIA_NoNotify, TRUE,
             MUIA_Prop_Entries, entries, MUIA_Prop_Visible, visible,
             MUIA_Prop_First, first, MUIA_Prop_DeltaFactor, delta, TAG_DONE);
    was[0] = entries; was[1] = visible; was[2] = first; was[3] = delta;
}

static void amiga_update_bars(void)
{
    if (!g_ctx.doc_loaded || g_help_active) {
        amiga_set_bar(g_vbar, g_vbar_set, 1, 1, 0, 1);
        amiga_set_bar(g_hbar, g_hbar_set, 1, 1, 0, 1);
    } else if (g_ctx.page_view) {
        wp_pagecanvas *c = &g_ctx.canvas;
        LONG line = (LONG)amiga_font_line_height_px(WP_AMIGA_STATUSLINE_SIZE_TWIPS);
        if (c->view_h > 0) {   /* the first paint has sized the view */
            (void)wp_pagecanvas_update(c, &g_amiga_doc, c->view_w, c->view_h);
            if (!g_ctx.view.manual) (void)wp_pagecanvas_follow(c, &g_amiga_doc, wp_keymap_cursor(&g_ctx));
        }
        amiga_set_bar(g_vbar, g_vbar_set, c->canvas_h, c->view_h, c->scroll_y, line);
        amiga_set_bar(g_hbar, g_hbar_set, c->canvas_w, c->view_w, c->scroll_x, line);
    } else {
        LONG page;
        if (g_ctx.view.view_h_px > 0) wp_viewport_follow_cursor(&g_ctx.view, &g_amiga_doc, wp_keymap_cursor(&g_ctx));
        page = (LONG)wp_viewport_page_lines(&g_ctx.view, &g_amiga_doc);
        amiga_set_bar(g_vbar, g_vbar_set, (LONG)wp_viewport_max_top(&g_ctx.view, &g_amiga_doc) + page,
                      page, (LONG)g_ctx.view.top_line, 1);
        amiga_set_bar(g_hbar, g_hbar_set, 1, 1, 0, 1);
    }
}

/* A bar moved by hand: the view goes where it says, and stays there
   until the next keystroke (viewport.h). WP_FALSE when it is already
   there -- the notification of a set this loop made itself. */
static wp_bool amiga_bar_moved(Object *bar)
{
    LONG first = 0;

    if (bar == NULL || !g_ctx.doc_loaded || g_help_active) return WP_FALSE;
    get(bar, MUIA_Prop_First, &first);
    if (g_ctx.page_view) {
        wp_pagecanvas *c = &g_ctx.canvas;
        if (bar == g_vbar) {
            if (first == c->scroll_y) return WP_FALSE;
            wp_pagecanvas_scroll_to(c, c->scroll_x, (i32)first);
        } else {
            if (first == c->scroll_x) return WP_FALSE;
            wp_pagecanvas_scroll_to(c, (i32)first, c->scroll_y);
        }
        g_ctx.view.manual = WP_TRUE;
        return WP_TRUE;
    }
    if (bar != g_vbar || (u32)first == g_ctx.view.top_line) return WP_FALSE;
    wp_viewport_scroll_to(&g_ctx.view, &g_amiga_doc, (u32)first);
    return WP_TRUE;
}

static const char *group_title(wp_menu_group group)
{
    switch (group) {
    case WP_MENU_FILE:   return "Project";
    case WP_MENU_EDIT:   return "Edit";
    case WP_MENU_VIEW:   return "View";
    case WP_MENU_FORMAT: return "Format";
    case WP_MENU_TOOLS:  return "Tools";
    case WP_MENU_HELP:   return "Help";
    default: return NULL;
    }
}

/* MUI does not copy the strings handed to it. MUIA_Menuitem_Shortcut is
   an [I..] attribute and MUI_Menuitem.doc is explicit that the buffer
   "must remain valid throughout the object's life time"
   (MUIA_Menuitem_CopyStrings defaults to FALSE). The menustrip is only
   realized into a real menu when the window opens -- long after
   build_menustrip() has returned -- so the `char shortcut[2]` this used
   to declare INSIDE the item loop was a dangling pointer into a dead
   stack frame by the time MUI read it, and every shortcut-bearing item
   was handed the very same address. Titles were never affected (those
   are string literals in actions.c), which is why this surfaced as
   wrong or blank Amiga-key glyphs rather than as a crash, and why the
   menu strip passing a visual check on its top-level titles never
   caught it. Process-lifetime storage, one slot per action, indexed by
   action id -- safe because test_actions_table_row_order_matches_enum
   now pins .id to its table row. */
static char g_menu_shortcut[WP_ACT_COUNT][2];

/* Fills this action's own slot and returns the pointer MUI will hold, or
   NULL for "no accelerator". Factored out of build_menustrip purely so
   wp_amiga_menu_selfcheck below can exercise the exact same code path
   and check the exact property that broke: that the returned pointer
   is process-lifetime storage unique to this action, not a shared
   (and, before the fix, already-dead) buffer. */
static const char *menu_shortcut_for(const wp_action *act)
{
    char *slot = g_menu_shortcut[act->id];
    u8 letter;

    /* Final Writer's own Right-Amiga keys when it is the layout; the
       registry's Ctrl letters otherwise. */
    if (!wp_keymap_menu_letter((wp_keymap_id)g_ctx.keymap_id, (u8)act->id, &letter)) {
        letter = wp_menu_accel_letter(act->shortcut_ascii);
    }
    slot[0] = (char)letter;
    slot[1] = '\0';
    return (slot[0] != '\0') ? slot : (const char *)0;
}


/* -- CI liveness hook (T158) ------------------------------------------
   ci_amiga_matrix.sh used to boot only AMISMOKE, a headless selfcheck
   binary that never opens a MUI Application/Window at all. That is not
   a theoretical gap: it passed 3/3 across three Kickstarts while this
   very app crashed on ~17 of 18 boots with zero user input (T151, a
   stack overflow during the first paint). Selfchecks cannot prove an
   app runs.

   So CI now boots the REAL app, and needs a host-visible "I got up"
   signal. Both paths are gated on a trigger file the CI script copies
   in beforehand, mirroring the fixture's own S/Startup-Sequence
   convention ("IF EXISTS SYS:RETROWP", "IF EXISTS SYS:AMISMOKE") --
   a normal interactive run never has it, so this is a no-op then and
   leaves nothing behind on a real user's disk.

   The sentinel is written AFTER the window is confirmed open, which is
   after MUI has run this app's own Setup/AskMinMax/Draw methods -- so
   it genuinely attests that the whole startup path completed, which is
   exactly the path T151 was dying in. The app then keeps running
   normally rather than quitting, so a crash that happens LATER still
   shows up in the emulator's own illegal-instruction count, which the
   CI script checks separately. */
#define WP_AMIGA_CI_TRIGGER  "SYS:RETROWP_CI"
#define WP_AMIGA_CI_ALIVE    "SYS:retrowp_ci_alive"

static wp_bool amiga_ci_mode(void)
{
    plat_file *f;

    if (plat_file_open(WP_AMIGA_CI_TRIGGER, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    plat_file_close(f);
    return WP_TRUE;
}

static void amiga_ci_write_alive(void)
{
    plat_file *f;

    if (plat_file_open(WP_AMIGA_CI_ALIVE, PLAT_FILE_WRITE, &f) != WP_OK) return;
    plat_file_write(f, (const u8 *)"alive\n", 6);
    {   /* what the document holds, for the gates (cisummary.h) */
        char sum[96];
        u32 n = wp_ci_doc_summary(&g_amiga_doc, sum, (u32)sizeof(sum));
        plat_file_write(f, (const u8 *)sum, n);
    }
    plat_file_close(f);
}

static Object *build_menustrip(void)
{
    static const wp_menu_group groups[] = {
        WP_MENU_FILE, WP_MENU_EDIT, WP_MENU_VIEW, WP_MENU_FORMAT, WP_MENU_TOOLS, WP_MENU_HELP
    };
    Object *strip;
    u32 gi, ai;

    strip = MenustripObject, End;
    if (strip == NULL) return NULL;

    for (gi = 0; gi < (u32)(sizeof(groups) / sizeof(groups[0])); gi++) {
        Object *menu;
        wp_bool any = WP_FALSE;

        menu = MenuObjectT((CONST_STRPTR)group_title(groups[gi])), End;
        if (menu == NULL) continue;

        for (ai = 0; ai < (u32)WP_ACT_COUNT; ai++) {
            const wp_action *act = wp_action_menu_order(ai);
            Object *item;
            const char *shortcut;

            if (act->group != groups[gi]) continue;

            /* Shared rule via a shared helper, not a local copy: this
               used to reduce to shortcut_ascii + 0x40 applied
               unconditionally, right for 0x01..0x1A ('A'..'Z') but
               turning WP_ACT_FORMAT_SIZE's 0x1D into ']'. Mac had its
               own separate copy of the same decision and got it wrong
               differently (never derived an accelerator at all), so both
               now call platform/common/menucheck.h's one function. */
            shortcut = menu_shortcut_for(act);

            item = MenuitemObject,
                MUIA_Menuitem_Title, (IPTR)act->label_utf8,
                MUIA_Menuitem_Shortcut, (IPTR)shortcut,
                End;
            if (item == NULL) continue;

            DoMethod(item, MUIM_Notify, MUIA_Menuitem_Trigger, MUIV_EveryTime,
                     MUIV_Notify_Application, 2, MUIM_Application_ReturnID,
                     (LONG)(WP_RETURNID_ACTION_BASE + act->id));
            DoMethod(menu, OM_ADDMEMBER, item);
            any = WP_TRUE;
        }

        if (any) {
            DoMethod(strip, OM_ADDMEMBER, menu);
        } else {
            MUI_DisposeObject(menu);
        }
    }

    return strip;
}

/* -- plat_dialog_choice (platform.h): dialog_amiga.c's real content
   lives here rather than a separate file, since it needs direct access
   to the Application/Window objects app_shell.c already owns (g_app/
   g_win) -- MUI_Request's multi-gadget form ("Yes|No|Cancel"-style,
   documented in doc/muimaster.doc's MUI_Request entry) is a real,
   existing primitive for exactly this "choose one of N" shape, no new
   dialog class needed. Gadget-index-to-out_index mapping (whether the
   FIRST listed option returns 1 or the LAST does) is verified on-target
   under amiberry -- see docs/amiga-platform.md. */
wp_status plat_dialog_choice(plat_window *parent,
                              const u8 *title_utf8, u32 title_len,
                              const u8 * const *option_labels_utf8,
                              const u32 *option_label_lens,
                              u32 option_count, u32 default_index,
                              wp_bool *out_cancelled, u32 *out_index)
{
    char gadgets[256];
    char body[256];
    u32 i, pos, n;
    u32 caller_cancel = option_count;     /* none */
    LONG result;

    WP_UNUSED(parent);
    WP_UNUSED(default_index);

    /* platform.h's Cancel rule: a caller's own "Cancel" is the way out,
       so it becomes the one this requester adds on the right, not a
       second one beside it. */
    if (option_count > 1) {
        for (i = 0; i < option_count; i++) {
            if (option_label_lens[i] == 6u && memcmp(option_labels_utf8[i], "Cancel", 6) == 0) {
                caller_cancel = i;
                break;
            }
        }
    }

    pos = 0;
    for (i = 0; i < option_count; i++) {
        if (i == caller_cancel) continue;
        n = option_label_lens[i];
        if (pos > 0 && pos < sizeof(gadgets) - 1) gadgets[pos++] = '|';
        if (pos + n > sizeof(gadgets) - 1) n = (u32)sizeof(gadgets) - 1 - pos;
        memcpy(gadgets + pos, option_labels_utf8[i], n);
        pos += n;
    }
    /* MUI_Request numbers its gadgets 1, 2, ... from the left and gives the
       RIGHTMOST 0, its cancel answer -- so a choice needs a Cancel of its
       own on the right, or its last option can never be picked: Page
       Setup's "Margins..." read as a cancel, and a mouse user had no way
       out of it but a size. A message (one option) keeps its lone OK. */
    if (option_count > 1 && pos + 7 < sizeof(gadgets)) {
        memcpy(gadgets + pos, "|Cancel", 7);
        pos += 7;
    }
    gadgets[pos] = '\0';

    /* The message is the requester's BODY, under the program's name, as an
       Amiga requester has it. It used to be the window title over an empty
       body, which MUI drew as a requester a few pixels wide with nothing in
       it -- every message RetroWP showed on the Amiga, seen on a MiSTer
       Minimig. The body is a format string, so a '%' is doubled. */
    for (i = 0, pos = 0; i < title_len && pos < sizeof(body) - 2; i++) {
        if (title_utf8[i] == '%') body[pos++] = '%';
        body[pos++] = (char)title_utf8[i];
    }
    body[pos] = '\0';

    result = MUI_Request(g_app, g_win, 0, (CONST_STRPTR)WP_APP_NAME,
                          (CONST_STRPTR)gadgets, (CONST_STRPTR)body);
    if (result <= 0) {
        if (out_cancelled) *out_cancelled = WP_TRUE;
        return WP_OK;
    }
    if (out_cancelled) *out_cancelled = WP_FALSE;
    if (out_index) {
        *out_index = (u32)(result - 1);
        if (*out_index >= caller_cancel) (*out_index)++;   /* past the caller's Cancel */
    }
    return WP_OK;
}

/* -- plat_dialog_form (platform.h): a MUI window ----------------------
   The fields in a two-column group -- a label, then a String gadget for
   text or a Cycle gadget for a choice, MUI's own -- with OK and Cancel
   under them, run modally: the main window asleep while it is up, the
   loop asking only for this window's two answers (its close gadget is
   Cancel). Built fresh each time and disposed after, as MUI_Request is. */
#define WP_RETURNID_FORM_OK     902
#define WP_RETURNID_FORM_CANCEL 903
#define WP_FORM_MAX_OPTIONS     16

wp_status plat_dialog_form(plat_window *parent,
                            const u8 *title_utf8, u32 title_len,
                            plat_form_field *fields, u32 count,
                            wp_bool *out_cancelled)
{
    static char title[64];
    static STRPTR entries[PLAT_FORM_MAX_FIELDS][WP_FORM_MAX_OPTIONS + 1];
    Object *gadget[PLAT_FORM_MAX_FIELDS];
    Object *win, *col, *ok, *cancel;
    ULONG sigs = 0;
    LONG id = 0;
    u32 i, k, n;

    WP_UNUSED(parent);
    if (count == 0 || count > PLAT_FORM_MAX_FIELDS || fields == NULL) return WP_RANGE;
    n = title_len < sizeof(title) - 1 ? title_len : (u32)sizeof(title) - 1;
    memcpy(title, title_utf8, n);
    title[n] = '\0';

    col = ColGroup(2), End;
    if (col == NULL) return WP_NOMEM;
    for (i = 0; i < count; i++) {
        const char *l = fields[i].label != NULL ? fields[i].label : "";
        DoMethod(col, OM_ADDMEMBER, Label2(l));
        if (fields[i].kind == PLAT_FORM_CHOICE) {
            u32 m = fields[i].option_count < WP_FORM_MAX_OPTIONS ? fields[i].option_count : WP_FORM_MAX_OPTIONS;
            for (k = 0; k < m; k++) entries[i][k] = (STRPTR)fields[i].options[k];
            entries[i][m] = NULL;
            gadget[i] = CycleObject,
                MUIA_Cycle_Entries, (IPTR)entries[i],
                MUIA_Cycle_Active,  (IPTR)(fields[i].index < m ? fields[i].index : 0),
            End;
        } else {
            gadget[i] = StringObject,
                StringFrame,
                MUIA_String_MaxLen,   (IPTR)(PLAT_FORM_TEXT_MAX + 1),
                MUIA_String_Contents, (IPTR)(fields[i].text != NULL ? fields[i].text : ""),
            End;
        }
        if (gadget[i] == NULL) {
            MUI_DisposeObject(col);
            return WP_NOMEM;
        }
        DoMethod(col, OM_ADDMEMBER, gadget[i]);
    }
    win = WindowObject,
        MUIA_Window_Title, (IPTR)title,
        MUIA_Window_ID,    MAKE_ID('R','W','P','S'),
        WindowContents, VGroup,
            Child, col,
            Child, HGroup,
                Child, ok = SimpleButton("_OK"),
                Child, HSpace(0),
                Child, cancel = SimpleButton("_Cancel"),
            End,
        End,
    End;
    if (win == NULL) return WP_NOMEM;           /* MUI disposed the children */

    DoMethod(g_app, OM_ADDMEMBER, win);
    DoMethod(ok, MUIM_Notify, MUIA_Pressed, FALSE, g_app, 2, MUIM_Application_ReturnID, (LONG)WP_RETURNID_FORM_OK);
    DoMethod(cancel, MUIM_Notify, MUIA_Pressed, FALSE, g_app, 2, MUIM_Application_ReturnID, (LONG)WP_RETURNID_FORM_CANCEL);
    DoMethod(win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, g_app, 2, MUIM_Application_ReturnID, (LONG)WP_RETURNID_FORM_CANCEL);
    for (i = 0; i < count; i++) {                /* Return in a text field is OK */
        if (fields[i].kind == PLAT_FORM_TEXT) {
            DoMethod(gadget[i], MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime,
                     g_app, 2, MUIM_Application_ReturnID, (LONG)WP_RETURNID_FORM_OK);
        }
    }
    set(g_win, MUIA_Window_Sleep, TRUE);
    set(win, MUIA_Window_Open, TRUE);
    for (i = 0; i < count; i++) {
        if (fields[i].kind == PLAT_FORM_TEXT) {
            set(win, MUIA_Window_ActiveObject, (IPTR)gadget[i]);
            break;
        }
    }

    for (;;) {
        id = (LONG)DoMethod(g_app, MUIM_Application_NewInput, &sigs);
        if (id == WP_RETURNID_FORM_OK || id == WP_RETURNID_FORM_CANCEL) break;
        if (sigs) sigs = Wait(sigs);
    }

    if (id == WP_RETURNID_FORM_OK) {
        for (i = 0; i < count; i++) {
            IPTR v = 0;
            if (fields[i].kind == PLAT_FORM_CHOICE) {
                get(gadget[i], MUIA_Cycle_Active, &v);
                if ((u32)v < fields[i].option_count) fields[i].index = (u32)v;
            } else if (fields[i].text != NULL && fields[i].text_cap > 0) {
                const char *t;
                get(gadget[i], MUIA_String_Contents, &v);
                t = (const char *)v;
                if (t == NULL) t = "";
                n = (u32)strlen(t);
                if (n > PLAT_FORM_TEXT_MAX) n = PLAT_FORM_TEXT_MAX;
                if (n > fields[i].text_cap - 1) n = fields[i].text_cap - 1;
                memcpy(fields[i].text, t, n);
                fields[i].text[n] = '\0';
            }
        }
    }
    set(win, MUIA_Window_Open, FALSE);
    DoMethod(g_app, OM_REMMEMBER, win);
    MUI_DisposeObject(win);
    set(g_win, MUIA_Window_Sleep, FALSE);
    *out_cancelled = (wp_bool)(id != WP_RETURNID_FORM_OK);
    return WP_OK;
}

/* -- Application/Window construction + event loop -------------------- */

/* M10: PROGDIR: is a standard, always-available AmigaDOS assign (the
   directory the program launched from) -- no dependency on a full
   ENV:/Preferences tree, which docs/amiga-platform.md already notes
   this fixture's own WB install doesn't fully have working (icon.library
   etc.). See docs/keymaps.md. */
#define WP_AMIGA_CONFIG_PATH "PROGDIR:RetroWP.cfg"
/* The recovery file (recovery.h), beside the config: what autosave
   writes, and what the next start offers after a crash or a reset. */
#define WP_AMIGA_RECOVERY_PATH "PROGDIR:RetroWP.rec"

/* Autosave's alarm clock (autosave.h): one timer.device request, sent
   only while a copy is owed, whose signal joins the main loop's Wait.
   Without it an idle RetroWP would never look -- MUI wakes the loop for
   input, not for time. All NULL if timer.device would not open: then
   autosave still runs, at the next input. */
static struct MsgPort     *g_as_port = NULL;
static struct timerequest *g_as_req = NULL;
static BOOL                g_as_busy = FALSE;

static void amiga_alarm_open(void)
{
    g_as_port = CreateMsgPort();
    if (g_as_port == NULL) return;
    g_as_req = (struct timerequest *)CreateIORequest(g_as_port, sizeof(struct timerequest));
    if (g_as_req != NULL &&
        OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)g_as_req, 0) == 0) {
        return;
    }
    if (g_as_req != NULL) DeleteIORequest((struct IORequest *)g_as_req);
    g_as_req = NULL;
    DeleteMsgPort(g_as_port);
    g_as_port = NULL;
}

static ULONG amiga_alarm_signal(void)
{
    return g_as_req != NULL ? (1UL << g_as_port->mp_SigBit) : 0UL;
}

/* Rings in `ms`. One already set is left alone: autosave's deadline only
   ever moves later, so the worst it does is ring early and be set again. */
static void amiga_alarm_set(u32 ms)
{
    if (g_as_req == NULL || g_as_busy || ms == 0) return;
    g_as_req->tr_node.io_Command = TR_ADDREQUEST;
    g_as_req->tr_time.tv_secs = ms / 1000u;
    g_as_req->tr_time.tv_micro = (ms % 1000u) * 1000u;
    SendIO((struct IORequest *)g_as_req);
    g_as_busy = TRUE;
}

static void amiga_alarm_reap(void)
{
    if (g_as_busy && CheckIO((struct IORequest *)g_as_req) != NULL) {
        WaitIO((struct IORequest *)g_as_req);
        g_as_busy = FALSE;
    }
}

static void amiga_alarm_close(void)
{
    if (g_as_req == NULL) return;
    if (g_as_busy) {
        AbortIO((struct IORequest *)g_as_req);
        WaitIO((struct IORequest *)g_as_req);
        g_as_busy = FALSE;
    }
    CloseDevice((struct IORequest *)g_as_req);
    DeleteIORequest((struct IORequest *)g_as_req);
    DeleteMsgPort(g_as_port);
    g_as_req = NULL;
    g_as_port = NULL;
}

void app_shell_run(void)
{
    Object *menustrip;
    ULONG open;
    wp_config cfg;

    if (!open_libraries()) { close_libraries(); return; }

    /* M10: read once at startup, fixed for the process lifetime. With no
       keymap= line the Amiga starts in Final Writer's keys, its own
       platform's word processor (docs/keymaps-native.md); keymap= still
       chooses any layout. */
    wp_config_load(WP_AMIGA_CONFIG_PATH, &cfg);
    if (!cfg.keymap_set) cfg.keymap_id = (u8)WP_KEYMAP_FINALWRITER;
    wp_app_ctx_init(&g_ctx, (wp_keymap_id)cfg.keymap_id, &g_amiga_doc, &g_amiga_journal);
    g_ctx.ensure_offload = ensure_offload; /* ODT/PDF in the shared file flow */
    g_ctx.clipart_dir = "PROGDIR:CLIPART/";   /* the bundled clipart, beside the program */
    g_ctx.pick_path = amiga_pick_path;   /* Mail Merge asks for its data file so */
    /* Page view (pagecanvas.h): this screen's conversions at 100%, and
       the View menu's settings from the config file, kept there. */
    g_ctx.canvas.x_px = amiga_twips_to_px_x;
    g_ctx.canvas.y_px = amiga_twips_to_px_y;
    g_ctx.canvas.x_tw = amiga_px_to_twips_x;
    g_ctx.canvas.y_tw = amiga_px_to_twips_y;
    g_ctx.page_view_able = WP_TRUE;
    g_ctx.config_path = WP_AMIGA_CONFIG_PATH;
    /* Settings (settings.h): the writer's, over this machine's own. */
    g_ctx.recovery_default = WP_AMIGA_RECOVERY_PATH;
    g_ctx.offload_default = WP_AMIGA_OFFLOAD_ENDPOINT;
    g_ctx.machine_default = "AMIGA";
    g_ctx.clipart_default = "PROGDIR:CLIPART/";
    g_ctx.cjk_font_default = "PROGDIR:WPCJK.FNT";   /* retroplat wideglyph.h */
    g_ctx.kana_dict_default = "PROGDIR:WPSKK.DIC";  /* kanadict.h */
    g_ctx.path_sep = '/';
    g_ctx.settings = cfg.settings;
    wp_settings_apply(&g_ctx);
    wp_config_view_apply(&cfg, &g_ctx);
    /* Measured as it will print (papermetrics.h): the Amiga's faces are
       sized in pixels, not points. */
    wp_pageview_metrics(cfg.paper_metrics != 0 ? WP_METRICS_PAPER : WP_METRICS_SCREEN);   /* pageview.h */
    g_ui_scale_setting = cfg.ui_scale;
    /* PRT:, through printer.device and the writer's Printer prefs, which
       take the Amiga's own ISO 8859-1. */
    g_ctx.printer_path = "PRT:";
    g_ctx.printer_codepage = 1252;
    g_ctx.printer_ready = amiga_printer_ready;
    /* printer.device's own command codes for bold, italic and underline;
       the Printer preferences turn them into the chosen printer's. No
       choice in RetroWP: Workbench made it. */
    g_ctx.printer_driver = WP_PRN_AMIGA;
    g_ctx.view.line_px = amiga_twips_to_px_y; /* the conversion editor_draw advances y with */
    load_sample_document();
    if (g_start_file != NULL && g_start_file[0] != '\0') {
        wp_image_sink sink;   /* its pictures to the cache, as File > Open does */
        wp_image_cache_sink(&sink, amiga_format_image_cache_path, &g_amiga_image_cache_counter);
        (void)wp_action_load_file(&g_ctx, g_start_file, &sink);
    }

    /* The help manual is parsed when Help opens (help_doc_ensure). */

    g_editor_class = MUI_CreateCustomClass(NULL, MUIC_Area, NULL,
                                            sizeof(struct wp_editor_data),
                                            (APTR)wp_editor_dispatch);
    if (g_editor_class == NULL) { close_libraries(); return; }

    /* Built before the Application exists (build_menustrip's per-item
       notification targets MUIV_Notify_Application, not a literal g_app
       pointer, so this ordering is safe) and passed in the INITIAL tag
       list below, not via a later set() -- MUIA_Application_Menustrip
       is documented [ISG], but empirically a post-creation SetAttrs on
       an already-open window did not make the menu strip populate
       (verified under amiberry, see docs/amiga-platform.md). */
    menustrip = build_menustrip();

    g_app = ApplicationObject,
        MUIA_Application_Title,       (IPTR)WP_APP_NAME,
        MUIA_Application_Version,     (IPTR)"$VER: " WP_APP_NAME " 0.9 (M9)",
        MUIA_Application_Copyright,   (IPTR)WP_APP_NAME " contributors",
        MUIA_Application_Author,      (IPTR)WP_APP_NAME " contributors",
        MUIA_Application_Description, (IPTR)"Portable word processor -- Amiga/MUI backend",
        MUIA_Application_Base,        (IPTR)"RETROWP",
        MUIA_Application_Menustrip,   (IPTR)menustrip,

        SubWindow, g_win = WindowObject,
            MUIA_Window_Title, (IPTR)WP_APP_NAME,
            MUIA_Window_ID,    MAKE_ID('R','W','P','1'),
            /* Real, empirically-found bug (M9 Phase 6, see
               editor_handleevent's own comment for how this was
               isolated): MUI's GLOBAL keyboard-hotkey system
               (independent of any per-object IDCMP_RAWKEY event
               handler -- see libraries/mui.h's own MUIKEY_ enum and
               the MUIA_Window_DisableKeys attribute) binds
               MUIKEY_WINDOW_CLOSE to Escape by default, closing the
               whole window before vi-mode ever gets a chance to treat
               Escape as "return to Normal mode". Disabled here -- and
               ONLY here, not the other MUIKEYF_ bits (Cut/Copy/Paste/
               Undo/Redo etc, which don't apply to this app's own
               custom Area class anyway, since it isn't a MUI text/
               string gadget) -- so Escape reaches this app's own
               dispatch instead. */
            MUIA_Window_DisableKeys, (IPTR)MUIKEYF_WINDOW_CLOSE,
            WindowContents, VGroup,
                MUIA_Group_Spacing, 0,
                Child, HGroup,
                    MUIA_Group_Spacing, 0,
                    Child, g_editor = NewObject(g_editor_class->mcc_Class, NULL, TAG_DONE),
                    Child, g_vbar = ScrollbarObject, End,
                End,
                Child, g_hbar = ScrollbarObject, MUIA_Group_Horiz, TRUE, End,
            End,
        End,
    End;

    if (g_app == NULL) {
        MUI_DeleteCustomClass(g_editor_class);
        close_libraries();
        return;
    }

    /* The close gadget is File > Quit by another name: it goes through
       the same action, so it asks about unsaved changes first. It used
       to return MUIV_Application_ReturnID_Quit and leave at once. */
    DoMethod(g_win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE,
             g_app, 2, MUIM_Application_ReturnID,
             (LONG)(WP_RETURNID_ACTION_BASE + WP_ACT_FILE_QUIT));

    DoMethod(g_vbar, MUIM_Notify, MUIA_Prop_First, MUIV_EveryTime,
             g_app, 2, MUIM_Application_ReturnID, (LONG)WP_RETURNID_VBAR);
    DoMethod(g_hbar, MUIM_Notify, MUIA_Prop_First, MUIV_EveryTime,
             g_app, 2, MUIM_Application_ReturnID, (LONG)WP_RETURNID_HBAR);

    set(g_win, MUIA_Window_Open, TRUE);
    get(g_win, MUIA_Window_Open, &open);

    if (open) {
        ULONG sigs = 0;
        LONG id;

        /* Window open means MUI has already run Setup/AskMinMax/Draw on
           this app's custom class -- the whole startup path CI needs to
           attest. See amiga_ci_mode's own comment. */
        if (amiga_ci_mode()) amiga_ci_write_alive();

        /* The last run ended with work unsaved -- a crash, a reset
           (recovery.h): offer it now the window is up. Recovering wins
           over a file named on the command line, which has already
           loaded; Use saved reopens the file the changes were to. */
        {
            wp_image_sink sink;
            char saved[WP_APP_PATH_MAX];
            wp_recovery_answer ans;

            wp_image_cache_sink(&sink, amiga_format_image_cache_path, &g_amiga_image_cache_counter);
            ans = wp_recovery_offer(&g_ctx, &sink, saved, (u32)sizeof(saved));
            if (ans == WP_RECOVERY_USE_SAVED && saved[0] != '\0' &&
                (g_start_file == NULL || g_start_file[0] == '\0')) {
                (void)wp_action_load_file(&g_ctx, saved, &sink);
            }
            if (ans != WP_RECOVERY_NONE) {
                amiga_relayout_after_edit();
                MUI_Redraw(g_editor, MADF_DRAWOBJECT);
            }
        }
        amiga_alarm_open();

        for (;;) {
            id = (LONG)DoMethod(g_app, MUIM_Application_NewInput, &sigs);
            /* ReturnID_Quit comes from this program's own key path once
               the writer has answered (quit_requested set), but also from
               outside it: ARexx QUIT on the RETROWP port and Commodities
               Exchange's Remove both send it, and used to end RetroWP
               without the unsaved-changes question. They ask now. */
            if (id == (LONG)MUIV_Application_ReturnID_Quit) {
                if (!g_ctx.quit_requested) wp_action_request_quit(&g_ctx);
                if (g_ctx.quit_requested) break;
                MUI_Redraw(g_editor, MADF_DRAWOBJECT);
                continue;
            }
            if ((id == WP_RETURNID_VBAR && amiga_bar_moved(g_vbar)) ||
                (id == WP_RETURNID_HBAR && amiga_bar_moved(g_hbar))) {
                MUI_Redraw(g_editor, MADF_DRAWOBJECT);
            }
            if (id >= WP_RETURNID_ACTION_BASE && id < WP_RETURNID_ACTION_BASE + WP_ACT_COUNT) {
                wp_action_id act_id = (wp_action_id)(id - WP_RETURNID_ACTION_BASE);

                /* The keyboard path hard-routes every key to the help
                   pager while it is open (see amiga_dispatch_key), but
                   this path never checked, so picking Bold/Size/Cut from
                   the menu while the help viewer was showing mutated the
                   document invisibly behind it. Quit still has to work,
                   or help becomes a trap with no menu way out. */
                if (g_help_active && act_id != WP_ACT_FILE_QUIT) {
                    /* swallowed on purpose while help is up */
                } else {
                    /* Was an inline copy of invoke_action()'s own
                       handler-or-backend branch. Two copies of one
                       policy means anything added to invoke_action --
                       an Atari-style sync_format_check, say -- would
                       silently not apply to menu picks. Call it. */
                    invoke_action(act_id);
                    /* Same reason the keyboard path calls this: Cut,
                       Paste and Alignment all mutate the document, and
                       Draw is not allowed to relayout on this backend.
                       See amiga_relayout_after_edit. */
                    amiga_relayout_after_edit();
                    MUI_Redraw(g_editor, MADF_DRAWOBJECT);
                    if (g_ctx.quit_requested) break;
                }
            }
            /* After the input and its redraw, never inside Draw
               (pageview.h): a relayout that ran out of memory says so
               once rather than leaving the page blank. */
            if (wp_pageview_short_news()) {
                wp_action_tell(&g_ctx, WP_PAGEVIEW_SHORT_MSG);
                MUI_Redraw(g_editor, MADF_DRAWOBJECT);
            }
            amiga_update_bars();   /* where this pass's paints left the view */
            /* Typing flips the unsaved flag without a menu pick, so the
               title's '*' is checked after every input (T21.1); MUI is
               only told when the title changed. */
            amiga_show_document_name();
            /* Autosave looks after every input, and sets the alarm for
               when it next wants to (autosave.h). */
            {
                wp_image_source src;
                BOOL told = g_ctx.autosave.told;

                amiga_alarm_reap();
                wp_image_cache_source(&src, &g_amiga_doc);
                amiga_alarm_set(wp_autosave_poll(&g_ctx, &src));
                if (g_ctx.autosave.told && !told) MUI_Redraw(g_editor, MADF_DRAWOBJECT);
            }
            if (sigs) {
                sigs = Wait(sigs | SIGBREAKF_CTRL_C | amiga_alarm_signal());
                sigs &= ~amiga_alarm_signal();   /* ours, not MUI's */
                if (sigs & SIGBREAKF_CTRL_C) {
                    /* Ctrl-C or BREAK from the Shell: a way out like the
                       close gadget, so it asks too. */
                    sigs &= ~SIGBREAKF_CTRL_C;
                    wp_action_request_quit(&g_ctx);
                    if (g_ctx.quit_requested) break;
                    MUI_Redraw(g_editor, MADF_DRAWOBJECT);
                }
            }
        }
        set(g_win, MUIA_Window_Open, FALSE);
    }

    amiga_alarm_close();
    MUI_DisposeObject(g_app);
    MUI_DeleteCustomClass(g_editor_class);
    if (g_ctx.doc_loaded) {
        wp_keymap_free(&g_ctx);
        wp_undo_journal_free(&g_amiga_journal);
        wp_document_free(&g_amiga_doc);
    }
    help_doc_release();
    close_libraries();
}

/* T9.2: imports a short multi-word paragraph, relayouts it at a column
   width deliberately narrow enough to force wrapping, and checks two
   properties quantitatively through the REAL graphics.library/diskfont
   metrics seam (metrics_amiga.c) rather than by eyeballing a screenshot:
   more than one line results, and every line's measured width stays
   within the requested column -- the on-target equivalent of the host
   suite's test_layout_greedy_wrap_hand_computed_fixture (minus exact
   hand-computed widths, since a real TextFont's per-character advances
   aren't known ahead of time the same way the host stub's fake
   monospace metrics are), and the exact mirror of platform/atari/
   app_shell.c's wp_atari_layout_selfcheck -- same fixture text, same
   900-twip column, same two assertions, proving the same engine code
   (linebreak.c) behaves correctly against a second, independent
   plat_font_open/plat_measure_text implementation. */
wp_bool wp_amiga_layout_selfcheck(void)
{
    wp_document doc;
    wp_section *sec;
    wp_paragraph *para;
    wp_paragraph_layout *layout;
    static const char text[] = "The quick brown fox jumps over the lazy dog\n";
    const i32 content_width_twips = 900; /* narrow enough to force >1 line */
    wp_bool ok = WP_TRUE;
    u32 i;

    if (format_txt_import((const u8 *)text, (u32)strlen(text), &doc) != WP_OK) return WP_FALSE;

    sec = wp_document_section_get(&doc, 0);
    para = wp_section_paragraph_get(sec, 0);

    if (wp_paragraph_relayout(&doc, para, content_width_twips) != WP_OK) {
        wp_document_free(&doc);
        return WP_FALSE;
    }

    layout = (wp_paragraph_layout *)para->layout;
    if (layout == NULL || layout->line_count < 2) ok = WP_FALSE;

    for (i = 0; ok && i < layout->line_count; i++) {
        if (layout->lines[i].width_twips <= 0) ok = WP_FALSE;
        if (layout->lines[i].width_twips > content_width_twips) ok = WP_FALSE;
    }

    /* T13.2: mirrors wp_atari_layout_selfcheck's own new JUSTIFY check --
       can't hand-compute exact widths against a real font on real
       hardware, so this only checks what every real backend's paint
       loop actually depends on: interior lines' slack is never
       negative, and the paragraph's last line always stays exactly 0. */
    if (ok) {
        wp_para_style jps;
        wp_pstyle jpstyle;

        memset(&jps, 0, sizeof(jps));
        jps.align = WP_ALIGN_JUSTIFY;
        if (wp_document_pstyle_add(&doc, &jps, &jpstyle) != WP_OK) ok = WP_FALSE;
        if (ok) wp_paragraph_pstyle_set(para, jpstyle);
        if (ok && wp_paragraph_relayout(&doc, para, content_width_twips) != WP_OK) ok = WP_FALSE;

        if (ok) {
            layout = (wp_paragraph_layout *)para->layout;
            for (i = 0; ok && i < layout->line_count; i++) {
                wp_bool is_last = (wp_bool)(i == layout->line_count - 1);
                i32 extra = wp_justify_space_extra_twips(&doc, para, &layout->lines[i],
                                                          WP_ALIGN_JUSTIFY, is_last,
                                                          content_width_twips);
                if (extra < 0) ok = WP_FALSE;
                if (is_last && extra != 0) ok = WP_FALSE;
            }
        }
    }

    wp_document_free(&doc);
    return ok;
}

/* T9.3: proves transport_amiga.c's real serial.device IORequest lifecycle
   (OpenDevice/SDCMD_SETPARAMS/CMD_WRITE/CMD_READ/CloseDevice, and the
   SendIO/CheckIO/AbortIO/WaitIO deadline-racing behind the read/write
   timeouts) works on real target hardware -- self-contained, calling
   plat_transport_ and offload_ functions directly rather than through
   g_ctx/g_amiga_doc, so it works unchanged whether or not app_shell_run() has
   ever built a window (same boundary wp_amiga_file_clipboard_selfcheck
   already respects).

   This amiberry fixture has no host-side serial_port wired up (real,
   investigated limitation -- see docs/amiga-platform.md: neither a
   FIFO nor a real socat-created PTY was accepted by this amiberry
   build's serial-port passthrough, which validates against a real-
   hardware enumeration that finds nothing on this machine), so there is
   no live peer to loop bytes back through, AND (a second, independently
   discovered real finding, also documented there) this specific
   amiberry build's serial.device answers SDCMD_QUERY successfully but
   rejects SDCMD_SETPARAMS outright with no host backing configured --
   which is why transport_amiga.c treats a SETPARAMS failure as
   non-fatal rather than aborting plat_transport_open (see that file's
   own comment). What IS provable without a live peer, and what this
   checks:
     - OpenDevice/CloseDevice succeed -- the real exec.library device
       lifecycle works, repeatable across multiple open/close cycles
       with no crash or leak-shaped failure.
     - CMD_WRITE succeeds -- bytes are structurally accepted by the
       device (same as plugging a real serial cable into nothing: the
       UART side of this still works even though nothing receives them).
     - CMD_READ against a short timeout genuinely returns WP_TIMEOUT
       (not an instant no-op, not a hang) within a real, bounded window
       around the requested budget, proving the SendIO/CheckIO/AbortIO/
       WaitIO deadline race itself is correct on real hardware -- the
       one genuinely novel, Amiga-specific mechanism this file adds.
     - offload_init() against the same endpoint, with no live gateway,
       returns cleanly (not hanging) and leaves offload_available()
       false afterward -- CLAUDE.md's own Offload Rule ("the engine must
       be fully functional WITHOUT an offload device attached") holds on
       this backend too, proven through the real transport, not just
       assumed.
   What this deliberately does NOT prove -- the same honestly-drawn
   boundary wp_atari_thesaurus_selfcheck/wp_atari_grammar_check_selfcheck
   already establish for their own backend -- is that bytes written on
   one end are correctly received on the other, or that SDCMD_SETPARAMS
   itself succeeds against real parameters on real hardware; both are
   real, new, Amiga-specific engineering (this file and transport_amiga.c),
   but proving them live needs a peer and a real backing serial port this
   environment cannot currently provide. */
wp_bool wp_amiga_transport_selfcheck(void)
{
    plat_transport *t;
    static const u8 fixture[] = "RetroWP transport selfcheck";
    u8 readbuf[16];
    u32 read_len;
    u32 before, after, elapsed;
    wp_status st;
    wp_bool ok = WP_TRUE;
    int cycle;

    for (cycle = 0; cycle < 2; cycle++) {
        if (plat_transport_open(WP_AMIGA_OFFLOAD_ENDPOINT, 2000, &t) != WP_OK) return WP_FALSE;

        if (plat_transport_write(t, fixture, (u32)(sizeof(fixture) - 1), 2000) != WP_OK) ok = WP_FALSE;

        before = plat_ticks_ms();
        st = plat_transport_read(t, readbuf, (u32)sizeof(readbuf), 500, &read_len);
        after = plat_ticks_ms();
        elapsed = after - before;

        if (st != WP_TIMEOUT) ok = WP_FALSE;
        /* Real emulation/scheduling jitter is expected; the deadline
           logic itself is only wrong if it fires wildly early (an
           off-by-something bug returning almost immediately) or never
           (a hang) -- generous bounds catch both without being flaky. */
        if (elapsed < 300 || elapsed > 5000) ok = WP_FALSE;

        plat_transport_close(t);
    }

    before = plat_ticks_ms();
    st = offload_init(WP_AMIGA_OFFLOAD_ENDPOINT);
    after = plat_ticks_ms();
    elapsed = after - before;

    if (st == WP_OK) ok = WP_FALSE; /* no live gateway is attached; a real
                                        success here would mean this
                                        selfcheck's own environment
                                        assumption above no longer holds */
    if (offload_available()) ok = WP_FALSE;
    if (elapsed > 15000) ok = WP_FALSE; /* CONNECT_TIMEOUT_MS + HANDSHAKE_TIMEOUT_MS
                                            (2000+2000, engine/src/offload_client.c)
                                            is the real budget; generous headroom
                                            for real emulator timing */
    offload_shutdown();
    if (offload_available()) ok = WP_FALSE;

    return ok;
}

/* M9 Phase 6: proves the help system's non-blocking pieces against the
   REAL compiled-in help content and REAL graphics.library/diskfont.library
   font metrics, mirroring platform/atari/app_shell.c's own
   wp_atari_help_selfcheck exactly (same fixture text, same two
   assertions). Deliberately does NOT call wp_help_view_paint or
   actually open the pager (F1) -- same no-real-window/no-blocking-call
   boundary every other selfcheck in this file respects. What IS real
   and worth proving here: the parser accepts the shipped content and
   the "Main" node resolves (every link resolving at all is already a
   build-time guarantee via host/tests/test_help_content.c -- this just
   re-confirms the same compiled bytes still parse after a genuine m68k
   cross-compile), and wp_help_wrap_line -- the greedy word-wrap
   algorithm the pager relies on -- runs correctly against a REAL
   diskfont-measured font rather than host's simplified fake-monospace
   one. */
#define WP_AMIGA_HELP_SELFCHECK_MAX_ROWS 8

wp_bool wp_amiga_help_selfcheck(void)
{
    wp_help_doc doc;
    plat_font *font;
    u32 starts[WP_AMIGA_HELP_SELFCHECK_MAX_ROWS];
    u32 lens[WP_AMIGA_HELP_SELFCHECK_MAX_ROWS];
    u32 row_count;
    static const char sample[] =
        "RetroWP wraps this sentence across more than one real Amiga diskfont-measured row.";

    if (wp_help_doc_parse(g_help_source_retrowp, (u32)g_help_source_retrowp_len, &doc) != WP_OK) {
        return WP_FALSE;
    }
    if (doc.node_count == 0 ||
        wp_help_doc_find_node(&doc, (const u8 *)"Main", 4) == WP_HELP_NODE_NONE) {
        wp_help_doc_free(&doc);
        return WP_FALSE;
    }
    wp_help_doc_free(&doc);

    if (plat_font_open((const u8 *)"", 0, WP_AMIGA_HELP_BODY_SIZE_TWIPS, 0, &font) != WP_OK) {
        return WP_FALSE;
    }
    /* A narrow column forces real wrapping (not just a single row) --
       proves more than "it returned something" against real measurement. */
    row_count = wp_help_wrap_line(font, (const u8 *)sample, (u32)strlen(sample), 3000,
                                   starts, lens, WP_AMIGA_HELP_SELFCHECK_MAX_ROWS);
    plat_font_close(font);

    if (row_count < 2 || row_count > WP_AMIGA_HELP_SELFCHECK_MAX_ROWS) return WP_FALSE;
    {
        u32 i;
        for (i = 0; i < row_count; i++) {
            if (lens[i] == 0) return WP_FALSE; /* every row must carry real content */
        }
    }
    return WP_TRUE;
}

/* M10 Phase 2: proves translate_rawkey's new IEQUALIFIER-bit Alt
   extraction against real raw key codes (Escape/arrows/F-keys -- the
   same "standard, stable Amiga hardware scan codes unchanged since the
   A1000" translate_rawkey's own header comment already cites, not
   guessed). Deliberately stays on the special-key (early-goto) path
   only, not the MapRawKey-derived plain-codepoint/Ctrl-chord path --
   that would need a real loaded system keymap and keymap.library open
   (real, on-target-only state this narrow check has no need to pull
   in), and every path through translate_rawkey applies Alt via the
   exact same `out->mods |= alt;` at its one shared exit point, so
   proving it here proves the mechanism itself, not just one branch of
   it. Not host-testable at all -- translate_rawkey takes a real struct
   IntuiMessage, the same boundary wp_atari_key_translate_selfcheck's
   own header comment explains for its Atari counterpart. */
wp_bool wp_amiga_key_translate_selfcheck(void)
{
    static const struct {
        UWORD code;
        UWORD qualifier;
        u16   special;
        u8    mods;
    } cases[] = {
        { 0x45, 0, (u16)WP_KEY_ESCAPE, 0 },                                     /* Escape, no qualifier */
        { 0x45, (UWORD)IEQUALIFIER_LALT, (u16)WP_KEY_ESCAPE, (u8)WP_MOD_ALT },   /* Left Alt */
        { 0x45, (UWORD)IEQUALIFIER_RALT, (u16)WP_KEY_ESCAPE, (u8)WP_MOD_ALT },   /* Right Alt too */
        { 0x4C, (UWORD)IEQUALIFIER_LALT, (u16)WP_KEY_UP, (u8)WP_MOD_ALT },       /* Alt+Up -- a different special key */
        { 0x4C, (UWORD)IEQUALIFIER_LSHIFT, (u16)WP_KEY_PAGE_UP, 0 },             /* Shift+Up is Page Up */
        { 0x4D, (UWORD)IEQUALIFIER_RSHIFT, (u16)WP_KEY_PAGE_DOWN, 0 },           /* either Shift */
        { 0x50, (UWORD)IEQUALIFIER_LALT, (u16)WP_KEY_F1, (u8)WP_MOD_ALT },       /* Alt+F1 */
        { 0x45, (UWORD)IEQUALIFIER_CONTROL, (u16)WP_KEY_ESCAPE, 0 }, /* an unrelated qualifier bit set, Alt clear -- must NOT set WP_MOD_ALT */
        { 0x4F, (UWORD)IEQUALIFIER_CONTROL, (u16)WP_KEY_LEFT, (u8)WP_MOD_CTRL },  /* Ctrl+Left: by word */
        { 0x4E, (UWORD)IEQUALIFIER_LSHIFT, (u16)WP_KEY_RIGHT, (u8)WP_MOD_SHIFT }, /* Shift+Right selects */
        { 0x4E, (UWORD)(IEQUALIFIER_CONTROL | IEQUALIFIER_LALT), (u16)WP_KEY_RIGHT,
          (u8)(WP_MOD_CTRL | WP_MOD_ALT) },                                       /* Ctrl+Alt+Right: line end */
        { 0x45, (UWORD)IEQUALIFIER_RCOMMAND, (u16)WP_KEY_ESCAPE, (u8)WP_MOD_CMD }  /* Right-Amiga is the menu key */
    };
    /* Under Final Writer, which has no Page keys, Shift+Up/Down select. */
    static const struct { UWORD code; u16 special; } fw[] = {
        { 0x4C, (u16)WP_KEY_UP }, { 0x4D, (u16)WP_KEY_DOWN }
    };
    u8 saved = g_ctx.keymap_id;
    wp_bool ok = WP_TRUE;
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct IntuiMessage imsg;
        wp_key_event ev;

        memset(&imsg, 0, sizeof(imsg));
        imsg.Code = cases[i].code;
        imsg.Qualifier = cases[i].qualifier;

        g_ctx.keymap_id = (u8)WP_KEYMAP_VI;
        translate_rawkey(&imsg, &ev);
        if (ev.special != cases[i].special) ok = WP_FALSE;
        if (ev.mods != cases[i].mods) ok = WP_FALSE;
    }
    for (i = 0; i < sizeof(fw) / sizeof(fw[0]); i++) {
        struct IntuiMessage imsg;
        wp_key_event ev;

        memset(&imsg, 0, sizeof(imsg));
        imsg.Code = fw[i].code;
        imsg.Qualifier = (UWORD)IEQUALIFIER_LSHIFT;
        g_ctx.keymap_id = (u8)WP_KEYMAP_FINALWRITER;
        translate_rawkey(&imsg, &ev);
        if (ev.special != fw[i].special || ev.mods != (u8)WP_MOD_SHIFT) ok = WP_FALSE;
    }
    g_ctx.keymap_id = saved;
    return ok;
}

/* M10 Phase 6: proves wp_config_load resolves all five real keymap=
   values against a REAL file at WP_AMIGA_CONFIG_PATH, written and read
   through real AmigaDOS file I/O -- mirrors platform/atari/app_shell.c's
   own wp_atari_config_selfcheck exactly, see its own comment for the
   full reasoning (host/tests/test_config.c already proves the string-
   matching logic itself; this proves the real on-target file round
   trip). Leaves the fixture exactly as clean as it found it. */
wp_bool wp_amiga_config_selfcheck(void)
{
    static const struct { const char *content; u8 expected; } cases[] = {
        { "keymap=vim\n", (u8)WP_KEYMAP_VI },
        { "keymap=wordstar\n", (u8)WP_KEYMAP_WORDSTAR },
        { "keymap=emacs\n", (u8)WP_KEYMAP_EMACS },
        { "keymap=wordperfect\n", (u8)WP_KEYMAP_WORDPERFECT },
        { "keymap=msword\n", (u8)WP_KEYMAP_MSWORD },
        { "keymap=finalwriter\n", (u8)WP_KEYMAP_FINALWRITER }
    };
    wp_bool ok = WP_TRUE;
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        plat_file *f;
        wp_config cfg;

        if (plat_file_open(WP_AMIGA_CONFIG_PATH, PLAT_FILE_WRITE, &f) != WP_OK) { ok = WP_FALSE; continue; }
        if (plat_file_write(f, (const u8 *)cases[i].content, (u32)strlen(cases[i].content)) != WP_OK) ok = WP_FALSE;
        plat_file_close(f);

        wp_config_load(WP_AMIGA_CONFIG_PATH, &cfg);
        if (cfg.keymap_id != cases[i].expected) ok = WP_FALSE;
    }

    plat_file_delete(WP_AMIGA_CONFIG_PATH);
    return ok;
}

/* Menu construction, checked without building a real Menustrip.
   ------------------------------------------------------------------
   Almost none of what broke here needed MUI to be running. The bug that
   shipped was a LIFETIME bug: MUIA_Menuitem_Shortcut is [I..] and MUI
   does not copy it (MUIA_Menuitem_CopyStrings defaults FALSE), while
   the strip is only realized when the window opens -- long after
   build_menustrip() returned. The old `char shortcut[2]` inside the
   item loop therefore handed every shortcut-bearing item the SAME
   address, into a dead stack frame.

   So this checks the property directly: run the real per-action
   shortcut path for every action, keep each returned pointer, and then
   require that they are all still distinct, still in range, and still
   holding their own value after the whole loop has run. A shared or
   stack-local buffer fails the distinctness check immediately; a
   dangling one fails the range check. Neither needs a menu to exist. */
wp_bool wp_amiga_menu_selfcheck(void)
{
    const char *ptrs[WP_ACT_COUNT];
    u8 expect[WP_ACT_COUNT];
    u32 i, j;

    if (!wp_menu_model_selfcheck()) return WP_FALSE;

    for (i = 0; i < (u32)WP_ACT_COUNT; i++) {
        const wp_action *act = &g_wp_actions[i];

        expect[i] = wp_menu_accel_letter(act->shortcut_ascii);
        ptrs[i] = menu_shortcut_for(act);

        /* NULL exactly when there is no accelerator -- passing a pointer
           to an empty string instead would make MUI render a blank
           accelerator column rather than none. */
        if (expect[i] == 0) {
            if (ptrs[i] != (const char *)0) return WP_FALSE;
        } else {
            if (ptrs[i] == (const char *)0) return WP_FALSE;
        }
    }

    /* Everything below runs AFTER the loop above finished, which is the
       whole point: this is the moment MUI would first dereference these
       pointers, and the moment the old stack buffer was already gone. */
    for (i = 0; i < (u32)WP_ACT_COUNT; i++) {
        if (ptrs[i] == (const char *)0) continue;

        /* Inside the process-lifetime array, not some other frame. */
        if (ptrs[i] != g_menu_shortcut[i]) return WP_FALSE;

        /* Still its own value, NUL-terminated, one letter. */
        if ((u8)ptrs[i][0] != expect[i]) return WP_FALSE;
        if (ptrs[i][1] != '\0') return WP_FALSE;

        /* Distinct from every other item's buffer. The shipped bug was
           exactly this: one address shared by all twelve. */
        for (j = 0; j < (u32)WP_ACT_COUNT; j++) {
            if (j == i) continue;
            if (ptrs[j] != (const char *)0 && ptrs[j] == ptrs[i]) return WP_FALSE;
        }
    }

    /* Every group this backend builds a title for must resolve to a real
       title string; group_title returning NULL would hand
       MenuObjectT a NULL and silently drop the whole menu. */
    if (group_title(WP_MENU_FILE) == (const char *)0) return WP_FALSE;
    if (group_title(WP_MENU_EDIT) == (const char *)0) return WP_FALSE;
    if (group_title(WP_MENU_VIEW) == (const char *)0) return WP_FALSE;
    if (group_title(WP_MENU_FORMAT) == (const char *)0) return WP_FALSE;
    if (group_title(WP_MENU_TOOLS) == (const char *)0) return WP_FALSE;
    if (group_title(WP_MENU_HELP) == (const char *)0) return WP_FALSE;
    if (group_title(WP_MENU_NONE) != (const char *)0) return WP_FALSE;

    return WP_TRUE;
}

wp_bool wp_amiga_image_selfcheck(void)
{
    offload_capabilities caps;
    wp_bool ok = WP_TRUE;
    wp_document doc;
    u32 sec_idx, para_idx;

    memset(&caps, 0, sizeof(caps));
    caps.ops_supported = (1uL << OFFLOAD_THESAURUS) | (1uL << OFFLOAD_CHAT) | (1uL << OFFLOAD_IMAGE) |
                         (1uL << OFFLOAD_DICTATE);

    if (!offload_caps_supports(&caps, OFFLOAD_IMAGE)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_DICTATE)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_CHAT)) ok = WP_FALSE;
    if (offload_caps_supports(&caps, OFFLOAD_GRAMMAR_CHECK)) ok = WP_FALSE;

    /* M15 Phase 5: position/size assertion -- an image paragraph must
       relayout to EXACTLY its descriptor's display_width_twips/
       display_height_twips, the same "does the engine's own layout math
       agree with what the paint loop will use" proof wp_amiga_layout_
       selfcheck already gives text paragraphs, now extended to
       WP_PARA_IMAGE. Pure engine-side (linebreak.c), no window/screen
       needed, so this runs safely from the headless AMISMOKE binary. */
    if (wp_document_init(&doc) == WP_OK) {
        wp_section *sec;
        wp_paragraph *para;
        wp_image_desc desc;
        wp_image handle;

        if (wp_document_section_add(&doc, &sec_idx) != WP_OK) ok = WP_FALSE;
        else {
            sec = wp_document_section_get(&doc, sec_idx);
            memset(&desc, 0, sizeof(desc));
            desc.width_px = 4;
            desc.height_px = 4;
            desc.display_width_twips = 320;
            desc.display_height_twips = 240;
            desc.palette_count = 2;
            desc.palette[0][0] = 0;   desc.palette[0][1] = 0;   desc.palette[0][2] = 0;
            desc.palette[1][0] = 255; desc.palette[1][1] = 255; desc.palette[1][2] = 255;

            if (wp_document_image_add(&doc, &desc, &handle) != WP_OK ||
                wp_section_paragraph_add(sec, &para_idx) != WP_OK) {
                ok = WP_FALSE;
            } else {
                wp_paragraph_layout *layout;

                para = wp_section_paragraph_get(sec, para_idx);
                para->kind = (u8)WP_PARA_IMAGE;
                para->image = handle;
                para->style = doc.default_pstyle;

                if (wp_paragraph_relayout(&doc, para, 1000) != WP_OK) {
                    ok = WP_FALSE;
                } else {
                    layout = (wp_paragraph_layout *)para->layout;
                    if (layout == NULL || layout->line_count != 1) ok = WP_FALSE;
                    else if (layout->lines[0].width_twips != desc.display_width_twips) ok = WP_FALSE;
                    else if (layout->lines[0].height_twips != desc.display_height_twips) ok = WP_FALSE;
                }
            }
        }
        wp_document_free(&doc);
    } else {
        ok = WP_FALSE;
    }

    /* Bounds/no-crash: plat_draw_image must fail SAFELY (never crash)
       on degenerate input -- no real window/screen exists in this
       headless smoke binary, so a zeroed amiga_gc (screen == NULL) is
       the only gc available; every case below must be turned away by
       plat_draw_image's own guard clauses rather than dereferencing
       anything. Doesn't assert exact pixel content -- same "real
       hardware, not hand-computed" allowance T13.2's own JUSTIFY
       selfcheck already established -- only that these calls return
       safely. */
    {
        amiga_gc bad_gc;
        u8 dummy_pixels[8];
        u8 palette[2][3];

        memset(&bad_gc, 0, sizeof(bad_gc));
        memset(dummy_pixels, 0, sizeof(dummy_pixels));
        palette[0][0] = 0;   palette[0][1] = 0;   palette[0][2] = 0;
        palette[1][0] = 255; palette[1][1] = 255; palette[1][2] = 255;

        if (plat_draw_image(NULL, 0, 0, 4, 4, dummy_pixels, 4, 4, palette, 2) == WP_OK) ok = WP_FALSE;
        if (plat_draw_image((plat_gc *)&bad_gc, 0, 0, 4, 4, dummy_pixels, 4, 4, palette, 2) == WP_OK) ok = WP_FALSE;
        if (plat_draw_image((plat_gc *)&bad_gc, 0, 0, 0, 4, dummy_pixels, 4, 4, palette, 2) == WP_OK) ok = WP_FALSE;
        if (plat_draw_image((plat_gc *)&bad_gc, 0, 0, 4, 4, dummy_pixels, 4, 4, palette, 0) == WP_OK) ok = WP_FALSE;
        if (plat_draw_image((plat_gc *)&bad_gc, 0, 0, 4, 4, dummy_pixels, 4, 4, palette, 17) == WP_OK) ok = WP_FALSE;
    }

    return ok;
}
