/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What ui_reaction.c and ui_gadtools.c share (amiga_ui_common.h): the
   GadTools menu strip and the document area's clip. */
#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <graphics/regions.h>

#include "platform.h"
#include "actions.h"
#include "amiga_ui.h"
#include "amiga_ui_common.h"

static struct NewMenu *build_newmenu(void)
{
    struct NewMenu *nm;
    u32 gi, ai, n = 0;

    nm = (struct NewMenu *)AllocVec((ULONG)sizeof(struct NewMenu) * (WP_ACT_COUNT + AMIGA_MENU_GROUP_COUNT + 1),
                                    MEMF_CLEAR);
    if (nm == NULL) return NULL;
    for (gi = 0; gi < AMIGA_MENU_GROUP_COUNT; gi++) {
        u32 title = n;
        wp_bool any = WP_FALSE;

        nm[n].nm_Type = NM_TITLE;
        nm[n].nm_Label = (CONST_STRPTR)amiga_menu_group_title(amiga_menu_group(gi));
        n++;
        for (ai = 0; ai < (u32)WP_ACT_COUNT; ai++) {
            const wp_action *act = wp_action_menu_order(ai);
            if (act->group != amiga_menu_group(gi)) continue;
            nm[n].nm_Type = NM_ITEM;
            nm[n].nm_Label = (CONST_STRPTR)act->label_utf8;
            nm[n].nm_CommKey = (CONST_STRPTR)amiga_menu_shortcut(act);
            nm[n].nm_UserData = (APTR)(ULONG)(act->id + 1);   /* 0 is none */
            n++;
            any = WP_TRUE;
        }
        if (!any) n = title;                     /* an empty menu is left out */
    }
    nm[n].nm_Type = NM_END;
    return nm;
}

struct Menu *amiga_gtmenu_create(APTR visual)
{
    struct NewMenu *nm = build_newmenu();
    struct Menu *menus;

    if (nm == NULL) return NULL;
    menus = CreateMenus(nm, GTMN_FullMenu, TRUE, TAG_DONE);
    FreeVec(nm);                                 /* the strip does not point into it */
    if (menus == NULL) return NULL;
    /* GTMN_NewLookMenus is V39's; 2.04's GadTools ignores it. */
    if (!LayoutMenus(menus, visual, GTMN_NewLookMenus, TRUE, TAG_DONE)) {
        FreeMenus(menus);
        return NULL;
    }
    return menus;
}

void amiga_gtmenu_free(struct Menu *menus)
{
    if (menus != NULL) FreeMenus(menus);
}

wp_bool amiga_gtmenu_picked(struct Menu *menus, UWORD code)
{
    while (code != MENUNULL && menus != NULL) {
        struct MenuItem *item = ItemAddress(menus, code);
        ULONG ud;
        if (item == NULL) break;
        ud = (ULONG)GTMENUITEM_USERDATA(item);
        if (ud > 0 && ud <= (ULONG)WP_ACT_COUNT) {
            if (amiga_core_menu((wp_action_id)(ud - 1))) return WP_TRUE;
        }
        code = item->NextSelect;
    }
    return WP_FALSE;
}

/* -- The clip ---------------------------------------------------------------- */

struct Library *LayersBase = NULL;

void amiga_paint_clipped(struct Window *win, const amiga_area *area,
                         void (*paint)(const amiga_area *area))
{
    struct Region *r = NULL, *old;
    struct Rectangle rect;

    if (LayersBase == NULL) LayersBase = OpenLibrary((CONST_STRPTR)"layers.library", 37);
    if (LayersBase != NULL && win != NULL && win->WLayer != NULL) r = NewRegion();
    if (r != NULL) {
        rect.MinX = (WORD)area->left;
        rect.MinY = (WORD)area->top;
        rect.MaxX = (WORD)area->right;
        rect.MaxY = (WORD)area->bottom;
        if (!OrRectRegion(r, &rect)) {
            DisposeRegion(r);
            r = NULL;
        }
    }
    if (r == NULL) {
        paint(area);
        return;
    }
    old = InstallClipRegion(win->WLayer, r);
    paint(area);
    (void)InstallClipRegion(win->WLayer, old);
    DisposeRegion(r);
}

void amiga_clip_close(void)
{
    if (LayersBase != NULL) CloseLibrary(LayersBase);
    LayersBase = NULL;
}
