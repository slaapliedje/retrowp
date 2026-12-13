/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The Amiga shell's MUI half (M29 T29.1, amiga_ui.h): muimaster.library,
   the application and its window, the document area as a custom Area
   class, the scroll bars, the menu strip, the form dialog and the main
   loop. What the program does with a paint, a key, a click or a menu pick
   is app_shell.c's. Built when AMIGA_UI is mui, the default. */
#include <string.h>
#include <stddef.h>

#include <exec/types.h>
#include <intuition/classusr.h>
#include <intuition/classes.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>
#include <libraries/mui.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>
#include <proto/muimaster.h>

#include "platform.h"
#include "actions.h"
#include "appname.h"
#include "amiga_ui.h"

/* As app_shell.c has it: ULONG is what IPTR is on a 32-bit target. */
#define IPTR ULONG

#ifndef MAKE_ID
#define MAKE_ID(a,b,c,d) ((ULONG)(a)<<24 | (ULONG)(b)<<16 | (ULONG)(c)<<8 | (ULONG)(d))
#endif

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


static Object *g_app = NULL;
static Object *g_win = NULL;
static Object *g_editor = NULL;

wp_bool amiga_ui_open_library(void)
{
    /* MUIMASTER_VMIN (mui.h's own suggested minimum, 20) is newer than
       the actually-installed MUI 3.8's library version (19, per the
       aminet mui38usr.lha Install-MUI script's own "current_libver 19")
       -- OpenLibrary with that minimum fails on this real fixture.
       Version 0 (accept whatever is installed) is what the Phase 0
       muitest probe already proved works. */
    MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, 0);
    return (wp_bool)(MUIMasterBase != NULL);
}

void amiga_ui_close_library(void)
{
    if (MUIMasterBase) CloseLibrary(MUIMasterBase);
    MUIMasterBase = NULL;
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

/* The area MUI gave the object, for app_shell.c (amiga_ui.h). */
static void editor_area(Object *obj, amiga_area *a)
{
    a->rp = _rp(obj);
    a->dri = _dri(obj);
    a->screen = NULL;
    GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&a->screen);
    a->left = (i32)_mleft(obj);
    a->top = (i32)_mtop(obj);
    a->right = (i32)_mright(obj);
    a->bottom = (i32)_mbottom(obj);
}

static ULONG editor_draw(struct IClass *cl, Object *obj, struct MUIP_Draw *msg)
{
    amiga_area a;

    DoSuperMethodA(cl, obj, (Msg)msg);
    editor_area(obj, &a);
    if ((msg->flags & MADF_DRAWUPDATE) && amiga_core_paint_ruler(&a)) return 0;
    if (!(msg->flags & MADF_DRAWOBJECT)) return 0;
    amiga_core_paint(&a);
    return 0;
}

/* Every raw key, click and move is the program's: eaten, or something
   further along MUI's chain took an unconsumed Escape for the close gadget
   (app_shell.c's amiga_core_input says how that was found). */
static ULONG editor_handleevent(struct IClass *cl, Object *obj, struct MUIP_HandleEvent *msg)
{
    amiga_area a;

    WP_UNUSED(cl);
    if (msg->imsg == NULL) return 0;
    editor_area(obj, &a);
    return amiga_core_input(&a, msg->imsg) ? MUI_EventHandlerRC_Eat : 0;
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
   where the view is (app_shell.c's amiga_update_bars) WITHOUT notification, or
   following the caret would read as a scroll by hand. The key handler
   sets them too, after its paint: set only from the loop, a key's bar
   lagged one keystroke behind. Each follows the caret first, as the
   paint does (the layouts are current: amiga_relayout_after_edit), so
   whichever runs first, the other finds nothing to move. Draw itself
   sets nothing outside its own object. */
#define WP_RETURNID_VBAR 900
#define WP_RETURNID_HBAR 901

static Object *g_vbar = NULL, *g_hbar = NULL;
static LONG    g_vbar_set[4] = { -1, -1, -1, -1 };   /* entries, visible, first, delta */
static LONG    g_hbar_set[4] = { -1, -1, -1, -1 };

void amiga_ui_set_bar(wp_bool vertical, LONG entries, LONG visible, LONG first, LONG delta)
{
    Object *bar = vertical ? g_vbar : g_hbar;
    LONG *was = vertical ? g_vbar_set : g_hbar_set;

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

static Object *build_menustrip(void)
{
    Object *strip;
    u32 gi, ai;

    strip = MenustripObject, End;
    if (strip == NULL) return NULL;

    for (gi = 0; gi < AMIGA_MENU_GROUP_COUNT; gi++) {
        Object *menu;
        wp_bool any = WP_FALSE;

        menu = MenuObjectT((CONST_STRPTR)amiga_menu_group_title(amiga_menu_group(gi))), End;
        if (menu == NULL) continue;

        for (ai = 0; ai < (u32)WP_ACT_COUNT; ai++) {
            const wp_action *act = wp_action_menu_order(ai);
            Object *item;
            const char *shortcut;

            if (act->group != amiga_menu_group(gi)) continue;

            /* Shared rule via a shared helper, not a local copy: this
               used to reduce to shortcut_ascii + 0x40 applied
               unconditionally, right for 0x01..0x1A ('A'..'Z') but
               turning WP_ACT_FORMAT_SIZE's 0x1D into ']'. Mac had its
               own separate copy of the same decision and got it wrong
               differently (never derived an accelerator at all), so both
               now call platform/common/menucheck.h's one function. */
            shortcut = amiga_menu_shortcut(act);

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

void amiga_ui_redraw(void)
{
    if (g_editor != NULL) MUI_Redraw(g_editor, MADF_DRAWOBJECT);
}

void amiga_ui_redraw_ruler(void)
{
    if (g_editor != NULL) MUI_Redraw(g_editor, MADF_DRAWUPDATE);
}

/* MUI keeps the pointer, not a copy (app_shell.c keeps it static). */
void amiga_ui_set_title(const char *title)
{
    if (g_win != NULL) set(g_win, MUIA_Window_Title, (IPTR)title);
}

/* MUI_Request's body is a printf format: the text goes in as an argument,
   so a '%' in it is shown, not expanded. */
LONG amiga_ui_request(const char *title, const char *gadgets, const char *body)
{
    return MUI_Request(g_app, g_win, 0, (CONST_STRPTR)title, (CONST_STRPTR)gadgets,
                       (CONST_STRPTR)"%s", (CONST_STRPTR)body);
}

/* GetAttr on the window, not _screen(): see app_shell.c's
   amiga_screen_color_count for why. */
struct Screen *amiga_ui_screen(void)
{
    struct Screen *scr = NULL;
    if (g_win != NULL) GetAttr(MUIA_Window_Screen, g_win, (ULONG *)&scr);
    return scr;
}

void amiga_ui_quit(void)
{
    if (g_app != NULL) DoMethod(g_app, MUIM_Application_ReturnID, (LONG)MUIV_Application_ReturnID_Quit);
}

/* -- plat_dialog_choice (platform.h): one requester with a gadget per
   option ("Yes|No|Cancel"-style), MUI_Request (amiga_ui_request). Here,
   not in app_shell.c, because the ReAction build takes retroplat's
   (backends/reaction), which does the same with requester.class.
   MUI_Request is documented in doc/muimaster.doc; EasyRequest has the
   same shape and numbering. Which end answers what is verified on target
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
    /* MUI_Request (and EasyRequest) numbers its gadgets 1, 2, ... from the left and gives the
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
       Minimig. */
    for (i = 0, pos = 0; i < title_len && pos < sizeof(body) - 2; i++) {
        body[pos++] = (char)title_utf8[i];
    }
    body[pos] = '\0';

    result = amiga_ui_request(WP_APP_NAME, gadgets, body);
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

/* The application, its window and the loop, until the program ends. */
void amiga_ui_run(void)
{
    Object *menustrip;
    ULONG open;

    g_editor_class = MUI_CreateCustomClass(NULL, MUIC_Area, NULL,
                                            sizeof(struct wp_editor_data),
                                            (APTR)wp_editor_dispatch);
    if (g_editor_class == NULL) return;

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
        g_editor_class = NULL;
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

        amiga_core_opened();

        for (;;) {
            id = (LONG)DoMethod(g_app, MUIM_Application_NewInput, &sigs);
            /* ReturnID_Quit comes from this program's own key path once
               the writer has answered (quit_requested set), but also from
               outside it: ARexx QUIT on the RETROWP port and Commodities
               Exchange's Remove both send it, and used to end RetroWP
               without the unsaved-changes question. They ask now. */
            if (id == (LONG)MUIV_Application_ReturnID_Quit) {
                if (amiga_core_quit()) break;
                amiga_ui_redraw();
                continue;
            }
            if (id == WP_RETURNID_VBAR || id == WP_RETURNID_HBAR) {
                Object *bar = id == WP_RETURNID_VBAR ? g_vbar : g_hbar;
                LONG first = 0;
                get(bar, MUIA_Prop_First, &first);
                if (amiga_core_bar_moved((wp_bool)(id == WP_RETURNID_VBAR), first)) amiga_ui_redraw();
            }
            if (id >= WP_RETURNID_ACTION_BASE && id < WP_RETURNID_ACTION_BASE + WP_ACT_COUNT) {
                if (amiga_core_menu((wp_action_id)(id - WP_RETURNID_ACTION_BASE))) break;
            }
            amiga_core_idle();
            if (sigs) {
                sigs = Wait(sigs | SIGBREAKF_CTRL_C | amiga_core_alarm_signal());
                sigs &= ~amiga_core_alarm_signal();   /* ours, not MUI's */
                if (sigs & SIGBREAKF_CTRL_C) {
                    /* Ctrl-C or BREAK from the Shell: a way out like the
                       close gadget, so it asks too. */
                    sigs &= ~SIGBREAKF_CTRL_C;
                    if (amiga_core_quit()) break;
                    amiga_ui_redraw();
                }
            }
        }
        set(g_win, MUIA_Window_Open, FALSE);
    }

    MUI_DisposeObject(g_app);
    g_app = NULL;
    g_win = NULL;
    g_editor = NULL;
    g_vbar = g_hbar = NULL;
    MUI_DeleteCustomClass(g_editor_class);
    g_editor_class = NULL;
}
