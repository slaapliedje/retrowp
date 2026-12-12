/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_AMIGA_UI_H
#define WP_AMIGA_UI_H

/* The Amiga shell in two halves (M29 T29.1). app_shell.c is the word
   processor's side: the painting, the keys, the clicks, the actions, the
   file requester, the alarm. ui_<toolkit>.c is the toolkit's: its library,
   the window and the document area in it, the scroll bars, the menu strip,
   the form dialog and the main loop -- ui_mui.c today, chosen at build time
   (the Makefile's AMIGA_UI). Each half reaches the other only through this
   header, and only app_shell.c's side knows the document. */

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/rastport.h>
#include "types.h"
#include "actions.h"

/* The document area as the toolkit hands it over for a paint or an input:
   where it is in the window and what draws into it. */
typedef struct {
    struct RastPort *rp;
    struct DrawInfo *dri;
    struct Screen *screen;        /* the window's, or NULL */
    i32 left, top, right, bottom; /* inclusive, in the window's pixels */
} amiga_area;

/* ---- app_shell.c, for the toolkit -------------------------------------- */

/* The libraries the word processor needs (intuition, graphics, utility,
   keymap; asl at best), the configuration, the document named on the
   command line. WP_FALSE: nothing can run (the libraries are closed again). */
wp_bool amiga_core_start(void);

/* The window is open: the CI marker, the recovery offer, the alarm. */
void amiga_core_opened(void);

/* After the window has closed: the document, the help, the libraries. */
void amiga_core_finish(void);

/* The document area painted whole. */
void amiga_core_paint(const amiga_area *area);

/* A paint of the ruler's strip alone, while its marker is dragged:
   WP_TRUE when it was owed and done (amiga_ui_redraw_ruler asked for it). */
wp_bool amiga_core_paint_ruler(const amiga_area *area);

/* An input event for the document area (IDCMP_RAWKEY, MOUSEBUTTONS,
   MOUSEMOVE). WP_TRUE when it was the program's: the toolkit is to pass it
   on to nothing else. */
wp_bool amiga_core_input(const amiga_area *area, struct IntuiMessage *imsg);

/* A menu item picked. WP_TRUE when the program is to end. */
wp_bool amiga_core_menu(wp_action_id id);

/* A way out from outside the program (the toolkit's own quit, ARexx,
   Commodities, Ctrl-C): asks about unsaved work. WP_TRUE to end. */
wp_bool amiga_core_quit(void);

/* A scroll bar moved by hand to `first`. WP_TRUE when the view moved. */
wp_bool amiga_core_bar_moved(wp_bool vertical, LONG first);

/* After every pass of the main loop: the bars, the title, autosave. */
void amiga_core_idle(void);

/* The signal autosave's alarm rings, to join the loop's Wait, or 0; and
   what to call when it has rung. */
ULONG amiga_core_alarm_signal(void);

/* The menu strip, as every toolkit builds it: the titles in order, and
   each action's Amiga-key letter (NULL for none) -- process-lifetime
   storage, since a toolkit may keep the pointer. */
#define AMIGA_MENU_GROUP_COUNT 6
wp_menu_group amiga_menu_group(u32 index);
const char *amiga_menu_group_title(wp_menu_group group);
const char *amiga_menu_shortcut(const wp_action *act);

/* ---- ui_<toolkit>.c, for app_shell.c ----------------------------------- */

/* The toolkit's library (WP_FALSE: it will not open), and closing it. */
wp_bool amiga_ui_open_library(void);
void amiga_ui_close_library(void);

/* Builds the window and runs the main loop until the program ends. */
void amiga_ui_run(void);

/* Ask for a paint of the document area, whole or the ruler alone. */
void amiga_ui_redraw(void);
void amiga_ui_redraw_ruler(void);

/* The window's title; the toolkit may keep the pointer, so it is static. */
void amiga_ui_set_title(const char *title);

/* A scroll bar: entries in all, visible of them shown from first, moved
   delta at a time. Clamped, and set without telling the loop. */
void amiga_ui_set_bar(wp_bool vertical, LONG entries, LONG visible, LONG first, LONG delta);

/* A requester over the window: body (shown as it is) under title, with
   gadgets "A|B|C". Answers 1, 2, ... from the left and 0 for the
   rightmost, Intuition's EasyRequest numbering. */
LONG amiga_ui_request(const char *title, const char *gadgets, const char *body);

/* The screen the window is on, or NULL before it is open. */
struct Screen *amiga_ui_screen(void);

/* Ends the main loop, as a quit from the keys does. */
void amiga_ui_quit(void);

#endif /* WP_AMIGA_UI_H */
