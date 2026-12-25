/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_APP_CTX_H
#define WP_APP_CTX_H

#include "types.h"
#include "docmodel.h"
#include "editing.h"
#include "keymap.h"
#include "viewport.h"
#include "prompt.h"
#include "kbdlayout.h"
#include "kanaconv.h"
#include "pagecanvas.h"
#include "platform.h"
#include "settings.h"
#include "docs.h"

/* Room for a native path in wp_app_ctx. Longer than any target needs
   (8.3 names on the ST and DOS; AmigaDOS and the Mac stay well under)
   and still small against test_keymap.c's sizeof(wp_app_ctx) ceiling. */
#define WP_APP_PATH_MAX 256

/* Shared application state threaded through the action registry
   (actions.h). This is real, in-scope refactor work, not incidental:
   before M8.5, every Atari handler (toggle_style_flag, change_font_size,
   apply_alignment, do_file_open, ...) closed over file-scope statics in
   app_shell.c -- a shared registry needs SOME argument to act on
   instead. May be built directly by a backend's own app_shell-
   equivalent, or by a host test exercising actions.c without any real
   window/gc (both window/gc/font may be NULL in that case -- portable
   action handlers that don't need drawing, like the Format toggles,
   never touch them).

   wp_keymap_state is embedded by value (not a pointer) -- see
   keymap.h's own comment for why (this codebase's transparent-struct
   convention; a tagged union, not an opaque handle, since the active
   scheme is fixed at startup and never switches live). Whichever arm
   is active has its own .doc/.journal wired to point at *doc / *journal
   below via wp_app_ctx_init/wp_keymap_init, so wp_keymap_cursor(ctx) is
   always the single source of truth for "where editing currently
   applies," matching how app_shell.c's pre-M8.5 g_cursor already worked
   (this app has no separate mouse-driven text cursor concept). */
/* What autosave (autosave.h) knows of a document; `minutes` and `told` are
   the program's, the rest goes with the document (docs.h). */
typedef struct {
    u16     minutes;     /* the shell's to set from the config file; 0 = off */
    wp_bool armed;       /* there are changes the recovery file lacks */
    wp_bool told;        /* a failed write has been reported */
    u32     written;     /* doc->edits as the recovery file holds it */
    u32     seen;        /* doc->edits at the last look */
    u32     due_from;    /* ticks: the first change the copy lacks */
    u32     changed_at;  /* ticks: the latest change seen */
} wp_autosave_state;

struct wp_parked_doc;    /* docs.c */

typedef struct wp_app_ctx {
    wp_document     *doc;      /* not owned */
    wp_undo_journal *journal;  /* not owned */
    u8               keymap_id; /* wp_keymap_id; fixed for the process lifetime */
    wp_keymap_state  km;

    plat_window *window; /* may be NULL (e.g. a backend, like Atari today,
                             that owns its native window handle directly
                             rather than through plat_window_create --
                             see docs/atari-platform.md) */
    plat_gc     *gc;     /* may be NULL outside a paint callback */
    plat_font   *font;

    i32 current_size_twips; /* the Format menu's "current input style" state --
                                see docs/atari-platform.md's Format controls section;
                                unchanged in spirit from pre-M8.5 g_current_size_twips */
    u8  align;
    u16 style_flags;    /* wp_style_flags bitfield */
    wp_font current_font; /* the input style's face; 0 = the target default */

    /* The input style above is what newly typed text gets only while it
       is ARMED: a Bold, Size or Font chosen with nothing selected arms it
       at the caret, typing there keeps it armed, and moving the caret
       anywhere disarms it -- typed text then takes its neighbour's style,
       the engine's own rule, and the input style is re-read from the text
       at the caret (wp_action_after_key). Without that, typing into a
       paragraph of Times from a Word file came out in the default face. */
    wp_bool input_armed;
    wp_pos  input_at;

    wp_viewport view;   /* the scrolled view: see viewport.h. The backend sets
                           view.line_px after wp_app_ctx_init and records
                           view.view_h_px in its painter; everything else is
                           shared code. */

    char doc_path[WP_APP_PATH_MAX]; /* the file the document came from or was
                                       last saved to, as a native path; "" for
                                       a document that has no file yet (New,
                                       the startup sample). Save writes here
                                       without asking; Save As and Open
                                       replace it. Kept by actions.c's file
                                       flow, read by wp_action_document_name. */
    wp_bool doc_rtf;                /* the document was last read or written as
                                       RTF: what Save writes to a name with no
                                       extension (a Mac's usual), as a .RTF
                                       name always is */

    /* The backend's lazy-once offload bring-up (each has its own endpoint
       string and its own ensure_offload()), for the shared code that
       needs the link on demand: the file flow's ODT/PDF conversion.
       NULL means the link is whatever offload_available() says. */
    wp_bool (*ensure_offload)(void);

    /* Paint the window now, as the redraws it has queued would: for a
       long job that starts as its dialogs close (printing), so their
       pieces are not left on the screen until it ends. Only where no
       dialog is still up. NULL: the backend's dialogs leave nothing. */
    void (*repaint)(struct wp_app_ctx *ctx);

    /* A long job's progress (M32: Tools > Translate). busy is the text
       the status line shows instead of its usual one while it is set
       (keymap.c's status view), owned by the job; NULL the rest of the
       time (a pointer, so the context stays small). busy_poll puts
       the status line on the screen now and answers whether the writer
       pressed Esc since the last call -- the job's way to stop. NULL:
       the job runs to its end, the status line drawn when it is over. */
    const char *busy;
    wp_bool (*busy_poll)(struct wp_app_ctx *ctx);

    /* Pictures for a save the shared code starts itself (a translation
       saved as it finishes): the same source the shell's own File > Save
       passes wp_action_save_file. NULL: saved without its pictures. */
    struct wp_image_source_s *image_source;
    /* Counts documents replaced (wp_action_replace_document), so a
       long job -- a translation stopped half way -- knows its document
       is still the one on screen. */
    u16 doc_generation;

    /* Where the bundled clipart lives (T16.5): a path prefix the
       backend's file names go after -- "CLIPART\\" on the ST and DOS,
       "PROGDIR:CLIPART/" on the Amiga, ":CLIPART:" on the Mac. NULL: no
       clipart here. */
    const char *clipart_dir;

    /* The machine's own file picker (the one Open uses), for actions
       that must ask for a file -- Mail Merge's data. NULL: none. */
    wp_bool (*pick_path)(struct wp_app_ctx *ctx, wp_bool save, char *out, u32 cap);

    /* The machine's own printer, as a file to write -- the ST's "PRN:",
       the Amiga's "PRT:", DOS's "PRN" -- and the code page it reads
       (codepage.h; 0 is plain ASCII). NULL when there is none to print
       on without a gateway. File > Print (wp_action_file_print). */
    const char *printer_path;
    u16         printer_codepage;
    /* Whether that printer will take bytes now: on, selected, paper in.
       Asked before the printout is opened, because a port with no
       printer on it does not fail -- TOS waits on every character, DOS
       stops for "Not ready writing device PRN" -- and the program would
       freeze. NULL when the shell cannot ask, and the printer is tried. */
    wp_bool   (*printer_ready)(void);
    /* What that printer understands (wp_prn_driver) and whether to print
       on both sides (wp_prn_sides). When printer_choosable, File > Print
       lets the writer change them and saves the choice to config_path
       (wp_config_save_printer) -- the ST and DOS, where a word processor
       carried its own printer drivers. Not on the Amiga, whose Printer
       preferences choose the printer and RetroWP sends printer.device's
       own codes. */
    u8          printer_driver;
    u8          printer_sides;
    wp_bool     printer_choosable;
    /* Print as a booklet (WP_BOOKLET_*, pageprint.h), on the printers
       that draw pages: PostScript and print_pages. Chosen in File >
       Print's settings for this session, not saved: a booklet is one
       document's, and a forgotten one would fold the next letter. */
    u8          print_booklet;
    /* The machine's own page printing, where it has one: the ST's GDOS
       printer workstation, which draws each page with real fonts
       (pageprint.h). Prints the document and says how many pages, or
       WP_ERR having told the writer why. When set, File > Print offers
       it among the printers as print_pages_name ("GDOS printer"), as
       printer_driver WP_PRINTER_PAGES. NULL where there is none. */
    wp_status (*print_pages)(struct wp_app_ctx *ctx, u32 *pages_out);
    const char *print_pages_name;
    const char *config_path;
    /* Where the unsaved document goes when the system ends the program
       (recovery.h): beside config_path, C:\RETROWP.REC on the ST. NULL:
       this shell has no recovery. recovery_owned: the file there is the
       current document's -- written from it, or it was recovered from it
       -- and goes when the document is saved or its changes discarded. */
    const char *recovery_path;
    wp_bool     recovery_owned;
    /* Settings (settings.h): the writer's, from the configuration file
       and the Settings dialog. The shell's own defaults beside them --
       the recovery file, the offload link, the separator its paths use
       ('\\' ST and DOS, '/' Amiga, ':' Mac) -- are what an empty
       setting means. offload_retry: the link changed, so the shell's
       next ensure_offload connects again instead of keeping its answer. */
    wp_settings settings;
    const char *recovery_default;
    const char *offload_default;
    const char *clipart_default;  /* clipart_dir when no data folder is set */
    const char *cjk_font_default; /* WPCJK.FNT, the Japanese characters' drawings
                                     (retroplat wideglyph.h), when no data folder
                                     is set; NULL where there is none */
    const char *kana_dict_default; /* WPSKK.DIC, kana to Kanji (kanadict.h), the
                                     same way; NULL where there is none */
    const char *machine_default;  /* this machine's name on the Pi's store when
                                     the setting is empty ("ST", "AMIGA", ...) */
    char        path_sep;
    wp_bool     offload_retry;
    /* For the next Save or Open only (T21.6, pistore.h), set by the shell
       for File > Save to Pi and File > Open from Pi and cleared by the
       shared file flow as it starts: to_pi sends the saved file to the
       Pi's store as well, from_pi picks the file from that store instead
       of the machine's own picker. */
    wp_bool     to_pi;
    wp_bool     from_pi;
    /* Called after the Settings dialog has changed them, for what the
       shell holds on to (an open dictionary). NULL: nothing to do. */
    void      (*settings_changed)(struct wp_app_ctx *ctx);
    /* Autosave (autosave.h): `minutes` is the shell's to set from the
       config file (0 = off); the rest is wp_autosave_poll's own. */
    wp_autosave_state autosave;

    /* The other open documents (docs.h), least recently used first.
       keep_open: the shell's to set -- New and Open then keep the
       document they find instead of replacing it. recovery_slot: which of
       the recovery files is the current document's. */
    struct wp_parked_doc **parked;   /* NULL until a second one is open */
    u8          parked_count;
    wp_bool     keep_open;
    u8          recovery_slot;

    wp_prompt prompt;   /* the status line's one-line text prompt (prompt.h) */

    /* Page view (pagecanvas.h): the document as its pages, drawn by the
       page printer. page_view_able is the shell's to set -- a graphics
       screen that has filled in canvas's four conversions; DOS's text
       screen leaves it off and the View menu says so. The grid and zoom
       live in canvas and stay while page view is off. */
    wp_bool page_view_able;
    wp_bool page_view;
    wp_pagecanvas canvas;

    /* Typing another script (kbdlayout.h; M24 T24.5 Greek, M26 T26.3
       Cyrillic): chosen by Tools > Keyboard, switched to and from Latin
       by the machine's own chord; keymap.c filters text keys through it.
       Starts Latin, as every machine's Greek or Russian keyboard does. */
    wp_kbdlayout kbd;
    /* Kana into Kanji under the hiragana layout (kanaconv.h, M27 T27.4):
       the reading typed, and where the caret was after its last kana --
       a reading is converted only with the caret still there, since a
       click moves it without a key. Allocated the first time the
       hiragana layout types (keymap.c), freed with the keymap: most
       writers never pay its 400 bytes. */
    wp_ime *ime;
    wp_pos ime_at;

    wp_bool doc_loaded;
    wp_bool quit_requested; /* WP_ACT_FILE_QUIT sets this; the backend's own event
                                loop checks it and performs its own native teardown
                                (menu_bar(REMOVE), wind_close, appl_exit, etc.) --
                                keeps FILE_QUIT itself fully portable */
} wp_app_ctx;

/* Selects keymap_id (see keymap.h -- typically read from config.h's
   wp_config just before this call) and wires the active scheme's own
   .doc/.journal to point at *doc / *journal, then initializes everything
   else to sane defaults (doc_loaded/quit_requested false, style_flags 0,
   current_size_twips/align left for the caller to seed from the
   document's own default style once one is loaded -- mirrors how
   replace_document() seeds g_current_style_flags/g_current_size_twips
   today, see docs/atari-platform.md). window/gc/font are left NULL for
   the caller to fill in. */
void wp_app_ctx_init(wp_app_ctx *ctx, wp_keymap_id keymap_id,
                      wp_document *doc, wp_undo_journal *journal);

/* A number no document has had yet (wp_app_ctx.doc_generation). */
u16 wp_app_ctx_new_generation(void);

#endif /* WP_APP_CTX_H */
