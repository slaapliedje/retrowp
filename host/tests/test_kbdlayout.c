/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Typing another script (M24 T24.5 Greek, M26 T26.3 Cyrillic): the
   layouts (kbdlayout.c) and where keymap.c lets them type. */
#include <string.h>
#include "test.h"
#include "kbdlayout.h"
#include "utf8.h"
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
static u32 type_through(wp_kbdlayout *kb, const char *latin, u32 *got, u32 cap)
{
    u32 n = 0;

    while (*latin != '\0') {
        wp_key_event out[WP_KBD_OUT];
        u32 k, i;

        k = wp_kbdlayout_feed(kb, ch((u8)*latin++), out);
        for (i = 0; i < k && n < cap; i++) got[n++] = out[i].codepoint;
    }
    return n;
}

void test_kbdlayout_letters_follow_the_greek_layout(void)
{
    static const u32 want[] = {
        0x03B1, 0x03B2, 0x03C8, 0x03B4, 0x03B5, 0x03C6, 0x03B3, 0x03B7,
        0x03B9, 0x03BE, 0x03BA, 0x03BB, 0x03BC, 0x03BD, 0x03BF, 0x03C0,
        ';',    0x03C1, 0x03C3, 0x03C4, 0x03B8, 0x03C9, 0x03C2, 0x03C7,
        0x03C5, 0x03B6
    };
    wp_kbdlayout kb;
    u32 got[32], n, i;

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_set(&kb, WP_TRUE);
    n = type_through(&kb, "abcdefghijklmnopqrstuvwxyz", got, 32);
    ASSERT_EQ_U32(n, 26);
    for (i = 0; i < 26; i++) ASSERT_EQ_U32(got[i], want[i]);

    /* Capitals: Q is ':' and W, final sigma's key, is Sigma. */
    ASSERT_EQ_U32(wp_kbdlayout_letter(WP_KBD_GREEK, 'A'), 0x0391);
    ASSERT_EQ_U32(wp_kbdlayout_letter(WP_KBD_GREEK, 'U'), 0x0398);
    ASSERT_EQ_U32(wp_kbdlayout_letter(WP_KBD_GREEK, 'C'), 0x03A8);
    ASSERT_EQ_U32(wp_kbdlayout_letter(WP_KBD_GREEK, 'W'), 0x03A3);
    ASSERT_EQ_U32(wp_kbdlayout_letter(WP_KBD_GREEK, 'Q'), ':');
    ASSERT_EQ_U32(wp_kbdlayout_letter(WP_KBD_GREEK, '7'), '7');
}

void test_kbdlayout_accent_keys_accent_the_next_vowel(void)
{
    wp_kbdlayout kb;
    u32 got[16], n;

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_set(&kb, WP_TRUE);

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

void test_kbdlayout_an_accent_with_no_vowel_types_on_its_own(void)
{
    wp_kbdlayout kb;
    wp_key_event out[WP_KBD_OUT];
    u32 got[16], n;

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_set(&kb, WP_TRUE);

    n = type_through(&kb, "; ;;;k", got, 16);
    ASSERT_EQ_U32(n, 4);
    ASSERT_EQ_U32(got[0], 0x0384);   /* then space: the tonos itself */
    ASSERT_EQ_U32(got[1], 0x0384);   /* twice: once */
    ASSERT_EQ_U32(got[2], 0x0384);   /* on a consonant: accent, letter */
    ASSERT_EQ_U32(got[3], 0x03BA);

    /* A key that is not typing drops the accent and passes. */
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ch(';'), out), 0);
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, special((u16)WP_KEY_LEFT), out), 1);
    ASSERT_EQ_U32(out[0].special, (u32)WP_KEY_LEFT);
    ASSERT_EQ_U32(kb.dead, 0);
    {
        wp_key_event ctrl_s = ch('s');
        ctrl_s.mods = (u8)WP_MOD_CTRL;
        ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ctrl_s, out), 1);
        ASSERT_EQ_U32(out[0].codepoint, 's');
        ASSERT_EQ_U32(out[0].mods, (u32)WP_MOD_CTRL);
    }

    /* Switched off, everything passes. */
    wp_kbdlayout_set(&kb, WP_FALSE);
    n = type_through(&kb, "a;e", got, 16);
    ASSERT_EQ_U32(n, 3);
    ASSERT_EQ_U32(got[0], 'a');
    ASSERT_EQ_U32(got[1], ';');
}

/* ЙЦУКЕН: "ghbdtn" is привет, as on a Russian keyboard. */
void test_kbdlayout_russian_is_jcuken(void)
{
    static const u32 privet[] = { 0x041F, 0x0440, 0x0438, 0x0432, 0x0435, 0x0442 };
    static const u32 punct[] = { 0x0451, 0x0401, 0x0445, 0x0425, 0x044A, 0x0436, 0x044D,
                                 0x0431, 0x044E, '.', ',', 0x2116, '"', ';', ':', '?', '1', '%' };
    wp_kbdlayout kb;
    wp_key_event out[WP_KBD_OUT];
    u32 got[32], n, i;

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_choose(&kb, WP_KBD_RUSSIAN);
    ASSERT_EQ_U32((u32)wp_kbdlayout_current(&kb), (u32)WP_KBD_RUSSIAN);
    n = type_through(&kb, "Ghbdtn", got, 32);
    ASSERT_EQ_U32(n, 6);
    for (i = 0; i < 6; i++) ASSERT_EQ_U32(got[i], privet[i]);

    /* The keys past the letters, and Shift on the digits, as Windows has them. */
    n = type_through(&kb, "`~[{];',./?#@$^&1%", got, 32);
    ASSERT_EQ_U32(n, 18);
    for (i = 0; i < 18; i++) ASSERT_EQ_U32(got[i], punct[i]);

    /* No dead keys: ';' is zhe at once. Ctrl+key is still the command. */
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ch(';'), out), 1);
    {
        wp_key_event ctrl_s = ch('s');
        ctrl_s.mods = (u8)WP_MOD_CTRL;
        ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ctrl_s, out), 1);
        ASSERT_EQ_U32(out[0].codepoint, 's');
    }
}

/* Ukrainian: Russian's keys with і ї є ґ and the apostrophe. */
void test_kbdlayout_ukrainian_has_its_own_letters(void)
{
    static const u32 ukraina[] = { 0x0423, 0x043A, 0x0440, 0x0430, 0x0457, 0x043D, 0x0430 };
    static const u32 own[] = { 0x0456, 0x0406, 0x0454, 0x0404, 0x0491, 0x0490, '\'', 0x0457, 0x0407 };
    wp_kbdlayout kb;
    u32 got[32], n, i;

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_choose(&kb, WP_KBD_UKRAINIAN);
    n = type_through(&kb, "Erhf]yf", got, 32);
    ASSERT_EQ_U32(n, 7);
    for (i = 0; i < 7; i++) ASSERT_EQ_U32(got[i], ukraina[i]);
    n = type_through(&kb, "sS'\"\\|`]}", got, 32);
    ASSERT_EQ_U32(n, 9);
    for (i = 0; i < 9; i++) ASSERT_EQ_U32(got[i], own[i]);
}

/* Latin chosen switches off and keeps the layout the chord goes back
   to; the marks are the keyboards' own. */
void test_kbdlayout_choosing_latin_keeps_the_layout_for_the_chord(void)
{
    wp_kbdlayout kb;

    wp_kbdlayout_init(&kb);
    ASSERT_EQ_U32((u32)wp_kbdlayout_current(&kb), (u32)WP_KBD_LATIN);
    wp_kbdlayout_choose(&kb, WP_KBD_RUSSIAN);
    wp_kbdlayout_choose(&kb, WP_KBD_LATIN);
    ASSERT_EQ_U32((u32)wp_kbdlayout_current(&kb), (u32)WP_KBD_LATIN);
    wp_kbdlayout_set(&kb, WP_TRUE);
    ASSERT_EQ_U32((u32)wp_kbdlayout_current(&kb), (u32)WP_KBD_RUSSIAN);
    ASSERT_EQ_STR(wp_kbdlayout_mark(WP_KBD_GREEK), "\xCE\x95\xCE\x9B");
    ASSERT_EQ_STR(wp_kbdlayout_mark(WP_KBD_RUSSIAN), "\xD0\xA0\xD0\xA3");
    ASSERT_EQ_STR(wp_kbdlayout_mark(WP_KBD_UKRAINIAN), "\xD0\xA3\xD0\x9A");
    ASSERT_EQ_STR(wp_kbdlayout_name(WP_KBD_UKRAINIAN), "Ukrainian");
}

/* --- keymap.c: where a layout types ------------------------------ */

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

void test_kbdlayout_types_greek_in_vi_insert_mode_only(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[64];

    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_VI, &doc, &journal);
    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_KBD_SWITCH].handler(&ctx) == WP_OK);
    ASSERT_TRUE(ctx.kbd.on);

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
    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_KBD_SWITCH].handler(&ctx) == WP_OK);
    feed(&ctx, "ab");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xCE\xB1\xCF\x8D" "b");

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

void test_kbdlayout_types_greek_in_a_modeless_scheme_and_marks_the_status(void)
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

    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_KBD_SWITCH].handler(&ctx) == WP_OK);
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

void test_kbdlayout_russian_types_in_a_modeless_scheme_and_marks_the_status(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_vi_status_view view;
    char text[64], status[96];

    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_MSWORD, &doc, &journal);
    wp_kbdlayout_choose(&ctx.kbd, WP_KBD_RUSSIAN);
    feed(&ctx, "Vbh");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xD0\x9C\xD0\xB8\xD1\x80");   /* Мир */
    wp_keymap_get_status_view(&ctx, status, sizeof(status), &view);
    ASSERT_TRUE(view.mode_label_len >= 5);
    ASSERT_MEM_EQ(view.mode_label_utf8 + view.mode_label_len - 5, " \xD0\xA0\xD0\xA3", 5);

    /* The chord: Latin, then Russian again. */
    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_KBD_SWITCH].handler(&ctx) == WP_OK);
    feed(&ctx, "x");
    ASSERT_TRUE(g_wp_actions[WP_ACT_TOOLS_KBD_SWITCH].handler(&ctx) == WP_OK);
    feed(&ctx, "x");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xD0\x9C\xD0\xB8\xD1\x80" "x" "\xD1\x87");

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* -- Japanese by romaji (M27 T27.3) ------------------------------------ */

/* Types latin through the layout, then a cursor key to type what is
   held; true when that typed exactly want (a UTF-8 string of kana). */
static wp_bool types_as(wp_kbdlayout *kb, const char *latin, const char *want)
{
    u32 got[64], n, i, k, pos = 0, cp;
    u32 len = (u32)strlen(want);
    wp_key_event out[WP_KBD_OUT];

    n = type_through(kb, latin, got, 60);
    k = wp_kbdlayout_feed(kb, special((u16)WP_KEY_LEFT), out);
    for (i = 0; i + 1 < k; i++) got[n++] = out[i].codepoint;
    for (i = 0; i < n; i++) {
        u32 k = utf8_decode((const u8 *)want + pos, len - pos, &cp);
        if (k == 0 || cp != got[i]) return WP_FALSE;
        pos += k;
    }
    return (wp_bool)(pos == len);
}

void test_kbdlayout_romaji_words(void)
{
    wp_kbdlayout kb;

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_choose(&kb, WP_KBD_HIRAGANA);
    ASSERT_TRUE(types_as(&kb, "kanji", "\xe3\x81\x8b\xe3\x82\x93\xe3\x81\x98"));                  /* かんじ */
    ASSERT_TRUE(types_as(&kb, "kanzi", "\xe3\x81\x8b\xe3\x82\x93\xe3\x81\x98"));                  /* kunrei */
    ASSERT_TRUE(types_as(&kb, "konnnichiha", "\xe3\x81\x93\xe3\x82\x93\xe3\x81\xab\xe3\x81\xa1\xe3\x81\xaf"));
    ASSERT_TRUE(types_as(&kb, "kitte", "\xe3\x81\x8d\xe3\x81\xa3\xe3\x81\xa6"));                  /* きって */
    ASSERT_TRUE(types_as(&kb, "matcha", "\xe3\x81\xbe\xe3\x81\xa3\xe3\x81\xa1\xe3\x82\x83"));     /* まっちゃ */
    ASSERT_TRUE(types_as(&kb, "kin'en", "\xe3\x81\x8d\xe3\x82\x93\xe3\x81\x88\xe3\x82\x93"));     /* きんえん */
    ASSERT_TRUE(types_as(&kb, "shinbun", "\xe3\x81\x97\xe3\x82\x93\xe3\x81\xb6\xe3\x82\x93")); /* しんぶん */
    ASSERT_TRUE(types_as(&kb, "kinnnen", "\xe3\x81\x8d\xe3\x82\x93\xe3\x81\xad\xe3\x82\x93"));  /* きんねん */
    ASSERT_TRUE(types_as(&kb, "qx", "qx"));                                                       /* making nothing: as typed */
    ASSERT_TRUE(types_as(&kb, "xtsulyafa", "\xe3\x81\xa3\xe3\x82\x83\xe3\x81\xb5\xe3\x81\x81"));  /* っゃふぁ */
    ASSERT_TRUE(types_as(&kb, "-,.[]/ 1", "\xe3\x83\xbc\xe3\x80\x81\xe3\x80\x82\xe3\x80\x8c\xe3\x80\x8d\xe3\x83\xbb\xe3\x80\x80" "1"));
    ASSERT_TRUE(types_as(&kb, "KYO", "\xe3\x81\x8d\xe3\x82\x87"));                                /* capitals too */
    wp_kbdlayout_choose(&kb, WP_KBD_KATAKANA);
    ASSERT_TRUE(types_as(&kb, "konpyu-ta-", "\xe3\x82\xb3\xe3\x83\xb3\xe3\x83\x94\xe3\x83\xa5\xe3\x83\xbc\xe3\x82\xbf\xe3\x83\xbc"));
}

/* Letters are held until they make a kana, shown pending; Backspace takes
   one back; a special key types them as they are first (a lone n as ん). */
void test_kbdlayout_romaji_pending(void)
{
    wp_kbdlayout kb;
    wp_key_event out[WP_KBD_OUT];
    char held[8];

    wp_kbdlayout_init(&kb);
    wp_kbdlayout_choose(&kb, WP_KBD_HIRAGANA);
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ch('k'), out), 0);
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ch('y'), out), 0);
    wp_kbdlayout_pending(&kb, held, (u32)sizeof(held));
    ASSERT_EQ_STR(held, "ky");
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, special((u16)WP_KEY_BACKSPACE), out), 0);
    wp_kbdlayout_pending(&kb, held, (u32)sizeof(held));
    ASSERT_EQ_STR(held, "k");
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, special((u16)WP_KEY_LEFT), out), 2);
    ASSERT_EQ_U32(out[0].codepoint, 'k');
    ASSERT_EQ_U32(out[1].special, (u16)WP_KEY_LEFT);
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, ch('n'), out), 0);
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, special((u16)WP_KEY_ENTER), out), 2);
    ASSERT_EQ_U32(out[0].codepoint, 0x3093);
    ASSERT_EQ_U32(wp_kbdlayout_feed(&kb, special((u16)WP_KEY_BACKSPACE), out), 1);   /* none held: the document's */
    ASSERT_EQ_STR(wp_kbdlayout_name(WP_KBD_HIRAGANA), "Japanese (hiragana)");
    ASSERT_EQ_STR(wp_kbdlayout_mark(WP_KBD_KATAKANA), "\xe3\x82\xa2");
}

/* Under WordStar with hiragana on: nihon types にほ with n held, ^K
   types the held n as ん and is WordStar's, and its second key B is the
   command's (mark block), not held romaji -- before, the B was held as
   the start of a kana and the command never came. */
void test_kbdlayout_romaji_leaves_a_commands_second_key(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_key_event ctrl_k = ch('k');
    char text[64], held[8];

    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_WORDSTAR, &doc, &journal);
    wp_kbdlayout_choose(&ctx.kbd, WP_KBD_HIRAGANA);
    feed(&ctx, "nihon");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe3\x81\xab\xe3\x81\xbb");                 /* にほ, n held */
    ctrl_k.mods = (u8)WP_MOD_CTRL;
    (void)wp_keymap_feed_key(&ctx, ctrl_k, 0);
    ASSERT_TRUE(ctx.km.ws.pending_prefix != 0);
    feed(&ctx, "b");
    ASSERT_EQ_U32(ctx.km.ws.pending_prefix, 0);
    wp_kbdlayout_pending(&ctx.kbd, held, (u32)sizeof(held));
    ASSERT_EQ_STR(held, "");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe3\x81\xab\xe3\x81\xbb\xe3\x82\x93");     /* にほん */

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
}

/* -- Kana into Kanji (M27 T27.4) --------------------------------------- */

#include "kanadict.h"
#include "kanaconv.h"

static void ime_special(wp_app_ctx *ctx, u16 s)
{
    (void)wp_keymap_feed_key(ctx, special(s), 0);
}

/* kanji, Space: 漢字; Space: 幹事; Space again: back round to 漢字;
   Enter keeps it. taberu, Space: 食べる (no whole reading; たべr is not
   there, たb is, its ending べる kept); Escape: back to たべる. The status
   line counts the candidates. */
void test_kanaconv_space_converts_and_cycles(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    wp_vi_status_view view;
    char text[96], status[96];

    wp_kanadict_set_file("build/WPSKK.DIC");
    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_MSWORD, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    wp_kbdlayout_choose(&ctx.kbd, WP_KBD_HIRAGANA);

    feed(&ctx, "kanji ");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe6\xbc\xa2\xe5\xad\x97");                     /* 漢字 */
    wp_keymap_get_status_view(&ctx, status, sizeof(status), &view);
    ASSERT_MEM_EQ(view.mode_label_utf8 + view.mode_label_len - 6, " [1/2]", 6);
    feed(&ctx, " ");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe5\xb9\xb9\xe4\xba\x8b");                     /* 幹事 */
    feed(&ctx, " ");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe6\xbc\xa2\xe5\xad\x97");
    ime_special(&ctx, (u16)WP_KEY_ENTER);                               /* kept, no new paragraph */
    ASSERT_EQ_U32(doc.sections[0].para_count, 1);

    feed(&ctx, "taberu ");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe6\xbc\xa2\xe5\xad\x97\xe9\xa3\x9f\xe3\x81\xb9\xe3\x82\x8b");   /* 漢字食べる */
    ime_special(&ctx, (u16)WP_KEY_ESCAPE);
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe6\xbc\xa2\xe5\xad\x97\xe3\x81\x9f\xe3\x81\xb9\xe3\x82\x8b");   /* 漢字たべる */

    /* A cursor key ends the reading; one with no Kanji stays kana. */
    ime_special(&ctx, (u16)WP_KEY_RIGHT);
    feed(&ctx, "zuzu ");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_EQ_STR(text, "\xe6\xbc\xa2\xe5\xad\x97\xe3\x81\x9f\xe3\x81\xb9\xe3\x82\x8b\xe3\x81\x9a\xe3\x81\x9a");

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
    wp_kanadict_release();
}

/* The dictionary on disk: whole readings, stems with their ending's
   letter, and nothing for what is not there or with no file. */
void test_kanadict_lookup(void)
{
    char out[320];

    wp_kanadict_set_file("build/WPSKK.DIC");
    ASSERT_TRUE(wp_kanadict_lookup((const u8 *)"\xe3\x81\xab\xe3\x81\xbb\xe3\x82\x93", 9, out, sizeof(out)));
    ASSERT_EQ_STR(out, "/\xe6\x97\xa5\xe6\x9c\xac/\xe4\xba\x8c\xe6\x9c\xac/");   /* にほん /日本/二本/ */
    ASSERT_TRUE(wp_kanadict_lookup((const u8 *)"\xe3\x81\x8bk", 4, out, sizeof(out)));   /* かk */
    ASSERT_TRUE(strncmp(out, "/\xe6\x9b\xb8/", 5) == 0);                              /* /書/... */
    ASSERT_TRUE(!wp_kanadict_lookup((const u8 *)"zz", 2, out, sizeof(out)));
    ASSERT_TRUE(wp_kanadict_lookup((const u8 *)"\xe3\x81\x93\xe3\x81\x86", 6, out, 40));   /* こう, cut short */
    ASSERT_EQ_U32((u32)out[strlen(out) - 1], '/');
    wp_kanadict_set_file("build/NOSUCH.DIC");
    ASSERT_TRUE(!wp_kanadict_lookup((const u8 *)"\xe3\x81\xab\xe3\x81\xbb\xe3\x82\x93", 9, out, sizeof(out)));
    wp_kanadict_release();
}

/* An ending of more than three kana is no inflection: たべるずず finds
   nothing, where たb would have made 食べるずず. */
void test_kanaconv_ending_at_most_three(void)
{
    wp_ime ime;
    static const u32 r[] = { 0x305F, 0x3079, 0x308B, 0x305A, 0x305A };   /* たべるずず */
    u32 i;

    wp_kanadict_set_file("build/WPSKK.DIC");
    wp_ime_reset(&ime);
    for (i = 0; i < 5; i++) ASSERT_TRUE(wp_ime_add(&ime, r[i]));
    ASSERT_TRUE(!wp_ime_lookup(&ime));
    wp_ime_reset(&ime);
    for (i = 0; i < 3; i++) (void)wp_ime_add(&ime, r[i]);
    ASSERT_TRUE(wp_ime_lookup(&ime));
    ASSERT_EQ_U32(ime.okuri, 2);
    ASSERT_TRUE(!wp_ime_add(&ime, 'a'));
    ASSERT_EQ_STR(wp_ime_okuri_letters(0x3058), "zj");                   /* じ */
    wp_kanadict_release();
}

#include "offload.h"
#include "gateway_harness.h"

/* With the gateway up and a dictionary there (--kana-dict), a reading is
   looked up on it -- here with no dictionary on the machine at all, so
   only the gateway can answer: にほんご whole, たべる by its stem. A
   gateway without one does not advertise the op, and the machine's own
   is used. */
void test_kanaconv_on_the_gateway(void)
{
    static const char *const args[] = { "--kana-dict", "tools/dict/SKK-JISYO.M", NULL };
    gateway_handle gw;
    offload_capabilities caps;
    wp_ime ime;
    u32 cps[16], n;
    static const u32 nihongo[] = { 0x306B, 0x307B, 0x3093, 0x3054 };
    static const u32 taberu[] = { 0x305F, 0x3079, 0x308B };
    u32 i;

    ASSERT_TRUE(gateway_start_bin("offload/gateway/odt_gateway.py", args, &gw) == WP_OK);
    if (gw.pid <= 0) return;                         /* no python3: skipped, as the other gateway tests */
    ASSERT_TRUE(offload_init(gw.endpoint) == WP_OK);
    ASSERT_TRUE(offload_query(&caps) == WP_OK);
    ASSERT_TRUE((caps.ops_supported & (1uL << (u32)OFFLOAD_KANA)) != 0);
    wp_kanadict_set_file(NULL);

    wp_ime_reset(&ime);
    for (i = 0; i < 4; i++) (void)wp_ime_add(&ime, nihongo[i]);
    ASSERT_TRUE(wp_ime_lookup(&ime));
    ASSERT_EQ_U32(ime.okuri, 0);
    n = wp_ime_candidate(&ime, 0, cps, 16);
    ASSERT_EQ_U32(n, 3);
    ASSERT_EQ_U32(cps[0], 0x65E5);                   /* 日本語 */

    wp_ime_reset(&ime);
    for (i = 0; i < 3; i++) (void)wp_ime_add(&ime, taberu[i]);
    ASSERT_TRUE(wp_ime_lookup(&ime));
    ASSERT_EQ_U32(ime.okuri, 2);
    n = wp_ime_candidate(&ime, 0, cps, 16);
    ASSERT_EQ_U32(n, 3);
    ASSERT_EQ_U32(cps[0], 0x98DF);                   /* 食べる */

    offload_shutdown();
    gateway_stop(&gw);
}

/* A click moves the caret with no key: the reading is not converted
   there, where it would have taken the text before the caret. */
void test_kanaconv_not_where_the_caret_moved(void)
{
    wp_document doc;
    wp_undo_journal journal;
    wp_app_ctx ctx;
    char text[96];

    wp_kanadict_set_file("build/WPSKK.DIC");
    one_empty_paragraph(&doc);
    wp_undo_journal_init(&journal);
    wp_app_ctx_init(&ctx, WP_KEYMAP_MSWORD, &doc, &journal);
    ctx.doc_loaded = WP_TRUE;
    wp_kbdlayout_choose(&ctx.kbd, WP_KBD_HIRAGANA);
    feed(&ctx, "kanji");
    wp_keymap_cursor(&ctx)->offset = 3;                  /* after the first kana */
    feed(&ctx, " ");
    first_para_text(&doc, text, sizeof(text));
    ASSERT_TRUE(strstr(text, "\xe6\xbc\xa2\xe5\xad\x97") == NULL);   /* no kanji put in */
    ASSERT_MEM_EQ(text, "\xe3\x81\x8b", 3);             /* the kana before the caret still there */

    wp_keymap_free(&ctx);
    wp_undo_journal_free(&journal);
    wp_document_free(&doc);
    wp_kanadict_release();
}
