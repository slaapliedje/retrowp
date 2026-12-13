/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The Amiga shell's plain half (M29 T29.4, amiga_ui.h): an Intuition
   window with its scroll bars in its borders, as Workbench's own windows
   have them (propgclass knobs, buttongclass arrows with sysiclass
   images), the GadTools menu strip ui_reaction.c also uses, and the main
   loop over the window's own IDCMP port. The dialogs are retroplat's
   backends/gadtools. Built when AMIGA_UI is gadtools: nothing beyond
   Workbench 2.04 (V37), no MUI, no ReAction. */
#include <string.h>
#include <stddef.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/classusr.h>
#include <intuition/gadgetclass.h>
#include <intuition/imageclass.h>
#include <intuition/icclass.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>
#include <libraries/gadtools.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>
#include <proto/gadtools.h>

#include "platform.h"
#include "actions.h"
#include "appname.h"
#include "amiga_ui.h"
#include "amiga_ui_common.h"
#include "gadtools_internal.h"

/* The border gadgets. */
enum { BAR_V = 0, BAR_H = 1 };
#define GID_VPROP  1
#define GID_HPROP  2
#define GID_UP     3
#define GID_DOWN   4
#define GID_LEFT   5
#define GID_RIGHT  6

/* propgclass keeps its numbers in 16 bits: a bar longer than this is
   scaled down by a power of two, and its knob's top scaled back up. */
#define PROP_MAX 32767L

static struct Window *g_win = NULL;
static struct Screen *g_screen = NULL;
static struct DrawInfo *g_dri = NULL;
static APTR g_visual = NULL;
static struct Menu *g_menus = NULL;
static wp_bool g_quit = WP_FALSE;

static Object *g_prop[2] = { NULL, NULL };
static Object *g_arrow[4] = { NULL, NULL, NULL, NULL };   /* up, down, left, right */
static Object *g_image[5] = { NULL, NULL, NULL, NULL, NULL }; /* up, down, left, right, size */

/* Per bar: entries, visible, first, delta as last set; the scale. */
static LONG g_bar[2][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };
static LONG g_scale[2] = { 1, 1 };

/* Why the program cannot run, in an EasyRequest: before the window, and
   before app_shell.c has opened Intuition, so it opens its own. */
static void ui_fail(const char *what, const char *name)
{
    struct Library *ib = OpenLibrary((CONST_STRPTR)"intuition.library", 37);
    struct Library *keep = (struct Library *)IntuitionBase;
    struct EasyStruct es;
    ULONG args[2];

    if (ib == NULL) return;
    IntuitionBase = (struct IntuitionBase *)ib;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)WP_APP_NAME;
    es.es_TextFormat = (UBYTE *)"%s\n%s";
    es.es_GadgetFormat = (UBYTE *)"OK";
    args[0] = (ULONG)what;
    args[1] = (ULONG)(name != NULL ? name : "");
    (void)EasyRequestArgs(NULL, &es, NULL, args);
    IntuitionBase = (struct IntuitionBase *)keep;
    CloseLibrary(ib);
}

wp_bool amiga_ui_open_library(void)
{
    if (!gadtools_open()) {
        ui_fail("needs Workbench 2.04 or later. Missing:", "gadtools.library");
        return WP_FALSE;
    }
    return WP_TRUE;
}

void amiga_ui_close_library(void)
{
    amiga_clip_close();
    gadtools_close();
}

/* -- The document area: the window inside its borders. ------------------ */

static wp_bool doc_area(amiga_area *a)
{
    if (g_win == NULL) return WP_FALSE;
    a->rp = g_win->RPort;
    a->dri = g_dri;
    a->screen = g_screen;
    a->left = (i32)g_win->BorderLeft;
    a->top = (i32)g_win->BorderTop;
    a->right = (i32)(g_win->Width - g_win->BorderRight - 1);
    a->bottom = (i32)(g_win->Height - g_win->BorderBottom - 1);
    return (wp_bool)(a->right > a->left && a->bottom > a->top);
}

void amiga_ui_redraw(void)
{
    amiga_area a;
    if (doc_area(&a)) amiga_paint_clipped(g_win, &a, amiga_core_paint);
}

static void paint_ruler(const amiga_area *a)
{
    if (!amiga_core_paint_ruler(a)) amiga_core_paint(a);
}

void amiga_ui_redraw_ruler(void)
{
    amiga_area a;
    if (doc_area(&a)) amiga_paint_clipped(g_win, &a, paint_ruler);
}

/* -- The scroll bars ------------------------------------------------------ */

void amiga_ui_set_bar(wp_bool vertical, LONG entries, LONG visible, LONG first, LONG delta)
{
    int b = vertical ? BAR_V : BAR_H;
    LONG *was = g_bar[b];
    LONG s = 1;

    if (g_prop[b] == NULL || g_win == NULL) return;
    if (visible < 1) visible = 1;
    if (entries < visible) entries = visible;
    if (first > entries - visible) first = entries - visible;
    if (first < 0) first = 0;
    if (delta < 1) delta = 1;
    if (was[0] == entries && was[1] == visible && was[2] == first && was[3] == delta) return;
    while (entries / s > PROP_MAX) s <<= 1;
    g_scale[b] = s;
    /* Notifies only ICA_TARGET, the window's IDCMP, read below only for
       a knob moved by hand: a top the program set matches was[2]. */
    SetGadgetAttrs((struct Gadget *)g_prop[b], g_win, NULL,
                   PGA_Total, (ULONG)(entries / s), PGA_Visible, (ULONG)(visible / s),
                   PGA_Top, (ULONG)(first / s), TAG_DONE);
    was[0] = entries; was[1] = visible; was[2] = first; was[3] = delta;
}

/* A bar moved to `first` by hand: the view follows, once per position. */
static void bar_moved(int b, LONG first)
{
    LONG *was = g_bar[b];

    if (first > was[0] - was[1]) first = was[0] - was[1];
    if (first < 0) first = 0;
    /* Setting the knob reports it too, in the knob's scaled units: a
       position the same once scaled is where the program put it. */
    if (first / g_scale[b] == was[2] / g_scale[b]) return;
    was[2] = first;
    if (amiga_core_bar_moved((wp_bool)(b == BAR_V), first)) amiga_ui_redraw();
}

/* An arrow held: a step each time buttongclass says it is still down. */
static void arrow_step(int b, int dir)
{
    LONG *was = g_bar[b];
    LONG first;

    if (was[0] < 0) return;
    first = was[2] + (LONG)dir * was[3];
    bar_moved(b, first);
    if (g_prop[b] != NULL && g_win != NULL) {
        SetGadgetAttrs((struct Gadget *)g_prop[b], g_win, NULL,
                       PGA_Top, (ULONG)(was[2] / g_scale[b]), TAG_DONE);
    }
}

static LONG prop_top(int b)
{
    ULONG v = 0;
    GetAttr(PGA_Top, g_prop[b], &v);
    return (LONG)v * g_scale[b];
}

static void gadget_said(ULONG id, struct TagItem *tags)
{
    switch (id) {
    case GID_VPROP:
        bar_moved(BAR_V, (LONG)GetTagData(PGA_Top, 0, tags) * g_scale[BAR_V]);
        break;
    case GID_HPROP:
        bar_moved(BAR_H, (LONG)GetTagData(PGA_Top, 0, tags) * g_scale[BAR_H]);
        break;
    case GID_UP:    arrow_step(BAR_V, -1); break;
    case GID_DOWN:  arrow_step(BAR_V, 1);  break;
    case GID_LEFT:  arrow_step(BAR_H, -1); break;
    case GID_RIGHT: arrow_step(BAR_H, 1);  break;
    default: break;
    }
}

/* -- The small things ------------------------------------------------------ */

void amiga_ui_set_title(const char *title)
{
    if (g_win != NULL) SetWindowTitles(g_win, (CONST_STRPTR)title, (CONST_STRPTR)~0);
}

LONG amiga_ui_request(const char *title, const char *gadgets, const char *body)
{
    return gadtools_request(title, gadgets, body);
}

struct Screen *amiga_ui_screen(void)
{
    return g_win != NULL ? g_screen : NULL;
}

void amiga_ui_quit(void)
{
    g_quit = WP_TRUE;
}

/* -- The window ------------------------------------------------------------ */

static Object *sys_image(ULONG which, ULONG size)
{
    return NewObject(NULL, (CONST_STRPTR)SYSICLASS,
                     SYSIA_DrawInfo, (ULONG)g_dri, SYSIA_Which, which, SYSIA_Size, size, TAG_DONE);
}

static UWORD image_w(Object *im) { return im != NULL ? (UWORD)((struct Image *)im)->Width : 16; }
static UWORD image_h(Object *im) { return im != NULL ? (UWORD)((struct Image *)im)->Height : 11; }

/* The bars as Workbench draws them: in the right and bottom borders,
   which the size gadget makes wide enough (WA_SizeBRight/Bottom), arrows
   at the size gadget's end, the knob filling the rest. Each is linked to
   the one before, so the first is the list. */
static struct Gadget *make_border_gadgets(void)
{
    ULONG size = (g_screen->Flags & SCREENHIRES) ? SYSISIZE_MEDRES : SYSISIZE_LOWRES;
    UWORD sw, sh, top;
    Object *prev = NULL;
    int i;

    static const ULONG which[5] = { UPIMAGE, DOWNIMAGE, LEFTIMAGE, RIGHTIMAGE, SIZEIMAGE };
    static const ULONG aid[4] = { GID_UP, GID_DOWN, GID_LEFT, GID_RIGHT };

    for (i = 0; i < 5; i++) {
        g_image[i] = sys_image(which[i], size);
        if (g_image[i] == NULL) return NULL;
    }
    sw = image_w(g_image[4]);
    sh = image_h(g_image[4]);
    top = (UWORD)(g_screen->WBorTop + g_screen->Font->ta_YSize + 1);

    /* The arrows: down above the size gadget, up above down; right left
       of the size gadget, left left of right. */
    {
        WORD rel_right[4], rel_bottom[4];
        rel_right[1] = (WORD)(1 - image_w(g_image[1]));
        rel_bottom[1] = (WORD)(1 - sh - image_h(g_image[1]));
        rel_right[0] = (WORD)(1 - image_w(g_image[0]));
        rel_bottom[0] = (WORD)(rel_bottom[1] - image_h(g_image[0]));
        rel_right[3] = (WORD)(1 - sw - image_w(g_image[3]));
        rel_bottom[3] = (WORD)(1 - image_h(g_image[3]));
        rel_right[2] = (WORD)(rel_right[3] - image_w(g_image[2]));
        rel_bottom[2] = (WORD)(1 - image_h(g_image[2]));
        for (i = 0; i < 4; i++) {
            g_arrow[i] = NewObject(NULL, (CONST_STRPTR)BUTTONGCLASS,
                                   GA_ID, aid[i],
                                   GA_Image, (ULONG)g_image[i],
                                   GA_RelRight, (ULONG)(LONG)rel_right[i],
                                   GA_RelBottom, (ULONG)(LONG)rel_bottom[i],
                                   GA_Width, (ULONG)image_w(g_image[i]),
                                   GA_Height, (ULONG)image_h(g_image[i]),
                                   i < 2 ? GA_RightBorder : GA_BottomBorder, TRUE,
                                   GA_RelVerify, TRUE,
                                   ICA_TARGET, ICTARGET_IDCMP,
                                   prev != NULL ? GA_Previous : TAG_IGNORE, (ULONG)prev,
                                   TAG_DONE);
            if (g_arrow[i] == NULL) return NULL;
            prev = g_arrow[i];
        }
    }

    /* The knobs, the space between the window's edge and the arrows. */
    g_prop[BAR_V] = NewObject(NULL, (CONST_STRPTR)PROPGCLASS,
                              GA_ID, GID_VPROP,
                              GA_RelRight, (ULONG)(LONG)(-(WORD)sw + 5),
                              GA_Top, (ULONG)(top + 1),
                              GA_Width, (ULONG)(sw - 8),
                              GA_RelHeight, (ULONG)(LONG)(-(WORD)top - (WORD)sh
                                                          - (WORD)image_h(g_image[0])
                                                          - (WORD)image_h(g_image[1]) - 2),
                              GA_RightBorder, TRUE,
                              GA_RelVerify, TRUE,
                              GA_Immediate, TRUE,
                              PGA_Freedom, FREEVERT,
                              PGA_NewLook, TRUE,
                              PGA_Borderless, TRUE,
                              PGA_Total, 1, PGA_Visible, 1, PGA_Top, 0,
                              ICA_TARGET, ICTARGET_IDCMP,
                              GA_Previous, (ULONG)prev,
                              TAG_DONE);
    if (g_prop[BAR_V] == NULL) return NULL;
    g_prop[BAR_H] = NewObject(NULL, (CONST_STRPTR)PROPGCLASS,
                              GA_ID, GID_HPROP,
                              GA_Left, (ULONG)(g_screen->WBorLeft),
                              GA_RelBottom, (ULONG)(LONG)(-(WORD)sh + 3),
                              GA_RelWidth, (ULONG)(LONG)(-(WORD)g_screen->WBorLeft - (WORD)sw
                                                         - (WORD)image_w(g_image[2])
                                                         - (WORD)image_w(g_image[3]) - 1),
                              GA_Height, (ULONG)(sh - 4),
                              GA_BottomBorder, TRUE,
                              GA_RelVerify, TRUE,
                              GA_Immediate, TRUE,
                              PGA_Freedom, FREEHORIZ,
                              PGA_NewLook, TRUE,
                              PGA_Borderless, TRUE,
                              PGA_Total, 1, PGA_Visible, 1, PGA_Top, 0,
                              ICA_TARGET, ICTARGET_IDCMP,
                              GA_Previous, (ULONG)g_prop[BAR_V],
                              TAG_DONE);
    if (g_prop[BAR_H] == NULL) return NULL;
    return (struct Gadget *)g_arrow[0];
}

static void dispose_all(void)
{
    int i;

    if (g_win != NULL) {
        ClearMenuStrip(g_win);
        CloseWindow(g_win);       /* the gadgets come off with it */
    }
    g_win = NULL;
    for (i = 0; i < 2; i++) { if (g_prop[i]) DisposeObject(g_prop[i]); g_prop[i] = NULL; }
    for (i = 0; i < 4; i++) { if (g_arrow[i]) DisposeObject(g_arrow[i]); g_arrow[i] = NULL; }
    for (i = 0; i < 5; i++) { if (g_image[i]) DisposeObject(g_image[i]); g_image[i] = NULL; }
    amiga_gtmenu_free(g_menus);
    g_menus = NULL;
    if (g_visual != NULL) FreeVisualInfo(g_visual);
    g_visual = NULL;
    if (g_dri != NULL) FreeScreenDrawInfo(g_screen, g_dri);
    g_dri = NULL;
    if (g_screen != NULL) UnlockPubScreen(NULL, g_screen);
    g_screen = NULL;
}

/* One message from the window: WP_TRUE when the program is to end. The
   input app_shell.c reads is handed over while it is still the
   program's; anything that may open a dialog is replied first. */
static wp_bool handle(struct IntuiMessage *m)
{
    ULONG cls = m->Class;
    UWORD code = m->Code;
    amiga_area a;

    switch (cls) {
    case IDCMP_RAWKEY:
    case IDCMP_MOUSEBUTTONS:
    case IDCMP_MOUSEMOVE:
        if (doc_area(&a)) (void)amiga_core_input(&a, m);
        ReplyMsg((struct Message *)m);
        return WP_FALSE;
    case IDCMP_IDCMPUPDATE: {
        struct TagItem *tags = (struct TagItem *)m->IAddress;
        gadget_said(GetTagData(GA_ID, 0, tags), tags);
        ReplyMsg((struct Message *)m);
        return WP_FALSE;
    }
    default:
        break;
    }
    ReplyMsg((struct Message *)m);
    switch (cls) {
    case IDCMP_CLOSEWINDOW:
        return amiga_core_menu(WP_ACT_FILE_QUIT);   /* File > Quit: it asks */
    case IDCMP_MENUPICK:
        return amiga_gtmenu_picked(g_menus, code);
    case IDCMP_NEWSIZE:
        amiga_ui_redraw();
        break;
    case IDCMP_REFRESHWINDOW:
        BeginRefresh(g_win);
        EndRefresh(g_win, TRUE);
        break;
    case IDCMP_GADGETUP:
        /* A knob let go: where it ended, in case its last move was not
           reported. */
        if (g_prop[BAR_V] != NULL) bar_moved(BAR_V, prop_top(BAR_V));
        if (g_prop[BAR_H] != NULL) bar_moved(BAR_H, prop_top(BAR_H));
        break;
    default:
        break;
    }
    return WP_FALSE;
}

void amiga_ui_run(void)
{
    struct Gadget *glist;
    WORD top;

    g_screen = LockPubScreen(NULL);
    if (g_screen == NULL) { ui_fail("could not open its window:", "no screen"); return; }
    g_dri = GetScreenDrawInfo(g_screen);
    g_visual = GetVisualInfo(g_screen, TAG_DONE);
    if (g_dri == NULL || g_visual == NULL || (g_menus = amiga_gtmenu_create(g_visual)) == NULL) {
        dispose_all();
        ui_fail("could not open its window:", "the menus");
        return;
    }
    glist = make_border_gadgets();
    if (glist == NULL) {
        dispose_all();
        ui_fail("could not open its window:", "the scroll bars");
        return;
    }

    /* As the other toolkits have it: the whole screen under its title bar. */
    top = (WORD)(g_screen->BarHeight + 1);
    g_win = OpenWindowTags(NULL,
                           WA_Left, 0,
                           WA_Top, (ULONG)top,
                           WA_Width, (ULONG)g_screen->Width,
                           WA_Height, (ULONG)(g_screen->Height - top),
                           WA_MinWidth, 160,
                           WA_MinHeight, 80,
                           WA_MaxWidth, (ULONG)~0,
                           WA_MaxHeight, (ULONG)~0,
                           WA_Title, (ULONG)WP_APP_NAME,
                           WA_PubScreen, (ULONG)g_screen,
                           WA_Gadgets, (ULONG)glist,
                           WA_DragBar, TRUE,
                           WA_CloseGadget, TRUE,
                           WA_DepthGadget, TRUE,
                           WA_SizeGadget, TRUE,
                           WA_SizeBRight, TRUE,
                           WA_SizeBBottom, TRUE,
                           WA_Activate, TRUE,
                           WA_SmartRefresh, TRUE,
                           WA_ReportMouse, TRUE,
                           WA_NewLookMenus, TRUE,
                           WA_IDCMP, (ULONG)(IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                                             IDCMP_MENUPICK | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE |
                                             IDCMP_GADGETUP | IDCMP_IDCMPUPDATE |
                                             IDCMP_REFRESHWINDOW),
                           TAG_DONE);
    if (g_win == NULL) {
        dispose_all();
        ui_fail("could not open its window:", "too small a screen?");
        return;
    }
    SetMenuStrip(g_win, g_menus);
    gadtools_set_window(g_win, WP_APP_NAME);
    amiga_core_opened();
    amiga_ui_redraw();
    g_quit = WP_FALSE;

    for (;;) {
        struct IntuiMessage *m;
        ULONG sigs;
        wp_bool end = WP_FALSE;

        while (!end && (m = (struct IntuiMessage *)GetMsg(g_win->UserPort)) != NULL) {
            end = handle(m);
            if (g_quit) break;
        }
        if (end) break;
        if (g_quit) {
            /* From the keys, once the writer has answered: asking again
               only confirms it. */
            if (amiga_core_quit()) break;
            g_quit = WP_FALSE;
        }
        amiga_core_idle();
        sigs = Wait((1UL << g_win->UserPort->mp_SigBit) | SIGBREAKF_CTRL_C | amiga_core_alarm_signal());
        if (sigs & SIGBREAKF_CTRL_C) {
            if (amiga_core_quit()) break;
            amiga_ui_redraw();
        }
    }
    gadtools_set_window(NULL, WP_APP_NAME);
    {
        /* Messages still queued are replied before the window goes. */
        struct IntuiMessage *m;
        Forbid();
        while ((m = (struct IntuiMessage *)GetMsg(g_win->UserPort)) != NULL) ReplyMsg((struct Message *)m);
        Permit();
    }
    dispose_all();
}
