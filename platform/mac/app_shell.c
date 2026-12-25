/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>

#include <Quickdraw.h>
#include <Windows.h>
#include <Menus.h>
#include <Fonts.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <AppleEvents.h>
#include <Gestalt.h>
#include <Files.h>
#include <Processes.h>

#include "platform.h"
#include "app_shell.h"
#include "app_shell_internal.h"
#include "docmodel.h"
#include "strpool.h"
#include "layout.h"
#include "devout.h"
#include "format_txt.h"
#include "format_ws.h"
#include "editing.h"
#include "keyevent.h"
#include "keymap.h"
#include "app_ctx.h"
#include "picdrag.h"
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
#include "tools.h"
#include "menucheck.h"
#include "metrics_mac_internal.h"
#include "offload.h"
#include "config.h"
#include "help_doc.h"
#include "help_view.h"
#include "statusline.h"
#include "help_retrowp.h"
#include "endian.h"

/* Phase 4: the offload endpoint every Tools action and the transport
   selfcheck both target -- ".AIn"/".AOut" (the modem port) at a
   conservative, universally-supported rate. Mirrors
   platform/amiga/app_shell.c's WP_AMIGA_OFFLOAD_ENDPOINT exactly; the
   device field is unvalidated beyond non-empty (see transport_mac.c's
   own comment), kept for forward-compatibility only. */
#define WP_MAC_OFFLOAD_ENDPOINT "serial:modem:9600"

/* M15 T15.4: the lazy-once offload_init() pattern and the CAPS-bit
   pre-check helper platform/atari/app_shell.c's/platform/amiga/
   app_shell.c's own do_chat() already established -- Insert Image is
   the first offload-CONSUMING action wired up on this backend (every
   other Tools action stays the documented no-op above), so neither
   helper existed here before now. */
static wp_bool g_mac_offload_init_attempted = WP_FALSE;
static wp_app_ctx g_ctx;   /* defined with the others below; ensure_offload reads its settings */

static wp_bool ensure_offload(void)
{
    /* offload_retry: Settings changed the link, so connect again. */
    if (!g_mac_offload_init_attempted || g_ctx.offload_retry) {
        g_mac_offload_init_attempted = WP_TRUE;
        g_ctx.offload_retry = WP_FALSE;
        offload_init(wp_settings_offload(&g_ctx)); /* result read back via offload_available() */
    }
    return offload_available();
}

static wp_bool offload_caps_supports(const offload_capabilities *caps, offload_op op)
{
    return (wp_bool)((caps->ops_supported & (1uL << (u32)op)) != 0);
}

/* M12 Phase 1: non-UI platform.h seams only (memory/file/clipboard/
   timer) -- no Toolbox window/menu/event loop here yet. Grows into the
   real Toolbox shell in Phase 2, the same way platform/amiga/app_shell.c
   grew from a bare selfcheck (M9 T9.1a) into its full MUI shell
   (M9 T9.1b). "Unix:" is the fixture's ExtFS share (docs/mac-platform.md)
   -- the one location proven reliably read/writable throughout M12
   Phase 0, so the round-trip fixture lives there rather than on the
   boot volume itself. */

wp_bool wp_mac_file_clipboard_selfcheck(void)
{
    static const char fixture[] = "mac file+clipboard round-trip fixture";
    static const char scratch_path[] = "Unix:mac_wptest.txt";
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
 * M12 Phase 2: the real Toolbox shell -- a window, a menu bar built
 * from platform/common/actions.c's g_wp_actions[] (mirroring
 * platform/amiga/app_shell.c's own build_menustrip, translated to
 * Menu Manager calls), a WaitNextEvent loop with vi-mode key dispatch,
 * File Open/Save via the Standard File Package, Cut/Copy/Paste, clean
 * quit. Deliberately no .r resource file (see docs/mac-platform.md):
 * the window is built via NewWindow, the menu bar via NewMenu/
 * InsertMenuItem/InsertMenu, all at runtime from data this project
 * already owns, rather than duplicating action labels into a separate
 * static resource that could drift out of sync.
 * =================================================================== */

#define WP_MENU_APPLE_ID 128

/* -- Application state (mirrors platform/atari/app_shell.c's/
   platform/amiga/app_shell.c's own g_doc/g_ctx) ---------------------- */

static wp_document      g_mac_doc;
static wp_undo_journal  g_mac_journal;
static wp_app_ctx        g_ctx;
static WindowPtr         g_win;
static wp_bool           g_quit;

/* The window's scroll bars, the Toolbox's own controls along its right
   and bottom edges with the size box in the corner between them. The
   vertical one moves through the lines in the normal view and down the
   canvas in page view; the horizontal one across the canvas in page
   view, and is dimmed in the normal view, whose lines wrap to the
   window. A control's value is 16 bits and a long document's canvas is
   not, so each bar counts in units of g_bar_unit_* pixels (or lines). */
#define WP_MAC_BAR 16
static ControlHandle     g_vbar, g_hbar;
static i32               g_bar_unit_v = 1, g_bar_unit_h = 1;

/* The window's content: its port less the scroll bars' strips (a bar
   overlaps the window's frame by a pixel, so a strip is a pixel less). */
static Rect mac_content_rect(WindowPtr w)
{
    Rect r = w->portRect;
    if (g_vbar != NULL && g_hbar != NULL) {
        r.right -= WP_MAC_BAR - 1;
        r.bottom -= WP_MAC_BAR - 1;
    }
    return r;
}

/* The bars along the port's edges, after it opens and after a resize. */
static void mac_place_bars(WindowPtr w)
{
    Rect p = w->portRect;
    if (g_vbar == NULL || g_hbar == NULL) return;
    MoveControl(g_vbar, (short)(p.right - (WP_MAC_BAR - 1)), (short)(p.top - 1));
    SizeControl(g_vbar, WP_MAC_BAR, (short)(p.bottom - p.top - (WP_MAC_BAR - 3)));
    MoveControl(g_hbar, (short)(p.left - 1), (short)(p.bottom - (WP_MAC_BAR - 1)));
    SizeControl(g_hbar, (short)(p.right - p.left - (WP_MAC_BAR - 3)), WP_MAC_BAR);
}

/* T169: how many text fragments the paint loop has actually drawn since
   startup. Reported through the CI marker so the gate can require the
   app to have rendered REAL DOCUMENT CONTENT, not merely to be alive --
   the signal that catches an app which comes up, paints its chrome and
   then shows an empty page. That is not hypothetical: the DOS backend
   was found doing exactly this while this gate was being built. */
static u32               g_mac_painted_frags;
static wp_bool           g_mac_ci_active;
static u32               g_mac_ci_events;

/* Raw ASCII byte for the current keystroke, in the SAME byte space
   actions.h's shortcut_ascii documents (printable ASCII, or a Ctrl-
   letter control code 0x01-0x1A) -- set by translate_mac_key, passed
   to wp_keymap_feed_key exactly like platform/amiga/app_shell.c's own
   g_last_raw_ascii, needed only by the WP_KEYMAP_VI arm (see
   keymap.h's own comment on wp_keymap_feed_key's raw_shortcut_byte
   parameter). */
static u8 g_last_ascii = 0;

/* Phase 5: the help system, reusing platform/common/help_doc.h/
   help_view.h unchanged -- mirrors platform/amiga/app_shell.c's own
   g_help_doc/g_help_doc_loaded/g_help_view/g_help_active exactly.
   g_help_active is a whole separate UI mode: while set,
   mac_dispatch_key routes every key to wp_help_view_feed_key instead
   of vi-mode, and draw_document paints the pager instead of the
   document -- see paint_help_mac() and the g_help_active checks in
   both. Reachable via F1 (mac_dispatch_key) or the real Help menu
   action (do_help_contents, below). */
static wp_help_doc        g_help_doc;
static wp_bool            g_help_doc_loaded = WP_FALSE;
static wp_help_view_state g_help_view;
static wp_bool            g_help_active = WP_FALSE;

/* Phase 5: a small, fixed-size font used ONLY for the status line's own
   height/drawing -- deliberately independent of the document's current
   cstyle (which changes per run, per toggle) so the reserved strip's
   height never shifts underneath the document as the user types.
   Matches platform/atari/app_shell.c's/platform/amiga/app_shell.c's own
   WP_ATARI_STATUSLINE_SIZE_TWIPS/WP_AMIGA_HINT_BAR_SIZE_TWIPS choice of
   160 (8pt) exactly, same reasoning. */
/* The UI scale (rulerbar.h): from config's uiscale, or the screen's
   width (a big Mac's 1152 stays 1; a card driving 1280 and more, 2). */
static i32 g_ui_scale = 1;
#define WP_MAC_STATUSLINE_SIZE_TWIPS (160 * g_ui_scale)
#define WP_MAC_HELP_BODY_SIZE_TWIPS  200

/* Phase 5: the config file path -- a bare filename (no volume prefix)
   resolves via vRefNum 0 to whatever the app's own current/default
   directory is (the classic Mac equivalent of Amiga's "PROGDIR:", and
   of a kind with Atari's own fixed boot-volume-root path) -- when
   launched from the ExtFS share (this project's own CI fixture), that's
   "Unix:"; for a real double-clicked app on real media, it's wherever
   the app itself lives. */
#define WP_MAC_CONFIG_PATH "RetroWP.cfg"
/* The recovery file (recovery.h), beside the config: what autosave and
   a Shut Down that may not ask write, and what the next start offers. */
#define WP_MAC_RECOVERY_PATH "RetroWP.rec"

/* Phase 3: the width (in twips) every paragraph's real
   wp_paragraph_layout was last built against -- lets relayout_document
   tell a real resize (every line must re-break) apart from an ordinary
   redraw. Unlike platform/amiga/app_shell.c (whose MUI Area object has
   no real size until MUI's own layout pass runs), a Mac window's
   portRect is already known the moment NewWindow returns, so relayout
   could happen eagerly right after loading a document the way
   platform/atari/app_shell.c's replace_document does -- draw_document
   still checks on every draw too, which is what makes the window's
   size box (inGrow) relay the document at its new width.

   There used to be a companion g_needs_relayout flag meaning "the
   document itself is new". It was removed with the stale-layout fix in
   draw_document: it only ever tracked whole-document REPLACEMENT, so it
   was blind to keystroke edits -- which is precisely how that bug got
   in. para->layout_dirty, which the engine already maintains per
   paragraph, subsumes it and covers edits too (a freshly imported
   document's paragraphs all start with layout == NULL, so the "new
   document" case still forces a rebuild without a separate flag). */
static i32 g_content_width_twips = 0;

static const char g_sample_text[] =
    WP_APP_NAME " on Mac Classic (M12 Phase 2)\n"
    "\n"
    "This is a real Toolbox window with a working menu bar, built by\n"
    "folding platform/common/actions.c's g_wp_actions[] over Menu\n"
    "Manager calls (NewMenu/InsertMenuItem/InsertMenu).\n"
    "\n"
    "Press j/k to move the cursor down/up, i to enter Insert mode,\n"
    "Esc to return to Normal mode, :q Enter to quit.\n"
    "\n"
    "Press F1 at any time for the built-in manual -- it covers the\n"
    "editing keys, formatting, and everything else. The Help menu\n"
    "opens the same manual at Editing Keys or Format Keys directly.\n"
    "File > New (Ctrl+N) starts a fresh, empty document.\n";

/* Relayouts only what actually needs it, mirroring platform/amiga/
   app_shell.c's relayout_document exactly -- see docs/layout.md. A
   paragraph is rebuilt when its layout was never built (layout == NULL),
   when the engine marked it layout_dirty (any content edit -- edit.c
   sets it on every insert/delete), or when the column itself changed (a
   real resize, where nothing is dirty but every line must re-break).
   wp_paragraph_relayout has no early-out of its own (linebreak.c
   measures unconditionally), so this check is what makes calling
   relayout_document before every paint affordable. */
static void relayout_document(i32 content_width_twips)
{
    /* The page's text column, or the window when that is narrower
       (pageview.h), relaid only where something changed; then the page
       breaks are marked. */
    g_content_width_twips = content_width_twips;
    (void)wp_pageview_relayout(&g_mac_doc, content_width_twips);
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

static void load_sample_document(void)
{
    set_document_from_text((const u8 *)g_sample_text, (u32)strlen(g_sample_text));
}

/* -- C string -> Pascal string, shared by menu/path construction ---- */

static void c_to_pstr(const char *c, unsigned char *p)
{
    u32 len = 0;

    while (c[len] != '\0' && len < 255) len++;
    p[0] = (unsigned char)len;
    {
        u32 i;
        for (i = 0; i < len; i++) p[i + 1] = (unsigned char)c[i];
    }
}

/* -- File Open/Save via the Standard File Package -------------------
   SFReply gives back a vRefNum + a Str63 filename, not a ready-to-use
   path -- resolving the volume's own name and combining it into a
   single "VolName:FileName" string is what lets file_mac.c's
   plat_file_open (which always passes vRefNum 0, the default volume,
   to FSOpen/Create) reach a file on whatever volume the user actually
   picked, not just the default one -- the same fully-qualified-colon-
   path mechanism "Unix:name" already relies on throughout M12
   Phase 0/1.

   GetVInfo/GetVol/GetVRefNum are declared in Retro68's headers but
   have no linkable glue implementation at all (a real gap, found by
   the linker rejecting `GETVINFO` as undefined, not guessed) --
   PBHGetVInfoSync (the raw HFS parameter-block call it would otherwise
   wrap) works directly: ioVolIndex 0 + ioVRefNum selects the volume by
   reference number, and ioNamePtr (given a buffer) receives its name. */

/* M20 T20.5: under HFS the vRefNum Standard File answers is a WORKING
   DIRECTORY reference -- the volume AND the folder the user was looking
   at. PBHGetVInfo on it names only the volume, so a document in
   "HD:Letters:" used to be opened (or worse, saved) as "HD:name", at the
   root. The folder is recovered instead: PBGetWDInfo turns the working
   directory into its real volume and directory ID, and PBGetCatInfo
   with ioFDirIndex -1 names each directory and gives its parent, up to
   the root (ID 2, whose name is the volume's). The path is built from
   the end of a buffer backwards, since it is found leaf first.

   Without HFS (FSFCBLen, $3F6, is -1 on a 64K ROM) or on an MFS volume
   (PBGetCatInfo fails: no catalog), there are no folders to lose, and
   the old "VolName:FileName" is the whole truth. A path past the 255
   bytes file_mac.c can hand the File Manager fails instead of being cut. */

#define MAC_FS_RTDIR    2L      /* fsRtDirID: a volume's root directory */
#define MAC_DIR_DEPTH   32      /* guards a corrupt catalog's cycle */
#define MAC_PATH_MAX    255

static wp_bool hfs_present(void)
{
    return (wp_bool)(*(volatile short *)0x3F6 > 0);    /* FSFCBLen */
}

static wp_bool build_volume_path(short vRefNum, const unsigned char *fname,
                                  char *out, u32 out_cap)
{
    HParamBlockRec pb;
    unsigned char volName[64];
    u32 pos = 0;
    u32 n, i;

    memset(&pb, 0, sizeof(pb));
    volName[0] = 0;
    pb.volumeParam.ioNamePtr = volName;
    pb.volumeParam.ioVRefNum = vRefNum;
    pb.volumeParam.ioVolIndex = 0;
    if (PBHGetVInfoSync(&pb) != noErr) return WP_FALSE;

    n = volName[0];
    for (i = 0; i < n && pos < out_cap - 1; i++) out[pos++] = (char)volName[i + 1];
    if (pos < out_cap - 1) out[pos++] = ':';

    n = fname[0];
    for (i = 0; i < n && pos < out_cap - 1; i++) out[pos++] = (char)fname[i + 1];

    out[pos] = '\0';
    return WP_TRUE;
}

/* Prepends Pascal string `name` and a ':' to the path being built
   backwards in buf[*start..]. */
static wp_bool path_prepend(char *buf, u32 *start, const unsigned char *name, wp_bool colon)
{
    u32 n = name[0], need = n + (colon ? 1u : 0u);

    if (need > *start) return WP_FALSE;
    if (colon) buf[--*start] = ':';
    *start -= n;
    memcpy(buf + *start, name + 1, n);
    return WP_TRUE;
}

static wp_bool build_full_path(short vRefNum, const unsigned char *fname,
                                char *out, u32 out_cap)
{
    WDPBRec wd;
    CInfoPBRec cpb;
    unsigned char name[64];
    char buf[MAC_PATH_MAX + 1];
    u32 start = MAC_PATH_MAX;
    long dir;
    short vol;
    int depth;

    if (!hfs_present()) return build_volume_path(vRefNum, fname, out, out_cap);

    memset(&wd, 0, sizeof(wd));
    wd.ioVRefNum = vRefNum;
    wd.ioWDIndex = 0;
    wd.ioWDProcID = 0;
    if (PBGetWDInfoSync(&wd) != noErr) return build_volume_path(vRefNum, fname, out, out_cap);
    vol = wd.ioWDVRefNum;
    dir = wd.ioWDDirID;
    if (dir == 0) dir = MAC_FS_RTDIR;

    buf[MAC_PATH_MAX] = '\0';
    if (!path_prepend(buf, &start, fname, WP_FALSE)) return WP_FALSE;
    for (depth = 0; depth < MAC_DIR_DEPTH; depth++) {
        memset(&cpb, 0, sizeof(cpb));
        name[0] = 0;
        cpb.dirInfo.ioNamePtr = name;
        cpb.dirInfo.ioVRefNum = vol;
        cpb.dirInfo.ioFDirIndex = -1;          /* name the directory itself */
        cpb.dirInfo.ioDrDirID = dir;
        if (PBGetCatInfoSync(&cpb) != noErr) {
            /* MFS: no catalog, no folders. */
            if (depth == 0) return build_volume_path(vRefNum, fname, out, out_cap);
            return WP_FALSE;
        }
        if (!path_prepend(buf, &start, name, WP_TRUE)) return WP_FALSE;
        if (dir == MAC_FS_RTDIR) break;
        dir = cpb.dirInfo.ioDrParID;
    }
    if (depth == MAC_DIR_DEPTH) return WP_FALSE;
    if (MAC_PATH_MAX - start + 1 > out_cap) return WP_FALSE;
    memcpy(out, buf + start, MAC_PATH_MAX - start + 1);
    return WP_TRUE;
}

/* Where Standard File opens: the document's own folder, so Save As
   offers where it came from; for a document with no name yet, Settings'
   documents folder; otherwise wherever Standard File was last left.
   Classic Standard File has no parameter for this -- it starts in the
   volume and directory held in the low-memory globals SFSaveDisk
   (minus the volume's reference number) and CurDirStore (its dirID),
   so the folder is looked up by name and those two are set. Without HFS
   there are no folders, and nothing is set. */
static void mac_sf_start(const wp_app_ctx *ctx)
{
    unsigned char pdir[256], pvol[64];
    const char *src = ctx->doc_path;
    u32 n = (u32)strlen(src), cut = 0, vol_len = 0, i;
    CInfoPBRec cpb;
    HParamBlockRec vpb;

    if (!hfs_present()) return;
    for (i = 0; i < n; i++) if (src[i] == ':') cut = i + 1;
    if (cut == 0) {
        src = ctx->settings.docdir;
        cut = (u32)strlen(src);
    }
    if (cut == 0 || cut > 254) return;
    memcpy(pdir + 1, src, cut);
    if (src[cut - 1] != ':') pdir[++cut] = ':';
    pdir[0] = (unsigned char)cut;
    while (vol_len < cut && pdir[vol_len + 1] != ':') vol_len++;
    if (vol_len == 0 || vol_len > 27) return;  /* a relative path, or no volume name */
    memcpy(pvol + 1, pdir + 1, vol_len + 1);    /* "Vol:" */
    pvol[0] = (unsigned char)(vol_len + 1);

    memset(&vpb, 0, sizeof(vpb));
    vpb.volumeParam.ioNamePtr = pvol;
    vpb.volumeParam.ioVolIndex = -1;            /* by name */
    if (PBHGetVInfoSync(&vpb) != noErr) return;

    memset(&cpb, 0, sizeof(cpb));
    cpb.dirInfo.ioNamePtr = pdir;
    cpb.dirInfo.ioVRefNum = vpb.volumeParam.ioVRefNum;
    cpb.dirInfo.ioFDirIndex = 0;
    cpb.dirInfo.ioDrDirID = 0;
    if (PBGetCatInfoSync(&cpb) != noErr) return;
    if (!(cpb.dirInfo.ioFlAttrib & 0x10)) return;   /* not a folder */

    LMSetSFSaveDisk((short)-vpb.volumeParam.ioVRefNum);
    LMSetCurDirStore(cpb.dirInfo.ioDrDirID);
}

static wp_bool run_sf_get_file(char *out_path, u32 out_cap)
{
    SFReply reply;
    Point pt;

    pt.v = 100;
    pt.h = 80;
    SFGetFile(pt, (ConstStringPtr) "\p", NULL, -1, NULL, NULL, &reply);
    if (!reply.good) return WP_FALSE;
    return build_full_path(reply.vRefNum, reply.fName, out_path, out_cap);
}

static wp_bool run_sf_put_file(char *out_path, u32 out_cap)
{
    SFReply reply;
    Point pt;

    pt.v = 100;
    pt.h = 80;
    SFPutFile(pt, (ConstStringPtr) "\pSave document as:", (ConstStringPtr) "\pUntitled", NULL, &reply);
    if (!reply.good) return WP_FALSE;
    return build_full_path(reply.vRefNum, reply.fName, out_path, out_cap);
}

/* Standard File, in the shape the shared file flow wants. */
static wp_bool mac_pick_path(wp_app_ctx *ctx, wp_bool save, char *out, u32 cap)
{
    mac_sf_start(ctx);
    return save ? run_sf_put_file(out, cap) : run_sf_get_file(out, cap);
}

/* The window title carries the document's name, so the writer knows
   where Save will go, and a '*' while there are unsaved changes (T21.1);
   set only when it changed. */
static void mac_show_document_name(void)
{
    static char shown[WP_APP_NAME_LEN + 3 + 54];
    char name[54];
    char title[WP_APP_NAME_LEN + 3 + 54];   /* name, " - ", the document's */
    unsigned char ptitle[256];

    wp_action_title_name(&g_ctx, name, sizeof(name));
    strcpy(title, WP_APP_NAME);
    if (name[0] != '\0') {
        strcat(title, " - ");
        strcat(title, name);
    }
    if (strcmp(shown, title) == 0) return;
    strcpy(shown, title);
    c_to_pstr(title, ptitle);
    if (g_win != NULL) SetWTitle(g_win, ptitle);
}

/* The picture cache's naming and counter, defined with Insert Image
   below; open and save use them through imgcache.h. */
static void mac_format_image_cache_path(char *out, u32 counter);
static u32 g_mac_image_cache_counter;

static void do_file_open(void)
{
    /* The whole flow -- the unsaved-changes question, a name from an ex
       command or Standard File, the format by content and name
       (WordStar, RTF, Markdown, plain text; ODT and PDF through the gateway), the swap, the remembered name -- is
       shared (actions.c); a file's pictures go to the picture cache. */
    {   /* pictures in the file go to the picture cache (imgcache.h) */
        wp_image_sink sink;
        wp_image_cache_sink(&sink, mac_format_image_cache_path, &g_mac_image_cache_counter);
        (void)wp_action_file_open(&g_ctx, mac_pick_path, &sink);
    }
}

static void do_file_save(wp_bool save_as)
{
    {   /* pictures read back from the cache, so the file keeps them */
        wp_image_source src;
        wp_image_cache_source(&src, &g_mac_doc);
        (void)wp_action_file_save(&g_ctx, save_as, mac_pick_path, &src);
    }
}

/* Phase 5: opens the real help pager at the named node (falling back to
   node 0 if the name doesn't resolve), mirroring platform/amiga/
   app_shell.c's own open_help_node exactly. The caller (invoke_backend_
   action's menu dispatch, or mac_dispatch_key's F1 handling) already
   triggers an InvalRect afterward -- see both call sites -- so this
   doesn't force a redraw itself. */
/* The manual is parsed when Help opens and freed when it closes: held
   for the whole run it was ~40 KB of a heap that a 1 MB Mac Plus with
   a document open cannot spare (DOS was found drawing a blank page for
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

/* Insert Image (M15 T15.4): pick a source file via the same Standard
   File picker do_file_open reuses, downconvert it through the real
   OFFLOAD_IMAGE op, cache the returned packed pixel bytes to disk, and
   insert a WP_PARA_IMAGE paragraph at the cursor. Each way it can fail
   says so through wp_action_tell (a one-button plat_dialog_choice, which
   dialog_mac.c builds at run time); until 2026-12-22 they returned
   silently, from a time when this backend had no dialog at all. */
#define WP_MAC_IMAGE_MAX_FILE_SIZE 65000uL /* wire frame's own WIRE_MAX_PAYLOAD (64K) minus the 6-byte request header */
#define WP_MAC_IMAGE_TIMEOUT_MS    90000uL
#define WP_MAC_IMAGE_TARGET_MAX_W  320u    /* WP_IMAGE_MAX_WIDTH_PX -- the ST low-res ceiling every target clamps against */
#define WP_MAC_IMAGE_TARGET_MAX_H  200u

static u32 g_mac_image_cache_counter = 0;

/* "WPIMG###.TMP" -- a bare filename (vRefNum 0, the real Mac
   equivalent of Amiga's PROGDIR: convention, per WP_MAC_CONFIG_PATH's
   own precedent), counter-suffixed so a second Insert Image in one
   session can't silently overwrite the first image's still-referenced
   pixel cache file underneath it. out must be >= 16 bytes. Wraps at
   1000, a real, accepted session-scope limit. */
static void mac_format_image_cache_path(char *out, u32 counter)
{
    u32 c = counter % 1000u;
    memcpy(out, "WPIMG", 5);
    out[5] = (char)('0' + (c / 100u) % 10u);
    out[6] = (char)('0' + (c / 10u) % 10u);
    out[7] = (char)('0' + c % 10u);
    memcpy(out + 8, ".TMP", 5); /* includes NUL */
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
    if (!run_sf_get_file(fullpath, (u32)sizeof(fullpath))) return;

    {   /* A drawing (GEM or Windows metafile), an SVG, or a bitmap this
           machine reads itself (actions.h) needs no picture gateway. */
        wp_image_sink psink;
        wp_picture_target pt;
        wp_image_cache_sink(&psink, mac_format_image_cache_path, &g_mac_image_cache_counter);
        pt.sink = &psink;
        pt.colors = (u32)(16u);
        pt.max_w = (i32)WP_MAC_IMAGE_TARGET_MAX_W;
        pt.max_h = (i32)WP_MAC_IMAGE_TARGET_MAX_H;
        pt.px_to_twips_x = mac_px_to_twips;
        pt.px_to_twips_y = mac_px_to_twips;
        if (wp_action_insert_picture_file(&g_ctx, fullpath, &pt)) {
            relayout_document(g_content_width_twips);
            return;
        }
    }
    if (!ensure_offload()) {
        wp_action_tell(&g_ctx, "That picture needs the Pi, and the Pi isn't connected.");
        return;
    }
    if (offload_query(&caps) != WP_OK || !offload_caps_supports(&caps, OFFLOAD_IMAGE)) {
        wp_action_tell(&g_ctx, "The Pi can't convert pictures.");
        return;
    }

    if (plat_file_open(fullpath, PLAT_FILE_READ, &f) != WP_OK) {
        wp_action_tell(&g_ctx, "Couldn't open that file.");
        return;
    }
    if (plat_file_size(f, &size) != WP_OK || size == 0 || size > WP_MAC_IMAGE_MAX_FILE_SIZE) {
        plat_file_close(f);
        wp_action_tell(&g_ctx, "That picture is too big to send to the Pi (64K at most).");
        return;
    }

    req_buf = (u8 *)mem_alloc(size + 6);
    if (req_buf == NULL) {
        plat_file_close(f);
        wp_action_tell(&g_ctx, "Not enough memory for that picture.");
        return;
    }

    req_buf[0] = 2; /* target_max_colors: classic QuickDraw here is genuinely
                        monochrome (a plain NewWindow, not NewCWindow -- see
                        docs/mac-platform.md), so only black/white is real */
    req_buf[1] = 0x01; /* target_flags: TARGET_GRAYSCALE -- real dithering,
                           not a color palette this display can't show */
    be_write16(req_buf + 2, (u16)WP_MAC_IMAGE_TARGET_MAX_W);
    be_write16(req_buf + 4, (u16)WP_MAC_IMAGE_TARGET_MAX_H);

    if (plat_file_read(f, req_buf + 6, size, &read_len) != WP_OK) {
        mem_free(req_buf);
        plat_file_close(f);
        wp_action_tell(&g_ctx, "Couldn't read that file.");
        return;
    }
    plat_file_close(f);

    req.op = OFFLOAD_IMAGE;
    req.payload = req_buf;
    req.payload_len = read_len + 6;
    req.timeout_ms = (u32)WP_MAC_IMAGE_TIMEOUT_MS;

    if (offload_submit(&req, &resp) != WP_OK) {
        mem_free(req_buf);
        wp_action_tell(&g_ctx, "The Pi didn't answer.");
        return;
    }
    mem_free(req_buf);

    if (resp.status != OFFLOAD_OK || resp.result_len < 5) {
        offload_response_free(&resp);
        wp_action_tell(&g_ctx, "The Pi couldn't convert that picture.");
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
        char cache_path[16];
        wp_image_desc desc;
        wp_status st;
        u32 fname_start, k;

        if (palette_count < 1 || palette_count > 16 ||
            resp.result_len != 5u + (u32)palette_count * 3u + packed_len) {
            offload_response_free(&resp);
            wp_action_tell(&g_ctx, "The Pi couldn't convert that picture.");
            return;
        }

        mac_format_image_cache_path(cache_path, g_mac_image_cache_counter);

        if (plat_file_open(cache_path, PLAT_FILE_WRITE, &f) != WP_OK) {
            offload_response_free(&resp);
            wp_action_tell(&g_ctx, "Couldn't write the picture's cache file.");
            return;
        }
        st = plat_file_write(f, packed_pixels, packed_len);
        plat_file_close(f);
        if (st != WP_OK) {
            offload_response_free(&resp);
            wp_action_tell(&g_ctx, "Couldn't write the picture's cache file.");
            return;
        }
        g_mac_image_cache_counter++;

        memset(&desc, 0, sizeof(desc));
        desc.width_px = (i32)width_px;
        desc.height_px = (i32)height_px;
        desc.display_width_twips = mac_px_to_twips((i32)width_px);
        desc.display_height_twips = mac_px_to_twips((i32)height_px);
        desc.palette_count = palette_count;
        memcpy(desc.palette, palette, (u32)palette_count * 3u);
        if (wp_strpool_append(&g_mac_doc.strings, (const u8 *)cache_path,
                               (u32)strlen(cache_path), &desc.blob_path) != WP_OK) {
            offload_response_free(&resp);
            return;
        }

        /* fullpath's own trailing ':' marks where the bare filename
           starts -- build_full_path's own "Vol:Folder:FileName" shape. */
        fname_start = 0;
        for (k = 0; fullpath[k] != '\0'; k++) {
            if (fullpath[k] == ':') fname_start = k + 1;
        }
        if (fullpath[fname_start] != '\0') {
            wp_strpool_append(&g_mac_doc.strings, (const u8 *)(fullpath + fname_start),
                               (u32)strlen(fullpath + fname_start), &desc.source_name);
        }
        offload_response_free(&resp);

        if (wp_edit_insert_image(&g_mac_doc, &g_mac_journal, (*wp_keymap_cursor(&g_ctx)), &desc) != WP_OK) {
            return;
        }
        relayout_document(g_content_width_twips);
    }
}

#define WP_MAC_SPELL_DICT_PATH "WPSPELL.DIC"   /* next to the application */

/* The presenter for tools.h: the one dialog this backend implements
   (plat_dialog_choice, through wp_action_tell), the same door Dictate
   reports through. */
static void mac_tools_show(wp_app_ctx *ctx, const char *title, const char *msg)
{
    (void)title;
    wp_action_tell(ctx, msg);
}

static void invoke_backend_action(wp_action_id id)
{
    /* Every Help entry opens the same document at a different node, so
       they share one arm keyed off the shared registry's own mapping
       rather than growing a case per node -- see actions.h for why that
       mapping lives in platform/common rather than being repeated here,
       on Amiga, on DOS and on Atari. */
    {
        u32 node_len = 0;
        const char *node = wp_action_help_node(id, &node_len);

        if (node != NULL) {
            open_help_node(node, node_len);
            return;
        }
    }

    switch (id) {
    case WP_ACT_FILE_OPEN:     do_file_open(); break;
    case WP_ACT_FILE_SAVE:     do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_SAVE_AS:  do_file_save(WP_TRUE); break;
    case WP_ACT_FILE_SAVE_TO_PI:   g_ctx.to_pi = WP_TRUE; do_file_save(WP_FALSE); break;
    case WP_ACT_FILE_OPEN_FROM_PI: g_ctx.from_pi = WP_TRUE; do_file_open(); break;
    case WP_ACT_TOOLS_INSERTIMAGE: do_insert_image(); break;
    /* The four checks are the portable ones (tools.h); this shell adds
       the link, the dictionary's name on this volume and the alert. */
    case WP_ACT_TOOLS_SPELLCHECK: {
        char dict[WP_APP_PATH_MAX];   /* Settings' dictionary folder, or beside the program */
        if (!wp_settings_data_file(&g_ctx, WP_MAC_SPELL_DICT_PATH, dict, (u32)sizeof(dict))) strcpy(dict, WP_MAC_SPELL_DICT_PATH);
        (void)wp_tools_spell_check(&g_ctx, dict, mac_tools_show);
        break;
    }
    case WP_ACT_TOOLS_THESAURUS:    (void)ensure_offload(); (void)wp_tools_thesaurus(&g_ctx, mac_tools_show); break;
    case WP_ACT_TOOLS_GRAMMARCHECK: (void)ensure_offload(); (void)wp_tools_grammar_check(&g_ctx, mac_tools_show); break;
    case WP_ACT_TOOLS_CHAT:         (void)ensure_offload(); (void)wp_tools_chat(&g_ctx, mac_tools_show); break;
    case WP_ACT_TOOLS_DICTATE:
        /* Dictate reports through plat_dialog_choice itself (actions.c). */
        if (ensure_offload()) (void)wp_action_dictate(&g_ctx);
        else wp_action_tell(&g_ctx, "Dictate needs the Pi, and the Pi isn't connected.");
        break;
    default:
        /* Anything else on the Tools menu has no Mac version yet: say so,
           rather than leave a live menu item doing nothing. */
        wp_action_tell(&g_ctx, "That isn't on the Mac yet.");
        break;
    }
}

static void invoke_action(const wp_action *act)
{
    if (act == NULL) return;
    /* While Help covers the document, a menu pick (Cut, Bold, Align...)
       would change it out of sight -- the Amiga found and fixed this
       first. Keys never get here then (mac_dispatch_key routes them to
       the pager); Quit still works, or Help is a trap. */
    if (g_help_active && act->id != WP_ACT_FILE_QUIT) return;
    g_ctx.view.manual = WP_FALSE; /* a menu pick acts at the caret: show it */
    if (act->handler != NULL) {
        act->handler(&g_ctx);
    } else {
        invoke_backend_action(act->id);
    }
    mac_show_document_name(); /* New, Open, Save and Save As all change it */
}

/* -- Menu construction: folds g_wp_actions[] grouped by .group into
   one Menu Manager menu per group, mirroring platform/amiga/
   app_shell.c's build_menustrip exactly in spirit. Menu IDs are
   128 + wp_menu_group (129=File, 130=Edit, 131=Format, 132=Tools,
   133=Help) so do_menu_command below can map a MenuSelect/MenuKey
   result straight back to a group without a separate lookup table. */

static const char *group_title(wp_menu_group group)
{
    switch (group) {
    case WP_MENU_FILE:   return "File";
    case WP_MENU_EDIT:   return "Edit";
    case WP_MENU_VIEW:   return "View";
    case WP_MENU_FORMAT: return "Format";
    case WP_MENU_STYLE:  return "Style";
    case WP_MENU_TOOLS:  return "Tools";
    case WP_MENU_HELP:   return "Help";
    default: return NULL;
    }
}

static void build_action_menus(void)
{
    static const wp_menu_group groups[] = {
        WP_MENU_FILE, WP_MENU_EDIT, WP_MENU_VIEW, WP_MENU_FORMAT, WP_MENU_STYLE, WP_MENU_TOOLS, WP_MENU_HELP
    };
    u32 gi, ai;

    for (gi = 0; gi < (u32)(sizeof(groups) / sizeof(groups[0])); gi++) {
        unsigned char ptitle[256];
        MenuHandle menu;
        wp_bool any = WP_FALSE;
        short item_after = 0;

        c_to_pstr(group_title(groups[gi]), ptitle);
        menu = NewMenu((short)(WP_MENU_APPLE_ID + (int)groups[gi]), ptitle);
        if (menu == NULL) continue;

        for (ai = 0; ai < (u32)WP_ACT_COUNT; ai++) {
            const wp_action *act = wp_action_menu_order(ai);
            unsigned char pitem[256];

            if (act->group != groups[gi]) continue;

            c_to_pstr(act->label_utf8, pitem);

            /* Append a harmless placeholder, then set the real text with
               SetMenuItemText, rather than handing label_utf8 straight to
               InsertMenuItem as this used to. AppendMenu/InsertMenuItem
               PARSE the string they are given: ';' (or Return) splits one
               call into TWO items, '/' introduces a command key, '(' marks
               the item disabled, '^'/'!'/'<' set icon/mark/style, and a
               leading '-' makes a divider. Since do_menu_command maps a
               chosen item back to an action purely by counting ordinal
               position, one ';' in a future label would insert two items
               for one increment and make every item below it in that menu
               fire the WRONG action -- silently. SetMenuItemText parses
               nothing, so the label is always literal. */
            AppendMenu(menu, (ConstStringPtr) "\p ");
            item_after++;
            SetMenuItemText(menu, item_after, pitem);

            /* Command-key equivalents were never set at all -- no label
               carried a '/X' and SetItemCmd was never called -- so
               MenuKey() always returned 0 for these menus. That did more
               than just fail to work: do_menu_command(0) hits its early
               return, and the cmdKey branch in the event loop had already
               SWALLOWED the keystroke, so Cmd+O/S/Q/X/C/V did nothing and
               never reached the editor either. The letter comes from the
               shared rule rather than a local range test: Amiga had its
               own separate copy of the same decision and got it wrong a
               different way (offsetting every byte, so FORMAT_SIZE's
               0x1D became ']'). One function, two callers -- see
               platform/common/menucheck.h. */
            {
                u8 accel = wp_menu_accel_letter(act->shortcut_ascii);

                if (accel != 0) SetItemCmd(menu, item_after, (CharParameter)accel);
            }
            any = WP_TRUE;
        }

        if (any) {
            InsertMenu(menu, 0);
        } else {
            DisposeMenu(menu);
        }
    }
}

/* Apple-menu items dispatch nowhere yet (no About box -- a real one
   needs either a resource-authored ALRT/DITL or an equivalent runtime
   construction this phase doesn't build; an honest, documented gap,
   same category as the deferred Tools/Help actions above). */
static void do_menu_command(long menu_choice)
{
    short menuID = (short)(menu_choice >> 16);
    short item = (short)(menu_choice & 0xFFFF);
    u32 ai;
    short count = 0;

    if (menu_choice == 0 || menuID == WP_MENU_APPLE_ID) {
        HiliteMenu(0);
        return;
    }

    for (ai = 0; ai < (u32)WP_ACT_COUNT; ai++) {
        const wp_action *act = wp_action_menu_order(ai);   /* the order the menus were built in */

        if ((short)(WP_MENU_APPLE_ID + (int)act->group) != menuID) continue;
        count++;
        if (count == item) {
            invoke_action(act);
            /* The Menu Manager saves and restores the bits under a
               pulled-down menu, so dismissing one generates NO update
               event -- nothing repaints unless we ask. Neither this
               function nor the inMenuBar case ever did, so Format >
               Bold/Italic/Underline (status-line change), Format >
               Size/Alignment (PopUpMenuSelect, which also saves bits)
               and Help > Contents all applied correctly and then showed
               nothing until some unrelated later event forced a redraw.
               invoke_backend_action's own comment claimed "the caller
               ... already triggers an InvalRect afterward -- see both
               call sites"; only the F1 keyboard call site actually did. */
            if (g_win != NULL) InvalRect(&g_win->portRect);
            break;
        }
    }
    HiliteMenu(0);
}

/* -- keyDown -> wp_key_event. Dedicated keys are resolved by VIRTUAL
   KEY CODE first (Return/Tab/Backspace/Escape/arrows/F-keys all have
   their own stable ADB codes regardless of modifiers, the standard
   Apple Extended Keyboard numbering unchanged from 1987 through modern
   USB keyboards), since charCode alone is ambiguous: Return's charCode
   (0x03 or 0x0D) collides with Control-C/Control-M's own charCode
   range. Only after the dedicated-key check falls through does charCode
   drive the printable/control-code path -- a charCode below 0x20 there
   is Control+letter, encoded by the Toolbox as a literal control code
   (0x01-0x1A), the SAME byte space actions.h's shortcut_ascii and
   platform/amiga/app_shell.c's translate_rawkey already document.

   mods is deliberately left at 0 for printable/control-code output,
   NOT populated from shiftKey/optionKey -- engine/src/vimode.c requires
   key.mods == 0 for its whole printable-command dispatch path (`if
   (key.special == WP_KEY_NONE && key.mods == 0 && key.codepoint >=
   0x20)`), and shift is already baked into the Toolbox's own charCode
   (':' vs ';', 'A' vs 'a') the same way it is on every other backend --
   setting WP_MOD_SHIFT on top of that caused every shifted character
   (':', capital letters) to be silently rejected by vi-mode's normal-
   mode dispatch, found by testing real keystrokes under BasiliskII, not
   by inspection alone. platform/amiga/app_shell.c's own translate_rawkey
   never sets WP_MOD_SHIFT either, for the identical reason. */
static void translate_mac_key(EventRecord *e, wp_key_event *out)
{
    short keyCode = (short)((e->message & keyCodeMask) >> 8);
    u8 ch = (u8)(e->message & charCodeMask);

    out->codepoint = 0;
    out->special = (u16)WP_KEY_NONE;
    out->mods = 0;
    out->_pad = 0;
    g_last_ascii = ch;

    switch (keyCode) {
    case 0x24: out->special = (u16)WP_KEY_ENTER;     return; /* Return */
    case 0x4C: out->special = (u16)WP_KEY_ENTER;     return; /* Enter (keypad) */
    case 0x30:   /* Shift+Tab: the previous table cell (keymap.c) */
        out->special = (u16)WP_KEY_TAB;
        if (e->modifiers & shiftKey) out->mods = (u8)WP_MOD_SHIFT;
        return;
    case 0x33: out->special = (u16)WP_KEY_BACKSPACE; return;
    case 0x35: out->special = (u16)WP_KEY_ESCAPE;    return;
    case 0x7B: out->special = (u16)WP_KEY_LEFT;      return;
    case 0x7C: out->special = (u16)WP_KEY_RIGHT;     return;
    case 0x7D: out->special = (u16)WP_KEY_DOWN;      return;
    case 0x7E: out->special = (u16)WP_KEY_UP;        return;
    case 0x74: out->special = (u16)WP_KEY_PAGE_UP;   return; /* Extended keyboard */
    case 0x79: out->special = (u16)WP_KEY_PAGE_DOWN; return;
    case 0x7A: out->special = (u16)WP_KEY_F1;        return;
    case 0x78: out->special = (u16)WP_KEY_F2;        return;
    case 0x63: out->special = (u16)WP_KEY_F3;        return;
    case 0x76: out->special = (u16)WP_KEY_F4;        return;
    case 0x60: out->special = (u16)WP_KEY_F5;        return;
    case 0x61: out->special = (u16)WP_KEY_F6;        return;
    case 0x62: out->special = (u16)WP_KEY_F7;        return;
    case 0x64: out->special = (u16)WP_KEY_F8;        return;
    case 0x65: out->special = (u16)WP_KEY_F9;        return;
    case 0x6D: out->special = (u16)WP_KEY_F10;       return;
    default: break;
    }

    /* A control character is a Control combination only when Control is
       held. Otherwise it is the key itself, under a key code the table
       above does not list -- the original Mac Plus keyboard's arrows, for
       one, are not the Extended Keyboard's 0x7B-0x7E -- and its character
       code says which: Right Arrow's 0x1D read as Ctrl+], Font Size, and
       a Mac IIci under BasiliskII opened the Font Size dialog on every
       arrow key the CI gate sent. */
    if (ch < 0x20 && (e->modifiers & (ControlKey | rightControlKey)) == 0) {
        switch (ch) {
        case 0x1C: out->special = (u16)WP_KEY_LEFT;      return;
        case 0x1D: out->special = (u16)WP_KEY_RIGHT;     return;
        case 0x1E: out->special = (u16)WP_KEY_UP;        return;
        case 0x1F: out->special = (u16)WP_KEY_DOWN;      return;
        case 0x1B: out->special = (u16)WP_KEY_ESCAPE;    return;
        case 0x0D: case 0x03: out->special = (u16)WP_KEY_ENTER; return;
        case 0x09: out->special = (u16)WP_KEY_TAB;       return;
        case 0x08: out->special = (u16)WP_KEY_BACKSPACE; return;
        case 0x0B: out->special = (u16)WP_KEY_PAGE_UP;   return;
        case 0x0C: out->special = (u16)WP_KEY_PAGE_DOWN; return;
        default: break;
        }
    }

    if (ch < 0x20) {
        out->codepoint = (u32)(ch + ('a' - 1));
        out->mods |= (u8)WP_MOD_CTRL;
        return;
    }

    out->codepoint = (u32)ch;
}

static wp_bool mac_dispatch_key(wp_key_event ev)
{
    wp_keymap_outcome outcome;

    /* Help is a whole separate UI mode (Phase 5): while active, every
       key goes to wp_help_view_feed_key instead of vi-mode, full stop,
       until the viewer itself reports a close request (Escape or 'q')
       -- mirrors platform/atari/app_shell.c's/platform/amiga/
       app_shell.c's own wp_dispatch_key/amiga_dispatch_key exactly. F1
       opens it from any mode/state; pressing F1 again while already
       showing help is a harmless no-op rather than resetting the
       user's position. */
    if (g_help_active) {
        if (wp_help_view_feed_key(&g_help_view, ev)) {
            g_help_active = WP_FALSE;
            help_doc_release();
        }
        return WP_FALSE;
    }
    /* No 68k Mac or PC keyboard here has a dedicated HELP key, but the
       portable event exists and costs nothing to honour -- an Apple
       Extended Keyboard II or a future backend may well produce one. */
    if (ev.special == (u16)WP_KEY_HELP) {
        do_help_contents();
        return WP_FALSE;
    }
    /* F1 only means Help when the active scheme does not bind it -- under
       WordPerfect it is Undelete, and swallowing it here is what made
       that unreachable on every backend. */
    if (ev.special == (u16)WP_KEY_F1 &&
        !wp_keymap_claims_f1((wp_keymap_id)g_ctx.keymap_id)) {
        do_help_contents();
        return WP_FALSE;
    }

    if (!g_ctx.doc_loaded) return WP_FALSE;

    {
        wp_pos before = *wp_keymap_cursor(&g_ctx);
        /* A special key has no shortcut byte. The Toolbox gives arrows,
           Escape, Tab and Return control-character codes too -- Right
           Arrow's is 0x1D, Ctrl+]'s, Font Size's shortcut -- and the vi
           arm's shortcut fallback took the raw code at its word: every
           Right Arrow opened Font Size (unseen while the choice dialog
           was a popup that closed at once; a modal one froze the Mac CI
           gate on it). */
        outcome = wp_keymap_feed_key(&g_ctx, ev,
                                     ev.special != (u16)WP_KEY_NONE ? (u8)0 : g_last_ascii);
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
        invoke_action(wp_action_find((wp_action_id)outcome.action_id));
        break;
    default:
        break;
    }

    return g_ctx.quit_requested;
}

/* -- Document rendering (Phase 3): real wp_paragraph_relayout output,
   painted through the real plat_draw_text/plat_measure_text seam
   (metrics_mac.c/draw_mac.c) instead of Phase 2's direct-QuickDraw,
   one-raw-line-per-paragraph bypass -- mirrors platform/amiga/
   app_shell.c's own editor_draw rewrite in M9 T9.2. */

#define WP_DOC_LEFT_MARGIN_PX  6
#define WP_DOC_RIGHT_MARGIN_PX 4
#define WP_DOC_TOP_MARGIN_PX   8
#define WP_DOC_MIN_CONTENT_PX  20

/* WP_TRUE if (run, offset) falls within [line->start_run,start_offset)
   .. [line->end_run,end_offset] -- used to find which of a paragraph's
   real wrapped lines the vi-mode cursor is currently sitting on, now
   that a paragraph can genuinely be more than one line. Mirrors
   platform/amiga/app_shell.c's line_contains_pos exactly. */
static wp_bool line_contains_pos(const wp_line *line, u32 run, u32 offset)
{
    if (run < line->start_run || run > line->end_run) return WP_FALSE;
    if (run == line->start_run && offset < line->start_offset) return WP_FALSE;
    if (run == line->end_run && offset > line->end_offset) return WP_FALSE;
    return WP_TRUE;
}

/* Phase 5: shared by the status bar and the help hint bar/body text
   below -- both need "how tall is one line of some font, in pixels"
   from real plat_font_metrics_get, never a hardcoded guess. Mirrors
   platform/atari/app_shell.c's/platform/amiga/app_shell.c's own
   font_line_height_px/amiga_font_line_height_px exactly. */
static i32 mac_font_line_height_px(i32 size_twips)
{
    plat_font *font;
    plat_font_metrics fm;
    i32 h_px;

    if (plat_font_open((const u8 *)"", 0, size_twips, 0, &font) != WP_OK) return 0;
    plat_font_metrics_get(font, &fm);
    h_px = mac_twips_to_px(fm.ascent + fm.descent + fm.leading);
    plat_font_close(font);
    return h_px;
}

static i32 statusline_height_px(void)
{
    return mac_font_line_height_px(WP_MAC_STATUSLINE_SIZE_TWIPS);
}

/* The ruler bar along the top of the window (rulerbar.h); the Mac's
   pixels are square, so the icons are their full sixteen rows. A window
   too short for the bar and a few lines of text gets none. */
/* Page view's x conversions, for the ruler over the page (pagecanvas.h). */
static i32 pv_twips_to_x(i32 t) { return wp_pagecanvas_zx(&g_ctx.canvas, t); }
static i32 pv_x_to_twips(i32 x) { return wp_pagecanvas_tx(&g_ctx.canvas, x); }

static wp_bool mac_rulerbar(Rect r, wp_rulerbar *rb)
{
    rb->x = r.left + 2;
    rb->y = r.top + 2;
    rb->w = (i32)(r.right - r.left) - 4;
    rb->icon_rows = 16;
    rb->colors = 2;   /* a plain GrafPort: black and white (draw_mac.c) */
    rb->bevel = WP_FALSE;
    rb->scale = g_ui_scale;
    rb->button_w = 20 * g_ui_scale;
    rb->button_h = 18 * g_ui_scale;
    rb->scale_h = statusline_height_px() + 4 * g_ui_scale;
    rb->origin_x = r.left + WP_DOC_LEFT_MARGIN_PX;
    rb->twips_to_x = mac_twips_to_px;
    rb->x_to_twips = mac_px_to_twips;
    if (g_ctx.page_view && g_ctx.canvas.page_count > 0) {
        /* Page view: the ruler over the page's text column, at its zoom. */
        const wp_pos *cur = wp_keymap_cursor(&g_ctx);
        const wp_section *sec = &g_mac_doc.sections[cur->section < g_mac_doc.section_count ? cur->section : 0];
        i32 pw = wp_pagecanvas_zx(&g_ctx.canvas, sec->page_width);
        rb->origin_x = r.left + (g_ctx.canvas.canvas_w - pw) / 2 - g_ctx.canvas.scroll_x +
                       wp_pagecanvas_zx(&g_ctx.canvas, sec->margin_left);
        rb->twips_to_x = pv_twips_to_x;
        rb->x_to_twips = pv_x_to_twips;
    }
    return (wp_bool)(wp_rulerbar_height(rb) * 3 < (i32)(r.bottom - r.top));
}

/* Where the document's first line goes: below the bar, if there is one. */
static i32 mac_doc_top(Rect r)
{
    wp_rulerbar rb;
    i32 top = r.top + WP_DOC_TOP_MARGIN_PX;

    if (mac_rulerbar(r, &rb)) top += wp_rulerbar_height(&rb) + 2;
    return top;
}

/* Paints the reserved bottom strip showing the active keymap scheme's
   current mode (and, in Command-line mode, the pending buffer being
   typed) -- see platform/common/statusline.h. Mirrors platform/atari/
   app_shell.c's paint_status_line/platform/amiga/app_shell.c's own
   equivalent exactly: always repaints in full, a no-op if no document
   is loaded or the window is too short to fit the bar. */
static void paint_status_line_mac(WindowPtr w, Rect full_rect, i32 bar_h_px)
{
    mac_gc gc;
    plat_font *font;
    wp_vi_status_view view;
    char mode_buf[96];   /* the mode or prompt, then "Page N of M" after its terminator */
    Rect bar;

    if (!g_ctx.doc_loaded || bar_h_px <= 0 || bar_h_px > (i32)(full_rect.bottom - full_rect.top)) return;

    gc.window = w;

    SetRect(&bar, full_rect.left, (short)(full_rect.bottom - bar_h_px),
                  full_rect.right, full_rect.bottom);

    if (plat_font_open((const u8 *)"", 0, WP_MAC_STATUSLINE_SIZE_TWIPS, 0, &font) == WP_OK) {
        /* wp_keymap_get_status_view already folds the Command-line
           buffer into its one composed mode string and leaves
           pending_count/pending_cmd at 0/NULL -- see its own header
           comment for why (no per-mode accessor exists yet that
           wouldn't be more confusing shown alone; a documented, minor
           gap shared with every other backend, not fixed here). */
        wp_keymap_get_status_view(&g_ctx, mode_buf, (u32)sizeof(mode_buf), &view);

        wp_statusline_paint((plat_gc *)&gc, font, (i32)bar.left, (i32)bar.top,
                             (i32)(bar.right - bar.left), bar_h_px, &view);
        plat_font_close(font);
    }
}

/* Paints the help pager full-window (replacing the document body
   entirely while g_help_active is set) plus a small fixed hint bar
   along the bottom, reusing wp_statusline_paint for that hint exactly
   the way platform/atari/app_shell.c's/platform/amiga/app_shell.c's own
   paint_help does. */
static void paint_help_mac(WindowPtr w, Rect full_rect)
{
    mac_gc gc;
    plat_font *body_font;
    i32 hint_bar_h_px, body_h_px, total_h_px;
    i32 x_px, y_px, w_px;

    gc.window = w;

    x_px = full_rect.left;
    y_px = full_rect.top;
    w_px = (i32)(full_rect.right - full_rect.left);
    total_h_px = (i32)(full_rect.bottom - full_rect.top);

    hint_bar_h_px = statusline_height_px();
    if (hint_bar_h_px > total_h_px) hint_bar_h_px = 0;
    body_h_px = total_h_px - hint_bar_h_px;
    if (body_h_px < 0) body_h_px = 0;

    if (plat_font_open((const u8 *)"", 0, WP_MAC_HELP_BODY_SIZE_TWIPS, 0, &body_font) == WP_OK) {
        /* wp_help_view_paint positions text by BASELINE (plat_draw_text's
           own convention) -- ascent_px tells it where row 0's baseline
           sits below the viewport's own top edge (see help_view.h's own
           comment for the real bug this fixes if omitted). */
        plat_font_metrics body_fm;
        i32 body_ascent_px = 0;
        i32 body_line_h_px = mac_font_line_height_px(WP_MAC_HELP_BODY_SIZE_TWIPS);

        if (plat_font_metrics_get(body_font, &body_fm) == WP_OK) {
            body_ascent_px = mac_twips_to_px(body_fm.ascent);
        }
        wp_help_view_paint((plat_gc *)&gc, body_font, x_px, y_px, w_px, body_h_px,
                            mac_px_to_twips(w_px), body_line_h_px, body_ascent_px, &g_help_view);
        plat_font_close(body_font);
    }

    if (hint_bar_h_px > 0) {
        plat_font *hint_font;
        wp_vi_status_view view;
        static const u8 hint[] = "HELP -- j/k select, Enter follow, Backspace back, Esc/q close";

        if (plat_font_open((const u8 *)"", 0, WP_MAC_STATUSLINE_SIZE_TWIPS, 0, &hint_font) == WP_OK) {
            view.mode_label_utf8 = hint;
            view.mode_label_len = (u32)(sizeof(hint) - 1);
            view.pending_count = 0;
            view.pending_cmd_utf8 = NULL;
            view.pending_cmd_len = 0;
            view.where_utf8 = NULL;
            view.where_len = 0;
            wp_statusline_paint((plat_gc *)&gc, hint_font, x_px, y_px + total_h_px - hint_bar_h_px,
                                 w_px, hint_bar_h_px, &view);
            plat_font_close(hint_font);
        }
    }
}

/* Page view (pagecanvas.h): the pages as they print, drawn by the page
   printer, then the caret and the selection over them; the ruler over
   the page. The view follows the caret until a scroll bar moves it
   (mac_track_bar). */
static void pv_invert(void *user, i32 cx, i32 cy, i32 w, i32 h)
{
    const Rect *o = (const Rect *)user;
    Rect hl;
    SetRect(&hl, (short)(o->left + cx), (short)(o->top + cy), (short)(o->left + cx + w), (short)(o->top + cy + h));
    InvertRect(&hl);
}

static void draw_page_view(WindowPtr w, mac_gc *gc, Rect r, short doc_bottom)
{
    wp_pagecanvas *c = &g_ctx.canvas;
    i32 top = mac_doc_top(r), cx, cy, ch;
    wp_selection sel;
    Rect origin;

    (void)w;
    (void)wp_pagecanvas_update(c, &g_mac_doc, (i32)(r.right - r.left), (i32)doc_bottom - top);
    if (!g_ctx.view.manual) (void)wp_pagecanvas_follow(c, &g_mac_doc, wp_keymap_cursor(&g_ctx));
    {
        wp_rulerbar rb;
        plat_font *bar_font;
        plat_font_metrics bfm;

        if (mac_rulerbar(r, &rb) &&
            plat_font_open((const u8 *)"", 0, WP_MAC_STATUSLINE_SIZE_TWIPS, 0, &bar_font) == WP_OK) {
            plat_font_metrics_get(bar_font, &bfm);
            wp_rulerbar_paint((plat_gc *)gc, bar_font, mac_twips_to_px(bfm.ascent), &rb, &g_ctx);
            plat_font_close(bar_font);
        }
    }
    wp_pagecanvas_paint(c, &g_mac_doc, (plat_gc *)gc, r.left, top, r.left, top,
                        (i32)(r.right - r.left), (i32)doc_bottom - top);
    origin.left = (short)(r.left - c->scroll_x);
    origin.top = (short)(top - c->scroll_y);
    if (wp_pagecanvas_caret(c, &g_mac_doc, wp_keymap_cursor(&g_ctx), &cx, &cy, &ch)) {
        Rect mark;
        SetRect(&mark, (short)(origin.left + cx), (short)(origin.top + cy),
                (short)(origin.left + cx + 2), (short)(origin.top + cy + ch));
        PaintRect(&mark);
    }
    if (wp_keymap_selection(&g_ctx, &sel)) wp_pagecanvas_selection(c, &g_mac_doc, sel, pv_invert, &origin);
    wp_picdrag_paint(&g_ctx, (plat_gc *)gc, r.left, top, r.left, top,
                     (i32)(r.right - r.left), (i32)doc_bottom - top);
}

/* The line being drawn, placed for this screen (screenline.h); static,
   as it is 2 KB. */
static wp_screenline g_mac_sl;
static wp_screen_fonts g_mac_sfonts;

static void draw_content(WindowPtr w)
{
    u16 sl_k = 0;   /* the next screenline word to look for */
    mac_gc gc;
    Rect r;
    short y;
    wp_line_walk walk;
    u32 top_page;
    i32 view_top;
    short doc_bottom;
    i32 bar_h_px;
    i32 content_width_px;
    i32 content_width_twips;
    u32 si, pi, li;
    u32 flat = 0;   /* display-line index, the viewport's unit (viewport.h) */
    wp_paint_passes passes;
    u16 pass;
    plat_font *font = NULL;
    wp_cstyle cached_style = 0;
    wp_bool have_font = WP_FALSE;
    i32 own_ascent_tw = 0;   /* the run's face's ascent; its baseline is the line's */
    u16 run_flags = 0;
    u8 text_r = 0, text_g = 0, text_b = 0;
    wp_selection sel;
    wp_pos sel_from, sel_to;
    wp_bool have_sel = WP_FALSE;

    r = mac_content_rect(w);
    EraseRect(&r);

    if (g_help_active) {
        paint_help_mac(w, r);
        return;
    }

    if (!g_ctx.doc_loaded) {
        return;
    }
    have_sel = wp_keymap_selection(&g_ctx, &sel);

    /* Reserve a bottom strip for the status line (Phase 5), the same
       way platform/atari/app_shell.c's/platform/amiga/app_shell.c's own
       redraw_window does -- the document body lays out and paints only
       within the reduced area; the strip itself is painted separately,
       below, against the FULL window rect. */
    bar_h_px = statusline_height_px();
    if (bar_h_px > (i32)(r.bottom - r.top)) bar_h_px = 0;
    doc_bottom = (short)(r.bottom - bar_h_px);

    /* Real per-window pixel width, converted through the SAME twips<->px
       ratio metrics_mac.c uses for measurement -- Phase 3's real point,
       "on-screen wrap matches engine layout," only holds if layout and
       paint agree on this number. */
    content_width_px = (i32)(r.right - r.left) - WP_DOC_LEFT_MARGIN_PX - WP_DOC_RIGHT_MARGIN_PX;
    if (content_width_px < WP_DOC_MIN_CONTENT_PX) content_width_px = WP_DOC_MIN_CONTENT_PX;
    content_width_twips = mac_px_to_twips(content_width_px);

    /* Unconditional, because the previous gate ("relayout only on a
       resize or a whole-document replace") could not see a KEYSTROKE
       edit at all: nothing in the engine's edit path (vimode.c/edit.c)
       or platform/common/keymap.c relayouts after an edit -- it only
       sets para->layout_dirty. So typed text landed in the model as a
       real wp_run byte edit while this loop kept walking a STALE
       para->layout that didn't know about the new bytes. relayout_document
       consults layout_dirty itself, so a redraw that changed nothing
       still does no measuring. platform/dos/app_shell.c already carried
       this fix; Mac, Amiga and Atari never got it. */
    relayout_document(g_ctx.page_view ? 0 : content_width_twips);   /* page view: the page's column */

    gc.window = w;

    if (g_ctx.page_view) {
        draw_page_view(w, &gc, r, doc_bottom);
        paint_status_line_mac(w, r, bar_h_px);
        return;
    }

    {
        wp_rulerbar rb;
        plat_font *bar_font;
        plat_font_metrics bfm;

        if (mac_rulerbar(r, &rb) &&
            plat_font_open((const u8 *)"", 0, WP_MAC_STATUSLINE_SIZE_TWIPS, 0, &bar_font) == WP_OK) {
            plat_font_metrics_get(bar_font, &bfm);
            wp_rulerbar_paint((plat_gc *)&gc, bar_font, mac_twips_to_px(bfm.ascent), &rb, &g_ctx);
            plat_font_close(bar_font);
        }
    }
    y = (short)mac_doc_top(r);

    /* The view follows the caret before anything is painted, so a
       keystroke that moved it below the window scrolls the document up
       here (viewport.h). relayout_document above left the layouts
       current. */
    g_ctx.view.view_h_px = (i32)doc_bottom - (i32)y;
    wp_viewport_follow_cursor(&g_ctx.view, &g_mac_doc, wp_keymap_cursor(&g_ctx));

    view_top = (i32)y;
    wp_line_walk_start_view(&walk, view_top, &g_mac_doc, g_ctx.view.top_line, mac_twips_to_px, &top_page);
    /* Frames behind the text, the text, frames in front: one walk per
       stacking pass (pageview.h; a document without frames has one).
       The pass loop is not indented, to keep the walk below as it was. */
    wp_paint_passes_init(&g_mac_doc, &passes);
    for (pass = 0; pass < passes.count; pass++) {
    if (pass > 0) {
        flat = 0;
        wp_line_walk_start_view(&walk, view_top, &g_mac_doc, g_ctx.view.top_line, mac_twips_to_px, &top_page);
    }
    for (si = 0; si < g_mac_doc.section_count && walk.y <= doc_bottom; si++) {
        wp_section *sec = wp_document_section_get(&g_mac_doc, si);
        u32 pc = (sec != NULL) ? sec->para_count : 0;

        for (pi = 0; pi < pc && walk.y <= doc_bottom; pi++) {
            wp_paragraph *para = wp_section_paragraph_get(sec, pi);
            wp_paragraph_layout *layout = (wp_paragraph_layout *)para->layout;
            const wp_para_style *pstyle = wp_document_pstyle_get(&g_mac_doc, para->style);
            u8 align = (pstyle != NULL) ? pstyle->align : WP_ALIGN_LEFT;
            wp_bool is_cursor_para =
                (wp_keymap_cursor(&g_ctx)->section == si &&
                 wp_keymap_cursor(&g_ctx)->paragraph == pi) ? WP_TRUE : WP_FALSE;
            u32 cursor_line_index = 0;

            if (layout == NULL) continue;

            if (is_cursor_para && layout->line_count > 0) {
                cursor_line_index = layout->line_count - 1; /* fallback: last line */
                for (li = 0; li < layout->line_count; li++) {
                    if (line_contains_pos(&layout->lines[li], wp_keymap_cursor(&g_ctx)->run,
                                           wp_keymap_cursor(&g_ctx)->offset)) {
                        cursor_line_index = li;
                        break;
                    }
                }
            }

            for (li = 0; li < layout->line_count && walk.y <= doc_bottom; li++) {
                wp_line *line = &layout->lines[li];
                i32 x_px = r.left + WP_DOC_LEFT_MARGIN_PX;
                i32 line_origin_px;
                short text_y;
                i32 text_h_px;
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
                y = (short)wp_line_walk_next(&walk, line, mac_twips_to_px);
                /* Stacking (pageview.h): each pass draws only its own lines. */
                if (!wp_paint_in_pass(&g_mac_doc, para, &passes, pass)) continue;
                /* A frame line outside the view is not drawn: it may sit
                   above the text, under the bar, or below it. */
                if ((line->flags & WP_LINE_FRAME) && ((i32)y < view_top || (i32)y > (i32)doc_bottom)) continue;
                if (line->flags & WP_LINE_ROW_FIRST) {
                    wp_border_draw_row((plat_gc *)&gc, wp_document_trow_get(&g_mac_doc, para->trow),
                                       line->row_h_twips,
                                       (wp_bool)(pi > 0 && sec->paras[pi - 1].trow != 0 && flat > g_ctx.view.top_line + 1),
                                       r.left + WP_DOC_LEFT_MARGIN_PX, y,
                                       mac_twips_to_px, mac_twips_to_px, r.left, r.right);
                }

                /* Indent and alignment are the layout's (wp_line.x_twips);
                   the text sits text_top_twips into the line's box, which
                   also holds the paragraph's spacing. */
                x_px += mac_twips_to_px(line->cell_x0 + line->x_twips);
                line_origin_px = x_px;   /* the fragment walk below advances x_px past it */
                text_y = (short)(y + mac_twips_to_px(line->text_top_twips));
                text_h_px = mac_twips_to_px(line->text_height_twips);
                if (line->page_start && line->page > 0) {
                    wp_pageview_draw_break((plat_gc *)&gc, r.left, y, r.right - r.left);
                }
                {   /* the paragraph's border and shading, under its text */
                    wp_border_slice bs;
                    if (wp_line_border_slice(&g_mac_doc, para, line, (wp_bool)(li == 0),
                                             (wp_bool)(li == layout->line_count - 1),
                                             layout->wrap_twips, &bs)) {
                        wp_border_draw_slice((plat_gc *)&gc, &bs,
                                             r.left + WP_DOC_LEFT_MARGIN_PX + mac_twips_to_px(line->cell_x0), y,
                                             mac_twips_to_px, mac_twips_to_px, r.left, r.right);
                    }
                }

                /* M15 T15.6: an image paragraph's single line has no run
                   bytes to fragment -- paint its real indexed-bitmap
                   content (read back from blob_path on demand, per
                   services/spell.c's own "stream from disk, don't load
                   the model whole" precedent), dithered down to this
                   backend's hard-capped 1-bit tier, and move straight to
                   the next line, skipping the fragment-walk/font-cache/
                   cursor-marker logic below entirely. Falls back to a
                   solid palette[0] rect if the cache file can't be read,
                   rather than drawing nothing at all. */
                if (para->kind == (u8)WP_PARA_IMAGE) {
                    const wp_image_desc *img = wp_document_image_get(&g_mac_doc, para->image);

                    if (img != NULL && WP_IMAGE_IS_DRAWING(img)) {
                        /* A drawing, at this screen's own resolution. */
                        (void)wp_paint_drawing((plat_gc *)&gc, &g_mac_doc, img, x_px, text_y,
                                               mac_twips_to_px(line->width_twips), text_h_px);
                    } else if (img != NULL && img->palette_count > 0) {
                        i32 w_px = mac_twips_to_px(line->width_twips);
                        i32 h_px = text_h_px;   /* the picture, not its spacing */
                        wp_bool drew_real = WP_FALSE;

                        if (img->blob_path.length > 0 && img->blob_path.length < 256) {
                            char ipath[256];
                            const u8 *span_bytes = wp_strpool_get(&g_mac_doc.strings, img->blob_path);
                            plat_file *imgf;

                            memcpy(ipath, span_bytes, img->blob_path.length);
                            ipath[img->blob_path.length] = '\0';

                            if (plat_file_open(ipath, PLAT_FILE_READ, &imgf) == WP_OK) {
                                u32 row_bytes = ((u32)img->width_px + 1u) / 2u;
                                u32 packed_len = row_bytes * (u32)img->height_px;
                                u8 *ipixels = (u8 *)mem_alloc(packed_len);

                                if (ipixels != NULL) {
                                    u32 read_len;
                                    if (plat_file_read(imgf, ipixels, packed_len, &read_len) == WP_OK &&
                                        read_len == packed_len) {
                                        if (plat_draw_image((plat_gc *)&gc, x_px, text_y, w_px, h_px,
                                                             ipixels, img->width_px, img->height_px,
                                                             img->palette, img->palette_count) == WP_OK) {
                                            drew_real = WP_TRUE;
                                        }
                                    }
                                    mem_free(ipixels);
                                }
                                plat_file_close(imgf);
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
                    &g_mac_doc, para, line, align, (wp_bool)(li == layout->line_count - 1),
                    line->avail_twips);
                /* Where the words go on this screen (screenline.h). */
                wp_screenline_build(&g_mac_sl, &g_mac_doc, para, line, align, extra_twips,
                                    wp_screenline_measure_screen, &g_mac_sfonts);
                sl_k = 0;

                wp_line_fragment_iter_init(&iter, line);
                while (wp_line_next_fragment(&g_mac_doc, para, line, &iter, &frag)) {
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
                        /* Its leader (M30 T30.5), in the face of the text before it. */
                        if (frag.leader != (u8)WP_LEADER_NONE && font != NULL) {
                            u8 ch = wp_tab_leader_char(frag.leader);
                            i32 cw = 0, start = 0;
                            u32 n = 0;
                            const u8 *fill;
                            cw = wp_dev_leader_char_twips(font, ch);
                            fill = wp_tab_leader_fill(frag.leader, frag.tab_twips, cw, &n, &start);
                            if (fill != NULL)
                                wp_dev_text((plat_gc *)&gc, font, NULL, NULL, x_px + mac_twips_to_px(start),
                                            text_y + mac_twips_to_px(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                            mac_twips_to_px((i32)n * cw), 0, fill, n, text_r, text_g, text_b);
                        }
                        x_px += mac_twips_to_px(frag.tab_twips);
                        continue;
                    }
                    if (run == NULL) continue;
                    bytes = wp_strpool_get(&g_mac_doc.strings, run->text);
                    if (bytes == NULL) continue;

                    if (!have_font || run->style != cached_style) {
                        const wp_char_style *cs = wp_document_cstyle_get(&g_mac_doc, run->style);

                        if (cs != NULL) {
                            plat_font_metrics fm;

                            /* Clear `font` between the close and the open:
                               plat_font_open does NOT write *out when it
                               fails (WP_NOMEM), so leaving the old value in
                               place made plat_font_metrics_get read freed
                               memory and the plat_font_close after this loop
                               free the same block twice. Same fix applied to
                               all four backends. */
                            if (font != NULL) {
                                plat_font_close(font);
                                font = NULL;
                            }
                            have_font = WP_FALSE;
                            if (wp_cstyle_font_open(&g_mac_doc, cs, &font) == WP_OK &&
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
                                font = NULL;
                            }
                        }
                    }

                    if (frag_len == 0 || font == NULL) continue;

                    plat_measure_text(font, bytes + frag.byte_start, frag_len, &frag_width_twips);

                    if (!frag.is_space) {
                        /* The word held to its laid-out width (devout.h),
                           where screenline placed it. */
                        const wp_screen_word *sw = wp_screenline_word(&g_mac_sl, &sl_k,
                                                                      frag.run_index, frag.byte_start);
                        i32 ink_tw = sw != NULL ? sw->ink_full : wp_dev_ink_twips(font, bytes + frag.byte_start, frag_len);
                        g_mac_painted_frags++;
                        wp_dev_text_fit((plat_gc *)&gc, font, NULL, NULL,
                                        sw != NULL ? line_origin_px + mac_twips_to_px(sw->screen_x) : x_px,
                                        text_y + mac_twips_to_px(wp_run_baseline_twips(line, run_flags, own_ascent_tw)),
                                        mac_twips_to_px(frag_width_twips), 0, ink_tw >= 0 ? mac_twips_to_px(ink_tw) : 0,
                                        bytes + frag.byte_start, frag_len, text_r, text_g, text_b);
                    }

                    x_px += mac_twips_to_px(frag_width_twips);
                    if (frag.is_space) x_px += mac_twips_to_px(extra_twips);
                }

                /* The caret x used to be a hardcoded r.left + 2: the guard
                   picked the right LINE, but nothing ever derived a column
                   from the cursor's run/offset, so the marker sat at the
                   left margin no matter where the cursor really was. That
                   was the only caret feedback this backend has, and it
                   read as a broken feature rather than a misplaced marker
                   -- searching "/quit" moved the cursor correctly but drew
                   the caret at the start of the paragraph while the match
                   was near the end of its second line, which looked like
                   the search itself had failed. wp_line_cursor_x_twips
                   does the fragment walk (shared, host-tested, and
                   justify-aware, so a JUSTIFY line's stretched gaps count
                   the same way this loop's own extra_twips advance does). */
                if (is_cursor_para && li == cursor_line_index) {
                    Rect mark;
                    i32 caret_px = line_origin_px + mac_twips_to_px(
                        wp_screenline_x(&g_mac_sl, wp_line_cursor_x_twips(&g_mac_doc, para, line,
                                                wp_keymap_cursor(&g_ctx)->run,
                                                wp_keymap_cursor(&g_ctx)->offset,
                                                extra_twips)));

                    /* y is the line's TOP -- the draw loop above derives
                       its baseline as y + the line's ascent. The old rect spanned
                       (y - ascent)..(y + 2), which is the correct
                       shape measured from a BASELINE, so the caret was
                       painted one full ascent above the line it marks:
                       visible in this fix's own before/after screenshots
                       as a bar floating in the gap above the text.
                       Same shape, re-anchored to the line top. */
                    SetRect(&mark, (short)caret_px, text_y,
                                    (short)(caret_px + 3), (short)(text_y + mac_twips_to_px(line->text_ascent_twips) + 2));
                    PaintRect(&mark);
                }

                /* The selection, inverted over this line's selected
                   part (selspan.h), measured as the caret is; after
                   the caret, so a caret inside it shows inverted. */
                if (have_sel && wp_selspan_for_line(sel, si, pi, line, &sel_from, &sel_to)) {
                    i32 hx0 = line_origin_px + mac_twips_to_px(
                        wp_screenline_x(&g_mac_sl, wp_line_cursor_x_twips(&g_mac_doc, para, line, sel_from.run, sel_from.offset, extra_twips)));
                    i32 hx1 = line_origin_px + mac_twips_to_px(
                        wp_screenline_x(&g_mac_sl, wp_line_cursor_x_twips(&g_mac_doc, para, line, sel_to.run, sel_to.offset, extra_twips)));
                    Rect hl;

                    if (hx1 > hx0) {
                        SetRect(&hl, (short)hx0, text_y, (short)hx1,
                                (short)(text_y + text_h_px));
                        InvertRect(&hl);
                    }
                }

            }
        }
    }
    }   /* the stacking passes */

    if (font != NULL) plat_font_close(font);
    wp_screen_fonts_close(&g_mac_sfonts);

    paint_status_line_mac(w, r, bar_h_px);

}

/* A bar set to `pos` of `max` (pixels or lines), in units small enough
   for a control's 16 bits, dimmed when there is nowhere to go; each
   call changes only what moved, since every change redraws the bar. */
static void mac_set_bar(ControlHandle c, i32 *unit, i32 pos, i32 max)
{
    i32 u = 1;
    short hilite;

    if (c == NULL) return;
    if (max < 0) max = 0;
    if (pos < 0) pos = 0;
    if (pos > max) pos = max;
    while (max / u > 32000) u *= 2;
    *unit = u;
    if (GetControlMaximum(c) != (short)(max / u)) SetControlMaximum(c, (short)(max / u));
    if (GetControlValue(c) != (short)(pos / u)) SetControlValue(c, (short)(pos / u));
    hilite = (short)(max > 0 ? 0 : 255);
    if ((**c).contrlHilite != hilite) HiliteControl(c, hilite);
}

/* The bars after a paint, which has just settled the view (draw_content
   follows the caret first). */
static void mac_update_bars(void)
{
    if (!g_ctx.doc_loaded || g_help_active) {
        mac_set_bar(g_vbar, &g_bar_unit_v, 0, 0);
        mac_set_bar(g_hbar, &g_bar_unit_h, 0, 0);
    } else if (g_ctx.page_view) {
        const wp_pagecanvas *c = &g_ctx.canvas;
        mac_set_bar(g_vbar, &g_bar_unit_v, c->scroll_y, c->canvas_h - c->view_h);
        mac_set_bar(g_hbar, &g_bar_unit_h, c->scroll_x, c->canvas_w - c->view_w);
    } else {
        mac_set_bar(g_vbar, &g_bar_unit_v, (i32)g_ctx.view.top_line,
                    (i32)wp_viewport_max_top(&g_ctx.view, &g_mac_doc));
        mac_set_bar(g_hbar, &g_bar_unit_h, 0, 0);
    }
}

static void draw_document(WindowPtr w)
{
    SetPort(w);
    BeginUpdate(w);
    draw_content(w);
    mac_update_bars();
    DrawControls(w);
    DrawGrowIcon(w);
    EndUpdate(w);
}

/* The content painted now, not at the next update event: a bar being
   held down scrolls as it is held. */
static void mac_redraw_now(void)
{
    Rect r = mac_content_rect(g_win);
    InvalRect(&r);
    draw_document(g_win);
}

/* A press on a bar's arrow or its grey: a line's worth or a window's,
   as the ST's window arrows (platform/atari/app_shell.c, WM_ARROWED).
   Scrolled by hand, the view stays put until the next keystroke. */
static void mac_scroll_part(ControlHandle bar, short part)
{
    wp_bool vert = (wp_bool)(bar == g_vbar);
    i32 d = 0;

    if (!g_ctx.doc_loaded || g_help_active) return;
    if (g_ctx.page_view) {
        wp_pagecanvas *c = &g_ctx.canvas;
        i32 line = statusline_height_px();
        i32 page = (vert ? c->view_h : c->view_w) - line;
        switch (part) {
        case inUpButton:   d = -line; break;
        case inDownButton: d = line;  break;
        case inPageUp:     d = -page; break;
        case inPageDown:   d = page;  break;
        default: return;
        }
        wp_pagecanvas_scroll_by(c, vert ? 0 : d, vert ? d : 0);
        g_ctx.view.manual = WP_TRUE;
    } else if (vert) {
        i32 page = (i32)wp_viewport_page_lines(&g_ctx.view, &g_mac_doc);
        switch (part) {
        case inUpButton:   d = -1;    break;
        case inDownButton: d = 1;     break;
        case inPageUp:     d = -page; break;
        case inPageDown:   d = page;  break;
        default: return;
        }
        wp_viewport_scroll_by(&g_ctx.view, &g_mac_doc, d);
    } else {
        return;
    }
    mac_redraw_now();
}

static pascal void mac_bar_action(ControlHandle bar, INTEGER part)
{
    if (part != 0) mac_scroll_part(bar, (short)part);
}

/* A press on a bar: the arrows and the grey repeat while held; the
   thumb is dragged as the Control Manager draws it, and the view goes
   where it was let go. */
static void mac_track_bar(ControlHandle bar, short part, Point pt)
{
    if (part == inThumb) {
        if (TrackControl(bar, pt, NULL) == inThumb && g_ctx.doc_loaded && !g_help_active) {
            if (g_ctx.page_view) {
                wp_pagecanvas *c = &g_ctx.canvas;
                if (bar == g_vbar)
                    wp_pagecanvas_scroll_to(c, c->scroll_x, (i32)GetControlValue(bar) * g_bar_unit_v);
                else
                    wp_pagecanvas_scroll_to(c, (i32)GetControlValue(bar) * g_bar_unit_h, c->scroll_y);
                g_ctx.view.manual = WP_TRUE;
            } else if (bar == g_vbar) {
                wp_viewport_scroll_to(&g_ctx.view, &g_mac_doc, (u32)GetControlValue(bar) * (u32)g_bar_unit_v);
            }
            mac_redraw_now();
        }
    } else {
        (void)TrackControl(bar, pt, NewControlActionUPP(mac_bar_action));
    }
}

/* A click in the content area: the caret goes to the nearest character
   boundary (wp_viewport_hit_test, measured the way the caret is
   painted, so click and caret agree to the pixel); with Shift held it
   extends the selection there instead. */
/* A press on the ruler: follow the mouse while the button is down,
   repainting just the ruler strip with the marker where it would go,
   and apply it on release (rulerbar.h). The window is in front -- the
   press was in it -- so its port is drawn into directly. */
static void mac_ruler_drag(const wp_rulerbar *rb, Point start)
{
    wp_rulerbar_drag d;
    mac_gc gc;
    plat_font *font = NULL;
    plat_font_metrics fm;
    i32 ascent = 0;
    Point pt, last = start;

    if (!wp_rulerbar_drag_begin(rb, &g_ctx, (i32)start.h, (i32)start.v, &d)) return;
    gc.window = g_win;
    if (plat_font_open((const u8 *)"", 0, WP_MAC_STATUSLINE_SIZE_TWIPS, 0, &font) == WP_OK &&
        plat_font_metrics_get(font, &fm) == WP_OK) ascent = mac_twips_to_px(fm.ascent);
    while (StillDown()) {
        GetMouse(&pt);   /* local to g_win, the current port */
        if (pt.h == last.h && pt.v == last.v) continue;
        last = pt;
        if (wp_rulerbar_drag_move(rb, &d, (i32)pt.h, (i32)pt.v) && font != NULL)
            wp_rulerbar_paint_scale((plat_gc *)&gc, font, ascent, rb, &g_ctx, &d);
    }
    if (font != NULL) plat_font_close(font);
    (void)wp_rulerbar_drag_end(&g_ctx, &d);
}

/* A press on a picture in page view (picdrag.h): its outline follows the
   mouse until the button is up. The window's own port, clipped to the
   page's area so the outline stays off the ruler and the status strip.
   WP_FALSE when the press is not on one. */
static wp_bool mac_picture_drag(Rect cr, short doc_bottom, Point start)
{
    wp_picdrag d;
    Rect origin, area = cr;
    RgnHandle old;
    Point pt, last = start;

    area.top = (short)mac_doc_top(cr);
    area.bottom = doc_bottom;
    origin.left = (short)(cr.left - g_ctx.canvas.scroll_x);
    origin.top = (short)(area.top - g_ctx.canvas.scroll_y);
    if (!wp_picdrag_begin(&g_ctx, (i32)start.h - origin.left, (i32)start.v - origin.top, &d)) return WP_FALSE;
    old = NewRgn();
    if (old != NULL) GetClip(old);
    ClipRect(&area);
    while (StillDown()) {
        GetMouse(&pt);
        if (pt.h == last.h && pt.v == last.v) continue;
        last = pt;
        wp_picdrag_move(&g_ctx, &d, (i32)pt.h - origin.left, (i32)pt.v - origin.top, pv_invert, &origin);
    }
    (void)wp_picdrag_end(&g_ctx, &d, pv_invert, &origin);
    if (old != NULL) { SetClip(old); DisposeRgn(old); }
    return WP_TRUE;
}

static void mac_click(Point where, wp_bool extend)
{
    Point pt = where;
    wp_pos pos;
    i32 bar_h_px;
    Rect cr;

    if (!g_ctx.doc_loaded || g_help_active || (g_content_width_twips <= 0 && !g_ctx.page_view)) return;
    SetPort(g_win);
    GlobalToLocal(&pt);
    cr = mac_content_rect(g_win);
    bar_h_px = statusline_height_px();
    if (pt.v >= cr.bottom - bar_h_px) return;   /* the status strip */

    /* The ruler bar: a button runs its action as the menu would, a press
       on the ruler drags a marker or clicks a tab stop in or out. The caller
       invalidates the window, and the redraw relays out. */
    {
        wp_rulerbar rb;
        if (mac_rulerbar(cr, &rb) && pt.v < rb.y + wp_rulerbar_height(&rb)) {
            wp_rulerbar_hit hit;
            if (wp_rulerbar_hit_test(&rb, (i32)pt.h, (i32)pt.v, &hit)) {
                if (hit.kind == (u8)WP_RULERBAR_BUTTON) invoke_action(wp_action_find(hit.action));
                else if (hit.kind == (u8)WP_RULERBAR_RULER) mac_ruler_drag(&rb, pt);
            }
            return;
        }
    }

    if (g_ctx.page_view) {
        /* Page view: the click on the canvas, as the pages lie. */
        if (!extend && mac_picture_drag(cr, (short)(cr.bottom - bar_h_px), pt)) return;
        if (wp_pagecanvas_hit(&g_ctx.canvas, &g_mac_doc, (i32)pt.h - cr.left + g_ctx.canvas.scroll_x,
                              (i32)pt.v - mac_doc_top(cr) + g_ctx.canvas.scroll_y, &pos)) {
            wp_keymap_click(&g_ctx, pos, extend);
        }
        return;
    }
    if (!wp_viewport_hit_test(&g_ctx.view, &g_mac_doc, g_content_width_twips,
                              (i32)pt.h - WP_DOC_LEFT_MARGIN_PX, (i32)pt.v - mac_doc_top(cr),
                              mac_px_to_twips, mac_twips_to_px, &pos)) return;
    wp_keymap_click(&g_ctx, pos, extend);
}

/* -- Window/menu construction + event loop ---------------------------
   No .r resource file (see this section's own top comment) -- the
   window is a plain NewWindow, matching Retro68's own WDEF sample's
   MakeNewWindow (Samples/WDEF/wdefshell.c), which builds a real
   document window the identical resource-free way. */

/* ------------------------------------------------------------------
   CI hook (T169) -- identical contract to platform/atari/app_shell.c's
   and platform/dos/app_shell.c's own pairs; see the Atari file for why
   the marker carries a heartbeat COUNT plus a painted-fragment count
   rather than being a one-shot "alive" file.

   "Unix:<name>" resolves to the ExtFS share regardless of vRefNum (see
   platform/mac/file_mac.c's own comment, confirmed empirically during
   M12 Phase 0), which is a real host directory -- so both markers are
   read straight off the host filesystem, the same channel
   host/tools/mac/smoke.c's own mac_smoke.out already uses.

   Inert unless the trigger file exists. */
#define WP_MAC_CI_TRIGGER  "Unix:RETROWP.CI"
#define WP_MAC_CI_ALIVE    "Unix:RETROWP.ALV"

/* -- Apple Events: the Finder's "open these documents" ---------------
   A document dropped on RetroWP, or double-clicked once the Finder knows
   its creator, arrives as kAEOpenDocuments with the files as FSSpecs;
   the first is opened as File > Open opens one. The required suite's
   others: open application (nothing to do), print (not yet: refused),
   quit. Installed only where Apple Events exist (System 7, or 6 with the
   extension); 'SIZE' says isHighLevelEventAware (platform/mac/retrowp.r),
   without which none arrive. */

/* An FSSpec as the "Volume:Folder:...:name" path plat_file_open takes:
   the folders found by walking parents up to the volume's root. */
static wp_bool fsspec_path(const FSSpec *fs, char *out, u32 cap)
{
    char tmp[512];
    u32 at = sizeof(tmp) - 1, i;
    long dir = fs->parID;

    tmp[at] = '\0';
    for (i = fs->name[0]; i > 0; i--) { if (at == 0) return WP_FALSE; tmp[--at] = (char)fs->name[i]; }
    while (dir != 1) {   /* fsRtParID: the root's parent */
        CInfoPBRec pb;
        Str63 name;
        memset(&pb, 0, sizeof(pb));
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = fs->vRefNum;
        pb.dirInfo.ioFDirIndex = -1;          /* this directory, by its ID */
        pb.dirInfo.ioDrDirID = dir;
        if (PBGetCatInfoSync(&pb) != noErr) return WP_FALSE;
        if (at == 0) return WP_FALSE;
        tmp[--at] = ':';
        for (i = name[0]; i > 0; i--) { if (at == 0) return WP_FALSE; tmp[--at] = (char)name[i]; }
        dir = pb.dirInfo.ioDrParID;
    }
    if (sizeof(tmp) - 1 - at >= cap) return WP_FALSE;
    memcpy(out, tmp + at, sizeof(tmp) - at);
    return WP_TRUE;
}

static pascal OSErr ae_open_app(const AppleEvent *e, AppleEvent *reply, long refcon)
{
    (void)e; (void)reply; (void)refcon;
    return noErr;
}

static pascal OSErr ae_open_docs(const AppleEvent *e, AppleEvent *reply, long refcon)
{
    AEDescList docs;
    long n = 0;
    FSSpec fs;
    AEKeyword kw;
    DescType type;
    Size got;
    char path[256];
    OSErr err;

    (void)reply; (void)refcon;
    err = AEGetParamDesc((AppleEvent *)e, keyDirectObject, typeAEList, &docs);
    if (err != noErr) return err;
    if (AECountItems(&docs, &n) == noErr && n > 0 &&
        AEGetNthPtr(&docs, 1, typeFSS, &kw, &type, (Ptr)&fs, sizeof(fs), &got) == noErr &&
        fsspec_path(&fs, path, (u32)sizeof(path))) {
        wp_image_sink sink;
        wp_image_cache_sink(&sink, mac_format_image_cache_path, &g_mac_image_cache_counter);
        (void)wp_action_load_file(&g_ctx, path, &sink);
        if (g_win != NULL) InvalRect(&g_win->portRect);
    }
    AEDisposeDesc(&docs);
    return noErr;
}

static pascal OSErr ae_print_docs(const AppleEvent *e, AppleEvent *reply, long refcon)
{
    (void)e; (void)reply; (void)refcon;
    return errAEEventNotHandled;
}

/* Quit from the Finder -- Shut Down, Restart, or another program asking.
   It asks the same unsaved-changes question File > Quit does; it used to
   set g_quit and leave, and Shut Down with a modified document lost it.
   Cancel answers userCanceledErr, which stops the Finder's shut down.
   Brought forward to ask (AEInteractWithUser), as a background program
   must be; if it may not ask, it keeps the work: a recovery copy where
   this machine has one (recovery.h), and otherwise it refuses to quit. */
static pascal OSErr ae_quit(const AppleEvent *e, AppleEvent *reply, long refcon)
{
    (void)e; (void)reply; (void)refcon;
    if (AEInteractWithUser(kAEDefaultTimeout, NULL, NULL) != noErr) {
        wp_image_source src;

        wp_image_cache_source(&src, &g_mac_doc);
        if (!wp_action_term_request(&g_ctx, &src)) return userCanceledErr;
        g_quit = WP_TRUE;
        return noErr;
    }
    wp_action_request_quit(&g_ctx);
    if (!g_ctx.quit_requested) return userCanceledErr;
    g_quit = WP_TRUE;
    return noErr;
}

static wp_bool g_mac_have_ae = WP_FALSE;

#ifndef gestaltAppleEventsPresent
#define gestaltAppleEventsPresent 0   /* Gestalt.h's bit; Retro68's headers lack the name */
#endif

static void install_apple_events(void)
{
    long resp = 0;

    if (Gestalt(gestaltAppleEventsAttr, &resp) != noErr || !(resp & (1L << gestaltAppleEventsPresent))) return;
    AEInstallEventHandler(kCoreEventClass, kAEOpenApplication, NewAEEventHandlerUPP(ae_open_app), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEOpenDocuments, NewAEEventHandlerUPP(ae_open_docs), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEPrintDocuments, NewAEEventHandlerUPP(ae_print_docs), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication, NewAEEventHandlerUPP(ae_quit), 0, false);
    g_mac_have_ae = WP_TRUE;
}

/* The CI gate's document (host/tools/ci_charsheet.sh): an "open <path>"
   line in the trigger file, sent to ourselves as a real kAEOpenDocuments
   so the gate goes through the Finder's own path. */
static void mac_ci_open_named_document(const char *trigger)
{
    plat_file *f;
    char buf[160];
    u32 got = 0, i;
    unsigned char ppath[256];
    FSSpec fs;
    AEAddressDesc self;
    AppleEvent ae, reply;
    AEDescList list;
    ProcessSerialNumber psn;

    if (!g_mac_have_ae) return;
    if (plat_file_open(trigger, PLAT_FILE_READ, &f) != WP_OK) return;
    if (plat_file_read(f, (u8 *)buf, (u32)sizeof(buf) - 1, &got) != WP_OK) got = 0;
    plat_file_close(f);
    buf[got] = '\0';
    if (got < 6 || memcmp(buf, "open ", 5) != 0) return;
    for (i = 5; buf[i] != '\0' && buf[i] != '\r' && buf[i] != '\n'; i++) {}
    buf[i] = '\0';
    c_to_pstr(buf + 5, ppath);
    if (FSMakeFSSpec(0, 0, ppath, &fs) != noErr) return;

    psn.highLongOfPSN = 0;
    psn.lowLongOfPSN = kCurrentProcess;
    if (AECreateDesc(typeProcessSerialNumber, &psn, sizeof(psn), &self) != noErr) return;
    if (AECreateAppleEvent(kCoreEventClass, kAEOpenDocuments, &self, kAutoGenerateReturnID,
                           kAnyTransactionID, &ae) == noErr) {
        if (AECreateList(NULL, 0, false, &list) == noErr) {
            if (AEPutPtr(&list, 1, typeFSS, &fs, sizeof(fs)) == noErr &&
                AEPutParamDesc(&ae, keyDirectObject, &list) == noErr) {
                (void)AESend(&ae, &reply, kAENoReply, kAENormalPriority, kAEDefaultTimeout, NULL, NULL);
            }
            AEDisposeDesc(&list);
        }
        AEDisposeDesc(&ae);
    }
    AEDisposeDesc(&self);
}

static wp_bool mac_ci_mode(void)
{
    plat_file *f;

    if (plat_file_open(WP_MAC_CI_TRIGGER, PLAT_FILE_READ, &f) != WP_OK) return WP_FALSE;
    plat_file_close(f);
    return WP_TRUE;
}

static u32 mac_ci_decimal(char *out, u32 cap, u32 v)
{
    char rev[12];
    u32 rlen = 0, len = 0, i;

    if (v == 0) { if (cap > 0) out[len++] = '0'; return len; }
    while (v > 0 && rlen < (u32)sizeof(rev)) { rev[rlen++] = (char)('0' + (v % 10)); v /= 10; }
    for (i = 0; i < rlen && len < cap; i++) out[len++] = rev[rlen - 1 - i];
    return len;
}

/* Marker payload is "<events> <painted_fragments>\n". */
static void mac_ci_write_alive(void)
{
    char buf[16];
    u32 len;
    plat_file *f;

    if (plat_file_open(WP_MAC_CI_ALIVE, PLAT_FILE_WRITE, &f) != WP_OK) return;
    len = mac_ci_decimal(buf, (u32)sizeof(buf), g_mac_ci_events);
    plat_file_write(f, (const u8 *)buf, len);
    plat_file_write(f, (const u8 *)" ", 1);
    len = mac_ci_decimal(buf, (u32)sizeof(buf), g_mac_painted_frags);
    plat_file_write(f, (const u8 *)buf, len);
    plat_file_write(f, (const u8 *)"\n", 1);
    {   /* what the document holds, for the gates (cisummary.h) */
        char sum[96];
        u32 n = wp_ci_doc_summary(&g_mac_doc, sum, (u32)sizeof(sum));
        plat_file_write(f, (const u8 *)sum, n);
    }
    plat_file_close(f);
}

/* M20 T20.5's check on target: the gate makes WPFOLDER:INNER on the
   share, and this opens a working directory on it -- the kind of
   vRefNum Standard File answers for a folder -- and writes the path
   build_full_path makes of it, for the gate to compare with
   "Unix:WPFOLDER:INNER:PROBE.TXT". Before T20.5 it said "Unix:PROBE.TXT". */
#define WP_MAC_CI_FOLDER   "Unix:RETROWP.FLD"

static void mac_ci_folder_probe(void)
{
    HParamBlockRec vpb;
    CInfoPBRec cpb;
    WDPBRec wd;
    char path[MAC_PATH_MAX + 1];
    const char *say = "no-folder";
    plat_file *f;
    long dir;

    memset(&vpb, 0, sizeof(vpb));
    vpb.volumeParam.ioNamePtr = (StringPtr) "\pUnix:";
    vpb.volumeParam.ioVolIndex = -1;            /* by name */
    memset(&cpb, 0, sizeof(cpb));
    cpb.dirInfo.ioNamePtr = (StringPtr) "\pUnix:WPFOLDER:INNER";
    if (PBHGetVInfoSync(&vpb) == noErr && PBGetCatInfoSync(&cpb) == noErr) {
        dir = cpb.dirInfo.ioDrDirID;
        memset(&wd, 0, sizeof(wd));
        wd.ioVRefNum = vpb.volumeParam.ioVRefNum;
        wd.ioWDDirID = dir;
        wd.ioWDProcID = 0x52575054L;            /* 'RWPT' */
        say = "no-wd";
        if (PBOpenWDSync(&wd) == noErr) {
            say = build_full_path(wd.ioVRefNum, (const unsigned char *)"\pPROBE.TXT",
                                  path, (u32)sizeof(path)) ? path : "no-path";
            (void)PBCloseWDSync(&wd);
        }
    }
    if (plat_file_open(WP_MAC_CI_FOLDER, PLAT_FILE_WRITE, &f) != WP_OK) return;
    plat_file_write(f, (const u8 *)say, (u32)strlen(say));
    plat_file_write(f, (const u8 *)"\n", 1);
    plat_file_close(f);
}

void app_shell_run(void)
{
    Rect winRect;
    MenuHandle appleMenu;
    EventRecord e;
    wp_config cfg;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();
    FlushEvents(everyEvent, 0);

    /* Phase 5: config-driven keymap selection (docs/keymaps.md) --
       WP_MAC_CONFIG_PATH missing or unreadable leaves cfg.keymap_id at
       its documented default (WP_KEYMAP_VI), matching every other
       backend's own zero-config behavior exactly. */
    wp_config_load(WP_MAC_CONFIG_PATH, &cfg);
    wp_app_ctx_init(&g_ctx, (wp_keymap_id)cfg.keymap_id, &g_mac_doc, &g_mac_journal);
    g_ctx.keep_open = WP_TRUE;   /* New and Open keep the document they find (docs.h) */
    g_ctx.ensure_offload = ensure_offload; /* ODT/PDF in the shared file flow */
    g_ctx.clipart_dir = ":CLIPART:";   /* the bundled clipart, beside the program */
    g_ctx.pick_path = mac_pick_path;   /* Mail Merge asks for its data file so */
    {   /* a translation saved as it finishes keeps its pictures (M32) */
        static wp_image_source img_src;
        wp_image_cache_source(&img_src, &g_mac_doc);
        g_ctx.image_source = &img_src;
    }
    g_ctx.view.line_px = mac_twips_to_px; /* the conversion draw_document advances y with */
    /* Page view (pagecanvas.h): this screen's conversions at 100%, and
       the View menu's settings from the config file, kept there. */
    g_ctx.canvas.x_px = mac_twips_to_px;
    g_ctx.canvas.y_px = mac_twips_to_px;
    g_ctx.canvas.x_tw = mac_px_to_twips;
    g_ctx.canvas.y_tw = mac_px_to_twips;
    g_ctx.page_view_able = WP_TRUE;
    g_ctx.config_path = WP_MAC_CONFIG_PATH;
    /* Settings (settings.h): the writer's, over this machine's own. */
    g_ctx.recovery_default = WP_MAC_RECOVERY_PATH;
    g_ctx.offload_default = WP_MAC_OFFLOAD_ENDPOINT;
    g_ctx.machine_default = "MAC";
    g_ctx.clipart_default = ":CLIPART:";
    g_ctx.cjk_font_default = "WPCJK.FNT";   /* next to the application; wideglyph.h */
    g_ctx.kana_dict_default = "WPSKK.DIC";  /* kanadict.h */
    g_ctx.path_sep = ':';
    g_ctx.settings = cfg.settings;
    wp_settings_apply(&g_ctx);
    wp_config_view_apply(&cfg, &g_ctx);
    wp_pageview_metrics(cfg.paper_metrics != 0 ? WP_METRICS_PAPER : WP_METRICS_SCREEN);   /* pageview.h */
    g_ui_scale = wp_rulerbar_ui_scale((i32)(qd.screenBits.bounds.right - qd.screenBits.bounds.left), cfg.ui_scale);
    load_sample_document();

    /* The help manual is parsed when Help opens (help_doc_ensure). */

    /* "\024" is the Apple-logo character (0x14) -- the Menu Manager's
       own documented convention for recognizing the Apple menu. */
    appleMenu = NewMenu(WP_MENU_APPLE_ID, (ConstStringPtr) "\p\024");
    AppendMenu(appleMenu, (ConstStringPtr) "\pAbout RetroWP...");
    InsertMenu(appleMenu, 0);

    build_action_menus();
    DrawMenuBar();

    /* The screen's width less a little: a fixed (40,60)-(520,340) once
       ran off a 512-pixel screen's right edge, where the vertical scroll
       bar now lives. The top stays at 60, the title bar where the Mac
       gates click to focus the window (host/tools/mac_ci_lib.sh). */
    winRect = qd.screenBits.bounds;
    winRect.left += 4;
    winRect.top += 60;
    winRect.right -= 4;
    winRect.bottom -= 4;
    if (winRect.right - winRect.left > 640) winRect.right = (short)(winRect.left + 640);
    if (winRect.bottom - winRect.top > 440) winRect.bottom = (short)(winRect.top + 440);
    g_win = NewWindow(NULL, &winRect, (ConstStringPtr) "\pRetroWP", true,
                       documentProc, (WindowPtr) -1L, true, 0);
    if (g_win == NULL) return;
    SetPort(g_win);
    {
        Rect br;
        SetRect(&br, 0, 0, WP_MAC_BAR, WP_MAC_BAR);
        g_vbar = NewControl(g_win, &br, (ConstStringPtr) "\p", true, 0, 0, 0, scrollBarProc, 0);
        g_hbar = NewControl(g_win, &br, (ConstStringPtr) "\p", true, 0, 0, 0, scrollBarProc, 0);
        mac_place_bars(g_win);
    }

    /* The last run ended with work unsaved -- a crash, a bomb, the
       power, or a Shut Down that could not ask (recovery.h): offer it
       before anything else is opened. */
    {
        wp_image_sink sink;
        char saved[WP_APP_PATH_MAX];
        wp_recovery_answer ans;

        wp_image_cache_sink(&sink, mac_format_image_cache_path, &g_mac_image_cache_counter);
        ans = wp_recovery_offer(&g_ctx, &sink, saved, (u32)sizeof(saved));
        if (ans == WP_RECOVERY_USE_SAVED && saved[0] != '\0') {
            (void)wp_action_load_file(&g_ctx, saved, &sink);
        }
        if (ans != WP_RECOVERY_NONE) InvalRect(&g_win->portRect);
    }

    /* Written after the menu bar is drawn and the window is open, so
       its existence really does mean "the app came up". */
    install_apple_events();
    g_mac_ci_active = mac_ci_mode();
    if (g_mac_ci_active) {
        mac_ci_open_named_document(WP_MAC_CI_TRIGGER);
        mac_ci_folder_probe();
        mac_ci_write_alive();
    }

    g_quit = WP_FALSE;
    for (;;) {
        if (WaitNextEvent(everyEvent, &e, 15, NULL)) {
            switch (e.what) {
            case kHighLevelEvent:              /* an Apple Event: the Finder's, or the gate's */
                (void)AEProcessAppleEvent(&e);
                if (g_mac_ci_active) mac_ci_write_alive();   /* what it opened, for the gate */
                break;
            case keyDown:
            case autoKey:
                if ((e.modifiers & cmdKey) && e.what == keyDown &&
                    (e.message & charCodeMask) == ' ') {
                    /* Command-Space: the Mac's own key for the next
                       keyboard (the Script Manager's), so the chosen
                       script keyboard's here (M24 T24.5, M26 T26.3).
                       Where a Greek or Cyrillic script system is
                       installed it takes the key first. */
                    invoke_action(wp_action_find(WP_ACT_TOOLS_KBD_SWITCH));
                    InvalRect(&g_win->portRect);
                } else if (e.modifiers & cmdKey) {
                    do_menu_command(MenuKey((CharParameter)(e.message & charCodeMask)));
                } else {
                    wp_key_event ev;

                    translate_mac_key(&e, &ev);
                    if (mac_dispatch_key(ev)) g_quit = WP_TRUE;
                    InvalRect(&g_win->portRect);
                }
                break;

            case mouseDown: {
                WindowPtr whichWindow;

                switch (FindWindow(e.where, &whichWindow)) {
                case inMenuBar:
                    do_menu_command(MenuSelect(e.where));
                    break;
                case inSysWindow:
                    SystemClick(&e, whichWindow);
                    break;
                case inDrag:
                    DragWindow(whichWindow, e.where, &qd.screenBits.bounds);
                    break;
                case inGoAway:
                    /* The close box asks about unsaved changes, as
                       File > Quit does; quit_requested, checked after
                       dispatch, is the answer. */
                    if (TrackGoAway(whichWindow, e.where)) wp_action_request_quit(&g_ctx);
                    break;
                case inContent:
                    if (whichWindow != FrontWindow()) {
                        SelectWindow(whichWindow);
                    } else if (whichWindow == g_win) {
                        Point lp = e.where;
                        ControlHandle bar = NULL;
                        short part;

                        SetPort(g_win);
                        GlobalToLocal(&lp);
                        part = FindControl(lp, g_win, &bar);
                        if (part != 0 && bar != NULL) {
                            mac_track_bar(bar, part, lp);
                        } else {
                            mac_click(e.where, (wp_bool)((e.modifiers & shiftKey) != 0));
                            InvalRect(&g_win->portRect);
                        }
                    }
                    break;
                case inGrow:
                    /* The size box: the bars move to the new edges and
                       the whole window repaints, relaid at its width. */
                    if (whichWindow == g_win) {
                        Rect lim;
                        long sz;

                        SetRect(&lim, 200, 120, (short)(qd.screenBits.bounds.right - qd.screenBits.bounds.left),
                                (short)(qd.screenBits.bounds.bottom - qd.screenBits.bounds.top));
                        sz = GrowWindow(g_win, e.where, &lim);
                        if (sz != 0) {
                            SetPort(g_win);
                            SizeWindow(g_win, (short)(sz & 0xFFFF), (short)((sz >> 16) & 0xFFFF), true);
                            mac_place_bars(g_win);
                            InvalRect(&g_win->portRect);
                        }
                    }
                    break;
                default:
                    break;
                }
                break;
            }

            case updateEvt:
                draw_document((WindowPtr)e.message);
                break;

            default:
                break;
            }
        }
        /* After the event and its update, never inside an update
           (pageview.h): a relayout that ran out of memory says so once
           rather than leaving the page blank. */
        if (wp_pageview_short_news()) {
            wp_action_tell(&g_ctx, WP_PAGEVIEW_SHORT_MSG);
            InvalRect(&g_win->portRect);
        }
        if (g_ctx.quit_requested) g_quit = WP_TRUE;
        if (g_quit) break;
        /* Typing flips the unsaved flag without a menu pick, so the
           title's '*' is checked after every event (T21.1); SetWTitle is
           only called when it changed. */
        mac_show_document_name();
        /* Autosave (autosave.h): WaitNextEvent comes back with a null
           event every 15 ticks, so looking here is often enough. */
        {
            wp_image_source src;
            wp_bool told = g_ctx.autosave.told;

            wp_image_cache_source(&src, &g_mac_doc);
            (void)wp_autosave_poll(&g_ctx, &src);
            if (g_ctx.autosave.told && !told) InvalRect(&g_win->portRect);
        }

        /* After dispatch, never before: a dispatch that crashes or
           wedges must not get to bump the count first. WaitNextEvent
           returns on a null event too, so this counts real events only. */
        if (g_mac_ci_active && e.what != nullEvent) {
            g_mac_ci_events++;
            mac_ci_write_alive();
        }
    }

    wp_docs_free(&g_ctx);
    if (g_ctx.doc_loaded) {
        wp_keymap_free(&g_ctx);
        wp_undo_journal_free(&g_mac_journal);
        wp_document_free(&g_mac_doc);
    }
    help_doc_release();
    wp_tools_shutdown();
    DisposeWindow(g_win);
}

/* Phase 3: imports a short multi-word paragraph, relayouts it at a
   column width deliberately narrow enough to force wrapping, and
   checks two properties quantitatively through the REAL QuickDraw
   metrics seam (metrics_mac.c) rather than by eyeballing a screenshot:
   more than one line results, and every line's measured width stays
   within the requested column -- the exact mirror of platform/atari/
   app_shell.c's wp_atari_layout_selfcheck and platform/amiga/
   app_shell.c's wp_amiga_layout_selfcheck (same fixture text, same
   900-twip column, same two assertions), proving the same engine code
   (linebreak.c) behaves correctly against a third, independent
   plat_font_open/plat_measure_text implementation. */
wp_bool wp_mac_layout_selfcheck(void)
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

    /* T13.2: mirrors wp_atari_layout_selfcheck's/wp_amiga_layout_
       selfcheck's own new JUSTIFY check -- can't hand-compute exact
       widths against a real font on real hardware, so this only checks
       what every real backend's paint loop actually depends on:
       interior lines' slack is never negative, and the paragraph's
       last line always stays exactly 0. */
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

/* Phase 4: proves transport_mac.c's real Device Manager async I/O
   lifecycle (OpenDriver/PBReadAsync/PBWriteAsync/KillIO/CloseDriver)
   and offload_client.c's graceful-no-gateway behavior, mirroring
   platform/atari/app_shell.c's wp_atari_transport_selfcheck and
   platform/amiga/app_shell.c's wp_amiga_transport_selfcheck exactly:
   open, write a fixture, confirm a read against an unconnected port
   times out (not hangs, not errors) within a sane window -- twice, to
   rule out a one-shot fluke -- then confirm the portable
   offload_init/offload_available/offload_shutdown API degrades
   gracefully with no live gateway attached. What this deliberately does
   NOT prove: a real end-to-end round trip against a live gateway over
   actual emulated RS-232 -- see docs/mac-platform.md for whether that
   was achievable in this environment and why. */
/* Unlike platform/amiga/app_shell.c's own wp_amiga_transport_selfcheck
   (safe to open+write+read against amiga's serial.device, which is a
   real Kickstart-level device always present regardless of any prefs
   file), this deliberately does NOT attempt a real read-timeout cycle
   against an opened port. Found the hard way, not guessed: with a real
   socat-created PTY wired in as BasiliskII's own `seriala` (confirmed
   to work at all -- unlike amiberry, BasiliskII's serial_unix.cpp just
   opens whatever host path is given, no hardware enumeration --
   OpenDriver/SerReset/SerHShake/plat_transport_write all genuinely
   succeeded against it), plat_transport_read hung indefinitely rather
   than honoring its own timeout. Root cause, confirmed by reading
   BasiliskII's own source (src/Unix/serial_unix.cpp's input_func): its
   read thread does a single plain blocking host read(fd, buf, len) and
   only checks its own io_killed cancellation flag AFTER that call
   returns -- against a genuinely idle line (nothing ever written to
   the PTY's other end), that read() blocks forever, and KillIO has no
   way to interrupt an in-progress blocking syscall on another thread.
   This is a real BasiliskII limitation, not a bug in transport_mac.c's
   own PBReadAsync/KillIO usage (which matches the documented Device
   Manager async I/O contract) -- see docs/mac-platform.md. */
wp_bool wp_mac_transport_selfcheck(void)
{
    plat_transport *t;
    static const u8 fixture[] = "RetroWP transport selfcheck";
    u32 before, after, elapsed;
    wp_status st;
    wp_bool ok = WP_TRUE;

    /* Endpoint parsing is safe to test fully without any real device:
       neither path below ever reaches OpenDriver. */
    if (plat_transport_open("tcp:modem:9600", 2000, &t) != WP_UNSUPPORTED) ok = WP_FALSE;
    if (plat_transport_open("serial:modem:1", 2000, &t) != WP_ERR) ok = WP_FALSE; /* 1 baud: not in the SCC's fixed rate set */

    /* Opening the real endpoint: in this project's standard fixture
       (no `seriala` configured), OpenDriver itself fails, and does so
       quickly -- verified to complete well under a second in manual
       testing. The bound below only catches a genuine hang; it is not
       tuned to any particular fast-path timing. If a real serial
       device DOES happen to be configured (e.g. a future manual
       verification pass), succeeding is fine too -- write a fixture
       (proven safe above) and close immediately, deliberately never
       calling plat_transport_read here given the hang this file's own
       comment just described. */
    before = plat_ticks_ms();
    st = plat_transport_open(WP_MAC_OFFLOAD_ENDPOINT, 2000, &t);
    after = plat_ticks_ms();
    elapsed = after - before;
    if (elapsed > 5000) ok = WP_FALSE;

    if (st == WP_OK) {
        if (plat_transport_write(t, fixture, (u32)(sizeof(fixture) - 1), 2000) != WP_OK) ok = WP_FALSE;
        plat_transport_close(t);
    }

    /* offload_init/offload_available/offload_shutdown's graceful-no-
       gateway behavior, mirroring wp_amiga_transport_selfcheck exactly
       -- safe regardless of whether a real serial device is configured,
       since no live gateway ever answers the HELLO handshake either
       way. */
    before = plat_ticks_ms();
    st = offload_init(WP_MAC_OFFLOAD_ENDPOINT);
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

/* Phase 5: proves wp_config_load resolves all five real keymap= values
   against a REAL file at WP_MAC_CONFIG_PATH, written and read through
   real File Manager I/O -- mirrors platform/atari/app_shell.c's/
   platform/amiga/app_shell.c's own wp_atari_config_selfcheck/
   wp_amiga_config_selfcheck exactly (host/tests/test_config.c already
   proves the string-matching logic itself; this proves the real
   on-target file round trip). Leaves the fixture exactly as clean as
   it found it. */
wp_bool wp_mac_config_selfcheck(void)
{
    static const struct { const char *content; u8 expected; } cases[] = {
        { "keymap=vim\n", (u8)WP_KEYMAP_VI },
        { "keymap=wordstar\n", (u8)WP_KEYMAP_WORDSTAR },
        { "keymap=emacs\n", (u8)WP_KEYMAP_EMACS },
        { "keymap=wordperfect\n", (u8)WP_KEYMAP_WORDPERFECT },
        { "keymap=msword\n", (u8)WP_KEYMAP_MSWORD }
    };
    wp_bool ok = WP_TRUE;
    u32 i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        plat_file *f;
        wp_config cfg;

        if (plat_file_open(WP_MAC_CONFIG_PATH, PLAT_FILE_WRITE, &f) != WP_OK) { ok = WP_FALSE; continue; }
        if (plat_file_write(f, (const u8 *)cases[i].content, (u32)strlen(cases[i].content)) != WP_OK) ok = WP_FALSE;
        plat_file_close(f);

        wp_config_load(WP_MAC_CONFIG_PATH, &cfg);
        if (cfg.keymap_id != cases[i].expected) ok = WP_FALSE;
    }

    plat_file_delete(WP_MAC_CONFIG_PATH);
    return ok;
}

/* Menu construction, checked without a real menu bar.
   ------------------------------------------------------------------
   The Mac menu bugs were all decidable from the table plus this file's
   own two helper rules, no Menu Manager needed:

     - no item ever got a command-key equivalent, so MenuKey() returned
       0 while the cmdKey branch had already swallowed the keystroke;
     - labels went straight into a call that PARSES metacharacters,
       while do_menu_command maps a chosen item back to an action by
       counting ordinal position;
     - menu IDs are derived by arithmetic on a group enum, which shares
       its base with the Apple menu.

   All three are checked here. */
wp_bool wp_mac_menu_selfcheck(void)
{
    static const wp_menu_group groups[] = {
        WP_MENU_FILE, WP_MENU_EDIT, WP_MENU_VIEW, WP_MENU_FORMAT, WP_MENU_STYLE, WP_MENU_TOOLS, WP_MENU_HELP
    };
    const u32 group_count = (u32)(sizeof(groups) / sizeof(groups[0]));
    unsigned char pbuf[256];
    u32 i, j;

    if (!wp_menu_model_selfcheck()) return WP_FALSE;

    /* Menu IDs must be distinct from each other AND from the Apple menu.
       do_menu_command already special-cases menuID == WP_MENU_APPLE_ID
       and returns early, so a group whose derived ID collided with it
       would have every one of its items silently swallowed. The
       arithmetic is WP_MENU_APPLE_ID + group, and WP_MENU_NONE is 0 --
       so this holds only because no built group is WP_MENU_NONE, which
       is exactly the kind of thing worth pinning rather than assuming. */
    for (i = 0; i < group_count; i++) {
        short id_i = (short)(WP_MENU_APPLE_ID + (int)groups[i]);

        if (id_i == WP_MENU_APPLE_ID) return WP_FALSE;
        for (j = 0; j < group_count; j++) {
            if (j == i) continue;
            if (id_i == (short)(WP_MENU_APPLE_ID + (int)groups[j])) return WP_FALSE;
        }
        if (group_title(groups[i]) == (const char *)0) return WP_FALSE;
    }

    for (i = 0; i < (u32)WP_ACT_COUNT; i++) {
        const wp_action *act = &g_wp_actions[i];
        u32 n;

        if (act->group == WP_MENU_NONE) continue;

        /* Every menu-bound action's group must map back to exactly one
           built menu -- do_menu_command finds an action by re-deriving
           WP_MENU_APPLE_ID + act->group and comparing to the picked
           menuID, so an action in an unbuilt group is unreachable. */
        {
            wp_bool built = WP_FALSE;

            for (j = 0; j < group_count; j++) {
                if (act->group == groups[j]) built = WP_TRUE;
            }
            if (!built) return WP_FALSE;
        }

        /* Labels must survive Pascal conversion intact: c_to_pstr caps
           at 255 and the buffers here are 256, so a longer label would
           be silently truncated into a different menu entry. */
        c_to_pstr(act->label_utf8, pbuf);
        n = (u32)pbuf[0];
        if (n == 0) return WP_FALSE;
        if (n > 255) return WP_FALSE;
        for (j = 0; j < n; j++) {
            if (pbuf[j + 1] != (unsigned char)act->label_utf8[j]) return WP_FALSE;
        }
        if (act->label_utf8[n] != '\0') return WP_FALSE; /* truncated */

        /* And must contain nothing AppendMenu/InsertMenuItem would parse.
           This backend deliberately avoids that parsing (placeholder +
           SetMenuItemText), so this is a tripwire on the labels rather
           than on the call -- it protects the next backend, and any
           future label edit, from reintroducing the ordinal drift. */
        if (!wp_menu_label_is_literal_safe(act->label_utf8)) return WP_FALSE;
    }

    /* The command-key letter must round-trip: MenuKey() hands back the
       letter the user typed, and do_menu_command resolves it by ordinal,
       so a letter that does not match what SetItemCmd was given makes
       the accelerator dead in exactly the way it already was once. */
    for (i = 0; i < (u32)WP_ACT_COUNT; i++) {
        u8 accel = wp_menu_accel_letter(g_wp_actions[i].shortcut_ascii);

        if (accel == 0) continue;
        if (accel < 'A' || accel > 'Z') return WP_FALSE;
        if (wp_action_find_by_shortcut(g_wp_actions[i].shortcut_ascii) != &g_wp_actions[i]) {
            return WP_FALSE;
        }
    }

    return WP_TRUE;
}

wp_bool wp_mac_image_selfcheck(void)
{
    offload_capabilities caps;
    wp_bool ok = WP_TRUE;
    wp_document doc;
    u32 sec_idx, para_idx;

    memset(&caps, 0, sizeof(caps));
    caps.ops_supported = (1uL << OFFLOAD_IMAGE) | (1uL << OFFLOAD_DICTATE);

    if (!offload_caps_supports(&caps, OFFLOAD_IMAGE)) ok = WP_FALSE;
    if (!offload_caps_supports(&caps, OFFLOAD_DICTATE)) ok = WP_FALSE;
    if (offload_caps_supports(&caps, OFFLOAD_CHAT)) ok = WP_FALSE;

    /* M15 Phase 5: position/size assertion -- an image paragraph must
       relayout to EXACTLY its descriptor's display_width_twips/
       display_height_twips, the same proof wp_mac_layout_selfcheck
       already gives text paragraphs, now extended to WP_PARA_IMAGE.
       Pure engine-side (linebreak.c), no window needed, so this runs
       safely from the headless mac_smoke binary. */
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
       on degenerate input -- no real window exists in this headless
       smoke binary, so a zeroed mac_gc (window == NULL) is the only gc
       available; every case below must be turned away by
       plat_draw_image's own guard clauses before ever touching
       mgc->window (SetPort on a NULL WindowPtr would crash for real).
       Doesn't assert exact pixel content -- same "real hardware, not
       hand-computed" allowance T13.2's own JUSTIFY selfcheck already
       established -- only that these calls return safely. */
    {
        mac_gc bad_gc;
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

/* Phase 5: proves the help system's non-blocking pieces against the
   REAL compiled-in help content and REAL QuickDraw font metrics,
   mirroring platform/atari/app_shell.c's/platform/amiga/app_shell.c's
   own wp_atari_help_selfcheck/wp_amiga_help_selfcheck exactly (same
   fixture text, same two assertions). Deliberately does NOT call
   wp_help_view_paint or actually open the pager (F1) -- same no-real-
   window/no-blocking-call boundary every other selfcheck in this file
   respects. What IS real and worth proving here: the parser accepts
   the shipped content and the "Main" node resolves, and
   wp_help_wrap_line -- the greedy word-wrap algorithm the pager relies
   on -- runs correctly against a REAL QuickDraw-measured font rather
   than host's simplified fake-monospace one. */
#define WP_MAC_HELP_SELFCHECK_MAX_ROWS 8

wp_bool wp_mac_help_selfcheck(void)
{
    wp_help_doc doc;
    plat_font *font;
    u32 starts[WP_MAC_HELP_SELFCHECK_MAX_ROWS];
    u32 lens[WP_MAC_HELP_SELFCHECK_MAX_ROWS];
    u32 row_count;
    static const char sample[] =
        "RetroWP wraps this sentence across more than one real Mac QuickDraw-measured row.";

    if (wp_help_doc_parse(g_help_source_retrowp, (u32)g_help_source_retrowp_len, &doc) != WP_OK) {
        return WP_FALSE;
    }
    if (doc.node_count == 0 ||
        wp_help_doc_find_node(&doc, (const u8 *)"Main", 4) == WP_HELP_NODE_NONE) {
        wp_help_doc_free(&doc);
        return WP_FALSE;
    }
    wp_help_doc_free(&doc);

    if (plat_font_open((const u8 *)"", 0, WP_MAC_HELP_BODY_SIZE_TWIPS, 0, &font) != WP_OK) {
        return WP_FALSE;
    }
    /* A narrow column forces real wrapping (not just a single row) --
       proves more than "it returned something" against real
       measurement. */
    row_count = wp_help_wrap_line(font, (const u8 *)sample, (u32)strlen(sample), 3000,
                                   starts, lens, WP_MAC_HELP_SELFCHECK_MAX_ROWS);
    plat_font_close(font);

    if (row_count < 2 || row_count > WP_MAC_HELP_SELFCHECK_MAX_ROWS) return WP_FALSE;
    {
        u32 i;
        for (i = 0; i < row_count; i++) {
            if (lens[i] == 0) return WP_FALSE; /* every row must carry real content */
        }
    }
    return WP_TRUE;
}
