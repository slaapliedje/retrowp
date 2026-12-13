/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_AMIGA_UI_COMMON_H
#define WP_AMIGA_UI_COMMON_H

/* What the toolkits without menus or clipping of their own -- ReAction
   and plain GadTools (M29) -- share (ui_common.c): the menu strip as an
   Intuition Menu made by GadTools, and the document area's clip.

   The strip is grouped as every toolkit groups it (amiga_ui.h's
   amiga_menu_group), each item's user data its action. GadToolsBase must
   be open while it is used. */

#include <exec/types.h>
#include <intuition/intuition.h>
#include "types.h"
#include "amiga_ui.h"

/* The strip laid out for a screen's VisualInfo, or NULL. */
struct Menu *amiga_gtmenu_create(APTR visual);
void amiga_gtmenu_free(struct Menu *menus);

/* An IDCMP_MENUPICK's code: every item picked in one go (Intuition's
   NextSelect chain) is handed to amiga_core_menu in order. WP_TRUE when
   one ended the program. */
wp_bool amiga_gtmenu_picked(struct Menu *menus, UWORD code);

/* A paint of the document area kept inside it: the window's layer clipped
   to the area while `paint` runs, so a page wider than the window does
   not draw over the scroll bars in its border. Unclipped if layers.library
   or the region cannot be had. */
void amiga_paint_clipped(struct Window *win, const amiga_area *area,
                         void (*paint)(const amiga_area *area));
void amiga_clip_close(void);   /* layers.library, at the end */

#endif /* WP_AMIGA_UI_COMMON_H */
