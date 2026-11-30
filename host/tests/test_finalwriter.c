/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "msword.h"
#include "keymap.h"
#include "actions.h"
#include "selunit.h"
#include "layout.h"
#include "mem_host.h"

/* The Final Writer layout (wp_ml_layout_finalwriter) against the
   Release 4 manual: Appendix A's cursor keys, the Right-Amiga keys read
   from its menus, and the mouse units of 5-6. */

static void build_doc(wp_document *doc, const char *const *paras, u32 count)
{
    u32 sec_idx, para_idx, i;
    wp_section *sec;

    ASSERT_TRUE(wp_document_init(doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(doc, &sec_idx) == WP_OK);
    sec = wp_document_section_get(doc, sec_idx);
    for (i = 0; i < count; i++) {
        wp_paragraph *para;
        wp_span span;
        u16 run_idx;

        ASSERT_TRUE(wp_section_paragraph_add(sec, &para_idx) == WP_OK);
        para = wp_section_paragraph_get(sec, para_idx);
        if (paras[i][0] == '\0') continue;
        ASSERT_TRUE(wp_strpool_append(&doc->strings, (const u8 *)paras[i], (u32)strlen(paras[i]), &span) == WP_OK);
        ASSERT_TRUE(wp_paragraph_run_add(para, span, doc->default_cstyle, &run_idx) == WP_OK);
    }
}

static void para_text(wp_document *doc, u32 index, char *out)
{
    wp_section *sec = wp_document_section_get(doc, 0);
    wp_paragraph *para = wp_section_paragraph_get(sec, index);
    u16 i;
    u32 n = 0;

    for (i = 0; i < para->run_count; i++) {
        memcpy(out + n, wp_strpool_get(&doc->strings, para->runs[i].text), para->runs[i].text.length);
        n += para->runs[i].text.length;
    }
    out[n] = '\0';
}

static wp_key_event key_of(u16 special, u32 cp, u8 mods)
{
    wp_key_event k;

    k.special = special;
    k.codepoint = cp;
    k.mods = mods;
    k._pad = 0;
    return k;
}

static wp_pos pos_at(u32 para, u32 offset)
{
    wp_pos p;

    p.section = 0;
    p.paragraph = para;
    p.run = 0;
    p.offset = offset;
    return p;
}

#define CTRL  ((u8)WP_MOD_CTRL)
#define ALT   ((u8)WP_MOD_ALT)
#define SHIFT ((u8)WP_MOD_SHIFT)
#define CALT  ((u8)(WP_MOD_CTRL | WP_MOD_ALT))
#define CMD   ((u8)WP_MOD_CMD)

static void start(wp_document *doc, wp_undo_journal *journal, wp_msword_state *ms,
                  const char *const *paras, u32 count)
{
    build_doc(doc, paras, count);
    wp_undo_journal_init(journal);
    wp_msword_init_layout(ms, doc, journal, &wp_ml_layout_finalwriter);
}

static wp_msword_action_kind press(wp_msword_state *ms, u16 special, u32 cp, u8 mods)
{
    return wp_msword_feed_key(ms, key_of(special, cp, mods));
}

void test_finalwriter_menu_keys_follow_release_4(void)
{
    static const char *const text[] = { "Hello" };
    static const struct { char c; wp_msword_action_kind want; } keys[] = {
        { 'n', WP_MSACTION_NEW },          /* Project */
        { 'o', WP_MSACTION_OPEN },
        { 's', WP_MSACTION_SAVE },
        { 'w', WP_MSACTION_SAVE_AS },
        { 'p', WP_MSACTION_PRINT },
        { 'q', WP_MSACTION_QUIT },
        { 'z', WP_MSACTION_UNDO },         /* Edit */
        { 'x', WP_MSACTION_CUT },
        { 'c', WP_MSACTION_COPY },
        { 'v', WP_MSACTION_PASTE },
        { 't', WP_MSACTION_FONT },         /* Layout: Type */
        { '.', WP_MSACTION_PARAGRAPH },
        { 'l', WP_MSACTION_PAGE_BREAK },
        { '2', WP_MSACTION_INSERT_IMAGE }, /* Graphics: Import */
        { '[', WP_MSACTION_SPELL },        /* Tools */
        { ']', WP_MSACTION_THESAURUS },
        { 'b', WP_MSACTION_FORMAT_BOLD },  /* convention, labelled so */
        { 'i', WP_MSACTION_FORMAT_ITALIC },
        { 'u', WP_MSACTION_FORMAT_UNDERLINE },
        { 'g', WP_MSACTION_BEEP },         /* Go To Page: no such thing here */
        { 'j', WP_MSACTION_BEEP }          /* Bring to Front: likewise */
    };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    char status[24];
    u32 i;

    start(&doc, &journal, &ms, text, 1);
    wp_msword_get_status_text(&ms, status, sizeof(status));
    ASSERT_TRUE(strcmp(status, "FINAL WRITER") == 0);
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (press(&ms, (u16)WP_KEY_NONE, (u32)keys[i].c, CMD) != keys[i].want) {
            printf("  Right-Amiga+%c\n", keys[i].c);
            ASSERT_TRUE(0);
        }
    }
    /* Final Writer has no Control letters: they beep, and nothing types. */
    ASSERT_TRUE(press(&ms, (u16)WP_KEY_NONE, 's', CTRL) == WP_MSACTION_BEEP);
    para_text(&doc, 0, status);
    ASSERT_TRUE(strcmp(status, "Hello") == 0);

    /* Right-Amiga+A selects everything; +D clears it, not to the clipboard. */
    ASSERT_TRUE(press(&ms, (u16)WP_KEY_NONE, 'a', CMD) == WP_MSACTION_NONE);
    ASSERT_TRUE(ms.selecting);
    ASSERT_TRUE(press(&ms, (u16)WP_KEY_NONE, 'd', CMD) == WP_MSACTION_NONE);
    para_text(&doc, 0, status);
    ASSERT_TRUE(strcmp(status, "") == 0);
    ASSERT_TRUE(press(&ms, (u16)WP_KEY_NONE, 'd', CMD) == WP_MSACTION_BEEP);   /* nothing to clear */
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_finalwriter_menu_letters(void)
{
    u8 letter = 0xFF;

    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_FILE_SAVE_AS, &letter));
    ASSERT_EQ_U32(letter, 'W');
    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_FILE_QUIT, &letter));
    ASSERT_EQ_U32(letter, 'Q');
    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_EDIT_UNDO, &letter));
    ASSERT_EQ_U32(letter, 'Z');
    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_TOOLS_INSERTIMAGE, &letter));
    ASSERT_EQ_U32(letter, '2');
    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_TOOLS_THESAURUS, &letter));
    ASSERT_EQ_U32(letter, ']');
    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_FORMAT_ALIGN, &letter));
    ASSERT_EQ_U32(letter, '.');
    /* Dictate is RetroWP's own and Final Writer's D is Clear: no letter,
       rather than the registry's Ctrl+D turning into a second D. */
    ASSERT_TRUE(wp_keymap_menu_letter(WP_KEYMAP_FINALWRITER, (u8)WP_ACT_TOOLS_DICTATE, &letter));
    ASSERT_EQ_U32(letter, 0);
    /* The other layouts have no menu keys of their own. */
    ASSERT_TRUE(!wp_keymap_menu_letter(WP_KEYMAP_MSWORD, (u8)WP_ACT_FILE_SAVE, &letter));
    ASSERT_TRUE(!wp_keymap_menu_letter(WP_KEYMAP_ATARIWORKS, (u8)WP_ACT_FILE_SAVE, &letter));
    ASSERT_TRUE(!wp_keymap_menu_letter(WP_KEYMAP_VI, (u8)WP_ACT_FILE_SAVE, &letter));
    ASSERT_TRUE(wp_keymap_shift_arrows_select(WP_KEYMAP_FINALWRITER));
    ASSERT_TRUE(!wp_keymap_shift_arrows_select(WP_KEYMAP_VI));
}

void test_finalwriter_cursor_keys(void)
{
    static const char *const text[] = {
        "One two. Three \"four.\"  Five six?",
        "Next para.",
        "Last."
    };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;

    start(&doc, &journal, &ms, text, 3);
    ms.cursor = pos_at(0, 5);                                   /* in "two" */
    press(&ms, (u16)WP_KEY_RIGHT, 0, ALT);                      /* next sentence */
    ASSERT_EQ_U32(ms.cursor.offset, 9);                         /* "Three" */
    press(&ms, (u16)WP_KEY_RIGHT, 0, ALT);                      /* past a closing quote and two spaces */
    ASSERT_EQ_U32(ms.cursor.offset, 24);                        /* "Five" */
    press(&ms, (u16)WP_KEY_RIGHT, 0, ALT);                      /* the last: the next paragraph */
    ASSERT_EQ_U32(ms.cursor.paragraph, 1);
    ASSERT_EQ_U32(ms.cursor.offset, 0);
    press(&ms, (u16)WP_KEY_LEFT, 0, ALT);                       /* back: the last sentence above */
    ASSERT_EQ_U32(ms.cursor.paragraph, 0);
    ASSERT_EQ_U32(ms.cursor.offset, 24);
    ms.cursor = pos_at(0, 27);                                  /* inside "Five" */
    press(&ms, (u16)WP_KEY_LEFT, 0, ALT);                       /* the current sentence's start */
    ASSERT_EQ_U32(ms.cursor.offset, 24);

    press(&ms, (u16)WP_KEY_LEFT, 0, CTRL);                      /* the word before */
    ASSERT_TRUE(ms.cursor.offset < 24);

    ms.cursor = pos_at(1, 4);
    press(&ms, (u16)WP_KEY_UP, 0, ALT);                         /* the current paragraph's start */
    ASSERT_EQ_U32(ms.cursor.paragraph, 1);
    ASSERT_EQ_U32(ms.cursor.offset, 0);
    press(&ms, (u16)WP_KEY_UP, 0, ALT);                         /* then the one before */
    ASSERT_EQ_U32(ms.cursor.paragraph, 0);
    press(&ms, (u16)WP_KEY_DOWN, 0, ALT);
    ASSERT_EQ_U32(ms.cursor.paragraph, 1);

    press(&ms, (u16)WP_KEY_DOWN, 0, CALT);                      /* the document's end */
    ASSERT_EQ_U32(ms.cursor.paragraph, 2);
    ASSERT_EQ_U32(ms.cursor.offset, 5);
    press(&ms, (u16)WP_KEY_UP, 0, (u8)(CALT | SHIFT));          /* Shift selects */
    ASSERT_TRUE(ms.selecting);
    ASSERT_EQ_U32(ms.cursor.paragraph, 0);
    ASSERT_EQ_U32(ms.anchor.paragraph, 2);

    /* With no layout a paragraph is one line: Ctrl+Alt+Left and Right go
       to its ends, Up and Down to the paragraph above and below. */
    ms.selecting = WP_FALSE;
    ms.cursor = pos_at(1, 4);
    press(&ms, (u16)WP_KEY_RIGHT, 0, CALT);
    ASSERT_EQ_U32(ms.cursor.offset, 10);
    press(&ms, (u16)WP_KEY_LEFT, 0, CALT);
    ASSERT_EQ_U32(ms.cursor.offset, 0);
    press(&ms, (u16)WP_KEY_DOWN, 0, 0);
    ASSERT_EQ_U32(ms.cursor.paragraph, 2);
    press(&ms, (u16)WP_KEY_UP, 0, CTRL);                        /* at a start: the line before */
    ASSERT_EQ_U32(ms.cursor.paragraph, 1);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_finalwriter_lines_as_laid_out(void)
{
    static const char *const text[] = { "Hello, big world", "next" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    wp_paragraph_layout lay;
    wp_line lines[2];

    start(&doc, &journal, &ms, text, 2);
    /* Two lines, "Hello, big " and "world". */
    memset(&lay, 0, sizeof(lay));
    memset(lines, 0, sizeof(lines));
    lines[0].end_offset = 11;
    lines[1].start_offset = 11;
    lines[1].end_offset = 16;
    lay.lines = lines;
    lay.line_count = 2;
    doc.sections[0].paras[0].layout = &lay;
    doc.sections[0].paras[0].layout_dirty = WP_FALSE;

    ms.cursor = pos_at(0, 3);
    press(&ms, (u16)WP_KEY_RIGHT, 0, CALT);                     /* the line's end: before its space */
    ASSERT_EQ_U32(ms.cursor.offset, 10);
    press(&ms, (u16)WP_KEY_DOWN, 0, CTRL);                      /* the next line's start */
    ASSERT_EQ_U32(ms.cursor.offset, 11);
    press(&ms, (u16)WP_KEY_RIGHT, 0, CALT);                     /* the last line: the paragraph's end */
    ASSERT_EQ_U32(ms.cursor.offset, 16);
    press(&ms, (u16)WP_KEY_LEFT, 0, CALT);
    ASSERT_EQ_U32(ms.cursor.offset, 11);
    press(&ms, (u16)WP_KEY_UP, 0, CTRL);                        /* at a start: the line before's */
    ASSERT_EQ_U32(ms.cursor.offset, 0);
    ms.cursor = pos_at(0, 13);
    press(&ms, (u16)WP_KEY_UP, 0, CTRL);                        /* mid-line: this line's start */
    ASSERT_EQ_U32(ms.cursor.offset, 11);
    press(&ms, (u16)WP_KEY_DOWN, 0, CTRL);                      /* the last line: the next paragraph */
    ASSERT_EQ_U32(ms.cursor.paragraph, 1);
    ASSERT_EQ_U32(ms.cursor.offset, 0);
    press(&ms, (u16)WP_KEY_UP, 0, CTRL);                        /* back: the paragraph above's last line */
    ASSERT_EQ_U32(ms.cursor.paragraph, 0);
    ASSERT_EQ_U32(ms.cursor.offset, 11);

    doc.sections[0].paras[0].layout = NULL;
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_finalwriter_alt_types_accents(void)
{
    static const char *const text[] = { "" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    char out[16];

    start(&doc, &journal, &ms, text, 1);
    ASSERT_TRUE(wp_msword_will_insert(&ms, key_of((u16)WP_KEY_NONE, 0xE9, ALT)));
    press(&ms, (u16)WP_KEY_NONE, 0xE9, ALT);                    /* an accent Alt made: e acute */
    ASSERT_TRUE(!wp_msword_will_insert(&ms, key_of((u16)WP_KEY_NONE, 'e', ALT)));
    press(&ms, (u16)WP_KEY_NONE, 'e', ALT);                     /* a plain letter with Alt: not typing */
    ASSERT_TRUE(!wp_msword_will_insert(&ms, key_of((u16)WP_KEY_NONE, 's', CMD)));
    press(&ms, (u16)WP_KEY_NONE, 'k', CMD);                     /* a menu key with no item */
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "\xC3\xA9") == 0);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

static void one_para(wp_document *doc, const char *text)
{
    const char *const paras[1] = { text };
    build_doc(doc, paras, 1);
}

void test_finalwriter_mouse_units(void)
{
    wp_document doc;
    wp_selection s, first;

    one_para(&doc, "One two. Three four.  Five");
    s = wp_selunit_at(&doc, pos_at(0, 5), WP_SELUNIT_WORD_SPACE);   /* "two" with nothing after: '.' */
    ASSERT_EQ_U32(s.anchor.offset, 4);
    ASSERT_EQ_U32(s.caret.offset, 7);
    s = wp_selunit_at(&doc, pos_at(0, 10), WP_SELUNIT_WORD_SPACE);  /* "Three " */
    ASSERT_EQ_U32(s.anchor.offset, 9);
    ASSERT_EQ_U32(s.caret.offset, 15);
    s = wp_selunit_at(&doc, pos_at(0, 12), WP_SELUNIT_SENTENCE);    /* "Three four.  " */
    ASSERT_EQ_U32(s.anchor.offset, 9);
    ASSERT_EQ_U32(s.caret.offset, 22);
    s = wp_selunit_at(&doc, pos_at(0, 9), WP_SELUNIT_SENTENCE);     /* on its first letter */
    ASSERT_EQ_U32(s.anchor.offset, 9);
    s = wp_selunit_at(&doc, pos_at(0, 24), WP_SELUNIT_SENTENCE);    /* the last, to the end */
    ASSERT_EQ_U32(s.anchor.offset, 22);
    ASSERT_EQ_U32(s.caret.offset, 26);
    s = wp_selunit_at(&doc, pos_at(0, 26), WP_SELUNIT_SENTENCE);    /* at the very end */
    ASSERT_EQ_U32(s.anchor.offset, 22);
    /* A drag after a triple-click grows by sentences. */
    first = wp_selunit_at(&doc, pos_at(0, 12), WP_SELUNIT_SENTENCE);
    s = wp_selunit_extend(first, wp_selunit_at(&doc, pos_at(0, 2), WP_SELUNIT_SENTENCE));
    ASSERT_EQ_U32(s.anchor.offset, 22);
    ASSERT_EQ_U32(s.caret.offset, 0);
    wp_document_free(&doc);
}
