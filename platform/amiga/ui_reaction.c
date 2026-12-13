/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The Amiga shell's ReAction half (M29 T29.3, amiga_ui.h): a window.class
   window holding a layout.gadget of a space.gadget (the document area) and
   two scroller.gadgets, an Intuition menu strip built by GadTools, and the
   main loop. The dialogs are retroplat's backends/reaction. What the
   program does with a paint, a key, a click or a menu pick is
   app_shell.c's. Built when AMIGA_UI is reaction: needs AmigaOS 3.5 or
   later (window.class and its gadgets at V44), 3.2 being the one tried. */
#include <string.h>
#include <stddef.h>

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/classusr.h>
#include <intuition/gadgetclass.h>
#include <intuition/icclass.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>
#include <utility/hooks.h>
#include <libraries/gadtools.h>
#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/scroller.h>
#include <gadgets/space.h>
#include <images/bevel.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>
#include <proto/gadtools.h>
#include <proto/window.h>
#include <proto/layout.h>
#include <proto/scroller.h>
#include <proto/space.h>
#include <intuition/intuitionbase.h>

#include "platform.h"
#include "actions.h"
#include "appname.h"
#include "amiga_ui.h"
#include "reaction_internal.h"

/* Hook and dispatcher calling convention under plain GCC/m68k, as
   ui_mui.c has it: hook in a0, object in a2, message in a1 (no __saveds:
   this build's data is not base-relative). */
#define WP_HOOK(name) \
    ULONG name(struct Hook *hook __asm("a0"), \
                         Object *obj __asm("a2"), APTR msg __asm("a1"))

/* ui_mui.c's numbers, kept for the same jobs. */
#define WP_GID_SPACE 1
#define WP_GID_VBAR  2
#define WP_GID_HBAR  3

struct Library *GadToolsBase = NULL;
struct Library *ScrollerBase = NULL;
struct Library *SpaceBase = NULL;

static Object *g_winobj = NULL;
static struct Window *g_win = NULL;
static Object *g_space = NULL;
static Object *g_vbar = NULL, *g_hbar = NULL;
static struct Screen *g_screen = NULL;
static struct DrawInfo *g_dri = NULL;
static APTR g_visual = NULL;
static struct Menu *g_menus = NULL;
static wp_bool g_quit = WP_FALSE;

static LONG g_vbar_set[4] = { -1, -1, -1, -1 };   /* entries, visible, first, delta */
static LONG g_hbar_set[4] = { -1, -1, -1, -1 };

/* Why the program cannot run, said in an EasyRequest: before the window,
   and before app_shell.c has opened Intuition, so it opens its own. */
static void ui_fail(const char *what, const char *name)
{
    struct Library *ib = OpenLibrary((CONST_STRPTR)"intuition.library", 37);
    struct EasyStruct es;
    struct Library *keep = (struct Library *)IntuitionBase;

    if (ib == NULL) return;
    IntuitionBase = (struct IntuitionBase *)ib;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)WP_APP_NAME;
    es.es_TextFormat = (UBYTE *)"%s\n%s";
    es.es_GadgetFormat = (UBYTE *)"OK";
    {
        ULONG args[2];
        args[0] = (ULONG)what;
        args[1] = (ULONG)(name != NULL ? name : "");
        (void)EasyRequestArgs(NULL, &es, NULL, args);
    }
    IntuitionBase = (struct IntuitionBase *)keep;
    CloseLibrary(ib);
}

static struct Library *open_class(const char *name, const char **missing)
{
    struct Library *lib = OpenLibrary((CONST_STRPTR)name, 44);
    if (lib == NULL && *missing == NULL) *missing = name;
    return lib;
}

wp_bool amiga_ui_open_library(void)
{
    const char *missing = NULL;

    GadToolsBase = OpenLibrary((CONST_STRPTR)"gadtools.library", 39);
    if (GadToolsBase == NULL) missing = "gadtools.library";
    ScrollerBase = open_class("gadgets/scroller.gadget", &missing);
    SpaceBase = open_class("gadgets/space.gadget", &missing);
    if (missing == NULL && !reaction_open()) missing = reaction_missing();
    if (missing != NULL) {
        amiga_ui_close_library();
        ui_fail("needs AmigaOS 3.5 or later's ReAction classes. Missing:", missing);
        return WP_FALSE;
    }
    return WP_TRUE;
}

void amiga_ui_close_library(void)
{
    reaction_close();
    if (SpaceBase) CloseLibrary(SpaceBase);
    if (ScrollerBase) CloseLibrary(ScrollerBase);
    if (GadToolsBase) CloseLibrary(GadToolsBase);
    SpaceBase = ScrollerBase = GadToolsBase = NULL;
}

/* -- The document area: the space.gadget's box, painted straight into the
   window's RastPort (GA_ReadOnly, so a click there is the window's
   IDCMP_MOUSEBUTTONS, not the gadget's; SPACE_Transparent, so a relayout
   does not clear what is painted). */
static wp_bool doc_area(amiga_area *a)
{
    struct Gadget *g = (struct Gadget *)g_space;

    if (g_win == NULL || g == NULL || g->Width <= 0 || g->Height <= 0) return WP_FALSE;
    a->rp = g_win->RPort;
    a->dri = g_dri;
    a->screen = g_screen;
    a->left = (i32)g->LeftEdge;
    a->top = (i32)g->TopEdge;
    a->right = (i32)(g->LeftEdge + g->Width - 1);
    a->bottom = (i32)(g->TopEdge + g->Height - 1);
    return WP_TRUE;
}

void amiga_ui_redraw(void)
{
    amiga_area a;
    if (doc_area(&a)) amiga_core_paint(&a);
}

void amiga_ui_redraw_ruler(void)
{
    amiga_area a;
    if (!doc_area(&a)) return;
    if (!amiga_core_paint_ruler(&a)) amiga_core_paint(&a);
}

/* -- The scroll bars ------------------------------------------------------ */

static LONG bar_top(Object *bar)
{
    ULONG v = 0;
    GetAttr(SCROLLER_Top, bar, &v);
    return (LONG)v;
}

void amiga_ui_set_bar(wp_bool vertical, LONG entries, LONG visible, LONG first, LONG delta)
{
    Object *bar = vertical ? g_vbar : g_hbar;
    LONG *was = vertical ? g_vbar_set : g_hbar_set;

    if (bar == NULL || g_win == NULL) return;
    if (visible < 1) visible = 1;
    if (entries < visible) entries = visible;
    if (first > entries - visible) first = entries - visible;
    if (first < 0) first = 0;
    if (delta < 1) delta = 1;
    if (was[0] == entries && was[1] == visible && was[2] == first && was[3] == delta) return;
    /* SetGadgetAttrs renders it; it notifies no one but ICA_TARGET, and
       that is the window's IDCMP, which the hook below reads only while a
       bar is being moved by hand. */
    SetGadgetAttrs((struct Gadget *)bar, g_win, NULL,
                   SCROLLER_Total, entries, SCROLLER_Visible, visible,
                   SCROLLER_Top, first, SCROLLER_ArrowDelta, delta, TAG_DONE);
    was[0] = entries; was[1] = visible; was[2] = first; was[3] = delta;
}

/* A bar moved to `first` by hand: the view follows, once per position. */
static void bar_moved(wp_bool vertical, LONG first)
{
    LONG *was = vertical ? g_vbar_set : g_hbar_set;

    if (first == was[2]) return;
    was[2] = first;
    if (amiga_core_bar_moved(vertical, first)) amiga_ui_redraw();
}

/* -- Input: the IntuiMessages app_shell.c reads are handed over whole, by
   window.class's IDCMP hook, before window.class looks at them. A bar's
   knob being dragged reports through IDCMP_IDCMPUPDATE (its ICA_TARGET),
   so the view moves with it, not only when it is let go. */
static WP_HOOK(idcmp_hook)
{
    struct IntuiMessage *imsg = (struct IntuiMessage *)msg;
    amiga_area a;

    WP_UNUSED(hook);
    WP_UNUSED(obj);
    if (imsg == NULL) return 0;
    if (imsg->Class == IDCMP_IDCMPUPDATE) {
        struct TagItem *tags = (struct TagItem *)imsg->IAddress;
        ULONG id = GetTagData(GA_ID, 0, tags);
        if (id == WP_GID_VBAR || id == WP_GID_HBAR) {
            bar_moved((wp_bool)(id == WP_GID_VBAR),
                      (LONG)GetTagData(SCROLLER_Top, (ULONG)bar_top(id == WP_GID_VBAR ? g_vbar : g_hbar), tags));
        }
        return 0;
    }
    if (doc_area(&a)) (void)amiga_core_input(&a, imsg);
    return 0;
}

static struct Hook g_idcmp_hook;

/* -- The menu strip: GadTools' NewMenu, grouped as every toolkit groups
   it (amiga_menu_group), each item's user data its action. */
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

static wp_bool build_menus(void)
{
    struct NewMenu *nm = build_newmenu();

    if (nm == NULL) return WP_FALSE;
    g_menus = CreateMenus(nm, GTMN_FullMenu, TRUE, TAG_DONE);
    FreeVec(nm);                                 /* CreateMenus copied it */
    if (g_menus == NULL) return WP_FALSE;
    if (!LayoutMenus(g_menus, g_visual, GTMN_NewLookMenus, TRUE, TAG_DONE)) {
        FreeMenus(g_menus);
        g_menus = NULL;
        return WP_FALSE;
    }
    return WP_TRUE;
}

/* Every item picked in one go (Intuition's NextSelect chain), in order.
   WP_TRUE when one ended the program. */
static wp_bool menu_picked(UWORD code)
{
    while (code != MENUNULL && g_menus != NULL) {
        struct MenuItem *item = ItemAddress(g_menus, code);
        ULONG ud;
        if (item == NULL) break;
        ud = (ULONG)GTMENUITEM_USERDATA(item);
        if (ud > 0 && ud <= (ULONG)WP_ACT_COUNT) {
            if (amiga_core_menu((wp_action_id)(ud - 1))) return WP_TRUE;
            if (g_win == NULL || g_menus == NULL) break;
        }
        code = item->NextSelect;
    }
    return WP_FALSE;
}

/* -- The small things ------------------------------------------------------ */

void amiga_ui_set_title(const char *title)
{
    if (g_win != NULL) SetWindowTitles(g_win, (CONST_STRPTR)title, (CONST_STRPTR)~0);
}

LONG amiga_ui_request(const char *title, const char *gadgets, const char *body)
{
    return reaction_request(title, gadgets, body);
}

struct Screen *amiga_ui_screen(void)
{
    return g_win != NULL ? g_screen : NULL;
}

void amiga_ui_quit(void)
{
    g_quit = WP_TRUE;
}

/* -- The window and the loop ------------------------------------------------ */

static Object *new_bar(ULONG id, ULONG orientation)
{
    return NewObject(SCROLLER_GetClass(), NULL,
                     GA_ID, id,
                     GA_RelVerify, TRUE,
                     ICA_TARGET, ICTARGET_IDCMP,
                     SCROLLER_Orientation, orientation,
                     SCROLLER_Arrows, TRUE,
                     SCROLLER_Total, 1, SCROLLER_Visible, 1, SCROLLER_Top, 0,
                     TAG_DONE);
}

static void dispose_all(void)
{
    if (g_winobj != NULL) DisposeObject(g_winobj);  /* and its layout, gadgets */
    g_winobj = NULL;
    g_win = NULL;
    g_space = g_vbar = g_hbar = NULL;
    if (g_menus != NULL) FreeMenus(g_menus);
    g_menus = NULL;
    if (g_visual != NULL) FreeVisualInfo(g_visual);
    g_visual = NULL;
    if (g_dri != NULL) FreeScreenDrawInfo(g_screen, g_dri);
    g_dri = NULL;
    if (g_screen != NULL) UnlockPubScreen(NULL, g_screen);
    g_screen = NULL;
}

void amiga_ui_run(void)
{
    Object *row, *root;
    ULONG win_sig = 0;
    WORD top, w, h;

    g_screen = LockPubScreen(NULL);
    if (g_screen == NULL) { ui_fail("could not open its window:", "no screen"); return; }
    g_dri = GetScreenDrawInfo(g_screen);
    g_visual = GetVisualInfo(g_screen, TAG_DONE);
    if (g_dri == NULL || g_visual == NULL || !build_menus()) {
        dispose_all();
        ui_fail("could not open its window:", "the menus");
        return;
    }

    g_space = NewObject(SPACE_GetClass(), NULL,
                        GA_ID, WP_GID_SPACE,
                        GA_ReadOnly, TRUE,
                        SPACE_Transparent, TRUE,
                        SPACE_MinWidth, 300,
                        SPACE_MinHeight, 100,
                        TAG_DONE);
    g_vbar = new_bar(WP_GID_VBAR, SORIENT_VERT);
    g_hbar = new_bar(WP_GID_HBAR, SORIENT_HORIZ);
    row = NewObject(LAYOUT_GetClass(), NULL,
                    LAYOUT_Orientation, LAYOUT_ORIENT_HORIZ,
                    LAYOUT_SpaceOuter, FALSE,
                    LAYOUT_InnerSpacing, 0,
                    LAYOUT_AddChild, (ULONG)g_space,
                    LAYOUT_AddChild, (ULONG)g_vbar,
                    CHILD_WeightedWidth, 0,
                    TAG_DONE);
    root = NewObject(LAYOUT_GetClass(), NULL,
                     LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
                     LAYOUT_SpaceOuter, FALSE,
                     LAYOUT_InnerSpacing, 0,
                     LAYOUT_AddChild, (ULONG)row,
                     LAYOUT_AddChild, (ULONG)g_hbar,
                     CHILD_WeightedHeight, 0,
                     TAG_DONE);
    if (root == NULL) {
        /* A layout disposes its children with it; none was made, so
           whatever was is disposed here. */
        if (row != NULL) DisposeObject(row);
        else {
            if (g_space) DisposeObject(g_space);
            if (g_vbar) DisposeObject(g_vbar);
        }
        if (g_hbar) DisposeObject(g_hbar);
        g_space = g_vbar = g_hbar = NULL;
        dispose_all();
        ui_fail("could not open its window:", "the gadgets");
        return;
    }

    /* As MUI's window had it: the whole screen under its title bar, less
       nothing -- a word processor wants the room. */
    top = (WORD)(g_screen->BarHeight + 1);
    w = (WORD)g_screen->Width;
    h = (WORD)(g_screen->Height - top);

    g_idcmp_hook.h_Entry = (ULONG (*)())(APTR)idcmp_hook;   /* ULONG is not HOOKFUNC's unsigned long here */
    g_idcmp_hook.h_SubEntry = NULL;
    g_idcmp_hook.h_Data = NULL;

    g_winobj = NewObject(WINDOW_GetClass(), NULL,
                         WA_Title, (ULONG)WP_APP_NAME,
                         WA_PubScreen, (ULONG)g_screen,
                         WA_Left, 0,
                         WA_Top, top,
                         WA_Width, w,
                         WA_Height, h,
                         WA_DragBar, TRUE,
                         WA_CloseGadget, TRUE,
                         WA_DepthGadget, TRUE,
                         WA_SizeGadget, TRUE,
                         WA_SizeBBottom, TRUE,
                         WA_Activate, TRUE,
                         WA_SmartRefresh, TRUE,
                         WA_ReportMouse, TRUE,
                         WA_NewLookMenus, TRUE,
                         WA_IDCMP, IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                                   IDCMP_MENUPICK | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE |
                                   IDCMP_GADGETUP | IDCMP_IDCMPUPDATE | IDCMP_REFRESHWINDOW,
                         WINDOW_IDCMPHook, (ULONG)&g_idcmp_hook,
                         WINDOW_IDCMPHookBits, IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS |
                                               IDCMP_MOUSEMOVE | IDCMP_IDCMPUPDATE,
                         WINDOW_MenuStrip, (ULONG)g_menus,
                         WINDOW_Layout, (ULONG)root,
                         TAG_DONE);
    if (g_winobj == NULL) {
        DisposeObject(root);
        g_space = g_vbar = g_hbar = NULL;
        dispose_all();
        ui_fail("could not open its window:", "window.class");
        return;
    }

    g_win = (struct Window *)DoMethod(g_winobj, WM_OPEN, NULL);
    if (g_win != NULL) {
        GetAttr(WINDOW_SigMask, g_winobj, &win_sig);
        reaction_set_window(g_win, WP_APP_NAME);
        amiga_core_opened();
        amiga_ui_redraw();
        g_quit = WP_FALSE;

        for (;;) {
            ULONG sigs, result;
            UWORD code = 0;
            wp_bool end = WP_FALSE;

            while ((result = DoMethod(g_winobj, WM_HANDLEINPUT, &code)) != WMHI_LASTMSG) {
                switch (result & WMHI_CLASSMASK) {
                case WMHI_CLOSEWINDOW:
                    /* File > Quit by another name: it asks first. */
                    end = amiga_core_menu(WP_ACT_FILE_QUIT);
                    break;
                case WMHI_MENUPICK:
                    end = menu_picked(code);
                    break;
                case WMHI_NEWSIZE:
                    amiga_ui_redraw();
                    break;
                case WMHI_GADGETUP:
                    if ((result & WMHI_GADGETMASK) == WP_GID_VBAR) bar_moved(WP_TRUE, bar_top(g_vbar));
                    else if ((result & WMHI_GADGETMASK) == WP_GID_HBAR) bar_moved(WP_FALSE, bar_top(g_hbar));
                    break;
                default:
                    break;
                }
                if (end || g_quit) break;
            }
            if (end) break;
            if (g_quit) {
                /* From the keys, once the writer has answered: asking
                   again only confirms it, as MUI's ReturnID_Quit does. */
                if (amiga_core_quit()) break;
                g_quit = WP_FALSE;
            }
            amiga_core_idle();

            sigs = Wait(win_sig | SIGBREAKF_CTRL_C | amiga_core_alarm_signal());
            if (sigs & SIGBREAKF_CTRL_C) {
                /* Ctrl-C or BREAK from the Shell: a way out, so it asks. */
                if (amiga_core_quit()) break;
                amiga_ui_redraw();
            }
        }
        reaction_set_window(NULL, WP_APP_NAME);
        DoMethod(g_winobj, WM_CLOSE, NULL);
    } else {
        ui_fail("could not open its window:", "too small a screen?");
    }
    dispose_all();
}
