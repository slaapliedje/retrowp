/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Typing Greek (M24 T24.5): the layout (greekkbd.c) and where keymap.c
   lets it type. */
#include <string.h>
#include "test.h"
#include "greekkbd.h"
#include "app_ctx.h"
#include "actions.h"

static wp_key_event ch(u32 cp)
{
    wp_key_event k;
    k.codepoint = cp;
    k.special = (u16)WP_KEY_NONE;
    k.mods = 0;
    k._pad = 0;
    return k;
}

static wp_key_event special(u16 s)
{
    wp_key_event k = ch(0);
    k.special = s;
    return k;
}

/* Feeds a Latin string through the layout and answers the code points
   it typed, in order. */
static u32 type_through(wp_greekkbd *kb, const char *latin, u32 *got, u32 cap)
{
    u32 n = 0;

    while (*latin != '\0') {
        wp_key_event out[2];
        u32 k, i;

        k = wp_greekkbd_feed(kb, ch((u8)*latin++), out);
        for (i = 0; i < k && n < cap; i++) got[n++] = out[i].codepoint;
    }
    return n;
}

void test_greekkbd_letters_follow_the_greek_layout(void)
{
    static const u32 want[] = {
        0x03B1, 0x03B2, 0x03C8, 0x03B4, 0x03B5, 0x03C6, 0x03B3, 0x03B7,
        0x03B9, 0x03BE, 0x03BA, 0x03BB, 0x03BC, 0x03BD, 0x03BF, 0x03C0,
        ';',    0x03C1, 0x03C3, 0x03C4, 0x03B8, 0x03C9, 0x03C2, 0x03C7,
        0x03C5, 0x03B6
    };
    wp_greekkbd kb;
    u32 got[32], n, i;

    wp_greekkbd_init(&kb);
    wp_greekkbd_set(&kb, WP_TRUE);
    n = type_through(&kb, "abcdefghijklmnopqrstuvwxyz", got, 32);
    ASSERT_EQ_U32(n, 26);
    for (i = 0; i < 26; i++) ASSERT_EQ_U32(got[i], want[i]);

    /* Capitals: Q is ':' and W, final sigma's key, is Sigma. */
    ASSERT_EQ_U32(wp_greekkbd_letter('A'), 0x0391);
    ASSERT_EQ_U32(wp_greekkbd_letter('U'), 0x0398);
    ASSERT_EQ_U32(wp_greekkbd_letter('C'), 0x03A8);
    ASSERT_EQ_U32(wp_greekkbd_letter('W'), 0x03A3);
    ASSERT_EQ_U32(wp_greekkbd_letter('Q'), ':');
    ASSERT_EQ_U32(wp_greekkbd_letter('7'), '7');
}

void test_greekkbd_accent_keys_accent_the_next_vowel(void)
{
    wp_greekkbd kb;
    u32 got[16], n;

    wp_greekkbd_init(&kb);
    wp_greekkbd_set(&kb, WP_TRUE);

    /* "Καλημέρα": the tonos key, then the vowel. */
    n = type_through(&kb, "Kalhm;era", got, 16);
    ASSERT_EQ_U32(n, 8);
    ASSERT_EQ_U32(got[0], 0x039A);
    ASSERT_EQ_U32(got[5], 0x03AD);
    ASSERT_EQ_U32(got[7], 0x03B1);

    /* Capital with tonos, dialytika, and the two together. */
    n = type_through(&kb, ";A:i:;y;:i", got, 16);
    ASSERT_EQ_U32(n, 4);
    ASSERT_EQ_U32(got[0], 0x0386);
    ASSERT_EQ_U32(got[1], 0x03CA);
    ASSERT_EQ_U32(got[2], 0x03B0);
    ASSERT_EQ_U32(got[3], 0x0390);
}

void test_greekkbd_an_accent_with_no_vowel_types_on_its_own(void)
{
    wp_greekkbd kb;
    wp_key_event out[2];
    u32 got[16], n;

    wp_greekkbd_init(&kb);
    wp_greekkbd_set(&kb, WP_TRUE);

    n = type_through(&kb, "; ;;;k", got, 16);
    ASSERT_EQ_U32(n, 4);
    ASSERT_EQ_U32(got[0], 0x0384);   /* then space: the tonos itself */
    ASSERT_EQ_U32(got[1], 0x0384);   /* twice: once */
    ASSERT_EQ_U32(got[2], 0x0384);   /* on a consonant: accent, letter */
    ASSERT_EQ_U32(got[3], 0x03BA);

    /* A key that is not typing drops the accent and passes. */
    ASSERT_EQ_U32(wp_greekkbd_feed(&kb, ch(';'), out), 0);
    ASSERT_EQ_U32(wp_greekkbd_feed(&kb, special((u16)WP_KEY_LEFT), out), 1);
    ASSERT_EQ_U32(out[0].special, (u32)WP_KEY_LEFT);
    ASSERT_EQ_U32(kb.dead, 0);
    {
        wp_key_event ctrl_s = ch('s');
        ctrl_s.mods = (u8)WP_MOD_CTRL;
        ASSERT_EQ_U32(wp_greekkbd_feed(&kb, ctrl_s, out), 1);
        ASSERT_EQ_U32(out[0].codepoint, 's');
        ASSERT_EQ_U32(out[0].mods, (u32)WP_MOD_CTRL);
    }

    /* Switched off, everything passes. */
    wp_greekkbd_set(&kb, WP_FALSE);
    n = type_through(&kb, "a;e", got, 16);
    ASSERT_EQ_U32(n, 3);
    ASSERT_EQ_U32(got[0], 'a');
    ASSERT_EQ_U32(got[1], ';');
}

/* --- keymap.c: where Greek types --------------------------------- */

static void one_empty_paragraph(wp_document *doc)
{
    u32 s, p;

    ASSERT_TRUE(wp_document_init(doc) == WP_OK);
    ASSERT_TRUE(wp_document_section_add(doc, &s) == WP_OK);
    ASSERT_TRUE(wp_section_paragraph_add(wp_document_section_get(doc, s), &p) == WP_OK);
}

static void first_para_text(wp_document *doc, char *out, u32 cap)
{
    wp_paragraph *para = &doc->sections[0].paras[0];
    u32 pos = 0;
    u16 i;

    for (i = 0; i < para->run_count; i++) {
        const u8 *b = wp_strpool_get(&doc->strings, para->runs[i].text);
        u32 len = para->runs[i].text.length;
        if (pos + len >= cap) len = cap - 1 - pos;
        memcpy(out + pos, b, len);
        pos += len;
    }
    out[pos] = '\0';
}

static void feed(wp_app_ctx *ctx, const char *keys)
{
    while (*keys != '\0') (void)wp_keymap_feed_key(ctx, ch((u8)*keys++), 0);
}

void test_greekkbd_types_greek_in_vi_insert_mode_only(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_GREEK].handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.greek.on);

    /* 'i' in Normal mode is still the command: Insert, then Greek. */
    feed(&ctx, "ia;yi");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xCE\xB1\xCF\x8D\xCE\xB9");   /* αύι */

    /* Escape: Normal again, where h and x move and delete rather than type eta and chi. */
    (void)wp_keymap_feed_key(&ctx, special((u16)WP_KEY_ESCAPE), 0);
    feed(&ctx, "hx");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xCE\xB1\xCF\x8D");

    /* Switched off: Latin again. */
    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_GREEK].handler(&ctx) == WP_OK);
    feed(&ctx, "ab");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xCE\xB1\xCF\x8D" "b");

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_greekkbd_types_greek_in_a_modeless_scheme_and_marks_the_status(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_vi_status_view view;
    char text[64], status[96];

    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_MSWORD, &doc, &journal);

    wp_keymap_get_status_view(&ctx, status, sizeof(status), &view);
    ASSERT_TRUE(strstr(status, "\xCE\x95\xCE\x9B") == NULL);

    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_GREEK].handler(&ctx) == WP_OK);
    feed(&ctx, "Ellhnik;a");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC");

    wp_keymap_get_status_view(&ctx, status, sizeof(status), &view);
    ASSERT_TRUE(view.mode_label_len >= 5);
    ASSERT_MEM_EQ(view.mode_label_utf8 + view.mode_label_len - 5, " \xCE\x95\xCE\x9B", 5);

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}
