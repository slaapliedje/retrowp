/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_CONFIG_H
#define WP_CONFIG_H

#include "types.h"
#include "keymap.h"
#include "app_ctx.h"

/* M10: a tiny startup config file, read once and fixed for the process
   lifetime (no live reload) -- currently the sole purpose is picking
   which keybinding layout to use (see keymap.h). See docs/keymaps.md.

   Build discipline: platform/common/ rule as ever -- may call platform.h
   functions, must never #include a native header. */

/* printer_driver's one value past wp_prn_driver's: the machine's own
   page printing (wp_app_ctx.print_pages, the ST's GDOS printer), saved
   as "printer=gdos". */
#define WP_PRINTER_PAGES 5

typedef struct {
    u8 keymap_id;      /* wp_keymap_id; always a valid, already-clamped value */
    u8 keymap_set;     /* 1 if a keymap= line named one: a port whose own
                          default is not vi (the Atari's is Atari Works,
                          DOS's WordStar) uses its own when this is 0 */
    u8 printer_driver; /* wp_prn_driver for the machine's own printer, or
                          WP_PRINTER_PAGES: "printer=plain|epson|pcl|
                          postscript|gdos" (plain) */
    u8 printer_sides;  /* wp_prn_sides: "duplex=off|long|short" (off) */
    /* The View menu's (M19; pagecanvas.h), saved when changed:
       "view=text|page" (text), "zoom=width|page|N" (width),
       "grid=off|show|snap" (off), "gridsize=N" twips (360). */
    u8  page_view;
    u8  zoom_fit;      /* WP_ZOOM_* */
    u16 zoom;          /* percent, for WP_ZOOM_FIXED */
    u8  grid;          /* 0 off, 1 shown, 2 shown and snapped to */
    u16 grid_twips;
    /* "metrics=paper|screen" (paper): measure text as it will print
       (plat_metrics_set_paper; retroplat's papermetrics.h) or with the
       screen's own fonts. A text screen ignores it. */
    u8  paper_metrics;
    /* "return=Name|Street|Town": the envelope's return address, its
       lines split by '|' (Tools > Envelope keeps the last one used). */
    char return_addr[128];
    /* "uiscale=auto|1|2|3" (auto): the toolbar, ruler and status line
       drawn this much bigger (rulerbar.h, wp_rulerbar_ui_scale); 0 auto,
       from the screen's width. */
    u8  ui_scale;
    /* Settings (settings.h): "docdir=", "datadir=", "recovery=",
       "offload=" (each "" by default, at most PLAT_FORM_TEXT_MAX
       characters -- a longer one is ignored), "autosave=N|off" (5;
       1..240), "backup=on|off" (off). */
    wp_settings settings;
} wp_config;

/* Line-based `key=value` text, `#`/`;` comment lines, blank lines
   skipped, case-insensitive key/value matching, CRLF or LF line endings.
   Lenient by design (matches help_doc.c's own leniency precedent): an
   unrecognized key, an unrecognized value, or a malformed line is
   silently skipped rather than rejected outright -- this is hand-edited
   content on a vintage machine's text editor, not a document format with
   round-trip requirements. *out is always left fully populated with a
   valid default (WP_KEYMAP_VI) before parsing begins, so a caller never
   needs to check a return value beyond WP_OK ("bytes was NULL" is the
   only realistic failure). Pure -- no mem_alloc, no platform.h calls --
   so it's fully host-testable against hand-fed byte arrays
   (host/tests/test_config.c), the same split help_doc.c's own
   wp_help_doc_parse establishes between parsing and file I/O. */
wp_status wp_config_parse(const u8 *bytes, u32 len, wp_config *out);

/* Thin platform wrapper: plat_file_exists -> open/size/read into a
   small fixed stack buffer (config content is a handful of short lines,
   never large by design; a file larger than the buffer is read
   truncated -- still safe, since wp_config_parse only ever looks for
   whole lines it recognizes) -> wp_config_parse -> close. A missing
   file, an unreadable file, and a parse failure all yield the exact
   same result: *out populated with the documented default
   (keymap_id = WP_KEYMAP_VI) -- an existing zero-config install must
   keep behaving exactly as it always has, not fail to start. Always
   returns WP_OK (never fails the caller's startup path); the return
   value exists only for symmetry with this codebase's other wp_status
   functions. native_path is an opaque native filesystem path, same
   convention as plat_file_open's own. */
wp_status wp_config_load(const char *native_path, wp_config *out);

/* Writes the printer settings into the config file at native_path: its
   printer= and duplex= lines replaced (or added), every other line kept
   as it was -- the writer's own keymap and comments with it. The file is
   made if there is none. What the Printer choice in File > Print saves,
   so it stays chosen. WP_ERR if the file cannot be written. */
wp_status wp_config_save_printer(const char *native_path, u8 driver, u8 sides);

/* The View menu's settings: written (view=, zoom=, grid=, gridsize=, the
   same way as the printer's), read from the running app, and put into
   it at startup -- page view only where the shell can show it. */
/* The Settings dialog's keys (settings.h), written the same way. */
wp_status wp_config_save_settings(const char *native_path, const wp_settings *s);

wp_status wp_config_save_view(const char *native_path, const wp_config *cfg);
void      wp_config_view_get(wp_config *cfg, const struct wp_app_ctx *ctx);
void      wp_config_view_apply(const wp_config *cfg, struct wp_app_ctx *ctx);

/* The envelope's return address written (return=), the same way. */
wp_status wp_config_save_return(const char *native_path, const char *text);

#endif /* WP_CONFIG_H */
