/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "test.h"
#include "glyphrun.h"
#include "wideglyph.h"
#include "draw_host.h"

/* retroplat's Greek glyphs (glyphrun.h): spaced by cell beside a
   monospaced face, by ink beside a proportional one. */

static u8 glyph_of(u32 cp)
{
    const rp_gk_char *e = rp_gk_find(cp);
    return (u8)(e != NULL && e->glyph != 0 ? e->glyph - 1 : 0);
}

/* Beside a proportional face an iota took a whole 8-column cell and
   left a gap in the word on paper (NB15, 2026-11-28); by ink it is its
   five inked columns and one blank. An alpha, inked across seven
   columns, is as wide either way. */
void test_glyphrun_prop_advance_is_ink(void)
{
    rp_gk_geom gm;
    u8 iota = glyph_of(0x03B9), alpha = glyph_of(0x03B1);

    rp_gk_screen_geometry(16, &gm);
    ASSERT_EQ_U32((u32)gm.w8, 8);
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 8);
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, alpha), 8);
    gm.prop = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 6);
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, alpha), 8);
    gm.thin = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 6);
    /* Twice the scale, twice the width. */
    rp_gk_screen_geometry(32, &gm);
    gm.prop = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 12);
}

static i32 fixed_text(void *ctx, const char *bytes, u32 n, i32 x, i32 y, wp_bool draw)
{
    (void)ctx; (void)bytes; (void)x; (void)y; (void)draw;
    return (i32)n * 5;
}

static u8 ascii_native(void *ctx, u32 cp)
{
    (void)ctx;
    return (u8)(cp < 0x80 ? cp : 0);
}

/* A measured run: "aιι" is the face's 5 and two glyphs. */
void test_glyphrun_prop_run_width(void)
{
    static const u8 text[] = { 'a', 0xCE, 0xB9, 0xCE, 0xB9 };
    rp_glyphrun_face face;

    face.text = fixed_text;
    face.native = ascii_native;
    face.ctx = NULL;
    face.cellh = 16;
    face.cap = 0;
    face.glyph_dy = 0;
    face.thin = WP_FALSE;
    face.prop = WP_FALSE;
    face.tall_px = WP_FALSE;
    face.style = 0;
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 21);
    face.prop = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 17);
}

/* Cyrillic (M26 T26.1): every letter of U+0400-045F and Ґ ґ is drawn,
   a Latin lookalike by the face (А as 'A', у as 'y'), the rest by a
   glyph, an accented one by its letter and an overlay (Й, ё, ї); Latin
   and the letters past the block stay the face's; Greek is unchanged. */
void test_glyphrun_cyrillic_coverage(void)
{
    static const u8 text[] = { 0xD0, 0x90, 0xD1, 0x8F };   /* "Ая" */
    rp_glyphrun_face face;
    const rp_gk_char *e;
    u32 cp;

    for (cp = 0x0400; cp <= 0x045F; cp++) {
        e = rp_gk_find(cp);
        ASSERT_TRUE(e != NULL);
        ASSERT_TRUE(e->glyph != 0 || e->base != 0);
    }
    ASSERT_TRUE(rp_gk_find(0x0490) != NULL && rp_gk_find(0x0491) != NULL);
    e = rp_gk_find(0x0410);
    ASSERT_EQ_U32(e->base, 'A');
    ASSERT_EQ_U32((u32)e->glyph, 0);
    ASSERT_EQ_U32(rp_gk_find(0x0443)->base, 'y');
    ASSERT_TRUE(rp_gk_find(0x0411)->glyph != 0);                 /* Б */
    ASSERT_TRUE(rp_gk_find(0x0419)->glyph == rp_gk_find(0x0418)->glyph &&
                rp_gk_find(0x0419)->over != 0);                  /* Й is И, a breve over it */
    ASSERT_EQ_U32(rp_gk_find(0x0451)->base, 'e');
    ASSERT_TRUE(rp_gk_find(0x0451)->over != 0);                  /* ё */
    ASSERT_TRUE(rp_gk_find(0x0413)->glyph == rp_gk_find(0x0393)->glyph);   /* Г is Gamma */
    ASSERT_TRUE(rp_gk_find('A') == NULL);
    ASSERT_TRUE(rp_gk_find(0x00E9) == NULL);
    ASSERT_TRUE(rp_gk_find(0x0460) == NULL);
    ASSERT_TRUE(rp_gk_find(0x2116) != NULL && rp_gk_find(0x2116)->glyph != 0);   /* № is drawn */
    ASSERT_TRUE(rp_gk_find(0x0492) == NULL);
    ASSERT_TRUE(rp_gk_find(0x03B1) != NULL && rp_gk_find(0x2126) != NULL);

    face.text = fixed_text;
    face.native = ascii_native;
    face.ctx = NULL;
    face.cellh = 16;
    face.cap = 0;
    face.glyph_dy = 0;
    face.thin = WP_FALSE;
    face.prop = WP_FALSE;
    face.tall_px = WP_FALSE;
    face.style = 0;
    ASSERT_TRUE(rp_glyphrun_needed(text, sizeof(text)));
    ASSERT_TRUE(rp_glyphrun_needed(text, 2));                    /* even А: glyphrun makes it 'A' */
    ASSERT_TRUE(!rp_glyphrun_needed((const u8 *)"Ab", 2));
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 13);
}

/* -- Wide characters (M27 T27.1): Japanese from WPCJK.FNT ------------- */

#define CJK_FONT "build/WPCJK.FNT"   /* the Makefile makes it before the tests */

static void plain_face(rp_glyphrun_face *face, i32 cellh)
{
    face->text = fixed_text;
    face->native = ascii_native;
    face->ctx = NULL;
    face->cellh = cellh;
    face->cap = 0;
    face->glyph_dy = 0;
    face->thin = WP_FALSE;
    face->prop = WP_FALSE;
    face->tall_px = WP_FALSE;
    face->style = 0;
}

/* Wide is Unicode's East Asian Width over the CJK blocks -- never JIS's
   Greek, Cyrillic or Latin-1, nor a symbol Unicode calls Ambiguous. */
void test_wide_is_east_asian_width(void)
{
    ASSERT_TRUE(rp_wide_is(0x3042));             /* あ */
    ASSERT_TRUE(rp_wide_is(0x30A2));             /* ア */
    ASSERT_TRUE(rp_wide_is(0x6F22));             /* 漢 */
    ASSERT_TRUE(rp_wide_is(0x3002));             /* 。 */
    ASSERT_TRUE(rp_wide_is(0x3000));             /* the ideographic space */
    ASSERT_TRUE(rp_wide_is(0xFF21));             /* Ａ */
    ASSERT_TRUE(rp_wide_is(0xAC00));             /* 가, Hangul: a box until drawn */
    ASSERT_TRUE(rp_wide_is(0x20000));            /* Extension B */
    ASSERT_TRUE(!rp_wide_is('A'));
    ASSERT_TRUE(!rp_wide_is(0x03B1));            /* α */
    ASSERT_TRUE(!rp_wide_is(0x0410));            /* А */
    ASSERT_TRUE(!rp_wide_is(0x00D7));            /* × */
    ASSERT_TRUE(!rp_wide_is(0x203B));            /* ※, Ambiguous */
    ASSERT_TRUE(!rp_wide_is(0xFF61));            /* ｡, halfwidth */
    ASSERT_TRUE(!rp_wide_is(0x303F));
}

/* The file's glyphs are Shinonome's: あ's top rows and 。's ring. A
   codepoint the file lacks (Hangul) has none, nor any without a file. */
void test_wide_rows_from_file(void)
{
    const u16 *rows;

    rp_wide_set_file(CJK_FONT);
    rows = rp_wide_rows(0x3042);
    ASSERT_TRUE(rows != NULL);
    ASSERT_EQ_U32(rows[0], 0x0200);
    ASSERT_EQ_U32(rows[3], 0x1F80);
    ASSERT_EQ_U32(rows[15], 0x0000);
    rows = rp_wide_rows(0x3002);
    ASSERT_TRUE(rows != NULL);
    ASSERT_EQ_U32(rows[11], 0x3000);
    ASSERT_EQ_U32(rows[12], 0x4800);
    ASSERT_TRUE(rp_wide_rows(0xFF5E) != NULL);   /* ～, cp932's wave dash */
    ASSERT_TRUE(rp_wide_rows(0x301C) != NULL);   /* 〜, JIS's */
    ASSERT_TRUE(rp_wide_rows(0xAC00) == NULL);
    ASSERT_TRUE(rp_wide_rows('A') == NULL);
    ASSERT_TRUE(rp_wide_rows(0x03B1) == NULL);
    rp_wide_set_file("build/NOSUCH.FNT");
    ASSERT_TRUE(rp_wide_rows(0x3042) == NULL);
    rp_wide_set_file(NULL);
    ASSERT_TRUE(rp_wide_rows(0x3042) == NULL);
    rp_wide_set_file(CJK_FONT);
    ASSERT_TRUE(rp_wide_rows(0x3042) != NULL);
    rp_wide_release();
}

/* The cache holds 512 at most; 1200 Kanji twice over, every one read back
   the same as alone, so an evicted or reused slot never answers for another. */
void test_wide_cache_evicts_correctly(void)
{
    static u16 first[1200][16];
    static u32 cps[1200];
    u32 i, pass, r, cp;
    u32 got = 0;

    rp_wide_set_file(CJK_FONT);
    for (cp = 0x4E00; cp < 0xA000 && got < 1200; cp += 3) {
        const u16 *rows = rp_wide_rows(cp);
        if (rows == NULL) continue;
        cps[got] = cp;
        for (r = 0; r < 16; r++) first[got][r] = rows[r];
        got++;
    }
    ASSERT_EQ_U32(got, 1200);
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < 1200; i++) {
            u32 k = pass == 0 ? i : 1199 - i;
            const u16 *rows = rp_wide_rows(cps[k]);
            ASSERT_TRUE(rows != NULL);
            if (rows == NULL) continue;
            for (r = 0; r < 16; r++) ASSERT_EQ_U32(rows[r], first[k][r]);
        }
    }
    rp_wide_release();
}

/* Two of the face's cells whatever the file: "aあ" is the face's 5 and
   16 at a 16-row cell, 16 at an 8-row one, 32 at twice the scale; the
   same bold, and the same with no file at all. */
void test_wide_run_width(void)
{
    static const u8 text[] = { 'a', 0xE3, 0x81, 0x82 };
    rp_glyphrun_face face;

    ASSERT_TRUE(rp_glyphrun_needed(text, sizeof(text)));
    ASSERT_TRUE(rp_glyphrun_needed(text + 1, 3));
    plain_face(&face, 16);
    rp_wide_set_file(NULL);
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 21);
    rp_wide_set_file(CJK_FONT);
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 21);
    face.style = PLAT_STYLE_BOLD;
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 21);
    plain_face(&face, 8);
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 21);
    plain_face(&face, 32);
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 37);
    rp_wide_release();
}

static u32 runs_in(const u16 *rows, u32 n)
{
    u32 i, runs = 0;

    for (i = 0; i < n; i++) {
        u16 v = rows[i];
        wp_bool in = WP_FALSE;
        u32 c;
        for (c = 0; c < 16; c++) {
            wp_bool on = (wp_bool)((v & (0x8000u >> c)) != 0);
            if (on && !in) runs++;
            in = on;
        }
    }
    return runs;
}

/* Drawn pixel for pixel at a 16-row cell (the host backend fills a run
   of pixels at a time, so the runs drawn are the glyph's); at an 8-row
   cell its rows in pairs; at twice the scale each row twice; a box
   where the file has nothing. */
void test_wide_draws_the_glyph(void)
{
    static const u8 a[] = { 0xE3, 0x81, 0x82 };          /* あ */
    static const u8 ga[] = { 0xEA, 0xB0, 0x80 };         /* 가 */
    rp_glyphrun_face face;
    int dummy = 0;
    plat_gc *gc = (plat_gc *)&dummy;
    u16 rows[16], half[8];
    u32 i;

    rp_wide_set_file(CJK_FONT);
    memcpy(rows, rp_wide_rows(0x3042), sizeof(rows));
    for (i = 0; i < 8; i++) half[i] = (u16)(rows[2 * i] | rows[2 * i + 1]);
    plain_face(&face, 16);
    draw_host_reset_fills();
    (void)rp_glyphrun_text(gc, &face, 0, 20, a, sizeof(a), 0x37, 0x37, 0x37);
    ASSERT_EQ_U32(draw_host_grey_fills(0x37), runs_in(rows, 16));
    plain_face(&face, 8);
    draw_host_reset_fills();
    (void)rp_glyphrun_text(gc, &face, 0, 20, a, sizeof(a), 0x37, 0x37, 0x37);
    ASSERT_EQ_U32(draw_host_grey_fills(0x37), runs_in(half, 8));
    /* Tall pixels (an Amiga's 640x256): its rows in pairs at a 16-row
       cell too, so it looks square. */
    plain_face(&face, 16);
    face.tall_px = WP_TRUE;
    draw_host_reset_fills();
    (void)rp_glyphrun_text(gc, &face, 0, 20, a, sizeof(a), 0x37, 0x37, 0x37);
    ASSERT_EQ_U32(draw_host_grey_fills(0x37), runs_in(half, 8));
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 20, a, sizeof(a), 0, 0, 0), 16);
    /* Twice the scale: every row twice, every run twice as long. */
    plain_face(&face, 32);
    draw_host_reset_fills();
    (void)rp_glyphrun_text(gc, &face, 0, 40, a, sizeof(a), 0x37, 0x37, 0x37);
    ASSERT_EQ_U32(draw_host_grey_fills(0x37), 2 * runs_in(rows, 16));
    plain_face(&face, 16);
    draw_host_reset_fills();
    (void)rp_glyphrun_text(gc, &face, 0, 20, ga, sizeof(ga), 0x37, 0x37, 0x37);
    ASSERT_EQ_U32(draw_host_grey_fills(0x37), 2 + 10 * 2);   /* top, bottom, two sides */
    /* A run of three is one bitmap on a screen, three when scaled. */
    {
        static const u8 aiu[] = { 0xE3, 0x81, 0x82, 0xE3, 0x81, 0x84, 0xE3, 0x81, 0x86 };
        u32 before;
        plain_face(&face, 16);
        before = draw_host_mono_calls();
        (void)rp_glyphrun_text(gc, &face, 0, 20, aiu, sizeof(aiu), 0x37, 0x37, 0x37);
        ASSERT_EQ_U32(draw_host_mono_calls() - before, 1);
        plain_face(&face, 32);
        before = draw_host_mono_calls();
        (void)rp_glyphrun_text(gc, &face, 0, 40, aiu, sizeof(aiu), 0x37, 0x37, 0x37);
        ASSERT_EQ_U32(draw_host_mono_calls() - before, 3);
    }
    rp_wide_release();
}
