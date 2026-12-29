/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "msword.h"
#include "mem_host.h"

/* The Atari Works layout (wp_ml_layout_atariworks) against the
   AtariWorks User's Manual's own keys -- page numbers are its own --
   and the ST conventions docs/keymaps-native.md labels as such. */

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

#define CTRL  ((u8)WP_MOD_CTRL)
#define SCTRL ((u8)(WP_MOD_CTRL | WP_MOD_SHIFT))

static wp_msword_action_kind ctl(wp_msword_state *ms, char c, u8 mods)
{
    return wp_msword_feed_key(ms, key_of((u16)WP_KEY_NONE, (u32)c, mods));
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

static void start(wp_document *doc, wp_undo_journal *journal, wp_msword_state *ms,
                  const char *const *paras, u32 count)
{
    build_doc(doc, paras, count);
    wp_undo_journal_init(journal);
    wp_msword_init_layout(ms, doc, journal, &wp_ml_layout_atariworks);
}

void test_atariworks_command_keys_follow_the_manual(void)
{
    static const char *const text[] = { "Hello" };
    static const struct { char c; u8 mods; wp_msword_action_kind want; } keys[] = {
        { 'n', CTRL, WP_MSACTION_NEW },           /* File, 2-1 to 2-8 */
        { 'o', CTRL, WP_MSACTION_OPEN },
        { 'O', SCTRL, WP_MSACTION_OPEN },         /* Import */
        { 's', CTRL, WP_MSACTION_SAVE },
        { 'S', SCTRL, WP_MSACTION_SAVE_AS },
        { 'w', CTRL, WP_MSACTION_CLOSE },         /* the document, not the program */
        { 'P', SCTRL, WP_MSACTION_PAGE_SETUP },
        { 'p', CTRL, WP_MSACTION_PRINT },
        { 'x', CTRL, WP_MSACTION_CUT },           /* Edit, 3-4 to 3-8 */
        { 'c', CTRL, WP_MSACTION_COPY },
        { 'v', CTRL, WP_MSACTION_PASTE },
        { 'j', CTRL, WP_MSACTION_SPELL },         /* 3-9 to 3-28 */
        { 'J', SCTRL, WP_MSACTION_THESAURUS },
        { 'h', CTRL, WP_MSACTION_FONT },          /* Style, 3-12, 3-13 */
        { 'l', CTRL, WP_MSACTION_PLAIN },
        { 'b', CTRL, WP_MSACTION_FORMAT_BOLD },
        { 'i', CTRL, WP_MSACTION_FORMAT_ITALIC },
        { 'u', CTRL, WP_MSACTION_FORMAT_UNDERLINE },
        { 'q', CTRL, WP_MSACTION_QUIT },          /* GEM convention */
        { 'g', CTRL, WP_MSACTION_GOTO_PAGE },     /* Search > Go to page, 3-9 */
        { 'd', CTRL, WP_MSACTION_DRAW_PATTERN },  /* Edit, 3-7 */
        { 'G', SCTRL, WP_MSACTION_INSERT_IMAGE }, /* RetroWP's own, on free keys */
        { 'V', SCTRL, WP_MSACTION_DICTATE },
        { 'e', CTRL, WP_MSACTION_FORMAT_OUTLINE }, /* M30 T30.3 */
        { 'k', CTRL, WP_MSACTION_COPY_FORMAT },   /* Format, 3-24 */
        { 'y', CTRL, WP_MSACTION_PASTE_FORMAT },
        { 'D', SCTRL, WP_MSACTION_INSERT_DATE },  /* keyboard only, 3-27 */
        { 'T', SCTRL, WP_MSACTION_INSERT_TIME },
        { 'H', SCTRL, WP_MSACTION_HEADER_FOOTER }, /* File */
        { 'z', CTRL, WP_MSACTION_SELECT_PICTURE },
        { 'B', SCTRL, WP_MSACTION_BEEP }          /* Shift is matched exactly */
    };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    char status[24];
    u32 i;

    start(&doc, &journal, &ms, text, 1);
    wp_msword_get_status_text(&ms, status, sizeof(status));
    ASSERT_TRUE(strcmp(status, "ATARI WORKS") == 0);
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (ctl(&ms, keys[i].c, keys[i].mods) != keys[i].want) {
            printf("  key %c mods %u\n", keys[i].c, (unsigned)keys[i].mods);
            ASSERT_TRUE(0);
        }
    }
    para_text(&doc, 0, status);
    ASSERT_TRUE(strcmp(status, "Hello") == 0);   /* none of them typed */
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_atariworks_cursor_keys(void)
{
    static const char *const text[] = { "one two", "three" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;

    start(&doc, &journal, &ms, text, 2);
    ms.cursor = pos_at(0, 3);
    /* Clr Home: the document's start; Control+Clr Home: its end. */
    wp_msword_feed_key(&ms, key_of((u16)WP_KEY_HOME, 0, CTRL));
    ASSERT_TRUE(wp_pos_compare(ms.cursor, wp_pos_doc_end(&doc)) == 0);
    wp_msword_feed_key(&ms, key_of((u16)WP_KEY_HOME, 0, 0));
    ASSERT_TRUE(wp_pos_compare(ms.cursor, wp_pos_doc_start(&doc)) == 0);
    /* Shift+Control+Right selects a word. */
    wp_msword_feed_key(&ms, key_of((u16)WP_KEY_RIGHT, 0, SCTRL));
    ASSERT_TRUE(ms.selecting);
    ASSERT_EQ_U32(ms.cursor.offset, 4);
    /* Control+Down: the next paragraph. */
    wp_msword_feed_key(&ms, key_of((u16)WP_KEY_DOWN, 0, CTRL));
    ASSERT_EQ_U32(ms.cursor.paragraph, 1);
    ASSERT_TRUE(!ms.selecting);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* ^T, 3-4: "Instead of form ... you may have typed from. Place your
   insertion point after the transposed characters (after ro) ... Press
   Control-T." */
void test_atariworks_control_t_transposes(void)
{
    static const char *const text[] = { "from" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    char out[16];

    start(&doc, &journal, &ms, text, 1);
    ms.cursor = pos_at(0, 3);
    ASSERT_TRUE(ctl(&ms, 't', CTRL) == WP_MSACTION_NONE);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "form") == 0);
    /* One undo puts it back. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "from") == 0);
    /* At the paragraph's start there is nothing to swap. */
    ms.cursor = pos_at(0, 1);
    ASSERT_TRUE(ctl(&ms, 't', CTRL) == WP_MSACTION_BEEP);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* Shift+Control+U, L and C over a selection, 3-26. */
void test_atariworks_case_keys(void)
{
    static const char *const text[] = { "hELLO wORLD, don't 4th", "\xCE\xB1\xCE\xB2\xCF\x82 x",
                                        "\xD0\xBC\xD0\xB8\xD1\x80 \xD1\x91\xD0\xB6 \xD2\x91" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    char out[64];

    start(&doc, &journal, &ms, text, 3);
    ms.anchor = pos_at(0, 0);
    ms.cursor = pos_at(0, 22);
    ms.selecting = WP_TRUE;
    ASSERT_TRUE(ctl(&ms, 'C', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "Hello World, Don't 4th") == 0);
    ASSERT_TRUE(ms.selecting);   /* still selected, for the next change */
    ASSERT_TRUE(ctl(&ms, 'U', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "HELLO WORLD, DON'T 4TH") == 0);
    ASSERT_TRUE(ctl(&ms, 'L', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "hello world, don't 4th") == 0);
    /* Each change is one undo. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "HELLO WORLD, DON'T 4TH") == 0);

    /* Greek: final sigma goes to capital sigma. */
    ms.anchor = pos_at(1, 0);
    ms.cursor = pos_at(1, 6);
    ASSERT_TRUE(ctl(&ms, 'U', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 1, out);
    ASSERT_TRUE(strcmp(out, "\xCE\x91\xCE\x92\xCE\xA3 x") == 0);

    /* Cyrillic: "мир ёж ґ" capitalised, then upper case. */
    ms.anchor = pos_at(2, 0);
    ms.cursor = pos_at(2, 14);
    ASSERT_TRUE(ctl(&ms, 'C', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 2, out);
    ASSERT_TRUE(strcmp(out, "\xD0\x9C\xD0\xB8\xD1\x80 \xD0\x81\xD0\xB6 \xD2\x90") == 0);
    ASSERT_TRUE(ctl(&ms, 'U', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 2, out);
    ASSERT_TRUE(strcmp(out, "\xD0\x9C\xD0\x98\xD0\xA0 \xD0\x81\xD0\x96 \xD2\x90") == 0);

    /* Nothing selected: nothing to change. */
    ms.selecting = WP_FALSE;
    ASSERT_TRUE(ctl(&ms, 'U', SCTRL) == WP_MSACTION_BEEP);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* A case change keeps the runs' styles, and a word half bold is one word. */
void test_atariworks_case_keeps_styles(void)
{
    static const char *const text[] = { "hello world" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    wp_style_delta bold;
    char out[32];

    start(&doc, &journal, &ms, text, 1);
    memset(&bold, 0, sizeof(bold));
    bold.flags_set = (u16)WP_STYLE_BOLD;
    ASSERT_TRUE(wp_edit_style_range(&doc, &journal, pos_at(0, 0), pos_at(0, 3), &bold) == WP_OK);
    ms.anchor = wp_pos_doc_start(&doc);
    ms.cursor = wp_pos_doc_end(&doc);
    ms.selecting = WP_TRUE;
    ASSERT_TRUE(ctl(&ms, 'C', SCTRL) == WP_MSACTION_NONE);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "Hello World") == 0);   /* "lo" is not a new word */
    ASSERT_TRUE(wp_document_range_has_flags(&doc, wp_pos_doc_start(&doc), wp_pos_next(&doc, wp_pos_next(&doc, wp_pos_next(&doc, wp_pos_doc_start(&doc)))),
                                            (u16)WP_STYLE_BOLD));
    ASSERT_TRUE(!wp_document_range_has_flags(&doc, wp_pos_prev(&doc, wp_pos_doc_end(&doc)), wp_pos_doc_end(&doc),
                                             (u16)WP_STYLE_BOLD));
    /* The selection still spans the whole text. */
    ASSERT_TRUE(wp_pos_compare(ms.anchor, wp_pos_doc_start(&doc)) == 0);
    ASSERT_TRUE(wp_pos_compare(ms.cursor, wp_pos_doc_end(&doc)) == 0);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* ^M, 3-26: "AtariWorks will remove all carriage returns from the
   selection. If it finds two consecutive carriage returns, it will start
   a new paragraph at that point." */
void test_atariworks_control_m_merges_paragraphs(void)
{
    static const char *const text[] = { "one", "two ", "three", "", "four", "five" };
    wp_document doc;
    wp_undo_journal journal;
    wp_msword_state ms;
    wp_section *sec;
    char out[32];

    start(&doc, &journal, &ms, text, 6);
    /* Nothing selected: Control-M has nothing to do. */
    ASSERT_TRUE(ctl(&ms, 'm', CTRL) == WP_MSACTION_BEEP);

    ms.anchor = pos_at(0, 1);
    ms.cursor = pos_at(4, 2);
    ms.selecting = WP_TRUE;
    ASSERT_TRUE(ctl(&ms, 'm', CTRL) == WP_MSACTION_NONE);
    sec = wp_document_section_get(&doc, 0);
    ASSERT_EQ_U32(sec->para_count, 4);
    para_text(&doc, 0, out);
    ASSERT_TRUE(strcmp(out, "one two three") == 0);   /* a space only where none was */
    para_text(&doc, 1, out);
    ASSERT_TRUE(strcmp(out, "") == 0);
    para_text(&doc, 2, out);
    ASSERT_TRUE(strcmp(out, "four") == 0);
    para_text(&doc, 3, out);
    ASSERT_TRUE(strcmp(out, "five") == 0);             /* outside the selection */
    /* One undo. */
    ASSERT_TRUE(wp_edit_undo(&doc, &journal) == WP_OK);
    ASSERT_EQ_U32(wp_document_section_get(&doc, 0)->para_count, 6);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
