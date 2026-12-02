/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "test.h"
#include "glyphrun.h"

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
    face.style = 0;
    ASSERT_TRUE(rp_glyphrun_needed(text, sizeof(text)));
    ASSERT_TRUE(rp_glyphrun_needed(text, 2));                    /* even А: glyphrun makes it 'A' */
    ASSERT_TRUE(!rp_glyphrun_needed((const u8 *)"Ab", 2));
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 13);
}
